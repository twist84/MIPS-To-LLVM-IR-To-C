#include "ee_patch_vsync.h"

#include <cstdio>

namespace
{
int fail(const char* message)
{
    std::fprintf(stderr, "%s\n", message);
    return 1;
}
}

int main()
{
    ee::c_ee_patch_vsync patch;
    const char* invalid[] = {
        "ps2-executable-vsync-v3\n1\n00000004 12345678 00005678 ffff0000\n",
        "ps2-executable-vsync-v1\n0\n",
        "ps2-executable-vsync-v1\n4097\n",
        "ps2-executable-vsync-v1\n1\n00000005 12345678 00005678\n",
        "ps2-executable-vsync-v1\n1\n02000000 12345678 00005678\n",
        "ps2-executable-vsync-v1\n2\n00000004 12345678 00005678\n00000004 12345678 00005678\n",
        "ps2-executable-vsync-v2\n1\n00000004 12345678 00005678 ff000000\n",
        "ps2-executable-vsync-v2\n1\n00000004 12345678 00005678 fffe0000\n",
        "ps2-executable-vsync-v1\n1\n00000004 12345678 00005678\nextra\n",
    };
    for (const char* text : invalid)
    {
        if (patch.parse(text) || patch.enabled())
        {
            return fail("invalid plan was accepted or partially retained");
        }
    }
    if (!patch.parse("ps2-executable-vsync-v2\n2\n00000004 12345678 00005678 ffff0000\n"
                     "00000008 aabbccdd aabbcc01 000000ff\n"))
    {
        return fail("valid masked plan refused");
    }
    ee::ee_memory memory(0x100u);
    memory.write32(4u, 0x12345678u);
    memory.write32(8u, 0xaabbcc00u);
    if (patch.apply_field(memory) || patch.active() || memory.read32(4u) != 0x12345678u)
    {
        return fail("first activation with mismatched old words was not atomic");
    }
    memory.write32(8u, 0xaabbccddu);
    if (!patch.matches(memory) || !patch.apply_field(memory) || !patch.active() ||
        !patch.matches(memory) || patch.fields_applied() != 1u || memory.read32(4u) != 0x00005678u ||
        memory.read32(8u) != 0xaabbcc01u)
    {
        return fail("first masked application failed");
    }
    memory.write8(6u, 0x12u);
    memory.write8(9u, 0x99u);
    if (patch.matches(memory) || patch.apply_field(memory) || patch.fields_applied() != 1u ||
        memory.read32(4u) != 0x00125678u || memory.read32(8u) != 0xaabb9901u)
    {
        return fail("unpatched neighbor conflict did not refuse atomically");
    }
    memory.write8(9u, 0xccu);
    memory.write8(8u, 0x80u);
    if (!patch.apply_field(memory) || !patch.matches(memory) || patch.fields_applied() != 2u)
    {
        return fail("repeat field did not restore only the selected bytes");
    }
    ee::c_ee_patch_vsync legacy;
    if (!legacy.parse("ps2-executable-vsync-v1\r\n1\r\n00000004 00005678 00000000\r\n") ||
        !legacy.apply_field(memory) || memory.read32(4u) != 0u)
    {
        return fail("legacy full-word plan refused");
    }
    std::puts("EE VSync patch transaction passed");
    return 0;
}
