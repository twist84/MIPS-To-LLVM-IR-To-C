#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/options.h"

#include <array>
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
        std::string authenticated_sha256;
    };

    // V3 NTFS records may encode a legacy 64-bit ID in a 128-bit field.
    // Never truncate a genuinely wider identity.
    bool ntfs_v3_file_id_matches(const std::array<std::uint8_t, 16>& record,
        const std::array<std::uint8_t, 16>& held, std::uint64_t legacy);

    struct s_ntfs_observation
    {
        const char* status{"unavailable"};
        std::uint32_t win32_error{};
        std::uint16_t record_version{};
        const char* volume_method{"none"};
        std::string volume_attempts{};
    };

    struct s_incremental_digest
    {
        s_file_digest digest;
        std::optional<s_ntfs_file_stamp> stamp;
        bool reused{};
        s_ntfs_observation before{}, after{};
    };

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

    bool ntfs_stamp_reusable(const s_ntfs_file_stamp& previous, const s_ntfs_file_stamp& current);

    // Expected digest comes from authenticated provenance, never the
    // incremental cache. An unavailable or discontinuous journal falls
    // back to full hashing. No journal creation or privilege elevation.
    s_incremental_digest verify_incremental_file(const std::filesystem::path& path,
        std::string_view expected_sha256, const std::optional<s_ntfs_file_stamp>& previous = {});

    struct s_expected_file
    {
        std::filesystem::path path;
        std::string sha256;
    };

    struct s_inventory_verification
    {
        std::vector<s_file_digest> digests;
        std::size_t reused{}, hashed{}, checkpointed{};
    };

    struct s_incremental_counts
    {
        std::size_t reused{}, hashed{}, checkpointed{};
    };

    // Optional Windows user-scoped DPAPI proof inventory. Scope is an
    // independently authenticated generation identity. Only verified
    // batches can enter a new inventory; publish explicitly after all
    // enclosing validation succeeds, with the caller's locks held.
    // Not a security boundary against code running as the same OS user.
    class c_incremental_inventory
    {
    public:
        // Empty store selects a strictly in-memory inventory (no load/save).
        c_incremental_inventory(const std::filesystem::path& store, std::string_view scope);
        ~c_incremental_inventory();
        c_incremental_inventory(const c_incremental_inventory&) = delete;
        c_incremental_inventory& operator=(const c_incremental_inventory&) = delete;
        // Optional size policy controls whether to attempt USN observation,
        // never whether to authenticate content. Zero retains the existing
        // all-files pilot. A bypassed file is fully SHA-256 verified.
        s_inventory_verification verify(const std::vector<s_expected_file>& files,
            std::uint64_t minimum_checkpoint_bytes = 0);
        s_incremental_counts counts() const;
        bool publish();

    private:
        struct s_impl;
        std::unique_ptr<s_impl> m_impl;
    };

    // Read-only artifact inventory for an explicit ordinary directory.
    // IR mode selects .ll and .bc files; all mode includes every regular file.
    // This observes bytes only and never grants cache or execution admission.
    t_json inspect_artifact_inventory(const std::filesystem::path& directory, bool ir_only);
    // Compare a complete prior observation bound to a caller-supplied SHA-256.
    // The receipt must be outside the observed directory; no admission authority.
    t_json verify_artifact_inventory(const std::filesystem::path& directory,
        const std::filesystem::path& receipt, std::string_view expected_sha256);

    t_json read_manifest(const std::filesystem::path& path);
    bool valid_sha256(std::string_view value);

    // Read-only verification of an unpacked historical recovery IR backup.
    // Internal inventory integrity only; not current source/ELF provenance,
    // native cache admission, archive extraction or restoration authority.
    t_json verify_ir_backup(const std::filesystem::path& root);

    // Produce a historical backup inventory for an already isolated,
    // allowlisted IR-only tree without writing a receipt or moving files.
    // Existing receipts are refused; stdout must be saved outside root.
    t_json plan_ir_backup(const std::filesystem::path& root);

    // Copy recovery files from a displaced legacy tree into a fresh
    // isolated directory, leaving all source bytes and native payloads.
    // Does not authorize cache admission or publish an active generation.
    t_json create_ir_backup(const std::filesystem::path& source,
        const std::filesystem::path& destination);

    // Copy an already verified unpacked backup with its exact receipt.
    // A fresh, separate destination is required; no source modification.
    t_json stage_ir_backup(const std::filesystem::path& source,
        const std::filesystem::path& destination);

    // Shared recovery filename allowlist and fresh-directory guard for
    // isolated archive staging. Callers must validate archive path syntax.
    bool is_ir_backup_file(const std::filesystem::path& relative);
    void require_fresh_ir_backup_directory(const std::filesystem::path& destination);

    // Verify a matched patch inventory against an independently supplied
    // hash map. Both ordinary and content-addressed shared modules are supported.
    // This does not authenticate the generation receipt or authorize linking.
    using t_module_paths = std::map<std::string, std::filesystem::path>;
    // Same verification as verify_module_inventory; return logical names
    // with their checked local or content-addressed physical paths.
    t_module_paths resolve_module_inventory(const std::filesystem::path& folder,
        const t_options& expected, const std::map<std::string, std::uint64_t>& sizes = {});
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
