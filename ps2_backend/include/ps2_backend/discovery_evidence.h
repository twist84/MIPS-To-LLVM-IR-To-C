#pragma once

#include "ps2_backend/json.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string_view>
#include <vector>

namespace ps2_backend
{
    using t_discovery_sources = std::map<std::uint32_t, std::set<std::string>>;
    using t_module_coverage = std::map<std::uint32_t, std::vector<std::size_t>>;

    struct s_discovery_inputs
    {
        std::filesystem::path metadata, snapshot, elf, ledger;
        std::vector<std::filesystem::path> logs;
    };

    // Positive historical evidence; a table sibling is not a confirmed miss.
    t_discovery_sources collect_discovery_evidence(std::string_view text);
    t_json attribute_discovery(const s_discovery_inputs& inputs, const t_json& ir_hashes,
        const t_module_coverage& owners, t_json& module_rows);
}
