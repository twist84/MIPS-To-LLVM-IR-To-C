#include "ir_instruction_emitter.h"

#include "ir_module_dispatch.h"

namespace mips::detail
{
namespace
{
struct s_fields
{
    uint32_t op, rs, rt, rd, sa, funct, imm;
    int32_t simm;
};

s_fields fields(uint32_t w)
{
    s_fields f{};
    f.op = w >> 26;
    f.rs = (w >> 21) & 31u;
    f.rt = (w >> 16) & 31u;
    f.rd = (w >> 11) & 31u;
    f.sa = (w >> 6) & 31u;
    f.funct = w & 63u;
    f.imm = w & 0xffffu;
    f.simm = static_cast<int16_t>(f.imm);
    return f;
}

bool is_control(uint32_t w)
{
    const s_fields f = fields(w);
    if (f.op == 0u)
    {
        return f.funct == 0x08u || f.funct == 0x09u;
    }
    if (f.op == 1u)
    {
        return f.rt == 0x00u || f.rt == 0x01u || f.rt == 0x10u || f.rt == 0x11u;
    }
    return f.op >= 0x02u && f.op <= 0x07u;
}

// Instructions translated inline (also as delay slots). Everything else
// is interpreted.
bool is_simple(uint32_t w)
{
    const s_fields f = fields(w);
    if (f.op == 0u)
    {
        switch (f.funct)
        {
        case 0x00: case 0x02: case 0x03: case 0x04: case 0x06: case 0x07:
        case 0x10: case 0x11: case 0x12: case 0x13:
        case 0x18: case 0x19: case 0x1a: case 0x1b:
        case 0x20: case 0x21: case 0x22: case 0x23:
        case 0x24: case 0x25: case 0x26: case 0x27: case 0x2a: case 0x2b:
        case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x36:
            return true;
        default:
            return false;
        }
    }
    switch (f.op)
    {
    case 0x08: case 0x09: case 0x0a: case 0x0b: case 0x0c: case 0x0d:
    case 0x0e: case 0x0f: case 0x20: case 0x21: case 0x23: case 0x24:
    case 0x25: case 0x28: case 0x29: case 0x2b:
        return true;
    default:
        return false;
    }
}

} // namespace

void c_emitter::emit_simple(uint32_t w, const s_fail& fail)
{
    const s_fields f = fields(w);
    if (f.op == 0u)
    {
        const uint32_t funct = f.funct;
        if (funct == 0x10u || funct == 0x12u)
        {
            const std::string v = tmp();
            line("  " + v + " = load i32, ptr " +
                 std::string(funct == 0x10u ? "%hi" : "%lo"));
            set(f.rd, v);
        }
        else if (funct == 0x11u || funct == 0x13u)
        {
            const std::string l = reg(f.rs);
            line("  store i32 " + l + ", ptr " +
                 std::string(funct == 0x11u ? "%hi" : "%lo"));
        }
        else if (funct == 0x00u || funct == 0x02u || funct == 0x03u)
        {
            const std::string t = reg(f.rt);
            const std::string v = tmp();
            const char* opname = funct == 0x00u ? "shl" :
                                 funct == 0x02u ? "lshr" : "ashr";
            line("  " + v + " = " + opname + " i32 " + t + ", " +
                 std::to_string(f.sa));
            set(f.rd, v);
        }
        else if (funct == 0x04u || funct == 0x06u || funct == 0x07u)
        {
            const std::string l = reg(f.rs);
            const std::string t = reg(f.rt);
            const std::string amount = tmp();
            const std::string v = tmp();
            const char* opname = funct == 0x04u ? "shl" :
                                 funct == 0x06u ? "lshr" : "ashr";
            line("  " + amount + " = and i32 " + l + ", 31");
            line("  " + v + " = " + opname + " i32 " + t + ", " + amount);
            set(f.rd, v);
        }
        else if (funct == 0x18u || funct == 0x19u)
        {
            const std::string l = reg(f.rs);
            const std::string t = reg(f.rt);
            const char* ext = funct == 0x18u ? "sext" : "zext";
            const std::string a = tmp(), b = tmp(), p = tmp();
            const std::string lo = tmp(), hs = tmp(), hi = tmp();
            line("  " + a + " = " + ext + " i32 " + l + " to i64");
            line("  " + b + " = " + ext + " i32 " + t + " to i64");
            line("  " + p + " = mul i64 " + a + ", " + b);
            line("  " + lo + " = trunc i64 " + p + " to i32");
            line("  " + hs + " = lshr i64 " + p + ", 32");
            line("  " + hi + " = trunc i64 " + hs + " to i32");
            line("  store i32 " + lo + ", ptr %lo");
            line("  store i32 " + hi + ", ptr %hi");
        }
        else if (funct == 0x1au || funct == 0x1bu)
        {
            const std::string l = reg(f.rs);
            const std::string t = reg(f.rt);
            line("  call void @" + m_prefix +
                 (funct == 0x1au ? "divs" : "divu") +
                 "(ptr %hi, ptr %lo, i32 " + l + ", i32 " + t + ")");
        }
        else if (funct == 0x20u || funct == 0x22u)
        {
            const std::string l = reg(f.rs);
            const std::string t = reg(f.rt);
            const std::string pair = tmp(), v = tmp(), o = tmp(), ok = tmp();
            const char* intrinsic = funct == 0x20u
                ? "llvm.sadd.with.overflow.i32" : "llvm.ssub.with.overflow.i32";
            line("  " + pair + " = call {i32, i1} @" + intrinsic +
                 "(i32 " + l + ", i32 " + t + ")");
            line("  " + v + " = extractvalue {i32, i1} " + pair + ", 0");
            line("  " + o + " = extractvalue {i32, i1} " + pair + ", 1");
            line("  " + ok + " = xor i1 " + o + ", true");
            guard(ok, fail);
            set(f.rd, v);
        }
        else if (funct >= 0x30u && funct <= 0x36u)
        {
            const std::string l = reg(f.rs);
            const std::string t = reg(f.rt);
            const char* pred =
                funct == 0x30u ? "slt" :   // tge: trap if !(l < r)
                funct == 0x31u ? "ult" :   // tgeu
                funct == 0x32u ? "sge" :   // tlt: trap if !(l >= r)
                funct == 0x33u ? "uge" :   // tltu
                funct == 0x34u ? "ne" :    // teq
                                 "eq";     // tne
            const std::string ok = tmp();
            line("  " + ok + " = icmp " + pred + " i32 " + l + ", " + t);
            guard(ok, fail);
        }
        else
        {
            const std::string l = reg(f.rs);
            const std::string t = reg(f.rt);
            const std::string v = tmp();
            switch (funct)
            {
            case 0x21u: line("  " + v + " = add i32 " + l + ", " + t); break;
            case 0x23u: line("  " + v + " = sub i32 " + l + ", " + t); break;
            case 0x24u: line("  " + v + " = and i32 " + l + ", " + t); break;
            case 0x25u: line("  " + v + " = or i32 " + l + ", " + t); break;
            case 0x26u: line("  " + v + " = xor i32 " + l + ", " + t); break;
            case 0x27u:
            {
                const std::string o = tmp();
                line("  " + o + " = or i32 " + l + ", " + t);
                line("  " + v + " = xor i32 " + o + ", -1");
                break;
            }
            case 0x2au:
            case 0x2bu:
            {
                const std::string cmp = tmp();
                line("  " + cmp + " = icmp " +
                     std::string(funct == 0x2au ? "slt" : "ult") +
                     " i32 " + l + ", " + t);
                line("  " + v + " = zext i1 " + cmp + " to i32");
                break;
            }
            default:
                break;
            }
            set(f.rd, v);
        }
        add_n(1u);
        return;
    }

    switch (f.op)
    {
    case 0x08u:
    {
        const std::string l = reg(f.rs);
        const std::string pair = tmp(), v = tmp(), o = tmp(), ok = tmp();
        line("  " + pair + " = call {i32, i1} @llvm.sadd.with.overflow.i32(i32 " +
             l + ", i32 " + sext_imm(f.simm) + ")");
        line("  " + v + " = extractvalue {i32, i1} " + pair + ", 0");
        line("  " + o + " = extractvalue {i32, i1} " + pair + ", 1");
        line("  " + ok + " = xor i1 " + o + ", true");
        guard(ok, fail);
        set(f.rt, v);
        break;
    }
    case 0x09u:
    {
        const std::string l = reg(f.rs);
        const std::string v = tmp();
        line("  " + v + " = add i32 " + l + ", " + sext_imm(f.simm));
        set(f.rt, v);
        break;
    }
    case 0x0au:
    case 0x0bu:
    {
        const std::string l = reg(f.rs);
        const std::string cmp = tmp(), v = tmp();
        line("  " + cmp + " = icmp " + std::string(f.op == 0x0au ? "slt" : "ult") +
             " i32 " + l + ", " + sext_imm(f.simm));
        line("  " + v + " = zext i1 " + cmp + " to i32");
        set(f.rt, v);
        break;
    }
    case 0x0cu:
    case 0x0du:
    case 0x0eu:
    {
        const std::string l = reg(f.rs);
        const std::string v = tmp();
        const char* opname = f.op == 0x0cu ? "and" : f.op == 0x0du ? "or" : "xor";
        line("  " + v + " = " + opname + " i32 " + l + ", " + std::to_string(f.imm));
        set(f.rt, v);
        break;
    }
    case 0x0fu:
        set(f.rt, c32(f.imm << 16));
        break;
    case 0x20u:
    case 0x21u:
    case 0x23u:
    case 0x24u:
    case 0x25u:
    {
        const uint32_t width =
            (f.op == 0x20u || f.op == 0x24u) ? 1u :
            (f.op == 0x21u || f.op == 0x25u) ? 2u : 4u;
        const std::string l = reg(f.rs);
        const std::string address = tmp(), ok = tmp(), raw = tmp();
        line("  " + address + " = add i32 " + l + ", " + sext_imm(f.simm));
        line("  " + ok + " = call i1 @" + m_prefix + "ld(ptr %c, i32 " + address + ", i32 " +
             std::to_string(width) + ", ptr %ldv)");
        guard(ok, fail);
        line("  " + raw + " = load i32, ptr %ldv");
        std::string value = raw;
        if (f.op == 0x20u || f.op == 0x21u)
        {
            const std::string narrow = tmp();
            value = tmp();
            const char* type = f.op == 0x20u ? "i8" : "i16";
            line("  " + narrow + " = trunc i32 " + raw + " to " + type);
            line("  " + value + " = sext " + type + " " + narrow + " to i32");
        }
        set(f.rt, value);
        break;
    }
    case 0x28u:
    case 0x29u:
    case 0x2bu:
    {
        const uint32_t width = f.op == 0x28u ? 1u : f.op == 0x29u ? 2u : 4u;
        const std::string l = reg(f.rs);
        const std::string t = reg(f.rt);
        const std::string address = tmp(), ok = tmp();
        line("  " + address + " = add i32 " + l + ", " + sext_imm(f.simm));
        line("  " + ok + " = call i1 @" + m_prefix + "st(ptr %c, i32 " + address + ", i32 " +
             std::to_string(width) + ", i32 " + t + ")");
        guard(ok, fail);
        break;
    }
    default:
        break;
    }
    add_n(1u);
}

void c_emitter::check_delay_budget(uint32_t branch_pc, const std::string& next)
{
    const std::string nv = tmp(), over = tmp();
    const std::string stop = label(), execute = label();
    line("  " + nv + " = load i32, ptr %n");
    line("  " + over + " = icmp uge i32 " + nv + ", %budget");
    line("  br i1 " + over + ", label %" + stop + ", label %" + execute);
    line(stop + ":");
    exit_to(c32(branch_pc + 4u), next, "1", c32(branch_pc), 0);
    line(execute + ":");
}

void c_emitter::emit_instruction(uint32_t pc)
{
    const uint32_t w = word(pc);
    const s_fields f = fields(w);
    const s_fail here{pc, c32(pc + 4u), false, 0u};
    if (is_simple(w))
    {
        emit_simple(w, here);
        jump(pc, pc + 4u);
        return;
    }
    const uint32_t delay_pc = pc + 4u;
    if (!is_control(w) || !contains(delay_pc) || !is_simple(word(delay_pc)))
    {
        interpret(here);
        return;
    }
    const uint32_t delay = word(delay_pc);
    const uint32_t fall = pc + 8u;

    if (f.op == 0u)
    {
        // JR / JALR: capture the target before the delay slot.
        const std::string target = reg(f.rs);
        if (f.funct == 0x09u)
        {
            set(f.rd, c32(fall));
        }
        add_n(1u);
        check_delay_budget(pc, target);
        emit_simple(delay, s_fail{delay_pc, target, true, pc});
        line("  store i32 " + target + ", ptr %pcs");
        const std::string nv = tmp(), over = tmp(), next = tmp();
        const std::string stop = label();
        line("  " + nv + " = load i32, ptr %n");
        line("  " + over + " = icmp uge i32 " + nv + ", %budget");
        line("  br i1 " + over + ", label %" + stop + ", label %dispatch");
        line(stop + ":");
        line("  " + next + " = add i32 " + target + ", 4");
        exit_to(target, next, "0", "0", 0);
        return;
    }
    if (f.op == 0x02u || f.op == 0x03u)
    {
        const uint32_t target = ((pc + 4u) & 0xf0000000u) | ((w & 0x03ffffffu) << 2);
        if (f.op == 0x03u)
        {
            set(31u, c32(fall));
        }
        add_n(1u);
        check_delay_budget(pc, c32(target));
        emit_simple(delay, s_fail{delay_pc, c32(target), true, pc});
        jump(pc, target);
        return;
    }
    const uint32_t target = pc + 4u + (static_cast<uint32_t>(f.simm) << 2);
    const std::string l = reg(f.rs);
    const std::string taken = tmp();
    switch (f.op)
    {
    case 0x04u: line("  " + taken + " = icmp eq i32 " + l + ", " + reg(f.rt)); break;
    case 0x05u: line("  " + taken + " = icmp ne i32 " + l + ", " + reg(f.rt)); break;
    case 0x06u: line("  " + taken + " = icmp sle i32 " + l + ", 0"); break;
    case 0x07u: line("  " + taken + " = icmp sgt i32 " + l + ", 0"); break;
    default:
        line("  " + taken + " = icmp " +
             std::string(f.rt == 0x00u || f.rt == 0x10u ? "slt" : "sge") +
             " i32 " + l + ", 0");
        break;
    }
    if (f.op == 0x01u && (f.rt == 0x10u || f.rt == 0x11u))
    {
        set(31u, c32(fall));
    }
    add_n(1u);
    const std::string next = tmp();
    line("  " + next + " = select i1 " + taken + ", i32 " + c32(target) +
         ", i32 " + c32(fall));
    check_delay_budget(pc, next);
    emit_simple(delay, s_fail{delay_pc, next, true, pc});
    const std::string yes = label();
    const std::string no = label();
    line("  br i1 " + taken + ", label %" + yes + ", label %" + no);
    line(yes + ":");
    jump(pc, target);
    line(no + ":");
    jump(pc, fall);
}

std::string c_emitter::sext_imm(int32_t value)
{
    return std::to_string(value);
}

}
