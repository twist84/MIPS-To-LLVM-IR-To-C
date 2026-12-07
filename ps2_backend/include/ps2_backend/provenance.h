#pragma once

#include "ps2_backend/inventory.h"

#include <set>

namespace ps2_backend
{
    struct s_fingerprints
    {
        t_options current;
        std::map<std::string, std::set<std::string>> legacy;
    };

    struct s_translation_sources
    {
        s_fingerprints host, guest;
    };

    s_translation_sources translation_sources(const std::filesystem::path& elf,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, bool certificates);
    bool matching_sources(const t_json& saved, const s_fingerprints& current);

    // Require canonical, owned shared IR and current source provenance.
    // Returns immutable input identity, including the normalized function map.
    t_json verify_shared_source(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const s_translation_sources& sources,
        c_incremental_inventory* inventory = nullptr, const t_json* generation_inputs = nullptr);

    // Normalize and certify a freshly lowered, unpublished local IR directory.
    // The caller owns the original-generation lock and the private directory.
    t_json certify_initial_shared_source(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const s_translation_sources& sources);

    // Full current-source and artifact inspection. No archive/publication or
    // execution. Profile 5 requires a native CPU-target probe (not yet ported).
    t_json verify_translation_cache(const std::filesystem::path& cache,
        const std::filesystem::path& metadata, const std::filesystem::path& library,
        const s_translation_sources& sources, unsigned profile);
}
