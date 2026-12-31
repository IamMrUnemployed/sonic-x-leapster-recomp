#ifndef LEAPSTER_HW_H
#define LEAPSTER_HW_H

#include <cstdint>
#include <vector>
#include <string>

struct ArcCpu;

class LeapsterSound {
public:
    LeapsterSound();
    void reset();
    void set_hw(class LeapsterHW* hw) { m_hw = hw; }

    void do_voice_command(uint8_t command, uint8_t voice);
    uint8_t get_triggered_voices();
    uint32_t pcm_r(uint32_t offset);
    void pcm_w(uint32_t offset, uint32_t data, uint32_t mem_mask = 0xffffffffu);
    void lfc_codebook_w(uint32_t offset, uint16_t data);
    void map_w(uint32_t offset_halfwords, uint16_t value);

    // Advance sound stream to current CPU cycle (48 MHz CPU -> 32 kHz stream = 1500 cycles/sample)
    void update_to_cycle(uint64_t cpu_cycle);
    uint64_t next_sample_cycle() const { return m_last_sample_cycle + 1500ULL; }

    // Pop generated 32 kHz mono 16-bit PCM samples for PC audio output
    void drain_audio_samples(std::vector<int16_t>& out);

private:
    void step_one_sample();
    void lfc_start();
    bool lfc_frame();
    uint16_t lfc_read_word();
    double lfc_table(uint32_t offset);
    void lfc_excitation(double* samples, bool voiced);
    void lfc_synth(double* samples);
    int32_t legacy_sample();

    static int16_t conv_alaw_sample(uint8_t raw_sample);

    class LeapsterHW* m_hw = nullptr;
    uint64_t m_last_sample_cycle = 0;

    uint32_t m_pcm_control[2]{};
    uint32_t m_pcm_base[2]{};
    uint32_t m_pcm_position[2]{};
    uint64_t m_pcm_next_irq_cycle[2]{};
    uint64_t m_pcm_period_cycles[2]{};
    bool m_pcm_timer_active[2]{};

    int32_t m_legacy_history[16]{};
    uint8_t m_legacy_phase = 0;

    uint32_t m_lfc_codebook_page = 0;
    uint32_t m_lfc_pointer = 0;
    uint16_t m_lfc_mode = 0;
    uint16_t m_lfc_flags = 0;
    uint16_t m_lfc_position = 0;
    uint16_t m_lfc_skip = 0;
    uint8_t m_lfc_end = 0;
    double m_lfc_coeff[2][10]{};
    double m_lfc_history[10]{};
    double m_lfc_samples[192]{};

    uint32_t m_data_source_start[8]{};
    uint32_t m_data_source_end[8]{};
    uint16_t m_volume[8]{};
    uint16_t m_pitch[5]{};

    bool m_channel_triggered[8]{};
    float m_channel_dx[8]{};
    float m_channel_index[8]{};

    std::vector<int16_t> m_audio_buffer;
};

class LeapsterHW {
public:
    LeapsterHW();
    ~LeapsterHW() = default;

    void load_system(const void* data, size_t size);
    bool load_cart(const std::string& path);
    bool load_nvram(const std::string& path);
    bool save_nvram(const std::string& path) const;

    // Persistent game save: system EEPROM (512 B) + cartridge EEPROM (64 KB)
    bool load_save(const std::string& path);
    bool save_save(const std::string& path);
    bool save_dirty() const { return m_save_dirty; }
    uint64_t last_save_write_cycle() const { return m_last_save_write_cycle; }

    void attach_cpu(ArcCpu* cpu) { m_cpu = cpu; }
    void reset();

    // Memory bus access (aligned by caller or inside read/write)
    uint8_t  read8(uint32_t addr);
    uint16_t read16(uint32_t addr);
    uint32_t read32(uint32_t addr);

    void write8(uint32_t addr, uint8_t val);
    void write16(uint32_t addr, uint16_t val);
    void write32(uint32_t addr, uint32_t val);

    // AUX I/O extensions (0x10, 0x11, 0x1a, 0x1b, 0x47, 0x48, 0x4b)
    uint32_t read_aux_io(uint32_t reg);
    void write_aux_io(uint32_t reg, uint32_t val);

    // Hardware timer / event step called after each instruction (or against next_event_cycle)
    uint64_t next_event_cycle() const { return m_next_event_cycle; }
    void tick_hardware(uint64_t cpu_cycle);
    void recompute_next_event();

    // Render current 160x160 screen into 32-bit XRGB8888 buffer (160*160 dwords)
    void render_frame(uint32_t* out_argb32);

    // Input state setters (for PC frontend)
    // Button mask bits (1 = released, 0 = pressed for active-low buttons):
    //   Right: 0x00000080, Down: 0x00000100, Left: 0x00000200, Up: 0x80000000
    //   B:     0x00002000, A:    0x00004000, Pause:0x04000000, Hint: 0x10000000, Home: 0x20000000
    void set_buttons(uint32_t active_low_mask) { m_buttons_state = active_low_mask; }
    uint32_t get_buttons() const { return m_buttons_state; }

    // Stylus / Touch input: screen_x, screen_y in [0..159], touching = true/false
    void set_touch_screen(int screen_x, int screen_y, bool touching);
    void set_touch_raw(uint16_t adc_x, uint16_t adc_y, bool touching);

    void pcm_irq_w(uint8_t data);

    LeapsterSound& sound() { return m_sound; }
    const uint8_t* bios_ptr() const { return m_bios.data(); }
    const uint8_t* cart_ptr() const { return m_cart.data(); }
    uint8_t* ram_ptr() { return m_ram.data(); }
    uint8_t* vram_ptr() { return m_vram.data(); }

    uint32_t framebuffer_base() const { return m_framebuffer_base; }
    uint32_t display_format() const { return m_display_format; }
    uint32_t display_stride() const { return m_display_stride; }
    uint32_t dma_count() const { return m_dma_count; }

private:
    void fire_adc_interrupt();
    void adc_fifo_push(int channel, int data);
    uint32_t adc_fifo_pop();
    void update_pcm_irq();

    uint32_t io_read32(uint32_t addr);
    void io_write32(uint32_t addr, uint32_t val, uint32_t mem_mask = 0xffffffffu);

    ArcCpu* m_cpu = nullptr;
    LeapsterSound m_sound;

    std::vector<uint8_t> m_bios;       // 8 MB region (2 MB mirrored)
    std::vector<uint8_t> m_cart;       // 8 MB cartridge ROM
    std::vector<uint8_t> m_ram;        // 64 MB RAM at 0x3c000000 - 0x3fffffff
    std::vector<uint8_t> m_vram;       // 64 KB VRAM at 0x03000000 - 0x0300ffff
    std::vector<uint8_t> m_sys_eeprom; // 512 bytes system EEPROM
    std::vector<uint8_t> m_cart_nvram; // 64 KB cartridge NVRAM

    uint16_t m_1a_data[0x800]{};
    int m_1a_pointer = 0;

    // 3 Hardware timers at 16 MHz (1 tick = 3 CPU instructions at 48 MHz)
    uint32_t m_timer_ticks[3]{};
    uint32_t m_timer_control[3]{};
    uint32_t m_timer_max[3]{};
    uint64_t m_timer_reset_cycle[3]{};
    uint64_t m_timer_overflow_cycle[3]{};
    static constexpr int TIMER_IRQS[3] = { 0x19, 0x1a, 0x1e };

    // LCD & DMA
    uint16_t m_framebuffer_base = 0;
    uint32_t m_display_format = 0;
    uint32_t m_display_stride = 0;
    uint32_t m_dma_src_addr = 0;
    uint32_t m_dma_scanline_count = 0;
    uint32_t m_dma_start_offset = 0;
    uint32_t m_dma_stride = 0;
    uint32_t m_dma_count = 0;

    uint32_t m_clock_div = 0;

    // ADC & Touchscreen
    uint32_t m_adc_channel_control[4]{};
    static constexpr int ADC_FIFO_SIZE = 0x10000;
    std::vector<uint32_t> m_adc_fifo;
    uint32_t m_adc_fifo_base = 0;
    uint32_t m_adc_fifo_head = 0;
    bool m_adc_fifo_empty = true;
    bool m_touchscreen_initted = false;
    bool m_adc_timer_enabled = false;
    uint64_t m_adc_next_cycle = 0;
    uint32_t m_released_counter = 30;

    uint32_t m_int_fired_flags = 0;
    uint32_t m_int_enable = 0;
    uint32_t m_current_eeprom_command = 0;

    // Inputs
    uint32_t m_buttons_state = 0xb703e380u; // all active-low buttons released
    uint16_t m_touch_x = 0x3df;
    uint16_t m_touch_y = 0x3df;
    bool m_touch_down = false;

    uint64_t m_next_event_cycle = 0xffffffffffffffffULL;

    bool m_save_dirty = false;
    uint64_t m_last_save_write_cycle = 0;
};

#endif // LEAPSTER_HW_H
