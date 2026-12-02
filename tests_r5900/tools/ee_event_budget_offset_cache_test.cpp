#include "ee_event_budget_offset_cache.h"

#include <cstdint>
#include <cstdio>
#include <random>

static bool reference(uint64_t slots, uint64_t idle,
    uint64_t boundaries, uint64_t published)
{
    if (slots > UINT64_MAX - idle ||
        boundaries > (UINT64_MAX - slots - idle) / 300u)
    {
        return false;
    }
    return slots + idle + boundaries * 300u == published;
}

int main()
{
    ee::c_ee_event_budget_offset_cache cache;
    std::mt19937_64 rng(0x5900u);
    const uint64_t edges[] = {0u, 1u, 299u, 300u, UINT64_MAX / 300u,
        UINT64_MAX / 300u + 1u, UINT64_MAX - 300u, UINT64_MAX - 1u, UINT64_MAX};
    uint64_t checked = 0u;
    auto check = [&](uint64_t slots, uint64_t idle, uint64_t hle, uint64_t published)
    {
        ++checked;
        return cache.matches(slots, idle, hle, published) ==
            reference(slots, idle, hle, published);
    };
    for (uint64_t idle : edges)
    {
        for (uint64_t hle : edges)
        {
            for (uint64_t slots : edges)
            {
                // Repeat the exact key, change slots, then exercise stale
                // published clocks and modular arithmetic overflow.
                const uint64_t now = slots + idle + hle * 300u;
                if (!check(slots, idle, hle, now) ||
                    !check(slots, idle, hle, now + 1u) ||
                    !check(slots + 1u, idle, hle, now + 1u))
                {
                    return 1;
                }
            }
        }
    }
    for (uint64_t i = 0; i < 100000; ++i)
    {
        const uint64_t idle = rng() & 0xffffu;
        const uint64_t hle = (i & 1u) ? rng() & 0xffffu : rng();
        const uint64_t slots = rng();
        const uint64_t now = slots + idle + hle * 300u;
        if (!check(slots, idle, hle, now) ||
            !check(slots + 1u, idle, hle, now + 1u) ||
            !check(slots, idle, hle, now ^ 1u))
        {
            return 1;
        }
    }
    std::printf("EE event-budget offset reuse: %llu exact comparisons\n",
        static_cast<unsigned long long>(checked));
    return 0;
}
