#pragma once

#include "mips/ir_lifter.h"

#include <functional>

namespace mips::detail
{
// Resume state on a failed (interpreted) instruction.
struct s_fail
{
    uint32_t m_pc = 0u;
    std::string m_next;      // i32 value
    bool m_delay = false;
    uint32_t m_branch = 0u;
};

class c_emitter
{
public:
    c_emitter(const s_ir_module& module, std::string& out,
              const std::string& prefix, const std::vector<uint32_t>* pcs = nullptr);

    void emit_function(const std::string& symbol);

private:
    bool owns(uint32_t pc) const;

    void for_each_pc(const std::function<void(uint32_t)>& callback) const;

    bool contains(uint32_t pc) const;

    uint32_t word(uint32_t pc) const;

    void line(const std::string& text);

    std::string tmp() { return "%t" + std::to_string(m_counter++); }
    std::string label() { return "b" + std::to_string(m_counter++); }

    void store_ctx(int offset, const std::string& value);

    void store_ctx_from(int offset, const std::string& slot);

    std::string reg(uint32_t r);

    void set(uint32_t r, const std::string& value);

    void add_n(uint32_t count);

    // Terminates the current block.
    void exit_to(const std::string& pc, const std::string& next,
                 const std::string& delay, const std::string& branch,
                 uint32_t reason);

    void exit_const(uint32_t pc);

    void interpret(const s_fail& fail);

    // if (!ok) interpret(fail); continues in a fresh block.
    void guard(const std::string& ok, const s_fail& fail);

    // Unconditional transfer to a constant target (terminates the block).
    void jump(uint32_t source, uint32_t target);

    std::string sext_imm(int32_t value);

    // Emits a simple instruction; on success increments n. Does not
    // terminate the block.
    void emit_simple(uint32_t w, const s_fail& fail);

    // A branch can consume the last available instruction. Preserve
    // the selected successor and delay-slot identity for the interpreter
    // instead of executing the slot beyond the kernel slice budget.
    void check_delay_budget(uint32_t branch_pc, const std::string& next);

    void emit_instruction(uint32_t pc);

    const s_ir_module& m_module;
    std::string& m_out;
    const std::string& m_prefix;
    const std::vector<uint32_t>* m_region_pcs = nullptr;
    uint32_t m_size = 0u;
    uint64_t m_counter = 0u;
};

}
