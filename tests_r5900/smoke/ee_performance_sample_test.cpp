#include "ee_performance_overlay.h"

#include <cstdio>
#include <memory>
#include <string>

int main()
{
    std::FILE* raw = nullptr;
#ifdef _MSC_VER
    if (tmpfile_s(&raw) != 0)
    {
        return 1;
    }
#else
    raw = std::tmpfile();
#endif
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file(raw, &std::fclose);
    ee::c_ee_performance_overlay overlay;
    if (!file || !overlay.set_report(file.get()) || overlay.visible())
    {
        return 2;
    }
    ee::s_ee_performance_counters counters{};
    counters.m_clock_available = true;
    counters.m_crt_mode = 2u;
    overlay.sample(10.0, counters);
    overlay.sample(10.125, counters); // Too soon; do not emit a sample.
    counters.m_cycles = 73728000u;
    counters.m_dispatches = 25000u;
    counters.m_instructions = 25000000u;
    counters.m_fields = 9u;
    counters.m_presentations = 8u;
    counters.m_draws = 2500u;
    overlay.sample(10.25, counters); // Hidden, still collected.
    overlay.toggle();
    counters.m_cycles *= 2u;
    counters.m_dispatches *= 2u;
    counters.m_instructions *= 2u;
    counters.m_fields *= 2u;
    counters.m_presentations *= 2u;
    counters.m_draws *= 2u;
    if (!overlay.sample(10.5, counters))
    {
        return 3;
    }
    ee::s_ee_overlay_text expected{};
    expected.set_line(3u, "GUEST        36.0 / 59.94 F/S");
    for (uint32_t i = 3u * ee::k_ee_overlay_columns * 2u;
        i < 4u * ee::k_ee_overlay_columns * 2u; ++i)
    {
        if (overlay.text().m_words[i] != expected.m_words[i])
        {
            return 4;
        }
    }
    // Changing video standard invalidates the baseline; no cross-mode row.
    counters.m_crt_mode = 3u;
    overlay.sample(10.75, counters);
    overlay.toggle();
    counters.m_fields += 12u;
    counters.m_presentations += 11u;
    overlay.sample(11.0, counters);
    std::rewind(file.get());
    char line[1024]{};
    if (!std::fgets(line, sizeof(line), file.get()) ||
        std::string(line).find("start_s,end_s,interval_s,start_dispatch,end_dispatch,start_field,end_field,guest_hz,present_fps,nominal_hz") != 0)
    {
        return 5;
    }
    const char* rows[] = {
        "0.000000,0.250000,0.250000,0,25000,0,9,36.000000,32.000000,59.940060,100.000000,0,100000000.000000,100000.000000,10000.000000,1,0,0.000000,0.000000,2\n",
        "0.250000,0.500000,0.250000,25000,50000,9,18,36.000000,32.000000,59.940060,100.000000,0,100000000.000000,100000.000000,10000.000000,1,0,0.000000,0.000000,2\n",
        "0.750000,1.000000,0.250000,50000,50000,18,30,48.000000,44.000000,50.000000,0.000000,0,0.000000,0.000000,0.000000,1,0,0.000000,0.000000,3\n",
    };
    for (const char* expected_row : rows)
    {
        if (!std::fgets(line, sizeof(line), file.get()) || std::string(line) != expected_row)
        {
            std::fprintf(stderr, "unexpected performance row: %s\nexpected: %s", line, expected_row);
            return 6;
        }
    }
    if (std::fgets(line, sizeof(line), file.get()))
    {
        return 7;
    }
    std::puts("PASS: exact F5/CSV field rate, cadence, hidden collection, and reset boundary");
    return 0;
}
