#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ps2_backend
{
    struct s_vu0_trace_comparison
    {
        std::uint64_t mismatch_count{};
        std::vector<std::string> mismatches;
    };

    // Compare supplied architectural evidence, not independently authenticated
    // program bytes or hardware execution. Malformed/incompatible inputs throw.
    // Retain at most 100 messages, while counting all reported differences.
    s_vu0_trace_comparison compare_vu0_traces(const std::filesystem::path& reference,
        const std::filesystem::path& candidate);
}
