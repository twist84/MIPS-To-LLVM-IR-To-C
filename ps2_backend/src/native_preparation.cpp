#include "native_activation_detail.h"
#include "ps2_backend/native_emit.h"
#include "ps2_backend/function_ownership.h"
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
#include "ps2_backend/runtime_report.h"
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
        using native_activation_detail::require;
        using native_activation_detail::utf8;
        using native_activation_detail::from_utf8;
        using native_activation_detail::verify_digest;
        using native_activation_detail::archive_native_inventory;
        using native_activation_detail::incremental_validation_requested;
        using native_activation_detail::select_native_generation_locked;
    }

    // Store guest-only recovery evidence, never a legacy executable
    // cache receipt. The caller owns the canonical shared IR lock.
    t_json native_activation_detail::archive_native_inventory(const s_game_layout& layout,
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

}
