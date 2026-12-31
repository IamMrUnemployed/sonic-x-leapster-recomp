#include "leapster_hw.h"
#include "../runtime/arc_cpu.h"
#include <fstream>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <cstdio>

static inline uint32_t bit_field(uint64_t val, int start, int len) {
    return static_cast<uint32_t>((val >> start) & ((1ULL << len) - 1ULL));
}

// ============================================================================
// LeapsterSound Implementation (8-channel A-Law / LFC speech + 32 kHz dual DMA)
// ============================================================================

LeapsterSound::LeapsterSound() {
    reset();
}

void LeapsterSound::reset() {
    m_last_sample_cycle = 0;
    std::fill_n(m_channel_triggered, 8, false);
    std::fill_n(m_pcm_control, 2, 0);
    std::fill_n(m_pcm_base, 2, 0);
    std::fill_n(m_pcm_position, 2, 0);
    std::fill_n(m_pcm_next_irq_cycle, 2, 0xffffffffffffffffULL);
    std::fill_n(m_pcm_period_cycles, 2, 0);
    std::fill_n(m_pcm_timer_active, 2, false);

    std::fill_n(m_legacy_history, 16, 0);
    m_legacy_phase = 0;
    m_lfc_codebook_page = 0;
    m_lfc_pointer = 0;
    m_lfc_mode = 0;
    m_lfc_flags = 0;
    m_lfc_position = 0;
    m_lfc_skip = 0;
    m_lfc_end = 0;
    for (auto& coeff : m_lfc_coeff)
        std::fill_n(coeff, 10, 0.0);
    std::fill_n(m_lfc_history, 10, 0.0);
    std::fill_n(m_lfc_samples, 192, 0.0);

    std::fill_n(m_data_source_start, 8, 0);
    std::fill_n(m_data_source_end, 8, 0);
    std::fill_n(m_volume, 8, 0);
    std::fill_n(m_pitch, 5, 0);
    std::fill_n(m_channel_dx, 8, 0.0f);
    std::fill_n(m_channel_index, 8, 0.0f);
}

int16_t LeapsterSound::conv_alaw_sample(uint8_t raw_sample) {
    raw_sample ^= 0x55u;
    uint32_t exp = (raw_sample >> 4) & 0x7u;
    uint16_t base = static_cast<uint16_t>(((raw_sample & 0x0fu) << 1) | 1u);
    if (exp != 0) {
        base |= 0x20u;
        exp -= 1;
    }
    int16_t sample = static_cast<int16_t>(base << (exp + 2));
    if (raw_sample & 0x80u) {
        sample = -sample;
    }
    return sample;
}

void LeapsterSound::do_voice_command(uint8_t command, uint8_t voice) {
    if (command == 0x10) {
        if (voice < 5) {
            m_channel_dx[voice] = static_cast<float>(m_pitch[voice]) / 32768.0f;
            m_channel_index[voice] = static_cast<float>(m_data_source_start[voice] & 0xffffu);
            m_channel_triggered[voice] = true;
        } else if (voice < 7) {
            m_channel_dx[voice] = 1.0f;
            m_channel_index[voice] = 0.0f;
            m_channel_triggered[voice] = true;
        } else {
            lfc_start();
        }
    } else {
        m_channel_triggered[voice] = false;
    }
}

uint8_t LeapsterSound::get_triggered_voices() {
    uint8_t triggered = static_cast<uint8_t>(m_channel_triggered[0] ? 0x80u : 0u);
    for (int i = 1; i < 8; i++) {
        if (m_channel_triggered[i])
            triggered |= static_cast<uint8_t>(1u << (i - 1));
    }
    return triggered;
}

void LeapsterSound::lfc_codebook_w(uint32_t offset, uint16_t data) {
    if (offset == 0)
        m_lfc_codebook_page = (m_lfc_codebook_page & 0xffff0000u) | data;
    else if (offset == 2)
        m_lfc_codebook_page = (m_lfc_codebook_page & 0x0000ffffu) | (static_cast<uint32_t>(data) << 16);
}

uint16_t LeapsterSound::lfc_read_word() {
    uint16_t const value = m_hw->read16(m_lfc_pointer);
    m_lfc_pointer += 2;
    return value;
}

double LeapsterSound::lfc_table(uint32_t offset) {
    uint32_t addr = ((m_lfc_codebook_page << 15) | 0x900u) + offset;
    return static_cast<int16_t>(m_hw->read16(addr)) / 32768.0;
}

void LeapsterSound::lfc_start() {
    m_lfc_pointer = m_data_source_start[7];
    m_lfc_mode = lfc_read_word();
    m_lfc_flags = 0;
    m_lfc_position = 192;
    m_lfc_skip = 256;
    m_lfc_end = 0;
    for (auto& coeff : m_lfc_coeff)
        std::fill_n(coeff, 10, 0.0);
    std::fill_n(m_lfc_history, 10, 0.0);
    m_channel_triggered[7] = (m_lfc_mode <= 2) && (m_lfc_codebook_page != 0);
}

void LeapsterSound::lfc_excitation(double* samples, bool voiced) {
    uint64_t code = lfc_read_word();
    if (!voiced) {
        double const gain = 32768.0 * lfc_table(0x840 + 2 * bit_field(code, 8, 5));
        double const sign = ((code >> 13) & 1ULL) ? -1.0 : 1.0;
        uint32_t const base = 0xf00 + 64 * bit_field(code, 0, 8);
        for (int i = 0; i < 32; ++i)
            samples[i] = gain * sign * lfc_table(base + 2 * i);
        return;
    }

    for (int i = 1; i < 2 + m_lfc_mode; ++i)
        code |= static_cast<uint64_t>(lfc_read_word()) << (16 * i);

    static constexpr int positions[3][8] = {
        { 12, 20, 24, 28 },
        { 11, 22, 27, 32, 37, 42 },
        { 11, 22, 27, 32, 37, 42, 48, 53 }
    };
    static constexpr int signs[3][8] = {
        { 16, 17, 18, 19 },
        { 16, 17, 18, 19, 20, 21 },
        { 16, 17, 18, 19, 20, 21, 47, 63 }
    };
    static constexpr uint32_t shapes[] = { 0x000, 0x180, 0x400 };
    int const count = 4 + 2 * m_lfc_mode;
    double const gain = 32768.0 * lfc_table(0x780 + 0x40 * m_lfc_mode + 2 * bit_field(code, 0, 5));
    uint32_t const shape = shapes[m_lfc_mode] + 2 * (count - 1) * bit_field(code, 5, 6);
    for (int i = 0; i < count; ++i) {
        int const position = bit_field(code, positions[m_lfc_mode][i], m_lfc_mode ? 5 : 4) * (m_lfc_mode ? 1 : 2);
        double const amplitude = gain * (i ? lfc_table(shape + 2 * (i - 1)) : 1.0);
        samples[position] += ((code >> signs[m_lfc_mode][i]) & 1ULL) ? -amplitude : amplitude;
    }
}

void LeapsterSound::lfc_synth(double* samples) {
    double a[10]{};
    for (int order = 0; order < 10; ++order) {
        double const k = m_lfc_coeff[0][order];
        double old[10];
        std::copy_n(a, 10, old);
        for (int i = 0; i < order; ++i)
            a[i] = old[i] - k * old[order - 1 - i];
        a[order] = k;
    }
    for (int i = 0; i < 192; ++i) {
        double value = samples[i];
        for (int j = 0; j < 10; ++j)
            value += a[j] * m_lfc_history[j];
        for (int j = 9; j > 0; --j)
            m_lfc_history[j] = m_lfc_history[j - 1];
        m_lfc_history[0] = value;
        samples[i] = std::clamp(value, -32768.0, 32767.0);
    }
}

bool LeapsterSound::lfc_frame() {
    if (m_lfc_end == 2)
        return false;
    std::fill_n(m_lfc_samples, 192, 0.0);
    std::copy_n(m_lfc_coeff[1], 10, m_lfc_coeff[0]);
    if (m_lfc_end) {
        m_lfc_end = 2;
    } else {
        uint16_t const flags = lfc_read_word();
        if (flags & 0xf000u)
            return false;
        if (flags & 0x3fu) {
            uint32_t code = lfc_read_word();
            code |= static_cast<uint32_t>(lfc_read_word()) << 16;
            static constexpr int bits[] = { 5, 4, 4, 3, 3, 3, 3, 3, 2, 2 };
            uint32_t table = 0x880;
            for (int i = 0; i < 10; ++i) {
                m_lfc_coeff[1][i] = lfc_table(table + 2 * (code & ((1u << bits[i]) - 1u)));
                code >>= bits[i];
                table += 2u << bits[i];
            }
        }
        for (int i = 0; i < 6; ++i) {
            if ((m_lfc_flags >> (5 - i)) & 1u)
                lfc_excitation(m_lfc_samples + 32 * i, ((m_lfc_flags >> (11 - i)) & 1u) != 0);
        }
        m_lfc_flags = flags;
        if (flags == 0x0fc0u)
            m_lfc_end = 1;
    }
    lfc_synth(m_lfc_samples);
    m_lfc_position = 0;
    return true;
}

void LeapsterSound::map_w(uint32_t off, uint16_t value) {
    if (off >= 0x062 && off <= 0x081) {
        uint32_t sub = off - 0x062;
        uint32_t channel = sub >> 2;
        if (channel < 8) {
            if ((sub & 3) == 0)
                m_data_source_start[channel] = (static_cast<uint32_t>(value) << 16) | (m_data_source_start[channel] & 0xffffu);
            else if ((sub & 3) == 2)
                m_data_source_start[channel] = (m_data_source_start[channel] & 0xffff0000u) | value;
        }
    } else if (off >= 0x082 && off <= 0x09d) {
        uint32_t sub = off - 0x082;
        uint32_t channel = sub >> 2;
        if (channel < 8) {
            if ((sub & 3) == 0)
                m_data_source_end[channel] = (static_cast<uint32_t>(value) << 16) | (m_data_source_end[channel] & 0xffffu);
            else if ((sub & 3) == 2)
                m_data_source_end[channel] = (m_data_source_end[channel] & 0xffff0000u) | value;
        }
    } else if (off >= 0x09e && off <= 0x0ad) {
        uint32_t sub = off - 0x09e;
        if (!(sub & 1) && (sub >> 1) < 8)
            m_volume[sub >> 1] = value;
    } else if (off >= 0x0ae && off <= 0x0b7) {
        uint32_t sub = off - 0x0ae;
        if (!(sub & 1) && (sub >> 1) < 5)
            m_pitch[sub >> 1] = value;
    }
}

uint32_t LeapsterSound::pcm_r(uint32_t offset) {
    int const channel = (offset / 2) & 1;
    return (offset & 1) ? (m_pcm_base[channel] + m_pcm_position[channel]) : m_pcm_control[channel];
}

void LeapsterSound::pcm_w(uint32_t offset, uint32_t data, uint32_t mem_mask) {
    int const channel = (offset / 2) & 1;
    if (offset & 1) {
        m_pcm_base[channel] = (m_pcm_base[channel] & ~mem_mask) | (data & mem_mask);
        m_pcm_position[channel] = 0;
    } else {
        m_pcm_control[channel] = (m_pcm_control[channel] & ~mem_mask) | (data & mem_mask);
        m_pcm_position[channel] = 0;
    }
}

int32_t LeapsterSound::legacy_sample() {
    double mix = 0;
    for (int voice = 0; voice < 7; ++voice) {
        if (!m_channel_triggered[voice])
            continue;
        uint32_t const start = m_data_source_start[voice];
        float& position = m_channel_index[voice];
        uint32_t const address = voice < 5
            ? ((start & 0xffff0000u) | static_cast<uint16_t>(position))
            : (start + static_cast<uint32_t>(position));
        mix += conv_alaw_sample(m_hw->read8(address)) * (0.125 * m_volume[voice] / 0x4000);
        position += m_channel_dx[voice];
        if (voice < 5) {
            uint16_t const end = static_cast<uint16_t>(m_data_source_end[voice] >> 16);
            uint16_t const loop = static_cast<uint16_t>(m_data_source_end[voice]);
            if (position >= end) {
                if (static_cast<int>(end) - static_cast<int>(loop) < 2)
                    m_channel_triggered[voice] = false;
                else
                    position = position - end + loop;
            }
        } else if (start + static_cast<uint32_t>(position) >= m_data_source_end[voice]) {
            m_channel_triggered[voice] = false;
        }
    }
    while (m_channel_triggered[7]) {
        if (m_lfc_position == 192 && !lfc_frame()) {
            m_channel_triggered[7] = false;
            break;
        }
        double const sample = m_lfc_samples[m_lfc_position++];
        if (m_lfc_skip) {
            --m_lfc_skip;
        } else {
            mix += sample * (0.125 * m_volume[7] / 0x4000);
            break;
        }
    }
    return std::clamp<int32_t>(static_cast<int32_t>(mix), -32768, 32767);
}

void LeapsterSound::step_one_sample() {
    static constexpr double INTERP[4][16] = {
        { -0.0005094, +0.0025431, -0.0068394, +0.0143336, -0.0260942, +0.0440515, -0.0745725, +0.1565483, +0.9505791, -0.0801511, +0.0273811, -0.0095530, +0.0023707, +0.0001665, -0.0006333, +0.0003789 },
        { -0.0010008, +0.0042238, -0.0112934, +0.0245213, -0.0474114, +0.0872235, -0.1680786, +0.4713854, +0.7696265, -0.1867429, +0.0869947, -0.0441397, +0.0216283, -0.0095494, +0.0035005, -0.0008878 },
        { -0.0008878, +0.0035005, -0.0095494, +0.0216283, -0.0441397, +0.0869947, -0.1867429, +0.7696265, +0.4713854, -0.1680786, +0.0872235, -0.0474114, +0.0245213, -0.0112934, +0.0042238, -0.0010008 },
        { +0.0003789, -0.0006333, +0.0001665, +0.0023707, -0.0095530, +0.0273811, -0.0801511, +0.9505791, +0.1565483, -0.0745725, +0.0440515, -0.0260942, +0.0143336, -0.0068394, +0.0025431, -0.0005094 }
    };

    if (!m_legacy_phase) {
        std::copy_backward(m_legacy_history, m_legacy_history + 15, m_legacy_history + 16);
        m_legacy_history[0] = legacy_sample();
    }
    double interpolated = 0.0;
    for (int j = 0; j < 16; ++j)
        interpolated += INTERP[m_legacy_phase][j] * m_legacy_history[j];
    m_legacy_phase = (m_legacy_phase + 1) & 3;
    int32_t sample = std::clamp<int32_t>(static_cast<int32_t>(std::lround(interpolated)), -32768, 32767);

    if (m_pcm_control[0] & 1u)
        m_hw->write16(m_pcm_base[0] + m_pcm_position[0], static_cast<uint16_t>(sample));
    if (m_pcm_control[1] & 1u)
        sample = static_cast<int16_t>(m_hw->read16(m_pcm_base[1] + m_pcm_position[1]));

    for (int channel = 0; channel < 2; ++channel) {
        if (m_pcm_control[channel] & 1u) {
            uint32_t const half_samples = ((m_pcm_control[channel] >> 8) & 0x7fu) + 1u;
            uint32_t const total_bytes = half_samples * 4u;
            m_pcm_position[channel] = (m_pcm_position[channel] + 2u) % total_bytes;
            if (m_pcm_position[channel] == 0 || m_pcm_position[channel] == half_samples * 2u) {
                m_hw->pcm_irq_w(static_cast<uint8_t>(1u << channel));
            }
        }
    }

    if (m_audio_buffer.size() < 65536) {
        m_audio_buffer.push_back(static_cast<int16_t>(sample));
    }
}

void LeapsterSound::update_to_cycle(uint64_t cpu_cycle) {
    // 48,000,000 Hz CPU / 32,000 Hz audio = 1,500 cycles per 32 kHz audio sample
    while (cpu_cycle - m_last_sample_cycle >= 1500ULL) {
        m_last_sample_cycle += 1500ULL;
        step_one_sample();
    }
}

void LeapsterSound::drain_audio_samples(std::vector<int16_t>& out) {
    out.swap(m_audio_buffer);
    m_audio_buffer.clear();
}

// ============================================================================
// LeapsterHW Implementation
// ============================================================================

static void init_default_calibration(std::vector<uint8_t>& eep) {
    // 40-byte TouchscreenMPI calibration record:
    // +0x00: uint32_t version = 1
    // +0x04: uint16_t calW = 160, +0x06: uint16_t calH = 160
    // +0x08: int32_t div = 4, +0x0c: A = 1, +0x10: B = 0, +0x14: C = 0
    // +0x18: int32_t D = 0, +0x1c: E = 1, +0x20: F = 0
    // +0x24: uint16_t calCount = 1, +0x26: uint16_t pad = 0
    static const uint8_t cal_rec[41] = {
        0x01, 0x00, 0x00, 0x00,
        0xa0, 0x00, 0xa0, 0x00,
        0x04, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x00, 0x00,
        0xb7 // (~sum(cal_rec[0..39])) & 0xFF
    };
    if (eep.size() >= 0x60) {
        std::memcpy(&eep[0x00], cal_rec, 41);
        std::memcpy(&eep[0x30], cal_rec, 41);
    }
}

LeapsterHW::LeapsterHW()
    : m_bios(0x800000, 0),
      m_cart(0x800000, 0),
      m_ram(0x04000000, 0),
      m_vram(0x10000, 0),
      m_sys_eeprom(0x200, 0xff),
      m_cart_nvram(0x10000, 0xff),
      m_adc_fifo(ADC_FIFO_SIZE, 0)
{
    init_default_calibration(m_sys_eeprom);
    m_sound.set_hw(this);
    reset();
}

bool LeapsterHW::load_bios(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::fill(m_bios.begin(), m_bios.end(), 0);
    f.read(reinterpret_cast<char*>(m_bios.data()), m_bios.size());
    return f.gcount() > 0;
}

bool LeapsterHW::load_cart(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::fill(m_cart.begin(), m_cart.end(), 0);
    f.read(reinterpret_cast<char*>(m_cart.data()), m_cart.size());
    return f.gcount() > 0;
}

bool LeapsterHW::load_nvram(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        init_default_calibration(m_sys_eeprom);
        return false;
    }
    f.read(reinterpret_cast<char*>(m_sys_eeprom.data()), m_sys_eeprom.size());
    if (m_sys_eeprom[0x28] == 0xff && m_sys_eeprom[0x00] == 0xff) {
        init_default_calibration(m_sys_eeprom);
    }
    return f.gcount() == static_cast<std::streamsize>(m_sys_eeprom.size());
}

bool LeapsterHW::save_nvram(const std::string& path) const {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(m_sys_eeprom.data()), m_sys_eeprom.size());
    return f.good();
}

// Save file layout: "LSAV" magic (4) + version (4) + sys EEPROM (0x200) + cart EEPROM (0x10000)
static const char SAVE_MAGIC[4] = { 'L', 'S', 'A', 'V' };

bool LeapsterHW::load_save(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    char magic[4]{};
    uint32_t version = 0;
    f.read(magic, 4);
    f.read(reinterpret_cast<char*>(&version), 4);
    if (!f || std::memcmp(magic, SAVE_MAGIC, 4) != 0 || version != 1) return false;
    std::vector<uint8_t> sys(m_sys_eeprom.size()), cart(m_cart_nvram.size());
    f.read(reinterpret_cast<char*>(sys.data()), sys.size());
    f.read(reinterpret_cast<char*>(cart.data()), cart.size());
    if (!f) return false;
    m_sys_eeprom = sys;
    m_cart_nvram = cart;
    if (m_sys_eeprom[0x28] == 0xff && m_sys_eeprom[0x00] == 0xff) {
        init_default_calibration(m_sys_eeprom);
    }
    m_save_dirty = false;
    return true;
}

bool LeapsterHW::save_save(const std::string& path) {
    // Write to a temp file then atomically replace, so a crash never corrupts the save
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        uint32_t version = 1;
        f.write(SAVE_MAGIC, 4);
        f.write(reinterpret_cast<const char*>(&version), 4);
        f.write(reinterpret_cast<const char*>(m_sys_eeprom.data()), m_sys_eeprom.size());
        f.write(reinterpret_cast<const char*>(m_cart_nvram.data()), m_cart_nvram.size());
        if (!f.good()) return false;
    }
    std::remove(path.c_str());
    if (std::rename(tmp.c_str(), path.c_str()) != 0) return false;
    m_save_dirty = false;
    return true;
}

void LeapsterHW::reset() {
    std::fill(m_ram.begin(), m_ram.end(), 0);
    std::fill(m_vram.begin(), m_vram.end(), 0);

    m_1a_pointer = 0;
    m_int_fired_flags = 0;
    m_int_enable = 0;
    std::fill_n(m_1a_data, 0x800, 0);

    for (int i = 0; i < 3; i++) {
        m_timer_ticks[i] = 0;
        m_timer_control[i] = 0;
        m_timer_max[i] = 0xffffffffu;
        m_timer_reset_cycle[i] = 0;
        m_timer_overflow_cycle[i] = 0xffffffffULL * 3ULL;
    }

    m_display_format = 0;
    m_display_stride = 0;
    m_framebuffer_base = 0;

    m_dma_src_addr = 0;
    m_dma_scanline_count = 0;
    m_dma_start_offset = 0;
    m_dma_stride = 0;
    m_dma_count = 0;

    std::fill_n(m_adc_channel_control, 4, 0);
    m_adc_timer_enabled = false;
    m_adc_next_cycle = 0xffffffffffffffffULL;

    m_adc_fifo_base = 0;
    m_adc_fifo_head = 0;
    m_adc_fifo_empty = true;

    m_touchscreen_initted = false;
    m_released_counter = 30;
    m_current_eeprom_command = 0;
    m_clock_div = 0;

    m_sound.reset();
    recompute_next_event();
}

void LeapsterHW::fire_adc_interrupt() {
    m_int_fired_flags |= 0x100u;
    if (m_cpu) m_cpu->set_irq_line(0x10, true);
}

void LeapsterHW::adc_fifo_push(int channel, int data) {
    if (m_adc_fifo_base == m_adc_fifo_head && !m_adc_fifo_empty) {
        return;
    }
    m_adc_fifo[m_adc_fifo_head] = (static_cast<uint32_t>(channel) << 16) | (static_cast<uint32_t>(data) << 5);
    m_adc_fifo_head = (m_adc_fifo_head + 1) % ADC_FIFO_SIZE;
    m_adc_fifo_empty = false;
}

uint32_t LeapsterHW::adc_fifo_pop() {
    if (m_adc_fifo_empty) {
        return 0;
    }
    uint32_t ret = m_adc_fifo[m_adc_fifo_base];
    m_adc_fifo_base = (m_adc_fifo_base + 1) % ADC_FIFO_SIZE;
    m_adc_fifo_empty = (m_adc_fifo_head == m_adc_fifo_base);
    return ret;
}

void LeapsterHW::pcm_irq_w(uint8_t data) {
    m_int_fired_flags |= static_cast<uint32_t>(data) << 20;
    update_pcm_irq();
}

void LeapsterHW::update_pcm_irq() {
    if (m_cpu) {
        m_cpu->set_irq_line(0x13, (m_int_fired_flags & m_int_enable & 0x00300000u) != 0);
    }
}

void LeapsterHW::recompute_next_event() {
    uint64_t next_c = m_sound.next_sample_cycle();
    for (int i = 0; i < 3; i++) {
        if (m_timer_overflow_cycle[i] < next_c)
            next_c = m_timer_overflow_cycle[i];
    }
    if (m_adc_timer_enabled && m_adc_next_cycle < next_c)
        next_c = m_adc_next_cycle;
    m_next_event_cycle = next_c;
}

void LeapsterHW::tick_hardware(uint64_t cpu_cycle) {
    for (int i = 0; i < 3; i++) {
        if (cpu_cycle >= m_timer_overflow_cycle[i]) {
            m_timer_ticks[i] = 0;
            m_timer_reset_cycle[i] = m_timer_overflow_cycle[i];
            m_timer_overflow_cycle[i] = m_timer_reset_cycle[i] + static_cast<uint64_t>(m_timer_max[i]) * 3ULL;
            if (m_timer_control[i] & 1u) {
                if (m_cpu) m_cpu->set_irq_line(TIMER_IRQS[i], true);
            }
        }
    }

    if (m_adc_timer_enabled && cpu_cycle >= m_adc_next_cycle) {
        uint16_t pressure = m_touch_down ? 0x000u : 0x7ffu;
        if (m_touch_down) m_released_counter = 0;

        for (int g = 0; g < 2; g++) {
            adc_fifo_push(0, pressure);
            adc_fifo_push(0, pressure);
            adc_fifo_push(0, m_touch_y);
            adc_fifo_push(0, m_touch_x);
            adc_fifo_push(0, pressure);
            adc_fifo_push(0, pressure);
        }
        fire_adc_interrupt();
        m_adc_next_cycle += 800000ULL; // 60 Hz at 48 MHz CPU
    }

    m_sound.update_to_cycle(cpu_cycle);
    recompute_next_event();
}

uint32_t LeapsterHW::read_aux_io(uint32_t reg) {
    (void)reg;
    return 0;
}

void LeapsterHW::write_aux_io(uint32_t reg, uint32_t val) {
    if (reg == 0x01a) {
        m_1a_data[m_1a_pointer & 0x7ff] = static_cast<uint16_t>(val);
        m_1a_pointer++;
    }
}

uint32_t LeapsterHW::io_read32(uint32_t addr) {
    uint64_t cur_cycle = m_cpu ? m_cpu->total_cycles : 0;

    if (addr >= 0x01800030u && addr <= 0x0180003fu) {
        uint32_t offset = (addr - 0x01800030u) >> 2;
        if (offset == 2) {
            uint16_t eeprom_address = static_cast<uint16_t>(m_current_eeprom_command >> 16);
            if (((m_current_eeprom_command >> 8) & 0xffu) == 0x26u)
                return m_sys_eeprom[eeprom_address & 0x1ffu];
            else
                return m_cart_nvram[eeprom_address];
        }
        return 0;
    }

    if (addr == 0x0180004cu) {
        return (0xffffffffu & ~0xb703e380u) | m_buttons_state;
    }

    if (addr == 0x01800080u) {
        return m_int_fired_flags | 0x80u;
    }
    if (addr == 0x01800084u) {
        return m_int_enable;
    }

    if (addr >= 0x01800090u && addr <= 0x018000abu) {
        uint32_t offset = (addr - 0x01800090u) >> 2;
        switch (offset) {
            case 0:
            case 1:
            case 2:
            case 3:
                return m_adc_channel_control[offset];
            case 4:
                return adc_fifo_pop();
            case 6:
                return m_adc_fifo_empty ? 0x100u : 0u;
            default:
                return 0;
        }
    }

    if (addr >= 0x01801000u && addr <= 0x0180101bu) {
        return 0;
    }

    if (addr == 0x01802078u) {
        m_sound.update_to_cycle(cur_cycle);
        return m_sound.get_triggered_voices();
    }

    if (addr >= 0x01803000u && addr <= 0x0180300fu) {
        m_sound.update_to_cycle(cur_cycle);
        return m_sound.pcm_r((addr - 0x01803000u) >> 2);
    }

    if (addr >= 0x01808084u && addr <= 0x0180809bu) {
        uint32_t offset = (addr - 0x01808084u) >> 2;
        switch (offset) {
            case 1: return m_framebuffer_base;
            case 2: return m_display_stride;
            case 3: return m_display_format;
            default: return 0;
        }
    }

    if (addr >= 0x01808800u && addr <= 0x0180881bu) {
        return 0;
    }

    if (addr == 0x01809004u) {
        return 0x63ffbfffu | 0x4000u; // Cart present (bit 26 = 0), Force Calibration Off (0x4000)
    }
    if (addr == 0x01809008u) {
        return m_clock_div;
    }

    if (addr == 0x0180b000u) return 0x00000000u;
    if (addr == 0x0180b004u) return 0xffffffffu;
    if (addr == 0x0180b008u) return 0x00000001u;

    if (addr == 0x0180d514u) {
        return 0x000000a0u;
    }

    if (addr >= 0x0180d000u && addr <= 0x0180d8ffu) {
        uint32_t offset = addr - 0x0180d000u;
        int index = (offset >> 10) & 3;
        if (index == 0) offset -= 0x84u;
        switch ((offset >> 2) & 3) {
            case 0: {
                uint64_t elapsed_ticks = (cur_cycle - m_timer_reset_cycle[index]) / 3ULL;
                return m_timer_ticks[index] + static_cast<uint32_t>(elapsed_ticks);
            }
            case 1:
                return m_timer_control[index];
            case 2:
                return m_timer_max[index];
            default:
                return 0;
        }
    }

    return 0;
}

void LeapsterHW::io_write32(uint32_t addr, uint32_t data, uint32_t mem_mask) {
    uint64_t cur_cycle = m_cpu ? m_cpu->total_cycles : 0;

    if (addr >= 0x01800030u && addr <= 0x0180003fu) {
        uint32_t offset = (addr - 0x01800030u) >> 2;
        if (offset == 0) {
            m_current_eeprom_command = data;
        } else if (offset == 1 && data == 2) {
            uint16_t eeprom_address = static_cast<uint16_t>(m_current_eeprom_command >> 16);
            uint8_t eeprom_data = static_cast<uint8_t>(m_current_eeprom_command & 0xffu);
            uint8_t& cell = (((m_current_eeprom_command >> 8) & 0xffu) == 0x26u)
                ? m_sys_eeprom[eeprom_address & 0x1ffu]
                : m_cart_nvram[eeprom_address];
            if (cell != eeprom_data) {
                cell = eeprom_data;
                m_save_dirty = true;
                m_last_save_write_cycle = cur_cycle;
            }
        }
        return;
    }

    if (addr == 0x01800080u) {
        m_int_fired_flags &= ~data;
        update_pcm_irq();
        return;
    }
    if (addr == 0x01800084u) {
        m_int_enable = (m_int_enable & ~mem_mask) | (data & mem_mask);
        update_pcm_irq();
        return;
    }

    if (addr >= 0x01800090u && addr <= 0x018000abu) {
        uint32_t offset = (addr - 0x01800090u) >> 2;
        if (offset == 0) {
            if (data & 0x8000u) {
                m_adc_timer_enabled = true;
                if (!m_touchscreen_initted) {
                    fire_adc_interrupt();
                    for (int i = 0; i < 17; i++) {
                        adc_fifo_push(0, 0);
                    }
                    m_touchscreen_initted = true;
                    m_adc_next_cycle = cur_cycle + 800000ULL;
                }
            } else {
                m_adc_timer_enabled = false;
            }
            recompute_next_event();
        }
        if (offset < 4) {
            m_adc_channel_control[offset] = data;
        }
        return;
    }

    if (addr == 0x01802070u) {
        m_sound.update_to_cycle(cur_cycle);
        if (m_cpu) m_cpu->set_irq_line(0x1d, true);
        m_sound.do_voice_command(static_cast<uint8_t>(data >> 3), static_cast<uint8_t>(data & 7u));
        return;
    }

    if (addr >= 0x018020e0u && addr <= 0x018020e7u) {
        m_sound.update_to_cycle(cur_cycle);
        m_sound.lfc_codebook_w((addr - 0x018020e0u) >> 1, static_cast<uint16_t>(data & 0xffffu));
        return;
    }

    if (addr >= 0x01803000u && addr <= 0x0180300fu) {
        m_sound.update_to_cycle(cur_cycle);
        m_sound.pcm_w((addr - 0x01803000u) >> 2, data, mem_mask);
        return;
    }

    if (addr >= 0x01804000u && addr <= 0x01804fffu) {
        m_sound.update_to_cycle(cur_cycle);
        uint32_t hw_off = (addr - 0x01804000u) >> 1;
        if (mem_mask & 0x0000ffffu)
            m_sound.map_w(hw_off, static_cast<uint16_t>(data & 0xffffu));
        if (mem_mask & 0xffff0000u)
            m_sound.map_w(hw_off + 1, static_cast<uint16_t>(data >> 16));
        return;
    }

    if (addr >= 0x01808084u && addr <= 0x0180809bu) {
        uint32_t offset = (addr - 0x01808084u) >> 2;
        switch (offset) {
            case 1: m_framebuffer_base = static_cast<uint16_t>(data); break;
            case 2: m_display_stride = data; break;
            case 3: m_display_format = data; break;
            default: break;
        }
        return;
    }

    if (addr >= 0x01808800u && addr <= 0x0180881bu) {
        uint32_t offset = (addr - 0x01808800u) >> 2;
        switch (offset) {
            case 0:
                if (data == 0x1bu) {
                    uint32_t dmaDst = 0x03000000u + m_framebuffer_base + m_dma_start_offset;
                    uint32_t dmaSrc = m_dma_src_addr;
                    for (uint32_t i = 0; i < m_dma_scanline_count; i++) {
                        for (uint32_t j = 0; j < m_dma_stride; j++) {
                            write32(dmaDst, read32(dmaSrc));
                            dmaDst += 4;
                            dmaSrc += 4;
                        }
                    }
                    m_dma_count++;
                    if (m_cpu) m_cpu->set_irq_line(0x12, true);
                }
                break;
            case 1: m_dma_src_addr = data; break;
            case 2: m_dma_stride = data; break;
            case 3: m_dma_scanline_count = data; break;
            case 4: m_dma_start_offset = data; break;
            default: break;
        }
        return;
    }

    if (addr == 0x01809008u) {
        m_clock_div = data;
        return;
    }

    if (addr >= 0x0180d000u && addr <= 0x0180d8ffu) {
        uint32_t offset = addr - 0x0180d000u;
        if (offset == 0x0510u) {
            return;
        }
        if (offset == 0x0514u) {
            if (data == 0x44u) {
                if (m_cpu) m_cpu->set_irq_line(0x1b, true);
            }
            return;
        }
        if (offset & 0x0300u) {
            return;
        }
        int index = (offset >> 10) & 3;
        if (index == 0) offset -= 0x84u;

        switch ((offset >> 2) & 3) {
            case 0: {
                m_timer_ticks[index] = data;
                uint32_t ticks_until_overflow = (data >= m_timer_max[index]) ? 0u : (m_timer_max[index] - data);
                m_timer_reset_cycle[index] = cur_cycle;
                m_timer_overflow_cycle[index] = cur_cycle + static_cast<uint64_t>(ticks_until_overflow) * 3ULL;
                recompute_next_event();
                break;
            }
            case 1:
                m_timer_control[index] = data;
                break;
            case 2: {
                m_timer_max[index] = data;
                uint64_t elapsed_ticks = (cur_cycle - m_timer_reset_cycle[index]) / 3ULL;
                m_timer_ticks[index] += static_cast<uint32_t>(elapsed_ticks);
                uint32_t ticks_until_overflow = (m_timer_ticks[index] >= data) ? 0u : (data - m_timer_ticks[index]);
                m_timer_reset_cycle[index] = cur_cycle;
                m_timer_overflow_cycle[index] = cur_cycle + static_cast<uint64_t>(ticks_until_overflow) * 3ULL;
                recompute_next_event();
                break;
            }
        }
        return;
    }
}

uint8_t LeapsterHW::read8(uint32_t addr) {
    if (addr < 0x00800000u) return m_bios[addr];
    if (addr >= 0x40000000u && addr < 0x40800000u) return m_bios[addr - 0x40000000u];
    if (addr >= 0x80000000u && addr < 0x80800000u) return m_cart[addr - 0x80000000u];
    if (addr >= 0x3c000000u && addr <= 0x3fffffffu) return m_ram[addr - 0x3c000000u];
    if (addr >= 0x03000000u && addr <= 0x0300ffffu) return m_vram[addr - 0x03000000u];
    if (addr >= 0x01800000u && addr <= 0x0180ffffu) {
        uint32_t w = io_read32(addr & ~3u);
        return static_cast<uint8_t>(w >> ((addr & 3u) * 8));
    }
    return 0;
}

uint16_t LeapsterHW::read16(uint32_t addr) {
    addr &= ~1u;
    if (addr < 0x00800000u) {
        uint16_t v; std::memcpy(&v, &m_bios[addr], 2); return v;
    }
    if (addr >= 0x40000000u && addr < 0x40800000u) {
        uint16_t v; std::memcpy(&v, &m_bios[addr - 0x40000000u], 2); return v;
    }
    if (addr >= 0x80000000u && addr < 0x80800000u) {
        uint16_t v; std::memcpy(&v, &m_cart[addr - 0x80000000u], 2); return v;
    }
    if (addr >= 0x3c000000u && addr <= 0x3fffffffu) {
        uint16_t v; std::memcpy(&v, &m_ram[addr - 0x3c000000u], 2); return v;
    }
    if (addr >= 0x03000000u && addr <= 0x0300ffffu) {
        uint16_t v; std::memcpy(&v, &m_vram[addr - 0x03000000u], 2); return v;
    }
    if (addr >= 0x01800000u && addr <= 0x0180ffffu) {
        uint32_t w = io_read32(addr & ~3u);
        return static_cast<uint16_t>(w >> ((addr & 2u) * 8));
    }
    return 0;
}

uint32_t LeapsterHW::read32(uint32_t addr) {
    addr &= ~3u;
    if (addr < 0x00800000u) {
        uint32_t v; std::memcpy(&v, &m_bios[addr], 4); return v;
    }
    if (addr >= 0x40000000u && addr < 0x40800000u) {
        uint32_t v; std::memcpy(&v, &m_bios[addr - 0x40000000u], 4); return v;
    }
    if (addr >= 0x80000000u && addr < 0x80800000u) {
        uint32_t v; std::memcpy(&v, &m_cart[addr - 0x80000000u], 4); return v;
    }
    if (addr >= 0x3c000000u && addr <= 0x3fffffffu) {
        uint32_t v; std::memcpy(&v, &m_ram[addr - 0x3c000000u], 4); return v;
    }
    if (addr >= 0x03000000u && addr <= 0x0300ffffu) {
        uint32_t v; std::memcpy(&v, &m_vram[addr - 0x03000000u], 4); return v;
    }
    if (addr >= 0x01800000u && addr <= 0x0180ffffu) {
        return io_read32(addr);
    }
    return 0;
}

void LeapsterHW::write8(uint32_t addr, uint8_t val) {
    if (addr >= 0x3c000000u && addr <= 0x3fffffffu) {
        m_ram[addr - 0x3c000000u] = val;
        return;
    }
    if (addr >= 0x03000000u && addr <= 0x0300ffffu) {
        m_vram[addr - 0x03000000u] = val;
        return;
    }
    if (addr >= 0x01800000u && addr <= 0x0180ffffu) {
        uint32_t shift = (addr & 3u) * 8;
        io_write32(addr & ~3u, static_cast<uint32_t>(val) << shift, 0xffu << shift);
    }
}

void LeapsterHW::write16(uint32_t addr, uint16_t val) {
    addr &= ~1u;
    if (addr >= 0x3c000000u && addr <= 0x3fffffffu) {
        std::memcpy(&m_ram[addr - 0x3c000000u], &val, 2);
        return;
    }
    if (addr >= 0x03000000u && addr <= 0x0300ffffu) {
        std::memcpy(&m_vram[addr - 0x03000000u], &val, 2);
        return;
    }
    if (addr >= 0x01804000u && addr <= 0x01804fffu) {
        m_sound.update_to_cycle(m_cpu ? m_cpu->total_cycles : 0);
        m_sound.map_w((addr - 0x01804000u) >> 1, val);
        return;
    }
    if (addr >= 0x018020e0u && addr <= 0x018020e7u) {
        m_sound.update_to_cycle(m_cpu ? m_cpu->total_cycles : 0);
        m_sound.lfc_codebook_w((addr - 0x018020e0u) >> 1, val);
        return;
    }
    if (addr >= 0x01800000u && addr <= 0x0180ffffu) {
        uint32_t shift = (addr & 2u) * 8;
        io_write32(addr & ~3u, static_cast<uint32_t>(val) << shift, 0xffffu << shift);
    }
}

void LeapsterHW::write32(uint32_t addr, uint32_t val) {
    addr &= ~3u;
    if (addr >= 0x3c000000u && addr <= 0x3fffffffu) {
        std::memcpy(&m_ram[addr - 0x3c000000u], &val, 4);
        return;
    }
    if (addr >= 0x03000000u && addr <= 0x0300ffffu) {
        std::memcpy(&m_vram[addr - 0x03000000u], &val, 4);
        return;
    }
    if (addr >= 0x01800000u && addr <= 0x0180ffffu) {
        io_write32(addr, val, 0xffffffffu);
    }
}

static inline uint32_t expand4(uint32_t v4) {
    v4 &= 0xfu;
    return (v4 << 4) | v4;
}

void LeapsterHW::render_frame(uint32_t* out_argb32) {
    uint32_t mode = m_display_format & 0x7fffffffu;
    if (!(m_display_format & 0x80000000u) || (mode != 4 && mode != 3)) {
        std::fill_n(out_argb32, 160 * 160, 0xff000000u);
        return;
    }

    if (mode == 4) {
        for (int y = 0; y < 160; y++) {
            for (int x = 0; x < 160; x++) {
                uint32_t off = (m_framebuffer_base + y * m_display_stride + (x >> 1) * 3) & 0xffffu;
                uint8_t byte1 = m_vram[(off + 1) & 0xffffu];
                uint32_t r, g, b;
                if (x & 1) {
                    uint8_t byte2 = m_vram[(off + 2) & 0xffffu];
                    r = expand4(byte1 & 0x0fu);
                    g = expand4(byte2 >> 4);
                    b = expand4(byte2 & 0x0fu);
                } else {
                    uint8_t byte0 = m_vram[off];
                    r = expand4(byte1 >> 4);
                    g = expand4(byte0 >> 4);
                    b = expand4(byte0 & 0x0fu);
                }
                out_argb32[y * 160 + x] = 0xff000000u | (r << 16) | (g << 8) | b;
            }
        }
    } else if (mode == 3) {
        for (int y = 0; y < 160; y++) {
            for (int x = 0; x < 160; x++) {
                uint32_t off = (m_framebuffer_base + y * m_display_stride + x) & 0xffffu;
                uint8_t byte = m_vram[off];
                uint32_t r3 = (byte >> 5) & 7u;
                uint32_t g3 = (byte >> 2) & 7u;
                uint32_t b2 = byte & 3u;
                uint32_t r = (r3 << 5) | (r3 << 2) | (r3 >> 1);
                uint32_t g = (g3 << 5) | (g3 << 2) | (g3 >> 1);
                uint32_t b = (b2 << 6) | (b2 << 4) | (b2 << 2) | b2;
                out_argb32[y * 160 + x] = 0xff000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
}

void LeapsterHW::set_touch_raw(uint16_t adc_x, uint16_t adc_y, bool touching) {
    m_touch_x = adc_x;
    m_touch_y = adc_y;
    m_touch_down = touching;
}

void LeapsterHW::set_touch_screen(int screen_x, int screen_y, bool touching) {
    screen_x = std::clamp(screen_x, 0, 159);
    screen_y = std::clamp(screen_y, 0, 159);
    // With calibrated EEPROM (calW=160, calH=160, div=4, A=1, E=1) and BIOS >>1 shift,
    // ADC value = screen_coord * 8 yields exact 1:1 pixel coordinates [0..159].
    uint16_t ax = static_cast<uint16_t>(screen_x * 8);
    uint16_t ay = static_cast<uint16_t>(screen_y * 8);
    set_touch_raw(ax, ay, touching);
}
