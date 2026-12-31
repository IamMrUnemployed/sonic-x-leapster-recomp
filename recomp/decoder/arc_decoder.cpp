// license:BSD-3-Clause
// Adapted from MAME ARCompact core (copyright-holders: David Haywood)
#include "arc_decoder.h"

namespace arc {

static constexpr uint8_t REG_BLINK = 31;
static constexpr uint8_t REG_LIMM  = 62;

static inline uint16_t read_u16(const uint8_t* mem, size_t mem_size, uint32_t base_addr, uint32_t addr) {
    uint32_t off = addr - base_addr;
    if (off + 1 >= mem_size) return 0;
    return uint16_t(mem[off]) | (uint16_t(mem[off + 1]) << 8);
}

static inline int32_t sext(uint32_t val, int bits) {
    uint32_t shift = 32 - bits;
    return int32_t(val << shift) >> shift;
}

static inline uint8_t expand_reg16(uint8_t r) {
    return (r > 3) ? (r + 8) : r;
}
static inline uint8_t get16_b(uint16_t op) { return expand_reg16((op >> 8) & 7); }
static inline uint8_t get16_c(uint16_t op) { return expand_reg16((op >> 5) & 7); }
static inline uint8_t get16_a(uint16_t op) { return expand_reg16(op & 7); }
static inline uint8_t get16_h(uint16_t op) { return ((op & 7) << 3) | ((op >> 5) & 7); }

static inline uint8_t get32_a(uint32_t op) { return op & 0x3f; }
static inline uint8_t get32_b(uint32_t op) { return ((op >> 24) & 7) | (((op >> 12) & 7) << 3); }
static inline uint8_t get32_c(uint32_t op) { return (op >> 6) & 0x3f; }
static inline uint8_t get32_cond(uint32_t op) { return op & 0x1f; }
static inline bool    get32_F(uint32_t op) { return (op & 0x8000) != 0; }
static inline uint8_t get32_p(uint32_t op) { return (op >> 22) & 3; }
static inline uint32_t get32_u6(uint32_t op) { return (op >> 6) & 0x3f; }
static inline int32_t  get32_s12(uint32_t op) {
    uint32_t raw = ((op >> 6) & 0x3f) | ((op & 0x3f) << 6);
    return sext(raw, 12);
}

static void decode_04_common(Instruction& ins, const uint8_t* mem, size_t mem_size, uint32_t base_addr,
                             uint32_t pc, uint32_t op, Mnemonic m, const char* mname,
                             int ignore_dst, int b_reserved) {
    ins.mnem = m;
    ins.mame_base = mname;
    ins.size = 4;
    uint8_t p = get32_p(op);
    ins.p_mode = p;
    ins.breg = get32_b(op);
    ins.flag_set = get32_F(op);

    auto fetch_limm = [&]() {
        if (!ins.has_limm) {
            uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
            uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
            ins.words[2] = hi;
            ins.words[3] = lo;
            ins.limm = (uint32_t(hi) << 16) | lo;
            ins.has_limm = true;
            ins.size = 8;
        }
    };

    if (p == 0) {
        ins.creg = get32_c(op);
        ins.areg = get32_a(op);
        if (!b_reserved && ins.breg == REG_LIMM) fetch_limm();
        if (ins.creg == REG_LIMM) fetch_limm();
    } else if (p == 1) {
        ins.imm = int32_t(get32_u6(op));
        ins.has_imm = true;
        ins.areg = get32_a(op);
        if (!b_reserved && ins.breg == REG_LIMM) fetch_limm();
    } else if (p == 2) {
        ins.imm = get32_s12(op);
        ins.has_imm = true;
        ins.areg = ins.breg;
        if (!b_reserved && ins.breg == REG_LIMM) fetch_limm();
    } else if (p == 3) {
        ins.m_mode = (op >> 5) & 1;
        ins.cond = get32_cond(op);
        ins.is_conditional = (ins.cond != 0);
        ins.areg = ins.breg;
        if (!b_reserved && ins.breg == REG_LIMM) fetch_limm();
        if (ins.m_mode == 0) {
            ins.creg = get32_c(op);
            if (ins.creg == REG_LIMM) fetch_limm();
        } else {
            ins.imm = int32_t(get32_u6(op));
            ins.has_imm = true;
        }
    }
    (void)ignore_dst;
}

static void decode_04_mov(Instruction& ins, const uint8_t* mem, size_t mem_size, uint32_t base_addr,
                          uint32_t pc, uint32_t op) {
    ins.mnem = Mnemonic::MOV;
    ins.mame_base = "MOV";
    ins.size = 4;
    uint8_t p = get32_p(op);
    ins.p_mode = p;
    ins.breg = get32_b(op);
    ins.areg = ins.breg;
    ins.flag_set = get32_F(op);

    auto fetch_limm = [&]() {
        uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
        uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
        ins.words[2] = hi;
        ins.words[3] = lo;
        ins.limm = (uint32_t(hi) << 16) | lo;
        ins.has_limm = true;
        ins.size = 8;
    };

    if (p == 0) {
        ins.creg = get32_c(op);
        if (ins.creg == REG_LIMM) fetch_limm();
    } else if (p == 1) {
        ins.imm = int32_t(get32_u6(op));
        ins.has_imm = true;
        if (!ins.flag_set && ins.breg == REG_LIMM) {
            ins.mnem = Mnemonic::NOP;
            ins.mame_base = "NOP";
        }
    } else if (p == 2) {
        ins.imm = get32_s12(op);
        ins.has_imm = true;
    } else if (p == 3) {
        ins.m_mode = (op >> 5) & 1;
        ins.cond = get32_cond(op);
        ins.is_conditional = (ins.cond != 0);
        if (ins.m_mode == 0) {
            ins.creg = get32_c(op);
            if (ins.creg == REG_LIMM) fetch_limm();
        } else {
            ins.imm = int32_t(get32_u6(op));
            ins.has_imm = true;
        }
    }
}

static void decode_04_2f_sop(Instruction& ins, const uint8_t* mem, size_t mem_size, uint32_t base_addr,
                             uint32_t pc, uint32_t op, Mnemonic m, const char* mname) {
    ins.mnem = m;
    ins.mame_base = mname;
    ins.size = 4;
    uint8_t p = get32_p(op);
    ins.p_mode = p;
    ins.breg = get32_b(op);
    ins.areg = ins.breg;
    ins.flag_set = get32_F(op);
    if (p == 0) {
        ins.creg = get32_c(op);
        if (ins.creg == REG_LIMM) {
            uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
            uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
            ins.words[2] = hi;
            ins.words[3] = lo;
            ins.limm = (uint32_t(hi) << 16) | lo;
            ins.has_limm = true;
            ins.size = 8;
        }
    } else if (p == 1) {
        ins.imm = int32_t(get32_u6(op));
        ins.has_imm = true;
    } else {
        ins.is_illegal = true;
    }
}

Instruction decode_one(const uint8_t* mem, size_t mem_size, uint32_t base_addr, uint32_t pc) {
    Instruction ins;
    ins.addr = pc;
    uint16_t hw0 = read_u16(mem, mem_size, base_addr, pc);
    ins.words[0] = hw0;
    uint8_t group = (hw0 >> 11) & 0x1f;

    if (group < 0x0c) {
        uint16_t hw1 = read_u16(mem, mem_size, base_addr, pc + 2);
        ins.words[1] = hw1;
        uint32_t op = (uint32_t(hw0) << 16) | hw1;
        ins.op_word = op;
        ins.size = 4;

        switch (group) {
        case 0x00: { // Bcc / B
            uint8_t sub = (op >> 16) & 1;
            ins.mnem = Mnemonic::B;
            ins.mame_base = "B";
            ins.is_branch = true;
            ins.delay_slot = ((op >> 5) & 1) != 0;
            if (sub == 0) {
                int32_t disp = ((op & 0x07fe0000) >> 17) | (((op & 0x0000ffc0) >> 6) << 10);
                disp = sext(disp, 20);
                ins.cond = get32_cond(op);
                ins.is_conditional = (ins.cond != 0);
                ins.target_addr = (pc & 0xfffffffc) + uint32_t(disp * 2);
                ins.has_target = true;
            } else {
                int32_t disp = ((op & 0x07fe0000) >> 17) | (((op & 0x0000ffc0) >> 6) << 10) | ((op & 0x0f) << 20);
                disp = sext(disp, 24);
                ins.target_addr = (pc & 0xfffffffc) + uint32_t(disp * 2);
                ins.has_target = true;
            }
            break;
        }
        case 0x01: { // BLcc / BL / BRcc / BBITx
            uint8_t sub = (op >> 16) & 1;
            if (sub == 0) {
                uint8_t sub2 = (op >> 17) & 1;
                ins.mnem = Mnemonic::BL;
                ins.mame_base = "BL";
                ins.is_branch = true;
                ins.is_call = true;
                ins.delay_slot = ((op >> 5) & 1) != 0;
                if (sub2 == 0) {
                    int32_t disp = ((op & 0x07fc0000) >> 17) | (((op & 0x0000ffc0) >> 6) << 10);
                    disp = sext(disp, 20);
                    ins.cond = get32_cond(op);
                    ins.is_conditional = (ins.cond != 0);
                    ins.target_addr = (pc & 0xfffffffc) + uint32_t(disp * 2);
                    ins.has_target = true;
                } else {
                    int32_t disp = ((op & 0x07fc0000) >> 17) | (((op & 0x0000ffc0) >> 6) << 10) | ((op & 0x0f) << 20);
                    disp = sext(disp, 24);
                    ins.target_addr = (pc & 0xfffffffc) + uint32_t(disp * 2);
                    ins.has_target = true;
                }
            } else {
                uint8_t sub2 = (op >> 4) & 1;
                uint8_t sub3 = op & 0x0f;
                Mnemonic bm = Mnemonic::RESERVED;
                const char* bname = "<reserved";
                switch (sub3) {
                    case 0x00: bm = Mnemonic::BREQ;  bname = "BREQ";  break;
                    case 0x01: bm = Mnemonic::BRNE;  bname = "BRNE";  break;
                    case 0x02: bm = Mnemonic::BRLT;  bname = "BRLT";  break;
                    case 0x03: bm = Mnemonic::BRGE;  bname = "BRGE";  break;
                    case 0x04: bm = Mnemonic::BRLO;  bname = "BRLO";  break;
                    case 0x05: bm = Mnemonic::BRHS;  bname = "BRHS";  break;
                    case 0x0e: bm = Mnemonic::BBIT0; bname = "BBIT0"; break;
                    case 0x0f: bm = Mnemonic::BBIT1; bname = "BBIT1"; break;
                    default: break;
                }
                if (bm == Mnemonic::RESERVED) {
                    ins.mnem = Mnemonic::RESERVED;
                    ins.mame_base = "<reserved";
                    ins.is_illegal = true;
                } else {
                    ins.mnem = bm;
                    ins.mame_base = bname;
                    ins.is_branch = true;
                    ins.is_conditional = true;
                    ins.delay_slot = ((op >> 5) & 1) != 0;
                    uint32_t raw_disp = ((op & 0x00fe0000) >> 17) | (((op & 0x00008000) >> 15) << 7);
                    int32_t disp = sext(raw_disp, 8);
                    ins.target_addr = (pc & 0xfffffffc) + uint32_t(disp * 2);
                    ins.has_target = true;
                    ins.breg = get32_b(op);
                    if (sub2 == 0) {
                        ins.creg = get32_c(op);
                        if (ins.breg == REG_LIMM || ins.creg == REG_LIMM) {
                            uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
                            uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
                            ins.words[2] = hi;
                            ins.words[3] = lo;
                            ins.limm = (uint32_t(hi) << 16) | lo;
                            ins.has_limm = true;
                            ins.size = 8;
                        }
                    } else {
                        ins.imm = int32_t(get32_u6(op));
                        ins.has_imm = true;
                    }
                }
            }
            break;
        }
        case 0x02: { // LD r, [b, s9]
            ins.areg = get32_a(op);
            ins.breg = get32_b(op);
            ins.sign_ext = ((op >> 6) & 1) != 0;
            ins.data_size = (op >> 7) & 3;
            ins.addr_mode = (op >> 9) & 3;
            ins.cache_bypass = ((op >> 11) & 1) != 0;
            uint32_t s = (op >> 16) & 0xff;
            uint32_t S = (op >> 15) & 1;
            ins.imm = sext(s | (S << 8), 9);
            ins.has_imm = true;
            if (ins.breg == REG_LIMM) {
                uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
                uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
                ins.words[2] = hi;
                ins.words[3] = lo;
                ins.limm = (uint32_t(hi) << 16) | lo;
                ins.has_limm = true;
                ins.size = 8;
            }
            if (s == 0x04 && S == 0 && ins.data_size == 0 && !ins.sign_ext &&
                ins.addr_mode == 2 && !ins.cache_bypass && ins.breg == 28) {
                ins.mnem = Mnemonic::POP;
                ins.mame_base = "POP";
            } else {
                ins.mnem = Mnemonic::LD;
                ins.mame_base = "LD";
            }
            break;
        }
        case 0x03: { // ST c, [b, s9]
            ins.breg = get32_b(op);
            ins.creg = get32_c(op);
            ins.data_size = (op >> 1) & 3;
            ins.addr_mode = (op >> 3) & 3;
            ins.cache_bypass = ((op >> 5) & 1) != 0;
            uint32_t s = (op >> 16) & 0xff;
            uint32_t S = (op >> 15) & 1;
            ins.imm = sext(s | (S << 8), 9);
            ins.has_imm = true;
            bool got_limm = false;
            if (ins.breg == REG_LIMM) {
                uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
                uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
                ins.words[2] = hi;
                ins.words[3] = lo;
                ins.limm = (uint32_t(hi) << 16) | lo;
                ins.has_limm = true;
                ins.size = 8;
                got_limm = true;
            }
            if (s == 0xfc && S == 1 && ins.data_size == 0 &&
                ins.addr_mode == 1 && !ins.cache_bypass && ins.breg == 28) {
                // Note: MAME checks PUSH before checking creg==LIMM!
                ins.mnem = Mnemonic::PUSH;
                ins.mame_base = "PUSH";
            } else {
                ins.mnem = Mnemonic::ST;
                ins.mame_base = "ST";
                if (ins.creg == REG_LIMM && !got_limm) {
                    uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
                    uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
                    ins.words[2] = hi;
                    ins.words[3] = lo;
                    ins.limm = (uint32_t(hi) << 16) | lo;
                    ins.has_limm = true;
                    ins.size = 8;
                }
            }
            break;
        }
        case 0x04: { // General ALU / Jumps / LP / Aux / LD reg-reg
            uint8_t sub = (op >> 16) & 0x3f;
            switch (sub) {
            case 0x00: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ADD,  "ADD",  0, 0); break;
            case 0x01: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ADC,  "ADC",  0, 0); break;
            case 0x02: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SUB,  "SUB",  0, 0); break;
            case 0x03: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SBC,  "SBC",  0, 0); break;
            case 0x04: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::AND,  "AND",  0, 0); break;
            case 0x05: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::OR,   "OR",   0, 0); break;
            case 0x06: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::BIC,  "BIC",  0, 0); break;
            case 0x07: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::XOR,  "XOR",  0, 0); break;
            case 0x08: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MAX,  "MAX",  0, 0); break;
            case 0x09: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MIN,  "MIN",  0, 0); break;
            case 0x0a: decode_04_mov(ins, mem, mem_size, base_addr, pc, op); break;
            case 0x0b: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::TST,  "TST",  1, 0); break;
            case 0x0c: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::CMP,  "CMP",  1, 0); break;
            case 0x0d: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::RCMP, "RCMP", 1, 0); break;
            case 0x0e: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::RSUB, "RSUB", 0, 0); break;
            case 0x0f: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::BSET, "BSET", 0, 0); break;
            case 0x10: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::BCLR, "BCLR", 0, 0); break;
            case 0x11: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::BTST, "BTST", 0, 0); break;
            case 0x12: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::BXOR, "BXOR", 0, 0); break;
            case 0x13: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::BMSK, "BMSK", 0, 0); break;
            case 0x14: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ADD1, "ADD1", 0, 0); break;
            case 0x15: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ADD2, "ADD2", 0, 0); break;
            case 0x16: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ADD3, "ADD3", 0, 0); break;
            case 0x17: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SUB1, "SUB1", 0, 0); break;
            case 0x18: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SUB2, "SUB2", 0, 0); break;
            case 0x19: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SUB3, "SUB3", 0, 0); break;
            case 0x1a: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MPY,   "MPY",   0, 0); break;
            case 0x1b: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MPYH,  "MPYH",  0, 0); break;
            case 0x1c: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MPYHU, "MPYHU", 0, 0); break;
            case 0x1d: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MPYU,  "MPYU",  0, 0); break;
            case 0x20:
            case 0x21:
            case 0x22:
            case 0x23: {
                bool is_link = (sub == 0x22 || sub == 0x23);
                bool is_d = (sub == 0x21 || sub == 0x23);
                decode_04_common(ins, mem, mem_size, base_addr, pc, op,
                                 is_link ? Mnemonic::JL : Mnemonic::J,
                                 is_link ? "JL" : "J", 1, 1);
                ins.delay_slot = is_d;
                ins.is_branch = true;
                ins.is_call = is_link;
                if (ins.p_mode == 0 || (ins.p_mode == 3 && ins.m_mode == 0)) {
                    if (ins.creg == REG_LIMM) {
                        ins.target_addr = ins.limm;
                        ins.has_target = true;
                    } else {
                        ins.is_indirect = true;
                        if (!is_link && (ins.creg == REG_BLINK || ((ins.creg == 29 || ins.creg == 30) && ins.flag_set))) {
                            ins.is_return = true;
                        }
                    }
                } else {
                    ins.target_addr = uint32_t(ins.imm);
                    ins.has_target = true;
                }
                break;
            }
            case 0x28: { // LPcc
                uint8_t p = get32_p(op);
                ins.p_mode = p;
                if (p == 2) {
                    ins.mnem = Mnemonic::LP;
                    ins.mame_base = "LP";
                    ins.is_loop = true;
                    int32_t S = get32_s12(op);
                    ins.imm = S;
                    ins.has_imm = true;
                    ins.target_addr = (pc & 0xfffffffc) + uint32_t(S * 2);
                    ins.has_target = true;
                } else if (p == 3) {
                    ins.mnem = Mnemonic::LP;
                    ins.mame_base = "LP";
                    ins.is_loop = true;
                    ins.is_conditional = true;
                    ins.cond = get32_cond(op);
                    uint32_t u = get32_u6(op);
                    ins.imm = int32_t(u);
                    ins.has_imm = true;
                    ins.target_addr = (pc & 0xfffffffc) + u * 2;
                    ins.has_target = true;
                } else {
                    ins.mnem = Mnemonic::INVALID;
                    ins.mame_base = "<illegal";
                    ins.is_illegal = true;
                }
                break;
            }
            case 0x29:
                decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::FLAG, "FLAG", 1, 1);
                break;
            case 0x2a: { // LR
                ins.mnem = Mnemonic::LR;
                ins.mame_base = "LR";
                uint8_t p = get32_p(op);
                ins.p_mode = p;
                ins.breg = get32_b(op);
                ins.areg = ins.breg;
                ins.flag_set = get32_F(op);
                if (p == 0) {
                    ins.creg = get32_c(op);
                    if (ins.creg == REG_LIMM) {
                        uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
                        uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
                        ins.words[2] = hi;
                        ins.words[3] = lo;
                        ins.limm = (uint32_t(hi) << 16) | lo;
                        ins.has_limm = true;
                        ins.size = 8;
                    }
                } else if (p == 1) {
                    ins.imm = int32_t(get32_u6(op));
                    ins.has_imm = true;
                } else if (p == 2) {
                    ins.imm = get32_s12(op);
                    ins.has_imm = true;
                } else {
                    ins.is_illegal = true;
                }
                break;
            }
            case 0x2b: { // SR
                ins.mnem = Mnemonic::SR;
                ins.mame_base = "SR";
                uint8_t p = get32_p(op);
                ins.p_mode = p;
                ins.breg = get32_b(op);
                ins.flag_set = get32_F(op);
                bool got_limm = false;
                if (ins.breg == REG_LIMM) {
                    uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
                    uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
                    ins.words[2] = hi;
                    ins.words[3] = lo;
                    ins.limm = (uint32_t(hi) << 16) | lo;
                    ins.has_limm = true;
                    ins.size = 8;
                    got_limm = true;
                }
                if (p == 0) {
                    ins.creg = get32_c(op);
                    if (ins.creg == REG_LIMM && !got_limm) {
                        uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
                        uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
                        ins.words[2] = hi;
                        ins.words[3] = lo;
                        ins.limm = (uint32_t(hi) << 16) | lo;
                        ins.has_limm = true;
                        ins.size = 8;
                    }
                } else if (p == 1) {
                    ins.imm = int32_t(get32_u6(op));
                    ins.has_imm = true;
                } else if (p == 2) {
                    ins.imm = get32_s12(op);
                    ins.has_imm = true;
                } else {
                    ins.is_illegal = true;
                }
                break;
            }
            case 0x2f: { // SOPs & ZOPs
                uint8_t sub2 = op & 0x3f;
                switch (sub2) {
                case 0x00: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ASL,  "ASL");  break;
                case 0x01: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ASR,  "ASR");  break;
                case 0x02: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::LSR,  "LSR");  break;
                case 0x03: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ROR,  "ROR");  break;
                case 0x04: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::RRC,  "RCC");  break; // MAME prints RCC
                case 0x05: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SEXB, "SEXB"); break;
                case 0x06: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SEXW, "SEXW"); break;
                case 0x07: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::EXTB, "EXTB"); break;
                case 0x08: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::EXTW, "EXTW"); break;
                case 0x09: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ABS,  "ABS");  break;
                case 0x0a: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::NOT,  "NOT");  break;
                case 0x0b: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::RLC,  "RLC");  break;
                case 0x0c: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::EX,   "EX");   break;
                case 0x3f: {
                    uint8_t sub3 = get32_b(op);
                    switch (sub3) {
                    case 0x01: ins.mnem = Mnemonic::SLEEP; ins.mame_base = "SLEEP"; ins.is_system = true; break;
                    case 0x02: ins.mnem = Mnemonic::SWI;   ins.mame_base = "SWI";   ins.is_system = true; break;
                    case 0x03: ins.mnem = Mnemonic::SYNC;  ins.mame_base = "SYNC";  ins.is_system = true; break;
                    case 0x04: ins.mnem = Mnemonic::RTIE;  ins.mame_base = "RTIE";  ins.is_system = true; ins.is_return = true; break;
                    case 0x05: ins.mnem = Mnemonic::BRK;   ins.mame_base = "BRK";   ins.is_system = true; break;
                    default:   ins.mnem = Mnemonic::INVALID; ins.mame_base = "<illegal"; ins.is_illegal = true; break;
                    }
                    break;
                }
                default:
                    ins.mnem = Mnemonic::INVALID;
                    ins.mame_base = "<illegal";
                    ins.is_illegal = true;
                    break;
                }
                break;
            }
            case 0x30: case 0x31: case 0x32: case 0x33:
            case 0x34: case 0x35: case 0x36: case 0x37: { // LD reg-reg
                ins.mnem = Mnemonic::LD;
                ins.mame_base = "LD";
                ins.data_size = (sub - 0x30) >> 1;
                ins.sign_ext = ((sub - 0x30) & 1) != 0;
                ins.addr_mode = (op >> 22) & 3;
                ins.cache_bypass = ((op >> 15) & 1) != 0;
                ins.breg = get32_b(op);
                ins.creg = get32_c(op);
                ins.areg = get32_a(op);
                if (ins.breg == REG_LIMM || ins.creg == REG_LIMM) {
                    uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 4);
                    uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 6);
                    ins.words[2] = hi;
                    ins.words[3] = lo;
                    ins.limm = (uint32_t(hi) << 16) | lo;
                    ins.has_limm = true;
                    ins.size = 8;
                }
                break;
            }
            default:
                ins.mnem = Mnemonic::INVALID;
                ins.mame_base = "<illegal";
                ins.is_illegal = true;
                break;
            }
            break;
        }
        case 0x05: { // Group 05 ARC extensions
            uint8_t sub = (op >> 16) & 0x3f;
            switch (sub) {
            case 0x00: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ASL,    "ASL",    0, 0); break;
            case 0x01: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::LSR,    "LSR",    0, 0); break;
            case 0x02: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ASR,    "ASR",    0, 0); break;
            case 0x03: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ROR,    "ROR",    0, 0); break;
            case 0x04: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MUL64,  "MUL64",  2, 0); break;
            case 0x05: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MULU64, "MULU64", 2, 0); break;
            case 0x06: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ADDS,   "ADDS",   0, 0); break;
            case 0x07: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SUBS,   "SUBS",   0, 0); break;
            case 0x08: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::DIVAW,  "DIVAW",  0, 0); break;
            case 0x0a: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ASLS,   "ASLS",   0, 0); break;
            case 0x0b: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ASRS,   "ASRS",   0, 0); break;
            case 0x0c: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MULDW,  "MULDW",  0, 0); break;
            case 0x10: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MACDW,  "MACDW",  0, 0); break;
            case 0x14: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::MSUBDW, "MSUBDW", 0, 0); break;
            case 0x28: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ADDSDW, "ADDSDW", 0, 0); break;
            case 0x29: decode_04_common(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SUBSDW, "SUBSDW", 0, 0); break;
            case 0x2f: {
                uint8_t sub2 = op & 0x3f;
                switch (sub2) {
                case 0x00: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SWAP,  "SWAP");  break;
                case 0x01: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::NORM,  "NORM");  break;
                case 0x02: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::SAT16, "SAT16"); break;
                case 0x03: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::RND16, "RND16"); break;
                case 0x04: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ABSSW, "ABSSW"); break;
                case 0x05: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::ABSS,  "ABSS");  break;
                case 0x06: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::NEGSW, "NEGSW"); break;
                case 0x07: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::NEGS,  "NEGS");  break;
                case 0x08: decode_04_2f_sop(ins, mem, mem_size, base_addr, pc, op, Mnemonic::NORMW, "NORMW"); break;
                default:
                    ins.mnem = Mnemonic::INVALID;
                    ins.mame_base = "<illegal";
                    ins.is_illegal = true;
                    break;
                }
                break;
            }
            default:
                ins.mnem = Mnemonic::INVALID;
                ins.mame_base = "<illegal";
                ins.is_illegal = true;
                break;
            }
            break;
        }
        case 0x06: ins.mnem = Mnemonic::EXT06; ins.mame_base = "op"; ins.is_illegal = true; break;
        case 0x07: ins.mnem = Mnemonic::EXT07; ins.mame_base = "op"; ins.is_illegal = true; break;
        case 0x08: ins.mnem = Mnemonic::EXT08; ins.mame_base = "op"; ins.is_illegal = true; break;
        case 0x09: ins.mnem = Mnemonic::EXT09; ins.mame_base = "op"; ins.is_illegal = true; break;
        case 0x0a: ins.mnem = Mnemonic::EXT0A; ins.mame_base = "op"; ins.is_illegal = true; break;
        case 0x0b: ins.mnem = Mnemonic::EXT0B; ins.mame_base = "op"; ins.is_illegal = true; break;
        }
        return ins;
    }

    // 16-bit instructions (group 0x0c..0x1f)
    uint16_t op = hw0;
    ins.op_word = op;
    ins.size = 2;

    switch (group) {
    case 0x0c: {
        uint8_t sub = (op >> 3) & 3;
        ins.areg = get16_a(op);
        ins.breg = get16_b(op);
        ins.creg = get16_c(op);
        switch (sub) {
        case 0: ins.mnem = Mnemonic::LD_S;  ins.mame_base = "LD_S";  ins.data_size = 0; break;
        case 1: ins.mnem = Mnemonic::LDB_S; ins.mame_base = "LDB_S"; ins.data_size = 1; break;
        case 2: ins.mnem = Mnemonic::LDW_S; ins.mame_base = "LDW_S"; ins.data_size = 2; break;
        case 3: ins.mnem = Mnemonic::ADD_S; ins.mame_base = "ADD_S"; break;
        }
        break;
    }
    case 0x0d: {
        uint8_t sub = (op >> 3) & 3;
        ins.creg = get16_c(op);
        ins.areg = ins.creg;
        ins.breg = get16_b(op);
        ins.imm = int32_t(op & 7);
        ins.has_imm = true;
        switch (sub) {
        case 0: ins.mnem = Mnemonic::ADD_S; ins.mame_base = "ADD_S"; break;
        case 1: ins.mnem = Mnemonic::SUB_S; ins.mame_base = "SUB_S"; break;
        case 2: ins.mnem = Mnemonic::ASL_S; ins.mame_base = "ASL_S"; break;
        case 3: ins.mnem = Mnemonic::ASR_S; ins.mame_base = "ASR_S"; break;
        }
        break;
    }
    case 0x0e: {
        uint8_t sub = (op >> 3) & 3;
        ins.breg = get16_b(op);
        ins.hreg = get16_h(op);
        if (ins.hreg == REG_LIMM) {
            uint16_t hi = read_u16(mem, mem_size, base_addr, pc + 2);
            uint16_t lo = read_u16(mem, mem_size, base_addr, pc + 4);
            ins.words[1] = hi;
            ins.words[2] = lo;
            ins.limm = (uint32_t(hi) << 16) | lo;
            ins.has_limm = true;
            ins.size = 6;
        }
        switch (sub) {
        case 0: ins.mnem = Mnemonic::ADD_S; ins.mame_base = "ADD_S"; ins.areg = ins.breg; break;
        case 1: ins.mnem = Mnemonic::MOV_S; ins.mame_base = "MOV_S"; ins.areg = ins.breg; break;
        case 2: ins.mnem = Mnemonic::CMP_S; ins.mame_base = "CMP_S"; break;
        case 3: ins.mnem = Mnemonic::MOV_S; ins.mame_base = "MOV_S"; ins.areg = ins.hreg; break;
        }
        break;
    }
    case 0x0f: {
        uint8_t sub = op & 0x1f;
        if (sub == 0x00) {
            uint8_t sub2 = (op >> 5) & 7;
            switch (sub2) {
            case 0x00:
            case 0x01:
                ins.mnem = Mnemonic::J_S;
                ins.mame_base = "J_S";
                ins.breg = get16_b(op);
                ins.delay_slot = (sub2 == 1);
                ins.is_branch = true;
                ins.is_indirect = true;
                break;
            case 0x02:
            case 0x03:
                ins.mnem = Mnemonic::JL_S;
                ins.mame_base = "JL_S";
                ins.breg = get16_b(op);
                ins.delay_slot = (sub2 == 3);
                ins.is_branch = true;
                ins.is_call = true;
                ins.is_indirect = true;
                break;
            case 0x06:
                ins.mnem = Mnemonic::SUB_S;
                ins.mame_base = "SUB_S";
                ins.breg = get16_b(op);
                ins.areg = ins.breg;
                ins.cond = 2; // NE
                ins.is_conditional = true;
                break;
            case 0x07: {
                uint8_t sub3 = (op >> 8) & 7;
                switch (sub3) {
                case 0x00: ins.mnem = Mnemonic::NOP_S;   ins.mame_base = "NOP_S"; break;
                case 0x01: ins.mnem = Mnemonic::UNIMP_S; ins.mame_base = "UNIMP_S"; ins.is_system = true; ins.is_illegal = true; break;
                case 0x04:
                    ins.mnem = Mnemonic::JEQ_S; ins.mame_base = "JEQ_S";
                    ins.cond = 1; ins.is_conditional = true;
                    ins.is_branch = true; ins.is_indirect = true; ins.is_return = true;
                    break;
                case 0x05:
                    ins.mnem = Mnemonic::JNE_S; ins.mame_base = "JNE_S";
                    ins.cond = 2; ins.is_conditional = true;
                    ins.is_branch = true; ins.is_indirect = true; ins.is_return = true;
                    break;
                case 0x06:
                case 0x07:
                    ins.mnem = Mnemonic::J_S; ins.mame_base = "J_S";
                    ins.delay_slot = (sub3 == 7);
                    ins.is_branch = true; ins.is_indirect = true; ins.is_return = true;
                    break;
                default:
                    ins.mnem = Mnemonic::INVALID; ins.mame_base = "<illegal"; ins.is_illegal = true;
                    break;
                }
                break;
            }
            default:
                ins.mnem = Mnemonic::INVALID; ins.mame_base = "<illegal"; ins.is_illegal = true;
                break;
            }
        } else if (sub == 0x1e) {
            ins.mnem = Mnemonic::TRAP_S;
            ins.mame_base = "TRAP_S";
            ins.imm = (op >> 5) & 0x3f;
            ins.has_imm = true;
            ins.is_system = true;
        } else if (sub == 0x1f) {
            uint8_t sub2 = (op >> 5) & 0x3f;
            if (sub2 == 0x3f) {
                ins.mnem = Mnemonic::BRK_S;
                ins.mame_base = "BRK_S";
                ins.is_system = true;
            } else {
                ins.mnem = Mnemonic::INVALID;
                ins.mame_base = "<illegal";
                ins.is_illegal = true;
            }
        } else {
            ins.breg = get16_b(op);
            ins.creg = get16_c(op);
            ins.areg = ins.breg;
            switch (sub) {
            case 0x02: ins.mnem = Mnemonic::SUB_S;   ins.mame_base = "SUB_S";   break;
            case 0x04: ins.mnem = Mnemonic::AND_S;   ins.mame_base = "AND_S";   break;
            case 0x05: ins.mnem = Mnemonic::OR_S;    ins.mame_base = "OR_S";    break;
            case 0x06: ins.mnem = Mnemonic::BIC_S;   ins.mame_base = "BIC_S";   break;
            case 0x07: ins.mnem = Mnemonic::XOR_S;   ins.mame_base = "XOR_S";   break;
            case 0x0b: ins.mnem = Mnemonic::TST_S;   ins.mame_base = "TST_S";   break;
            case 0x0c: ins.mnem = Mnemonic::MUL64_S; ins.mame_base = "MUL64_S"; break;
            case 0x0d: ins.mnem = Mnemonic::SEXB_S;  ins.mame_base = "SEXB_S";  break;
            case 0x0e: ins.mnem = Mnemonic::SEXW_S;  ins.mame_base = "SEXW_S";  break;
            case 0x0f: ins.mnem = Mnemonic::EXTB_S;  ins.mame_base = "EXTB_S";  break;
            case 0x10: ins.mnem = Mnemonic::EXTW_S;  ins.mame_base = "EXTW_S";  break;
            case 0x11: ins.mnem = Mnemonic::ABS_S;   ins.mame_base = "ABS_S";   break;
            case 0x12: ins.mnem = Mnemonic::NOT_S;   ins.mame_base = "NOT_S";   break;
            case 0x13: ins.mnem = Mnemonic::NEG_S;   ins.mame_base = "NEG_S";   break;
            case 0x14: ins.mnem = Mnemonic::ADD1_S;  ins.mame_base = "ADD1_S";  break;
            case 0x15: ins.mnem = Mnemonic::ADD2_S;  ins.mame_base = "ADD2_S";  break;
            case 0x16: ins.mnem = Mnemonic::ADD3_S;  ins.mame_base = "ADD3_S";  break;
            case 0x18: ins.mnem = Mnemonic::ASL_S;   ins.mame_base = "ASL_S";   break;
            case 0x19: ins.mnem = Mnemonic::LSR_S;   ins.mame_base = "LSR_S";   break;
            case 0x1a: ins.mnem = Mnemonic::ASR_S;   ins.mame_base = "ASR_S";   break;
            case 0x1b: ins.mnem = Mnemonic::ASL1_S;  ins.mame_base = "ASL1_S";  break;
            case 0x1c: ins.mnem = Mnemonic::ASR1_S;  ins.mame_base = "ASR1_S";  break;
            case 0x1d: ins.mnem = Mnemonic::LSR1_S;  ins.mame_base = "LSR1_S";  break;
            default:
                ins.mnem = Mnemonic::INVALID;
                ins.mame_base = "<illegal";
                ins.is_illegal = true;
                break;
            }
        }
        break;
    }
    case 0x10:
        ins.mnem = Mnemonic::LD_S;  ins.mame_base = "LD_S";  ins.data_size = 0;
        ins.breg = get16_b(op); ins.creg = get16_c(op); ins.areg = ins.creg;
        ins.imm = int32_t((op & 0x1f) << 2); ins.has_imm = true;
        break;
    case 0x11:
        ins.mnem = Mnemonic::LDB_S; ins.mame_base = "LDB_S"; ins.data_size = 1;
        ins.breg = get16_b(op); ins.creg = get16_c(op); ins.areg = ins.creg;
        ins.imm = int32_t(op & 0x1f); ins.has_imm = true;
        break;
    case 0x12:
        ins.mnem = Mnemonic::LDW_S; ins.mame_base = "LDW_S"; ins.data_size = 2;
        ins.breg = get16_b(op); ins.creg = get16_c(op); ins.areg = ins.creg;
        ins.imm = int32_t((op & 0x1f) << 1); ins.has_imm = true;
        break;
    case 0x13:
        ins.mnem = Mnemonic::LDW_S; ins.mame_base = "LDW_S"; ins.data_size = 2; ins.sign_ext = true;
        ins.breg = get16_b(op); ins.creg = get16_c(op); ins.areg = ins.creg;
        ins.imm = int32_t((op & 0x1f) << 1); ins.has_imm = true;
        break;
    case 0x14:
        ins.mnem = Mnemonic::ST_S;  ins.mame_base = "ST_S";  ins.data_size = 0;
        ins.breg = get16_b(op); ins.creg = get16_c(op);
        ins.imm = int32_t((op & 0x1f) << 2); ins.has_imm = true;
        break;
    case 0x15:
        ins.mnem = Mnemonic::STB_S; ins.mame_base = "STB_S"; ins.data_size = 1;
        ins.breg = get16_b(op); ins.creg = get16_c(op);
        ins.imm = int32_t(op & 0x1f); ins.has_imm = true;
        break;
    case 0x16:
        ins.mnem = Mnemonic::STW_S; ins.mame_base = "STW_S"; ins.data_size = 2;
        ins.breg = get16_b(op); ins.creg = get16_c(op);
        ins.imm = int32_t((op & 0x1f) << 1); ins.has_imm = true;
        break;
    case 0x17: {
        uint8_t sub = (op >> 5) & 7;
        ins.breg = get16_b(op);
        ins.areg = ins.breg;
        ins.imm = int32_t(op & 0x1f);
        ins.has_imm = true;
        switch (sub) {
        case 0: ins.mnem = Mnemonic::ASL_S;  ins.mame_base = "ASL_S";  break;
        case 1: ins.mnem = Mnemonic::LSR_S;  ins.mame_base = "LSR_S";  break;
        case 2: ins.mnem = Mnemonic::ASR_S;  ins.mame_base = "ASR_S";  break;
        case 3: ins.mnem = Mnemonic::SUB_S;  ins.mame_base = "SUB_S";  break;
        case 4: ins.mnem = Mnemonic::BSET_S; ins.mame_base = "BSET_S"; break;
        case 5: ins.mnem = Mnemonic::BCLR_S; ins.mame_base = "BCLR_S"; break;
        case 6: ins.mnem = Mnemonic::BMSK_S; ins.mame_base = "BSMK_S"; break; // MAME typo: BSMK_S
        case 7: ins.mnem = Mnemonic::BTST_S; ins.mame_base = "BTST_S"; break;
        }
        break;
    }
    case 0x18: {
        uint8_t sub = (op >> 5) & 7;
        ins.breg = get16_b(op);
        ins.imm = int32_t((op & 0x1f) << 2);
        ins.has_imm = true;
        switch (sub) {
        case 0: ins.mnem = Mnemonic::LD_S;  ins.mame_base = "LD_S";  ins.areg = ins.breg; ins.data_size = 0; break;
        case 1: ins.mnem = Mnemonic::LDB_S; ins.mame_base = "LDB_S"; ins.areg = ins.breg; ins.data_size = 1; break;
        case 2: ins.mnem = Mnemonic::ST_S;  ins.mame_base = "ST_S";  ins.data_size = 0; break;
        case 3: ins.mnem = Mnemonic::STB_S; ins.mame_base = "STB_S"; ins.data_size = 1; break;
        case 4: ins.mnem = Mnemonic::ADD_S; ins.mame_base = "ADD_S"; ins.areg = ins.breg; break;
        case 5: {
            uint8_t sub2 = (op >> 8) & 7;
            if (sub2 == 0)      { ins.mnem = Mnemonic::ADD_S; ins.mame_base = "ADD_S"; ins.areg = 28; ins.breg = 28; }
            else if (sub2 == 1) { ins.mnem = Mnemonic::SUB_S; ins.mame_base = "SUB_S"; ins.areg = 28; ins.breg = 28; }
            else                { ins.mnem = Mnemonic::INVALID; ins.mame_base = "<illegal"; ins.is_illegal = true; }
            break;
        }
        case 6: {
            uint8_t sub2 = op & 0x1f;
            if (sub2 == 0x01)      { ins.mnem = Mnemonic::POP_S; ins.mame_base = "POP_S"; ins.areg = ins.breg; }
            else if (sub2 == 0x11) { ins.mnem = Mnemonic::POP_S; ins.mame_base = "POP_S"; ins.areg = REG_BLINK; }
            else                   { ins.mnem = Mnemonic::INVALID; ins.mame_base = "<illegal"; ins.is_illegal = true; }
            break;
        }
        case 7: {
            uint8_t sub2 = op & 0x1f;
            if (sub2 == 0x01)      { ins.mnem = Mnemonic::PUSH_S; ins.mame_base = "PUSH_S"; }
            else if (sub2 == 0x11) { ins.mnem = Mnemonic::PUSH_S; ins.mame_base = "PUSH_S"; ins.breg = REG_BLINK; }
            else                   { ins.mnem = Mnemonic::INVALID; ins.mame_base = "<illegal"; ins.is_illegal = true; }
            break;
        }
        }
        break;
    }
    case 0x19: {
        uint8_t sub = (op >> 9) & 3;
        int32_t s = sext(op & 0x1ff, 9);
        ins.areg = 0;
        ins.breg = 26; // GP
        ins.has_imm = true;
        switch (sub) {
        case 0: ins.mnem = Mnemonic::LD_S;  ins.mame_base = "LD_S";  ins.imm = s << 2; ins.data_size = 0; break;
        case 1: ins.mnem = Mnemonic::LDB_S; ins.mame_base = "LDB_S"; ins.imm = s;      ins.data_size = 1; break;
        case 2: ins.mnem = Mnemonic::LDW_S; ins.mame_base = "LDW_S"; ins.imm = s << 1; ins.data_size = 2; break;
        case 3: ins.mnem = Mnemonic::ADD_S; ins.mame_base = "ADD_S"; ins.imm = s << 2; break;
        }
        break;
    }
    case 0x1a:
        ins.mnem = Mnemonic::LD_S;
        ins.mame_base = "MOV_S"; // MAME prints "MOV_S b, [PCL, u10]" for LD_S b, [pcl, u10]
        ins.breg = get16_b(op);
        ins.areg = ins.breg;
        ins.imm = int32_t((op & 0xff) << 2);
        ins.has_imm = true;
        break;
    case 0x1b:
        ins.mnem = Mnemonic::MOV_S;
        ins.mame_base = "MOV_S";
        ins.breg = get16_b(op);
        ins.areg = ins.breg;
        ins.imm = int32_t(op & 0xff);
        ins.has_imm = true;
        break;
    case 0x1c: {
        uint8_t sub = (op >> 7) & 1;
        ins.breg = get16_b(op);
        ins.imm = int32_t(op & 0x7f);
        ins.has_imm = true;
        if (sub == 0) { ins.mnem = Mnemonic::ADD_S; ins.mame_base = "ADD_S"; ins.areg = ins.breg; }
        else          { ins.mnem = Mnemonic::CMP_S; ins.mame_base = "CMP_S"; }
        break;
    }
    case 0x1d: {
        uint8_t sub = (op >> 7) & 1;
        ins.breg = get16_b(op);
        int32_t s = sext(op & 0x7f, 7);
        ins.imm = 0;
        ins.has_imm = true;
        ins.is_branch = true;
        ins.is_conditional = true;
        ins.target_addr = (pc & 0xfffffffc) + uint32_t(s * 2);
        ins.has_target = true;
        if (sub == 0) { ins.mnem = Mnemonic::BREQ_S; ins.mame_base = "BREQ_S"; ins.cond = 1; }
        else          { ins.mnem = Mnemonic::BRNE_S; ins.mame_base = "BRNE_S"; ins.cond = 2; }
        break;
    }
    case 0x1e: {
        uint8_t sub = (op >> 9) & 3;
        ins.is_branch = true;
        if (sub < 3) {
            int32_t s = sext(op & 0x1ff, 9);
            ins.target_addr = (pc & 0xfffffffc) + uint32_t(s * 2);
            ins.has_target = true;
            if (sub == 0)      { ins.mnem = Mnemonic::B_S;   ins.mame_base = "B_S"; }
            else if (sub == 1) { ins.mnem = Mnemonic::BEQ_S; ins.mame_base = "BEQ_S"; ins.cond = 1; ins.is_conditional = true; }
            else               { ins.mnem = Mnemonic::BNE_S; ins.mame_base = "BNE_S"; ins.cond = 2; ins.is_conditional = true; }
        } else {
            uint8_t sub2 = (op >> 6) & 7;
            int32_t s = sext(op & 0x3f, 6);
            ins.target_addr = (pc & 0xfffffffc) + uint32_t(s * 2);
            ins.has_target = true;
            ins.is_conditional = true;
            switch (sub2) {
            case 0: ins.mnem = Mnemonic::BGT_S; ins.mame_base = "BGT_S"; ins.cond = 0x09; break;
            case 1: ins.mnem = Mnemonic::BGE_S; ins.mame_base = "BGE_S"; ins.cond = 0x0a; break;
            case 2: ins.mnem = Mnemonic::BLT_S; ins.mame_base = "BLT_S"; ins.cond = 0x0b; break;
            case 3: ins.mnem = Mnemonic::BLE_S; ins.mame_base = "BLE_S"; ins.cond = 0x0c; break;
            case 4: ins.mnem = Mnemonic::BHI_S; ins.mame_base = "BHI_S"; ins.cond = 0x0d; break;
            case 5: ins.mnem = Mnemonic::BHS_S; ins.mame_base = "BHS_S"; ins.cond = 0x06; break;
            case 6: ins.mnem = Mnemonic::BLO_S; ins.mame_base = "BLO_S"; ins.cond = 0x05; break;
            case 7: ins.mnem = Mnemonic::BLS_S; ins.mame_base = "BLS_S"; ins.cond = 0x0e; break;
            }
        }
        break;
    }
    case 0x1f: {
        int32_t s = sext(op & 0x7ff, 11);
        ins.mnem = Mnemonic::BL_S;
        ins.mame_base = "BL_S";
        ins.is_branch = true;
        ins.is_call = true;
        ins.target_addr = (pc & 0xfffffffc) + uint32_t(s * 4);
        ins.has_target = true;
        break;
    }
    }
    return ins;
}

} // namespace arc
