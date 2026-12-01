#include "ee_vu1_ready_plan.h"

#include <cstdio>

int main()
{
    uint32_t rng = 0xa4d17381u;
    const auto random = [&]()
    {
        rng = rng * 1664525u + 1013904223u;
        return rng;
    };
    for (uint32_t trial = 0; trial < 50000u; ++trial)
    {
        ee::s_vu1_ready_interval interval{};
        interval.m_reached = true;
        std::array<uint8_t, 144> concrete{};
        for (uint32_t i = 0; i < concrete.size(); ++i)
        {
            const auto low = random() % 5u;
            const auto high = low + random() % (5u - low);
            interval.m_low[i] = static_cast<uint8_t>(low);
            interval.m_high[i] = static_cast<uint8_t>(high);
            concrete[i] = static_cast<uint8_t>(low + random() % (high - low + 1u));
        }
        ee::s_ee_vu1_use use{};
        use.m_read_lane_count = 4u;
        use.m_write_lane_count = 4u;
        use.m_vi_index_count = 2u;
        for (uint32_t i = 0; i < 4u; ++i)
        {
            use.m_read_lanes[i] = static_cast<uint8_t>(random() % 128u);
            use.m_write_lanes[i] = static_cast<uint8_t>(random() % 128u);
        }
        for (uint32_t i = 0; i < 2u; ++i)
        {
            use.m_vi_indices[i] = static_cast<uint8_t>(1u + random() % 15u);
        }
        use.m_vi_load = 1u + random() % 15u;
        uint8_t exact = 1u;
        for (uint32_t i = 0; i < use.m_read_lane_count; ++i)
        {
            exact = std::max(exact, concrete[use.m_read_lanes[i]]);
        }
        for (uint32_t i = 0; i < use.m_vi_index_count; ++i)
        {
            exact = std::max(exact, concrete[128u + use.m_vi_indices[i]]);
        }
        for (const bool prune : {false, true})
        {
            for (const bool fixed : {false, true})
            {
                const auto plan = ee::vu1_make_ready_plan(interval, use, prune, fixed);
                uint8_t planned = plan.m_fixed_issue != 0u ? plan.m_fixed_issue : 1u;
                if (plan.m_fixed_issue == 0u)
                {
                    for (uint32_t i = 0; i < concrete.size(); ++i)
                    {
                        if (plan.m_checks.test(i))
                        {
                            planned = std::max(planned, concrete[i]);
                        }
                    }
                }
                if (planned != exact)
                {
                    return 1;
                }
            }
        }
        const bool scalar_wait = (random() & 1u) != 0u;
        const uint32_t wait = scalar_wait ? random() % 12u : 0u;
        const auto successor = ee::vu1_ready_successor(interval, use, scalar_wait);
        for (auto& remaining : concrete)
        {
            remaining = static_cast<uint8_t>(std::max(0, int(remaining) - int(exact) - int(wait)));
        }
        const auto remaining_write = static_cast<uint8_t>(std::max(0, 4 - int(wait)));
        for (uint32_t i = 0; i < use.m_write_lane_count; ++i)
        {
            concrete[use.m_write_lanes[i]] = remaining_write;
        }
        concrete[128u + use.m_vi_load] = remaining_write;
        for (uint32_t i = 0; i < concrete.size(); ++i)
        {
            if (concrete[i] < successor.m_low[i] || concrete[i] > successor.m_high[i])
            {
                return 2;
            }
        }
        ee::s_vu1_ready_interval joined{};
        if (!ee::vu1_join_ready(joined, successor) ||
            ee::vu1_join_ready(joined, successor))
        {
            return 3;
        }
    }
    std::puts("VU1 bounded readiness: 50000 concrete transfers and 200000 plans");
    return 0;
}
