#include "ee_vu1_ready_plan.h"
#include "ee_vu1_memo_shadow.h"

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
        const auto exact_successor = ee::vu1_concrete_ready_successor(concrete, use, wait);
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
            if (concrete[i] != exact_successor[i] || concrete[i] < successor.m_low[i] || concrete[i] > successor.m_high[i])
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
    ee::s_ee_vu1_use correlated{};
    correlated.m_read_lane_count = 2u;
    correlated.m_read_lanes[0] = 0u;
    correlated.m_read_lanes[1] = 1u;
    ee::t_vu1_ready_state left{}, right{};
    left[0] = 3u;
    right[1] = 3u;
    const auto plan = ee::vu1_make_state_ready_plan({left, right}, correlated, false);
    if (plan.m_fixed_issue != 3u || plan.m_checks.any())
    {
        return 4;
    }
    right[1] = 2u;
    const auto ambiguous = ee::vu1_make_state_ready_plan({left, right}, correlated, false);
    if (ambiguous.m_fixed_issue != 0u || ambiguous.m_checks.count() != 2u)
    {
        return 5;
    }
    std::bitset<2048> reached, ending, producers, observers;
    std::array<uint32_t, 2048> direct, alternate;
    direct.fill(0xffffffffu);
    alternate.fill(0xffffffffu);
    for (uint32_t i = 0u; i <= 10u; ++i)
    {
        reached.set(i);
        if (i < 10u)
        {
            direct[i] = (i + 1u) * 8u;
        }
        if (i < 9u)
        {
            producers.set(i);
        }
    }
    observers.set(9u);
    ending.set(10u);
    auto dead = ee::vu1_dead_mac_plan(reached, ending, producers, observers,
        direct, alternate, true);
    if (!dead.test(0u) || dead.count() != 1u)
    {
        return 6;
    }
    alternate[3u] = 9u * 8u;
    dead = ee::vu1_dead_mac_plan(reached, ending, producers, observers,
        direct, alternate, true);
    if (dead.any())
    {
        return 7;
    }
    alternate[3u] = 3u * 8u; // branch permits an infinite path before next write
    producers.reset(3u);
    dead = ee::vu1_dead_mac_plan(reached, ending, producers, observers,
        direct, alternate, false);
    if (dead.test(2u) || dead.test(8u) || !dead.test(0u))
    {
        return 8;
    }
    {
        ee::c_vu1_memo_shadow cache;
        cache.observe("first", "output", 100u);
        cache.observe("first", "output", 100u);
        if (cache.hits(0) != 1u || cache.verified(0) != 1u)
        {
            return 9;
        }
        for (uint32_t i = 0u; i < 16u; ++i)
        {
            cache.observe(std::to_string(i), "output", 10u);
        }
        cache.observe("first", "output", 100u);
        if (cache.hits(0) != 1u || cache.verified(1) != 2u)
        {
            return 10;
        }
        cache.observe("first", "different", 100u);
        if (cache.hits(0) != 2u || cache.verified(0) != 1u || cache.mismatches() != 1u)
        {
            return 11;
        }
        ee::s_ee_vu1_state state{};
        ee::c_vu1_memo_shadow::t_data data{};
        const auto full = ee::c_vu1_memo_shadow::input(state, data, 1u, 2u, 3u, true);
        const auto projected = ee::c_vu1_memo_shadow::input(state, data, 1u, 2u, 3u, false);
        state.m_acc_overflow_mask = 1u;
        if (full == ee::c_vu1_memo_shadow::input(state, data, 1u, 2u, 3u, true) ||
            projected != ee::c_vu1_memo_shadow::input(state, data, 1u, 2u, 3u, false) ||
            projected == ee::c_vu1_memo_shadow::input(state, data, 1u, 2u, 4u, false))
        {
            return 12;
        }
        const std::vector<uint8_t> path{1u, 2u, 3u};
        const auto output = ee::c_vu1_memo_shadow::output(state, data, 2u, 3u, 8u,
            {4u, 5u}, path, 1u);
        if (output == ee::c_vu1_memo_shadow::output(state, data, 2u, 3u, 8u,
                {5u, 4u}, path, 1u) ||
            output == ee::c_vu1_memo_shadow::output(state, data, 2u, 4u, 8u,
                {4u, 5u}, path, 1u))
        {
            return 13;
        }
    }
    std::puts("VU1 shadow memoisation: exact keys, output consistency, LRU rank and ordered kicks");
    std::puts("VU1 bounded readiness: 50000 concrete transfers, 200000 interval plans, correlated states and MAC liveness proofs");
    return 0;
}
