// license:BSD-3-Clause
// Adapted from MAME ARCompact core (copyright-holders: David Haywood)
#ifndef ARC_DECODER_H
#define ARC_DECODER_H

#include <cstdint>
#include <string>

namespace arc {

enum class Mnemonic : uint16_t {
    INVALID = 0,
    RESERVED,
    // 32-bit branches & jumps
    B, BL,
    BREQ, BRNE, BRLT, BRGE, BRLO, BRHS, BBIT0, BBIT1,
    J, JL, LP,
    // 32-bit load/store
    LD, ST, PUSH, POP,
    // 32-bit ALU (group 04)
    ADD, ADC, SUB, SBC, AND, OR, BIC, XOR,
    MAX, MIN, MOV, NOP, TST, CMP, RCMP, RSUB,
    BSET, BCLR, BTST, BXOR, BMSK,
    ADD1, ADD2, ADD3, SUB1, SUB2, SUB3,
    MPY, MPYH, MPYHU, MPYU,
    FLAG, LR, SR,
    // 32-bit SOP (04_2f)
    ASL, ASR, LSR, ROR, RRC, SEXB, SEXW, EXTB, EXTW, ABS, NOT, RLC, EX,
    // 32-bit ZOP (04_2f_3f)
    SLEEP, SWI, SYNC, RTIE, BRK,
    // 32-bit group 05
    MUL64, MULU64, ADDS, SUBS, DIVAW, ASLS, ASRS,
    MULDW, MACDW, MSUBDW, ADDSDW, SUBSDW,
    // 32-bit SOP (05_2f)
    SWAP, NORM, SAT16, RND16, ABSSW, ABSS, NEGSW, NEGS, NORMW,
    // 32-bit extensions (06..0b)
    EXT06, EXT07, EXT08, EXT09, EXT0A, EXT0B,
    // 16-bit instructions (_S)
    LD_S, LDB_S, LDW_S, ST_S, STB_S, STW_S,
    ADD_S, SUB_S, ASL_S, ASR_S, LSR_S,
    MOV_S, CMP_S,
    J_S, JL_S, JEQ_S, JNE_S,
    NOP_S, UNIMP_S,
    AND_S, OR_S, BIC_S, XOR_S, TST_S, MUL64_S,
    SEXB_S, SEXW_S, EXTB_S, EXTW_S, ABS_S, NOT_S, NEG_S,
    ADD1_S, ADD2_S, ADD3_S,
    ASL1_S, ASR1_S, LSR1_S,
    TRAP_S, BRK_S,
    BSET_S, BCLR_S, BMSK_S, BTST_S,
    POP_S, PUSH_S,
    BREQ_S, BRNE_S,
    B_S, BEQ_S, BNE_S, BGT_S, BGE_S, BLT_S, BLE_S, BHI_S, BHS_S, BLO_S, BLS_S,
    BL_S
};

struct Instruction {
    uint32_t addr = 0;
    uint8_t  size = 0;           // 2, 4, 6, or 8 bytes
    uint16_t words[4] = {0};     // raw 16-bit little-endian halfwords
    uint32_t op_word = 0;        // 16-bit op or 32-bit (hw0<<16 | hw1)
    Mnemonic mnem = Mnemonic::INVALID;
    const char* mame_base = "";  // base mnemonic matching MAME output

    // Operands
    uint8_t  areg = 0xFF;
    uint8_t  breg = 0xFF;
    uint8_t  creg = 0xFF;
    uint8_t  hreg = 0xFF;
    uint8_t  p_mode = 0;         // 32-bit format mode (0..3)
    uint8_t  m_mode = 0;         // sub-mode for p=3 (0=reg, 1=u6)
    int32_t  imm = 0;            // signed/unsigned immediate (already shifted if applicable)
    bool     has_imm = false;
    uint32_t limm = 0;
    bool     has_limm = false;

    // Modifiers
    uint8_t  cond = 0;           // 0 = AL (unconditional), 1..31 = condition code
    bool     flag_set = false;   // .F
    bool     delay_slot = false; // .D
    uint8_t  data_size = 0;      // 0=dword, 1=byte, 2=word (ZZ field)
    bool     sign_ext = false;   // .X
    uint8_t  addr_mode = 0;      // 0=none, 1=.AW/.A, 2=.AB, 3=.AS
    bool     cache_bypass = false; // .DI

    // Control flow classification
    bool     is_branch = false;      // B, Bcc, BRcc, BBITx, J, B_S, BRcc_S, J_S, LP
    bool     is_conditional = false;
    bool     is_call = false;        // BL, BLcc, JL, JLcc, BL_S, JL_S
    bool     is_indirect = false;    // J/JL [reg] (where reg != LIMM)
    bool     is_return = false;      // J/J_S/JEQ_S/JNE_S [blink] or RTIE
    bool     is_loop = false;        // LP / LPcc
    bool     is_system = false;      // SLEEP, SWI, SYNC, RTIE, BRK, TRAP_S, BRK_S, UNIMP_S
    bool     is_illegal = false;     // illegal or reserved encoding
    bool     has_target = false;     // true if target_addr is a known static PC target
    uint32_t target_addr = 0;        // branch target or LP loop-end address
};

// Decode a single instruction at `pc` reading from `mem` (size `mem_size`, mapped at `base_addr`).
Instruction decode_one(const uint8_t* mem, size_t mem_size, uint32_t base_addr, uint32_t pc);

const char* mnemonic_name(Mnemonic m);

} // namespace arc

#endif // ARC_DECODER_H
