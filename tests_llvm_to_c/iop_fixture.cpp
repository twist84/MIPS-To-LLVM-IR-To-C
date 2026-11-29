#include "mips/ir_lifter.h"

#include <cstdint>
#include <iostream>

int main()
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
    std::cout << mips::lift_module_ir(mips::e_ir_target::iop, module, "guest_entry");
    return 0;
}
