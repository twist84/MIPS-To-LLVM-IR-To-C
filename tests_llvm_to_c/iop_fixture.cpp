#include "mips/ir_lifter.h"

#include <iostream>

int main()
{
    // addiu t0, zero, 42; jr ra; nop
    const mips::s_ir_module module{
        "synthetic", 0x10000u,
        {0x2au, 0u, 0x08u, 0x24u, 0x08u, 0u, 0xe0u, 0x03u, 0u, 0u, 0u, 0u}
    };
    std::cout << mips::lift_module_ir(mips::e_ir_target::iop, module, "guest_entry");
    return 0;
}
