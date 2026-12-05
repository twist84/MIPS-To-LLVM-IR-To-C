#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/options.h"

#include <filesystem>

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
    s_json read_manifest(const std::filesystem::path& path);
    bool valid_sha256(std::string_view value);

    // Verify a matched patch inventory against an independently supplied
    // hash map. Both ordinary and content-addressed shared modules are supported.
    // This does not authenticate the generation receipt or authorize linking.
    t_options verify_module_inventory(const std::filesystem::path& folder,
                                      const t_options& expected);
}
