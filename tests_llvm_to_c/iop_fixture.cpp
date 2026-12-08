#include "mips/ir_lifter.h"

#include <cstdint>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <string_view>

int main(int argc, char** argv)
{
    // Independent entry points; break terminates through the interpreter exit.
    constexpr uint32_t words[] = {
        // 0x10000: simple return, including the JR delay slot
        0x2408002au, // addiu t0, zero, 42
        0x03e00008u, // jr ra
        0x25090001u, // addiu t1, t0, 1
        0x0000000du, // break
        // 0x10010: signed and unsigned division, HI/LO, multiplication
        0x0085001au, // div a0, a1
        0x00004012u, // mflo t0
        0x00004810u, // mfhi t1
        0x0085001bu, // divu a0, a1
        0x00005012u, // mflo t2
        0x00005810u, // mfhi t3
        0x00850018u, // mult a0, a1
        0x00006012u, // mflo t4
        0x00006810u, // mfhi t5
        0x0000000du,
        // 0x10038: RAM/mirror, signed loads, callback accesses
        0xacc40000u, // sw a0, 0(a2)
        0x8cc80000u, // lw t0, 0(a2)
        0x80c90001u, // lb t1, 1(a2)
        0x94ca0002u, // lhu t2, 2(a2)
        0xa0c50003u, // sb a1, 3(a2)
        0x0000000du,
        // 0x10050: taken/not taken branch with a real delay slot
        0x10850002u, // beq a0, a1, +2
        0x25080001u, // addiu t0, t0, 1
        0x25290001u, // addiu t1, t1, 1
        0x0000000du,
        // 0x10060: fault in delay slot
        0x10000001u, // beq zero, zero, +1
        0x8cc80000u, // lw t0, 0(a2)
        0x0000000du,
        // 0x1006c: trapping integer arithmetic
        0x00854020u, // add t0, a0, a1
        0x00854822u, // sub t1, a0, a1
        0x208a0001u, // addi t2, a0, 1
        0x0000000du
    };
    mips::s_ir_module module{"synthetic", 0x10000u, {}};
    for (const uint32_t word : words)
    {
        for (unsigned shift = 0u; shift < 32u; shift += 8u)
        {
            module.m_text.push_back(static_cast<uint8_t>(word >> shift));
        }
    }
    mips::e_ir_target target = mips::e_ir_target::iop;
    int argument = 1;
    if (argc > argument && std::string_view(argv[argument]) == "--r3000a")
    {
        target = mips::e_ir_target::r3000a;
        ++argument;
    }
    if (argc == argument)
    {
        std::cout << mips::lift_module_ir(target, module, "guest_entry");
        return 0;
    }
    if (argc != argument + 1)
    {
        return 1;
    }
    const std::filesystem::path directory(argv[argument]);
    // Split the DIV sequence across two regions so a real cross-region
    // transfer exercises the independently generated dispatcher.
    std::vector<std::vector<uint32_t>> regions(2);
    for (uint32_t pc = module.m_base; pc < module.m_base + module.m_text.size(); pc += 4u)
    {
        regions[pc < 0x10014u ? 0u : 1u].push_back(pc);
    }
    std::vector<std::string> code;
    std::string dispatcher;
    if (!mips::lift_regions_ir(target, module, regions,
                              "guest_entry", &code, &dispatcher))
    {
        return 2;
    }
    for (size_t i = 0; i < code.size(); ++i)
    {
        std::ofstream output(directory / ("region_" + std::to_string(i) + ".ll"));
        output << code[i];
        output.close();
        if (!output)
        {
            return 3;
        }
    }
    std::ofstream output(directory / "dispatcher.ll");
    output << dispatcher;
    output.close();
    if (!output)
    {
        return 4;
    }
    // Multiple descriptors exercise array stride, independent string
    // relocations and 64-bit hash initializers with the high bit set.
    std::ofstream table(directory / "table.ll");
    table << mips::table_module_ir(target,
        {{"synthetic", module.m_base, static_cast<uint32_t>(module.m_text.size()),
          UINT64_C(0x89abcdef01234567), "guest_entry"},
         {"region-alias", 0x10014u, 4u, UINT64_C(0xfedcba9876543210), "guest_entry_region_1"}},
#if defined(_WIN32)
        true);
#else
        false);
#endif
    table.close();
    return table ? 0 : 5;
}
