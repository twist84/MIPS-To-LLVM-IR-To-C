#include "ee_native_successor_links.h"

#include <cstdio>

namespace
{
uint32_t a(ee::s_ee_cpu_state*, ee::s_ee_runtime*) { return 1u; }
uint32_t b(ee::s_ee_cpu_state*, ee::s_ee_runtime*) { return 2u; }
}

int main()
{
    ee::c_native_successor_links cache(true);
    uint32_t lookups = 0u;
    bool replaced = false;
    auto lookup = [&](uint32_t pc) -> ee::t_ee_translated_entry
    {
        ++lookups;
        if (pc == 0u || pc == 0x300u)
        {
            return nullptr;
        }
        return pc == 0x100u && !replaced ? a : b;
    };
    if (cache.resolve(0x100u, lookup) != a ||
        cache.resolve(0x200u, lookup) != b ||
        cache.resolve(0x100u, lookup) != a ||
        cache.resolve(0x200u, lookup) != b ||
        cache.resolve(0x100u, lookup) != a ||
        cache.hits() != 2u || lookups != 3u)
    {
        return 1;
    }
    // Indirect targets and misses never use another edge's pointer.
    if (cache.resolve(0x300u, lookup) != nullptr ||
        cache.resolve(0x100u, lookup) != a ||
        cache.resolve(0x300u, lookup) != nullptr ||
        cache.resolve(0u, lookup) != nullptr ||
        cache.resolve(0x100u, lookup) != a)
    {
        return 2;
    }
    // Hash collision on predecessor; the full predecessor PC still gates.
    if (cache.resolve(0x4100u, lookup) != b ||
        cache.resolve(0x100u, lookup) != a ||
        cache.resolve(0x200u, lookup) != b)
    {
        return 3;
    }
    cache.clear();
    replaced = true;
    if (cache.resolve(0x100u, lookup) != b ||
        cache.resolve(0x200u, lookup) != b ||
        cache.resolve(0x100u, lookup) != b)
    {
        return 4;
    }
    ee::c_native_successor_links disabled(false);
    if (disabled.resolve(0x100u, lookup) != b ||
        disabled.resolve(0x100u, lookup) != b || disabled.hits() != 0u)
    {
        return 5;
    }
    std::puts("EE successor links exact edge, miss, collision and unload tests passed");
    return 0;
}
