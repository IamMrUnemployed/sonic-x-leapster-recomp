// Phase 3: ARCompact Static C++ Code Generator
// Translates BIOS (.text: 0x40020000..0x4008C014) and Cartridge (.text: 0x80002010..0x800EF2A0)
// into native C++ translation units with all immediates, branch targets, register numbers,
// addressing modes, and condition codes resolved at compile time.

#include "../decoder/arc_decoder.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

struct JumpTable {
    uint32_t load_pc = 0;
    uint32_t jump_pc = 0;
    uint32_t table_addr = 0;
    uint32_t count = 0;
    std::vector<uint32_t> targets;
};

struct ModuleCode {
    std::string name;
    std::string prefix;
    uint32_t base_addr = 0;
    uint32_t text_start = 0;
    uint32_t text_end = 0;
    std::vector<uint8_t> rom;
    std::vector<bool> is_jtab_byte;
    std::map<uint32_t, arc::Instruction> insns;

    uint32_t read_u32_le(uint32_t addr) const {
        uint32_t off = addr - base_addr;
        if (off + 4 > rom.size()) return 0;
        return uint32_t(rom[off]) |
               (uint32_t(rom[off + 1]) << 8) |
               (uint32_t(rom[off + 2]) << 16) |
               (uint32_t(rom[off + 3]) << 24);
    }

    uint16_t read_u16_le(uint32_t addr) const {
        uint32_t off = addr - base_addr;
        if (off + 2 > rom.size()) return 0;
        return uint16_t(rom[off]) | (uint16_t(rom[off + 1]) << 8);
    }

    bool in_text(uint32_t addr) const {
        return addr >= text_start && addr < text_end && ((addr & 1) == 0);
    }
};

static bool load_file(const char* path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    size_t sz = (size_t)f.tellg();
    f.seekg(0, std::ios::beg);
    out.resize(sz);
    f.read(reinterpret_cast<char*>(out.data()), sz);
    return true;
}

static void discover_and_decode(ModuleCode& m) {
    m.is_jtab_byte.assign(m.rom.size(), false);

    // Step 1: Discover inline LD.AS jump tables so their data words aren't misdecoded
    for (uint32_t addr = m.text_start; addr + 8 <= m.text_end; addr += 2) {
        if (m.is_jtab_byte[addr - m.base_addr]) continue;
        uint16_t hw0 = m.read_u16_le(addr);
        uint16_t hw1 = m.read_u16_le(addr + 2);
        if (hw0 != 0x26F0 || (hw1 & 0xFC3F) != 0x700C) continue;

        arc::Instruction ld_insn = arc::decode_one(m.rom.data(), m.rom.size(), m.base_addr, addr);
        if (ld_insn.mnem != arc::Mnemonic::LD || ld_insn.size != 8 || !ld_insn.has_limm) continue;
        uint32_t table_addr = ld_insn.limm;
        if (!m.in_text(table_addr)) continue;

        uint32_t j_pc = 0;
        uint32_t scan = addr + 8;
        for (int step = 0; step < 3 && scan < m.text_end; ++step) {
            arc::Instruction nxt = arc::decode_one(m.rom.data(), m.rom.size(), m.base_addr, scan);
            if ((nxt.mnem == arc::Mnemonic::J_S || nxt.mnem == arc::Mnemonic::J) &&
                nxt.is_indirect && nxt.breg == 12) {
                j_pc = scan;
                break;
            }
            scan += nxt.size;
        }
        if (j_pc == 0) continue;

        uint32_t bound_count = 0;
        for (uint32_t back = 2; back <= 16 && addr >= m.text_start + back; back += 2) {
            uint32_t b_addr = addr - back;
            if (m.is_jtab_byte[b_addr - m.base_addr]) break;
            arc::Instruction prev = arc::decode_one(m.rom.data(), m.rom.size(), m.base_addr, b_addr);
            if (prev.addr + prev.size > addr) continue;
            if (prev.mnem == arc::Mnemonic::BRHS && prev.has_imm && prev.size == 4 && (addr - b_addr) <= 8) {
                if (prev.imm > 0 && prev.imm <= 512) {
                    bound_count = (uint32_t)prev.imm;
                    break;
                }
            } else if ((prev.mnem == arc::Mnemonic::CMP_S || prev.mnem == arc::Mnemonic::CMP) &&
                       prev.has_imm && (addr - b_addr) <= 12) {
                arc::Instruction br = arc::decode_one(m.rom.data(), m.rom.size(), m.base_addr, b_addr + prev.size);
                if (br.mnem == arc::Mnemonic::B && (br.cond == 0x0D || br.cond == 0x06)) {
                    if (prev.imm >= 0 && prev.imm <= 512) {
                        bound_count = (uint32_t)prev.imm + (br.cond == 0x0D ? 1u : 0u);
                        break;
                    }
                }
            }
        }

        uint32_t max_entries = bound_count > 0 ? bound_count : 512;
        uint32_t min_target = m.text_end;
        uint32_t count = 0;
        for (uint32_t i = 0; i < max_entries; ++i) {
            uint32_t entry_addr = table_addr + i * 4;
            if (entry_addr + 4 > m.text_end) break;
            if (bound_count == 0 && entry_addr >= min_target) break;
            uint32_t tgt = m.read_u32_le(entry_addr);
            if (!m.in_text(tgt)) break;
            count++;
            if (tgt > table_addr && tgt < min_target) {
                min_target = tgt;
            }
        }
        if (count == 0) continue;
        for (uint32_t b = table_addr; b < table_addr + count * 4; ++b) {
            m.is_jtab_byte[b - m.base_addr] = true;
        }
    }

    // Step 2: Linear sweep decode of all instructions in .text
    uint32_t pc = m.text_start;
    while (pc < m.text_end) {
        if (m.is_jtab_byte[pc - m.base_addr]) {
            pc += 2;
            continue;
        }
        uint16_t hw0 = m.read_u16_le(pc);
        if (hw0 == 0x0000) {
            uint16_t hw1 = (pc + 2 < m.text_end) ? m.read_u16_le(pc + 2) : 0;
            if (hw1 == 0x0000) {
                pc += 2;
                continue;
            }
        }
        arc::Instruction insn = arc::decode_one(m.rom.data(), m.rom.size(), m.base_addr, pc);
        if (insn.size == 0) {
            pc += 2;
            continue;
        }
        m.insns[pc] = insn;
        pc += insn.size;
    }
}

static std::string hex32(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08xu", v);
    return buf;
}

static std::string reg_read_expr(uint8_t reg, const arc::Instruction& ins) {
    if (reg == 62) return hex32(ins.limm);
    if (reg == 63) return hex32(ins.addr & 0xfffffffcu);
    if (reg >= 32 && reg < 56) {
        return "cpu.xy_read(" + std::to_string(reg) + ")";
    }
    return "cpu.regs[" + std::to_string(reg) + "]";
}

static std::string reg_write_stmt(uint8_t reg, const std::string& val_expr) {
    if (reg == 62 || reg == 63) {
        // Evaluate val_expr for side effects (e.g. flags / memory load) even when dst is LIMM (<no dst>)
        return "(void)(" + val_expr + ");";
    }
    if (reg >= 32 && reg < 56) {
        return "cpu.xy_write(" + std::to_string(reg) + ", " + val_expr + ");";
    }
    return "cpu.regs[" + std::to_string(reg) + "] = " + val_expr + ";";
}

// Helper for 32-bit group 04 & group 05 instructions using decode_04_common
static void emit_04_src1_src2(const arc::Instruction& ins, std::string& src1, std::string& src2,
                              std::string& cond_prefix, bool b_reserved = false) {
    src1 = b_reserved ? "0u" : reg_read_expr(ins.breg, ins);
    if (ins.p_mode == 0) {
        src2 = reg_read_expr(ins.creg, ins);
    } else if (ins.p_mode == 1 || ins.p_mode == 2) {
        src2 = hex32(static_cast<uint32_t>(ins.imm));
    } else {
        if (ins.m_mode == 0) src2 = reg_read_expr(ins.creg, ins);
        else src2 = hex32(static_cast<uint32_t>(ins.imm));
        if (ins.cond != 0) {
            cond_prefix = "if (cpu.check_cc(" + std::to_string(ins.cond) + ")) ";
        }
    }
}

static std::string emit_instruction_code(const arc::Instruction& ins) {
    using arc::Mnemonic;
    uint32_t pc = ins.addr;
    uint32_t next_pc = pc + ins.size;
    std::string next_str = hex32(next_pc);
    std::string tgt_str = hex32(ins.target_addr);
    std::string f_str = ins.flag_set ? "true" : "false";
    std::string d_str = ins.delay_slot ? "true" : "false";

    uint8_t group = (ins.words[0] >> 11) & 0x1f;

    // 32-bit instructions (groups 0x00..0x0b)
    if (group < 0x0c) {
        switch (ins.mnem) {
        case Mnemonic::B:
        case Mnemonic::BL: {
            bool is_link = (ins.mnem == Mnemonic::BL);
            std::string link_str = is_link ? "true" : "false";
            if (ins.cond == 0) {
                return "return cpu.take_br(" + tgt_str + ", " + d_str + ", " + next_str + ", " + link_str + ");";
            } else {
                return "if (cpu.check_cc(" + std::to_string(ins.cond) + ")) return cpu.take_br(" +
                       tgt_str + ", " + d_str + ", " + next_str + ", " + link_str + "); return " + next_str + ";";
            }
        }
        case Mnemonic::BREQ:
        case Mnemonic::BRNE:
        case Mnemonic::BRLT:
        case Mnemonic::BRGE:
        case Mnemonic::BRLO:
        case Mnemonic::BRHS:
        case Mnemonic::BBIT0:
        case Mnemonic::BBIT1: {
            std::string b_expr = reg_read_expr(ins.breg, ins);
            std::string c_expr = ins.has_imm ? hex32(static_cast<uint32_t>(ins.imm)) : reg_read_expr(ins.creg, ins);
            std::string cmp_expr;
            switch (ins.mnem) {
            case Mnemonic::BREQ:  cmp_expr = "(" + b_expr + " == " + c_expr + ")"; break;
            case Mnemonic::BRNE:  cmp_expr = "(" + b_expr + " != " + c_expr + ")"; break;
            case Mnemonic::BRLT:  cmp_expr = "(static_cast<int32_t>(" + b_expr + ") < static_cast<int32_t>(" + c_expr + "))"; break;
            case Mnemonic::BRGE:  cmp_expr = "(static_cast<int32_t>(" + b_expr + ") >= static_cast<int32_t>(" + c_expr + "))"; break;
            case Mnemonic::BRLO:  cmp_expr = "(" + b_expr + " < " + c_expr + ")"; break;
            case Mnemonic::BRHS:  cmp_expr = "(" + b_expr + " >= " + c_expr + ")"; break;
            case Mnemonic::BBIT0: cmp_expr = "(!(" + b_expr + " & (1u << (" + c_expr + " & 0x1fu))))"; break;
            case Mnemonic::BBIT1: cmp_expr = "((" + b_expr + " & (1u << (" + c_expr + " & 0x1fu))) != 0)"; break;
            default: break;
            }
            return "if " + cmp_expr + " return cpu.take_br(" + tgt_str + ", " + d_str + ", " + next_str + ", false); return " + next_str + ";";
        }
        case Mnemonic::LD:
        case Mnemonic::POP: {
            std::string base_expr = reg_read_expr(ins.breg, ins);
            std::string off_expr;
            if (group == 0x02) {
                off_expr = hex32(static_cast<uint32_t>(ins.imm));
            } else {
                off_expr = reg_read_expr(ins.creg, ins);
            }
            uint32_t shift = 0;
            if (ins.addr_mode == 3) {
                if (ins.data_size == 0) shift = 2;
                else if (ins.data_size == 2) shift = 1;
            }
            std::string shifted_off = shift ? ("(" + off_expr + " << " + std::to_string(shift) + ")") : off_expr;
            std::string addr_calc;
            std::string wb_stmt;
            if (ins.addr_mode == 0 || ins.addr_mode == 3) {
                addr_calc = "uint32_t addr = " + base_expr + " + " + shifted_off + ";";
            } else if (ins.addr_mode == 1) { // .A pre-increment
                addr_calc = "uint32_t addr = " + base_expr + " + " + shifted_off + ";";
                wb_stmt = " " + reg_write_stmt(ins.breg, "addr");
            } else if (ins.addr_mode == 2) { // .AB post-increment
                addr_calc = "uint32_t base = " + base_expr + "; uint32_t addr = base;";
                wb_stmt = " " + reg_write_stmt(ins.breg, "base + " + shifted_off);
            }
            std::string read_expr;
            if (ins.data_size == 0) {
                read_expr = "cpu.read32(addr)";
            } else if (ins.data_size == 1) {
                read_expr = ins.sign_ext ? "ArcCpu::sext8(cpu.read8(addr))" : "uint32_t(cpu.read8(addr))";
            } else if (ins.data_size == 2) {
                read_expr = ins.sign_ext ? "ArcCpu::sext16(cpu.read16(addr))" : "uint32_t(cpu.read16(addr))";
            } else {
                read_expr = "0u";
            }
            // Note: in MAME arcompact_execute_ops_02to03.cpp and 04_3x.cpp, memory is read first into `data`,
            // then address writeback happens (`SETREG(breg, ...)`), then destination register is written (`SETREG(areg, data)`).
            // So if `areg == breg`, `areg` wins!
            return "{ " + addr_calc + " uint32_t data = " + read_expr + ";" + wb_stmt + " " +
                   reg_write_stmt(ins.areg, "data") + " return " + next_str + "; }";
        }
        case Mnemonic::ST:
        case Mnemonic::PUSH: {
            std::string base_expr = reg_read_expr(ins.breg, ins);
            std::string val_expr = reg_read_expr(ins.creg, ins);
            std::string off_expr = hex32(static_cast<uint32_t>(ins.imm));
            uint32_t shift = 0;
            if (ins.addr_mode == 3) {
                if (ins.data_size == 0) shift = 2;
                else if (ins.data_size == 2) shift = 1;
            }
            std::string shifted_off = shift ? ("(" + off_expr + " << " + std::to_string(shift) + ")") : off_expr;
            std::string addr_calc;
            std::string wb_stmt;
            if (ins.addr_mode == 0 || ins.addr_mode == 3) {
                addr_calc = "uint32_t addr = " + base_expr + " + " + shifted_off + ";";
            } else if (ins.addr_mode == 1) { // .A pre-increment
                addr_calc = "uint32_t addr = " + base_expr + " + " + shifted_off + ";";
                wb_stmt = " " + reg_write_stmt(ins.breg, "addr");
            } else if (ins.addr_mode == 2) { // .AB post-increment
                addr_calc = "uint32_t base = " + base_expr + "; uint32_t addr = base;";
                wb_stmt = " " + reg_write_stmt(ins.breg, "base + " + shifted_off);
            }
            std::string write_stmt;
            if (ins.data_size == 0) write_stmt = "cpu.write32(addr, val);";
            else if (ins.data_size == 1) write_stmt = "cpu.write8(addr, uint8_t(val));";
            else if (ins.data_size == 2) write_stmt = "cpu.write16(addr, uint16_t(val));";
            // Note: in MAME arcompact_execute_ops_02to03.cpp, `creg` is read BEFORE `breg` writeback!
            return "{ uint32_t val = " + val_expr + "; " + addr_calc + " " + write_stmt + wb_stmt + " return " + next_str + "; }";
        }
        case Mnemonic::ADD:
        case Mnemonic::ADC:
        case Mnemonic::SUB:
        case Mnemonic::SBC:
        case Mnemonic::AND:
        case Mnemonic::OR:
        case Mnemonic::BIC:
        case Mnemonic::XOR:
        case Mnemonic::MAX:
        case Mnemonic::MIN:
        case Mnemonic::RSUB:
        case Mnemonic::BSET:
        case Mnemonic::BCLR:
        case Mnemonic::BXOR:
        case Mnemonic::BMSK:
        case Mnemonic::ADD1:
        case Mnemonic::ADD2:
        case Mnemonic::ADD3:
        case Mnemonic::SUB1:
        case Mnemonic::SUB2:
        case Mnemonic::SUB3:
        case Mnemonic::ADDS:
        case Mnemonic::SUBS: {
            std::string s1, s2, cond_pfx;
            emit_04_src1_src2(ins, s1, s2, cond_pfx);
            const char* fn = "";
            switch (ins.mnem) {
            case Mnemonic::ADD:  fn = "op_add";  break;
            case Mnemonic::ADC:  fn = "op_adc";  break;
            case Mnemonic::SUB:  fn = "op_sub";  break;
            case Mnemonic::SBC:  fn = "op_sbc";  break;
            case Mnemonic::AND:  fn = "op_and";  break;
            case Mnemonic::OR:   fn = "op_or";   break;
            case Mnemonic::BIC:  fn = "op_bic";  break;
            case Mnemonic::XOR:  fn = "op_xor";  break;
            case Mnemonic::MAX:  fn = "op_max";  break;
            case Mnemonic::MIN:  fn = "op_min";  break;
            case Mnemonic::RSUB: fn = "op_rsub"; break;
            case Mnemonic::BSET: fn = "op_bset"; break;
            case Mnemonic::BCLR: fn = "op_bclr"; break;
            case Mnemonic::BXOR: fn = "op_bxor"; break;
            case Mnemonic::BMSK: fn = "op_bmsk"; break;
            case Mnemonic::ADD1: fn = "op_add1"; break;
            case Mnemonic::ADD2: fn = "op_add2"; break;
            case Mnemonic::ADD3: fn = "op_add3"; break;
            case Mnemonic::SUB1: fn = "op_sub1"; break;
            case Mnemonic::SUB2: fn = "op_sub2"; break;
            case Mnemonic::SUB3: fn = "op_sub3"; break;
            case Mnemonic::ADDS: fn = "op_adds"; break;
            case Mnemonic::SUBS: fn = "op_subs"; break;
            default: break;
            }
            std::string call = std::string("cpu.") + fn + "(" + s1 + ", " + s2 + ", " + f_str + ")";
            return cond_pfx + "{ " + reg_write_stmt(ins.areg, call) + " } return " + next_str + ";";
        }
        case Mnemonic::TST:
        case Mnemonic::CMP:
        case Mnemonic::RCMP:
        case Mnemonic::BTST: {
            std::string s1, s2, cond_pfx;
            emit_04_src1_src2(ins, s1, s2, cond_pfx);
            const char* fn = "";
            switch (ins.mnem) {
            case Mnemonic::TST:  fn = "op_tst";  break;
            case Mnemonic::CMP:  fn = "op_cmp";  break;
            case Mnemonic::RCMP: fn = "op_rcmp"; break;
            case Mnemonic::BTST: fn = "op_btst"; break;
            default: break;
            }
            return cond_pfx + "cpu." + fn + "(" + s1 + ", " + s2 + "); return " + next_str + ";";
        }
        case Mnemonic::MOV: {
            std::string s1, s2, cond_pfx;
            emit_04_src1_src2(ins, s1, s2, cond_pfx, true);
            std::string body = "uint32_t r = " + s2 + "; ";
            if (ins.flag_set) body += "cpu.do_flags_nz(r); ";
            body += reg_write_stmt(ins.breg, "r");
            return cond_pfx + "{ " + body + " } return " + next_str + ";";
        }
        case Mnemonic::NOP:
            return "return " + next_str + ";";
        case Mnemonic::FLAG: {
            std::string s1, s2, cond_pfx;
            emit_04_src1_src2(ins, s1, s2, cond_pfx, true);
            return cond_pfx + "cpu.op_flag(" + s2 + "); return " + next_str + ";";
        }
        case Mnemonic::J:
        case Mnemonic::JL: {
            bool is_link = (ins.mnem == Mnemonic::JL);
            std::string link_str = is_link ? "true" : "false";
            std::string cond_pfx;
            if (ins.p_mode == 3 && ins.cond != 0) {
                cond_pfx = "if (cpu.check_cc(" + std::to_string(ins.cond) + ")) ";
            }
            if (ins.p_mode == 0 || (ins.p_mode == 3 && ins.m_mode == 0)) {
                if (ins.creg == 62) {
                    return cond_pfx + "return cpu.take_j_addr(" + d_str + ", " + link_str + ", " +
                           hex32(ins.limm) + ", " + next_str + ");" + (cond_pfx.empty() ? "" : (" return " + next_str + ";"));
                } else {
                    std::string reg_val = reg_read_expr(ins.creg, ins);
                    return cond_pfx + "return cpu.take_j_reg(" + d_str + ", " + link_str + ", " +
                           std::to_string(ins.creg) + ", " + reg_val + ", " + next_str + ", " + f_str + ");" +
                           (cond_pfx.empty() ? "" : (" return " + next_str + ";"));
                }
            } else {
                return cond_pfx + "return cpu.take_j_addr(" + d_str + ", " + link_str + ", " +
                       hex32(static_cast<uint32_t>(ins.imm)) + ", " + next_str + ");" +
                       (cond_pfx.empty() ? "" : (" return " + next_str + ";"));
            }
        }
        case Mnemonic::LP: {
            if (ins.p_mode == 2) {
                return "cpu.lp_start = " + next_str + "; cpu.lp_end = " + tgt_str + "; return " + next_str + ";";
            } else {
                return "if (cpu.check_cc(" + std::to_string(ins.cond) + ")) { cpu.lp_start = " + next_str +
                       "; cpu.lp_end = " + tgt_str + "; return " + next_str +
                       "; } else { cpu.allow_loop_check = false; return " + tgt_str + "; }";
            }
        }
        case Mnemonic::LR: {
            std::string addr_expr = (ins.p_mode == 0) ? reg_read_expr(ins.creg, ins) : hex32(static_cast<uint32_t>(ins.imm));
            return reg_write_stmt(ins.breg, "cpu.read_aux(" + addr_expr + ")") + " return " + next_str + ";";
        }
        case Mnemonic::SR: {
            std::string val_expr = reg_read_expr(ins.breg, ins);
            std::string addr_expr = (ins.p_mode == 0) ? reg_read_expr(ins.creg, ins) : hex32(static_cast<uint32_t>(ins.imm));
            return "cpu.write_aux(" + addr_expr + ", " + val_expr + "); return " + next_str + ";";
        }
        case Mnemonic::ASL:
        case Mnemonic::ASR:
        case Mnemonic::LSR:
        case Mnemonic::ROR: {
            if (group == 0x04) {
                // Single-bit SOP (04_2f)
                std::string s = (ins.p_mode == 0) ? reg_read_expr(ins.creg, ins) : hex32(static_cast<uint32_t>(ins.imm));
                const char* fn = "";
                switch (ins.mnem) {
                case Mnemonic::ASL: fn = "op_asl_single"; break;
                case Mnemonic::ASR: fn = "op_asr_single"; break;
                case Mnemonic::LSR: fn = "op_lsr_single"; break;
                case Mnemonic::ROR: fn = "op_ror_single"; break;
                default: break;
                }
                return reg_write_stmt(ins.breg, std::string("cpu.") + fn + "(" + s + ", " + f_str + ")") + " return " + next_str + ";";
            } else {
                // Multi-bit shift (group 05)
                std::string s1, s2, cond_pfx;
                emit_04_src1_src2(ins, s1, s2, cond_pfx);
                const char* fn = "";
                switch (ins.mnem) {
                case Mnemonic::ASL: fn = "op_asl_multi"; break;
                case Mnemonic::ASR: fn = "op_asr_multi"; break;
                case Mnemonic::LSR: fn = "op_lsr_multi"; break;
                case Mnemonic::ROR: fn = "op_ror_multi"; break;
                default: break;
                }
                std::string call = std::string("cpu.") + fn + "(" + s1 + ", " + s2 + ", " + f_str + ")";
                return cond_pfx + "{ " + reg_write_stmt(ins.areg, call) + " } return " + next_str + ";";
            }
        }
        case Mnemonic::RRC:
        case Mnemonic::SEXB:
        case Mnemonic::SEXW:
        case Mnemonic::EXTB:
        case Mnemonic::EXTW:
        case Mnemonic::ABS:
        case Mnemonic::NOT:
        case Mnemonic::RLC:
        case Mnemonic::SWAP:
        case Mnemonic::NORM:
        case Mnemonic::NORMW:
        case Mnemonic::RND16:
        case Mnemonic::NEGS: {
            std::string s = (ins.p_mode == 0) ? reg_read_expr(ins.creg, ins) : hex32(static_cast<uint32_t>(ins.imm));
            const char* fn = "";
            switch (ins.mnem) {
            case Mnemonic::RRC:   fn = "op_rrc_single"; break;
            case Mnemonic::SEXB:  fn = "op_sexb";       break;
            case Mnemonic::SEXW:  fn = "op_sexw";       break;
            case Mnemonic::EXTB:  fn = "op_extb";       break;
            case Mnemonic::EXTW:  fn = "op_extw";       break;
            case Mnemonic::ABS:   fn = "op_abs";        break;
            case Mnemonic::NOT:   fn = "op_not";        break;
            case Mnemonic::RLC:   fn = "op_rlc_single"; break;
            case Mnemonic::SWAP:  fn = "op_swap";       break;
            case Mnemonic::NORM:  fn = "op_norm";       break;
            case Mnemonic::NORMW: fn = "op_normw";      break;
            case Mnemonic::RND16: fn = "op_rnd16";      break;
            case Mnemonic::NEGS:  fn = "op_negs";       break;
            default: break;
            }
            return reg_write_stmt(ins.breg, std::string("cpu.") + fn + "(" + s + ", " + f_str + ")") + " return " + next_str + ";";
        }
        case Mnemonic::EX: {
            // EX b, [c] or EX b, [u6]
            std::string addr_expr = (ins.p_mode == 0) ? reg_read_expr(ins.creg, ins) : hex32(static_cast<uint32_t>(ins.imm));
            std::string b_val = reg_read_expr(ins.breg, ins);
            return "{ uint32_t addr = " + addr_expr + "; uint32_t old_val = cpu.read32(addr); cpu.write32(addr, " +
                   b_val + "); " + reg_write_stmt(ins.breg, "old_val") + " return " + next_str + "; }";
        }
        case Mnemonic::MUL64:
        case Mnemonic::MULU64: {
            std::string s1, s2, cond_pfx;
            emit_04_src1_src2(ins, s1, s2, cond_pfx);
            const char* fn = (ins.mnem == Mnemonic::MUL64) ? "op_mul64" : "op_mulu64";
            return cond_pfx + "cpu." + fn + "(" + s1 + ", " + s2 + "); return " + next_str + ";";
        }
        case Mnemonic::MULDW:
        case Mnemonic::MACDW:
        case Mnemonic::MSUBDW: {
            std::string s1, s2, cond_pfx;
            emit_04_src1_src2(ins, s1, s2, cond_pfx);
            int op_code = (ins.mnem == Mnemonic::MULDW) ? 0 : ((ins.mnem == Mnemonic::MACDW) ? 1 : -1);
            std::string call = "cpu.dsp_multiply(" + s1 + ", " + s2 + ", " + std::to_string(op_code) + ", " + f_str + ")";
            return cond_pfx + "{ " + reg_write_stmt(ins.areg, call) + " } return " + next_str + ";";
        }
        case Mnemonic::SLEEP:
        case Mnemonic::SYNC:
        case Mnemonic::SWI:
        case Mnemonic::BRK:
            return "return " + next_str + ";";
        case Mnemonic::RTIE: {
            // Restore from interrupt level 2 or 1
            return "if (cpu.aux_irq_lv12 & 2) { cpu.aux_irq_lv12 &= ~2u; cpu.status32 = cpu.status32_l2; cpu.allow_loop_check = false; return cpu.regs[REG_ILINK2]; } "
                   "else { cpu.aux_irq_lv12 &= ~1u; cpu.status32 = cpu.status32_l1; cpu.allow_loop_check = false; return cpu.regs[REG_ILINK1]; }";
        }
        default:
            return "return " + next_str + ";";
        }
    }

    // 16-bit instructions (groups 0x0c..0x1f)
    uint16_t op = ins.words[0];
    switch (group) {
    case 0x0c: {
        uint8_t sub = (op >> 3) & 3;
        std::string b_expr = reg_read_expr(ins.breg, ins);
        std::string c_expr = reg_read_expr(ins.creg, ins);
        if (sub == 0) return reg_write_stmt(ins.areg, "cpu.read32(" + b_expr + " + " + c_expr + ")") + " return " + next_str + ";";
        if (sub == 1) return reg_write_stmt(ins.areg, "uint32_t(cpu.read8(" + b_expr + " + " + c_expr + "))") + " return " + next_str + ";";
        if (sub == 2) return reg_write_stmt(ins.areg, "uint32_t(cpu.read16(" + b_expr + " + " + c_expr + "))") + " return " + next_str + ";";
        if (sub == 3) return reg_write_stmt(ins.areg, b_expr + " + " + c_expr) + " return " + next_str + ";";
        break;
    }
    case 0x0d: {
        uint8_t sub = (op >> 3) & 3;
        std::string b_expr = reg_read_expr(ins.breg, ins);
        uint32_t u = uint32_t(ins.imm);
        std::string u_expr = hex32(u);
        if (sub == 0) return reg_write_stmt(ins.creg, b_expr + " + " + u_expr) + " return " + next_str + ";";
        if (sub == 1) return reg_write_stmt(ins.creg, b_expr + " - " + u_expr) + " return " + next_str + ";";
        if (sub == 2) return reg_write_stmt(ins.creg, b_expr + " << " + std::to_string(u)) + " return " + next_str + ";";
        if (sub == 3) return reg_write_stmt(ins.creg, "uint32_t(static_cast<int32_t>(" + b_expr + ") >> " + std::to_string(u) + ")") + " return " + next_str + ";";
        break;
    }
    case 0x0e: {
        uint8_t sub = (op >> 3) & 3;
        std::string b_expr = reg_read_expr(ins.breg, ins);
        std::string h_expr = reg_read_expr(ins.hreg, ins);
        if (sub == 0) return reg_write_stmt(ins.breg, b_expr + " + " + h_expr) + " return " + next_str + ";";
        if (sub == 1) return reg_write_stmt(ins.breg, h_expr) + " return " + next_str + ";";
        if (sub == 2) return "cpu.op_cmp(" + b_expr + ", " + h_expr + "); return " + next_str + ";";
        if (sub == 3) return reg_write_stmt(ins.hreg, b_expr) + " return " + next_str + ";";
        break;
    }
    case 0x0f: {
        uint8_t sub = op & 0x1f;
        if (sub == 0x00) {
            uint8_t sub2 = (op >> 5) & 7;
            switch (sub2) {
            case 0x00:
                return "return " + reg_read_expr(ins.breg, ins) + ";";
            case 0x01:
                return "cpu.delayactive = true; cpu.delaylinks = false; cpu.delayjump = " + reg_read_expr(ins.breg, ins) + "; return " + next_str + ";";
            case 0x02:
                return "cpu.regs[REG_BLINK] = " + next_str + "; return " + reg_read_expr(ins.breg, ins) + ";";
            case 0x03:
                return "cpu.delayactive = true; cpu.delaylinks = true; cpu.delayjump = " + reg_read_expr(ins.breg, ins) + "; return " + next_str + ";";
            case 0x06: // SUB_S.NE b, b, b
                return "if (!cpu.flag_z()) { " + reg_write_stmt(ins.breg, "0u") + " } return " + next_str + ";";
            case 0x07: {
                uint8_t sub3 = (op >> 8) & 7;
                switch (sub3) {
                case 0x00: return "return " + next_str + ";"; // NOP_S
                case 0x04: return "if (cpu.flag_z()) return cpu.regs[REG_BLINK]; return " + next_str + ";"; // JEQ_S [blink]
                case 0x05: return "if (!cpu.flag_z()) return cpu.regs[REG_BLINK]; return " + next_str + ";"; // JNE_S [blink]
                case 0x06: return "return cpu.regs[REG_BLINK];"; // J_S [blink]
                case 0x07: return "cpu.delayactive = true; cpu.delaylinks = false; cpu.delayjump = cpu.regs[REG_BLINK]; return " + next_str + ";"; // J_S.D [blink]
                default:   return "return " + next_str + ";";
                }
            }
            default:
                return "return " + next_str + ";";
            }
        } else if (sub == 0x1e || sub == 0x1f) {
            return "return " + next_str + ";";
        } else {
            std::string b_expr = reg_read_expr(ins.breg, ins);
            std::string c_expr = reg_read_expr(ins.creg, ins);
            switch (sub) {
            case 0x02: return reg_write_stmt(ins.breg, b_expr + " - " + c_expr) + " return " + next_str + ";";
            case 0x04: return reg_write_stmt(ins.breg, b_expr + " & " + c_expr) + " return " + next_str + ";";
            case 0x05: return reg_write_stmt(ins.breg, b_expr + " | " + c_expr) + " return " + next_str + ";";
            case 0x06: return reg_write_stmt(ins.breg, b_expr + " & (~(" + c_expr + "))") + " return " + next_str + ";";
            case 0x07: return reg_write_stmt(ins.breg, b_expr + " ^ " + c_expr) + " return " + next_str + ";";
            case 0x0b: return "cpu.op_tst(" + b_expr + ", " + c_expr + "); return " + next_str + ";";
            case 0x0c: return "cpu.op_mul64(" + b_expr + ", " + c_expr + "); return " + next_str + ";";
            case 0x0d: return reg_write_stmt(ins.breg, "ArcCpu::sext8(" + c_expr + ")") + " return " + next_str + ";";
            case 0x0e: return reg_write_stmt(ins.breg, "ArcCpu::sext16(" + c_expr + ")") + " return " + next_str + ";";
            case 0x0f: return reg_write_stmt(ins.breg, "(" + c_expr + ") & 0xffu") + " return " + next_str + ";";
            case 0x10: return reg_write_stmt(ins.breg, "(" + c_expr + ") & 0xffffu") + " return " + next_str + ";";
            case 0x11: return reg_write_stmt(ins.breg, "cpu.op_abs(" + c_expr + ", false)") + " return " + next_str + ";";
            case 0x12: return reg_write_stmt(ins.breg, "~(" + c_expr + ")") + " return " + next_str + ";";
            case 0x13: return reg_write_stmt(ins.breg, "0u - (" + c_expr + ")") + " return " + next_str + ";";
            case 0x14: return reg_write_stmt(ins.breg, b_expr + " + ((" + c_expr + ") << 1)") + " return " + next_str + ";";
            case 0x15: return reg_write_stmt(ins.breg, b_expr + " + ((" + c_expr + ") << 2)") + " return " + next_str + ";";
            case 0x16: return reg_write_stmt(ins.breg, b_expr + " + ((" + c_expr + ") << 3)") + " return " + next_str + ";";
            case 0x18: return reg_write_stmt(ins.breg, b_expr + " << ((" + c_expr + ") & 0x1fu)") + " return " + next_str + ";";
            case 0x19: return reg_write_stmt(ins.breg, b_expr + " >> ((" + c_expr + ") & 0x1fu)") + " return " + next_str + ";";
            case 0x1a: return reg_write_stmt(ins.breg, "uint32_t(static_cast<int32_t>(" + b_expr + ") >> ((" + c_expr + ") & 0x1fu))") + " return " + next_str + ";";
            case 0x1b: return reg_write_stmt(ins.breg, "(" + c_expr + ") << 1") + " return " + next_str + ";";
            case 0x1c: return reg_write_stmt(ins.breg, "uint32_t(static_cast<int32_t>(" + c_expr + ") >> 1)") + " return " + next_str + ";";
            case 0x1d: return reg_write_stmt(ins.breg, "(" + c_expr + ") >> 1") + " return " + next_str + ";";
            default:   return "return " + next_str + ";";
            }
        }
    }
    case 0x10:
        return reg_write_stmt(ins.creg, "cpu.read32(" + reg_read_expr(ins.breg, ins) + " + " + hex32(uint32_t(ins.imm)) + ")") + " return " + next_str + ";";
    case 0x11:
        return reg_write_stmt(ins.creg, "uint32_t(cpu.read8(" + reg_read_expr(ins.breg, ins) + " + " + hex32(uint32_t(ins.imm)) + "))") + " return " + next_str + ";";
    case 0x12:
        return reg_write_stmt(ins.creg, "uint32_t(cpu.read16(" + reg_read_expr(ins.breg, ins) + " + " + hex32(uint32_t(ins.imm)) + "))") + " return " + next_str + ";";
    case 0x13:
        return reg_write_stmt(ins.creg, "ArcCpu::sext16(cpu.read16(" + reg_read_expr(ins.breg, ins) + " + " + hex32(uint32_t(ins.imm)) + "))") + " return " + next_str + ";";
    case 0x14:
        return "cpu.write32(" + reg_read_expr(ins.breg, ins) + " + " + hex32(uint32_t(ins.imm)) + ", " + reg_read_expr(ins.creg, ins) + "); return " + next_str + ";";
    case 0x15:
        return "cpu.write8(" + reg_read_expr(ins.breg, ins) + " + " + hex32(uint32_t(ins.imm)) + ", uint8_t(" + reg_read_expr(ins.creg, ins) + ")); return " + next_str + ";";
    case 0x16:
        return "cpu.write16(" + reg_read_expr(ins.breg, ins) + " + " + hex32(uint32_t(ins.imm)) + ", uint16_t(" + reg_read_expr(ins.creg, ins) + ")); return " + next_str + ";";
    case 0x17: {
        uint8_t sub = (op >> 5) & 7;
        std::string b_expr = reg_read_expr(ins.breg, ins);
        uint32_t u = uint32_t(ins.imm);
        switch (sub) {
        case 0: return reg_write_stmt(ins.breg, b_expr + " << " + std::to_string(u & 0x1f)) + " return " + next_str + ";";
        case 1: return reg_write_stmt(ins.breg, b_expr + " >> " + std::to_string(u & 0x1f)) + " return " + next_str + ";";
        case 2: return reg_write_stmt(ins.breg, "uint32_t(static_cast<int32_t>(" + b_expr + ") >> " + std::to_string(u & 0x1f) + ")") + " return " + next_str + ";";
        case 3: return reg_write_stmt(ins.breg, b_expr + " - " + hex32(u)) + " return " + next_str + ";";
        case 4: return reg_write_stmt(ins.breg, b_expr + " | " + hex32(1u << (u & 0x1f))) + " return " + next_str + ";";
        case 5: return reg_write_stmt(ins.breg, b_expr + " & " + hex32(~(1u << (u & 0x1f)))) + " return " + next_str + ";";
        case 6: return reg_write_stmt(ins.breg, b_expr + " & " + hex32((1u << ((u + 1u) & 0x1f)) - 1u)) + " return " + next_str + ";";
        case 7: return "cpu.do_flags_nz((" + b_expr + ") & " + hex32(1u << (u & 0x1f)) + "); return " + next_str + ";";
        }
        break;
    }
    case 0x18: {
        uint8_t sub = (op >> 5) & 7;
        uint32_t u = uint32_t(ins.imm);
        switch (sub) {
        case 0: return reg_write_stmt(ins.breg, "cpu.read32(cpu.regs[REG_SP] + " + hex32(u) + ")") + " return " + next_str + ";";
        case 1: return reg_write_stmt(ins.breg, "uint32_t(cpu.read8(cpu.regs[REG_SP] + " + hex32(u) + "))") + " return " + next_str + ";";
        case 2: return "cpu.write32(cpu.regs[REG_SP] + " + hex32(u) + ", " + reg_read_expr(ins.breg, ins) + "); return " + next_str + ";";
        case 3: return "cpu.write8(cpu.regs[REG_SP] + " + hex32(u) + ", uint8_t(" + reg_read_expr(ins.breg, ins) + ")); return " + next_str + ";";
        case 4: return reg_write_stmt(ins.breg, "cpu.regs[REG_SP] + " + hex32(u)) + " return " + next_str + ";";
        case 5: {
            uint8_t sub2 = (op >> 8) & 7;
            if (sub2 == 0) return "cpu.regs[REG_SP] += " + hex32(u) + "; return " + next_str + ";";
            if (sub2 == 1) return "cpu.regs[REG_SP] -= " + hex32(u) + "; return " + next_str + ";";
            break;
        }
        case 6: // POP_S
            return "{ uint32_t data = cpu.read32(cpu.regs[REG_SP]); cpu.regs[REG_SP] += 4u; " + reg_write_stmt(ins.areg, "data") + " return " + next_str + "; }";
        case 7: // PUSH_S
            return "{ uint32_t val = " + reg_read_expr(ins.breg, ins) + "; cpu.regs[REG_SP] -= 4u; cpu.write32(cpu.regs[REG_SP], val); return " + next_str + "; }";
        }
        break;
    }
    case 0x19: {
        uint8_t sub = (op >> 9) & 3;
        std::string off_str = hex32(static_cast<uint32_t>(ins.imm));
        if (sub == 0) return "cpu.regs[0] = cpu.read32(cpu.regs[REG_GP] + " + off_str + "); return " + next_str + ";";
        if (sub == 1) return "cpu.regs[0] = uint32_t(cpu.read8(cpu.regs[REG_GP] + " + off_str + ")); return " + next_str + ";";
        if (sub == 2) return "cpu.regs[0] = uint32_t(cpu.read16(cpu.regs[REG_GP] + " + off_str + ")); return " + next_str + ";";
        if (sub == 3) return "cpu.regs[0] = cpu.regs[REG_GP] + " + off_str + "; return " + next_str + ";";
        break;
    }
    case 0x1a: {
        uint32_t pcl_addr = (pc & 0xfffffffcu) + uint32_t(ins.imm);
        return reg_write_stmt(ins.breg, "cpu.read32(" + hex32(pcl_addr) + ")") + " return " + next_str + ";";
    }
    case 0x1b:
        return reg_write_stmt(ins.breg, hex32(uint32_t(ins.imm))) + " return " + next_str + ";";
    case 0x1c: {
        uint8_t sub = (op >> 7) & 1;
        if (sub == 0) return reg_write_stmt(ins.breg, reg_read_expr(ins.breg, ins) + " + " + hex32(uint32_t(ins.imm))) + " return " + next_str + ";";
        else          return "cpu.op_cmp(" + reg_read_expr(ins.breg, ins) + ", " + hex32(uint32_t(ins.imm)) + "); return " + next_str + ";";
    }
    case 0x1d: {
        uint8_t sub = (op >> 7) & 1;
        std::string b_expr = reg_read_expr(ins.breg, ins);
        std::string cond_expr = (sub == 0) ? ("(" + b_expr + " == 0u)") : ("(" + b_expr + " != 0u)");
        return "return cpu.take_b16(" + tgt_str + ", " + cond_expr + ", " + next_str + ");";
    }
    case 0x1e: {
        if (ins.mnem == Mnemonic::B_S) {
            return "return cpu.take_b16(" + tgt_str + ", true, " + next_str + ");";
        } else {
            return "return cpu.take_b16(" + tgt_str + ", cpu.check_cc(" + std::to_string(ins.cond) + "), " + next_str + ");";
        }
    }
    case 0x1f:
        return "cpu.regs[REG_BLINK] = " + next_str + "; return " + tgt_str + ";";
    }

    return "return " + next_str + ";";
}

struct ChunkInfo {
    std::string func_name;
    std::string file_name;
    uint32_t start_addr = 0;
    uint32_t end_addr = 0;
    size_t insn_count = 0;
};

static std::vector<ChunkInfo> emit_module_chunks(const ModuleCode& m, const std::string& out_dir) {
    std::vector<ChunkInfo> chunks;
    constexpr uint32_t CHUNK_SIZE = 0x10000u; // 64 KB address window per C++ file
    constexpr uint32_t SUB_SIZE   = 0x2000u;  // 8 KB sub-window per inner function (~2,500 cases)

    uint32_t first_window = m.text_start & ~(CHUNK_SIZE - 1u);
    uint32_t last_window = (m.text_end - 1u) & ~(CHUNK_SIZE - 1u);

    uint32_t idx = 0;
    for (uint32_t win_start = first_window; win_start <= last_window; win_start += CHUNK_SIZE, ++idx) {
        uint32_t win_end = win_start + CHUNK_SIZE;
        char fname_buf[64], func_buf[64];
        std::snprintf(fname_buf, sizeof(fname_buf), "%s_chunk_%02u.cpp", m.prefix.c_str(), idx);
        std::snprintf(func_buf, sizeof(func_buf), "exec_%s_chunk_%02u", m.prefix.c_str(), idx);

        ChunkInfo ci;
        ci.func_name = func_buf;
        ci.file_name = fname_buf;
        ci.start_addr = win_start;
        ci.end_addr = win_end;

        std::string full_path = out_dir + "/" + ci.file_name;
        std::ofstream out(full_path);
        out << "// Auto-generated by arc_codegen.cpp — DO NOT EDIT\n";
        out << "// Module: " << m.name << " [" << hex32(win_start) << " .. " << hex32(win_end) << ")\n";
        out << "#include \"../runtime/arc_cpu.h\"\n\n";

        for (uint32_t sub = 0; sub < 8; ++sub) {
            uint32_t sub_start = win_start + sub * SUB_SIZE;
            uint32_t sub_end = sub_start + SUB_SIZE;
            out << "static uint32_t " << ci.func_name << "_sub" << sub << "(ArcCpu& cpu, uint32_t pc) {\n";
            out << "    switch (pc) {\n";
            auto it = m.insns.lower_bound(sub_start);
            while (it != m.insns.end() && it->first < sub_end) {
                const arc::Instruction& ins = it->second;
                out << "    case " << hex32(ins.addr) << ": " << emit_instruction_code(ins) << "\n";
                ci.insn_count++;
                ++it;
            }
            out << "    default: return pc + 2u;\n";
            out << "    }\n";
            out << "}\n\n";
        }

        out << "static uint32_t (* const s_sub_table[8])(ArcCpu&, uint32_t) = {\n";
        for (uint32_t sub = 0; sub < 8; ++sub) {
            out << "    &" << ci.func_name << "_sub" << sub << ",\n";
        }
        out << "};\n\n";

        out << "uint32_t " << ci.func_name << "(ArcCpu& cpu, uint32_t pc) {\n";
        out << "    return s_sub_table[(pc >> 13) & 7u](cpu, pc);\n";
        out << "}\n";
        out.close();

        chunks.push_back(ci);
    }
    return chunks;
}

int main() {
    ModuleCode bios;
    bios.name = "BIOS (155-10072-a.bin)";
    bios.prefix = "bios";
    bios.base_addr = 0x40000000u;
    bios.text_start = 0x40020000u;
    bios.text_end = 0x4008C014u;

    ModuleCode cart;
    cart.name = "Cartridge (Sonic X (USA).bin)";
    cart.prefix = "cart";
    cart.base_addr = 0x80000000u;
    cart.text_start = 0x80002010u;
    cart.text_end = 0x800EF2A0u;

    if (!load_file("recomp/data/bios.bin", bios.rom)) {
        std::fprintf(stderr, "Failed to load recomp/data/bios.bin\n");
        return 1;
    }
    if (!load_file("Sonic X (USA).bin", cart.rom)) {
        std::fprintf(stderr, "Failed to load Sonic X (USA).bin\n");
        return 1;
    }

    discover_and_decode(bios);
    discover_and_decode(cart);

    std::string out_dir = "recomp/gen";
    std::filesystem::create_directories(out_dir);

    auto bios_chunks = emit_module_chunks(bios, out_dir);
    auto cart_chunks = emit_module_chunks(cart, out_dir);

    // Emit recomp_dispatch.cpp
    std::ofstream disp(out_dir + "/recomp_dispatch.cpp");
    disp << "// Auto-generated by arc_codegen.cpp — Master Static Recompilation Dispatcher\n";
    disp << "#include \"../runtime/arc_cpu.h\"\n\n";

    for (const auto& c : bios_chunks) {
        disp << "uint32_t " << c.func_name << "(ArcCpu& cpu, uint32_t pc);\n";
    }
    for (const auto& c : cart_chunks) {
        disp << "uint32_t " << c.func_name << "(ArcCpu& cpu, uint32_t pc);\n";
    }
    disp << "\n";

    disp << "static uint32_t (* const s_bios_table[" << bios_chunks.size() << "])(ArcCpu&, uint32_t) = {\n";
    for (const auto& c : bios_chunks) {
        disp << "    &" << c.func_name << ",\n";
    }
    disp << "};\n\n";

    disp << "static uint32_t (* const s_cart_table[" << cart_chunks.size() << "])(ArcCpu&, uint32_t) = {\n";
    for (const auto& c : cart_chunks) {
        disp << "    &" << c.func_name << ",\n";
    }
    disp << "};\n\n";

    disp << "uint32_t exec_recompiled_insn(ArcCpu& cpu, uint32_t pc) {\n";
    disp << "    if (pc >= 0x80002010u && pc < 0x800EF2A0u) {\n";
    disp << "        return s_cart_table[(pc - 0x80000000u) >> 16](cpu, pc);\n";
    disp << "    }\n";
    disp << "    if (pc >= 0x40020000u && pc < 0x4008C014u) {\n";
    disp << "        return s_bios_table[(pc - 0x40020000u) >> 16](cpu, pc);\n";
    disp << "    }\n";
    disp << "    // Hardware / RAM Interrupt Vector Table (32 x 8-byte 'J limm' entries at 0x00000000, 0x40000000, or 0x3C000000)\n";
    disp << "    if (pc < 0x100u || (pc >= 0x40000000u && pc < 0x40000100u) || (pc >= 0x3C000000u && pc < 0x3C000100u)) {\n";
    disp << "        uint32_t target = (uint32_t(cpu.read16(pc + 4u)) << 16) | uint32_t(cpu.read16(pc + 6u));\n";
    disp << "        return cpu.take_j_addr(false, false, target, pc + 8u);\n";
    disp << "    }\n";
    disp << "    return pc + 2u;\n";
    disp << "}\n";
    disp.close();

    std::printf("=== PHASE 3 STATIC C++ CODE GENERATOR SUMMARY ===\n");
    std::printf("BIOS .text: %zu instructions emitted across %zu C++ files\n", bios.insns.size(), bios_chunks.size());
    std::printf("CART .text: %zu instructions emitted across %zu C++ files\n", cart.insns.size(), cart_chunks.size());
    std::printf("Total recompiled instructions: %zu\n", bios.insns.size() + cart.insns.size());
    return 0;
}
