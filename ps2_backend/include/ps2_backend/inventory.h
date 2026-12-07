#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/options.h"

#include <filesystem>
#include <vector>

namespace ps2_backend
{
    struct s_file_digest
    {
        std::string sha256;
        std::uint64_t size{};
    };

    // Read-only, rejects redirected filesystem entries and changes observed
    // during hashing. These checks are not a substitute for a publication lock.
    s_file_digest digest_regular_file(const std::filesystem::path& path);
    // Full content digests, in input order. Bounded parallel reads for large
    // inventories; all workers join and any read failure is propagated.
    std::vector<s_file_digest> digest_regular_files(const std::vector<std::filesystem::path>& paths);
    t_json read_manifest(const std::filesystem::path& path);
    bool valid_sha256(std::string_view value);

    // Verify a matched patch inventory against an independently supplied
    // hash map. Both ordinary and content-addressed shared modules are supported.
    // This does not authenticate the generation receipt or authorize linking.
    t_options verify_module_inventory(const std::filesystem::path& folder,
                                      const t_options& expected,
                                      const std::map<std::string, std::uint64_t>& sizes = {});

    struct s_matched_inventory
    {
        std::string key;
        std::uint64_t ir_modules{}, object_modules{}, object_bytes{};
        bool native{};
    };

    // Authenticate the internal historical generation inventories only.
    // Current ELF, toolchain, coverage and runtime admission are separate.
    s_matched_inventory verify_matched_generation(const std::filesystem::path& generation);
    std::string matched_inventory_json(const s_matched_inventory& inventory);
}
