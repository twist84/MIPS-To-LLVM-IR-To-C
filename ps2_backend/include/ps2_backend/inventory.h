#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/options.h"

#include <filesystem>
#include <memory>
#include <optional>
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
    // Session-local immutable artifact authentication. On local Windows
    // NTFS, retain a read handle denying writes/deletion; on other systems
    // or when protection is unavailable, verify full bytes on every check.
    // No persistent cache and no timestamp-only trust.
    struct s_ntfs_file_stamp;
    struct s_incremental_digest;

    class c_authenticated_file
    {
    public:
        c_authenticated_file(const std::filesystem::path& path, std::string_view expected_sha256);
        ~c_authenticated_file();
        c_authenticated_file(const c_authenticated_file&) = delete;
        c_authenticated_file& operator=(const c_authenticated_file&) = delete;
        bool guarded() const;
        void verify() const;

    private:
        friend s_incremental_digest verify_incremental_file(const std::filesystem::path&,
            std::string_view, const std::optional<s_ntfs_file_stamp>&);
        struct s_guard;
        std::filesystem::path m_path;
        std::string m_expected;
        std::unique_ptr<s_guard> m_guard;
    };

    // The USN checkpoint is an observation, not digest authority. Only a
    // previously authenticated record may be supplied for reuse.
    struct s_ntfs_checkpoint
    {
        std::string volume;
        std::uint64_t journal{};
        std::int64_t first{}, lowest{}, next{};
    };

    struct s_ntfs_file_stamp
    {
        s_ntfs_checkpoint checkpoint;
        std::uint64_t file_id{}, size{}, last_write{}, change_time{};
        std::int64_t usn{};
    };

    struct s_incremental_digest
    {
        s_file_digest digest;
        std::optional<s_ntfs_file_stamp> stamp;
        bool reused{};
    };

    bool ntfs_stamp_reusable(const s_ntfs_file_stamp& previous, const s_ntfs_file_stamp& current);

    // Expected digest comes from authenticated provenance, never the
    // incremental cache. An unavailable or discontinuous journal falls
    // back to full hashing. No journal creation or privilege elevation.
    s_incremental_digest verify_incremental_file(const std::filesystem::path& path,
        std::string_view expected_sha256, const std::optional<s_ntfs_file_stamp>& previous = {});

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
