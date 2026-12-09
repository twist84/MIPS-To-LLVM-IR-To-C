#include "scalar_corpus.h"
#include "scalar_scope.h"
#include "hilo_corpus.h"
#include "hilo_accumulate_corpus.h"
#include "packed_corpus.h"
#include "packed_word_corpus.h"
#include "packed_half_corpus.h"
#include "packed_bank_corpus.h"
#include "packed_div_corpus.h"
#include "cop0_corpus.h"
#include "cop0_special_corpus.h"
#include "cop1_transfer_corpus.h"
#include "cop1_raw_corpus.h"
#include "cop1_convert_corpus.h"
#include "cop1_add_corpus.h"
#include "cop1_mul_corpus.h"
#include "cop1_div_corpus.h"
#include "cop1_sqrt_corpus.h"
#include "cop1_rsqrt_corpus.h"
#include "cop1_acc_primitive_corpus.h"
#include "cop1_mac_corpus.h"
#include "cop1_acc_mac_corpus.h"
#include "cop1_acc_chain_corpus.h"
#include "cop1_flags_chain_corpus.h"
#include "cop1_branch_corpus.h"
#include "ee_decoder.h"
#include "function_analyzer.h"
#include "llvm_context.h"
#include "module_builder.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <string>

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        return 1;
    }
    const std::filesystem::path directory(argv[1]);
    std::ofstream header(directory / "scalar_native_entries.h");
    header << "#pragma once\n#include \"ee_state.h\"\n#include <cstdint>\nnamespace scalar_native\n{\n"
              "using t_function = std::uint32_t(*)(ee::s_ee_cpu_state*, void*);\n";
    std::map<std::uint32_t, std::string> names;
    unsigned index = 0u;
    const auto emit = [&](std::uint32_t word) -> bool
    {
        const auto pc = scalar_corpus::entry_pc;
        const auto name = "scalar_guest_" + std::to_string(index++);
        const auto ins = ee::decode(pc, word);
        if (ins.valid != ee::e_ee_valid::VALID || !names.emplace(word, name).second)
        {
            return false;
        }
        const std::map<std::uint32_t, ee::s_ee_instruction> instructions{{pc, ins}};
        ee::function_analyzer analyzer;
        const auto functions = analyzer.analyze(instructions, {pc});
        if (functions.size() != 1u || functions[0].blocks.size() != 1u ||
            functions[0].blocks[0].insn_indices.size() != 1u)
        {
            return false;
        }
        llvm::llvm_context context(name);
        llvm::module_builder builder(context);
        builder.emit_function_cfg(functions[0], instructions, name.c_str());
        if (!context.write_ir_to_file((directory / (name + ".ll")).string().c_str()))
        {
            return false;
        }
        header << "extern \"C\" std::uint32_t " << name << "(ee::s_ee_cpu_state*, void*);\n";
        return true;
    };
    for (const auto selector : scalar_corpus::selectors)
    {
        for (const auto& regs : scalar_corpus::layouts)
        {
            if (!emit(selector | (regs.rs << 21u) | (regs.rt << 16u) | (regs.rd << 11u)))
            {
                return 1;
            }
        }
    }
    if (!scalar_scope::visit([&](const auto& op, std::uint32_t word) { return !op.callback || emit(word); }))
    {
        return 1;
    }
    if (!hilo_corpus::visit([&](const auto&, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!hilo_accumulate_corpus::visit([&](const auto&, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!packed_corpus::visit([&](const auto&, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!packed_word_corpus::visit([&](const auto&, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!packed_half_corpus::visit([&](const auto&, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!packed_bank_corpus::visit([&](const auto&, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!packed_div_corpus::visit([&](const auto&, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop0_corpus::visit([&](unsigned, bool, unsigned, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop0_special_corpus::visit([&](unsigned bank_index, unsigned selector, bool, unsigned, std::uint32_t word)
        { return (bank_index == 24u && selector != 0u) || emit(word); }))
    {
        return 1;
    }
    if (!emit(0x42000018u)) // Canonical ERET.
    {
        return 1;
    }
    if (!emit(0x42000038u) || !emit(0x42000039u)) // Canonical EI/DI.
    {
        return 1;
    }
    if (!cop1_transfer_corpus::visit([&](unsigned format, unsigned fs, unsigned, std::uint32_t word)
        { return !cop1_transfer_corpus::admitted(format, fs) || emit(word); }))
    {
        return 1;
    }
    if (!cop1_raw_corpus::visit([&](unsigned, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop1_convert_corpus::visit([&](bool, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop1_add_corpus::visit([&](unsigned, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop1_mul_corpus::visit([&](const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop1_div_corpus::visit([&](const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop1_sqrt_corpus::visit([&](const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop1_rsqrt_corpus::visit([&](const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop1_acc_primitive_corpus::visit([&](unsigned, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop1_mac_corpus::visit([&](unsigned, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    if (!cop1_acc_mac_corpus::visit([&](unsigned, const auto&, std::uint32_t word) { return emit(word); }))
    {
        return 1;
    }
    // Emit independently addressable prefixes as real multi-instruction
    // CFGs. Keep the single-word lookup namespace unchanged.
    std::map<unsigned, std::string> chain_names;
    for (unsigned chain_index = 0u; chain_index < cop1_acc_chain_corpus::chains.size(); ++chain_index)
    {
        const auto& chain = cop1_acc_chain_corpus::chains[chain_index];
        std::map<std::uint32_t, ee::s_ee_instruction> instructions;
        for (unsigned prefix = 1u; prefix <= chain.length; ++prefix)
        {
            const auto pc = scalar_corpus::entry_pc + (prefix - 1u) * 4u;
            const auto ins = ee::decode(pc, chain.steps[prefix - 1u].word);
            if (ins.valid != ee::e_ee_valid::VALID || !instructions.emplace(pc, ins).second)
            {
                return 1;
            }
            ee::function_analyzer analyzer;
            const auto functions = analyzer.analyze(instructions, {scalar_corpus::entry_pc});
            if (functions.size() != 1u || functions[0].blocks.size() != 1u ||
                functions[0].blocks[0].insn_indices.size() != prefix)
            {
                return 1;
            }
            const auto name = "scalar_guest_" + std::to_string(index++);
            if (!chain_names.emplace(chain_index * 8u + prefix, name).second)
            {
                return 1;
            }
            llvm::llvm_context context(name);
            llvm::module_builder builder(context);
            builder.emit_function_cfg(functions[0], instructions, name.c_str());
            if (!context.write_ir_to_file((directory / (name + ".ll")).string().c_str()))
            {
                return 1;
            }
            header << "extern \"C\" std::uint32_t " << name << "(ee::s_ee_cpu_state*, void*);\n";
        }
    }
    header << "inline t_function find_acc_chain(unsigned chain, unsigned prefix)\n{\n"
              "    if (prefix == 0u || prefix > 5u) { return nullptr; }\n"
              "    switch (chain * 8u + prefix)\n    {\n";
    for (const auto& [key, name] : chain_names)
    {
        header << "    case " << key << "u: return &" << name << ";\n";
    }
    header << "    default: return nullptr;\n    }\n}\n";
    std::map<unsigned, std::string> flags_names;
    for (unsigned chain_index = 0u; chain_index < cop1_flags_chain_corpus::chains.size(); ++chain_index)
    {
        const auto& chain = cop1_flags_chain_corpus::chains[chain_index];
        std::map<std::uint32_t, ee::s_ee_instruction> instructions;
        for (unsigned prefix = 1u; prefix <= cop1_flags_chain_corpus::max_steps; ++prefix)
        {
            const auto pc = scalar_corpus::entry_pc + (prefix - 1u) * 4u;
            const auto ins = ee::decode(pc, chain.steps[prefix - 1u].word);
            if (ins.valid != ee::e_ee_valid::VALID || !instructions.emplace(pc, ins).second)
            {
                return 1;
            }
            ee::function_analyzer analyzer;
            const auto functions = analyzer.analyze(instructions, {scalar_corpus::entry_pc});
            if (functions.size() != 1u || functions[0].blocks.size() != 1u ||
                functions[0].blocks[0].insn_indices.size() != prefix)
            {
                return 1;
            }
            const auto name = "scalar_guest_" + std::to_string(index++);
            if (!flags_names.emplace(chain_index * 8u + prefix, name).second)
            {
                return 1;
            }
            llvm::llvm_context context(name);
            llvm::module_builder builder(context);
            builder.emit_function_cfg(functions[0], instructions, name.c_str());
            if (!context.write_ir_to_file((directory / (name + ".ll")).string().c_str()))
            {
                return 1;
            }
            header << "extern \"C\" std::uint32_t " << name << "(ee::s_ee_cpu_state*, void*);\n";
        }
    }
    header << "inline t_function find_flags_chain(unsigned chain, unsigned prefix)\n{\n"
              "    if (prefix == 0u || prefix > 6u) { return nullptr; }\n"
              "    switch (chain * 8u + prefix)\n    {\n";
    for (const auto& [key, name] : flags_names)
    {
        header << "    case " << key << "u: return &" << name << ";\n";
    }
    header << "    default: return nullptr;\n    }\n}\n";
    std::map<unsigned, std::string> branch_names;
    if (!cop1_branch_corpus::visit([&](unsigned fixture_index, const auto& fixture)
    {
        std::map<std::uint32_t, ee::s_ee_instruction> instructions;
        auto pc = scalar_corpus::entry_pc;
        const auto append = [&](std::uint32_t word)
        {
            const auto ins = ee::decode(pc, word);
            const bool valid = ins.valid == ee::e_ee_valid::VALID && instructions.emplace(pc, ins).second;
            pc += 4u;
            return valid;
        };
        if (fixture.prelude != 0u && !append(cop1_branch_corpus::prelude_word(fixture.prelude)))
        {
            return false;
        }
        if (!append(cop1_branch_corpus::branch_word(fixture.selector, fixture.offset)) ||
            !append(cop1_branch_corpus::slot_word(fixture.slot)))
        {
            return false;
        }
        ee::function_analyzer analyzer;
        const auto functions = analyzer.analyze(instructions, {scalar_corpus::entry_pc});
        if (functions.size() != 1u || functions[0].blocks.size() != 1u ||
            functions[0].blocks[0].insn_indices.size() != instructions.size() ||
            !functions[0].blocks[0].has_delay_slot)
        {
            return false;
        }
        const auto name = "scalar_guest_" + std::to_string(index++);
        if (!branch_names.emplace(fixture_index, name).second)
        {
            return false;
        }
        llvm::llvm_context context(name);
        llvm::module_builder builder(context);
        builder.emit_function_cfg(functions[0], instructions, name.c_str());
        if (!context.write_ir_to_file((directory / (name + ".ll")).string().c_str()))
        {
            return false;
        }
        header << "extern \"C\" std::uint32_t " << name << "(ee::s_ee_cpu_state*, void*);\n";
        return true;
    }))
    {
        return 1;
    }
    header << "inline t_function find_cop1_branch(unsigned index)\n{\n    switch (index)\n    {\n";
    for (const auto& [key, name] : branch_names)
    {
        header << "    case " << key << "u: return &" << name << ";\n";
    }
    header << "    default: return nullptr;\n    }\n}\n";
    header << "inline t_function find(std::uint32_t word)\n{\n    switch (word)\n    {\n";
    for (const auto& [word, name] : names)
    {
        header << "    case " << word << "u: return &" << name << ";\n";
    }
    header << "    default: return nullptr;\n    }\n}\n}\n";
    header.flush();
    return header && index == 1291u ? 0 : 1;
}
