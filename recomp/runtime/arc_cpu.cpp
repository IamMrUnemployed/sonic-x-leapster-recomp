#include "arc_cpu.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

static inline uint32_t bitswap3(uint32_t val, int b2, int b1, int b0) {
    return (((val >> b2) & 1u) << 2) | (((val >> b1) & 1u) << 1) | ((val >> b0) & 1u);
}

void ArcCpu::reset(LeapsterHW* hardware) {
    hw = hardware;
    int_vector_base = 0x40000000u;
    pc = int_vector_base;

    std::memset(regs, 0, sizeof(regs));
    regs[REG_PCL] = pc & 0xfffffffcu;

    std::memset(xy_aux, 0, sizeof(xy_aux));
    std::memset(xy_mem, 0, sizeof(xy_mem));
    macmode = 0;
    mac_acc[0] = mac_acc[1] = 0;

    delayactive = false;
    delaylinks = false;
    delayjump = 0;
    pending_ints = 0;

    status32 = 0;
    status32_l1 = 0;
    status32_l2 = 0;
    debug_reg = 0;

    lp_start = 0;
    lp_end = 0;
    aux_irq_lv12 = 0;
    aux_irq_lev = 0x000000c0u;
    aux_irq_hint = 0;

    allow_loop_check = true;
    std::memset(timer, 0, sizeof(timer));
    total_cycles = 0;
    last_irq_taken = 0xffffffffu;
}

void ArcCpu::set_irq_line(int irqline, bool asserted) {
    if (asserted)
        pending_ints |= (1u << irqline);
    else
        pending_ints &= ~(1u << irqline);
}

void ArcCpu::check_interrupts() {
    if (!pending_ints) return;

    static constexpr int RELATIVE_PRIORITY[0x20] = {
        0x00, 0x01, 0x02, 0x07, 0x06, 0x1f, 0x1e, 0x1d,
        0x1c, 0x1b, 0x1a, 0x19, 0x18, 0x17, 0x16, 0x15,
        0x14, 0x13, 0x12, 0x11, 0x10, 0x0f, 0x0e, 0x0d,
        0x0c, 0x0b, 0x0a, 0x09, 0x08, 0x05, 0x04, 0x03
    };

    uint32_t level_masked_ints = 0;
    if ((status32 & STATUS32_E2) && (pending_ints & aux_irq_lev) != 0) {
        level_masked_ints = pending_ints & aux_irq_lev;
        regs[REG_ILINK2] = pc;
        status32_l2 = status32;
        status32 &= 0xfffffff9u;
        aux_irq_lv12 |= 0x00000002u;
    } else if ((status32 & STATUS32_E1) && (pending_ints & ~aux_irq_lev) != 0) {
        level_masked_ints = pending_ints & ~aux_irq_lev;
        regs[REG_ILINK1] = pc;
        status32_l1 = status32;
        status32 &= 0xfffffffdu;
        aux_irq_lv12 |= 0x00000001u;
    } else {
        return;
    }

    uint32_t priority_adjusted_ints =
        (bitswap3(level_masked_ints, 0, 1, 2) << 29) |
        (((level_masked_ints >> 6) & 0x3u) << 27) |
        (((level_masked_ints >> 8) & 0xffffffu) << 3) |
        ((level_masked_ints >> 3) & 0x7u);

    int vector = RELATIVE_PRIORITY[std::countl_zero(priority_adjusted_ints)];
    last_irq_taken = static_cast<uint32_t>(vector);

    pc = int_vector_base + static_cast<uint32_t>(vector * 8);
    regs[REG_PCL] = pc & 0xfffffffcu;
    allow_loop_check = false;
    pending_ints &= ~(1u << vector);
    debug_reg &= ~(1u << 23); // clear ZZ
}

uint32_t ArcCpu::read_aux(uint32_t reg) {
    if (reg >= 0x80 && reg <= 0x9f)
        return dsp_aux_r(reg - 0x80);

    switch (reg) {
        case 0x002: return lp_start & 0xfffffffeu;
        case 0x003: return lp_end & 0xfffffffeu;
        case 0x00a: return status32;
        case 0x00b: return status32_l1;
        case 0x00c: return status32_l2;
        case 0x021: return timer[0][0];
        case 0x022: return timer[0][1];
        case 0x023: return timer[0][2];
        case 0x025: return int_vector_base & 0xfffffc00u;
        case 0x041: return macmode;
        case 0x043: return aux_irq_lv12;
        case 0x100: return timer[1][0];
        case 0x101: return timer[1][1];
        case 0x102: return timer[1][2];
        case 0x200: return 0; // MAME arcompact_auxreg200_AUX_IRQ_LVL_r returns 0
        case 0x201: return aux_irq_hint;
        case 0x010:
        case 0x011:
        case 0x01a:
        case 0x01b:
        case 0x047:
        case 0x048:
        case 0x04b:
            return hw->read_aux_io(reg);
        default:
            return 0;
    }
}

void ArcCpu::write_aux(uint32_t reg, uint32_t val) {
    if (reg >= 0x80 && reg <= 0x9f) {
        dsp_aux_w(reg - 0x80, val);
        return;
    }

    switch (reg) {
        case 0x002: lp_start = val & 0xfffffffeu; break;
        case 0x003: lp_end = val & 0xfffffffeu; break;
        case 0x00b: status32_l1 = val; break;
        case 0x00c: status32_l2 = val; break;
        case 0x012: regs[REG_MHI] = val; break;
        case 0x021: timer[0][0] = val; break;
        case 0x022: timer[0][1] = val; break;
        case 0x023: timer[0][2] = val; break;
        case 0x025: int_vector_base = val & 0xfffffc00u; break;
        case 0x041:
            macmode = (macmode & ((val & 2u) ? 0u : 0x120u)) | (val & ~0x122u);
            break;
        case 0x043:
            if (val & 1u) aux_irq_lv12 &= ~1u;
            if (val & 2u) aux_irq_lv12 &= ~2u;
            break;
        case 0x100: timer[1][0] = val; break;
        case 0x101: timer[1][1] = val; break;
        case 0x102: timer[1][2] = val; break;
        case 0x200: aux_irq_lev = val; break;
        case 0x201: aux_irq_hint = val; break;
        case 0x010:
        case 0x011:
        case 0x01a:
        case 0x01b:
        case 0x047:
        case 0x048:
        case 0x04b:
            hw->write_aux_io(reg, val);
            break;
        default:
            break;
    }
}

void ArcCpu::xy_update(unsigned index, uint32_t modifier) {
    int const increment = static_cast<int16_t>(modifier);
    uint32_t const length = (modifier >> 16) & 0x0fffu;
    uint32_t const address = xy_aux[index];
    if (length) {
        uint32_t const base = address & ~(std::bit_ceil(length) - 1u);
        int const offset = (static_cast<int>(address - base) + increment) % static_cast<int>(length);
        xy_aux[index] = base + static_cast<uint32_t>(offset < 0 ? offset + static_cast<int>(length) : offset);
    } else {
        xy_aux[index] += increment;
    }
}

uint32_t ArcCpu::xy_read(unsigned reg) {
    unsigned const index = reg < 48 ? (reg - 32) / 2 : reg - 48;
    unsigned const which = reg < 48 ? reg & 1 : 0;
    uint32_t const modifier = xy_aux[8 + index * 2 + which];
    uint32_t const address = xy_aux[index];
    uint32_t const* memory = xy_mem[xy_aux[0x18] & 1][index / 4];
    uint32_t result;
    if ((modifier >> 29) & 1u) {
        result = (memory[(address / 2) & 0x3ff] >> ((address & 1) * 16)) & 0xffffu;
        result <<= 16;
    } else {
        result = memory[address & 0x3ff];
    }
    if (reg < 48)
        xy_update(index, modifier);
    return result;
}

void ArcCpu::xy_write(unsigned reg, uint32_t data) {
    unsigned const index = reg < 48 ? (reg - 32) / 2 : reg - 48;
    unsigned const which = reg < 48 ? reg & 1 : 0;
    uint32_t const modifier = xy_aux[8 + index * 2 + which];
    uint32_t const address = xy_aux[index];
    uint32_t* memory = xy_mem[xy_aux[0x18] & 1][index / 4];
    if ((modifier >> 29) & 1u) {
        unsigned const shift = (address & 1) * 16;
        data >>= 16;
        memory[(address / 2) & 0x3ff] = (memory[(address / 2) & 0x3ff] & ~(0xffffu << shift)) | ((data & 0xffffu) << shift);
    } else {
        memory[address & 0x3ff] = data;
    }
    if (reg < 48)
        xy_update(index, modifier);
}

uint32_t ArcCpu::dsp_aux_r(uint32_t offset) {
    return xy_aux[offset] & (offset == 0x18 ? ~0x10u : ~0u);
}

void ArcCpu::dsp_aux_w(uint32_t offset, uint32_t data) {
    xy_aux[offset] = data;
    if (offset == 0x1b) {
        uint32_t const system = xy_aux[0x19];
        uint32_t const xy = xy_aux[0x1a];
        uint32_t const size = (data & 0xffffu) + 1u;
        uint32_t* memory = xy_mem[xy_aux[0x18] & 1][(data >> 29) & 1u];
        for (uint32_t i = 0; i < size; i += 4) {
            uint32_t& word = memory[(xy + i / 4) & 0x3ff];
            if ((data >> 30) & 1u)
                word = read32(system + i);
            else
                write32(system + i, word);
        }
    }
}

uint32_t ArcCpu::dsp_multiply(uint32_t src1, uint32_t src2, int operation, bool set_flags) {
    uint32_t result = 0;
    for (int lane = 0; lane < 2; ++lane) {
        int64_t const product = static_cast<int64_t>(static_cast<int16_t>(src1 >> (lane * 16))) *
                                static_cast<int16_t>(src2 >> (lane * 16));
        if (!operation)
            mac_acc[lane] = product;
        else
            mac_acc[lane] += operation * product;
        int64_t const scaled = (mac_acc[lane] + ((macmode & 4u) ? 0x4000 : 0)) >> ((macmode & 8u) ? 15 : 16);
        int64_t const sample = std::clamp<int64_t>(scaled, -32768, 32767);
        if (sample != scaled)
            macmode |= lane ? 0x100u : 0x20u;
        result |= static_cast<uint32_t>(static_cast<uint16_t>(sample)) << (lane * 16);
    }
    // Expose 32-bit scaled accumulators in r56 (ACC1) and r57 (ACC2/MLO) for biquad filter ADDS r9, r56, r57
    int const shift = (macmode & 8u) ? 1 : 0;
    regs[REG_ACC1] = static_cast<uint32_t>(std::clamp<int64_t>(mac_acc[0] << shift, -2147483648LL, 2147483647LL));
    regs[REG_MLO]  = static_cast<uint32_t>(std::clamp<int64_t>(mac_acc[1] << shift, -2147483648LL, 2147483647LL));

    if (set_flags)
        do_flags_nz(result);
    return result;
}

void ArcCpu::step() {
    if (!delayactive && pending_ints) {
        check_interrupts();
    }

    if (!(debug_reg & (1u << 23))) {
        regs[REG_PCL] = pc & 0xfffffffcu;
        if (delayactive) {
            uint32_t next_pc = exec_recompiled_insn(*this, pc);
            if (delaylinks) regs[REG_BLINK] = next_pc;
            pc = delayjump;
            regs[REG_PCL] = pc & 0xfffffffcu;
            delayactive = false;
            delaylinks = false;
            allow_loop_check = false;
        } else {
            pc = exec_recompiled_insn(*this, pc);
            regs[REG_PCL] = pc & 0xfffffffcu;
        }

        if (allow_loop_check) {
            if (pc == lp_end) {
                if (regs[REG_LP_COUNT] != 1u) {
                    pc = lp_start;
                    regs[REG_PCL] = pc & 0xfffffffcu;
                }
                regs[REG_LP_COUNT]--;
            }
        } else {
            allow_loop_check = true;
        }
    }

    total_cycles++;
    if (total_cycles >= hw->next_event_cycle()) {
        hw->tick_hardware(total_cycles);
    }
}

void ArcCpu::run_cycles(uint64_t count) {
    uint64_t target = total_cycles + count;
    while (total_cycles < target) {
        step();
    }
}
