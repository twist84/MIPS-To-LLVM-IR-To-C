#include "mips/ir_lifter.h"

#include "ir_runtime_helpers.h"
#include "ir_module_dispatch.h"
#include "ir_instruction_emitter.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <utility>

namespace mips
{
namespace
{
using detail::c_emitter;
using detail::ir_names;

std::string hex8(uint32_t value)
{
    char text[16];
    std::snprintf(text, sizeof(text), "%08x", value);
    return text;
}

} // namespace

namespace detail
{
c_emitter::c_emitter(const s_ir_module& module, std::string& out,
              const std::string& prefix, const std::vector<uint32_t>* pcs)
    : m_module(module), m_out(out), m_prefix(prefix), m_region_pcs(pcs)
{
    m_size = static_cast<uint32_t>(module.m_text.size() & ~size_t(3));
}

bool c_emitter::owns(uint32_t pc) const
{
    return m_region_pcs == nullptr ? contains(pc) :
        std::binary_search(m_region_pcs->begin(), m_region_pcs->end(), pc);
}

void c_emitter::for_each_pc(const std::function<void(uint32_t)>& callback) const
{
    if (m_region_pcs != nullptr)
    {
        for (uint32_t pc : *m_region_pcs)
        {
            callback(pc);
        }
    }
    else
    {
        for (uint32_t pc = m_module.m_base; pc < m_module.m_base + m_size; pc += 4u)
        {
            callback(pc);
        }
    }
}

bool c_emitter::contains(uint32_t pc) const
{
    return pc >= m_module.m_base && pc < m_module.m_base + m_size &&
           (pc & 3u) == 0u;
}

uint32_t c_emitter::word(uint32_t pc) const
{
    const size_t offset = pc - m_module.m_base;
    return static_cast<uint32_t>(m_module.m_text[offset]) |
           (static_cast<uint32_t>(m_module.m_text[offset + 1]) << 8) |
           (static_cast<uint32_t>(m_module.m_text[offset + 2]) << 16) |
           (static_cast<uint32_t>(m_module.m_text[offset + 3]) << 24);
}

void c_emitter::emit_function(const std::string& symbol)
{
    line("define dso_local i32 @" + symbol + "(ptr %c, i32 %start) {");
    line("entry:");
    line("  %n = alloca i32");
    line("  %pcs = alloca i32");
    line("  %ldv = alloca i32");
    line("  %xpc = alloca i32");
    line("  %xnext = alloca i32");
    line("  %xdelay = alloca i32");
    line("  %xbranch = alloca i32");
    line("  %xreason = alloca i32");
    line("  %gpr = load ptr, ptr %c");
    line("  %hip = getelementptr i8, ptr %c, i64 " + std::to_string(k_ctx_hi));
    line("  %hi = load ptr, ptr %hip");
    line("  %lop = getelementptr i8, ptr %c, i64 " + std::to_string(k_ctx_lo));
    line("  %lo = load ptr, ptr %lop");
    line("  %budgetp = getelementptr i8, ptr %c, i64 " + std::to_string(k_ctx_budget));
    line("  %budget = load i32, ptr %budgetp");
    for (uint32_t r = 1u; r < 32u; ++r)
    {
        line("  %g" + std::to_string(r) +
             " = getelementptr i32, ptr %gpr, i64 " + std::to_string(r));
    }
    line("  store i32 0, ptr %n");
    line("  store i32 %start, ptr %pcs");
    line("  br label %dispatch");

    line("dispatch:");
    line("  %pcv = load i32, ptr %pcs");
    std::string cases;
    for_each_pc([&](uint32_t pc)
    {
        cases += "    i32 " + c32(pc) + ", label %L_" + hex8(pc) + "\n";
    });
    line("  switch i32 %pcv, label %unknown [\n" + cases + "  ]");
    line("unknown:");
    {
        const std::string next = tmp();
        line("  " + next + " = add i32 %pcv, 4");
        exit_to("%pcv", next, "0", "0", 0);
    }

    for_each_pc([&](uint32_t pc)
    {
        line("L_" + hex8(pc) + ":");
        emit_instruction(pc);
    });

    line("done:");
    line("  %nv = load i32, ptr %n");
    store_ctx(k_ctx_executed, "%nv");
    store_ctx_from(k_ctx_pc, "%xpc");
    store_ctx_from(k_ctx_next_pc, "%xnext");
    store_ctx_from(k_ctx_in_delay, "%xdelay");
    store_ctx_from(k_ctx_branch_pc, "%xbranch");
    line("  %reason = load i32, ptr %xreason");
    line("  ret i32 %reason");
    line("}");
}

void c_emitter::line(const std::string& text)
{
    m_out += text;
    m_out += '\n';
}

void c_emitter::store_ctx(int offset, const std::string& value)
{
    const std::string p = tmp();
    line("  " + p + " = getelementptr i8, ptr %c, i64 " + std::to_string(offset));
    line("  store i32 " + value + ", ptr " + p);
}

void c_emitter::store_ctx_from(int offset, const std::string& slot)
{
    const std::string v = tmp();
    line("  " + v + " = load i32, ptr " + slot);
    store_ctx(offset, v);
}

std::string c_emitter::reg(uint32_t r)
{
    if (r == 0u)
    {
        return "0";
    }
    const std::string t = tmp();
    line("  " + t + " = load i32, ptr %g" + std::to_string(r));
    return t;
}

void c_emitter::set(uint32_t r, const std::string& value)
{
    if (r != 0u)
    {
        line("  store i32 " + value + ", ptr %g" + std::to_string(r));
    }
}

void c_emitter::add_n(uint32_t count)
{
    const std::string a = tmp();
    const std::string b = tmp();
    line("  " + a + " = load i32, ptr %n");
    line("  " + b + " = add i32 " + a + ", " + std::to_string(count));
    line("  store i32 " + b + ", ptr %n");
}

void c_emitter::exit_to(const std::string& pc, const std::string& next,
                 const std::string& delay, const std::string& branch,
                 uint32_t reason)
{
    line("  store i32 " + pc + ", ptr %xpc");
    line("  store i32 " + next + ", ptr %xnext");
    line("  store i32 " + delay + ", ptr %xdelay");
    line("  store i32 " + branch + ", ptr %xbranch");
    line("  store i32 " + std::to_string(reason) + ", ptr %xreason");
    line("  br label %done");
}

void c_emitter::exit_const(uint32_t pc)
{
    exit_to(c32(pc), c32(pc + 4u), "0", "0", 0);
}

void c_emitter::interpret(const s_fail& fail)
{
    exit_to(c32(fail.m_pc), fail.m_next, fail.m_delay ? "1" : "0",
            c32(fail.m_delay ? fail.m_branch : 0u), 1);
}

void c_emitter::guard(const std::string& ok, const s_fail& fail)
{
    const std::string good = label();
    const std::string bad = label();
    line("  br i1 " + ok + ", label %" + good + ", label %" + bad);
    line(bad + ":");
    interpret(fail);
    line(good + ":");
}

void c_emitter::jump(uint32_t source, uint32_t target)
{
    if (!owns(target))
    {
        exit_const(target);
        return;
    }
    // Check the slice budget on every internal transfer. Branch
    // retirement checks separately before executing its delay slot.
    (void)source;
    const std::string nv = tmp();
    const std::string over = tmp();
    const std::string stop = label();
    line("  " + nv + " = load i32, ptr %n");
    line("  " + over + " = icmp uge i32 " + nv + ", %budget");
    line("  br i1 " + over + ", label %" + stop + ", label %L_" + hex8(target));
    line(stop + ":");
    exit_const(target);
}

} // namespace detail

std::string lift_module_ir(e_ir_target target, const s_ir_module& module,
                               const std::string& symbol)
{
    const auto& names = ir_names(target);
    std::string out;
    out.reserve(module.m_text.size() * 160u);
    out += std::string("; ") + names.m_label + " IRX " + module.m_name + " at 0x" + hex8(module.m_base) +
           " (" + std::to_string(module.m_text.size()) + " bytes)\n";
    out += "; Generated by " + names.m_prefix + "recomp. Do not edit.\n\n";
    out += detail::helper_ir(names.m_prefix);
    c_emitter emitter(module, out, names.m_prefix);
    emitter.emit_function(symbol);
    return out;
}

bool lift_regions_ir(e_ir_target target, const s_ir_module& module,
    const std::vector<std::vector<uint32_t>>& regions,
    const std::string& symbol, std::vector<std::string>* code,
    std::string* dispatcher)
{
    if (code == nullptr || dispatcher == nullptr || regions.empty() ||
        module.m_text.empty() || (module.m_base & 3u) != 0u ||
        (module.m_text.size() & 3u) != 0u ||
        static_cast<uint64_t>(module.m_base) + module.m_text.size() > UINT32_MAX)
    {
        return false;
    }
    std::set<uint32_t> owned;
    for (const auto& region : regions)
    {
        if (region.empty() || !std::is_sorted(region.begin(), region.end()))
        {
            return false;
        }
        for (uint32_t pc : region)
        {
            if ((pc & 3u) != 0u || pc < module.m_base ||
                static_cast<uint64_t>(pc) + 4u >
                    static_cast<uint64_t>(module.m_base) + module.m_text.size() ||
                !owned.insert(pc).second)
            {
                return false;
            }
        }
    }

    const auto& names = ir_names(target);
    const std::string helpers = detail::helper_ir(names.m_prefix);
    std::vector<std::string> generated;
    std::string router = std::string("; Split ") + names.m_label +
                         " module dispatcher. No cross-region chaining.\n";
    for (size_t i = 0u; i < regions.size(); ++i)
    {
        const std::string name = symbol + "_region_" + std::to_string(i);
        std::string ir = helpers;
        c_emitter emitter(module, ir, names.m_prefix, &regions[i]);
        emitter.emit_function(name);
        generated.push_back(std::move(ir));
        router += "declare i32 @" + name + "(ptr, i32)\n";
    }
    detail::append_region_dispatcher(router, regions, symbol);
    *code = std::move(generated);
    *dispatcher = std::move(router);
    return true;
}

} // namespace mips
