#include "ps2_backend/native_emit.h"
#include "ps2_backend/file_lock.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/link_plan.h"
#include "ps2_backend/provenance.h"
#include "ps2_backend/process.h"
#include "ps2_backend/sha256.h"
#include "ps2_backend/live_miss.h"
#include "ps2_backend/sibling_tables.h"
#include "ps2_backend/append_publication.h"
#include "ps2_backend/catalogue.h"
#include "ps2_backend/disc.h"
#include "ps2_backend/iop_catalogue.h"
#include <set>
#include <charconv>
#include <chrono>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

namespace ps2_backend
{
    namespace
    {
        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        std::string utf8(const std::filesystem::path& path)
        {
            const auto value = path.u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }

        std::filesystem::path from_utf8(std::string_view text)
        {
            return std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(text.data()), text.size()));
        }

        bool valid_generation(std::string_view name)
        {
            return name.starts_with("generation-") && name.size() > 11 && name.size() <= 128 &&
                std::all_of(name.begin() + 11, name.end(), [](char ch)
                {
                    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
                        ch == '_' || ch == '-';
                });
        }

        t_json header_hashes(const std::filesystem::path& source)
        {
            t_json result = t_json::object();
            for (const char* name : {"include", "src/runtime"})
            {
                const auto root = source / name;
                require(std::filesystem::is_directory(root), "missing runtime header root");
                for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
                {
                    require(!entry.is_symlink(), "redirected runtime header entry");
                    const auto extension = entry.path().extension();
                    if (entry.is_regular_file() && (extension == ".h" || extension == ".hpp" ||
                        extension == ".inc" || extension == ".inl"))
                    {
                        result[utf8(entry.path().lexically_relative(source))] =
                            digest_regular_file(entry.path()).sha256;
                    }
                }
            }
            return result;
        }

        t_json environment()
        {
            t_json result = t_json::object();
            for (const char* name : {"PATH", "INCLUDE", "LIB", "LIBPATH", "CPATH",
                "CPLUS_INCLUDE_PATH", "CXXFLAGS", "SDKROOT", "LIBRARY_PATH",
                "COMPILER_PATH", "GCC_EXEC_PREFIX", "VCToolsInstallDir",
                "WindowsSdkDir", "WindowsSDKVersion", "CL", "_CL_", "SOURCE_DATE_EPOCH"})
            {
                const char* value = std::getenv(name);
                result[name] = value == nullptr ? t_json(nullptr) : t_json(value);
            }
            return result;
        }

        void verify_digest(const std::filesystem::path& path, const t_json& hash, const t_json& size)
        {
            const auto actual = digest_regular_file(path);
            require(hash == actual.sha256 && json_unsigned(size) == actual.size &&
                actual.size > 0, "generation artifact differs");
        }

        // Store guest-only recovery evidence, never a legacy executable
        // cache receipt. The caller owns the canonical shared IR lock.
        t_json archive_native_inventory(const s_game_layout& layout,
            const std::filesystem::path& metadata, const t_json& inputs)
        {
            require(metadata == layout.ee / "ir/ee_functions.json" &&
                inputs.at("elf_key") == layout.identity.key &&
                inputs.at("elf_identity") == parse_json(identity_json(layout.identity)),
                "native inventory layout differs");
            const auto map = read_manifest(metadata);
            auto order = t_json::array();
            std::set<std::string> names;
            const auto& hashes = json_object(inputs.at("ir_hashes"));
            for (const auto& fn : json_array(map.at("functions")))
            {
                const auto& name = json_text(fn.at("ir_path"));
                require(hashes.contains(name) && names.insert(name).second,
                    "native inventory order differs");
                order.push_back(name);
            }
            require(!order.empty() && order.size() == hashes.size() &&
                inputs.at("metadata_sha256") == digest_regular_file(metadata).sha256,
                "native inventory metadata differs");
            const t_json snapshot{{"schema", "ps2-native-known-ir-v1"},
                {"inputs", {{"ELF", layout.identity.sha256}}},
                {"ir_sources", inputs.at("guest_sources")},
                {"known_entries", order}, {"ir_hashes", hashes},
                {"map_sha256", inputs.at("map_sha256")}};
            const auto bytes = snapshot.dump(2, ' ', true) + "\n";
            c_sha256 sha;
            sha.update(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
            const auto hash = sha.finish();
            // Check each parent before creating its child. Do not follow
            // redirections into a different game's history.
            for (const auto& path : {layout.runtime, layout.history.parent_path(), layout.history})
            {
                require(std::filesystem::canonical(path.parent_path()) == path.parent_path(),
                    "redirected native recovery history parent");
                std::filesystem::create_directory(path);
                require(std::filesystem::is_directory(path) &&
                    std::filesystem::canonical(path) == path &&
                    !std::filesystem::is_symlink(std::filesystem::symlink_status(path)),
                    "redirected native recovery history");
#ifdef _WIN32
                const auto attributes = GetFileAttributesW(path.c_str());
                require(attributes != INVALID_FILE_ATTRIBUTES &&
                    (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0,
                    "reparse native recovery history");
#endif
            }
            const auto destination = layout.history / ("native-" + layout.identity.sha256.substr(0, 12) +
                "-" + std::to_string(order.size()) + "-" + hash.substr(0, 16) + ".json");
            const auto present = [](const std::filesystem::path& path)
            {
                return std::filesystem::exists(path) ||
                    std::filesystem::is_symlink(std::filesystem::symlink_status(path));
            };
            if (!present(destination))
            {
                const auto temporary = layout.history / (".native-" + hash + ".tmp");
                require(!present(temporary), "native inventory publication interrupted");
                std::ofstream output(temporary, std::ios::binary);
                output << bytes;
                output.close();
                require(static_cast<bool>(output) && digest_regular_file(temporary).sha256 == hash,
                    "native inventory snapshot write failed");
                std::filesystem::create_hard_link(temporary, destination);
                std::filesystem::remove(temporary);
            }
            require(digest_regular_file(destination).sha256 == hash,
                "native inventory snapshot digest collision");
            return t_json{{"path", utf8(destination)}, {"sha256", hash}, {"entries", order.size()}};
        }

        void replace_pointer(const std::filesystem::path& cache, const t_json& pointer)
        {
            const auto active = cache / "native-active.json";
            if (std::filesystem::exists(active) ||
                std::filesystem::is_symlink(std::filesystem::symlink_status(active)))
            {
                (void)digest_regular_file(active);
            }
            const auto staging = cache / ".native-active-staging";
            require(std::filesystem::create_directory(staging), "active pointer staging exists");
            try
            {
                const auto file = staging / "pointer.json";
                std::ofstream stream(file, std::ios::binary);
                stream << pointer.dump(2) << '\n';
                stream.close();
                require(static_cast<bool>(stream), "active pointer write failed");
#ifdef _WIN32
                require(MoveFileExW(file.c_str(), active.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0, "active pointer replacement failed");
#else
                std::filesystem::rename(file, active);
#endif
            }
            catch (...)
            {
                std::error_code ignored;
                std::filesystem::remove_all(staging, ignored);
                throw;
            }
            std::error_code ignored;
            std::filesystem::remove(staging, ignored);
        }
    }

    static bool incremental_validation_requested()
    {
#ifdef _WIN32
        // Host-only explicit opt-in; never forwarded as a guest setting.
        const auto* value = std::getenv("PS2_CPP23_INCREMENTAL_VALIDATION");
        return value && std::string_view(value) == "1";
#else
        return false;
#endif
    }

    static t_json select_native_generation_locked(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile,
        const std::optional<s_previous_batch>& candidate, bool stream_output = false,
        t_json* authenticated_inputs = nullptr, const t_json* verified_source = nullptr,
        bool allow_incremental = false)
    {
        auto phase_start = std::chrono::steady_clock::now();
        const auto phase = [&](const char* name)
        {
            const auto now = std::chrono::steady_clock::now();
            if (stream_output)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - phase_start).count();
                std::cout << "Native backend: Generation validation " << name
                    << " (" << elapsed << " ms)" << std::endl;
            }
            phase_start = now;
        };
        const auto cache = std::filesystem::absolute(directory).lexically_normal();
        require(std::filesystem::is_directory(cache) && std::filesystem::canonical(cache) == cache,
            "native generation cache must be an ordinary existing directory");
        const auto active = cache / "native-active.json";
        const auto meta = std::filesystem::absolute(metadata).lexically_normal();
        const auto promotion = meta.parent_path().parent_path() / ".native-recovery-promotion.json";
        require(!std::filesystem::exists(promotion) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(promotion)),
            "pending IR recovery promotion requires explicit recovery");
        const auto root = std::filesystem::canonical(source);
        std::string name, expected_hash;
        if (candidate)
        {
            name = utf8(candidate->directory);
            expected_hash = candidate->receipt_sha256;
        }
        else
        {
            const auto pointer = read_manifest(active);
            require(pointer.at("schema") == "ps2-native-active-v1" &&
                pointer.at("metadata") == utf8(meta) &&
                json_unsigned(pointer.at("profile")) == profile &&
                !json_boolean(pointer.at("runtime_launch_allowed")), "incompatible active pointer");
            name = json_text(pointer.at("generation"));
            expected_hash = json_text(pointer.at("generation_sha256"));
        }
        require(valid_generation(name) && valid_sha256(expected_hash), "invalid generation name or digest");
        const auto generation = cache / from_utf8(name);
        const auto marker = generation / "generation.json";
        require(digest_regular_file(marker).sha256 == expected_hash, "generation receipt digest differs");
        const auto receipt = read_manifest(marker);
        std::unique_ptr<c_incremental_inventory> inventory;
        if (!candidate && allow_incremental && incremental_validation_requested())
        {
            inventory = std::make_unique<c_incremental_inventory>(
                cache / from_utf8(".ntfs-proof-" + name + ".bin"), expected_hash);
        }
        const auto current = [&]()
        {
            return verify_shared_source(elf, meta, translation_sources(elf, recompiler, root, tools, false),
                inventory.get(), inventory ? &receipt.at("inputs") : nullptr);
        };
        phase("receipt");
        // Warm preparation, post-patch and stopped-session validation can
        // reuse an earlier verified source inventory under the same IR lock.
        // Bind the current metadata/provenance and repeat the complete
        // source scan before returning. No persisted digest shortcut.
        require(!verified_source || (!candidate &&
            verified_source->at("metadata_sha256") == digest_regular_file(meta).sha256 &&
            verified_source->at("provenance_sha256") ==
                digest_regular_file(meta.parent_path() / ".shared-ir-provenance.json").sha256),
            "previously verified source changed");
        const auto inputs = verified_source ? *verified_source : current();
        phase(verified_source ? "reuse verified source inventory" : "shared IR and source fingerprints");
        const auto emitter_hash = digest_regular_file(emitter).sha256;
        const auto compiler_hash = digest_regular_file(std::filesystem::canonical(compiler)).sha256;
        const auto target = native_target_identity();
        require(receipt.at("schema") == "ps2-native-source-generation-v1" &&
            json_boolean(receipt.at("complete")) && !json_boolean(receipt.at("runtime_launch_allowed")) &&
            json_unsigned(receipt.at("profile")) == profile && receipt.at("inputs") == inputs &&
            receipt.at("target") == target && receipt.at("emitter_sha256") == emitter_hash &&
            receipt.at("compiler_sha256") == compiler_hash, "stale native generation");
        const auto batch_dir = generation / "batch";
        const auto batch_path = batch_dir / "native-batch.json";
        const auto batch_hash = digest_regular_file(batch_path).sha256;
        const auto batch = read_manifest(batch_path);
        require(receipt.at("batch_sha256") == batch_hash &&
            batch.at("identity").at("emitter_sha256") == emitter_hash &&
            batch.at("identity").at("target") == target &&
            json_unsigned(batch.at("identity").at("profile")) == profile, "batch identity differs");
        const auto linked_path = generation / "link" / "native-link.json";
        const auto linked_hash = digest_regular_file(linked_path).sha256;
        const auto linked = read_manifest(linked_path);
#ifdef _WIN32
        const std::string library_name = "game.dll";
#elif defined(__APPLE__)
        const std::string library_name = "game.dylib";
#else
        const std::string library_name = "game.so";
#endif
        const auto library = generation / "link" / library_name;
        require(receipt.at("link_sha256") == linked_hash &&
            linked.at("schema") == "ps2-experimental-data-link-v2" &&
            json_boolean(linked.at("complete")) && !json_boolean(linked.at("runtime_launch_allowed")) &&
            linked.at("library") == library_name && receipt.at("library") == "link/" + library_name &&
            linked.at("batch_sha256") == batch_hash && linked.at("target") == target &&
            linked.at("metadata_sha256") == inputs.at("metadata_sha256") &&
            linked.at("compiler_sha256") == compiler_hash &&
            linked.at("library_sha256") == receipt.at("library_sha256") &&
            linked.at("library_size") == receipt.at("library_size"), "linked identity differs");
        verify_digest(library, receipt.at("library_sha256"), receipt.at("library_size"));
        phase("toolchain and linked library");
        // The two enclosing full source scans authenticate every canonical
        // IR module. Use their exact metadata-bound hashes for the middle
        // link-plan comparison, rather than reading every IR file a third time.
        const auto plan = plan_data_link_verified_source(meta, batch_dir, batch_hash, root, compiler,
            generation / "link" / "validation-only", inputs, inventory.get());
        phase("native object inventory and link plan");
        require(linked.at("source_sha256") == plan.at("source_sha256") &&
            linked.at("function_count") == plan.at("objects").size() &&
            linked.at("header_sha256") == header_hashes(root) &&
            linked.at("compile_identity").at("environment") == environment() &&
            linked.at("compile_identity").at("source_root") == utf8(root), "current link inputs differ");
        const auto& runtime_objects = json_object(linked.at("runtime_objects"));
        require(runtime_objects.size() == 7, "incomplete runtime inventory");
        for (const char* key : {"ee_memory", "ee_unaligned", "ee_exceptions", "ee_vu0",
            "recompiled_functions", "ee_dispatcher", "ee_dispatch_data_glue"})
        {
            const auto& row = runtime_objects.at(key);
            const auto filename = library_name + "." + key + ".o";
            require(row.at("object") == filename, "invalid runtime object name");
            verify_digest(generation / "link" / filename, row.at("sha256"), row.at("size_bytes"));
        }
        phase("headers and runtime objects");
        require(current() == inputs && digest_regular_file(marker).sha256 == expected_hash &&
            digest_regular_file(batch_path).sha256 == batch_hash &&
            digest_regular_file(linked_path).sha256 == linked_hash &&
            digest_regular_file(emitter).sha256 == emitter_hash &&
            digest_regular_file(std::filesystem::canonical(compiler)).sha256 == compiler_hash,
            "generation inputs changed before selection");
        verify_digest(library, receipt.at("library_sha256"), receipt.at("library_size"));
        phase("closing source and library verification");
        const t_json pointer{{"schema", "ps2-native-active-v1"}, {"generation", name},
            {"generation_sha256", expected_hash}, {"metadata", utf8(meta)}, {"profile", profile},
            {"runtime_launch_allowed", false}};
        if (candidate)
        {
            replace_pointer(cache, pointer);
        }
        if (authenticated_inputs)
        {
            *authenticated_inputs = inputs;
        }
        if (inventory)
        {
            const auto started = std::chrono::steady_clock::now();
            const auto counts = inventory->counts();
            const bool published = inventory->publish();
            if (stream_output)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started).count();
                std::cout << "Native backend: NTFS inventory checks: reused=" << counts.reused
                    << ", hashed=" << counts.hashed << ", checkpointed=" << counts.checkpointed
                    << "; proof " << (published ? "published" : "not published")
                    << " (" << elapsed << " ms)" << std::endl;
            }
        }
        return t_json{{"pointer", pointer}, {"library", utf8(library)},
            {"library_sha256", receipt.at("library_sha256")}, {"runtime_launch_allowed", false}};
    }

    t_json select_native_generation(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile,
        const std::optional<s_previous_batch>& candidate)
    {
        const c_file_lock ir_lock(shared_ir_lock_path(metadata));
        const auto cache = std::filesystem::absolute(directory).lexically_normal();
        require(std::filesystem::is_directory(cache) && std::filesystem::canonical(cache) == cache,
            "native generation cache must be an ordinary existing directory");
        const c_file_lock pointer_lock(cache / ".native-active.lock");
        return select_native_generation_locked(elf, metadata, recompiler, source, tools,
            compiler, emitter, cache, profile, candidate);
    }

    t_json prepare_disc_generation(const std::filesystem::path& workspace,
        const std::filesystem::path& disc, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        unsigned profile, unsigned workers, std::uint32_t timeout_ms, bool stream_output, bool existing_only,
        bool recover_native, bool force_relink, bool reuse_only, bool defer_warm_replay)
    {
        require(!defer_warm_replay || (!existing_only && !recover_native && !force_relink && !reuse_only),
            "deferred admission requires combined Full replay");
        require((!force_relink && !reuse_only) || (existing_only && !recover_native &&
            !(force_relink && reuse_only)), "invalid Direct preparation mode");
        const bool rebuild_native = recover_native || force_relink;
        const auto progress = [&](const char* stage)
        {
            if (stream_output)
            {
                std::cout << "Native backend: " << stage << std::endl;
            }
        };
        progress("Inspecting disc and shared IR");
        require(profile <= 5u && workers >= 1u && workers <= 64u && timeout_ms > 0,
            "invalid initial preparation limits");
        const auto root = std::filesystem::absolute(workspace).lexically_normal();
        const auto check_directory = [](const std::filesystem::path& path)
        {
            require(std::filesystem::is_directory(path) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(path)) &&
                std::filesystem::canonical(path) == path, "redirected preparation directory");
#ifdef _WIN32
            const auto attributes = GetFileAttributesW(path.c_str());
            require(attributes != INVALID_FILE_ATTRIBUTES &&
                (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0, "reparse preparation directory");
#endif
        };
        const auto present = [](const std::filesystem::path& path)
        {
            return std::filesystem::exists(path) ||
                std::filesystem::is_symlink(std::filesystem::symlink_status(path));
        };
        const auto ensure_directory = [&](const std::filesystem::path& path)
        {
            check_directory(path.parent_path());
            std::filesystem::create_directory(path);
            check_directory(path);
        };
        check_directory(root);
        const auto elf = resolve_boot_elf(disc);
        const auto layout = inspect_game_layout(root, elf);
        const auto expected_identity = parse_json(identity_json(layout.identity));
        const auto verify_boot = [&]()
        {
            require(resolve_boot_elf(disc) == elf &&
                parse_json(identity_json(game_identity(elf))) == expected_identity,
                "disc boot identity changed during preparation");
        };
        ensure_directory(root / "generated");
        ensure_directory(root / "runtime");
        const c_file_lock preparation_lock(layout.generated.parent_path() /
            from_utf8(layout.identity.key + ".native-prepare.lock"));
        const auto preflight = [&](const std::filesystem::path& path)
        {
            if (present(path))
            {
                check_directory(path);
                const auto marker = path / "elf-identity.json";
                if (present(marker))
                {
                    (void)digest_regular_file(marker);
                    require(read_manifest(marker) == expected_identity, "game identity marker differs");
                }
                else
                {
                    require(std::filesystem::is_empty(path), "unidentified game directory");
                }
            }
        };
        preflight(layout.generated);
        preflight(layout.runtime);
        require(!existing_only || recover_native || present(layout.ee / "ir"),
            "existing authenticated guest IR required");
        require(!reuse_only || present(layout.ee / "native-sdk" /
            ("profile-" + std::to_string(profile)) / "native-active.json"),
            "reuse-only requires an existing native generation");
        const auto claim = [&](const std::filesystem::path& path)
        {
            ensure_directory(path);
            const auto marker = path / "elf-identity.json";
            if (!present(marker))
            {
                require(std::filesystem::is_empty(path), "unidentified game directory");
                const auto temporary = path / ".native-identity.tmp";
                std::ofstream output(temporary, std::ios::binary);
                output << identity_json(layout.identity);
                output.close();
                require(static_cast<bool>(output), "game identity write failed");
                try
                {
                    // Exclusive publication; never replace another claimant's marker.
                    std::filesystem::create_hard_link(temporary, marker);
                }
                catch (...)
                {
                    std::error_code ignored;
                    std::filesystem::remove(temporary, ignored);
                    throw;
                }
                std::filesystem::remove(temporary);
            }
            preflight(path);
        };
        claim(layout.generated);
        claim(layout.runtime);
        ensure_directory(root / "runtime/memcards");
        ensure_directory(root / "runtime/patches");
        // Identical pathname to shared_ee_ir.ir_lock for the canonical work
        // directory, including before its first IR directory exists.
        const c_file_lock ir_lock(layout.generated / "ee.ee-ir.lock");
        ensure_directory(layout.ee);
        require(!present(layout.ee / "shared-ir.json"),
            "shared IR alias requires explicit authenticated migration");
        const auto ir = layout.ee / "ir";
        const auto metadata = ir / "ee_functions.json";
        const auto executable = std::filesystem::absolute(recompiler).lexically_normal();
        const auto inputs = translation_sources(elf, executable, source, tools, false);
        const bool ir_hit = present(ir);
        require(!existing_only || recover_native || ir_hit, "existing guest IR disappeared before authentication");
        const auto journal = layout.ee / ".native-recovery-promotion.json";
        const bool pending_promotion = present(journal);
        require(!pending_promotion || recover_native, "pending IR recovery promotion requires explicit recovery");
        const auto snapshot = [&](const std::filesystem::path& directory)
        {
            check_directory(directory);
            auto result = t_json::object();
            // Canonical IR is a flat directory. Reject unfamiliar trees,
            // symlinks, junctions and nonregular files rather than move them.
            for (const auto& item : std::filesystem::directory_iterator(directory))
            {
                const auto digest = digest_regular_file(item.path());
                result[utf8(item.path().filename())] =
                    t_json{{"sha256", digest.sha256}, {"size", digest.size}};
            }
            return result;
        };
        const auto original_identity = [&](const std::filesystem::path& directory)
        {
            const auto old_meta = directory / "ee_functions.json";
            const auto provenance = directory / ".shared-ir-provenance.json";
            const auto metadata_hash = digest_regular_file(old_meta).sha256;
            const auto provenance_hash = digest_regular_file(provenance).sha256;
            const auto map = read_manifest(old_meta);
            const auto state = read_manifest(provenance);
            const auto& functions = json_array(map.at("functions"));
            auto order = t_json::array();
            std::set<std::string> unique;
            const auto& hashes = json_object(state.at("ir_hashes"));
            for (const auto& fn : functions)
            {
                const auto& name = json_text(fn.at("ir_path"));
                require(from_utf8(name).filename() == from_utf8(name) &&
                    hashes.contains(name) && valid_sha256(json_text(hashes.at(name))) &&
                    unique.insert(name).second, "invalid prior recovery inventory");
                order.push_back(name);
            }
            const auto& saved_elf = json_text(map.at("elf"));
            const auto map_bytes = canonical_json(map);
            c_sha256 sha;
            sha.update(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(map_bytes.data()), map_bytes.size()));
            const auto map_hash = sha.finish();
            require(map.at("path_format") == "manifest-relative-v1" &&
                std::filesystem::canonical(directory / from_utf8(saved_elf)) == elf &&
                !functions.empty() && functions.size() == hashes.size() &&
                json_unsigned(map.at("function_count")) == functions.size() &&
                state.at("schema") == "ee-shared-ir-v1" &&
                matching_sources(state.at("ir_sources"), inputs.guest) &&
                state.at("metadata_sha256") == metadata_hash &&
                state.at("history").at(metadata_hash) ==
                    t_json{{"count", functions.size()}, {"map", map_hash}} &&
                digest_regular_file(old_meta).sha256 == metadata_hash &&
                digest_regular_file(provenance).sha256 == provenance_hash,
                "prior metadata or provenance cannot authenticate");
            return t_json{{"known_entries", order}, {"ir_hashes", hashes},
                {"map_sha256", map_hash}};
        };
        const auto resume_promotion = [&]()
        {
            const auto hash = digest_regular_file(journal).sha256;
            const auto transaction = read_manifest(journal);
            const auto& name = json_text(transaction.at("stage"));
            constexpr std::string_view prefix = ".native-reconstruction-";
            require(transaction.at("schema") == "ps2-native-ir-promotion-v1" &&
                transaction.at("elf_sha256") == layout.identity.sha256 &&
                name.starts_with(prefix) && name.size() > prefix.size() &&
                name.size() <= prefix.size() + 4 &&
                std::all_of(name.begin() + static_cast<std::ptrdiff_t>(prefix.size()), name.end(),
                    [](char ch) { return ch >= '0' && ch <= '9'; }),
                "invalid IR recovery promotion journal");
            const auto stage = layout.generated / from_utf8(name);
            check_directory(stage);
            require(digest_regular_file(stage / "promotion.json").sha256 == hash &&
                digest_regular_file(stage / "reconstruction.json").sha256 ==
                    json_text(transaction.at("receipt_sha256")), "IR promotion evidence differs");
            const auto receipt = read_manifest(stage / "reconstruction.json");
            const auto staged_ir = stage / "ir";
            const auto backup = stage / "previous-ir";
            const bool staged = present(staged_ir);
            const bool backed_up = present(backup);
            require(staged || backed_up, "invalid IR promotion directory state");
            const auto& expected = transaction.at("previous");
            const auto& candidate = receipt.at("inputs");
            const auto current = translation_sources(elf, executable, source, tools, false);
            require(receipt.at("schema") == "ps2-native-known-ir-reconstruction-v1" &&
                receipt.at("known_entries") == expected.at("known_entries") &&
                candidate.at("ir_hashes") == expected.at("ir_hashes") &&
                candidate.at("map_sha256") == expected.at("map_sha256") &&
                verify_shared_source(elf, (staged ? staged_ir : ir) / "ee_functions.json", current) == candidate,
                "reconstructed IR does not match prior inventory");
            const auto old = backed_up ? backup : ir;
            require(snapshot(old) == transaction.at("previous_files") &&
                original_identity(old) == expected &&
                digest_regular_file(journal).sha256 == hash,
                "previous IR changed during promotion");
            verify_boot();
            if (!backed_up)
            {
                require(staged && present(ir), "previous IR missing before backup");
                std::filesystem::rename(ir, backup);
            }
            if (staged)
            {
                require(!present(ir), "canonical IR appeared during promotion");
                std::filesystem::rename(staged_ir, ir);
            }
            require(snapshot(backup) == transaction.at("previous_files") &&
                verify_shared_source(elf, metadata, current) == candidate &&
                digest_regular_file(journal).sha256 == hash,
                "promoted IR or backup differs");
            require(std::filesystem::remove(journal), "cannot retire IR promotion marker");
            auto completed = receipt;
            completed["staging"] = utf8(stage);
            completed["previous_ir"] = utf8(backup);
            completed["promotion_sha256"] = hash;
            return completed;
        };
        t_json reconstruction = nullptr;
        t_json verified_preparation = nullptr;
        // A combined Full replay will perform a fresh complete admission
        // under both runtime locks. Do not authenticate the same warm
        // generation in preparation merely to discard that result.
        const bool has_warm_pointer = ir_hit && !rebuild_native &&
            present(layout.ee / "native-sdk" / ("profile-" + std::to_string(profile)) / "native-active.json");
        const bool deferred_replay = has_warm_pointer && defer_warm_replay;
        const bool deferred_ir = has_warm_pointer &&
            (deferred_replay || incremental_validation_requested());
        bool verified = false;
        if (pending_promotion)
        {
            require(!present(layout.ee / ".native-ir-pending") &&
                !present(layout.ee / ".native-append"), "conflicting interrupted IR transaction");
            progress("Resuming authenticated IR recovery promotion");
            reconstruction = resume_promotion();
            verified = true;
        }
        else if (ir_hit)
        {
            progress(deferred_replay ? "Deferring warm authentication to runtime admission" :
                "Authenticating existing guest IR");
            check_directory(ir);
            try
            {
                if (!deferred_ir)
                {
                    verified_preparation = verify_shared_source(elf, metadata, inputs);
                }
                verified = true;
            }
            catch (const std::exception&)
            {
                if (!recover_native)
                {
                    throw;
                }
                // Recovery below must authenticate the prior map separately.
                // No change is made to the existing directory on this path.
            }
        }
        if (!verified && recover_native)
        {
            require(!present(layout.ee / ".native-ir-pending") &&
                !present(layout.ee / ".native-append"), "interrupted IR preparation or append requires inspection");
            progress("Selecting ordered known-function manifest");
            const auto prior = ir_hit ? original_identity(ir) : t_json(nullptr);
            const auto previous_files = ir_hit ? snapshot(ir) : t_json(nullptr);
            const auto known = select_known_ir_manifest(elf, executable, source, tools,
                layout.ee / "translation-cache.json", layout.history, ir_hit ? &prior : nullptr);
            // Keep the reconstruction at the same depth as canonical ee/ir.
            // This permits a single exclusive directory rename without
            // changing its authenticated relative ELF path.
            std::filesystem::path stage;
            for (unsigned i = 1; i <= 4096u; ++i)
            {
                const auto path = layout.generated / (".native-reconstruction-" + std::to_string(i));
                if (!present(path))
                {
                    stage = path;
                    break;
                }
            }
            require(!stage.empty(), "reconstruction staging limit reached");
            const auto staged_ir = stage / "ir";
            require(elf.lexically_relative(staged_ir) == elf.lexically_relative(ir),
                "reconstruction cannot relocate relative ELF identity");
            progress("Reconstructing known guest IR");
            reconstruction = reconstruct_known_ir(elf, executable, source, tools,
                known.path, known.sha256, stage, timeout_ms);
            const auto current = translation_sources(elf, executable, source, tools, false);
            require(verify_shared_source(elf, staged_ir / "ee_functions.json", current) ==
                reconstruction.at("inputs") && digest_regular_file(known.path).sha256 == known.sha256,
                "reconstruction evidence changed");
            verify_boot();
            require(!present(layout.ee / "shared-ir.json"), "shared IR alias appeared during reconstruction");
            if (ir_hit)
            {
                require(original_identity(ir) == prior && snapshot(ir) == previous_files &&
                    reconstruction.at("inputs").at("map_sha256") == prior.at("map_sha256"),
                    "reconstruction changed prior map or original directory");
                const t_json transaction{{"schema", "ps2-native-ir-promotion-v1"},
                    {"elf_sha256", layout.identity.sha256}, {"stage", utf8(stage.filename())},
                    {"receipt_sha256", digest_regular_file(stage / "reconstruction.json").sha256},
                    {"previous", prior}, {"previous_files", previous_files}};
                const auto record = stage / "promotion.json";
                std::ofstream output(record, std::ios::binary);
                output << transaction.dump(2) << '\n';
                output.close();
                require(static_cast<bool>(output), "IR promotion journal write failed");
                // Publish the complete journal before either directory rename.
                // Resume accepts only the original, backed-up, or promoted state.
                std::filesystem::create_hard_link(record, journal);
                reconstruction = resume_promotion();
            }
            else
            {
                require(!present(ir), "canonical IR appeared during reconstruction");
                std::filesystem::rename(staged_ir, ir);
                require(verify_shared_source(elf, metadata, current) == reconstruction.at("inputs"),
                    "published reconstructed IR differs");
            }
            reconstruction["manifest"] = utf8(known.path);
            reconstruction["staging"] = utf8(stage);
        }
        else if (!verified)
        {
            progress("Recompiling guest IR");
            const auto pending = layout.ee / ".native-ir-pending";
            require(!present(pending) && std::filesystem::create_directory(pending),
                "initial IR staging exists; inspect interrupted preparation");
            try
            {
                check_directory(pending);
                s_process_request request;
                request.executable = executable;
                request.working_directory = root;
                request.log = pending / "recompiler.log";
                request.arguments = {utf8(elf), utf8(pending)};
                request.timeout_ms = timeout_ms;
                request.relay_output = stream_output;
                const auto result = supervise_process(request);
                require(!result.timed_out && result.exit_code == 0, "initial EE recompilation failed");
                verify_boot();
                const auto current = translation_sources(elf, executable, source, tools, false);
                require(current.host.current == inputs.host.current &&
                    current.guest.current == inputs.guest.current, "initial lowering inputs changed");
                const auto certified = certify_initial_shared_source(elf, pending / "ee_functions.json", inputs);
                require(!present(ir) && !present(layout.ee / "shared-ir.json"),
                    "initial IR destination appeared");
                std::filesystem::rename(pending, ir);
                require(verify_shared_source(elf, metadata, inputs) == certified,
                    "published initial IR identity differs");
            }
            catch (...)
            {
                // Preserve private failure evidence for diagnosis. Never
                // remove or overwrite canonical IR, even after interruption.
                throw;
            }
        }
        verify_boot();
        const auto native_root = layout.ee / "native-sdk";
        ensure_directory(native_root);
        const auto cache = native_root / ("profile-" + std::to_string(profile));
        ensure_directory(cache);
        const c_file_lock pointer_lock(cache / ".native-active.lock");
        const auto active = cache / "native-active.json";
        const bool generation_hit = present(active);
        require(!reuse_only || generation_hit, "reuse-only native generation disappeared");
        require(!deferred_ir || generation_hit, "incremental preparation generation disappeared");
        t_json selection;
        t_json authenticated_inputs;
        t_json recovery = nullptr;
        if (deferred_replay)
        {
            // No selection is issued here. Runtime must authenticate the
            // complete generation and archive its verified source inventory.
            require(generation_hit, "deferred native generation disappeared");
        }
        else if (generation_hit && !rebuild_native)
        {
            progress("Authenticating native generation");
            selection = select_native_generation_locked(elf, metadata, executable, source, tools,
                compiler, emitter, cache, profile, {}, stream_output, &authenticated_inputs,
                verified_preparation.is_null() ? nullptr : &verified_preparation, true);
        }
        else
        {
            std::filesystem::path candidate;
            for (unsigned i = 1; i <= 4096u; ++i)
            {
                const auto path = cache / ("generation-" + std::to_string(i));
                if (!present(path))
                {
                    candidate = path;
                    break;
                }
            }
            require(!candidate.empty(), "native generation directory limit reached");
            // Recovery never interprets a stale pointer as executable
            // authority. Keep its exact bytes and rebuild solely from the
            // already authenticated canonical guest IR.
            const auto previous = rebuild_native && generation_hit ?
                std::optional<std::string>(digest_regular_file(active).sha256) : std::nullopt;
            const auto before_ir = rebuild_native ?
                verify_shared_source(elf, metadata, inputs) : t_json(nullptr);
            progress(rebuild_native ? "Rebuilding native generation from verified IR" :
                "Compiling and linking native generation");
            (void)prepare_native_generation(elf, metadata, executable, source, tools, compiler,
                emitter, candidate, profile, workers);
            verify_boot();
            if (rebuild_native)
            {
                require(verify_shared_source(elf, metadata, inputs) == before_ir &&
                    present(active) == generation_hit &&
                    (!previous || digest_regular_file(active).sha256 == *previous),
                    "recovery inputs changed before activation");
                if (previous)
                {
                    const auto backup = candidate / "previous-native-active.json";
                    require(std::filesystem::copy_file(active, backup) &&
                        digest_regular_file(backup).sha256 == *previous &&
                        digest_regular_file(active).sha256 == *previous,
                        "previous active pointer backup differs");
                }
                recovery = t_json{{"schema", force_relink ? "ps2-native-sdk-relink-v1" :
                    "ps2-native-sdk-recovery-v1"},
                    {"generation", utf8(candidate.filename())},
                    {"previous_pointer_sha256", previous ? t_json(*previous) : t_json(nullptr)},
                    {"previous_pointer_backup", previous ? t_json("previous-native-active.json") : t_json(nullptr)},
                    {"metadata_sha256", before_ir.at("metadata_sha256")},
                    {"guest_ir_rebuilt", !reconstruction.is_null()}, {"reconstruction", reconstruction},
                    {"generation_sha256", digest_regular_file(candidate / "generation.json").sha256}};
                std::ofstream receipt(candidate / "recovery.json", std::ios::binary);
                receipt << recovery.dump(2) << '\n';
                receipt.close();
                require(static_cast<bool>(receipt), "recovery evidence write failed");
            }
            selection = select_native_generation_locked(elf, metadata, executable, source, tools,
                compiler, emitter, cache, profile, s_previous_batch{candidate.filename(),
                    digest_regular_file(candidate / "generation.json").sha256}, stream_output);
        }
        verify_boot();
        preflight(layout.generated);
        preflight(layout.runtime);
        // Warm preparation still owns both locks and has just finished the
        // closing full source scan. Archiving only reads metadata and writes
        // the content-addressed receipt, never modifies the verified IR.
        const auto known_manifest = deferred_replay ? t_json(nullptr) :
            archive_native_inventory(layout, metadata, authenticated_inputs.is_null() ?
                verify_shared_source(elf, metadata, translation_sources(elf, executable, source, tools, false)) :
                authenticated_inputs);
        auto prepared = t_json{{"schema", "ps2-native-disc-preparation-v1"}, {"elf", utf8(elf)},
            {"elf_identity", expected_identity}, {"game", layout.identity.key},
            {"metadata", utf8(metadata)}, {"cache", utf8(cache)}, {"ir_hit", ir_hit && reconstruction.is_null()},
            {"generation_hit", generation_hit && !rebuild_native}, {"selection", selection},
            {"recovery", recovery}, {"known_manifest", known_manifest}, {"runtime_launch_allowed", false}};
        if (deferred_replay)
        {
            // Bind the pointer across the unlocked handoff, but never use
            // this digest or pending JSON as authentication authority.
            prepared["deferred_pointer_sha256"] = digest_regular_file(active).sha256;
            progress("Warm generation pending runtime admission");
        }
        else
        {
            progress("Native library ready");
        }
        return prepared;
    }

    struct s_replacement_prefix
    {
        s_live_prefix ir;
        std::filesystem::path directory;
        t_json receipt;
        std::string receipt_sha256;
    };

    static t_json link_staged_miss_locked(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile, const std::filesystem::path& staged,
        std::string_view stage_sha256, const std::filesystem::path& output, unsigned workers,
        const s_replacement_prefix* previous = nullptr, bool stream_output = false)
    {
        const auto started = std::chrono::steady_clock::now();
        const auto progress = [&](const char* phase)
        {
            if (stream_output)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started).count();
                std::cout << "Native backend: AOT miss replacement: " << phase
                    << " (elapsed " << elapsed << " ms)" << std::endl;
            }
        };
        progress("validating active generation");
        require(workers >= 1 && workers <= 64, "invalid replacement worker count");
        const auto cache = std::filesystem::absolute(directory).lexically_normal();
        require(std::filesystem::is_directory(cache) && std::filesystem::canonical(cache) == cache,
            "native generation cache must be an ordinary existing directory");
        const auto selection = select_native_generation_locked(elf, metadata, recompiler,
            source, tools, compiler, emitter, cache, profile, {});
        const auto& pointer = selection.at("pointer");
        const auto generation = cache / from_utf8(json_text(pointer.at("generation")));
        const auto initial = read_manifest(generation / "generation.json");
        const auto base = previous == nullptr ? generation : previous->directory;
        auto prior = initial;
        const auto verify_previous = [&]()
        {
            if (previous != nullptr)
            {
                require(digest_regular_file(base / "replacement.json").sha256 == previous->receipt_sha256 &&
                    read_manifest(base / "replacement.json") == previous->receipt &&
                    previous->receipt.at("base_generation_sha256") == pointer.at("generation_sha256") &&
                    previous->receipt.at("ir_hashes") == previous->ir.inputs.at("ir_hashes") &&
                    previous->receipt.at("merged_metadata_sha256") == previous->ir.inputs.at("metadata_sha256"),
                    "previous replacement identity differs");
                (void)verify_live_prefix(previous->ir, initial.at("inputs"));
                verify_digest(base / from_utf8(json_text(previous->receipt.at("library"))),
                    previous->receipt.at("library_sha256"), previous->receipt.at("library_size"));
                require(previous->receipt.at("batch_sha256") == digest_regular_file(base / "batch/native-batch.json").sha256 &&
                    previous->receipt.at("link_sha256") == digest_regular_file(base / "link/native-link.json").sha256,
                    "previous replacement subreceipt differs");
            }
        };
        verify_previous();
        if (previous != nullptr)
        {
            prior["inputs"] = previous->ir.inputs;
            prior["batch_sha256"] = previous->receipt.at("batch_sha256");
            prior["link_sha256"] = previous->receipt.at("link_sha256");
        }
        progress("validating staged miss and appended metadata");
        const auto stage = std::filesystem::absolute(staged).lexically_normal();
        const auto marker = stage / "staged-miss.json";
        require(valid_sha256(stage_sha256) &&
            digest_regular_file(marker).sha256 == stage_sha256, "staged miss receipt digest differs");
        const auto miss = read_manifest(marker);
        require(miss.at("schema") == "ps2-native-staged-miss-v1" &&
            json_boolean(miss.at("complete")) && !json_boolean(miss.at("runtime_launch_allowed")) &&
            miss.at("base") == prior.at("inputs"), "staged miss base differs");
        const auto merged_path = stage / "merged-metadata.json";
        const auto merged_hash = digest_regular_file(merged_path).sha256;
        require(miss.at("merged_metadata_sha256") == merged_hash, "merged metadata digest differs");
        const auto merged = read_manifest(merged_path);
        const auto canonical = canonical_json(merged);
        c_sha256 map_hash;
        map_hash.update(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(canonical.data()), canonical.size()));
        require(miss.at("merged_map_sha256") == map_hash.finish(), "merged map digest differs");
        const auto original = read_manifest(previous == nullptr ? metadata : previous->ir.metadata);
        const auto& old_functions = json_array(original.at("functions"));
        const auto& new_functions = json_array(merged.at("functions"));
        const auto added = new_functions.size() >= old_functions.size() ?
            new_functions.size() - old_functions.size() : 0;
        require(added > 0 && added <= 128 &&
            json_unsigned(merged.at("function_count")) == new_functions.size() &&
            miss.at("function_count") == merged.at("function_count") &&
            std::equal(old_functions.begin(), old_functions.end(), new_functions.begin()),
            "staged miss is not an append-only map");
        auto prefix = merged;
        prefix["functions"] = original.at("functions");
        prefix["function_count"] = original.at("function_count");
        require(prefix == original, "staged miss changed baseline metadata");
        const auto modules = miss.contains("new_modules") ? miss.at("new_modules") :
            t_json::array({t_json{{"pc", miss.at("pc")}, {"module", miss.at("new_module")},
                {"sha256", miss.at("new_module_sha256")}, {"size", miss.at("new_module_size")}}});
        require(json_array(modules).size() == added &&
            modules.front().at("pc") == miss.at("pc") &&
            modules.front().at("module") == miss.at("new_module") &&
            modules.front().at("sha256") == miss.at("new_module_sha256") &&
            modules.front().at("size") == miss.at("new_module_size"), "staged batch anchor differs");
        auto hashes = prior.at("inputs").at("ir_hashes");
        t_ir_paths appended;
        std::set<std::uint32_t> entries;
        // Accept only the ordered, guest-anchored table candidate sequence
        // for a multi-entry receipt, not arbitrary new module names.
        std::vector<std::uint32_t> candidates;
        if (added > 1)
        {
            const auto anchor = static_cast<std::uint32_t>(json_unsigned(miss.at("pc")));
            const auto image = read_elf_bytes(elf);
            const c_sibling_tables tables(image);
            candidates = tables.guarded(anchor, 128);
            if (candidates.empty())
            {
                candidates = tables.pointers(anchor, 128);
            }
        }
        auto candidate = candidates.begin();
        for (std::size_t i = 0; i < added; ++i)
        {
            const auto& row = modules.at(i);
            const auto& fn = new_functions.at(old_functions.size() + i);
            const auto pc = static_cast<std::uint32_t>(json_unsigned(row.at("pc")));
            const auto& filename = json_text(fn.at("ir_path"));
            const auto name = from_utf8(filename);
            require(pc != 0 && (pc & 3u) == 0 && entries.insert(pc).second &&
                row.at("pc") == pc && [&]()
                {
                    const auto& raw = json_text(fn.at("vaddr"));
                    std::string_view value(raw);
                    if (!value.starts_with("0x") && !value.starts_with("0X"))
                    {
                        return false;
                    }
                    value.remove_prefix(2);
                    std::uint32_t entry{};
                    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), entry, 16);
                    return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && entry == pc;
                }() &&
                name == name.filename() && name.extension() == ".ll" &&
                row.at("module") == "lift/" + filename && !hashes.contains(filename),
                "invalid appended module or entry");
            if (i != 0)
            {
                candidate = std::find(candidate, candidates.end(), pc);
                require(candidate != candidates.end(), "staged sibling lacks table provenance");
                ++candidate;
            }
            const auto module = stage / "lift" / name;
            verify_digest(module, row.at("sha256"), row.at("size"));
            hashes[filename] = row.at("sha256");
            require(appended.emplace(filename, module).second, "duplicate appended module");
        }
        require(hashes == miss.at("ir_hashes"), "staged inventory differs");
        const auto ir = std::filesystem::absolute(metadata).lexically_normal().parent_path();
        progress("verifying complete IR inventory");
        t_ir_paths paths;
        t_json manifest = t_json::array();
        for (const auto& fn : new_functions)
        {
            const auto& key = json_text(fn.at("ir_path"));
            const auto leaf = from_utf8(key);
            require(leaf == leaf.filename() && leaf.extension() == ".ll", "invalid IR basename");
            const auto found = appended.find(key);
            const auto path = found != appended.end() ? found->second :
                previous == nullptr ? ir / leaf : previous->ir.paths.at(key);
            require(paths.emplace(key, path).second &&
                hashes.at(key) == digest_regular_file(path).sha256, "staged IR inventory differs");
            manifest.push_back(utf8(path));
        }
        const auto dest = std::filesystem::absolute(output).lexically_normal();
        require(std::filesystem::is_directory(dest.parent_path()) &&
            std::filesystem::canonical(dest.parent_path()) == dest.parent_path() &&
            !std::filesystem::exists(dest) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(dest)),
            "replacement output must be fresh");
        require(std::filesystem::create_directory(dest), "replacement output appeared");
        try
        {
            const auto inputs = dest / "inputs.json";
            std::ofstream stream(inputs, std::ios::binary);
            stream << manifest.dump(2) << '\n';
            stream.close();
            require(static_cast<bool>(stream), "replacement input list write failed");
            progress("reusing baseline objects and compiling appended modules");
            const auto batch_dir = dest / "batch";
            const auto batch = emit_native_batch(inputs, batch_dir, emitter, profile, workers,
                s_previous_batch{base / "batch", json_text(prior.at("batch_sha256"))});
            const auto batch_hash = digest_regular_file(batch_dir / "native-batch.json").sha256;
            require(json_unsigned(batch.at("reused_objects")) == old_functions.size(),
                "replacement did not reuse the complete baseline guest inventory");
            const auto link_dir = dest / "link";
            progress("linking replacement library");
            const auto linked = execute_data_link(merged_path, batch_dir, batch_hash, source, compiler,
                link_dir, s_previous_batch{base / "link", json_text(prior.at("link_sha256"))}, paths);
            const auto link_hash = digest_regular_file(link_dir / "native-link.json").sha256;
            require(linked.at("metadata_sha256") == merged_hash &&
                linked.at("batch_sha256") == batch_hash && linked.at("target") == prior.at("target"),
                "replacement link identity differs");
            const auto library_name = json_text(linked.at("library"));
            const auto library = link_dir / from_utf8(library_name);
            verify_digest(library, linked.at("library_sha256"), linked.at("library_size"));
            progress("revalidating replacement and original generation");
            require(select_native_generation_locked(elf, metadata, recompiler, source, tools,
                compiler, emitter, cache, profile, {}) == selection &&
                digest_regular_file(marker).sha256 == stage_sha256 &&
                digest_regular_file(merged_path).sha256 == merged_hash &&
                digest_regular_file(batch_dir / "native-batch.json").sha256 == batch_hash &&
                digest_regular_file(link_dir / "native-link.json").sha256 == link_hash,
                "replacement inputs changed");
            verify_previous();
            for (const auto& row : modules)
            {
                verify_digest(stage / from_utf8(json_text(row.at("module"))),
                    row.at("sha256"), row.at("size"));
            }
            const t_json receipt{{"schema", "ps2-native-staged-replacement-v1"}, {"complete", true},
                {"base_generation_sha256", pointer.at("generation_sha256")},
                {"previous_replacement_sha256", previous == nullptr ? t_json(nullptr) : t_json(previous->receipt_sha256)},
                {"merged_map_sha256", miss.at("merged_map_sha256")},
                {"staged_miss_sha256", stage_sha256}, {"pc", miss.at("pc")},
                {"appended_entries", added},
                {"merged_metadata_sha256", merged_hash}, {"ir_hashes", hashes},
                {"batch_sha256", batch_hash}, {"link_sha256", link_hash},
                {"library", "link/" + library_name}, {"library_sha256", linked.at("library_sha256")},
                {"library_size", linked.at("library_size")}, {"reused_guest_objects", batch.at("reused_objects")},
                {"reused_runtime_objects", linked.at("reused_runtime_objects")},
                {"runtime_launch_allowed", false}};
            const auto temporary = dest / "replacement.json.tmp";
            std::ofstream result(temporary, std::ios::binary);
            result << receipt.dump(2) << '\n';
            result.close();
            require(static_cast<bool>(result), "replacement receipt write failed");
            std::filesystem::rename(temporary, dest / "replacement.json");
            progress("replacement ready");
            return receipt;
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(dest, ignored);
            throw;
        }
    }

    namespace
    {
        struct s_code_word
        {
            std::uint32_t original{}, projected{};
            unsigned timing{};
            std::uint32_t mask{};
        };

        struct s_guarded_table
        {
            std::uint32_t owner{}, guard{}, fallback{}, table{};
            std::vector<std::uint32_t> sequence, slots;
            std::set<std::uint32_t> roots;

            bool operator==(const s_guarded_table&) const = default;
        };

        struct s_structural_rewrite
        {
            std::uint32_t owner{}, helper{}, hook_owner{}, hook_pc{};
            std::map<std::uint32_t, std::set<std::uint32_t>> roots;
            std::set<std::uint32_t> original_blocks, borrowed, padding, words;
        };

        struct s_code_patch
        {
            t_json receipt;
            std::vector<std::uint8_t> image;
            std::set<std::uint32_t> changed;
            std::set<std::uint32_t> boot_changed;
            bool immediate_alu_only{};
            bool allow_injected{};
            std::map<std::uint32_t, s_code_word> rows;
            std::set<std::uint32_t> file_data;
            std::set<std::uint32_t> missing_original;
            std::vector<s_guarded_table> tables;
            std::optional<s_structural_rewrite> structure;
        };

        std::string hash_bytes(std::span<const std::uint8_t> bytes)
        {
            c_sha256 hash;
            hash.update(bytes);
            return hash.finish();
        }

        std::string hex_word(std::uint32_t value)
        {
            constexpr char digits[] = "0123456789abcdef";
            std::string result;
            for (int shift = 28; shift >= 0; shift -= 4)
            {
                result.push_back(digits[(value >> shift) & 15u]);
            }
            return result;
        }

        std::uint32_t patch_pc(const t_json& item)
        {
            std::uint64_t value{};
            if (item.is_string())
            {
                auto text = std::string_view(json_text(item));
                int base = 10;
                if (text.starts_with("0x") || text.starts_with("0X"))
                {
                    text.remove_prefix(2);
                    base = 16;
                }
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, base);
                require(!text.empty() && parsed.ec == std::errc{} &&
                    parsed.ptr == text.data() + text.size(), "invalid patch owner PC");
            }
            else
            {
                value = json_unsigned(item);
            }
            require(value <= 0xfffffffcu && (value & 3u) == 0, "invalid patch owner PC");
            return static_cast<std::uint32_t>(value);
        }

        using t_pc_owners = std::map<std::uint32_t, std::set<std::uint32_t>>;

        struct s_patch_inventory
        {
            t_pc_owners words, blocks;
        };

        s_patch_inventory patch_inventory(const t_json& metadata)
        {
            s_patch_inventory result;
            std::set<std::uint32_t> entries;
            const auto& functions = json_array(metadata.at("functions"));
            require(json_unsigned(metadata.at("function_count")) == functions.size(),
                "incomplete original patch inventory");
            for (const auto& fn : functions)
            {
                const auto entry = patch_pc(fn.at("vaddr"));
                require(entry != 0u && entries.insert(entry).second, "duplicate original entry");
                std::set<std::uint32_t> words, blocks;
                for (const auto& value : json_array(fn.at("owned_instruction_pcs")))
                {
                    require(words.insert(patch_pc(value)).second, "duplicate original instruction");
                }
                for (const auto& value : json_array(fn.at("block_pcs")))
                {
                    const auto pc = patch_pc(value);
                    require(words.contains(pc) && blocks.insert(pc).second, "invalid original block");
                    result.blocks[pc].insert(entry);
                }
                require(blocks.contains(entry) && words.size() == json_unsigned(fn.at("insn_count")),
                    "incomplete original owner");
                for (const auto pc : words)
                {
                    result.words[pc].insert(entry);
                }
            }
            return result;
        }

        // Unlike an arbitrary pointer scan, this reads only unambiguously
        // mapped file-backed words, optionally requiring executable PT_LOAD.
        std::optional<std::uint32_t> mapped_word(std::span<const std::uint8_t> image,
            const s_elf_mapping& mapping, std::int64_t pc, bool executable)
        {
            std::optional<std::uint32_t> result;
            if (pc >= 0 && pc <= 0xfffffffcu && (pc & 3) == 0)
            {
                const s_load_segment* found = nullptr;
                for (const auto& segment : mapping.segments)
                {
                    const auto end = static_cast<std::int64_t>(segment.address) + segment.memsz;
                    if (pc < end && pc + 4 > segment.address)
                    {
                        if (found)
                        {
                            return std::nullopt;
                        }
                        found = &segment;
                    }
                }
                if (found && pc >= found->address &&
                    pc + 4 <= static_cast<std::int64_t>(found->address) + found->filesz &&
                    (!executable || (found->flags & 1u) != 0))
                {
                    const auto offset = static_cast<std::size_t>(found->offset + pc - found->address);
                    require(offset <= image.size() && image.size() - offset >= 4u, "table word outside ELF");
                    result = static_cast<std::uint32_t>(image[offset]) |
                        (static_cast<std::uint32_t>(image[offset + 1]) << 8) |
                        (static_cast<std::uint32_t>(image[offset + 2]) << 16) |
                        (static_cast<std::uint32_t>(image[offset + 3]) << 24);
                }
            }
            return result;
        }

        std::int64_t signed_low(std::uint32_t word)
        {
            return static_cast<std::int64_t>(word & 0xffffu) - ((word & 0x8000u) ? 0x10000 : 0);
        }

        std::vector<s_guarded_table> guarded_tables(std::span<const std::uint8_t> image,
            const s_patch_inventory& inventory, const std::set<std::uint32_t>& missing)
        {
            const auto mapping = load_segments(image);
            std::vector<s_guarded_table> result;
            std::set<std::uint32_t> all_roots;
            for (const auto& [pc, owners] : inventory.words)
            {
                if (owners.size() != 1 || pc > 0xffffffd8u)
                {
                    continue;
                }
                const auto first = mapped_word(image, mapping, pc, true);
                if (!first || (*first >> 26) != 11u)
                {
                    continue;
                }
                const auto owner = *owners.begin();
                const auto contains_block = [&](std::uint32_t address)
                {
                    const auto found = inventory.blocks.find(address);
                    return found != inventory.blocks.end() && found->second.contains(owner);
                };
                if (!contains_block(pc + 12u))
                {
                    continue;
                }
                std::vector<std::uint32_t> w;
                for (std::uint32_t i = 0; i < 10u; ++i)
                {
                    const auto address = pc + i * 4u;
                    const auto found = inventory.words.find(address);
                    const auto word = mapped_word(image, mapping, address, true);
                    if (found == inventory.words.end() || found->second != owners || !word)
                    {
                        break;
                    }
                    w.push_back(*word);
                }
                if (w.size() != 10u)
                {
                    continue;
                }
                const auto index = (w[0] >> 21) & 31u;
                const auto pred = (w[0] >> 16) & 31u;
                const auto count = w[0] & 0xffffu;
                const auto base = (w[3] >> 16) & 31u;
                if (count == 0 || count > 256u || index == 0 || pred == 0 || base == 0 ||
                    index == pred || index == base || (w[1] >> 16) != ((4u << 10) | (pred << 5)) ||
                    (w[3] >> 21) != (15u << 5) ||
                    w[4] != ((index << 16) | (index << 11) | (2u << 6)) ||
                    (w[5] >> 16) != ((9u << 10) | (base << 5) | base) ||
                    (w[6] != ((base << 21) | (index << 16) | (index << 11) | 0x21u) &&
                     w[6] != ((index << 21) | (base << 16) | (index << 11) | 0x21u)) ||
                    w[7] != ((35u << 26) | (index << 21) | (index << 16)) ||
                    w[8] != ((index << 21) | 8u) || w[9] != 0)
                {
                    continue;
                }
                if (w[2] != 0)
                {
                    const auto rd = (w[2] >> 11) & 31u;
                    const auto op = w[2] & 63u;
                    if ((w[2] >> 26) != 0 || (w[2] & 0x7c0u) != 0 ||
                        (op != 0x21u && op != 0x25u && op != 0x2du) ||
                        rd == 0 || rd == index || rd == pred || rd == base ||
                        (((w[2] >> 21) & 31u) != 0 && ((w[2] >> 16) & 31u) != 0))
                    {
                        continue;
                    }
                }
                const auto fallback = static_cast<std::int64_t>(pc) + 8 + 4 * signed_low(w[1]);
                const auto table = (static_cast<std::int64_t>(w[3] & 0xffffu) << 16) + signed_low(w[5]);
                if (!mapped_word(image, mapping, fallback, true) ||
                    !contains_block(static_cast<std::uint32_t>(fallback)) || table < 0 ||
                    table + 4 * static_cast<std::int64_t>(count) > 0x100000000ll || (table & 3) != 0)
                {
                    continue;
                }
                s_guarded_table candidate{owner, pc, static_cast<std::uint32_t>(fallback),
                    static_cast<std::uint32_t>(table), w, {}, {}};
                for (std::uint32_t i = 0; i < count; ++i)
                {
                    const auto slot = static_cast<std::uint32_t>(table + 4 * static_cast<std::int64_t>(i));
                    const auto target = mapped_word(image, mapping, slot, false);
                    if (inventory.words.contains(slot) || !target ||
                        !mapped_word(image, mapping, *target, true))
                    {
                        break;
                    }
                    candidate.slots.push_back(*target);
                    if (!inventory.blocks.contains(*target))
                    {
                        candidate.roots.insert(*target);
                    }
                }
                if (candidate.slots.size() != count || candidate.roots.empty())
                {
                    continue;
                }
                bool nearby = false;
                for (const auto target : candidate.roots)
                {
                    for (const auto word : missing)
                    {
                        nearby = nearby || (word >= target && word - target <= 0x1000u);
                    }
                }
                if (nearby)
                {
                    require(candidate.roots.size() <= 32u, "jump-table target budget exceeded");
                    all_roots.insert(candidate.roots.begin(), candidate.roots.end());
                    result.push_back(std::move(candidate));
                    require(result.size() <= 16u && all_roots.size() <= 128u,
                        "jump-table probe budget exceeded");
                }
            }
            return result;
        }

        bool immediate_alu_replacement(std::uint32_t original, std::uint32_t projected)
        {
            // Non-trapping, non-control-flow immediate ALU operations:
            // ADDIU, SLTI, SLTIU, ANDI, ORI, XORI and LUI.
            // LUI's unused source field must be zero.
            const auto supported = [](std::uint32_t word)
            {
                const auto opcode = word >> 26;
                return opcode >= 9u && opcode <= 15u &&
                    (opcode != 15u || ((word >> 21) & 31u) == 0u);
            };
            constexpr std::uint32_t register_mask = 0x03ff0000u;
            return supported(original) && supported(projected) &&
                (original & register_mask) == (projected & register_mask);
        }

        // Restart-only, full-word boot substitutions needed by the
        // documented progressive video setup. No control transfers, new
        // dispatch roots, changes to store displacement or injected code.
        constexpr bool boot_straight_replacement(std::uint32_t original, std::uint32_t projected)
        {
            const auto immediate = [](std::uint32_t word)
            {
                const auto opcode = word >> 26;
                return opcode >= 9u && opcode <= 15u &&
                    (opcode != 15u || ((word >> 21) & 31u) == 0u);
            };
            return ((original >> 26) == 43u && (projected >> 26) == 43u &&
                    (original & 0xffffu) == (projected & 0xffffu)) ||
                (original == 0 && immediate(projected)) ||
                (projected == 0 && immediate(original));
        }

        static_assert(boot_straight_replacement(0xac6030f0u, 0xac6230f0u));
        static_assert(boot_straight_replacement(0xac403148u, 0xac603148u));
        static_assert(boot_straight_replacement(0, 0x24040002u));
        static_assert(boot_straight_replacement(0x24150280u, 0));
        static_assert(!boot_straight_replacement(0xac6030f0u, 0xac6230f4u));
        static_assert(!boot_straight_replacement(0x0c040010u, 0));
        static_assert(!boot_straight_replacement(0, 0x10000001u));
        static_assert(!boot_straight_replacement(0, 0x3c220009u));

        bool sparse_straight_replacement(const s_code_word& row)
        {
            return immediate_alu_replacement(row.original, row.projected) ||
                (row.timing == 0 && row.mask == 0xffffffffu &&
                 boot_straight_replacement(row.original, row.projected));
        }

        std::map<std::uint32_t, std::uint32_t> known_file_data_words(
            const t_json& manifest, const std::string& elf_sha256)
        {
            require(manifest.at("schema") == "ps2-file-data-words-v1", "invalid file-backed data manifest");
            const auto& images = json_object(manifest.at("images"));
            std::map<std::uint32_t, std::uint32_t> result;
            if (images.contains(elf_sha256))
            {
                for (const auto& [address, value] : json_object(images.at(elf_sha256).at("original_words")))
                {
                    const auto pc = patch_pc(t_json(address));
                    const auto& text = json_text(value);
                    std::uint32_t word{};
                    require(text.size() == 10 && (text.starts_with("0x") || text.starts_with("0X")),
                        "invalid file-backed data manifest value");
                    const auto parsed = std::from_chars(text.data() + 2, text.data() + text.size(), word, 16);
                    require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() &&
                        pc > 0 && pc < ee_ram_size && result.emplace(pc, word).second,
                        "invalid file-backed data manifest word");
                }
            }
            return result;
        }

        std::set<std::uint32_t> pc_range(std::uint32_t begin, std::uint32_t end)
        {
            std::set<std::uint32_t> result;
            for (auto pc = begin; pc < end; pc += 4u)
            {
                result.insert(pc);
            }
            return result;
        }

        std::vector<std::uint8_t> structural_region(std::span<const std::uint8_t> image,
            std::uint32_t start, std::uint32_t end)
        {
            const auto mapping = load_segments(image);
            const s_load_segment* found = nullptr;
            for (const auto& segment : mapping.segments)
            {
                if ((segment.flags & 1u) != 0 && segment.address <= start &&
                    static_cast<std::uint64_t>(end) <= static_cast<std::uint64_t>(segment.address) + segment.filesz)
                {
                    require(found == nullptr, "ambiguous structural rewrite region");
                    found = &segment;
                }
            }
            require(found != nullptr && start < end, "structural rewrite is not executable file storage");
            const auto offset = static_cast<std::size_t>(found->offset) + start - found->address;
            require(offset <= image.size() && end - start <= image.size() - offset,
                "structural rewrite region outside ELF");
            const auto region = image.subspan(offset, end - start);
            return {region.begin(), region.end()};
        }

        std::optional<s_structural_rewrite> certified_structure(const t_json& manifest,
            const std::string& elf_sha256, std::span<const std::uint8_t> original,
            std::span<const std::uint8_t> projected, const t_json& meta,
            const std::map<std::uint32_t, s_code_word>& rows)
        {
            require(manifest.at("schema") == "ps2-structural-rewrites-v1", "invalid structural rewrite manifest");
            const auto& images = json_object(manifest.at("images"));
            std::optional<s_structural_rewrite> result;
            if (images.contains(elf_sha256))
            {
                const auto inventory = patch_inventory(meta);
                const auto old_mapping = load_segments(original);
                const auto new_mapping = load_segments(projected);
                for (const auto& spec : json_array(images.at(elf_sha256)))
                {
                    const auto owner = patch_pc(spec.at("owner"));
                    const auto helper = patch_pc(spec.at("helper"));
                    const auto tail = patch_pc(spec.at("tail"));
                    const auto tail_end = patch_pc(spec.at("tail_end"));
                    const auto end = patch_pc(spec.at("end"));
                    const auto hook_owner = patch_pc(spec.at("hook_owner"));
                    const auto hook_pc = patch_pc(spec.at("hook_pc"));
                    require(owner > 0 && owner < helper && helper < tail && tail < tail_end &&
                        tail_end <= end && end <= ee_ram_size && end - owner <= 4096u &&
                        hook_owner != owner && hook_pc > 0, "invalid structural rewrite range");
                    auto words = pc_range(owner, end);
                    bool hit = false;
                    for (const auto pc : words)
                    {
                        hit = hit || rows.contains(pc);
                    }
                    if (!hit)
                    {
                        continue;
                    }
                    require(!result, "multiple structural rewrite candidates");
                    std::set<std::uint32_t> blocks;
                    for (const auto& item : json_array(spec.at("original_blocks")))
                    {
                        require(blocks.insert(patch_pc(item)).second, "duplicate structural block");
                    }
                    const t_json* original_owner = nullptr;
                    for (const auto& fn : json_array(meta.at("functions")))
                    {
                        if (patch_pc(fn.at("vaddr")) == owner)
                        {
                            original_owner = &fn;
                            break;
                        }
                    }
                    require(original_owner && json_unsigned(original_owner->at("unsupported_count")) == 0,
                        "structural owner missing or unsupported");
                    std::set<std::uint32_t> actual_words, actual_blocks;
                    for (const auto& pc : json_array(original_owner->at("owned_instruction_pcs")))
                    {
                        actual_words.insert(patch_pc(pc));
                    }
                    for (const auto& pc : json_array(original_owner->at("block_pcs")))
                    {
                        actual_blocks.insert(patch_pc(pc));
                    }
                    require(actual_words == words && actual_blocks == blocks &&
                        inventory.words.contains(hook_pc) &&
                        inventory.words.at(hook_pc) == std::set<std::uint32_t>{hook_owner},
                        "structural rewrite original ownership differs");
                    for (const auto pc : words)
                    {
                        require(inventory.words.at(pc) == std::set<std::uint32_t>{owner},
                            "structural rewrite shared instruction");
                    }
                    for (const auto pc : blocks)
                    {
                        require(inventory.blocks.at(pc) == std::set<std::uint32_t>{owner},
                            "structural rewrite shared dispatch");
                    }
                    require(hash_bytes(structural_region(original, owner, end)) ==
                        json_text(spec.at("original_sha256")), "structural original bytes differ");
                    const auto projected_hash = hash_bytes(structural_region(projected, owner, end));
                    const auto& variants = json_object(spec.at("variants"));
                    require(variants.contains(projected_hash), "structural projected bytes are not certified");
                    const auto& variant = variants.at(projected_hash);
                    auto checked = words;
                    checked.insert(hook_pc);
                    for (const auto pc : checked)
                    {
                        if (pc != hook_pc && !rows.contains(pc))
                        {
                            continue;
                        }
                        require(rows.contains(pc) && rows.at(pc).timing == 1 && rows.at(pc).mask == 0xffffffffu,
                            "structural rewrite requires explicit timing-1 word writes");
                        const auto& row = rows.at(pc);
                        require(mapped_word(original, old_mapping, pc, true) == row.original &&
                            mapped_word(projected, new_mapping, pc, true) == row.projected,
                            "structural rewrite projection differs");
                    }
                    const auto parse_word = [](const t_json& value)
                    {
                        const auto& raw = json_text(value);
                        std::uint32_t word{};
                        require(raw.size() == 10 && (raw.starts_with("0x") || raw.starts_with("0X")),
                            "invalid structural hook word");
                        const auto parsed = std::from_chars(raw.data() + 2, raw.data() + raw.size(), word, 16);
                        require(parsed.ec == std::errc{} && parsed.ptr == raw.data() + raw.size(),
                            "invalid structural hook word");
                        return word;
                    };
                    require(rows.at(hook_pc).original == parse_word(spec.at("hook_old_word")) &&
                        rows.at(hook_pc).projected == parse_word(variant.at("hook_word")),
                        "structural hook identity differs");
                    const bool borrow = json_boolean(variant.at("borrow_tail"));
                    auto borrowed = borrow ? pc_range(tail, tail_end) : std::set<std::uint32_t>{};
                    auto padding = pc_range(borrow ? tail_end : tail, end);
                    for (const auto pc : padding)
                    {
                        require(!inventory.blocks.contains(pc) && rows.contains(pc) && rows.at(pc).projected == 0,
                            "structural padding is not explicit non-entry storage");
                    }
                    for (const auto pc : borrowed)
                    {
                        require(!inventory.blocks.contains(pc) && rows.contains(pc),
                            "structural borrowed tail is not explicit non-entry storage");
                    }
                    result = s_structural_rewrite{owner, helper, hook_owner, hook_pc,
                        {{owner, pc_range(owner, helper)}, {helper, pc_range(helper, tail)}},
                        std::move(blocks), std::move(borrowed), std::move(padding), std::move(words)};
                }
            }
            return result;
        }

        s_code_patch prepare_code_patch(const std::filesystem::path& elf,
            const std::filesystem::path& metadata, const s_data_patch_selection& selection,
            const std::filesystem::path& tools, bool allow_boot, bool allow_injected, bool allow_pairs)
        {
            require(!selection.groups.empty() && valid_sha256(selection.sha256), "explicit executable patch required");
            const auto catalogue = inspect_catalogue(elf, selection.directory);
            require(catalogue && catalogue->patch.sha256 == selection.sha256 &&
                digest_regular_file(catalogue->path).sha256 == selection.sha256, "patch source differs");
            const auto preview = preview_selection(*catalogue, selection.groups);
            const auto data = read_elf_bytes(elf);
            const auto writes = selection.partition_mixed ?
                select_groups(partition_mixed_selection(data, catalogue->patch, preview.groups, {}).executable,
                    preview.groups) : select_groups(catalogue->patch, preview.groups);
            const auto spans = normalize_executable_writes(data, writes);
            require(!spans.empty() && spans.size() <= 4096, "invalid executable patch count");
            const auto meta_hash = digest_regular_file(metadata).sha256;
            const auto meta = read_manifest(metadata);
            std::set<std::uint32_t> owners;
            for (const auto& fn : json_array(meta.at("functions")))
            {
                const auto& pcs = json_array(fn.at("owned_instruction_pcs"));
                require(json_unsigned(fn.at("insn_count")) == pcs.size(), "incomplete instruction ownership");
                std::set<std::uint32_t> unique;
                for (const auto& pc : pcs)
                {
                    require(unique.insert(patch_pc(pc)).second, "duplicate instruction ownership");
                }
                owners.insert(unique.begin(), unique.end());
            }
            std::map<std::uint32_t, std::uint32_t> known_data;
            std::string data_manifest_hash;
            const auto data_manifest = tools.parent_path() / "common/ps2_patch_data_words.json";
            if (allow_injected)
            {
                data_manifest_hash = digest_regular_file(data_manifest).sha256;
                known_data = known_file_data_words(read_manifest(data_manifest), catalogue->identity.sha256);
                require(digest_regular_file(data_manifest).sha256 == data_manifest_hash,
                    "file-backed data manifest changed");
            }
            std::set<std::uint32_t> file_data;
            std::vector<s_patch_write> words;
            bool timed = false;
            for (const auto& span : spans)
            {
                require((span.write.timing == 1 || (allow_boot && span.write.timing == 0)) &&
                    (owners.contains(span.write.address) || ((allow_injected || allow_pairs) && span.write.timing == 1)),
                    "executable patch requires owned instructions with supported timing");
                timed = timed || span.write.timing == 0;
                words.push_back(span.write);
            }
            const auto rows = analyze_projection(data, words);
            std::string plan = timed ? "ps2-executable-vsync-v3\n" : "ps2-executable-vsync-v2\n";
            plan += std::to_string(rows.size()) + "\n";
            std::set<std::uint32_t> changed, boot_changed, missing_original;
            bool immediate_alu_only = true;
            std::map<std::uint32_t, s_code_word> patch_rows;
            for (std::size_t i = 0; i < rows.size(); ++i)
            {
                const auto& row = rows[i];
                require(row.status == "file_backed" && row.executable &&
                    spans[i].byte_mask != 0, "invalid executable patch projection");
                if (known_data.contains(row.write.address))
                {
                    require(row.write.timing == 1 && spans[i].byte_mask == 0xffffffffu &&
                        row.old_word == known_data.at(row.write.address) && !owners.contains(row.write.address),
                        "file-backed data word fails original identity, mask, timing or ownership");
                    file_data.insert(row.write.address);
                }
                require(owners.contains(row.write.address) || file_data.contains(row.write.address) ||
                    (row.write.timing == 1 && (allow_injected ||
                     (allow_pairs && row.old_word != 0 && row.old_word != row.write.value))),
                    "unowned executable word requires injection or paired certification");
                if (!owners.contains(row.write.address) && !file_data.contains(row.write.address) &&
                    row.old_word != 0 && row.old_word != row.write.value)
                {
                    missing_original.insert(row.write.address);
                }
                require(patch_rows.emplace(row.write.address, s_code_word{row.old_word,
                    row.write.value, row.write.timing, spans[i].byte_mask}).second, "duplicate patch word");
                if (row.old_word != row.write.value && !file_data.contains(row.write.address))
                {
                    changed.insert(row.write.address);
                    if (row.write.timing == 0)
                    {
                        boot_changed.insert(row.write.address);
                    }
                    immediate_alu_only = immediate_alu_only &&
                        sparse_straight_replacement(patch_rows.at(row.write.address));
                }
                plan += hex_word(row.write.address) + " " + hex_word(row.old_word) + " " +
                    hex_word(row.write.value) + " " + hex_word(spans[i].byte_mask);
                if (timed)
                {
                    plan += " " + std::to_string(row.write.timing);
                }
                plan += "\n";
            }
            require(!timed || !boot_changed.empty(), "boot selection has no changed boot words");
            require(file_data.empty() || (!timed && !changed.empty()),
                "file-backed data requires a timing-1 executable replacement selection");
            auto image = project_words(data, words);
            std::optional<s_structural_rewrite> structure;
            std::string structure_hash;
            if (allow_injected)
            {
                const auto structure_manifest = tools.parent_path() / "common/ps2_patch_structural_rewrites.json";
                structure_hash = digest_regular_file(structure_manifest).sha256;
                structure = certified_structure(read_manifest(structure_manifest), catalogue->identity.sha256,
                    data, image, meta, patch_rows);
                require(digest_regular_file(structure_manifest).sha256 == structure_hash,
                    "structural rewrite manifest changed");
                require(!structure || (!timed && missing_original.empty()),
                    "structural rewrite requires timing-1 and no paired table expansion");
            }
            std::vector<s_guarded_table> tables;
            if (!missing_original.empty())
            {
                require(allow_pairs && !timed && missing_original.size() <= 16u,
                    "missing original words require bounded timing-1 paired certification");
                const auto inventory = patch_inventory(meta);
                tables = guarded_tables(data, inventory, missing_original);
                require(!tables.empty(), "no guarded jump table covers missing original words");
            }
            require(digest_regular_file(elf).sha256 == catalogue->identity.sha256 &&
                digest_regular_file(metadata).sha256 == meta_hash &&
                digest_regular_file(catalogue->path).sha256 == selection.sha256 &&
                discover_pnach(selection.directory, catalogue->identity.crc) == catalogue->path,
                "executable patch inputs changed");
            const auto plan_hash = hash_bytes(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(plan.data()), plan.size()));
            t_json receipt{{"schema", "ps2-native-code-patch-v1"}, {"elf_sha256", catalogue->identity.sha256},
                {"metadata_sha256", meta_hash}, {"patch_sha256", selection.sha256},
                {"groups", preview.groups}, {"words", rows.size()}, {"plan", plan},
                {"plan_sha256", plan_hash}, {"projected_elf_sha256", hash_bytes(image)}};
            if (selection.partition_mixed)
            {
                receipt["partition_mixed"] = true;
            }
            if (!file_data.empty())
            {
                require(digest_regular_file(data_manifest).sha256 == data_manifest_hash,
                    "file-backed data manifest changed");
                receipt["file_data_manifest_sha256"] = data_manifest_hash;
                receipt["file_backed_data_words"] = file_data;
            }
            if (structure)
            {
                receipt["structural_manifest_sha256"] = structure_hash;
                receipt["structural_owner"] = structure->owner;
            }
            return {std::move(receipt), std::move(image), std::move(changed), std::move(boot_changed),
                immediate_alu_only, allow_injected, std::move(patch_rows), std::move(file_data),
                std::move(missing_original), std::move(tables), std::move(structure)};
        }

        std::optional<std::uint32_t> direct_jump_target(std::uint32_t pc, std::uint32_t word, unsigned opcode = 2u)
        {
            std::optional<std::uint32_t> result;
            if ((word >> 26) == opcode)
            {
                result = ((pc + 4u) & 0xf0000000u) | ((word & 0x03ffffffu) << 2);
            }
            return result;
        }

        // Match the existing Python straight-line trampoline certificate.
        bool straight_injected_word(std::uint32_t word, bool wrapper = false)
        {
            const auto opcode = word >> 26;
            bool supported = false;
            switch (opcode)
            {
                case 9u:
                case 13u:
                case 15u:
                    supported = ((word >> 16) & 31u) != 31u;
                    break;
                case 0u:
                {
                    const auto function = word & 63u;
                    supported = ((word >> 11) & 31u) != 31u &&
                        (function == 0u || function == 2u || function == 3u || function == 18u ||
                         function == 24u || function == 26u || function == 33u || function == 35u);
                    break;
                }
                case 49u:
                    supported = !wrapper;
                    break;
                case 17u:
                    supported = !wrapper && (((word >> 21) & 31u) == 4u ||
                        (((word >> 21) & 31u) == 16u && (word & 63u) <= 2u));
                    break;
                default:
                    break;
            }
            return supported;
        }

        std::set<std::uint32_t> instruction_set(const t_json& fn, const char* key)
        {
            std::set<std::uint32_t> result;
            for (const auto& item : json_array(fn.at(key)))
            {
                const auto pc = patch_pc(item);
                require(pc != 0 && result.insert(pc).second, "invalid patch owner inventory");
            }
            return result;
        }

        using t_wrapper_calls = std::map<std::uint32_t, std::uint32_t>;
        using t_wrapper_targets = std::map<std::uint32_t, t_wrapper_calls>;

        t_wrapper_targets wrapper_candidates(const s_code_patch& patch, const t_json& original)
        {
            t_wrapper_targets result;
            if (patch.allow_injected)
            {
                std::map<std::uint32_t, const t_json*> owners;
                std::map<std::uint32_t, std::set<std::uint32_t>> words, blocks;
                for (const auto& fn : json_array(original.at("functions")))
                {
                    const auto entry = patch_pc(fn.at("vaddr"));
                    require(owners.emplace(entry, &fn).second, "duplicate original owner");
                    for (const auto pc : instruction_set(fn, "owned_instruction_pcs"))
                    {
                        words[pc].insert(entry);
                    }
                    for (const auto pc : instruction_set(fn, "block_pcs"))
                    {
                        blocks[pc].insert(entry);
                    }
                }
                for (const auto pc : patch.changed)
                {
                    if (!words.contains(pc))
                    {
                        continue;
                    }
                    const auto& row = patch.rows.at(pc);
                    const auto old_target = direct_jump_target(pc, row.original, 3u);
                    const auto target = direct_jump_target(pc, row.projected, 3u);
                    if (!old_target || !target || old_target == target || words.contains(*target))
                    {
                        continue;
                    }
                    require(row.timing == 1 && patch.boot_changed.empty() && patch.rows.contains(*target) &&
                        owners.contains(*old_target) && blocks.contains(*old_target) &&
                        blocks.at(*old_target) == std::set<std::uint32_t>{*old_target} &&
                        words.at(pc).size() == 1, "wrapper call lacks unique original ownership");
                    const auto& callee = *owners.at(*old_target);
                    require(json_unsigned(callee.at("unsupported_count")) == 0,
                        "wrapper callee contains unsupported instructions");
                    for (const auto word : instruction_set(callee, "owned_instruction_pcs"))
                    {
                        require(!patch.changed.contains(word), "wrapper callee is changed");
                    }
                    for (const auto block : instruction_set(callee, "block_pcs"))
                    {
                        require(blocks.at(block) == std::set<std::uint32_t>{*old_target},
                            "wrapper callee has shared dispatch");
                    }
                    require(result[*target].emplace(pc, *old_target).second,
                        "duplicate wrapper call site");
                }
            }
            return result;
        }

        std::set<std::uint32_t> certify_wrapper(const s_code_patch& patch,
            const t_wrapper_calls& calls, const t_json& original, const t_json& projected,
            std::uint32_t entry, const std::set<std::uint32_t>& all_words,
            const std::set<std::uint32_t>& all_blocks)
        {
            std::set<std::uint32_t> targets, words, blocks;
            for (const auto& [site, target] : calls)
            {
                (void)site;
                targets.insert(target);
            }
            require(targets.size() == 1 || (targets.size() == 2 && calls.size() == 2),
                "ambiguous injected call target");
            for (const auto& callee : json_array(original.at("functions")))
            {
                if (targets.contains(patch_pc(callee.at("vaddr"))))
                {
                    const auto owned = instruction_set(callee, "owned_instruction_pcs");
                    const auto dispatch = instruction_set(callee, "block_pcs");
                    words.insert(owned.begin(), owned.end());
                    blocks.insert(dispatch.begin(), dispatch.end());
                }
            }
            require(!words.empty() && !blocks.empty(), "wrapper callee metadata missing");
            const auto actual_words = instruction_set(projected, "owned_instruction_pcs");
            const auto actual_blocks = instruction_set(projected, "block_pcs");
            require(!all_blocks.contains(entry) && !blocks.contains(entry) &&
                patch_pc(projected.at("vaddr")) == entry &&
                projected.at("host_symbol") == "ee_fn_" + hex_word(entry) &&
                json_unsigned(projected.at("unsupported_count")) == 0 &&
                json_unsigned(projected.at("insn_count")) == actual_words.size() &&
                std::includes(actual_words.begin(), actual_words.end(), words.begin(), words.end()) &&
                std::includes(actual_words.begin(), actual_words.end(), actual_blocks.begin(), actual_blocks.end()) &&
                std::includes(actual_blocks.begin(), actual_blocks.end(), blocks.begin(), blocks.end()),
                "wrapper does not retain complete original callee");
            std::set<std::uint32_t> extra;
            for (const auto pc : actual_words)
            {
                if (!words.contains(pc))
                {
                    extra.insert(pc);
                }
            }
            require(extra.size() >= 3 && extra.size() <= 64 && *extra.begin() == entry,
                "invalid wrapper cave span");
            const auto tail = *extra.rbegin() - 4u;
            std::uint64_t expected = entry;
            for (const auto pc : extra)
            {
                require(pc == expected && !all_words.contains(pc) && patch.rows.contains(pc),
                    "wrapper cave is not an explicit unowned contiguous span");
                const auto& row = patch.rows.at(pc);
                require(row.timing == 1 && row.original == 0, "wrapper cave is not originally zero");
                expected += 4u;
            }
            const auto word = [&](std::uint32_t pc)
            {
                return patch.rows.at(pc).projected;
            };
            std::set<std::uint32_t> published{entry};
            if (targets.size() == 1)
            {
                for (const auto pc : extra)
                {
                    if (pc < tail)
                    {
                        require(straight_injected_word(word(pc), true), "unsupported wrapper prefix");
                    }
                    else if (pc == tail)
                    {
                        require(direct_jump_target(pc, word(pc)) == *targets.begin(), "wrapper J tail differs");
                    }
                    else
                    {
                        require(word(pc) == 0, "wrapper delay slot must be zero");
                    }
                }
            }
            else
            {
                std::optional<std::uint32_t> branch;
                for (const auto pc : extra)
                {
                    const auto opcode = word(pc) >> 26;
                    if (opcode == 4u || opcode == 5u)
                    {
                        require(!branch, "conditional wrapper requires exactly one forward branch");
                        branch = pc;
                    }
                }
                require(branch && *branch >= 4u && extra.contains(*branch - 4u),
                    "conditional wrapper lacks RA predicate");
                const auto predicate = word(*branch - 4u);
                const auto instruction = word(*branch);
                const auto reg = (predicate >> 16) & 31u;
                const auto mask = predicate & 0xffffu;
                require((predicate >> 26) == 12u && ((predicate >> 21) & 31u) == 31u &&
                    reg != 0u && reg != 31u && mask != 0u &&
                    ((instruction >> 21) & 31u) == reg && ((instruction >> 16) & 31u) == 0u,
                    "conditional wrapper branch is not controlled by ANDI of RA");
                const auto offset = instruction & 0xffffu;
                require(offset > 0u && offset < 0x8000u, "conditional wrapper requires a forward branch");
                const auto taken64 = static_cast<std::uint64_t>(*branch) + 4u + 4u * offset;
                const auto fallthrough64 = static_cast<std::uint64_t>(*branch) + 8u;
                require(fallthrough64 < taken64 && taken64 <= tail && taken64 - 8u >= fallthrough64,
                    "conditional wrapper branch leaves its bounded cave");
                const auto taken = static_cast<std::uint32_t>(taken64);
                const auto fallthrough = static_cast<std::uint32_t>(fallthrough64);
                const auto first_tail = taken - 8u;
                const auto first_target = direct_jump_target(first_tail, word(first_tail));
                const auto second_target = direct_jump_target(tail, word(tail));
                require(first_target && second_target &&
                    std::set<std::uint32_t>{*first_target, *second_target} == targets &&
                    word(first_tail + 4u) == 0u && word(tail + 4u) == 0u,
                    "conditional wrapper tail destinations differ from original callees");
                const std::set<std::uint32_t> excluded{*branch - 4u, *branch, first_tail,
                    first_tail + 4u, tail, tail + 4u};
                for (const auto pc : extra)
                {
                    if (!excluded.contains(pc))
                    {
                        require(straight_injected_word(word(pc), true),
                            "unsupported conditional wrapper arithmetic");
                    }
                }
                for (const auto& [site, target] : calls)
                {
                    const bool nonzero = ((site + 8u) & mask) != 0u;
                    const bool branch_taken = (instruction >> 26) == 5u ? nonzero : !nonzero;
                    require((branch_taken ? *second_target : *first_target) == target,
                        "conditional wrapper RA predicate redirects to wrong original callee");
                }
                published.insert(taken);
                published.insert(fallthrough);
            }
            for (const auto pc : published)
            {
                require(!all_blocks.contains(pc), "wrapper dispatch overlaps original owner");
                blocks.insert(pc);
            }
            require(actual_blocks == blocks, "wrapper dispatch coverage differs");
            return published;
        }

        std::set<std::uint32_t> certify_split_record(const s_structural_rewrite& structure,
            std::uint32_t entry, const t_json& fn, const std::set<std::uint32_t>& all_blocks)
        {
            const auto words = instruction_set(fn, "owned_instruction_pcs");
            const auto blocks = instruction_set(fn, "block_pcs");
            require(patch_pc(fn.at("vaddr")) == entry && fn.at("host_symbol") == "ee_fn_" + hex_word(entry) &&
                json_unsigned(fn.at("unsupported_count")) == 0 &&
                json_unsigned(fn.at("insn_count")) == words.size() && words == structure.roots.at(entry) &&
                blocks.contains(entry) && std::includes(words.begin(), words.end(), blocks.begin(), blocks.end()),
                "structural split lift coverage differs");
            std::set<std::uint32_t> added;
            for (const auto pc : blocks)
            {
                if (!all_blocks.contains(pc))
                {
                    added.insert(pc);
                }
                else
                {
                    require(structure.original_blocks.contains(pc), "structural split overlaps unrelated dispatch");
                }
            }
            return added;
        }

        std::set<std::uint32_t> certify_trampoline(const s_code_patch& patch,
            const t_json& original, const t_json& projected,
            const std::set<std::uint32_t>& all_words, const std::set<std::uint32_t>& all_blocks,
            const t_wrapper_targets& wrappers)
        {
            const auto words = instruction_set(original, "owned_instruction_pcs");
            const auto blocks = instruction_set(original, "block_pcs");
            const auto actual_words = instruction_set(projected, "owned_instruction_pcs");
            const auto actual_blocks = instruction_set(projected, "block_pcs");
            require(json_unsigned(projected.at("insn_count")) == actual_words.size() &&
                std::includes(actual_words.begin(), actual_words.end(), words.begin(), words.end()) &&
                std::includes(actual_blocks.begin(), actual_blocks.end(), blocks.begin(), blocks.end()) &&
                std::includes(actual_words.begin(), actual_words.end(), actual_blocks.begin(), actual_blocks.end()),
                "projected trampoline loses original ownership");
            std::set<std::uint32_t> extra, new_blocks;
            for (const auto pc : actual_words)
            {
                if (!words.contains(pc))
                {
                    extra.insert(pc);
                }
            }
            for (const auto pc : actual_blocks)
            {
                if (!blocks.contains(pc))
                {
                    new_blocks.insert(pc);
                }
            }
            std::optional<std::uint32_t> source;
            std::optional<std::uint32_t> target;
            for (const auto pc : words)
            {
                if (patch.changed.contains(pc))
                {
                    const auto& row = patch.rows.at(pc);
                    const auto old_call = direct_jump_target(pc, row.original, 3u);
                    const auto new_call = direct_jump_target(pc, row.projected, 3u);
                    const bool wrapper_call = old_call && new_call && wrappers.contains(*new_call) &&
                        wrappers.at(*new_call).contains(pc) && wrappers.at(*new_call).at(pc) == *old_call;
                    const bool structural_hook = patch.structure && pc == patch.structure->hook_pc &&
                        patch_pc(original.at("vaddr")) == patch.structure->hook_owner;
                    if (structural_hook && patch.structure->borrowed.empty() && extra.empty() && new_blocks.empty())
                    {
                        continue;
                    }
                    if (!sparse_straight_replacement(row) && !wrapper_call)
                    {
                        require(!source && row.timing == 1, "trampoline requires one timing-1 hook");
                        source = pc;
                        target = direct_jump_target(pc, row.projected);
                        require(target && extra.contains(*target), "trampoline hook must redirect to new instructions");
                    }
                }
            }
            if (!extra.empty() || !new_blocks.empty() || source)
            {
                require(patch.allow_injected && patch.boot_changed.empty() && source && target &&
                    *source <= 0xfffffff4u && extra.size() >= 3 && extra.size() <= 64 &&
                    *extra.begin() == *target, "invalid trampoline span or timing");
                const auto resume = *source + 8u;
                const auto tail = *extra.rbegin() - 4u;
                require(words.contains(resume) && new_blocks == std::set<std::uint32_t>{*target, resume},
                    "trampoline dispatch delta differs");
                for (const auto pc : new_blocks)
                {
                    require(!all_blocks.contains(pc), "trampoline overlaps original dispatch");
                }
                const bool borrowed = patch.structure && patch_pc(original.at("vaddr")) == patch.structure->hook_owner &&
                    *source == patch.structure->hook_pc && !patch.structure->borrowed.empty();
                require(!borrowed || extra == patch.structure->borrowed, "borrowed trampoline span differs");
                std::uint64_t expected = *target;
                for (const auto pc : extra)
                {
                    require(pc == expected && (borrowed || !all_words.contains(pc)) && patch.rows.contains(pc),
                        "trampoline is not an explicit certified contiguous span");
                    const auto& row = patch.rows.at(pc);
                    require(row.timing == 1 && (borrowed || row.original == 0),
                        "trampoline cave is not originally zero or certified borrowed storage");
                    if (pc < tail)
                    {
                        require(straight_injected_word(row.projected), "unsupported trampoline prefix");
                    }
                    else if (pc == tail)
                    {
                        require(direct_jump_target(pc, row.projected) == resume, "trampoline J tail differs");
                    }
                    else
                    {
                        require(row.projected == 0 || straight_injected_word(row.projected),
                            "unsupported trampoline delay slot");
                    }
                    expected += 4u;
                }
                const auto displaced = patch.rows.at(*source).original;
                const auto replacement = patch.rows.at(*target).projected;
                require(displaced == replacement || ((displaced >> 26) == 15u &&
                    (displaced >> 16) == (replacement >> 16)), "trampoline loses displaced instruction");
            }
            return new_blocks;
        }

        std::set<std::uint32_t> sparse_patch_owners(const s_code_patch& patch, const t_json& original)
        {
            require((patch.immediate_alu_only || patch.allow_injected) && !patch.changed.empty(),
                "sparse patch requires supported straight replacements or certified injection");
            std::set<std::uint32_t> all_words;
            for (const auto& fn : json_array(original.at("functions")))
            {
                const auto words = instruction_set(fn, "owned_instruction_pcs");
                all_words.insert(words.begin(), words.end());
            }
            const auto wrappers = wrapper_candidates(patch, original);
            for (const auto pc : patch.changed)
            {
                const auto& row = patch.rows.at(pc);
                if (patch.structure && (patch.structure->words.contains(pc) || pc == patch.structure->hook_pc))
                {
                    continue;
                }
                if (!sparse_straight_replacement(row))
                {
                    const auto target = direct_jump_target(pc, row.projected);
                    const auto old_call = direct_jump_target(pc, row.original, 3u);
                    const auto new_call = direct_jump_target(pc, row.projected, 3u);
                    const bool wrapper_call = old_call && new_call && wrappers.contains(*new_call) &&
                        wrappers.at(*new_call).contains(pc) && wrappers.at(*new_call).at(pc) == *old_call;
                    if (!(patch.allow_injected && patch.boot_changed.empty() && row.timing == 1 &&
                        (!all_words.contains(pc) || wrapper_call || (target && !all_words.contains(*target) &&
                         patch.changed.contains(*target)))))
                    {
                        throw std::runtime_error("unsupported sparse replacement or trampoline hook: PC=0x" +
                            hex_word(pc) + " original=0x" + hex_word(row.original) + " projected=0x" +
                            hex_word(row.projected) + " mask=0x" + hex_word(row.mask) +
                            " timing=" + std::to_string(row.timing));
                    }
                }
            }
            std::map<std::uint32_t, std::size_t> block_owners;
            std::set<std::uint32_t> covered, affected;
            const auto& functions = json_array(original.at("functions"));
            for (const auto& fn : functions)
            {
                for (const auto& pc : json_array(fn.at("block_pcs")))
                {
                    ++block_owners[patch_pc(pc)];
                }
                bool hit = false;
                bool boot = false;
                bool vsync = false;
                for (const auto& pc : json_array(fn.at("owned_instruction_pcs")))
                {
                    const auto address = patch_pc(pc);
                    if (patch.changed.contains(address))
                    {
                        covered.insert(address);
                        hit = true;
                        boot = boot || patch.boot_changed.contains(address);
                        vsync = vsync || !patch.boot_changed.contains(address);
                    }
                }
                if (hit)
                {
                    require(!(boot && vsync), "boot and VSync changes share a compiled owner");
                    require(json_unsigned(fn.at("unsupported_count")) == 0 &&
                        affected.insert(patch_pc(fn.at("vaddr"))).second,
                        "unsupported or duplicate sparse patch owner");
                }
            }
            require((!affected.empty() || !patch.tables.empty()) && affected.size() + wrappers.size() <= 128,
                "sparse patch owner coverage or budget differs");
            for (const auto pc : patch.changed)
            {
                require(covered.contains(pc) || patch.missing_original.contains(pc) ||
                    (patch.allow_injected && !all_words.contains(pc)),
                    "sparse patch owner coverage differs");
            }
            for (const auto& fn : functions)
            {
                if (affected.contains(patch_pc(fn.at("vaddr"))))
                {
                    for (const auto& pc : json_array(fn.at("block_pcs")))
                    {
                        require(block_owners.at(patch_pc(pc)) == 1,
                            "sparse patch has shared dispatch ownership");
                    }
                }
            }
            for (const auto& [entry, calls] : wrappers)
            {
                for (const auto& [site, callee] : calls)
                {
                    (void)site;
                    require(!affected.contains(callee), "wrapper original callee overlaps affected owners");
                }
                require(affected.insert(entry).second, "wrapper root overlaps affected owners");
            }
            if (patch.structure)
            {
                require(affected.contains(patch.structure->owner) && affected.contains(patch.structure->hook_owner) &&
                    affected.insert(patch.structure->helper).second && affected.size() <= 128u,
                    "invalid structural split owner inventory");
            }
            return affected;
        }

        std::string patch_cache_key(const t_json& inputs);
        void require_patch_cache_directory(const std::filesystem::path& directory);

        struct s_pair_lift
        {
            t_json function;
            std::filesystem::path module;
        };

        struct s_raw_lift_candidate
        {
            std::filesystem::path module, elf;
            t_json inputs, function, words, digest;
        };

        struct s_raw_lift_cache
        {
            std::filesystem::path root;
            t_json lowering;
            std::map<std::string, s_raw_lift_candidate> pending;
            unsigned hits{}, misses{};
        };

        t_json raw_lift_words(const t_json& fn, const std::filesystem::path& elf, std::uint32_t entry)
        {
            const auto image = read_elf_bytes(elf);
            const auto mapping = load_segments(image);
            const auto words = instruction_set(fn, "owned_instruction_pcs");
            const auto blocks = instruction_set(fn, "block_pcs");
            require(patch_pc(fn.at("vaddr")) == entry && fn.at("host_symbol") == "ee_fn_" + hex_word(entry) &&
                json_unsigned(fn.at("unsupported_count")) == 0 && !words.empty() && words.size() <= 65536u &&
                json_unsigned(fn.at("insn_count")) == words.size() && blocks.contains(entry) &&
                std::includes(words.begin(), words.end(), blocks.begin(), blocks.end()),
                "invalid cached raw lift ownership");
            t_json evidence = t_json::array();
            for (const auto pc : words)
            {
                const auto word = mapped_word(image, mapping, pc, true);
                require(word.has_value(), "cached raw lift is not file-backed executable code");
                evidence.push_back(t_json::array({pc, *word}));
            }
            return evidence;
        }

        // The recompiler counts instruction occurrences per CFG block,
        // while function-scoped coverage and owned PCs are unique addresses.
        constexpr bool valid_ordinary_lift_counts(std::uint64_t occurrences,
            std::uint64_t supported, std::uint64_t unique, std::uint64_t blocks,
            std::uint64_t covered, std::uint64_t covered_supported, std::uint64_t covered_unsupported)
        {
            return unique != 0 && unique <= 65536u && blocks != 0 && blocks <= unique &&
                occurrences >= unique && occurrences <= unique * blocks &&
                supported == occurrences && covered == unique &&
                covered_supported == unique && covered_unsupported == 0;
        }

        // Retail regression: 0x0031bd1c has overlapping CFG instruction
        // occurrences, not missing or unsupported instruction ownership.
        static_assert(valid_ordinary_lift_counts(425, 425, 420, 87, 420, 420, 0));
        static_assert(valid_ordinary_lift_counts(2, 2, 2, 1, 2, 2, 0));
        static_assert(!valid_ordinary_lift_counts(419, 419, 420, 87, 420, 420, 0));
        static_assert(!valid_ordinary_lift_counts(425, 424, 420, 87, 420, 420, 0));
        static_assert(!valid_ordinary_lift_counts(425, 425, 420, 87, 419, 419, 0));
        static_assert(!valid_ordinary_lift_counts(425, 425, 420, 87, 420, 419, 1));

        s_pair_lift lift_pair_arm(const std::filesystem::path& recompiler,
            const std::filesystem::path& elf, const std::filesystem::path& folder, std::uint32_t entry,
            s_raw_lift_cache* cache = nullptr, bool ordinary_discovery = false)
        {
            t_json inputs = nullptr;
            std::string key;
            if (cache != nullptr)
            {
                require_patch_cache_directory(cache->root);
                inputs = t_json{{"schema", "ps2-native-raw-lift-v1"},
                    {"image_sha256", digest_regular_file(elf).sha256}, {"entry", entry},
                    {"lowering", cache->lowering}};
                key = patch_cache_key(inputs);
                const auto directory = cache->root / key;
                if (std::filesystem::exists(directory) ||
                    std::filesystem::is_symlink(std::filesystem::symlink_status(directory)))
                {
                    require_patch_cache_directory(directory);
                    const auto marker = directory / "manifest.json";
                    const auto marker_hash = digest_regular_file(marker).sha256;
                    const auto manifest = read_manifest(marker);
                    require(manifest.at("inputs") == inputs && manifest.at("key") == key,
                        "raw lift cache identity differs");
                    auto fn = manifest.at("function");
                    const auto name = from_utf8(json_text(fn.at("ir_path")));
                    require(name == name.filename() && name.extension() == ".ll", "invalid cached raw lift module");
                    require(raw_lift_words(fn, elf, entry) == manifest.at("words"),
                        "raw lift instruction evidence differs");
                    const auto& digest = manifest.at("module");
                    require(json_unsigned(digest.at("size")) <= 16u * 1024u * 1024u,
                        "raw lift IR exceeds bridge limit");
                    verify_digest(directory / "module.ll", digest.at("sha256"), digest.at("size"));
                    require(std::filesystem::create_directory(folder), "raw lift restore directory exists");
                    const auto module = folder / name;
                    require(std::filesystem::copy_file(directory / "module.ll", module), "raw lift copy failed");
                    verify_digest(module, digest.at("sha256"), digest.at("size"));
                    require(digest_regular_file(marker).sha256 == marker_hash &&
                        digest_regular_file(elf).sha256 == json_text(inputs.at("image_sha256")),
                        "raw lift inputs changed during restore");
                    ++cache->hits;
                    return {std::move(fn), module};
                }
                ++cache->misses;
            }
            s_process_request request;
            request.executable = std::filesystem::absolute(recompiler).lexically_normal();
            request.working_directory = folder.parent_path();
            request.log = folder.parent_path() / (utf8(folder.filename()) + ".log");
            request.arguments = {utf8(elf), utf8(folder), "--function=0x" + hex_word(entry)};
            request.timeout_ms = 600000;
            const auto result = supervise_process(request);
            require(!result.timed_out && result.exit_code == 0, "paired case lift failed");
            const auto metadata = read_manifest(folder / "ee_functions.json");
            const auto& functions = json_array(metadata.at("functions"));
            require(functions.size() == 1 && json_unsigned(metadata.at("function_count")) == 1,
                "paired case lift inventory differs");
            auto fn = functions.front();
            const auto words = instruction_set(fn, "owned_instruction_pcs");
            const auto blocks = instruction_set(fn, "block_pcs");
            const auto occurrences = json_unsigned(fn.at("insn_count"));
            const bool complete_counts = ordinary_discovery ?
                (cache == nullptr && metadata.at("scope") == "function" &&
                    json_unsigned(fn.at("block_count")) == blocks.size() &&
                    valid_ordinary_lift_counts(occurrences, json_unsigned(fn.at("supported_count")),
                        words.size(), blocks.size(), json_unsigned(metadata.at("total_insns")),
                        json_unsigned(metadata.at("total_supported")), json_unsigned(metadata.at("total_unsupported")))) :
                occurrences == words.size();
            require(patch_pc(fn.at("vaddr")) == entry && fn.at("host_symbol") == "ee_fn_" + hex_word(entry) &&
                json_unsigned(fn.at("unsupported_count")) == 0 && !words.empty() && words.size() <= 65536 &&
                complete_counts && blocks.contains(entry) &&
                std::includes(words.begin(), words.end(), blocks.begin(), blocks.end()),
                ordinary_discovery ? "invalid ordinary discovery lift ownership or coverage" : "invalid paired case lift");
            const auto raw = from_utf8(json_text(fn.at("ir_path")));
            const auto module = (raw.is_absolute() ? raw : folder / raw).lexically_normal();
            require(module.parent_path() == folder && module.extension() == ".ll", "invalid paired case IR path");
            const auto digest = digest_regular_file(module);
            if (cache != nullptr)
            {
                require(digest.size > 0 && digest.size <= 16u * 1024u * 1024u &&
                    digest_regular_file(elf).sha256 == json_text(inputs.at("image_sha256")),
                    "raw lift image or IR differs");
                auto normalized = fn;
                normalized["ir_path"] = utf8(module.filename());
                const auto words = raw_lift_words(normalized, elf, entry);
                const s_raw_lift_candidate candidate{module, elf, inputs, normalized, words,
                    t_json{{"sha256", digest.sha256}, {"size", digest.size}}};
                require(cache->pending.emplace(key, candidate).second, "duplicate pending raw lift");
            }
            return {std::move(fn), module};
        }

        void publish_raw_lifts(const s_raw_lift_cache& cache)
        {
            if (cache.pending.empty())
            {
                return;
            }
            require_patch_cache_directory(cache.root);
            for (const auto& [key, candidate] : cache.pending)
            {
                const auto directory = cache.root / key;
                require(key == patch_cache_key(candidate.inputs) &&
                    !std::filesystem::exists(directory) &&
                    !std::filesystem::is_symlink(std::filesystem::symlink_status(directory)),
                    "raw lift publication identity differs");
                require(digest_regular_file(candidate.elf).sha256 ==
                    json_text(candidate.inputs.at("image_sha256")) &&
                    raw_lift_words(candidate.function, candidate.elf,
                        patch_pc(candidate.inputs.at("entry"))) == candidate.words,
                    "raw lift image changed before publication");
                const auto pending = cache.root / (".pending-" + key);
                require(std::filesystem::create_directory(pending), "raw lift publication pending");
                try
                {
                    const auto& digest = candidate.digest;
                    verify_digest(candidate.module, digest.at("sha256"), digest.at("size"));
                    require(std::filesystem::copy_file(candidate.module, pending / "module.ll"),
                        "raw lift publication copy failed");
                    verify_digest(pending / "module.ll", digest.at("sha256"), digest.at("size"));
                    const t_json manifest{{"inputs", candidate.inputs}, {"key", key},
                        {"function", candidate.function}, {"words", candidate.words}, {"module", digest}};
                    std::ofstream output(pending / "manifest.json", std::ios::binary);
                    output << manifest.dump(2) << '\n';
                    output.close();
                    require(static_cast<bool>(output), "raw lift manifest write failed");
                    std::filesystem::rename(pending, directory);
                }
                catch (...)
                {
                    std::error_code ignored;
                    std::filesystem::remove_all(pending, ignored);
                    throw;
                }
            }
        }

        struct s_patch_pair
        {
            s_pair_lift original, projected;
            std::set<std::uint32_t> blocks;
        };

        std::map<std::uint32_t, s_patch_pair> prepare_table_pairs(const s_code_patch& patch,
            const t_json& metadata, const std::filesystem::path& original_elf,
            const std::filesystem::path& projected_elf, const std::filesystem::path& recompiler,
            const std::filesystem::path& dest, s_raw_lift_cache* raw_cache)
        {
            std::map<std::uint32_t, s_patch_pair> result;
            if (patch.tables.empty())
            {
                return result;
            }
            const auto inventory = patch_inventory(metadata);
            const auto original = read_elf_bytes(original_elf);
            require(hash_bytes(original) == json_text(patch.receipt.at("elf_sha256")), "paired original ELF changed");
            const auto original_mapping = load_segments(original);
            const auto projected_mapping = load_segments(patch.image);
            const auto folder = dest / "paired";
            require(std::filesystem::create_directory(folder), "cannot reserve paired case directory");
            std::map<std::uint32_t, s_pair_lift> originals;
            const s_guarded_table* selected = nullptr;
            for (const auto& table : patch.tables)
            {
                std::set<std::uint32_t> coverage;
                for (const auto entry : table.roots)
                {
                    if (!originals.contains(entry))
                    {
                        originals.emplace(entry, lift_pair_arm(recompiler, original_elf,
                            folder / ("original-" + hex_word(entry)), entry, raw_cache));
                    }
                    const auto words = instruction_set(originals.at(entry).function, "owned_instruction_pcs");
                    for (const auto pc : words)
                    {
                        if (patch.missing_original.contains(pc))
                        {
                            coverage.insert(pc);
                        }
                    }
                }
                if (!coverage.empty())
                {
                    require(!selected && coverage == patch.missing_original,
                        "ambiguous or incomplete guarded table original coverage");
                    selected = &table;
                }
            }
            require(selected != nullptr, "no guarded table has complete original coverage");
            const auto projected_tables = guarded_tables(patch.image, inventory, patch.missing_original);
            require(std::find(projected_tables.begin(), projected_tables.end(), *selected) != projected_tables.end(),
                "covering jump-table guard or slots changed");
            std::set<std::uint32_t> covered, published;
            for (const auto entry : selected->roots)
            {
                auto a = originals.at(entry);
                auto b = lift_pair_arm(recompiler, projected_elf,
                    folder / ("projected-" + hex_word(entry)), entry, raw_cache);
                const auto words = instruction_set(a.function, "owned_instruction_pcs");
                const auto blocks = instruction_set(a.function, "block_pcs");
                require(words == instruction_set(b.function, "owned_instruction_pcs") &&
                    blocks == instruction_set(b.function, "block_pcs"), "paired case CFG differs");
                for (const auto pc : words)
                {
                    const auto old_word = mapped_word(original, original_mapping, pc, true);
                    const auto new_word = mapped_word(patch.image, projected_mapping, pc, true);
                    require(old_word && new_word && !patch.file_data.contains(pc) &&
                        (!inventory.words.contains(pc) ||
                         inventory.words.at(pc) == std::set<std::uint32_t>{selected->owner}),
                        "paired case overlaps unrelated instruction ownership");
                    if (old_word != new_word)
                    {
                        require(!inventory.words.contains(pc) && patch.changed.contains(pc) &&
                            patch.rows.at(pc).original == *old_word && patch.rows.at(pc).projected == *new_word,
                            "paired case word identity differs");
                        covered.insert(pc);
                    }
                }
                std::set<std::uint32_t> publish;
                for (const auto pc : blocks)
                {
                    require(!inventory.blocks.contains(pc) ||
                        inventory.blocks.at(pc) == std::set<std::uint32_t>{selected->owner},
                        "paired case overlaps unrelated dispatch");
                    if (!inventory.blocks.contains(pc) && !selected->roots.contains(pc) && !published.contains(pc))
                    {
                        publish.insert(pc);
                    }
                }
                require(!inventory.blocks.contains(entry) && publish.insert(entry).second &&
                    publish.size() <= 128u, "invalid paired case dispatch budget");
                published.insert(publish.begin(), publish.end());
                result.emplace(entry, s_patch_pair{std::move(a), std::move(b), std::move(publish)});
            }
            require(std::includes(covered.begin(), covered.end(), patch.missing_original.begin(),
                patch.missing_original.end()), "paired cases do not cover every missing original word");
            require(digest_regular_file(original_elf).sha256 == json_text(patch.receipt.at("elf_sha256")) &&
                digest_regular_file(projected_elf).sha256 == json_text(patch.receipt.at("projected_elf_sha256")),
                "paired case ELF changed during lifting");
            return result;
        }

        std::string patch_cache_key(const t_json& inputs)
        {
            const auto bytes = canonical_json(inputs);
            return hash_bytes(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
        }

        // Directory names are locators only. Keep the full digest and
        // complete input identity in the authenticated manifest, even
        // when shortening paths for Windows' traditional MAX_PATH limit.
        std::string patch_stage_locator(const t_json& inputs)
        {
            return patch_cache_key(inputs).substr(0, 32);
        }

        void require_patch_cache_directory(const std::filesystem::path& directory)
        {
            require(std::filesystem::is_directory(directory) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(directory)) &&
                std::filesystem::canonical(directory) == directory,
                "redirected patch stage cache directory");
        }

        struct s_live_owner
        {
            std::uint32_t entry{}, original_owner{};
            std::set<std::uint32_t> words, blocks, added;
            bool paired{};
        };

        std::vector<s_live_owner> read_live_owners(const std::filesystem::path& stage, const t_json& admission)
        {
            const auto inventory = stage / "inventory.txt";
            require(digest_regular_file(inventory).sha256 == json_text(admission.at("inventory_sha256")),
                "live group inventory differs");
            std::ifstream input(inventory, std::ios::binary);
            std::string magic, trailing;
            unsigned count{};
            require(static_cast<bool>(input >> magic >> count) && count > 0 && count <= 128u &&
                (magic == "EE_PATCH_JIT_V1" || magic == "EE_PATCH_JIT_V2" || magic == "EE_PATCH_JIT_V3"),
                "live groups require a V1, V2 or V3 inventory; restart required");
            std::vector<s_live_owner> owners;
            const auto& plans = json_object(admission.at("plans"));
            std::size_t consumed{};
            std::uint32_t previous{};
            const auto read_plan = [&](const std::string& name, std::uint32_t entry, bool paired)
            {
                const auto folder = stage / name;
                const auto& receipt = plans.at(name);
                const auto plan = folder / "plan.txt";
                require(receipt.at("entry") == entry && receipt.at("sha256") == digest_regular_file(plan).sha256,
                    "live group plan identity differs");
                std::ifstream stream(plan, std::ios::binary);
                std::string header, symbol, extra;
                std::uint32_t root{}, words{}, blocks{};
                require(static_cast<bool>(stream >> header >> root >> words >> blocks >> symbol) &&
                    header == "EE_JIT_V1" && root == entry && symbol == "ee_fn_" + hex_word(entry) &&
                    words > 0 && words <= 65536u && blocks > 0 && blocks <= words,
                    "invalid live group owner plan");
                s_live_owner owner;
                owner.entry = entry;
                owner.paired = paired;
                for (std::uint32_t i = 0; i < words; ++i)
                {
                    std::uint32_t pc{}, word{};
                    require(static_cast<bool>(stream >> pc >> word) && (pc & 3u) == 0 &&
                        owner.words.insert(pc).second, "invalid live group instruction");
                }
                for (std::uint32_t i = 0; i < blocks; ++i)
                {
                    std::uint32_t pc{};
                    require(static_cast<bool>(stream >> pc) && owner.words.contains(pc) &&
                        owner.blocks.insert(pc).second, "invalid live group block");
                }
                require(owner.blocks.contains(entry) && !(stream >> extra) && !stream.bad(),
                    "incomplete live group owner plan");
                ++consumed;
                return owner;
            };
            for (unsigned i = 0; i < count; ++i)
            {
                std::uint32_t entry{}, original{}, added_count{}, paired_flag{};
                require(static_cast<bool>(input >> entry) && entry > previous && (entry & 3u) == 0,
                    "invalid live group inventory entry");
                previous = entry;
                original = entry;
                std::set<std::uint32_t> added;
                if (magic != "EE_PATCH_JIT_V1")
                {
                    require(static_cast<bool>(input >> original >> added_count) && added_count <= 128u,
                        "invalid expanded group inventory");
                    for (std::uint32_t j = 0; j < added_count; ++j)
                    {
                        std::uint32_t pc{};
                        require(static_cast<bool>(input >> pc) && (pc & 3u) == 0 && added.insert(pc).second,
                            "invalid live group added block");
                    }
                }
                if (magic == "EE_PATCH_JIT_V3")
                {
                    require(static_cast<bool>(input >> paired_flag) && paired_flag <= 1u,
                        "invalid live group paired flag");
                }
                auto owner = read_plan("owner-" + hex_word(entry), entry, paired_flag != 0);
                owner.original_owner = original;
                owner.added = std::move(added);
                require(std::includes(owner.blocks.begin(), owner.blocks.end(), owner.added.begin(),
                    owner.added.end()), "live group added block differs");
                if (owner.paired)
                {
                    const auto other = read_plan("original-" + hex_word(entry), entry, true);
                    require(original == 0 && owner.blocks == other.blocks && owner.words == other.words &&
                        owner.added == owner.blocks, "live group paired ownership differs");
                }
                owners.push_back(std::move(owner));
            }
            require(!(input >> trailing) && !input.bad() && consumed == plans.size() &&
                digest_regular_file(inventory).sha256 == json_text(admission.at("inventory_sha256")),
                "live group inventory changed");
            return owners;
        }

        t_json prepare_live_group_plan(const std::filesystem::path& elf, const s_code_patch& code,
            const s_data_patch_selection& selection, const std::optional<s_data_patch_selection>& ram,
            const std::filesystem::path& stage, const t_json& admission)
        {
            require(code.file_data.empty() && !code.structure, "file-backed or structural patch requires restart");
            const auto catalogue = inspect_catalogue(elf, selection.directory);
            require(catalogue && catalogue->patch.sha256 == selection.sha256, "live group catalogue differs");
            const auto data = read_elf_bytes(elf);
            require(hash_bytes(data) == json_text(code.receipt.at("elf_sha256")), "live group original ELF differs");
            std::map<std::string, std::set<std::uint32_t>> per_group;
            std::map<std::uint32_t, std::set<std::string>> word_groups;
            std::map<std::string, std::string> reasons;
            std::vector<std::string> names;
            for (const auto& value : json_array(code.receipt.at("groups")))
            {
                const auto name = json_text(value);
                names.push_back(name);
                const std::vector<std::string> one{name};
                const auto spans = normalize_executable_writes(data, select_groups(catalogue->patch, one));
                bool boot = false, reversible = true;
                auto& addresses = per_group[name];
                for (const auto& span : spans)
                {
                    const auto pc = span.write.address;
                    const auto& row = code.rows.at(pc);
                    word_groups[pc].insert(name);
                    if (code.changed.contains(pc))
                    {
                        addresses.insert(pc);
                    }
                    boot = boot || span.write.timing == 0;
                    const auto projected = span.write.value;
                    if (row.original != projected)
                    {
                        const auto opcode = row.original >> 26;
                        reversible = reversible && (row.original >> 16) == (projected >> 16) &&
                            (opcode == 9u || opcode == 13u || opcode == 15u);
                    }
                }
                if (addresses.empty())
                {
                    reasons[name] = "No reversible changed instruction";
                }
                if (boot || !reversible)
                {
                    reasons[name] = boot ? "Boot patch requires restart" : "Non-reversible executable change";
                }
            }
            for (const auto& [pc, groups] : word_groups)
            {
                (void)pc;
                if (groups.size() > 1)
                {
                    for (const auto& name : groups)
                    {
                        reasons[name] = "Shared executable word";
                    }
                }
            }
            std::set<std::uint32_t> covered;
            for (const auto& owner : read_live_owners(stage, admission))
            {
                std::set<std::string> groups;
                for (const auto pc : owner.words)
                {
                    if (code.changed.contains(pc))
                    {
                        covered.insert(pc);
                        require(word_groups.contains(pc), "live group misses changed word");
                        const auto& members = word_groups.at(pc);
                        groups.insert(members.begin(), members.end());
                    }
                }
                if (groups.size() > 1)
                {
                    for (const auto& name : groups)
                    {
                        reasons[name] = "Shared compiled owner";
                    }
                }
                if (!owner.paired && (owner.original_owner != owner.entry || !owner.added.empty()))
                {
                    for (const auto& name : groups)
                    {
                        reasons[name] = "Unpaired or changed dispatch ownership";
                    }
                }
            }
            require(covered == code.changed, "live groups do not cover changed instructions");
            std::map<std::uint32_t, std::uint32_t> code_bits, ram_bits;
            std::uint32_t allowed{};
            unsigned bit_index{};
            t_json groups = t_json::array();
            const auto append = [&](const std::string& name, const std::set<std::uint32_t>& addresses, bool is_ram)
            {
                if (addresses.empty())
                {
                    reasons.try_emplace(name, "No eligible writes");
                }
                if (bit_index >= 32u)
                {
                    reasons.try_emplace(name, "Live group limit reached");
                }
                std::uint32_t bit{};
                if (!reasons.contains(name))
                {
                    bit = 1u << bit_index++;
                    allowed |= bit;
                    auto& mapping = is_ram ? ram_bits : code_bits;
                    for (const auto pc : addresses)
                    {
                        require(mapping.emplace(pc, bit).second, "live group addresses overlap");
                    }
                }
                groups.push_back(t_json{{"name", name}, {"kind", is_ram ? "ram" : "executable"}, {"bit", bit},
                    {"reason", reasons.contains(name) ? reasons.at(name) :
                        is_ram ? "Live pause/resume writes" : "Live toggle"}});
            };
            for (const auto& name : names)
            {
                append(name, per_group.at(name), false);
            }
            if (ram)
            {
                require(ram->sha256 == selection.sha256, "live RAM catalogue differs");
                const auto preview = preview_selection(*catalogue, ram->groups);
                for (const auto& name : preview.groups)
                {
                    const std::vector<std::string> one{name};
                    const auto writes = select_groups(catalogue->patch, one);
                    std::set<std::uint32_t> addresses;
                    for (const auto& write : writes)
                    {
                        addresses.insert(write.address);
                    }
                    append(name, addresses, true);
                }
            }
            std::string plan = "EE_PATCH_GROUPS_V1\n" + std::to_string(allowed) + "\n";
            for (const auto* mapping : {&code_bits, &ram_bits})
            {
                require(mapping->size() <= 4096u, "live group plan exceeds runner budget");
                plan += std::to_string(mapping->size()) + "\n";
                for (const auto& [pc, bit] : *mapping)
                {
                    plan += std::to_string(pc) + " " + std::to_string(bit) + "\n";
                }
            }
            const t_json status{{"schema", "ee-patch-groups-v1"}, {"allowed", allowed}, {"groups", groups}};
            require(digest_regular_file(catalogue->path).sha256 == selection.sha256,
                "live group patch source changed");
            return t_json{{"plan", plan}, {"status", status}};
        }

        std::string live_field(std::string_view value)
        {
            constexpr char digits[] = "0123456789abcdef";
            std::string result;
            for (const unsigned char ch : value)
            {
                result.push_back(digits[ch >> 4]);
                result.push_back(digits[ch & 15u]);
            }
            return result;
        }

        const char* patch_library_extension()
        {
#ifdef _WIN32
            return ".dll";
#elif defined(__APPLE__)
            return ".dylib";
#else
            return ".so";
#endif
        }

        // Persist paths relative to the projected session, and rebase only
        // the three known library fields into a fresh private directory.
        t_json patch_stage_receipt(t_json receipt, const std::filesystem::path& folder, bool restore)
        {
            if (!json_boolean(receipt.at("jit")))
            {
                const std::string extension = patch_library_extension();
                const auto convert = [&](t_json& value, const std::string& relative)
                {
                    const auto path = (folder / from_utf8(relative)).lexically_normal();
                    // The live receipt may use native or generic separators.
                    // Only the exact expected absolute path is permitted.
                    if (restore)
                    {
                        require(value == relative, "invalid cached overlay relative path");
                    }
                    else
                    {
                        require(from_utf8(json_text(value)).lexically_normal() == path,
                            "invalid overlay receipt library path");
                    }
                    value = restore ? utf8(path) : relative;
                };
                convert(receipt.at("library"), "link/game" + extension);
                if (json_boolean(receipt.at("overlay")))
                {
                    auto& admission = receipt.at("admission");
                    convert(admission.at("library"), "native-overlay/projected" + extension);
                    if (admission.contains("original_library"))
                    {
                        convert(admission.at("original_library"), "native-overlay/original" + extension);
                    }
                }
            }
            return receipt;
        }

        // Only private runner inputs and their provenance receipts are
        // cached. Never restore acknowledgements or session logs. An AOT
        // cache is a launch partition, not a reusable object generation.
        t_json patch_stage_files(const std::filesystem::path& folder, const t_json& inputs,
            const t_json& receipt)
        {
            require_patch_cache_directory(folder);
            const bool overlay = json_boolean(receipt.at("overlay"));
            const auto lowered = json_unsigned(receipt.at("lowered_functions"));
            if (inputs.at("schema") == "ps2-native-full-stage-inputs-v1")
            {
                require(!overlay && !json_boolean(receipt.at("jit")) &&
                    !json_boolean(receipt.at("sparse_lowering")) && receipt.at("admission").is_null() &&
                    lowered > 0 && receipt.at("total_functions") == lowered &&
                    receipt.at("linked_functions") == lowered, "invalid full patch receipt");
                const auto library = std::string("link/game") + patch_library_extension();
                require(receipt.at("library") == library, "invalid full patch library path");
                t_json result = t_json::object();
                const auto add = [&](const std::string& name, const t_json& expected)
                {
                    const auto path = folder / from_utf8(name);
                    require_patch_cache_directory(path.parent_path());
                    const auto digest = digest_regular_file(path);
                    require(digest.size > 0 && expected == digest.sha256, "full patch stage file differs");
                    result[name] = t_json{{"sha256", digest.sha256}, {"size", digest.size}};
                };
                add("patched.elf", inputs.at("patch").at("projected_elf_sha256"));
                add("ir/matched-metadata.json", receipt.at("metadata_sha256"));
                add("batch/native-batch.json", receipt.at("batch_sha256"));
                add("link/native-link.json", receipt.at("link_sha256"));
                add(library, receipt.at("library_sha256"));
                const auto meta = read_manifest(folder / "ir/matched-metadata.json");
                const auto batch = read_manifest(folder / "batch/native-batch.json");
                const auto link = read_manifest(folder / "link/native-link.json");
                require(json_unsigned(meta.at("function_count")) == lowered &&
                    json_array(meta.at("functions")).size() == lowered &&
                    batch.at("schema") == "ps2-native-batch-v1" && json_boolean(batch.at("complete")) &&
                    !json_boolean(batch.at("runtime_launch_allowed")) &&
                    json_array(batch.at("modules")).size() == lowered &&
                    link.at("schema") == "ps2-experimental-data-link-v2" && json_boolean(link.at("complete")) &&
                    !json_boolean(link.at("runtime_launch_allowed")) &&
                    link.at("metadata_sha256") == receipt.at("metadata_sha256") &&
                    link.at("batch_sha256") == receipt.at("batch_sha256") &&
                    link.at("library") == std::string("game") + patch_library_extension() &&
                    link.at("library_sha256") == receipt.at("library_sha256") &&
                    link.at("library_size") == receipt.at("library_size") &&
                    result.at(library).at("size") == receipt.at("library_size") &&
                    json_unsigned(link.at("function_count")) == lowered &&
                    link.at("compiler_sha256") == inputs.at("compiler") &&
                    link.at("target") == batch.at("identity").at("target") &&
                    batch.at("identity").at("emitter_sha256") == inputs.at("emitter") &&
                    batch.at("identity").at("profile") == inputs.at("selection").at("pointer").at("profile"),
                    "full patch stage provenance differs");
                return result;
            }
            require(json_boolean(receipt.at("sparse_lowering")) &&
                json_boolean(receipt.at("jit")) != overlay &&
                (overlay ? inputs.at("schema") == "ps2-native-aot-stage-inputs-v1" :
                    inputs.at("schema") == "ps2-native-orc-stage-inputs-v1") &&
                (overlay ? json_unsigned(receipt.at("linked_functions")) == lowered :
                    receipt.at("library").is_null() && json_unsigned(receipt.at("linked_functions")) == 0) &&
                lowered > 0 && lowered <= 128u, "invalid cached patch stage receipt");
            const auto& admission = receipt.at("admission");
            const auto& plans = json_object(admission.at("plans"));
            require(!plans.empty() && plans.size() <= 256u, "invalid cached patch owner count");
            t_json result = t_json::object();
            const auto add = [&](const std::string& name, const t_json& expected)
            {
                const auto path = folder / from_utf8(name);
                require_patch_cache_directory(path.parent_path());
                const auto digest = digest_regular_file(path);
                require(digest.size != 0 && expected == digest.sha256, "cached patch stage file differs");
                result[name] = t_json{{"sha256", digest.sha256}, {"size", digest.size}};
            };
            add("patched.elf", inputs.at("patch").at("projected_elf_sha256"));
            add("ir/matched-metadata.json", receipt.at("metadata_sha256"));
            add("admission/inventory.txt", admission.at("inventory_sha256"));
            std::set<std::uint32_t> entries;
            for (const auto& [name, plan] : plans)
            {
                const auto entry = patch_pc(plan.at("entry"));
                const auto owner = "owner-" + hex_word(entry);
                const auto original = "original-" + hex_word(entry);
                require(entry != 0 && (name == owner || name == original) &&
                    plans.contains(owner), "invalid cached patch owner path");
                if (name == owner)
                {
                    require(entries.insert(entry).second, "duplicate cached patch owner");
                }
                const auto prefix = "admission/" + name + "/";
                add(prefix + "plan.txt", plan.at("sha256"));
                if (!overlay || name == original)
                {
                    add(prefix + "module.ll", plan.at("ir_sha256"));
                    require(result.at(prefix + "module.ll").at("size") == plan.at("ir_size") &&
                        json_unsigned(plan.at("ir_size")) <= 16u * 1024u * 1024u,
                        "cached patch IR size differs");
                }
            }
            require(entries.size() == json_unsigned(receipt.at("lowered_functions")),
                "cached patch owner count differs");
            const auto meta = read_manifest(folder / "ir/matched-metadata.json");
            const auto& functions = json_array(meta.at("functions"));
            require(functions.size() == entries.size() &&
                json_unsigned(meta.at("function_count")) == entries.size(),
                "cached patch metadata count differs");
            for (const auto& fn : functions)
            {
                require(entries.erase(patch_pc(fn.at("vaddr"))) == 1 &&
                    json_unsigned(fn.at("unsupported_count")) == 0,
                    "cached patch metadata owner differs");
            }
            require(entries.empty(), "cached patch metadata incomplete");
            if (overlay)
            {
                const std::string extension = patch_library_extension();
                const auto library = "link/game" + extension;
                const auto projected = "native-overlay/projected" + extension;
                require(receipt.at("library") == library && admission.at("library") == projected,
                    "invalid cached projected library path");
                const auto partition = [&](const std::string& prefix, const std::string& metadata_hash,
                    const t_json& batch_hash, const t_json& link_hash, const t_json& library_hash,
                    const t_json& library_size, std::uint64_t count)
                {
                    add(prefix + "batch/native-batch.json", batch_hash);
                    add(prefix + "link/native-link.json", link_hash);
                    const auto batch = read_manifest(folder / from_utf8(prefix + "batch/native-batch.json"));
                    const auto link = read_manifest(folder / from_utf8(prefix + "link/native-link.json"));
                    require(batch.at("schema") == "ps2-native-batch-v1" && json_boolean(batch.at("complete")) &&
                        !json_boolean(batch.at("runtime_launch_allowed")) &&
                        json_array(batch.at("modules")).size() == count &&
                        link.at("schema") == "ps2-experimental-data-link-v2" && json_boolean(link.at("complete")) &&
                        !json_boolean(link.at("runtime_launch_allowed")) &&
                        link.at("metadata_sha256") == metadata_hash && link.at("batch_sha256") == batch_hash &&
                        link.at("library") == "game" + extension &&
                        link.at("library_sha256") == library_hash && link.at("library_size") == library_size &&
                        json_unsigned(link.at("function_count")) == count &&
                        link.at("compiler_sha256") == inputs.at("compiler") &&
                        link.at("target") == batch.at("identity").at("target") &&
                        batch.at("identity").at("emitter_sha256") == inputs.at("emitter") &&
                        batch.at("identity").at("profile") == inputs.at("selection").at("pointer").at("profile"),
                        "cached AOT partition provenance differs");
                };
                partition("", json_text(receipt.at("metadata_sha256")), receipt.at("batch_sha256"),
                    receipt.at("link_sha256"), receipt.at("library_sha256"), receipt.at("library_size"), lowered);
                add(library, receipt.at("library_sha256"));
                add(projected, receipt.at("library_sha256"));
                require(result.at(library).at("size") == receipt.at("library_size") &&
                    result.at(projected).at("size") == receipt.at("library_size"), "cached AOT library size differs");
                const auto paired = plans.size() - lowered;
                require(admission.contains("original_library") == (paired != 0), "cached paired library presence differs");
                if (paired != 0)
                {
                    const auto original = "native-overlay/original" + extension;
                    require(admission.at("original_library") == original &&
                        json_unsigned(admission.at("original_linked_functions")) == paired,
                        "invalid cached original library path or count");
                    add("original-partition/metadata.json", admission.at("original_metadata_sha256"));
                    partition("original-partition/", json_text(admission.at("original_metadata_sha256")),
                        admission.at("original_batch_sha256"), admission.at("original_link_sha256"),
                        admission.at("original_library_sha256"), admission.at("original_library_size"), paired);
                    add(original, admission.at("original_library_sha256"));
                    require(result.at(original).at("size") == admission.at("original_library_size"),
                        "cached original AOT library size differs");
                }
            }
            return result;
        }

        void copy_patch_stage(const std::filesystem::path& source, const std::filesystem::path& target,
            const t_json& files)
        {
            require(std::filesystem::create_directory(target), "patch stage destination exists");
            for (const auto& [name, record] : json_object(files))
            {
                const auto path = target / from_utf8(name);
                std::filesystem::create_directories(path.parent_path());
                require_patch_cache_directory(path.parent_path());
                require(std::filesystem::copy_file(source / from_utf8(name), path), "patch stage copy failed");
                verify_digest(path, record.at("sha256"), record.at("size"));
            }
        }

        const char* patch_stage_schema(const t_json& inputs)
        {
            const auto& schema = inputs.at("schema");
            if (schema == "ps2-native-full-stage-inputs-v1")
            {
                return "ps2-native-full-stage-cache-v1";
            }
            return schema == "ps2-native-aot-stage-inputs-v1" ?
                "ps2-native-aot-stage-cache-v1" : "ps2-native-orc-stage-cache-v1";
        }

        std::optional<t_json> restore_patch_stage(const std::filesystem::path& cache,
            const std::filesystem::path& target, const t_json& inputs)
        {
            if (!std::filesystem::exists(cache) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(cache)))
            {
                return std::nullopt;
            }
            require_patch_cache_directory(cache);
            const auto marker = cache / "manifest.json";
            const auto digest = digest_regular_file(marker);
            const auto manifest = read_manifest(marker);
            const auto schema = patch_stage_schema(inputs);
            require(manifest.at("schema") == schema &&
                manifest.at("inputs") == inputs && manifest.at("key") == patch_cache_key(inputs) &&
                utf8(cache.filename()) == patch_stage_locator(inputs), "patch stage cache identity differs");
            const auto& receipt = manifest.at("receipt");
            const auto files = patch_stage_files(cache, inputs, receipt);
            require(files == manifest.at("files"), "patch stage cache inventory differs");
            copy_patch_stage(cache, target, files);
            require(patch_stage_files(target, inputs, receipt) == files &&
                patch_stage_files(cache, inputs, receipt) == files &&
                digest_regular_file(marker).sha256 == digest.sha256, "patch stage cache changed during restore");
            return patch_stage_receipt(receipt, target, true);
        }

        void publish_patch_stage(const std::filesystem::path& cache,
            const std::filesystem::path& source, const t_json& inputs, const t_json& live_receipt)
        {
            const auto receipt = patch_stage_receipt(live_receipt, source, false);
            const auto files = patch_stage_files(source, inputs, receipt);
            require_patch_cache_directory(cache.parent_path());
            require(utf8(cache.filename()) == patch_stage_locator(inputs), "invalid patch stage locator");
            require(!std::filesystem::exists(cache) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(cache)),
                "patch stage cache publication collision");
            const auto pending = cache.parent_path() / (".pending-" + utf8(cache.filename()));
            require(std::filesystem::create_directory(pending), "patch stage publication pending");
            try
            {
                const auto candidate = pending / "stage";
                copy_patch_stage(source, candidate, files);
                require(patch_stage_files(candidate, inputs, receipt) == files &&
                    patch_stage_files(source, inputs, receipt) == files,
                    "patch stage changed during publication");
                const auto schema = patch_stage_schema(inputs);
                const t_json manifest{{"schema", schema},
                    {"key", patch_cache_key(inputs)}, {"inputs", inputs}, {"receipt", receipt}, {"files", files}};
                std::ofstream output(candidate / "manifest.json", std::ios::binary);
                output << manifest.dump(2) << '\n';
                output.close();
                require(static_cast<bool>(output), "patch stage manifest write failed");
                std::filesystem::rename(candidate, cache);
            }
            catch (...)
            {
                std::error_code ignored;
                std::filesystem::remove_all(pending, ignored);
                throw;
            }
            std::filesystem::remove(pending);
        }

        t_json link_code_patch(const s_code_patch& patch, const std::filesystem::path& original_elf,
            const std::filesystem::path& metadata,
            const std::filesystem::path& recompiler, const std::filesystem::path& source,
            const std::filesystem::path& compiler, const std::filesystem::path& emitter,
            const std::filesystem::path& base, const std::filesystem::path& dest, unsigned profile, unsigned workers,
            bool sparse, bool overlay, bool jit, s_raw_lift_cache* raw_cache)
        {
            const bool partition = overlay || jit;
            const auto before = read_manifest(metadata);
            const auto& old = json_array(before.at("functions"));
            auto affected = sparse ? sparse_patch_owners(patch, before) : std::set<std::uint32_t>{};
            const auto wrappers = wrapper_candidates(patch, before);
            require(std::filesystem::create_directory(dest), "cannot reserve projected patch directory");
            const auto projected = dest / "patched.elf";
            std::ofstream image(projected, std::ios::binary);
            image.write(reinterpret_cast<const char*>(patch.image.data()),
                static_cast<std::streamsize>(patch.image.size()));
            image.close();
            require(static_cast<bool>(image) &&
                patch.receipt.at("projected_elf_sha256") == digest_regular_file(projected).sha256,
                "projected ELF write failed");
            const auto pairs = prepare_table_pairs(patch, before, original_elf, projected, recompiler, dest, raw_cache);
            require(pairs.empty() || jit || overlay, "paired case admission requires a sparse partition");
            const auto regular_count = affected.size();
            require(regular_count + pairs.size() <= 128u, "replacement owner budget exceeded");
            const auto ir = dest / "ir";
            s_process_request request;
            request.executable = std::filesystem::absolute(recompiler).lexically_normal();
            request.working_directory = dest;
            request.log = dest / "recompiler.log";
            request.arguments = {utf8(projected), utf8(ir)};
            if (sparse)
            {
                std::string entries = "--functions=";
                for (const auto pc : affected)
                {
                    if (entries.back() != '=')
                    {
                        entries += ",";
                    }
                    entries += "0x" + hex_word(pc);
                }
                request.arguments.push_back(entries);
            }
            request.timeout_ms = 600000;
            t_json next = before;
            if (!sparse || regular_count != 0)
            {
                const auto result = supervise_process(request);
                require(!result.timed_out && result.exit_code == 0, "projected recompiler failed");
                next = read_manifest(ir / "ee_functions.json");
                const auto expected = sparse ? regular_count : old.size();
                require(json_array(next.at("functions")).size() == expected &&
                    json_unsigned(next.at("function_count")) == expected &&
                    next.at("entry_point") == before.at("entry_point"), "projected discovery differs from original");
            }
            else
            {
                require(std::filesystem::create_directory(ir), "cannot reserve paired metadata directory");
                next["functions"] = t_json::array();
            }
            const auto& functions = json_array(next.at("functions"));
            const auto lowered = sparse ? regular_count + pairs.size() : old.size();
            std::map<std::uint32_t, const t_json*> by_entry;
            for (const auto& fn : functions)
            {
                require(by_entry.emplace(patch_pc(fn.at("vaddr")), &fn).second, "duplicate projected function entry");
            }
            std::set<std::uint32_t> all_words, all_blocks, covered_words, published_blocks;
            std::map<std::uint32_t, std::set<std::uint32_t>> dispatch_additions;
            if (patch.allow_injected || !pairs.empty())
            {
                for (const auto& fn : old)
                {
                    const auto words = instruction_set(fn, "owned_instruction_pcs");
                    const auto blocks = instruction_set(fn, "block_pcs");
                    all_words.insert(words.begin(), words.end());
                    all_blocks.insert(blocks.begin(), blocks.end());
                }
            }
            t_json ordered = t_json::array();
            t_json modules = t_json::array();
            t_ir_paths paths;
            const auto previous = read_manifest(base / "generation.json");
            for (const auto& fn : old)
            {
                const auto entry = patch_pc(fn.at("vaddr"));
                const auto& filename = json_text(fn.at("ir_path"));
                if (sparse && !affected.contains(entry))
                {
                    if (partition)
                    {
                        continue;
                    }
                    const auto leaf = from_utf8(filename);
                    require(leaf == leaf.filename() && leaf.extension() == ".ll",
                        "invalid original IR basename");
                    const auto path = std::filesystem::absolute(metadata).lexically_normal().parent_path() / leaf;
                    require(previous.at("inputs").at("ir_hashes").at(filename) ==
                        digest_regular_file(path).sha256, "unchanged patch IR differs");
                    require(paths.emplace(filename, path).second, "duplicate original patch module");
                    modules.push_back(utf8(path));
                    ordered.push_back(fn);
                    continue;
                }
                auto candidate = *by_entry.at(entry);
                if (sparse)
                {
                    require(json_unsigned(candidate.at("unsupported_count")) == 0,
                        "projected sparse patch owner contains unsupported instructions");
                }
                if (patch.allow_injected)
                {
                    require(candidate.at("vaddr") == fn.at("vaddr") &&
                        candidate.at("host_symbol") == fn.at("host_symbol"),
                        "projected trampoline entry identity differs");
                    const auto added = patch.structure && entry == patch.structure->owner ?
                        certify_split_record(*patch.structure, entry, candidate, all_blocks) :
                        certify_trampoline(patch, fn, candidate, all_words, all_blocks, wrappers);
                    dispatch_additions.emplace(entry, added);
                    const auto words = instruction_set(candidate, "owned_instruction_pcs");
                    const auto blocks = instruction_set(candidate, "block_pcs");
                    covered_words.insert(words.begin(), words.end());
                    for (const auto pc : blocks)
                    {
                        require(published_blocks.insert(pc).second, "patch dispatch additions overlap");
                    }
                }
                else
                {
                    for (const char* key : {"vaddr", "host_symbol", "block_pcs", "owned_instruction_pcs", "insn_count"})
                    {
                        require(candidate.at(key) == fn.at(key), "projected function ownership differs");
                    }
                    if (!pairs.empty())
                    {
                        dispatch_additions.emplace(entry, std::set<std::uint32_t>{});
                        const auto words = instruction_set(candidate, "owned_instruction_pcs");
                        const auto blocks = instruction_set(candidate, "block_pcs");
                        covered_words.insert(words.begin(), words.end());
                        for (const auto pc : blocks)
                        {
                            require(published_blocks.insert(pc).second, "paired partition dispatch overlaps");
                        }
                    }
                }
                const auto raw = from_utf8(json_text(candidate.at("ir_path")));
                const auto path = (raw.is_absolute() ? raw : ir / raw).lexically_normal();
                require(path.parent_path() == ir && path.extension() == ".ll" &&
                    path.filename() == from_utf8(json_text(fn.at("ir_path"))), "projected module name differs");
                (void)digest_regular_file(path);
                candidate["ir_path"] = utf8(path.filename());
                require(paths.emplace(filename, path).second, "duplicate projected patch module");
                modules.push_back(utf8(path));
                ordered.push_back(std::move(candidate));
            }
            if (patch.structure)
            {
                const auto entry = patch.structure->helper;
                auto candidate = *by_entry.at(entry);
                const auto added = certify_split_record(*patch.structure, entry, candidate, all_blocks);
                require(added.contains(entry), "structural helper is not a new dispatch entry");
                dispatch_additions.emplace(entry, added);
                const auto words = instruction_set(candidate, "owned_instruction_pcs");
                const auto blocks = instruction_set(candidate, "block_pcs");
                for (const auto pc : words)
                {
                    require(covered_words.insert(pc).second, "structural helper instruction overlaps");
                }
                for (const auto pc : blocks)
                {
                    require(published_blocks.insert(pc).second, "structural helper dispatch overlaps");
                }
                const auto raw = from_utf8(json_text(candidate.at("ir_path")));
                const auto path = (raw.is_absolute() ? raw : ir / raw).lexically_normal();
                require(path.parent_path() == ir && path.extension() == ".ll", "invalid structural helper IR path");
                (void)digest_regular_file(path);
                const auto filename = utf8(path.filename());
                candidate["ir_path"] = filename;
                require(paths.emplace(filename, path).second, "duplicate structural helper module");
                modules.push_back(utf8(path));
                ordered.push_back(std::move(candidate));
            }
            for (const auto& [entry, calls] : wrappers)
            {
                auto candidate = *by_entry.at(entry);
                const auto added = certify_wrapper(patch, calls, before, candidate, entry, all_words, all_blocks);
                for (const auto pc : added)
                {
                    require(published_blocks.insert(pc).second, "wrapper dispatch overlaps another owner");
                }
                dispatch_additions.emplace(entry, added);
                const auto words = instruction_set(candidate, "owned_instruction_pcs");
                covered_words.insert(words.begin(), words.end());
                const auto raw = from_utf8(json_text(candidate.at("ir_path")));
                const auto path = (raw.is_absolute() ? raw : ir / raw).lexically_normal();
                require(path.parent_path() == ir && path.extension() == ".ll", "invalid wrapper IR path");
                (void)digest_regular_file(path);
                const auto filename = utf8(path.filename());
                candidate["ir_path"] = filename;
                require(paths.emplace(filename, path).second, "duplicate wrapper patch module");
                modules.push_back(utf8(path));
                ordered.push_back(std::move(candidate));
            }
            for (const auto& [entry, pair] : pairs)
            {
                require(affected.insert(entry).second, "paired root overlaps another replacement");
                for (const auto pc : pair.blocks)
                {
                    require(published_blocks.insert(pc).second, "paired dispatch overlaps another replacement");
                }
                dispatch_additions.emplace(entry, pair.blocks);
                const auto words = instruction_set(pair.projected.function, "owned_instruction_pcs");
                covered_words.insert(words.begin(), words.end());
                auto candidate = pair.projected.function;
                if (overlay)
                {
                    candidate["block_pcs"] = pair.blocks;
                }
                const auto filename = utf8(pair.projected.module.filename());
                candidate["ir_path"] = filename;
                require(paths.emplace(filename, pair.projected.module).second, "duplicate paired patch module");
                modules.push_back(utf8(pair.projected.module));
                ordered.push_back(std::move(candidate));
            }
            std::map<std::uint32_t, std::uint32_t> retired;
            if (patch.structure)
            {
                for (const auto pc : patch.structure->borrowed)
                {
                    require(covered_words.contains(pc), "structural borrowed tail was not lifted");
                }
                for (const auto pc : patch.structure->padding)
                {
                    require(!covered_words.contains(pc) && !published_blocks.contains(pc),
                        "structural padding is still executable");
                    covered_words.insert(pc);
                }
                for (const auto pc : patch.structure->original_blocks)
                {
                    if (!published_blocks.contains(pc))
                    {
                        require(pc != patch.structure->owner, "structural rewrite retires original entry");
                        retired.emplace(pc, patch.structure->owner);
                    }
                }
            }
            if (patch.allow_injected || !pairs.empty())
            {
                for (const auto& [pc, row] : patch.rows)
                {
                    if (patch.file_data.contains(pc))
                    {
                        require(!all_words.contains(pc) && !all_blocks.contains(pc) &&
                            !covered_words.contains(pc) && !published_blocks.contains(pc),
                            "file-backed data overlaps instruction or dispatch ownership");
                    }
                    else
                    {
                        require((row.original == row.projected && all_words.contains(pc)) ||
                            covered_words.contains(pc), "patch includes uncovered instruction words");
                    }
                }
            }
            if (sparse)
            {
                next = before;
                next["elf"] = "../patched.elf";
            }
            next["functions"] = ordered;
            if (partition)
            {
                next["entry_point"] = *affected.begin();
                next["function_count"] = ordered.size();
                next["functions_discovered"] = ordered.size();
            }
            const auto normalized = ir / "matched-metadata.json";
            std::ofstream meta(normalized, std::ios::binary);
            meta << next.dump(2) << '\n';
            meta.close();
            require(static_cast<bool>(meta), "projected metadata write failed");
            const auto manifest = dest / "inputs.json";
            std::ofstream inputs(manifest, std::ios::binary);
            inputs << modules.dump(2) << '\n';
            inputs.close();
            require(static_cast<bool>(inputs), "projected input list write failed");
            t_json admission = nullptr;
            if (partition)
            {
                const auto stage = dest / "admission";
                require(std::filesystem::create_directory(stage), "cannot reserve patch admission directory");
                const bool structural = patch.structure.has_value();
                const bool file_data = !patch.file_data.empty();
                const bool paired = !pairs.empty();
                const bool expanded = structural || file_data || paired || std::any_of(dispatch_additions.begin(), dispatch_additions.end(),
                    [](const auto& item)
                    {
                        return !item.second.empty();
                    });
                std::string inventory = structural ? "EE_PATCH_JIT_V5\n" :
                    file_data ? "EE_PATCH_JIT_V4\n" : paired ? "EE_PATCH_JIT_V3\n" :
                    expanded ? "EE_PATCH_JIT_V2\n" : "EE_PATCH_JIT_V1\n";
                inventory += std::to_string(affected.size()) + "\n";
                t_json plans = t_json::object();
                // The original recompiler JSON has been replaced by this
                // point. Use an owning index of the validated ordered rows.
                std::map<std::uint32_t, const t_json*> admitted;
                for (const auto& fn : ordered)
                {
                    require(admitted.emplace(patch_pc(fn.at("vaddr")), &fn).second,
                        "duplicate admission entry");
                }
                for (const auto entry : affected)
                {
                    inventory += std::to_string(entry);
                    if (expanded)
                    {
                        const auto& added = dispatch_additions.at(entry);
                        const auto original_owner = wrappers.contains(entry) || pairs.contains(entry) ? 0u :
                            patch.structure && entry == patch.structure->helper ? patch.structure->owner : entry;
                        inventory += " " + std::to_string(original_owner) + " " + std::to_string(added.size());
                        for (const auto pc : added)
                        {
                            inventory += " " + std::to_string(pc);
                        }
                    }
                    if (file_data || paired || structural)
                    {
                        inventory += pairs.contains(entry) ? " 1" : " 0";
                    }
                    inventory += "\n";
                    const auto& fn = *admitted.at(entry);
                    std::set<std::uint32_t> words, blocks;
                    for (const auto& value : json_array(fn.at("owned_instruction_pcs")))
                    {
                        require(words.insert(patch_pc(value)).second, "duplicate overlay instruction");
                    }
                    for (const auto& value : json_array(fn.at("block_pcs")))
                    {
                        const auto pc = patch_pc(value);
                        require(words.contains(pc) && blocks.insert(pc).second, "invalid overlay block");
                    }
                    if (wrappers.contains(entry) || pairs.contains(entry))
                    {
                        // Keep the full lifted callee in the IR/word plan,
                        // but never publish its existing AOT dispatch PCs.
                        blocks = dispatch_additions.at(entry);
                    }
                    const auto symbol = "ee_fn_" + hex_word(entry);
                    require(entry != 0 && blocks.contains(entry) && words.size() <= 65536 &&
                        fn.at("host_symbol") == symbol, "invalid overlay plan identity");
                    std::vector<s_patch_write> reads;
                    for (const auto pc : words)
                    {
                        reads.push_back({1, pc, 0, 0, 4});
                    }
                    const auto rows = analyze_projection(patch.image, reads);
                    std::string body = "EE_JIT_V1\n" + std::to_string(entry) + " " +
                        std::to_string(words.size()) + " " + std::to_string(blocks.size()) + " " + symbol + "\n";
                    for (const auto& row : rows)
                    {
                        require(row.status == "file_backed" && row.executable, "overlay instruction is not executable");
                        body += std::to_string(row.write.address) + " " + std::to_string(row.old_word) + "\n";
                    }
                    for (const auto pc : blocks)
                    {
                        body += std::to_string(pc) + "\n";
                    }
                    const auto owner = "owner-" + hex_word(entry);
                    require(std::filesystem::create_directory(stage / owner), "overlay owner folder exists");
                    const auto plan = stage / owner / "plan.txt";
                    std::ofstream output(plan, std::ios::binary);
                    output << body;
                    output.close();
                    require(static_cast<bool>(output), "overlay plan write failed");
                    plans[owner] = t_json{{"entry", entry}, {"sha256", digest_regular_file(plan).sha256}};
                    if (jit)
                    {
                        const auto& module = paths.at(json_text(fn.at("ir_path")));
                        const auto digest = digest_regular_file(module);
                        require(digest.size > 0 && digest.size <= 16u * 1024u * 1024u,
                            "JIT owner IR size exceeds bridge limits");
                        const auto target = stage / owner / "module.ll";
                        require(std::filesystem::copy_file(module, target), "JIT owner IR copy failed");
                        verify_digest(target, t_json(digest.sha256), t_json(digest.size));
                        plans[owner]["ir_sha256"] = digest.sha256;
                        plans[owner]["ir_size"] = digest.size;
                    }
                    if (pairs.contains(entry))
                    {
                        const auto& pair = pairs.at(entry);
                        const auto original_name = "original-" + hex_word(entry);
                        const auto original_folder = stage / original_name;
                        require(std::filesystem::create_directory(original_folder), "paired original folder exists");
                        const auto original_words = analyze_projection(read_elf_bytes(original_elf), reads);
                        std::string original_body = "EE_JIT_V1\n" + std::to_string(entry) + " " +
                            std::to_string(words.size()) + " " + std::to_string(blocks.size()) + " " + symbol + "\n";
                        for (const auto& row : original_words)
                        {
                            require(row.status == "file_backed" && row.executable, "original paired word is not executable");
                            original_body += std::to_string(row.write.address) + " " + std::to_string(row.old_word) + "\n";
                        }
                        for (const auto pc : blocks)
                        {
                            original_body += std::to_string(pc) + "\n";
                        }
                        const auto original_plan = original_folder / "plan.txt";
                        std::ofstream original_output(original_plan, std::ios::binary);
                        original_output << original_body;
                        original_output.close();
                        require(static_cast<bool>(original_output), "paired original plan write failed");
                        const auto digest = digest_regular_file(pair.original.module);
                        require(digest.size > 0 && digest.size <= 16u * 1024u * 1024u,
                            "paired original IR size exceeds bridge limits");
                        const auto target = original_folder / "module.ll";
                        require(std::filesystem::copy_file(pair.original.module, target), "paired original IR copy failed");
                        verify_digest(target, t_json(digest.sha256), t_json(digest.size));
                        plans[original_name] = t_json{{"entry", entry},
                            {"sha256", digest_regular_file(original_plan).sha256},
                            {"ir_sha256", digest.sha256}, {"ir_size", digest.size}};
                    }
                }
                if (file_data || structural)
                {
                    inventory += std::to_string(patch.file_data.size()) + "\n";
                    for (const auto pc : patch.file_data)
                    {
                        inventory += std::to_string(pc) + "\n";
                    }
                }
                if (structural)
                {
                    inventory += std::to_string(retired.size()) + "\n";
                    for (const auto& [pc, owner] : retired)
                    {
                        inventory += std::to_string(pc) + " " + std::to_string(owner) + "\n";
                    }
                    inventory += std::to_string(patch.structure->padding.size()) + "\n";
                    for (const auto pc : patch.structure->padding)
                    {
                        inventory += std::to_string(pc) + "\n";
                    }
                }
                const auto file = stage / "inventory.txt";
                std::ofstream output(file, std::ios::binary);
                output << inventory;
                output.close();
                require(static_cast<bool>(output), "overlay inventory write failed");
                admission = t_json{{"inventory_sha256", digest_regular_file(file).sha256},
                    {"plans", plans}};
            }
            if (jit)
            {
                require(patch.receipt.at("projected_elf_sha256") == digest_regular_file(projected).sha256 &&
                    patch.receipt.at("metadata_sha256") == digest_regular_file(metadata).sha256,
                    "JIT patch inputs changed");
                return t_json{{"library", nullptr}, {"metadata_sha256", digest_regular_file(normalized).sha256},
                    {"sparse_lowering", true}, {"lowered_functions", lowered}, {"total_functions", old.size()},
                    {"overlay", false}, {"jit", true}, {"linked_functions", 0u}, {"admission", admission}};
            }
            const auto batch_dir = dest / "batch";
            const auto batch = emit_native_batch(manifest, batch_dir, emitter, profile, workers,
                s_previous_batch{base / "batch", json_text(previous.at("batch_sha256"))});
            const auto batch_hash = digest_regular_file(batch_dir / "native-batch.json").sha256;
            require(!sparse || overlay || json_unsigned(batch.at("reused_objects")) >= old.size() - lowered,
                "sparse patch did not reuse unchanged guest objects");
            const auto linked = execute_data_link(normalized, batch_dir, batch_hash, source, compiler,
                dest / "link", s_previous_batch{base / "link", json_text(previous.at("link_sha256"))}, paths);
            require(patch.receipt.at("projected_elf_sha256") == digest_regular_file(projected).sha256 &&
                patch.receipt.at("metadata_sha256") == digest_regular_file(metadata).sha256 &&
                linked.at("metadata_sha256") == digest_regular_file(normalized).sha256,
                "projected link inputs changed");
            const auto library = dest / "link" / from_utf8(json_text(linked.at("library")));
            verify_digest(library, linked.at("library_sha256"), linked.at("library_size"));
            if (overlay)
            {
                const auto native = dest / "native-overlay";
                require(std::filesystem::create_directory(native), "cannot reserve overlay library directory");
                const auto overlay_library = native / (std::string("projected") + utf8(library.extension()));
                require(std::filesystem::copy_file(library, overlay_library), "overlay library copy failed");
                verify_digest(overlay_library, linked.at("library_sha256"), linked.at("library_size"));
                admission["library"] = utf8(overlay_library);
                if (!pairs.empty())
                {
                    // The original partition contains only certified paired
                    // roots, not unchanged whole-game AOT functions.
                    const auto original_dest = dest / "original-partition";
                    require(std::filesystem::create_directory(original_dest), "original partition exists");
                    t_json original_meta = before;
                    t_json original_functions = t_json::array();
                    t_json original_modules = t_json::array();
                    t_ir_paths original_paths;
                    for (const auto& [entry, pair] : pairs)
                    {
                        auto fn = pair.original.function;
                        const auto filename = utf8(pair.original.module.filename());
                        fn["ir_path"] = filename;
                        fn["block_pcs"] = pair.blocks;
                        require(original_paths.emplace(filename, pair.original.module).second,
                            "duplicate original paired module");
                        original_modules.push_back(utf8(pair.original.module));
                        original_functions.push_back(std::move(fn));
                    }
                    original_meta["entry_point"] = pairs.begin()->first;
                    original_meta["function_count"] = original_functions.size();
                    original_meta["functions_discovered"] = original_functions.size();
                    original_meta["functions"] = original_functions;
                    const auto original_metadata = original_dest / "metadata.json";
                    const auto original_manifest = original_dest / "inputs.json";
                    const auto write_json = [](const std::filesystem::path& path, const t_json& value)
                    {
                        std::ofstream output(path, std::ios::binary);
                        output << value.dump(2) << '\n';
                        output.close();
                        require(static_cast<bool>(output), "original partition manifest write failed");
                    };
                    write_json(original_metadata, original_meta);
                    write_json(original_manifest, original_modules);
                    const auto original_batch = original_dest / "batch";
                    (void)emit_native_batch(original_manifest, original_batch, emitter, profile, workers,
                        s_previous_batch{base / "batch", json_text(previous.at("batch_sha256"))});
                    const auto original_batch_hash = digest_regular_file(original_batch / "native-batch.json").sha256;
                    const auto original_link_dir = original_dest / "link";
                    const auto original_link = execute_data_link(original_metadata, original_batch,
                        original_batch_hash, source, compiler, original_link_dir,
                        s_previous_batch{base / "link", json_text(previous.at("link_sha256"))}, original_paths);
                    const auto original_library = original_link_dir /
                        from_utf8(json_text(original_link.at("library")));
                    verify_digest(original_library, original_link.at("library_sha256"), original_link.at("library_size"));
                    const auto published = native / (std::string("original") + utf8(original_library.extension()));
                    require(std::filesystem::copy_file(original_library, published), "original overlay copy failed");
                    verify_digest(published, original_link.at("library_sha256"), original_link.at("library_size"));
                    admission["original_library"] = utf8(published);
                    admission["original_library_sha256"] = original_link.at("library_sha256");
                    admission["original_library_size"] = original_link.at("library_size");
                    admission["original_metadata_sha256"] = digest_regular_file(original_metadata).sha256;
                    admission["original_batch_sha256"] = original_batch_hash;
                    admission["original_link_sha256"] = digest_regular_file(original_link_dir / "native-link.json").sha256;
                    admission["original_linked_functions"] = pairs.size();
                }
            }
            return t_json{{"library", utf8(library)}, {"library_sha256", linked.at("library_sha256")},
                {"library_size", linked.at("library_size")}, {"batch_sha256", batch_hash},
                {"metadata_sha256", linked.at("metadata_sha256")},
                {"sparse_lowering", sparse}, {"lowered_functions", lowered}, {"total_functions", old.size()},
                {"overlay", overlay}, {"jit", false}, {"linked_functions", ordered.size()}, {"admission", admission},
                {"link_sha256", digest_regular_file(dest / "link/native-link.json").sha256},
                {"reused_guest_objects", batch.at("reused_objects")},
                {"reused_runtime_objects", linked.at("reused_runtime_objects")}};
        }
    }

    t_json run_active_generation(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile,
        const std::filesystem::path& runner, std::string_view runner_sha256,
        const std::filesystem::path& session, std::uint32_t max_dispatches, std::uint32_t timeout_ms,
        unsigned miss_budget, unsigned workers, bool persist_discovery,
        const std::optional<s_data_patch_selection>& data_patch, bool executable_patch,
        const std::optional<s_data_patch_selection>& combined_ram, bool sparse_patch, bool overlay_patch,
        const std::optional<s_orc_bridge>& orc_bridge, bool live_groups,
        const std::vector<std::uint32_t>& diagnostic_masks,
        const std::optional<s_native_replay_request>& replay, bool stream_output,
        const std::optional<t_json>& expected_selection,
        const std::optional<s_direct_preparation_request>& direct,
        t_json* deferred_preparation)
    {
        require(!deferred_preparation || (replay && !direct && !expected_selection && !persist_discovery),
            "deferred preparation requires single Full replay");
        require(!stream_output || replay.has_value() || direct.has_value(),
            "streaming requires typed native replay or Direct game");
        require(!direct || (!replay && !data_patch && !combined_ram && !executable_patch &&
            !sparse_patch && !overlay_patch && !orc_bridge && !live_groups && expected_selection),
            "Direct game requires a fixed authenticated unpatched generation");
        require((!live_groups && diagnostic_masks.empty()) ||
            (live_groups && (orc_bridge || overlay_patch) && data_patch && executable_patch && miss_budget == 0 &&
                !persist_discovery && diagnostic_masks.size() <= 64u), "incompatible live group session");
        require(!orc_bridge || (sparse_patch && !overlay_patch), "ORC requires isolated sparse patch preparation");
        const auto bridge = orc_bridge ? std::filesystem::absolute(orc_bridge->library).lexically_normal() : std::filesystem::path{};
        if (orc_bridge)
        {
            require(valid_sha256(orc_bridge->sha256) && digest_regular_file(bridge).sha256 == orc_bridge->sha256,
                "ORC bridge digest differs");
        }
        require(!overlay_patch || sparse_patch, "overlay requires sparse lowering");
        require(!sparse_patch || executable_patch, "sparse preparation requires executable selection");
        require(!overlay_patch || !combined_ram, "sparse AOT overlay requires isolated executable selection");
        require(!data_patch || (!persist_discovery && (miss_budget == 0 || orc_bridge)),
            "patched discovery requires ORC and forbids AOT append publication");
        require(!combined_ram || (data_patch && executable_patch), "combined patch requires executable selection");
        const bool mixed = data_patch && data_patch->partition_mixed;
        require((!combined_ram || combined_ram->partition_mixed == mixed) &&
            (!mixed || (replay && combined_ram && orc_bridge && !overlay_patch && !live_groups)),
            "mixed partition requires restart-only combined Hybrid JIT replay");
        require(miss_budget <= 128 && workers >= 1 && workers <= 64, "invalid experimental live expansion limits");
        require(max_dispatches > 0 && (replay || direct || max_dispatches <= 1000000000u) &&
            timeout_ms > 0 && timeout_ms <= 86400000u, "bounded session limits required");
        const auto executable = std::filesystem::absolute(runner).lexically_normal();
        require(valid_sha256(runner_sha256) &&
            digest_regular_file(executable).sha256 == runner_sha256, "runner digest differs");
        const auto dest = std::filesystem::absolute(session).lexically_normal();
        require(std::filesystem::is_directory(dest.parent_path()) &&
            std::filesystem::canonical(dest.parent_path()) == dest.parent_path() &&
            !std::filesystem::exists(dest) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(dest)),
            "session directory must be fresh");
        const c_file_lock ir_lock(shared_ir_lock_path(metadata));
        const auto cache = std::filesystem::absolute(directory).lexically_normal();
        require(std::filesystem::is_directory(cache) && std::filesystem::canonical(cache) == cache,
            "native generation cache must be an ordinary existing directory");
        const c_file_lock pointer_lock(cache / ".native-active.lock");
        t_json session_inputs;
        if (deferred_preparation)
        {
            const auto& prepared = *deferred_preparation;
            require(prepared.at("schema") == "ps2-native-disc-preparation-v1" &&
                json_boolean(prepared.at("generation_hit")) && json_boolean(prepared.at("ir_hit")) &&
                prepared.at("selection").is_null() && prepared.at("known_manifest").is_null() &&
                prepared.at("recovery").is_null() && !json_boolean(prepared.at("runtime_launch_allowed")) &&
                prepared.at("elf") == utf8(std::filesystem::canonical(elf)) &&
                prepared.at("metadata") == utf8(std::filesystem::absolute(metadata).lexically_normal()) &&
                prepared.at("cache") == utf8(cache) &&
                prepared.at("deferred_pointer_sha256") == digest_regular_file(cache / "native-active.json").sha256,
                "deferred native preparation changed before admission");
            if (stream_output)
            {
                std::cout << "Native backend: Authenticating native generation" << std::endl;
            }
        }
        // Always perform fresh complete authentication. Deferred preparation
        // cannot supply a verified inventory, skip checks, or launch a library.
        const auto selection = select_native_generation_locked(elf, metadata, recompiler,
            source, tools, compiler, emitter, cache, profile, {}, stream_output, &session_inputs, nullptr, true);
        require(!expected_selection || selection == *expected_selection,
            "active generation differs from previous probe publication");
        const auto library = from_utf8(json_text(selection.at("library")));
        const auto executable_elf = std::filesystem::canonical(elf);
        const auto elf_hash = digest_regular_file(executable_elf).sha256;
        const auto active_hash = digest_regular_file(cache / "native-active.json").sha256;
        const auto direct_plan = direct ? std::optional<t_json>(plan_direct_preparation_session(*direct, dest)) : std::nullopt;
        if (direct_plan)
        {
            require(!json_boolean(direct_plan->at("link_only")) &&
                from_utf8(json_text(direct_plan->at("elf"))) == executable_elf &&
                json_unsigned(direct_plan->at("profile")) == profile &&
                json_unsigned(direct_plan->at("workers")) == workers &&
                json_unsigned(direct_plan->at("max_dispatches")) == max_dispatches &&
                json_unsigned(direct_plan->at("timeout_ms")) == timeout_ms &&
                json_unsigned(direct_plan->at("miss_budget")) == miss_budget &&
                persist_discovery == (miss_budget != 0),
                "Direct game preparation differs");
        }
        const auto replay_plan = replay ? std::optional<s_native_replay_plan>(
            plan_native_replay(*replay, dest)) : std::nullopt;
        if (replay_plan)
        {
            require(!replay_plan->automatic_pending && !replay_plan->recover,
                "unresolved Automatic or recovery plan cannot execute guest code");
            require(!replay_plan->matched || (miss_budget == 0 && !persist_discovery && expected_selection.has_value()),
                "matched replay requires a fixed authenticated generation and no discovery");
            require(replay_plan->elf == executable_elf && replay_plan->max_dispatches == max_dispatches &&
                replay_plan->timeout_ms == timeout_ms, "native replay preparation differs");
            require(persist_discovery == replay_plan->quick_probe &&
                (!replay_plan->quick_probe || miss_budget <= replay_plan->probe_miss_limit),
                "native replay discovery publication or budget differs");
            const auto& selected = replay_plan->patch;
            if (selected)
            {
                require(data_patch && *data_patch == selected->primary && combined_ram == selected->ram &&
                    executable_patch == selected->executable &&
                    sparse_patch == (selected->executable && selected->mode != "authenticated") &&
                    overlay_patch == selected->overlay && live_groups == selected->live &&
                    (orc_bridge ? (bridge == selected->bridge && orc_bridge->sha256 == selected->bridge_sha256) :
                        selected->bridge.empty()), "native replay patch plan differs");
            }
            else
            {
                require(!data_patch && !combined_ram && !executable_patch && !sparse_patch &&
                    !overlay_patch && !orc_bridge && !live_groups, "unexpected native replay patch");
            }
        }
        if (deferred_preparation)
        {
            auto& prepared = *deferred_preparation;
            require(replay_plan && !replay_plan->matched && !replay_plan->quick_probe &&
                prepared.at("deferred_pointer_sha256") == active_hash,
                "deferred Full replay admission differs");
            const auto layout = inspect_game_layout(replay->session.workspace, executable_elf);
            require(prepared.at("game") == layout.identity.key &&
                prepared.at("elf_identity") == parse_json(identity_json(layout.identity)),
                "deferred replay game identity differs");
            prepared["known_manifest"] = archive_native_inventory(layout,
                std::filesystem::absolute(metadata).lexically_normal(), session_inputs);
            prepared["selection"] = selection;
            prepared.erase("deferred_pointer_sha256");
            if (stream_output)
            {
                std::cout << "Native backend: Native library ready" << std::endl;
            }
        }
        const bool unpatched_orc = replay_plan && !replay_plan->orc_bridge.empty();
        require(!unpatched_orc || (!data_patch && !orc_bridge && !live_groups && !persist_discovery && miss_budget > 0),
            "unpatched ORC requires isolated bounded discovery");
        const auto effective_bridge = unpatched_orc ? replay_plan->orc_bridge : bridge;
        const std::string effective_bridge_hash = unpatched_orc ? replay_plan->orc_bridge_sha256 :
            orc_bridge ? orc_bridge->sha256 : std::string{};
        const bool full_stage = replay_plan && replay_plan->patch &&
            replay_plan->patch->mode == "authenticated" && executable_patch;
        require(!executable_patch || data_patch.has_value(), "missing executable patch selection");
        if (combined_ram)
        {
            require(combined_ram->sha256 == data_patch->sha256 &&
                std::filesystem::canonical(combined_ram->directory) ==
                std::filesystem::canonical(data_patch->directory), "combined PNACH source differs");
            const auto catalogue = inspect_catalogue(executable_elf, data_patch->directory);
            require(catalogue && catalogue->patch.sha256 == data_patch->sha256,
                "combined catalogue differs");
            auto groups = data_patch->groups;
            if (mixed)
            {
                // The two arms may share names only for genuinely mixed
                // groups. Validate the full original selection before
                // normalizing or preparing either arm independently.
                const auto code_preview = preview_selection(*catalogue, data_patch->groups);
                const auto ram_preview = preview_selection(*catalogue, combined_ram->groups);
                std::vector<std::string> shared, pure_ram;
                for (std::size_t i = 0; i < catalogue->patch.groups.size(); ++i)
                {
                    const auto& name = catalogue->patch.groups[i].name;
                    const bool in_code = std::find(code_preview.groups.begin(), code_preview.groups.end(), name) !=
                        code_preview.groups.end();
                    const bool in_ram = std::find(ram_preview.groups.begin(), ram_preview.groups.end(), name) !=
                        ram_preview.groups.end();
                    if (!in_code && !in_ram)
                    {
                        continue;
                    }
                    const auto& kind = catalogue->kinds.at(i);
                    require((kind == "mixed" && in_code && in_ram) ||
                        (kind == "executable" && in_code && !in_ram) ||
                        (kind == "ram" && in_ram && !in_code), "mixed selection arm membership differs");
                    if (in_code && in_ram)
                    {
                        shared.push_back(name);
                    }
                    else if (in_ram)
                    {
                        pure_ram.push_back(name);
                        groups.push_back(name);
                    }
                }
                (void)preview_selection(*catalogue, groups);
                const auto partition = partition_mixed_selection(read_elf_bytes(executable_elf),
                    catalogue->patch, code_preview.groups, pure_ram);
                require(!shared.empty() && partition.mixed == shared && !partition.ram.empty(),
                    "mixed selection coverage differs");
            }
            else
            {
                groups.insert(groups.end(), combined_ram->groups.begin(), combined_ram->groups.end());
                (void)preview_selection(*catalogue, groups);
            }
        }
        const auto ram_patch = combined_ram ?
            prepare_data_patch(executable_elf, metadata, *combined_ram) : t_json(nullptr);
        const auto code = executable_patch ? std::optional<s_code_patch>(
            prepare_code_patch(executable_elf, metadata, *data_patch, tools,
                        overlay_patch || orc_bridge.has_value(), orc_bridge.has_value(),
                        overlay_patch || orc_bridge.has_value())) : std::nullopt;
        const auto scheduled_code = replay_plan && replay_plan->patch ?
            replay_plan->patch->code_toggle_fields : std::vector<std::uint32_t>{};
        const auto scheduled_ram = replay_plan && replay_plan->patch ?
            replay_plan->patch->ram_toggle_fields : std::vector<std::uint32_t>{};
        if (!scheduled_code.empty() || !scheduled_ram.empty())
        {
            require(!mixed && !live_groups && miss_budget == 0 && code && (orc_bridge || overlay_patch),
                "scheduled toggles require isolated patch execution without discovery");
        }
        if (live_groups || !scheduled_code.empty())
        {
            require(code && code->file_data.empty() && !code->structure,
                "file-backed or structural patch requires restart");
        }
        if (!scheduled_code.empty())
        {
            require(!combined_ram && scheduled_ram.empty(), "scheduled executable toggling requires isolated code");
            for (const auto& [pc, row] : code->rows)
            {
                (void)pc;
                const auto opcode = row.original >> 26;
                require(row.timing == 1 && (row.original == row.projected ||
                    ((row.original >> 16) == (row.projected >> 16) &&
                    (opcode == 9u || opcode == 13u || opcode == 15u))),
                    "scheduled toggle requires reversible immediate-only executable writes");
            }
        }
        if (!scheduled_ram.empty())
        {
            require(combined_ram.has_value(), "scheduled RAM toggling requires an authenticated RAM plan");
        }
        if (sparse_patch)
        {
            (void)sparse_patch_owners(*code, read_manifest(metadata));
        }
        const auto patch = code ? code->receipt :
            data_patch ? prepare_data_patch(executable_elf, metadata, *data_patch) : t_json(nullptr);
        require(std::filesystem::create_directory(dest), "session directory appeared");
        s_process_request request;
        request.executable = executable;
        request.working_directory = dest;
        request.log = dest / "runner.log";
        request.relay_output = stream_output;
        const auto report = dest / "runner-report.json";
        request.arguments = {utf8(executable_elf), utf8(library),
            "--max-dispatches=" + std::to_string(max_dispatches),
            "--loop-budget=0", "--loop-yield-resumes=0", "--memcard-discard-writes",
            "--report=" + utf8(report)};
        if (replay_plan)
        {
            request.arguments = {utf8(executable_elf), utf8(library)};
            request.arguments.insert(request.arguments.end(), replay_plan->arguments.begin(),
                replay_plan->arguments.end());
        }
        if (direct_plan)
        {
            request.working_directory = std::filesystem::canonical(direct->workspace);
            request.arguments = {utf8(executable_elf), utf8(library)};
            for (const auto& argument : json_array(direct_plan->at("session_arguments")))
            {
                request.arguments.push_back(json_text(argument));
            }
        }
        const auto patch_plan = dest / (code ? "code-vsync.txt" : "data-vsync.txt");
        t_json projected_link = nullptr;
        t_json stage_inputs = nullptr;
        std::filesystem::path stage_cache;
        bool stage_cache_hit = false;
        s_raw_lift_cache raw_cache;
        std::filesystem::path object_cache;
        const auto ram_plan = dest / "data-vsync.txt";
        const auto validate_combined = [&]()
        {
            if (combined_ram)
            {
                require(prepare_data_patch(executable_elf, metadata, *combined_ram) == ram_patch,
                    "combined RAM source differs");
                const auto catalogue = inspect_catalogue(executable_elf, combined_ram->directory);
                require(catalogue && catalogue->patch.sha256 == combined_ram->sha256,
                    "combined RAM catalogue differs");
                const auto writes = select_ram_patch_writes(executable_elf, *catalogue, *combined_ram);
                const auto projected = dest / "projected/patched.elf";
                const auto projected_meta = dest / "projected/ir/matched-metadata.json";
                require(patch.at("projected_elf_sha256") == digest_regular_file(projected).sha256 &&
                    projected_link.at("metadata_sha256") == digest_regular_file(projected_meta).sha256,
                    "combined projected identity differs");
                validate_data_patch_writes(projected, projected_meta, writes);
            }
        };
        if (data_patch)
        {
            std::ofstream plan(patch_plan, std::ios::binary);
            plan << json_text(patch.at("plan"));
            plan.close();
            require(static_cast<bool>(plan) &&
                patch.at("plan_sha256") == digest_regular_file(patch_plan).sha256 &&
                (code ? prepare_code_patch(executable_elf, metadata, *data_patch, tools,
                        overlay_patch || orc_bridge.has_value(), orc_bridge.has_value(),
                        overlay_patch || orc_bridge.has_value()).receipt :
                    prepare_data_patch(executable_elf, metadata, *data_patch)) == patch,
                "RAM patch plan changed");
            if (stream_output)
            {
                std::cout << "Native backend: Preparing authenticated patch selection" << std::endl;
            }
            if (!replay_plan)
            {
                request.arguments.insert(request.arguments.end(),
                    {"--hle-startup", "--ee-clock=reference-compat", "--kseg-ram"});
            }
            request.arguments.push_back(std::string(code ? "--patch-vsync-plan=" : "--patch-data-vsync-plan=") +
                utf8(patch_plan));
            if (code)
            {
                const auto base = cache / from_utf8(json_text(selection.at("pointer").at("generation")));
                if ((orc_bridge || overlay_patch) && !code->tables.empty())
                {
                    raw_cache.root = cache / "patch-raw-lifts";
                    std::filesystem::create_directory(raw_cache.root);
                    require_patch_cache_directory(raw_cache.root);
                    raw_cache.lowering = t_json{{"generation", selection.at("pointer").at("generation_sha256")},
                        {"recompiler", digest_regular_file(recompiler).sha256},
                        {"backend", digest_regular_file(emitter).sha256}};
                }
                if (orc_bridge || overlay_patch || full_stage)
                {
                    const auto stage_root = cache / (full_stage ? "patch-full-stages" :
                        overlay_patch ? "patch-aot-stages" : "patch-orc-stages");
                    std::filesystem::create_directory(stage_root);
                    require_patch_cache_directory(stage_root);
                    const auto policy = tools.parent_path() / "common";
                    stage_inputs = t_json{{"schema", full_stage ? "ps2-native-full-stage-inputs-v1" :
                        overlay_patch ? "ps2-native-aot-stage-inputs-v1" : "ps2-native-orc-stage-inputs-v1"},
                        {"patch", patch}, {"selection", selection}, {"recompiler", digest_regular_file(recompiler).sha256},
                        {"emitter", digest_regular_file(emitter).sha256},
                        {"compiler", digest_regular_file(std::filesystem::canonical(compiler)).sha256},
                        {"bridge", orc_bridge ? t_json(orc_bridge->sha256) : t_json(nullptr)},
                        {"runner", runner_sha256}, {"data_policy", digest_regular_file(policy / "ps2_patch_data_words.json").sha256},
                        {"structure_policy", digest_regular_file(policy / "ps2_patch_structural_rewrites.json").sha256}};
                    stage_cache = stage_root / patch_stage_locator(stage_inputs);
                    const auto restored = restore_patch_stage(stage_cache, dest / "projected", stage_inputs);
                    if (restored)
                    {
                        projected_link = *restored;
                        stage_cache_hit = true;
                    }
                }
                if (!stage_cache_hit)
                {
                    require(!full_stage || replay_plan->patch->prepare_missing,
                        "no native authenticated full pair; enable Prepare missing pair");
                    projected_link = link_code_patch(*code, executable_elf, metadata, recompiler, source, compiler, emitter,
                        base, dest / "projected", profile, workers, sparse_patch, overlay_patch, orc_bridge.has_value(),
                        raw_cache.root.empty() ? nullptr : &raw_cache);
                }
                // The opening admission authenticated the baseline under
                // both locks, which are still held. Patch preparation only
                // writes private projected artifacts. Reuse the opening
                // source inventory for the link-plan comparison, but keep
                // full object hashing and fresh closing source verification
                // after the external tools, before guest execution.
                require(select_native_generation_locked(elf, metadata, recompiler, source, tools,
                    compiler, emitter, cache, profile, {}, stream_output, nullptr, &session_inputs) == selection &&
                    prepare_code_patch(executable_elf, metadata, *data_patch, tools,
                        overlay_patch || orc_bridge.has_value(), orc_bridge.has_value(),
                        overlay_patch || orc_bridge.has_value()).receipt == patch,
                    "original or projected patch inputs changed");
                if (full_stage)
                {
                    const auto original = read_manifest(metadata);
                    const auto projected = read_manifest(dest / "projected/ir/matched-metadata.json");
                    const auto& before = json_array(original.at("functions"));
                    const auto& after = json_array(projected.at("functions"));
                    require(before.size() == after.size() && original.at("entry_point") == projected.at("entry_point"),
                        "full pair ownership count differs");
                    for (std::size_t i = 0; i < before.size(); ++i)
                    {
                        for (const char* key : {"vaddr", "host_symbol", "block_pcs", "owned_instruction_pcs", "insn_count"})
                        {
                            require(before[i].at(key) == after[i].at(key), "full pair ownership differs");
                        }
                    }
                    (void)patch_stage_files(dest / "projected", stage_inputs,
                        patch_stage_receipt(projected_link, dest / "projected", false));
                }
                if (overlay_patch || orc_bridge)
                {
                    request.arguments.push_back("--patch-vsync-jit=" + utf8(dest / "projected/admission"));
                    if (overlay_patch)
                    {
                        request.arguments.push_back("--patch-aot-overlay=" + utf8(dest / "projected/native-overlay"));
                    }
                }
                else
                {
                    request.arguments.push_back("--patch-vsync-library=" + json_text(projected_link.at("library")));
                }
                if (combined_ram)
                {
                    validate_combined();
                    std::ofstream plan_ram(ram_plan, std::ios::binary);
                    plan_ram << json_text(ram_patch.at("plan"));
                    plan_ram.close();
                    require(static_cast<bool>(plan_ram) && ram_patch.at("plan_sha256") ==
                        digest_regular_file(ram_plan).sha256, "combined RAM plan write failed");
                    request.arguments.push_back("--patch-data-vsync-plan=" + utf8(ram_plan));
                }
            }
        }
        request.environment = replay_plan ? replay_plan->environment : t_options{{"PS2_HOST_AUDIO", "0"}};
        if (direct_plan)
        {
            request.environment = direct_plan->at("session_environment").get<t_options>();
        }
        if (overlay_patch || orc_bridge)
        {
            request.environment["PS2_EE_DIRECT_DISPATCH"] = "1";
        }
        t_json object_cache_identity = nullptr;
        std::string object_cache_marker_hash;
        if (orc_bridge || unpatched_orc)
        {
            require(digest_regular_file(effective_bridge).sha256 == effective_bridge_hash, "ORC bridge changed");
            request.environment["PS2_EE_JIT_LIBRARY"] = utf8(effective_bridge);
            // Selection-independent namespace; the bridge separately binds
            // exact module IR, symbol, target, CPU features, layout and opt.
            const t_json identity{{"schema", "ps2-native-orc-object-cache-v1"},
                {"generation", selection.at("pointer").at("generation_sha256")},
                {"runner", runner_sha256}, {"bridge", effective_bridge_hash}};
            // Each object already has a full 64-digit filename and a
            // private writer directory. Leave room for both under the
            // canonical per-game, per-profile cache.
            const auto root = cache / "orc";
            std::filesystem::create_directory(root);
            require_patch_cache_directory(root);
            const auto key = patch_cache_key(identity);
            object_cache = root / key.substr(0, 24);
            object_cache_identity = t_json{{"key", key}, {"inputs", identity}};
            const bool created = std::filesystem::create_directory(object_cache);
            require_patch_cache_directory(object_cache);
            const auto marker = object_cache / "identity.json";
            if (created)
            {
                std::ofstream output(marker, std::ios::binary);
                output << object_cache_identity.dump(2) << '\n';
                output.close();
                require(static_cast<bool>(output), "ORC object cache identity write failed");
            }
            object_cache_marker_hash = digest_regular_file(marker).sha256;
            require(read_manifest(marker) == object_cache_identity &&
                digest_regular_file(marker).sha256 == object_cache_marker_hash,
                "ORC object cache namespace identity differs");
            request.environment["PS2_EE_ORC_OBJECT_CACHE"] = utf8(object_cache);
        }
        const auto validate_overlay = [&](bool acknowledged)
        {
            if (overlay_patch || orc_bridge)
            {
                const auto& admission = projected_link.at("admission");
                const auto stage = dest / "projected/admission";
                require(admission.at("inventory_sha256") == digest_regular_file(stage / "inventory.txt").sha256,
                    "overlay inventory changed");
                if (overlay_patch)
                {
                    verify_digest(from_utf8(json_text(admission.at("library"))),
                        projected_link.at("library_sha256"), projected_link.at("library_size"));
                    if (admission.contains("original_library"))
                    {
                        verify_digest(from_utf8(json_text(admission.at("original_library"))),
                            admission.at("original_library_sha256"), admission.at("original_library_size"));
                        const auto folder = dest / "projected/original-partition";
                        require(admission.at("original_metadata_sha256") == digest_regular_file(folder / "metadata.json").sha256 &&
                            admission.at("original_batch_sha256") == digest_regular_file(folder / "batch/native-batch.json").sha256 &&
                            admission.at("original_link_sha256") == digest_regular_file(folder / "link/native-link.json").sha256,
                            "original overlay receipts changed");
                    }
                }
                else
                {
                    require(digest_regular_file(bridge).sha256 == orc_bridge->sha256,
                        "ORC bridge changed");
                    require_patch_cache_directory(object_cache);
                }
                for (const auto& [name, record] : json_object(admission.at("plans")))
                {
                    const auto folder = stage / from_utf8(name);
                    require(record.at("sha256") == digest_regular_file(folder / "plan.txt").sha256,
                        "overlay admission plan changed");
                    if (orc_bridge)
                    {
                        verify_digest(folder / "module.ll", record.at("ir_sha256"), record.at("ir_size"));
                    }
                    if (acknowledged)
                    {
                        const auto accepted = folder / "accepted.txt";
                        const auto expected = std::to_string(json_unsigned(record.at("entry"))) + "\n";
                        const auto bytes = std::span<const std::uint8_t>(
                            reinterpret_cast<const std::uint8_t*>(expected.data()), expected.size());
                        require(digest_regular_file(accepted).sha256 == hash_bytes(bytes),
                            "overlay acknowledgement differs");
                    }
                }
            }
        };
        validate_overlay(false);
        if (!scheduled_code.empty())
        {
            const auto stage = dest / "projected/admission";
            const auto& admission = projected_link.at("admission");
            std::ifstream inventory(stage / "inventory.txt", std::ios::binary);
            std::string magic;
            require(static_cast<bool>(inventory >> magic) &&
                (magic == "EE_PATCH_JIT_V1" || magic == "EE_PATCH_JIT_V3"),
                "scheduled executable toggling requires V1 or paired V3 ownership");
            for (const auto& owner : read_live_owners(stage, admission))
            {
                require(owner.paired || (owner.original_owner == owner.entry && owner.added.empty()),
                    "scheduled executable toggling requires unchanged dispatch ownership");
            }
            for (const auto field : scheduled_code)
            {
                request.arguments.push_back("--patch-jit-toggle-field=" + std::to_string(field));
            }
        }
        for (const auto field : scheduled_ram)
        {
            request.arguments.push_back("--patch-data-toggle-field=" + std::to_string(field));
        }
        t_json live_status = nullptr;
        t_json live_acks = t_json::array();
        std::optional<std::uint32_t> live_mask;
        std::string group_plan_hash, group_status_hash, group_catalogue_hash;
        const auto live_path = dest / "live";
        const auto control = live_path / "control";
        const auto write_control = [](const std::filesystem::path& path, std::string_view bytes)
        {
            auto temporary = path;
            temporary += ".tmp";
            require(!std::filesystem::exists(path) && !std::filesystem::is_symlink(std::filesystem::symlink_status(path)) &&
                !std::filesystem::exists(temporary) && !std::filesystem::is_symlink(std::filesystem::symlink_status(temporary)),
                "live control output already exists");
            std::ofstream output(temporary, std::ios::binary);
            output << bytes;
            output.close();
            require(static_cast<bool>(output), "live control output failed");
            std::filesystem::rename(temporary, path);
        };
        if (live_groups)
        {
            const auto prepared = prepare_live_group_plan(executable_elf, *code, *data_patch, combined_ram,
                dest / "projected/admission", projected_link.at("admission"));
            live_status = prepared.at("status");
            const auto allowed = json_unsigned(live_status.at("allowed"));
            for (const auto mask : diagnostic_masks)
            {
                require((mask & ~allowed) == 0, "diagnostic live mask exceeds prepared membership");
            }
            require(std::filesystem::create_directory(live_path) && std::filesystem::create_directory(control),
                "live control directory exists");
            write_control(control / "group-plan.txt", json_text(prepared.at("plan")));
            write_control(control / "groups.json", live_status.dump(2) + "\n");
            group_plan_hash = digest_regular_file(control / "group-plan.txt").sha256;
            group_status_hash = digest_regular_file(control / "groups.json").sha256;
            std::string catalogue = "MIPS_LIVE_GROUPS_V1\n" + std::to_string(allowed) + "\n";
            for (const auto& group : json_array(live_status.at("groups")))
            {
                catalogue += live_field(json_text(group.at("name"))) + "\t" +
                    std::to_string(json_unsigned(group.at("bit"))) + "\t" +
                    json_text(group.at("kind")) + "\t" + live_field(json_text(group.at("reason"))) + "\n";
            }
            catalogue += "END\n";
            // The launcher protocol uses this metadata plus actual ack masks.
            write_control(live_path / "native-groups.txt", catalogue);
            group_catalogue_hash = digest_regular_file(live_path / "native-groups.txt").sha256;
            for (std::size_t i = 0; i < diagnostic_masks.size(); ++i)
            {
                write_control(control / ("request-" + std::to_string(i + 1) + ".txt"),
                    std::to_string(diagnostic_masks[i]) + "\n");
            }
            request.arguments.push_back("--patch-live-group-control=" + utf8(control));
            // Match the established VBlank reference's bounded loop service.
            if (!replay_plan)
            {
                request.arguments.push_back("--loop-budget=1000000");
                request.arguments.push_back("--loop-yield-resumes=16");
                request.arguments.push_back("--sif-poll-limit=2048");
                request.environment["PS2_IDLE_SKIP"] = "0";
            }
        }
        const auto collect_live_acks = [&]()
        {
            if (!live_groups)
            {
                return;
            }
            require_patch_cache_directory(control);
            require(digest_regular_file(control / "group-plan.txt").sha256 == group_plan_hash &&
                digest_regular_file(control / "groups.json").sha256 == group_status_hash &&
                digest_regular_file(live_path / "native-groups.txt").sha256 == group_catalogue_hash,
                "live group plan or catalogue changed");
            const auto allowed = json_unsigned(live_status.at("allowed"));
            for (unsigned i = 0; i < 4096u; ++i)
            {
                const auto sequence = live_acks.size();
                const auto ack = control / ("ack-" + std::to_string(sequence) + ".txt");
                if (!std::filesystem::exists(ack) && !std::filesystem::is_symlink(std::filesystem::symlink_status(ack)))
                {
                    break;
                }
                const auto digest = digest_regular_file(ack);
                require(digest.size >= 2 && digest.size <= 11, "invalid live group acknowledgement size");
                std::ifstream input(ack, std::ios::binary);
                std::string line;
                std::getline(input, line);
                std::uint32_t mask{};
                const auto parsed = std::from_chars(line.data(), line.data() + line.size(), mask);
                require(!line.empty() && parsed.ec == std::errc{} && parsed.ptr == line.data() + line.size() &&
                    !input.eof() && input.peek() == std::char_traits<char>::eof() &&
                    (mask & ~allowed) == 0 && digest_regular_file(ack).sha256 == digest.sha256,
                    "invalid live group acknowledgement");
                if (sequence == 0)
                {
                    require(mask == allowed, "initial live group acknowledgement differs");
                }
                else
                {
                    const auto path = control / ("request-" + std::to_string(sequence) + ".txt");
                    const auto expected = std::to_string(mask) + "\n";
                    require(digest_regular_file(path).sha256 == hash_bytes(std::span<const std::uint8_t>(
                        reinterpret_cast<const std::uint8_t*>(expected.data()), expected.size())),
                        "live group acknowledgement differs from requested mask");
                }
                live_mask = mask;
                live_acks.push_back(t_json{{"sequence", sequence}, {"mask", mask}, {"sha256", digest.sha256}});
            }
        };
        if (live_groups)
        {
            request.on_poll = collect_live_acks;
        }
        const bool ordinary_discovery = (orc_bridge.has_value() || unpatched_orc) && miss_budget != 0;
        std::vector<std::unique_ptr<c_authenticated_file>> ordinary_artifacts;
        std::size_t guarded_artifacts = 0;
        if (ordinary_discovery)
        {
            const auto protect = [&](const std::filesystem::path& path, std::string_view expected)
            {
                auto artifact = std::make_unique<c_authenticated_file>(path, expected);
                guarded_artifacts += artifact->guarded() ? 1u : 0u;
                ordinary_artifacts.push_back(std::move(artifact));
            };
            protect(executable_elf, elf_hash);
            protect(executable, runner_sha256);
            protect(library, json_text(selection.at("library_sha256")));
            protect(effective_bridge, effective_bridge_hash);
            protect(std::filesystem::absolute(recompiler).lexically_normal(),
                json_text(session_inputs.at("host_sources").at("ee_recomp")));
            if (stream_output)
            {
                std::cout << "Native backend: ORC immutable artifacts guarded " << guarded_artifacts
                    << "/" << ordinary_artifacts.size() << "; remaining use full hashes" << std::endl;
            }
        }
        std::set<std::uint32_t> ordinary_reserved, ordinary_blocks;
        const auto original_image = ordinary_discovery ? read_elf_bytes(executable_elf) : std::vector<std::uint8_t>{};
        const auto original_mapping = ordinary_discovery ? load_segments(original_image) : s_elf_mapping{};
        const auto discovery_journal = cache / "jit-discovery.json";
        const auto ordinary_lift_root = cache / "jit-lifts";
        unsigned ordinary_lift_hits = 0, ordinary_lift_misses = 0;
        t_json journal = nullptr;
        t_json ordinary_admissions = t_json::array();
        std::map<std::uint32_t, t_json> journal_entries;
        std::optional<t_json> pending_ordinary;
        std::filesystem::path pending_folder;
        std::chrono::steady_clock::time_point ordinary_started{};
        const auto validate_discovery_record = [&](const t_json& record)
        {
            require(json_object(record).size() == 3 && valid_sha256(json_text(record.at("ir_sha256"))),
                "invalid original discovery record");
            const auto entry = patch_pc(record.at("entry"));
            const auto& words = json_array(record.at("words"));
            require(entry != 0 && !words.empty() && words.size() <= 65536u,
                "invalid original discovery evidence");
            std::uint32_t previous_pc = 0;
            bool includes_entry = false;
            for (const auto& pair : words)
            {
                require(json_array(pair).size() == 2, "invalid discovery word pair");
                const auto pc = patch_pc(pair.at(0));
                const auto word = json_unsigned(pair.at(1));
                const auto actual = mapped_word(original_image, original_mapping, pc, true);
                require(pc > previous_pc && actual && word == *actual,
                    "discovery word differs from original ELF");
                previous_pc = pc;
                includes_entry = includes_entry || pc == entry;
            }
            require(includes_entry, "discovery evidence lacks entry");
            return entry;
        };
        const auto journal_on_disk = [&]() -> t_json
        {
            if (!std::filesystem::exists(discovery_journal) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(discovery_journal)))
            {
                return nullptr;
            }
            const auto digest = digest_regular_file(discovery_journal);
            require(digest.size <= 64u * 1024u * 1024u, "discovery journal exceeds size limit");
            const auto data = read_manifest(discovery_journal);
            require(digest_regular_file(discovery_journal).sha256 == digest.sha256,
                "discovery journal changed during read");
            return data;
        };
        t_json original_journal = nullptr;
        if (ordinary_discovery)
        {
            const auto original_meta = read_manifest(metadata);
            const auto inventory = patch_inventory(original_meta);
            for (const auto& [pc, owners] : inventory.blocks)
            {
                (void)owners;
                ordinary_blocks.insert(pc);
            }
            if (code)
            {
                for (const auto& [pc, row] : code->rows)
                {
                    (void)row;
                    ordinary_reserved.insert(pc);
                }
                // Read the already authenticated admission plans, including
                // both paired arms, not just the explicitly changed words.
                const auto stage = dest / "projected/admission";
                for (const auto& [name, record] : json_object(projected_link.at("admission").at("plans")))
                {
                    const auto path = stage / from_utf8(name) / "plan.txt";
                    std::ifstream input(path, std::ios::binary);
                    std::string magic, symbol, extra;
                    std::uint32_t entry{}, word_count{}, block_count{};
                    require(static_cast<bool>(input >> magic >> entry >> word_count >> block_count >> symbol) &&
                        magic == "EE_JIT_V1" && entry == json_unsigned(record.at("entry")) &&
                        word_count > 0 && word_count <= 65536u && block_count > 0 && block_count <= word_count,
                        "invalid patch plan reservation");
                    for (std::uint32_t i = 0; i < word_count; ++i)
                    {
                        std::uint32_t pc{}, word{};
                        require(static_cast<bool>(input >> pc >> word), "incomplete patch word reservation");
                        ordinary_reserved.insert(pc);
                    }
                    for (std::uint32_t i = 0; i < block_count; ++i)
                    {
                        std::uint32_t pc{};
                        require(static_cast<bool>(input >> pc), "incomplete patch block reservation");
                        ordinary_reserved.insert(pc);
                    }
                    require(!(input >> extra) && !input.bad(), "trailing patch plan reservation");
                }
                if (code->structure)
                {
                    ordinary_reserved.insert(code->structure->original_blocks.begin(), code->structure->original_blocks.end());
                }
            }
            // Use the source inventory just authenticated by session admission.
            const auto lowering = canonical_json(session_inputs.at("guest_sources"));
            std::filesystem::create_directory(ordinary_lift_root);
            require_patch_cache_directory(ordinary_lift_root);
            const auto lowering_hash = hash_bytes(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(lowering.data()), lowering.size()));
            journal = t_json{{"schema", "ee-jit-discovery-v1"},
                {"identity", {{"elf_sha256", elf_hash}, {"lowering_sha256", lowering_hash}, {"patch", "none"}}},
                {"entries", t_json::array()}};
            original_journal = journal_on_disk();
            if (!original_journal.is_null())
            {
                require(json_object(original_journal).size() == 3 &&
                    original_journal.at("schema") == journal.at("schema") &&
                    original_journal.at("identity") == journal.at("identity") &&
                    json_array(original_journal.at("entries")).size() <= 4096u,
                    "original discovery journal identity differs");
                for (const auto& record : json_array(original_journal.at("entries")))
                {
                    require(journal_entries.emplace(validate_discovery_record(record), record).second,
                        "duplicate original discovery entry");
                }
                journal = original_journal;
            }
        }
        const auto ordinary_lift_location = [&](const t_json& record)
        {
            // The journal authenticates the exact IR bytes, not cached
            // metadata or the native object. Keep different lifters separate.
            const t_json identity{{"schema", "ps2-native-ordinary-lift-v1"},
                {"journal", journal.at("identity")},
                {"recompiler", session_inputs.at("host_sources").at("ee_recomp")},
                {"record", record}};
            return ordinary_lift_root / patch_cache_key(identity).substr(0, 32);
        };
        const auto ordinary_lift_exists = [](const std::filesystem::path& path)
        {
            return std::filesystem::exists(path) ||
                std::filesystem::is_symlink(std::filesystem::symlink_status(path));
        };
        const auto validate_ordinary_inputs = [&]()
        {
            require(ordinary_discovery && ordinary_artifacts.size() == 5u,
                "ordinary discovery artifact authentication missing");
            for (const auto& artifact : ordinary_artifacts)
            {
                artifact->verify();
            }
            require(digest_regular_file(cache / "native-active.json").sha256 == active_hash &&
                journal_on_disk() == original_journal, "ordinary discovery inputs changed");
            if (code)
            {
                require(patch.at("plan_sha256") == digest_regular_file(patch_plan).sha256 &&
                    prepare_code_patch(executable_elf, metadata, *data_patch, tools, true, true, true).receipt == patch &&
                    patch.at("projected_elf_sha256") == digest_regular_file(dest / "projected/patched.elf").sha256 &&
                    projected_link.at("metadata_sha256") == digest_regular_file(dest / "projected/ir/matched-metadata.json").sha256,
                    "patched discovery inputs changed");
                validate_overlay(true);
            }
            if (combined_ram)
            {
                validate_combined();
                require(ram_patch.at("plan_sha256") == digest_regular_file(ram_plan).sha256,
                    "patched discovery RAM plan changed");
            }
        };
        const auto collect_ordinary = [&]()
        {
            if (!pending_ordinary)
            {
                return;
            }
            const auto accepted = pending_folder / "accepted.txt";
            if (!std::filesystem::exists(accepted) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(accepted)))
            {
                return;
            }
            validate_ordinary_inputs();
            const auto& pending = *pending_ordinary;
            const auto expected = std::to_string(json_unsigned(pending.at("record").at("entry"))) + "\n";
            require(digest_regular_file(accepted).sha256 == hash_bytes(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(expected.data()), expected.size())) &&
                pending.at("plan_sha256") == digest_regular_file(pending_folder / "plan.txt").sha256 &&
                pending.at("record").at("ir_sha256") == digest_regular_file(pending_folder / "module.ll").sha256,
                "ordinary discovery acknowledgement or staged identity differs");
            const auto entry = validate_discovery_record(pending.at("record"));
            const auto [it, inserted] = journal_entries.emplace(entry, pending.at("record"));
            require(inserted || it->second == pending.at("record"), "conflicting original discovery evidence");
            require(journal_entries.size() <= 4096u, "original discovery entry budget exceeded");
            if (inserted)
            {
                journal["entries"] = t_json::array();
                for (const auto& [pc, record] : journal_entries)
                {
                    (void)pc;
                    journal["entries"].push_back(record);
                }
                const auto payload = canonical_json(journal) + "\n";
                require(payload.size() <= 64u * 1024u * 1024u, "original discovery byte budget exceeded");
                const auto staging = cache / ".jit-discovery-staging";
                require(std::filesystem::create_directory(staging), "discovery journal staging exists");
                try
                {
                    const auto temporary = staging / "journal.json";
                    std::ofstream output(temporary, std::ios::binary);
                    output << payload;
                    output.close();
                    require(static_cast<bool>(output) && journal_on_disk() == original_journal,
                        "discovery journal write or identity differs");
#ifdef _WIN32
                    require(MoveFileExW(temporary.c_str(), discovery_journal.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0, "discovery journal replacement failed");
#else
                    std::filesystem::rename(temporary, discovery_journal);
#endif
                }
                catch (...)
                {
                    std::error_code ignored;
                    std::filesystem::remove_all(staging, ignored);
                    throw;
                }
                std::filesystem::remove_all(staging);
                original_journal = journal;
            }
            // Publish only after the runner acknowledgement and durable
            // journal replacement. The journal remains the independent
            // digest authority; a cached file alone cannot admit an entry.
            require_patch_cache_directory(ordinary_lift_root);
            const auto retained = ordinary_lift_location(pending.at("record"));
            if (!ordinary_lift_exists(retained))
            {
                const auto staging = ordinary_lift_root / (".pending-" + utf8(retained.filename()));
                require(std::filesystem::create_directory(staging), "ordinary lift publication pending");
                try
                {
                    require(std::filesystem::copy_file(pending_folder / "module.ll", staging / "module.ll"),
                        "ordinary lift publication copy failed");
                    const auto digest = digest_regular_file(staging / "module.ll");
                    require(digest.sha256 == json_text(pending.at("record").at("ir_sha256")),
                        "ordinary lift publication digest differs");
                    std::filesystem::rename(staging, retained);
                }
                catch (...)
                {
                    std::error_code ignored;
                    std::filesystem::remove_all(staging, ignored);
                    throw;
                }
            }
            require_patch_cache_directory(retained);
            require(digest_regular_file(retained / "module.ll").sha256 == json_text(pending.at("record").at("ir_sha256")),
                "retained ordinary lift differs");
            for (const auto& value : json_array(pending.at("blocks")))
            {
                ordinary_blocks.insert(patch_pc(value));
            }
            ordinary_admissions.push_back(pending);
            if (stream_output)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - ordinary_started).count();
                std::cout << "Native backend: ORC miss " << hex_word(entry)
                    << " acknowledged and journal verified (" << elapsed << " ms)" << std::endl;
            }
            pending_ordinary.reset();
        };
        request.timeout_ms = timeout_ms;
        // Both locks are already held; never reacquire the same OS lock.
        require(digest_regular_file(executable).sha256 == runner_sha256 &&
            digest_regular_file(library).sha256 == json_text(selection.at("library_sha256")),
            "launch artifacts changed");
        t_json replacement = nullptr;
        std::filesystem::path replacement_dir;
        std::string replacement_hash;
        std::vector<s_replacement_prefix> chain;
        unsigned sequence = 1;
        unsigned responses = 0;
        unsigned expanded_functions = 0;
        const auto table_limit = direct_plan ?
            static_cast<unsigned>(json_unsigned(direct_plan->at("auto_expand_table"))) : 0u;
        std::optional<c_sibling_tables> sibling_tables;
        bool budget_reached = false;
        if (miss_budget != 0)
        {
            const auto protocol = dest / "hot-expand";
            require(std::filesystem::create_directory(protocol), "cannot reserve live protocol directory");
            request.arguments.push_back("--hot-expand-dir=" + utf8(protocol));
            request.on_poll = [&, protocol]()
            {
                if (ordinary_discovery)
                {
                    collect_ordinary();
                }
                const auto suffix = std::to_string(sequence) + ".txt";
                const auto request_path = protocol / ("request-" + suffix);
                if (!std::filesystem::exists(request_path) &&
                    !std::filesystem::is_symlink(std::filesystem::symlink_status(request_path)))
                {
                    return;
                }
                const auto request_digest = digest_regular_file(request_path);
                require(request_digest.size > 0 && request_digest.size <= 128, "invalid cache miss request size");
                std::ifstream input(request_path, std::ios::binary);
                std::string number, address, extra;
                require(static_cast<bool>(std::getline(input, number)) &&
                    static_cast<bool>(std::getline(input, address)) && !std::getline(input, extra),
                    "malformed cache miss request");
                input.close();
                if (!number.empty() && number.back() == '\r')
                {
                    number.pop_back();
                }
                if (!address.empty() && address.back() == '\r')
                {
                    address.pop_back();
                }
                require(number == std::to_string(sequence), "cache miss sequence mismatch");
                auto raw = std::string_view(address);
                int base = 10;
                if (raw.starts_with("0x") || raw.starts_with("0X"))
                {
                    raw.remove_prefix(2);
                    base = 16;
                }
                std::uint32_t pc{};
                const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), pc, base);
                require(!raw.empty() && parsed.ec == std::errc{} &&
                    parsed.ptr == raw.data() + raw.size() && pc != 0 && (pc & 3u) == 0,
                    "invalid cache miss request PC");
                std::string response = "STOP";
                if (expanded_functions < miss_budget && ordinary_discovery)
                {
                    collect_ordinary();
                    ordinary_started = std::chrono::steady_clock::now();
                    if (stream_output)
                    {
                        std::cout << "Native backend: Guest paused for ORC miss " << address
                            << ", request " << sequence << "; validating and lifting" << std::endl;
                    }
                    require(!pending_ordinary && !ordinary_reserved.contains(pc) && !ordinary_blocks.contains(pc) &&
                        mapped_word(original_image, original_mapping, pc, true).has_value(),
                        "ordinary discovery request overlaps existing or reserved ownership");
                    validate_ordinary_inputs();
                    const auto validated_at = std::chrono::steady_clock::now();
                    const auto folder = protocol / ("jit-" + std::to_string(sequence));
                    require(std::filesystem::create_directory(folder), "ordinary discovery folder exists");
                    std::set<std::uint32_t> words, blocks;
                    std::filesystem::path lifted_module;
                    const auto previous_record = journal_entries.find(pc);
                    const auto retained = previous_record == journal_entries.end() ?
                        std::filesystem::path{} : ordinary_lift_location(previous_record->second);
                    const bool lift_hit = !retained.empty() && ordinary_lift_exists(retained);
                    const auto symbol = "ee_fn_" + hex_word(pc);
                    if (lift_hit)
                    {
                        require_patch_cache_directory(ordinary_lift_root);
                        require_patch_cache_directory(retained);
                        lifted_module = retained / "module.ll";
                        for (const auto& pair : json_array(previous_record->second.at("words")))
                        {
                            words.insert(patch_pc(pair.at(0)));
                        }
                        blocks = ordinary_ir_dispatch_cases(lifted_module,
                            json_text(previous_record->second.at("ir_sha256")), symbol, pc);
                        ++ordinary_lift_hits;
                    }
                    else
                    {
                        const auto lifted = lift_pair_arm(recompiler, executable_elf, folder / "lift", pc, nullptr, true);
                        lifted_module = lifted.module;
                        words = instruction_set(lifted.function, "owned_instruction_pcs");
                        blocks = instruction_set(lifted.function, "block_pcs");
                        ++ordinary_lift_misses;
                    }
                    const auto lifted_at = std::chrono::steady_clock::now();
                    require(!words.empty() && words.size() <= 65536u && blocks.contains(pc) &&
                        std::includes(words.begin(), words.end(), blocks.begin(), blocks.end()),
                        "ordinary retained lift ownership differs");
                    t_json evidence = t_json::array();
                    for (const auto address : words)
                    {
                        const auto word = mapped_word(original_image, original_mapping, address, true);
                        require(word && !ordinary_reserved.contains(address),
                            "ordinary lift overlaps reserved patch word");
                        evidence.push_back(t_json::array({address, *word}));
                    }
                    for (auto it = blocks.begin(); it != blocks.end();)
                    {
                        require(!ordinary_reserved.contains(*it), "ordinary lift overlaps reserved patch dispatch");
                        if (ordinary_blocks.contains(*it))
                        {
                            it = blocks.erase(it);
                        }
                        else
                        {
                            ++it;
                        }
                    }
                    require(blocks.contains(pc), "ordinary lift lacks new entry");
                    const auto digest = digest_regular_file(lifted_module);
                    require(digest.size > 0 && digest.size <= 16u * 1024u * 1024u, "ordinary IR exceeds bridge limits");
                    const t_json record{{"entry", pc}, {"words", evidence}, {"ir_sha256", digest.sha256}};
                    require(previous_record == journal_entries.end() || previous_record->second == record,
                        "ordinary lift conflicts with acknowledged journal");
                    const auto target = folder / "module.ll";
                    require(std::filesystem::copy_file(lifted_module, target), "ordinary module copy failed");
                    verify_digest(target, t_json(digest.sha256), t_json(digest.size));
                    // Compare all cases before admission, including those
                    // removed because another owner is already registered.
                    const auto complete_cases = ordinary_ir_dispatch_cases(target, digest.sha256, symbol, pc);
                    std::set<std::uint32_t> expected_cases;
                    for (const auto address : complete_cases)
                    {
                        require(words.contains(address) && !ordinary_reserved.contains(address),
                            "ordinary IR dispatch overlaps reserved or unowned word");
                        if (!ordinary_blocks.contains(address))
                        {
                            expected_cases.insert(address);
                        }
                    }
                    require(expected_cases == blocks, "ordinary IR dispatch and ownership differ");
                    const auto plan = folder / "plan.txt";
                    std::ofstream output(plan, std::ios::binary);
                    output << "EE_JIT_V1\n" << pc << ' ' << words.size() << ' ' << blocks.size()
                        << "\nee_fn_" << hex_word(pc) << '\n';
                    for (const auto& pair : evidence)
                    {
                        output << json_unsigned(pair.at(0)) << ' ' << json_unsigned(pair.at(1)) << '\n';
                    }
                    for (const auto address : blocks)
                    {
                        output << address << '\n';
                    }
                    output.close();
                    require(static_cast<bool>(output), "ordinary discovery plan write failed");
                    const auto plan_written_at = std::chrono::steady_clock::now();
                    validate_ordinary_inputs();
                    const auto revalidated_at = std::chrono::steady_clock::now();
                    pending_ordinary = t_json{{"sequence", sequence}, {"blocks", blocks},
                        {"plan_sha256", digest_regular_file(plan).sha256}, {"record", record}};
                    pending_folder = folder;
                    response = "jit=" + utf8(plan);
                    require(response.find_first_of("\r\n") == response.npos, "invalid ordinary response path");
                    if (stream_output)
                    {
                        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - ordinary_started).count();
                        const auto ms = [](auto duration)
                        {
                            return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
                        };
                        std::cout << "Native backend: ORC miss phases (ms): precheck="
                            << ms(validated_at - ordinary_started)
                            << ", lift=" << ms(lifted_at - validated_at)
                            << " (" << (lift_hit ? "cache hit" : "fresh") << ")"
                            << ", plan=" << ms(plan_written_at - lifted_at)
                            << ", recheck=" << ms(revalidated_at - plan_written_at) << std::endl;
                        std::cout << "Native backend: ORC miss plan ready (" << elapsed
                            << " ms); awaiting runner admission" << std::endl;
                    }
                    ++responses;
                    ++expanded_functions;
                }
                else if (expanded_functions < miss_budget)
                {
                    const auto stage = dest / ("miss-" + std::to_string(sequence));
                    const auto* previous = chain.empty() ? nullptr : &chain.back();
                    const auto available = std::min(table_limit, miss_budget - expanded_functions - 1);
                    std::vector<std::uint32_t> siblings;
                    if (available != 0)
                    {
                        if (!sibling_tables)
                        {
                            require(digest_regular_file(executable_elf).sha256 == elf_hash,
                                "ELF changed before sibling index");
                            sibling_tables.emplace(read_elf_bytes(executable_elf));
                            require(digest_regular_file(executable_elf).sha256 == elf_hash,
                                "ELF changed while indexing siblings");
                        }
                        siblings = sibling_tables->guarded(pc, available);
                        if (siblings.empty())
                        {
                            siblings = sibling_tables->pointers(pc, available);
                        }
                    }
                    if (stream_output)
                    {
                        std::cout << "Native backend: Guest paused for AOT miss " << address
                            << ", request " << sequence << "; staging lift" << std::endl;
                    }
                    const auto miss = stage_live_miss(executable_elf, metadata, recompiler, source,
                        tools, stage, pc, previous == nullptr ? nullptr : &previous->ir, siblings);
                    const auto added = json_array(miss.at("new_modules")).size();
                    require(added > 0 && added <= miss_budget - expanded_functions,
                        "cache miss batch exceeded remaining function budget");
                    const auto stage_hash = digest_regular_file(stage / "staged-miss.json").sha256;
                    replacement_dir = dest / ("replacement-" + std::to_string(sequence));
                    replacement = link_staged_miss_locked(executable_elf, metadata, recompiler,
                        source, tools, compiler, emitter, cache, profile, stage, stage_hash,
                        replacement_dir, workers, previous, stream_output);
                    replacement_hash = digest_regular_file(replacement_dir / "replacement.json").sha256;
                    const auto next_library = replacement_dir / from_utf8(json_text(replacement.at("library")));
                    verify_digest(next_library, replacement.at("library_sha256"), replacement.at("library_size"));
                    response = utf8(next_library);
                    require(response.find_first_of("\r\n") == response.npos, "invalid replacement response path");
                    s_live_prefix prefix;
                    prefix.metadata = stage / "merged-metadata.json";
                    prefix.inputs = miss.at("base");
                    prefix.inputs["metadata_sha256"] = miss.at("merged_metadata_sha256");
                    prefix.inputs["map_sha256"] = miss.at("merged_map_sha256");
                    prefix.inputs["ir_hashes"] = miss.at("ir_hashes");
                    if (previous != nullptr)
                    {
                        prefix.paths = previous->ir.paths;
                    }
                    else
                    {
                        for (const auto& [name, hash] : json_object(miss.at("base").at("ir_hashes")))
                        {
                            (void)hash;
                            prefix.paths.emplace(name, std::filesystem::absolute(metadata).lexically_normal().parent_path() / from_utf8(name));
                        }
                    }
                    for (const auto& row : json_array(miss.at("new_modules")))
                    {
                        const auto module = stage / from_utf8(json_text(row.at("module")));
                        require(prefix.paths.emplace(utf8(module.filename()), module).second,
                            "replacement path collides");
                    }
                    // Use the original shared-source identity, not the
                    // synthetic cumulative map as the provenance anchor.
                    const auto baseline = verify_shared_source(executable_elf, metadata,
                        translation_sources(executable_elf, recompiler, source, tools, false));
                    (void)verify_live_prefix(prefix, baseline);
                    chain.push_back({std::move(prefix), replacement_dir, replacement, replacement_hash});
                    ++responses;
                    expanded_functions += static_cast<unsigned>(added);
                }
                else
                {
                    budget_reached = true;
                }
                require(digest_regular_file(request_path).sha256 == request_digest.sha256,
                    "cache miss request changed during compilation");
                const auto final = protocol / ("response-" + suffix);
                const auto pending = protocol / ("response-" + std::to_string(sequence) + ".tmp");
                require(!std::filesystem::exists(final) && !std::filesystem::exists(pending) &&
                    !std::filesystem::is_symlink(std::filesystem::symlink_status(final)) &&
                    !std::filesystem::is_symlink(std::filesystem::symlink_status(pending)),
                    "cache miss response already exists");
                std::ofstream stream(pending, std::ios::binary);
                stream << sequence << '\n' << response << '\n';
                stream.close();
                require(static_cast<bool>(stream), "cache miss response write failed");
                std::filesystem::rename(pending, final);
                if (stream_output)
                {
                    std::cout << "Native backend: Published miss response " << sequence << std::endl;
                }
                ++sequence;
            };
        }
        if (replay_plan)
        {
            require(plan_native_replay(*replay, dest) == *replay_plan, "native replay plan changed");
            for (const auto& path : replay_plan->output_directories)
            {
                std::filesystem::create_directories(path);
                require(std::filesystem::is_directory(path) && std::filesystem::canonical(path) == path,
                    "redirected native replay output directory");
            }
        }
        if (direct_plan)
        {
            require(plan_direct_preparation_session(*direct, dest) == *direct_plan,
                "Direct game plan changed before execution");
        }
        if (stream_output)
        {
            std::cout << "Native backend: Executing guest" << std::endl;
        }
        const auto result = supervise_process(request);
        const auto finishing_started = std::chrono::steady_clock::now();
        if (stream_output)
        {
            std::cout << "\nNative backend: Finishing session" << std::endl;
        }
        if (replay_plan)
        {
            require(resolve_boot_elf(replay_plan->disc) == executable_elf, "disc BOOT2 changed during replay");
        }
        if (direct_plan)
        {
            require(plan_direct_preparation_session(*direct, dest) == *direct_plan,
                "Direct game inputs changed during execution");
        }
        collect_live_acks();
        if (live_groups && !diagnostic_masks.empty() && !result.timed_out &&
            result.exit_code != 1 && result.exit_code != 2)
        {
            require(live_acks.size() == diagnostic_masks.size() + 1,
                "diagnostic live group acknowledgements incomplete");
        }
        if (ordinary_discovery)
        {
            collect_ordinary();
            require(!pending_ordinary, "unacknowledged ordinary discovery admission");
            require(digest_regular_file(effective_bridge).sha256 == effective_bridge_hash &&
                journal_on_disk() == original_journal, "ordinary discovery bridge or journal changed");
            // The common closing generation check below also covers discovery.
            // Do not rescan the same immutable baseline for each consumer.
        }
        if (data_patch)
        {
            require(patch.at("plan_sha256") == digest_regular_file(patch_plan).sha256 &&
                (code ? prepare_code_patch(executable_elf, metadata, *data_patch, tools,
                        overlay_patch || orc_bridge.has_value(), orc_bridge.has_value(),
                        overlay_patch || orc_bridge.has_value()).receipt :
                    prepare_data_patch(executable_elf, metadata, *data_patch)) == patch,
                "patch inputs changed during execution");
            if (combined_ram)
            {
                validate_combined();
                require(ram_patch.at("plan_sha256") == digest_regular_file(ram_plan).sha256,
                    "combined RAM plan changed");
            }
            if (code)
            {
                require(patch.at("projected_elf_sha256") == digest_regular_file(dest / "projected/patched.elf").sha256 &&
                    projected_link.at("metadata_sha256") == digest_regular_file(dest / "projected/ir/matched-metadata.json").sha256,
                    "projected patch inputs changed");
                if (!orc_bridge)
                {
                    verify_digest(from_utf8(json_text(projected_link.at("library"))),
                        projected_link.at("library_sha256"), projected_link.at("library_size"));
                    require(projected_link.at("link_sha256") ==
                        digest_regular_file(dest / "projected/link/native-link.json").sha256 &&
                        projected_link.at("batch_sha256") ==
                        digest_regular_file(dest / "projected/batch/native-batch.json").sha256,
                        "projected patch receipts changed");
                }
            }
        }
        validate_overlay(!result.timed_out && result.exit_code != 1 && result.exit_code != 2);
        if (orc_bridge || unpatched_orc)
        {
            require(digest_regular_file(effective_bridge).sha256 == effective_bridge_hash, "ORC bridge changed");
            require_patch_cache_directory(object_cache);
            const auto marker = object_cache / "identity.json";
            require(digest_regular_file(marker).sha256 == object_cache_marker_hash &&
                read_manifest(marker) == object_cache_identity, "ORC object cache namespace changed");
        }
        const bool stage_validation = orc_bridge || overlay_patch || full_stage;
        const bool successful_stop = !result.timed_out && result.exit_code != 1 && result.exit_code != 2;
        const bool publish_raw = !raw_cache.pending.empty() && successful_stop;
        if (stage_validation)
        {
            const auto policy = tools.parent_path() / "common";
            require(stage_inputs.at("recompiler") == digest_regular_file(recompiler).sha256 &&
                stage_inputs.at("emitter") == digest_regular_file(emitter).sha256 &&
                stage_inputs.at("data_policy") == digest_regular_file(policy / "ps2_patch_data_words.json").sha256 &&
                stage_inputs.at("structure_policy") == digest_regular_file(policy / "ps2_patch_structural_rewrites.json").sha256,
                "patch stage inputs changed");
        }
        if (publish_raw)
        {
            require(raw_cache.lowering.at("recompiler") == digest_regular_file(recompiler).sha256 &&
                raw_cache.lowering.at("backend") == digest_regular_file(emitter).sha256,
                "raw lift source identity changed");
        }
        // The runner has stopped. The opening inventory was fully
        // authenticated under the same two locks, and neither publisher
        // changes the baseline. Use that inventory for the link-plan
        // comparison; selection still hashes every object and performs
        // a fresh complete closing source/toolchain/library verification.
        t_json closing_generation_ms = nullptr;
        if (ordinary_discovery || stage_validation || publish_raw)
        {
            const auto started = std::chrono::steady_clock::now();
            require(select_native_generation_locked(elf, metadata, recompiler, source, tools,
                compiler, emitter, cache, profile, {}, stream_output, nullptr, &session_inputs, true) == selection,
                "closing native generation changed");
            closing_generation_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started).count();
        }
        if (stage_validation && successful_stop && !stage_cache_hit)
        {
            publish_patch_stage(stage_cache, dest / "projected", stage_inputs, projected_link);
        }
        if (publish_raw)
        {
            publish_raw_lifts(raw_cache);
        }
        t_json replacement_chain = t_json::array();
        if (!chain.empty())
        {
            const auto baseline = verify_shared_source(executable_elf, metadata,
                translation_sources(executable_elf, recompiler, source, tools, false));
            for (const auto& item : chain)
            {
                require(digest_regular_file(item.directory / "replacement.json").sha256 == item.receipt_sha256,
                    "replacement receipt changed during execution");
                verify_digest(item.directory / from_utf8(json_text(item.receipt.at("library"))),
                    item.receipt.at("library_sha256"), item.receipt.at("library_size"));
                (void)verify_live_prefix(item.ir, baseline);
                replacement_chain.push_back(t_json{{"directory", utf8(item.directory.filename())},
                    {"sha256", item.receipt_sha256}, {"receipt", item.receipt}});
            }
        }
        t_json stopped = nullptr;
        if (!result.timed_out && std::filesystem::exists(report))
        {
            const auto report_hash = digest_regular_file(report).sha256;
            const auto data = read_manifest(report);
            require(data.at("schema") == "ee-game-run-report-v1" &&
                data.at("snapshot_kind") == "stopped" &&
                json_unsigned(data.at("dispatches")) <= max_dispatches &&
                json_array(data.at("gpr_lo")).size() == 32,
                "runner did not produce a valid stopped report");
            require(digest_regular_file(report).sha256 == report_hash, "runner report changed");
            stopped = t_json{{"sha256", report_hash}, {"entry_pc", data.at("entry_pc")},
                {"final_pc", data.at("final_pc")}, {"dispatches", data.at("dispatches")},
                {"exit_reason", data.at("exit_reason")}, {"dispatch_status", data.at("dispatch_status")},
                {"guest_instruction_attempts", data.at("guest_instruction_attempts")}};
        }
        require(digest_regular_file(executable).sha256 == runner_sha256 &&
            digest_regular_file(executable_elf).sha256 == elf_hash &&
            digest_regular_file(library).sha256 == json_text(selection.at("library_sha256")) &&
            digest_regular_file(cache / "native-active.json").sha256 == active_hash,
            "session artifacts changed during execution");
        t_json publication = nullptr;
        if (persist_discovery && !chain.empty() && !result.timed_out &&
            !stopped.is_null() && result.exit_code != 1 && result.exit_code != 2)
        {
            // Existing runner emits this line only after successful loading
            // and restoration of the zero-dispatch checkpoint. Require one
            // ordered confirmation per replacement before persistent append.
            std::ifstream log(request.log, std::ios::binary);
            std::size_t acknowledged = 0;
            for (std::string line; std::getline(log, line);)
            {
                if (line.starts_with("EE hot-expand: resumed guest pc="))
                {
                    require(acknowledged < chain.size(), "unexpected resume acknowledgement");
                    const auto& item = chain[acknowledged];
                    const auto next_library = item.directory / from_utf8(json_text(item.receipt.at("library")));
                    const auto pc = static_cast<std::uint32_t>(json_unsigned(item.receipt.at("pc")));
                    constexpr char digits[] = "0123456789abcdef";
                    std::string address = "0x";
                    for (int shift = 28; shift >= 0; shift -= 4)
                    {
                        address.push_back(digits[(pc >> shift) & 15u]);
                    }
                    const auto expected = "EE hot-expand: resumed guest pc=" + address +
                        " with replacement=" + next_library.string() + " (no replay)";
                    if (!line.empty() && line.back() == '\r')
                    {
                        line.pop_back();
                    }
                    require(line == expected, "resume acknowledgement differs");
                    ++acknowledged;
                }
            }
            require(!log.bad() && acknowledged == chain.size(), "missing resume acknowledgement");
            const auto& last = chain.back();
            const auto name = "generation-live-" + last.receipt_sha256.substr(0, 24);
            const auto generation = cache / name;
            require(std::filesystem::create_directory(generation), "persistent generation already exists");
            // Keep the session's evidence intact. Copy the final compiled
            // artifacts, not IR, and reauthenticate before activation.
            for (const char* folder : {"batch", "link"})
            {
                std::filesystem::copy(last.directory / folder, generation / folder,
                    std::filesystem::copy_options::recursive);
            }
            require(last.receipt.at("batch_sha256") ==
                digest_regular_file(generation / "batch/native-batch.json").sha256 &&
                last.receipt.at("link_sha256") ==
                digest_regular_file(generation / "link/native-link.json").sha256,
                "persistent generation subreceipt differs");
            verify_digest(generation / from_utf8(json_text(last.receipt.at("library"))),
                last.receipt.at("library_sha256"), last.receipt.at("library_size"));
            publication = publish_live_append(executable_elf, metadata, recompiler, source, tools, last.ir);
            if (replay || direct)
            {
                const auto layout = inspect_game_layout(replay ? replay->session.workspace : direct->workspace,
                    executable_elf);
                publication["known_manifest"] = archive_native_inventory(layout,
                    std::filesystem::absolute(metadata).lexically_normal(), publication.at("inputs"));
            }
            const auto original_generation = cache / from_utf8(json_text(selection.at("pointer").at("generation")));
            const auto original_receipt = read_manifest(original_generation / "generation.json");
            const t_json generation_receipt{{"schema", "ps2-native-source-generation-v1"},
                {"complete", true}, {"inputs", publication.at("inputs")},
                {"target", original_receipt.at("target")}, {"emitter_sha256", original_receipt.at("emitter_sha256")},
                {"compiler_sha256", original_receipt.at("compiler_sha256")}, {"profile", profile},
                {"batch_sha256", last.receipt.at("batch_sha256")}, {"link_sha256", last.receipt.at("link_sha256")},
                {"library", last.receipt.at("library")}, {"library_sha256", last.receipt.at("library_sha256")},
                {"library_size", last.receipt.at("library_size")}, {"runtime_launch_allowed", false}};
            const auto marker = generation / "generation.json";
            std::ofstream generation_output(marker, std::ios::binary);
            generation_output << generation_receipt.dump(2) << '\n';
            generation_output.close();
            require(static_cast<bool>(generation_output), "persistent generation receipt write failed");
            publication["selection"] = select_native_generation_locked(executable_elf, metadata, recompiler,
                source, tools, compiler, emitter, cache, profile,
                s_previous_batch{std::filesystem::path(name), digest_regular_file(marker).sha256});
        }
        const auto log_started = std::chrono::steady_clock::now();
        const auto log_hash = digest_regular_file(request.log).sha256;
        if (stream_output)
        {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - log_started).count();
            std::cout << "Native backend: Session log authenticated (" << elapsed << " ms)" << std::endl;
        }
        t_json receipt{{"schema", direct_plan ?
            (direct->phase == e_direct_phase::game ? "ps2-native-direct-game-session-v1" :
                "ps2-native-direct-boot-pass-v1") :
            replay_plan ? "ps2-native-replay-session-v1" : "ps2-native-headless-session-v1"},
            {"replay_plan", replay_plan ? native_replay_plan_json(*replay_plan) : t_json(nullptr)},
            {"runner_arguments", request.arguments}, {"runner_environment", request.environment},
            {"selection", selection}, {"runner_sha256", runner_sha256}, {"elf_sha256", elf_hash},
            {"exit_code", result.exit_code}, {"timed_out", result.timed_out},
            {"report", stopped}, {"log_sha256", log_hash},
            {"closing_generation_validation_ms", closing_generation_ms},
            {"max_dispatches", max_dispatches}, {"timeout_ms", timeout_ms},
            {"miss_budget", miss_budget}, {"replacement_responses", ordinary_discovery ? 0u : responses},
            {"expanded_functions", expanded_functions},
            {"ordinary_discovery_admissions", ordinary_admissions},
            {"ordinary_lift_cache", ordinary_discovery ?
                t_json{{"hits", ordinary_lift_hits}, {"misses", ordinary_lift_misses}} : t_json(nullptr)},
            {"ordinary_discovery_artifact_guards", ordinary_discovery ?
                t_json{{"guarded", guarded_artifacts}, {"full_hash", ordinary_artifacts.size() - guarded_artifacts}} :
                t_json(nullptr)},
            {"ordinary_discovery_journal", ordinary_discovery ? original_journal : t_json(nullptr)},
            {"live_groups", live_groups ? t_json{{"status", live_status}, {"plan_sha256", group_plan_hash},
                {"acknowledgements", live_acks}, {"active_mask", live_mask ? t_json(*live_mask) : t_json(nullptr)}} :
                t_json(nullptr)},
            {"expansion_budget_reached", budget_reached}, {"replacement", replacement},
            {"replacement_chain", replacement_chain}, {"publication", publication}, {"data_patch", code ? ram_patch : patch},
            {"code_patch", code ? patch : t_json(nullptr)}, {"projected_link", projected_link},
            {"orc_bridge_sha256", effective_bridge.empty() ? t_json(nullptr) : t_json(effective_bridge_hash)},
            {"patch_stage_cache", (orc_bridge || overlay_patch || full_stage) ? t_json{{"key", patch_cache_key(stage_inputs)},
                {"hit", stage_cache_hit}} : t_json(nullptr)},
            {"raw_lift_cache", t_json{{"hits", raw_cache.hits}, {"misses", raw_cache.misses}}},
            {"orc_object_cache", (orc_bridge || unpatched_orc) ? t_json(utf8(object_cache)) : t_json(nullptr)},
            {"replacement_sha256", replacement.is_null() ? t_json(nullptr) : t_json(replacement_hash)},
            {"runtime_launch_allowed", false}};
        if (direct_plan)
        {
            receipt["direct_plan"] = *direct_plan;
            receipt["published_outputs"] = direct->phase != e_direct_phase::boot_expansion &&
                !result.timed_out && (result.exit_code == 0 || result.exit_code == 3 ||
                    result.exit_code == 4) && !stopped.is_null() ?
                publish_direct_preparation_outputs(*direct_plan, dest) : t_json::object();
        }
        const auto temporary = dest / "session.json.tmp";
        std::ofstream stream(temporary, std::ios::binary);
        stream << receipt.dump(2) << '\n';
        stream.close();
        require(static_cast<bool>(stream), "session receipt write failed");
        std::filesystem::rename(temporary, dest / "session.json");
        if (stream_output)
        {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - finishing_started).count();
            std::cout << "Native backend: Session receipt published (finalization "
                << elapsed << " ms)" << std::endl;
        }
        return receipt;
    }

    t_json run_direct_preparation(const s_direct_preparation_request& request,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& compiler,
        const std::filesystem::path& emitter, const std::filesystem::path& runner,
        std::string_view runner_sha256, const std::filesystem::path& session,
        bool stream_output)
    {
        const bool boot = request.phase == e_direct_phase::boot_expansion;
        require(request.phase != e_direct_phase::boot_final, "Direct Boot requires its expansion phase");
        const auto dest = std::filesystem::absolute(session).lexically_normal();
        require(std::filesystem::is_directory(dest.parent_path()) &&
            std::filesystem::canonical(dest.parent_path()) == dest.parent_path() &&
            !std::filesystem::exists(dest) && !std::filesystem::is_symlink(std::filesystem::symlink_status(dest)),
            "Direct session must be fresh");
        const auto plan = plan_direct_preparation_session(request, dest);
        const auto path = [&](const char* key) { return from_utf8(json_text(plan.at(key))); };
        const auto number = [&](const char* key) { return static_cast<unsigned>(json_unsigned(plan.at(key))); };
        const auto root = std::filesystem::canonical(request.workspace);
        const auto [selected_recompiler, selected_runner] = direct_build_tools(plan);
        require(std::filesystem::canonical(recompiler) == selected_recompiler &&
            std::filesystem::canonical(runner) == selected_runner,
            "Direct build directory or configuration differs from supplied tools");
        require(valid_sha256(runner_sha256) && digest_regular_file(runner).sha256 == runner_sha256,
            "Direct game runner digest differs");
        const auto profile = number("profile");
        const auto workers = number("workers");
        const auto timeout = number("timeout_ms");
        const auto reuse = json_boolean(plan.at("no_recompile"));
        const auto relink = json_boolean(plan.at("relink_existing"));
        const auto prepared = prepare_disc_generation(root, path("disc"), recompiler,
            source, tools, compiler, emitter, profile, workers, timeout, stream_output,
            reuse || relink, false, relink, reuse);
        require(from_utf8(json_text(prepared.at("elf"))) == path("elf") &&
            plan_direct_preparation_session(request, dest) == plan,
            "Direct game plan changed during preparation");
        if (json_boolean(plan.at("link_only")))
        {
            require(std::filesystem::create_directory(dest), "Direct link-only session appeared");
            const t_json receipt{{"schema", "ps2-native-direct-link-only-v1"},
                {"plan", plan}, {"preparation", prepared}, {"exit_code", 0u}, {"timed_out", false}};
            std::ofstream output(dest / "link-only.json", std::ios::binary);
            output << receipt.dump(2) << '\n';
            output.close();
            require(static_cast<bool>(output), "Direct link-only receipt write failed");
            return receipt;
        }
        auto selection = prepared.at("selection");
        const auto execute = [&](const s_direct_preparation_request& phase,
                                 const std::filesystem::path& folder)
        {
            const auto current = plan_direct_preparation_session(phase, folder);
            for (const char* key : {"elf", "disc", "work", "build", "configuration", "profile",
                                    "workers", "timeout_ms", "outputs", "input_hashes",
                                    "iop_catalogue", "iop_catalogue_error",
                                    "diagnostic_targets", "diagnostic_previous"})
            {
                require(current.at(key) == plan.at(key), "Direct preparation input changed between phases");
            }
            const auto budget = static_cast<unsigned>(json_unsigned(current.at("miss_budget")));
            const auto dispatches = static_cast<std::uint32_t>(json_unsigned(current.at("max_dispatches")));
            return run_active_generation(path("elf"), from_utf8(json_text(prepared.at("metadata"))),
                recompiler, source, tools, compiler, emitter, from_utf8(json_text(prepared.at("cache"))),
                profile, runner, runner_sha256, folder, dispatches, timeout, budget, workers,
                budget != 0, {}, false, {}, false, false, {}, false, {}, {}, stream_output,
                selection, phase);
        };
        if (!boot)
        {
            const auto result = execute(request, dest);
            return t_json{{"schema", "ps2-native-direct-game-v1"}, {"preparation", prepared},
                {"session", result}, {"exit_code", result.at("exit_code")}, {"timed_out", result.at("timed_out")}};
        }
        require(std::filesystem::create_directory(dest), "Direct Boot session appeared");
        auto catalogue = plan.at("iop_catalogue");
        auto catalogue_error = json_text(plan.at("iop_catalogue_error"));
        const auto catalogue_path = dest / (json_boolean(plan.at("quick_probe")) ?
            "quick-probe-iop-disc-catalog.json" : "iop-disc-catalog.json");
        const auto write_catalogue = [&](const t_json& value)
        {
            // The Boot session is fresh and private; publication uses a
            // temporary file and preserves static evidence separately.
            const auto target = catalogue_path;
            require(!std::filesystem::exists(target) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(target)),
                "Direct IOP catalogue destination appeared");
            const auto temporary = dest / ".iop-catalogue.tmp";
            require(!std::filesystem::exists(temporary) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(temporary)),
                "Direct IOP catalogue staging appeared");
            std::ofstream output(temporary, std::ios::binary);
            output << value.dump(2) << '\n';
            output.close();
            require(static_cast<bool>(output), "Direct IOP catalogue write failed");
            std::filesystem::rename(temporary, target);
        };
        if (!catalogue.is_null())
        {
            // Retain the pre-execution evidence even if the runner fails.
            const auto initial = dest / "iop-static-catalog.json";
            std::ofstream output(initial, std::ios::binary);
            output << catalogue.dump(2) << '\n';
            output.close();
            require(static_cast<bool>(output), "Direct static IOP catalogue write failed");
            if (stream_output)
            {
                std::cout << "IOP disc discovery: " << catalogue.at("resolved_count") << '/'
                    << catalogue.at("candidates").size() << " candidates resolved; no modules started" << std::endl;
            }
        }
        else if (stream_output && !catalogue_error.empty())
        {
            std::cout << "IOP disc discovery unavailable: " << catalogue_error << std::endl;
        }
        const auto limit = number("expansion_passes");
        const auto budget = number("miss_budget");
        const bool quick = json_boolean(plan.at("quick_probe"));
        const auto valid_stop = [](const t_json& result)
        {
            const auto code = json_unsigned(result.at("exit_code"));
            return !json_boolean(result.at("timed_out")) && (code == 0 || code == 3 || code == 4) &&
                !result.at("report").is_null();
        };
        auto passes = t_json::array();
        t_json result;
        std::filesystem::path last;
        bool exhausted = false;
        for (unsigned pass = 1; pass <= limit; ++pass)
        {
            const auto name = "expansion-" + std::to_string(pass);
            last = dest / name;
            if (stream_output)
            {
                std::cout << "=== Expansion pass " << pass << '/' << limit
                          << " (up to " << budget << " new functions) ===" << std::endl;
            }
            result = execute(request, last);
            const auto& publication = result.at("publication");
            const auto& report = result.at("report");
            const auto added = publication.is_null() ? 0u : json_unsigned(publication.at("appended_functions"));
            exhausted = valid_stop(result) && added >= budget &&
                json_unsigned(result.at("exit_code")) == 3u &&
                json_boolean(result.at("expansion_budget_reached")) &&
                json_unsigned(report.at("exit_reason")) == 3u &&
                json_unsigned(report.at("dispatch_status")) == 0u &&
                json_unsigned(report.at("final_pc")) != 0u;
            passes.push_back(t_json{{"directory", name},
                {"receipt_sha256", digest_regular_file(last / "session.json").sha256},
                {"appended_functions", added}, {"retry_eligible", exhausted},
                {"exit_code", result.at("exit_code")}});
            if (!publication.is_null())
            {
                selection = publication.at("selection");
            }
            if (!exhausted || pass == limit)
            {
                break;
            }
        }
        auto published = t_json::object();
        t_json final = nullptr;
        if (valid_stop(result))
        {
            if (quick)
            {
                const auto current = plan_direct_preparation_session(request, last);
                require(current == result.at("direct_plan"), "Direct Quick probe publication plan changed");
                published = publish_direct_preparation_outputs(current, last);
            }
            else
            {
                auto replay = request;
                replay.phase = e_direct_phase::boot_final;
                last = dest / "final";
                if (stream_output)
                {
                    std::cout << "=== Final traced replay: " << utf8(last / "runner.log")
                              << " ===" << std::endl;
                }
                result = execute(replay, last);
                final = t_json{{"directory", "final"},
                    {"receipt_sha256", digest_regular_file(last / "session.json").sha256},
                    {"exit_code", result.at("exit_code")}};
                published = result.at("published_outputs");
            }
        }
        t_json catalogue_receipt = nullptr;
        if (!catalogue.is_null())
        {
            // Quick probe and failed expansion retain only static evidence.
            // A valid final stopped report binds the sole runtime log.
            if (!quick && !final.is_null() && valid_stop(result))
            {
                try
                {
                    catalogue = reconcile_iop_loadfile(catalogue, last / "runner.log",
                        json_text(result.at("log_sha256")));
                }
                catch (const std::exception& error)
                {
                    catalogue_error = error.what();
                    if (stream_output)
                    {
                        std::cout << "IOP committed LOADFILE evidence unavailable: "
                            << catalogue_error << std::endl;
                    }
                }
            }
            write_catalogue(catalogue);
            catalogue_receipt = t_json{{"file", utf8(catalogue_path.filename())},
                {"sha256", digest_regular_file(catalogue_path).sha256},
                {"runtime_evidence_source", catalogue.at("runtime_evidence_source")}};
        }
        const t_json summary{{"schema", "ps2-native-direct-boot-v1"}, {"preparation", prepared},
            {"iop_catalogue", catalogue_receipt}, {"iop_catalogue_error", catalogue_error},
            {"quick_probe", quick}, {"expansion_passes", passes}, {"budget_exhausted", exhausted},
            {"final_replay", final}, {"published_outputs", published},
            {"exit_code", result.at("exit_code")}, {"timed_out", result.at("timed_out")}};
        const auto pending = dest / "boot-summary.json.tmp";
        std::ofstream output(pending, std::ios::binary);
        output << summary.dump(2) << '\n';
        output.close();
        require(static_cast<bool>(output), "Direct Boot summary write failed");
        std::filesystem::rename(pending, dest / "boot-summary.json");
        return summary;
    }

    t_json link_staged_miss(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile, const std::filesystem::path& staged,
        std::string_view stage_sha256, const std::filesystem::path& output, unsigned workers)
    {
        const c_file_lock ir_lock(shared_ir_lock_path(metadata));
        const auto cache = std::filesystem::absolute(directory).lexically_normal();
        require(std::filesystem::is_directory(cache) && std::filesystem::canonical(cache) == cache,
            "native generation cache must be an ordinary existing directory");
        const c_file_lock pointer_lock(cache / ".native-active.lock");
        return link_staged_miss_locked(elf, metadata, recompiler, source, tools, compiler,
            emitter, cache, profile, staged, stage_sha256, output, workers);
    }
}
