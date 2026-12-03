#include "ee_patch_vsync.h"
#include "ee_data_patch_vsync.h"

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
    uint32_t identity = 0x12345678u;
    if (!patch.touches_word(4u) || patch.touches_word(12u) ||
        !patch.project_instruction(4u, identity) || identity != 0x12345678u)
    {
        return fail("original instruction identity incorrect");
    }
    identity = 0u;
    if (patch.project_instruction(4u, identity) || identity != 0u)
    {
        return fail("wrong original instruction identity accepted");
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
    identity = 0x12345678u;
    if (!patch.project_instruction(4u, identity) || identity != 0x00005678u ||
        !patch.project_instruction(12u, identity) || identity != 0x00005678u)
    {
        return fail("projected or unaffected instruction identity incorrect");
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
    // The guard must check the highest address even for unsorted plans,
    // reject absent backing bytes even when the expected word is zero,
    // and observe both direct backing-store and aliased writes.
    ee::c_ee_patch_vsync guard;
    ee::ee_memory guard_memory(0x100u);
    ee::ee_memory short_guard_memory(0xffu);
    guard_memory.set_kseg_ram_aliases(true);
    if (!guard.parse("ps2-executable-vsync-v1\n2\n000000fc 00000000 11223344\n"
                     "00000004 00000000 aabbccdd\n") ||
        guard.matches(short_guard_memory) || !guard.matches(guard_memory) ||
        !guard.apply_field(guard_memory) || !guard.matches(guard_memory))
    {
        return fail("guard backing span or unsorted address check failed");
    }
    guard_memory.write32(0x800000fcu, 0x11223345u);
    if (guard.matches(guard_memory))
    {
        return fail("guard missed aliased executable write");
    }
    guard_memory.write32(0x800000fcu, 0x11223344u);
    uint8_t* fast_bytes = guard_memory.physical_ram_span(4u, 4u);
    if (fast_bytes == nullptr || !guard.matches(guard_memory))
    {
        return fail("guard failed after alias restoration");
    }
    fast_bytes[0] = 0x11u;
    if (guard.matches(guard_memory))
    {
        return fail("guard missed direct physical RAM write");
    }
    fast_bytes[0] = 0xddu;
    if (!guard.matches(guard_memory))
    {
        return fail("guard failed after direct RAM restoration");
    }
    ee::c_ee_data_patch_vsync data_patch;
    const char* invalid_data[] = {
        "ps2-data-vsync-v1\n0\n",
        "ps2-data-vsync-v1\n1\n01ffffff 2 00000001\n",
        "ps2-data-vsync-v1\n1\n00000004 1 00000100\n",
        "ps2-data-vsync-v1\n2\n00000004 4 00000000\n00000007 1 00000000\n",
        "ps2-data-vsync-v1\n1\n00000004 3 00000000\n",
        "ps2-data-vsync-v1\n1\n00000004 1 00000000\nextra\n",
    };
    for (const char* text : invalid_data)
    {
        if (data_patch.parse(text) || data_patch.enabled())
        {
            return fail("invalid data plan retained");
        }
    }
    if (!data_patch.parse("ps2-data-vsync-v1\n3\n00000005 1 00000012\n"
                          "00000009 2 00003456\n000000fc 4 12345678\n"))
    {
        return fail("valid data plan refused");
    }
    ee::ee_memory small(0x20u);
    small.write32(4u, 0xaabbccddu);
    if (data_patch.apply_field(small) || small.read32(4u) != 0xaabbccddu ||
        data_patch.fields_applied() != 0u)
    {
        return fail("data application was not atomic");
    }
    memory.write32(4u, 0xaabbccddu);
    memory.write32(8u, 0xaabbccddu);
    if (!data_patch.apply_field(memory) || memory.read32(4u) != 0xaabb12ddu)
    {
        return fail("data byte application failed");
    }
    if (memory.read32(8u) != 0xaa3456ddu || memory.read32(0xfcu) != 0x12345678u)
    {
        return fail("data halfword/word incorrect");
    }
    memory.write32(4u, 0x11223344u);
    if (!data_patch.apply_field(memory) || memory.read32(4u) != 0x11221244u ||
        data_patch.fields_applied() != 2u)
    {
        return fail("data repeat did not preserve guest neighbor bytes");
    }
    ee::c_ee_patch_vsync mixed_code;
    ee::c_ee_data_patch_vsync mixed_data;
    if (!mixed_code.parse("ps2-executable-vsync-v1\n1\n00000004 12345678 00005678\n") ||
        !mixed_data.parse("ps2-data-vsync-v1\n1\n000000fc 4 87654321\n"))
    {
        return fail("mixed plans refused");
    }
    small.write32(4u, 0x12345678u);
    if (ee::apply_patch_vsync_field(mixed_code, mixed_data, small) ||
        mixed_code.active() || small.read32(4u) != 0x12345678u)
    {
        return fail("mixed data failure changed executable RAM");
    }
    memory.write32(4u, 0u);
    memory.write32(0xfcu, 0u);
    if (ee::apply_patch_vsync_field(mixed_code, mixed_data, memory) ||
        mixed_data.fields_applied() != 0u || memory.read32(0xfcu) != 0u)
    {
        return fail("mixed executable failure changed data RAM");
    }
    memory.write32(4u, 0x12345678u);
    if (!ee::apply_patch_vsync_field(mixed_code, mixed_data, memory) ||
        !mixed_code.active() || mixed_code.fields_applied() != 1u ||
        mixed_data.fields_applied() != 1u || memory.read32(4u) != 0x00005678u ||
        memory.read32(0xfcu) != 0x87654321u)
    {
        return fail("mixed field application failed");
    }
    std::puts("EE VSync patch transaction passed");
    return 0;
}
