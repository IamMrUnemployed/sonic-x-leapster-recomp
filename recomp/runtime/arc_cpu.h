#ifndef ARC_CPU_H
#define ARC_CPU_H

#include <cstdint>
#include <bit>
#include <algorithm>
#include "../hw/leapster_hw.h"

// ARCompact Core Register Constants
enum : uint8_t {
    REG_GP       = 26,
    REG_FP       = 27,
    REG_SP       = 28,
    REG_ILINK1   = 29,
    REG_ILINK2   = 30,
    REG_BLINK    = 31,
    REG_ACC1     = 56,
    REG_MLO      = 57, // also ACC2
    REG_MMID     = 58,
    REG_MHI      = 59,
    REG_LP_COUNT = 60,
    REG_LIMM     = 62,
    REG_PCL      = 63
};

// STATUS32 Flag Bits
enum : uint32_t {
    STATUS32_H  = 0x0001u,
    STATUS32_E1 = 0x0002u,
    STATUS32_E2 = 0x0004u,
    STATUS32_V  = 0x0100u,
    STATUS32_C  = 0x0200u,
    STATUS32_N  = 0x0400u,
    STATUS32_Z  = 0x0800u
};

struct ArcCpu {
    uint32_t pc = 0x40000000u;
    uint32_t regs[64]{};

    uint32_t status32 = 0;
    uint32_t status32_l1 = 0;
    uint32_t status32_l2 = 0;
    uint32_t debug_reg = 0;

    uint32_t lp_start = 0;
    uint32_t lp_end = 0;
    uint32_t int_vector_base = 0x40000000u;
    uint32_t aux_irq_lv12 = 0;
    uint32_t aux_irq_lev = 0x000000c0u;
    uint32_t aux_irq_hint = 0;
    uint32_t pending_ints = 0;

    bool delayactive = false;
    bool delaylinks = false;
    uint32_t delayjump = 0;
    bool allow_loop_check = true;

    // ARC XY Memory & Dual-16-bit DSP MAC
    uint32_t xy_aux[32]{};
    uint32_t xy_mem[2][2][1024]{};
    uint32_t macmode = 0;
    int64_t  mac_acc[2]{};

    // Internal ARC Timers (0 and 1: [0]=COUNT, [1]=CONTROL, [2]=LIMIT)
    uint32_t timer[2][3]{};

    // Cycle counter (48 MHz: 1 cycle per instruction)
    uint64_t total_cycles = 0;
    uint32_t last_irq_taken = 0xffffffffu; // for trace verification

    LeapsterHW* hw = nullptr;

    void reset(LeapsterHW* hardware);
    void set_irq_line(int irqline, bool asserted);
    void check_interrupts();
    void step();
    void run_cycles(uint64_t count);

    // Memory Bus (with Leapster unaligned access masks: word & ~1, dword & ~3)
    inline uint8_t  read8(uint32_t addr)  { return hw->read8(addr); }
    inline uint16_t read16(uint32_t addr) { return hw->read16(addr & 0xfffffffeu); }
    inline uint32_t read32(uint32_t addr) { return hw->read32(addr & 0xfffffffcu); }

    inline void write8(uint32_t addr, uint8_t val)   { hw->write8(addr, val); }
    inline void write16(uint32_t addr, uint16_t val) { hw->write16(addr & 0xfffffffeu, val); }
    inline void write32(uint32_t addr, uint32_t val) { hw->write32(addr & 0xfffffffcu, val); }

    // AUX Registers
    uint32_t read_aux(uint32_t reg);
    void write_aux(uint32_t reg, uint32_t val);

    // XY Memory & DSP MAC
    void xy_update(unsigned index, uint32_t modifier);
    uint32_t xy_read(unsigned reg);
    void xy_write(unsigned reg, uint32_t data);
    uint32_t dsp_aux_r(uint32_t offset);
    void dsp_aux_w(uint32_t offset, uint32_t data);
    uint32_t dsp_multiply(uint32_t src1, uint32_t src2, int operation, bool set_flags);

    inline uint32_t read_reg(unsigned reg) {
        return (reg >= 32 && reg < 56) ? xy_read(reg) : regs[reg];
    }
    inline void write_reg(unsigned reg, uint32_t data) {
        if (reg >= 32 && reg < 56)
            xy_write(reg, data);
        else
            regs[reg] = data;
    }

    // Flag helpers matching MAME arcompact_helper.ipp
    inline bool flag_z() const { return (status32 & STATUS32_Z) != 0; }
    inline bool flag_n() const { return (status32 & STATUS32_N) != 0; }
    inline bool flag_c() const { return (status32 & STATUS32_C) != 0; }
    inline bool flag_v() const { return (status32 & STATUS32_V) != 0; }

    inline void set_z(bool v) { if (v) status32 |= STATUS32_Z; else status32 &= ~STATUS32_Z; }
    inline void set_n(bool v) { if (v) status32 |= STATUS32_N; else status32 &= ~STATUS32_N; }
    inline void set_c(bool v) { if (v) status32 |= STATUS32_C; else status32 &= ~STATUS32_C; }
    inline void set_v(bool v) { if (v) status32 |= STATUS32_V; else status32 &= ~STATUS32_V; }
    inline void set_e1(bool v) { if (v) status32 |= STATUS32_E1; else status32 &= ~STATUS32_E1; }
    inline void set_e2(bool v) { if (v) status32 |= STATUS32_E2; else status32 &= ~STATUS32_E2; }

    inline void do_flags_nz(uint32_t result) {
        set_n((result & 0x80000000u) != 0);
        set_z(result == 0);
    }

    inline void do_flags_overflow_add(uint32_t result, uint32_t b, uint32_t c) {
        set_v(((b & 0x80000000u) == (c & 0x80000000u)) && ((result & 0x80000000u) != (b & 0x80000000u)));
    }

    inline void do_flags_overflow_sub(uint32_t result, uint32_t b, uint32_t c) {
        set_v(((b & 0x80000000u) != (c & 0x80000000u)) && ((result & 0x80000000u) != (b & 0x80000000u)));
    }

    inline void do_flags_add(uint32_t result, uint32_t b, uint32_t c) {
        do_flags_nz(result);
        do_flags_overflow_add(result, b, c);
        set_c(result < b);
    }

    inline void do_flags_sub(uint32_t result, uint32_t b, uint32_t c) {
        do_flags_nz(result);
        do_flags_overflow_sub(result, b, c);
        set_c(result > b);
    }

    // Condition Code Checks (0x00..0x0f)
    inline bool check_cc(uint8_t cc) const {
        switch (cc & 0x1f) {
            case 0x00: return true;                              // AL
            case 0x01: return flag_z();                          // EQ
            case 0x02: return !flag_z();                         // NE
            case 0x03: return !flag_n();                         // PL
            case 0x04: return flag_n();                          // MI
            case 0x05: return flag_c();                          // CS / LO
            case 0x06: return !flag_c();                         // CC / HS
            case 0x07: return flag_v();                          // VS
            case 0x08: return !flag_v();                         // VC
            case 0x09: return (flag_n() == flag_v()) && !flag_z(); // GT
            case 0x0a: return (flag_n() == flag_v());            // GE
            case 0x0b: return (flag_n() != flag_v());            // LT
            case 0x0c: return flag_z() || (flag_n() != flag_v()); // LE
            case 0x0d: return !flag_c() && !flag_z();            // HI
            case 0x0e: return flag_c() || flag_z();              // LS
            case 0x0f: return !flag_n() && !flag_z();            // PNZ
            default:   return false;
        }
    }

    // Sign extension helpers
    static inline constexpr uint32_t sext8(uint32_t v) {
        return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(v & 0xffu)));
    }
    static inline constexpr uint32_t sext16(uint32_t v) {
        return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v & 0xffffu)));
    }

    // ALU Operation Helpers (matching arcompact_execute_ops_04.cpp / 05.cpp)
    inline uint32_t op_add(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 + s2; if (f) do_flags_add(r, s1, s2); return r;
    }
    inline uint32_t op_adc(uint32_t s1, uint32_t s2, bool f) {
        uint32_t c = flag_c() ? 1u : 0u;
        uint32_t r = s1 + (s2 + c);
        if (f) do_flags_add(r, s1, s2 + c);
        return r;
    }
    inline uint32_t op_sub(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 - s2; if (f) do_flags_sub(r, s1, s2); return r;
    }
    inline uint32_t op_sbc(uint32_t s1, uint32_t s2, bool f) {
        uint32_t c = flag_c() ? 1u : 0u;
        uint32_t r = s1 - (s2 + c);
        if (f) do_flags_sub(r, s1, s2 + c);
        return r;
    }
    inline uint32_t op_and(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 & s2; if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_or(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 | s2; if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_bic(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 & (~s2); if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_xor(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 ^ s2; if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_max(uint32_t s1, uint32_t s2, bool f) {
        uint32_t alu = s1 - s2;
        bool pick2 = static_cast<int32_t>(s2) >= static_cast<int32_t>(s1);
        uint32_t r = pick2 ? s2 : s1;
        if (f) {
            do_flags_nz(alu);
            do_flags_overflow_sub(alu, s1, s2);
            set_c(pick2);
        }
        return r;
    }
    inline uint32_t op_min(uint32_t s1, uint32_t s2, bool f) {
        uint32_t alu = s1 - s2;
        bool pick2 = static_cast<int32_t>(s2) <= static_cast<int32_t>(s1);
        uint32_t r = pick2 ? s2 : s1;
        if (f) {
            do_flags_nz(alu);
            do_flags_overflow_sub(alu, s1, s2);
            set_c(pick2);
        }
        return r;
    }
    inline void op_tst(uint32_t s1, uint32_t s2) {
        do_flags_nz(s1 & s2);
    }
    inline void op_cmp(uint32_t s1, uint32_t s2) {
        do_flags_sub(s1 - s2, s1, s2);
    }
    inline void op_rcmp(uint32_t s1, uint32_t s2) {
        do_flags_sub(s2 - s1, s2, s1);
    }
    inline uint32_t op_rsub(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s2 - s1; if (f) do_flags_sub(r, s2, s1); return r;
    }
    inline uint32_t op_bset(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 | (1u << (s2 & 0x1f)); if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_bclr(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 & ~(1u << (s2 & 0x1f)); if (f) do_flags_nz(r); return r;
    }
    inline void op_btst(uint32_t s1, uint32_t s2) {
        do_flags_nz(s1 & (1u << (s2 & 0x1f)));
    }
    inline uint32_t op_bxor(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 ^ (1u << (s2 & 0x1f)); if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_bmsk(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 & ((1u << ((s2 + 1u) & 0x1f)) - 1u); if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_add1(uint32_t s1, uint32_t s2, bool f) {
        uint32_t s2s = s2 << 1; uint32_t r = s1 + s2s; if (f) do_flags_add(r, s1, s2s); return r;
    }
    inline uint32_t op_add2(uint32_t s1, uint32_t s2, bool f) {
        uint32_t s2s = s2 << 2; uint32_t r = s1 + s2s; if (f) do_flags_add(r, s1, s2s); return r;
    }
    inline uint32_t op_add3(uint32_t s1, uint32_t s2, bool f) {
        uint32_t s2s = s2 << 3; uint32_t r = s1 + s2s; if (f) do_flags_add(r, s1, s2s); return r;
    }
    inline uint32_t op_sub1(uint32_t s1, uint32_t s2, bool f) {
        uint32_t s2s = s2 << 1; uint32_t r = s1 - s2s; if (f) do_flags_sub(r, s1, s2s); return r;
    }
    inline uint32_t op_sub2(uint32_t s1, uint32_t s2, bool f) {
        uint32_t s2s = s2 << 2; uint32_t r = s1 - s2s; if (f) do_flags_sub(r, s1, s2s); return r;
    }
    inline uint32_t op_sub3(uint32_t s1, uint32_t s2, bool f) {
        uint32_t s2s = s2 << 3; uint32_t r = s1 - s2s; if (f) do_flags_sub(r, s1, s2s); return r;
    }
    inline void op_flag(uint32_t src) {
        if (!(src & 0x0001u)) {
            set_e1((src & 0x0002u) != 0);
            set_e2((src & 0x0004u) != 0);
            set_v((src & 0x0100u) != 0);
            set_c((src & 0x0200u) != 0);
            set_n((src & 0x0400u) != 0);
            set_z((src & 0x0800u) != 0);
        }
    }

    // SOP 0x04_2f helpers
    inline uint32_t op_asl_single(uint32_t s, bool f) {
        uint32_t r = s + s;
        if (f) {
            do_flags_nz(r);
            set_v((s & 0x80000000u) != (r & 0x80000000u));
            set_c((s & 0x80000000u) != 0);
        }
        return r;
    }
    inline uint32_t op_asr_single(uint32_t s, bool f) {
        uint32_t r = (s >> 1) | (s & 0x80000000u);
        if (f) { do_flags_nz(r); set_c((s & 1u) != 0); }
        return r;
    }
    inline uint32_t op_lsr_single(uint32_t s, bool f) {
        uint32_t r = s >> 1;
        if (f) { do_flags_nz(r); set_c((s & 1u) != 0); }
        return r;
    }
    inline uint32_t op_ror_single(uint32_t s, bool f) {
        uint32_t r = (s >> 1) | ((s & 1u) ? 0x80000000u : 0u);
        if (f) { do_flags_nz(r); set_c((s & 1u) != 0); }
        return r;
    }
    inline uint32_t op_rrc_single(uint32_t s, bool f) {
        uint32_t r = (s >> 1) | (flag_c() ? 0x80000000u : 0u);
        if (f) { do_flags_nz(r); set_c((s & 1u) != 0); }
        return r;
    }
    inline uint32_t op_sexb(uint32_t s, bool f) {
        uint32_t r = sext8(s); if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_sexw(uint32_t s, bool f) {
        uint32_t r = sext16(s); if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_extb(uint32_t s, bool f) {
        uint32_t r = s & 0xffu; if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_extw(uint32_t s, bool f) {
        uint32_t r = s & 0xffffu; if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_abs(uint32_t s, bool f) {
        uint32_t r = (s & 0x80000000u) ? (0x80000000u - (s & 0x7fffffffu)) : s;
        if (f) {
            set_z(r == 0);
            set_n(s == 0x80000000u);
            set_c((s & 0x80000000u) != 0);
            set_v(s == 0x80000000u);
        }
        return r;
    }
    inline uint32_t op_not(uint32_t s, bool f) {
        uint32_t r = ~s; if (f) do_flags_nz(r); return r;
    }
    inline uint32_t op_rlc_single(uint32_t s, bool f) {
        uint32_t r = (s << 1) | (flag_c() ? 1u : 0u);
        if (f) { do_flags_nz(r); set_c((s & 0x80000000u) != 0); }
        return r;
    }

    // Group 0x05 helpers
    inline uint32_t op_asl_multi(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 << (s2 & 0x1f);
        if (f) {
            do_flags_nz(r);
            if (s2 != 0) set_c((s1 & (1u << ((32u - s2) & 0x1f))) != 0);
        }
        return r;
    }
    inline uint32_t op_lsr_multi(uint32_t s1, uint32_t s2, bool f) {
        uint32_t r = s1 >> (s2 & 0x1f);
        if (f) {
            do_flags_nz(r);
            if (s2 != 0) set_c((s1 & (1u << ((s2 - 1u) & 0x1f))) != 0);
        }
        return r;
    }
    inline uint32_t op_asr_multi(uint32_t s1, uint32_t s2, bool f) {
        uint32_t sh = s2 & 0x1f;
        uint32_t r = s1 >> sh;
        if (s1 & 0x80000000u) r |= (0xffffffffu << (31u - sh));
        if (f) {
            do_flags_nz(r);
            if (s2 != 0) set_c((s1 & (1u << ((s2 - 1u) & 0x1f))) != 0);
        }
        return r;
    }
    inline uint32_t op_ror_multi(uint32_t s1, uint32_t s2, bool f) {
        unsigned sh = s2 & 0x1f;
        uint32_t r = std::rotr(s1, sh);
        if (f) {
            do_flags_nz(r);
            set_c(sh && ((s1 >> (sh - 1)) & 1u));
        }
        return r;
    }
    inline void op_mul64(uint32_t s1, uint32_t s2) {
        uint64_t r = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(s1)) * static_cast<int64_t>(static_cast<int32_t>(s2)));
        regs[REG_MLO]  = static_cast<uint32_t>(r);
        regs[REG_MMID] = static_cast<uint32_t>(r); // Leapster CPU quirk
        regs[REG_MHI]  = static_cast<uint32_t>(r >> 32);
    }
    inline void op_mulu64(uint32_t s1, uint32_t s2) {
        uint64_t r = static_cast<uint64_t>(s1) * static_cast<uint64_t>(s2);
        regs[REG_MLO]  = static_cast<uint32_t>(r);
        regs[REG_MMID] = static_cast<uint32_t>(r); // Leapster CPU quirk
        regs[REG_MHI]  = static_cast<uint32_t>(r >> 32);
    }
    inline uint32_t op_adds(uint32_t s1, uint32_t s2, bool f) {
        int64_t sum = static_cast<int64_t>(static_cast<int32_t>(s1)) + static_cast<int64_t>(static_cast<int32_t>(s2));
        int64_t sat = std::clamp<int64_t>(sum, -2147483648LL, 2147483647LL);
        uint32_t r = static_cast<uint32_t>(static_cast<int32_t>(sat));
        if (f) {
            do_flags_nz(r);
            set_v(sat != sum);
            set_c(false);
        }
        return r;
    }
    inline uint32_t op_subs(uint32_t s1, uint32_t s2, bool f) {
        int64_t diff = static_cast<int64_t>(static_cast<int32_t>(s1)) - static_cast<int64_t>(static_cast<int32_t>(s2));
        int64_t sat = std::clamp<int64_t>(diff, -2147483648LL, 2147483647LL);
        uint32_t r = static_cast<uint32_t>(static_cast<int32_t>(sat));
        if (f) {
            do_flags_nz(r);
            set_v(sat != diff);
            set_c(false);
        }
        return r;
    }
    inline uint32_t op_swap(uint32_t s, bool f) {
        uint32_t r = ((s & 0xffff0000u) >> 16) | ((s & 0x0000ffffu) << 16);
        if (f) do_flags_nz(r);
        return r;
    }
    inline uint32_t op_norm(uint32_t s, bool f) {
        uint32_t r;
        if (s == 0xffffffffu || s == 0x00000000u) r = 0x1fu;
        else if (s & 0x80000000u) r = static_cast<uint32_t>(std::countl_one(s) - 1);
        else r = static_cast<uint32_t>(std::countl_zero(s) - 1);
        if (f) do_flags_nz(s);
        return r;
    }
    inline uint32_t op_normw(uint32_t s, bool f) {
        uint32_t source = (s & 0x00008000u) ? (s | 0xffff0000u) : (s & 0x0000ffffu);
        uint32_t r;
        if (source == 0x0000ffffu || source == 0x00000000u) r = 0x0fu;
        else if (source & 0x00008000u) r = static_cast<uint32_t>(std::countl_one(source) - 0x11);
        else r = static_cast<uint32_t>(std::countl_zero(source) - 0x11);
        if (f) do_flags_nz(s);
        return r;
    }
    inline uint32_t op_rnd16(uint32_t s, bool f) {
        int64_t rounded = static_cast<int64_t>(static_cast<int32_t>(s)) + 0x8000LL;
        int64_t sat = std::clamp<int64_t>(rounded, -2147483648LL, 2147483647LL);
        uint32_t r = static_cast<uint32_t>(static_cast<int32_t>(sat >> 16));
        if (f) {
            do_flags_nz(r);
            set_v(sat != rounded);
            set_c(false);
        }
        return r;
    }
    inline uint32_t op_negs(uint32_t s, bool f) {
        bool ovf = (s == 0x80000000u);
        uint32_t r = ovf ? 0x7fffffffu : (0u - s);
        if (f) {
            do_flags_nz(r);
            set_v(ovf);
            set_c(false);
        }
        return r;
    }

    // Branch & Jump Helpers matching MAME exact semantics
    inline uint32_t take_br(uint32_t target, bool delay, uint32_t next_pc, bool link) {
        if (delay) {
            delayactive = true;
            delayjump = target;
            delaylinks = link;
            return next_pc;
        } else {
            if (link) regs[REG_BLINK] = next_pc;
            return target;
        }
    }
    inline uint32_t take_b16(uint32_t target, bool cond, uint32_t next_pc) {
        if (cond) {
            allow_loop_check = false;
            return target;
        }
        return next_pc;
    }
    inline uint32_t take_j_addr(bool delay, bool link, uint32_t target, uint32_t next_pc) {
        if (delay) {
            delayactive = true;
            delayjump = target;
            delaylinks = link;
            return next_pc;
        } else {
            if (link) regs[REG_BLINK] = next_pc;
            allow_loop_check = false;
            return target;
        }
    }
    inline uint32_t take_j_reg(bool delay, bool link, uint8_t reg, uint32_t target_val, uint32_t next_pc, bool flag) {
        if (reg == REG_ILINK1 || reg == REG_ILINK2) {
            if (flag) {
                if (reg == REG_ILINK1) status32 = status32_l1;
                if (reg == REG_ILINK2) status32 = status32_l2;
            }
        }
        return take_j_addr(delay, link, target_val, next_pc);
    }
};

// Generated static recompilation entry points
uint32_t exec_recompiled_insn(ArcCpu& cpu, uint32_t pc);

#endif // ARC_CPU_H
