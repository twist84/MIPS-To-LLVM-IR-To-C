#include "backend_json_detail.h"
#include "arithmetic_identity.h"
#include "native_activation_detail.h"
#include "native_session_admission.h"
#include "native_session_discovery.h"
#include "native_session_finalisation.h"
#include "native_session_patch.h"
#include "native_patch_compilation.h"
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
#include <utility>

namespace ps2_backend
{
    namespace
    {
        using native_activation_detail::require;
        using native_activation_detail::utf8;
        using native_activation_detail::from_utf8;
        using native_activation_detail::verify_digest;
        using native_activation_detail::archive_native_inventory;
        using native_activation_detail::s_replacement_prefix;
        using native_activation_detail::select_native_generation_locked;
        using native_session_admission::validate_session_request;
        using native_session_admission::validate_session_plans;
        using native_session_admission::validate_session_patch_selection;
        using native_session_discovery::s_cache_miss_request;
        using native_session_discovery::s_ordinary_ownership;
        using native_session_discovery::s_ordinary_journal;
        using native_session_discovery::validate_session_discovery_record;
        using native_session_discovery::read_discovery_journal;
        using native_session_discovery::read_cache_miss_request;
        using native_session_discovery::publish_cache_miss_response;
        using native_session_discovery::publish_discovery_journal;
        using native_session_discovery::ordinary_lift_location;
        using native_session_discovery::ordinary_lift_exists;
        using native_session_discovery::publish_retained_ordinary_lift;
        using native_session_discovery::guard_ordinary_discovery;
        using native_session_discovery::read_ordinary_ownership;
        using native_session_discovery::initialise_ordinary_journal;
        using native_session_discovery::stage_session_aot_miss;
        using native_session_finalisation::finalise_session_caches_locked;
        using native_session_finalisation::publish_session_receipt;
        using native_session_finalisation::validate_replacement_chain;
        using native_session_finalisation::publish_session_append_locked;
        using native_session_patch::prepare_session_patch_locked;
        using native_session_patch::validate_combined_session_patch;
        using native_session_patch::validate_session_overlay;
        using native_session_patch::collect_session_live_acks;
        using native_session_patch::prepare_scheduled_patch_controls;
        using native_session_patch::prepare_live_patch_controls;
    }

    namespace
    {
        using native_patch_detail::s_code_patch;
        using native_patch_detail::hash_bytes;
        using native_patch_detail::hex_word;
        using native_patch_detail::mapped_word;
        using native_patch_detail::prepare_code_patch;
        using native_patch_detail::instruction_set;

        using native_patch_detail::lift_pair_arm;
        using native_patch_detail::patch_cache_key;
        using native_patch_detail::require_patch_cache_directory;

        void verify_arithmetic_query(const std::filesystem::path& tool,
            const std::filesystem::path& directory, const std::filesystem::path& log,
            std::string_view expected_policy, std::string_view expected_sha256,
            const char* argument = "--arithmetic-policy")
        {
            const auto executable = std::filesystem::absolute(tool).lexically_normal();
            require(digest_regular_file(executable).sha256 == expected_sha256,
                "arithmetic query executable differs");
            s_process_request query;
            query.executable = executable;
            query.working_directory = directory;
            query.log = log;
            query.arguments = {argument};
            query.timeout_ms = 10000u;
            const auto result = supervise_process(query);
            require(!result.timed_out && result.exit_code == 0u &&
                digest_regular_file(executable).sha256 == expected_sha256,
                "arithmetic policy query failed");
            const auto digest = digest_regular_file(log);
            require(digest.size <= 256u, "invalid arithmetic policy query output");
            std::ifstream stream(log, std::ios::binary);
            std::string output(static_cast<std::size_t>(digest.size), '\0');
            stream.read(output.data(), static_cast<std::streamsize>(output.size()));
            require(static_cast<bool>(stream) && stream.peek() == std::char_traits<char>::eof() &&
                digest_regular_file(log).sha256 == digest.sha256,
                "arithmetic policy query output changed");
            const std::string policy(expected_policy);
            require(output == policy + "\n" || output == policy + "\r\n",
                "arithmetic policy query differs");
        }

        s_process_request prepare_session_process_request(const std::filesystem::path& executable,
            const std::filesystem::path& executable_elf, const std::filesystem::path& library,
            const std::filesystem::path& dest, const std::filesystem::path& report,
            std::uint32_t max_dispatches, bool stream_output,
            const std::optional<s_native_replay_plan>& replay_plan,
            const std::optional<t_json>& direct_plan, const std::optional<s_direct_preparation_request>& direct)
        {
            s_process_request request;
            request.executable = executable;
            request.working_directory = dest;
            request.log = dest / "runner.log";
            request.relay_output = stream_output;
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
            return request;
        }

        struct s_session_object_cache
        {
            std::filesystem::path directory;
            t_json identity = nullptr;
            std::string marker_hash;
        };

        // The active generation lock remains owned by the caller.
        s_session_object_cache prepare_session_object_cache(bool enabled, const std::filesystem::path& cache,
            const std::filesystem::path& effective_bridge, const std::string& effective_bridge_hash,
            const t_json& selection, std::string_view runner_sha256, t_options& environment)
        {
            s_session_object_cache object_cache;
            if (enabled)
            {
                require(digest_regular_file(effective_bridge).sha256 == effective_bridge_hash, "ORC bridge changed");
                environment["PS2_EE_JIT_LIBRARY"] = utf8(effective_bridge);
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
                object_cache.directory = root / key.substr(0, 24);
                object_cache.identity = t_json{{"key", key}, {"inputs", identity}};
                const bool created = std::filesystem::create_directory(object_cache.directory);
                require_patch_cache_directory(object_cache.directory);
                const auto marker = object_cache.directory / "identity.json";
                if (created)
                {
                    backend_detail::write_indented_json(marker, object_cache.identity, "ORC object cache identity write failed");
                }
                object_cache.marker_hash = digest_regular_file(marker).sha256;
                require(read_manifest(marker) == object_cache.identity &&
                    digest_regular_file(marker).sha256 == object_cache.marker_hash,
                    "ORC object cache namespace identity differs");
                environment["PS2_EE_ORC_OBJECT_CACHE"] = utf8(object_cache.directory);
            }
            return object_cache;
        }

        void validate_session_object_cache(const std::filesystem::path& effective_bridge,
            const std::string& effective_bridge_hash, const s_session_object_cache& object_cache)
        {
            require(digest_regular_file(effective_bridge).sha256 == effective_bridge_hash, "ORC bridge changed");
            require_patch_cache_directory(object_cache.directory);
            const auto marker = object_cache.directory / "identity.json";
            require(digest_regular_file(marker).sha256 == object_cache.marker_hash &&
                read_manifest(marker) == object_cache.identity, "ORC object cache namespace changed");
        }

        struct s_ordinary_miss_progress
        {
            unsigned lift_hits = 0;
            unsigned lift_misses = 0;
            std::optional<t_json> pending;
            std::filesystem::path pending_folder;
            std::chrono::steady_clock::time_point started{};
        };

        // Both locks and the authenticated artifact guards remain owned by the supervisor.
        // The validator is the original session-specific closure and is called synchronously.
        std::string stage_session_ordinary_miss(
            const std::filesystem::path& protocol, unsigned sequence, const s_cache_miss_request& miss_request,
            const std::filesystem::path& recompiler, const std::filesystem::path& executable_elf,
            const std::vector<std::uint8_t>& original_image, const s_elf_mapping& original_mapping,
            const std::set<std::uint32_t>& ordinary_reserved, const std::set<std::uint32_t>& ordinary_blocks,
            const std::map<std::uint32_t, t_json>& journal_entries, const std::filesystem::path& ordinary_lift_root,
            const t_json& journal, const t_json& session_inputs, s_ordinary_miss_progress& ordinary_progress,
            bool stream_output, const auto& validate_ordinary_inputs)
        {
            const auto& address = miss_request.address;
            const auto pc = miss_request.pc;
            ordinary_progress.started = std::chrono::steady_clock::now();
            if (stream_output)
            {
                std::cout << "Native backend: Guest paused for ORC miss " << address
                    << ", request " << sequence << "; validating and lifting" << std::endl;
            }
            require(!ordinary_progress.pending && !ordinary_reserved.contains(pc) && !ordinary_blocks.contains(pc) &&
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
                std::filesystem::path{} : ordinary_lift_location(ordinary_lift_root, journal, session_inputs, previous_record->second);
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
                ++ordinary_progress.lift_hits;
            }
            else
            {
                const auto lifted = lift_pair_arm(recompiler, executable_elf, folder / "lift", pc, nullptr, true);
                lifted_module = lifted.module;
                words = instruction_set(lifted.function, "owned_instruction_pcs");
                blocks = instruction_set(lifted.function, "block_pcs");
                ++ordinary_progress.lift_misses;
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
            ordinary_progress.pending = t_json{{"sequence", sequence}, {"blocks", blocks},
                {"plan_sha256", digest_regular_file(plan).sha256}, {"record", record}};
            ordinary_progress.pending_folder = folder;
            auto response = "jit=" + utf8(plan);
            require(response.find_first_of("\r\n") == response.npos, "invalid ordinary response path");
            if (stream_output)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - ordinary_progress.started).count();
                const auto ms = [](auto duration)
                {
                    return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
                };
                std::cout << "Native backend: ORC miss phases (ms): precheck="
                    << ms(validated_at - ordinary_progress.started)
                    << ", lift=" << ms(lifted_at - validated_at)
                    << " (" << (lift_hit ? "cache hit" : "fresh") << ")"
                    << ", plan=" << ms(plan_written_at - lifted_at)
                    << ", recheck=" << ms(revalidated_at - plan_written_at) << std::endl;
                std::cout << "Native backend: ORC miss plan ready (" << elapsed
                    << " ms); awaiting runner admission" << std::endl;
            }
            return response;
        }

        // The supervisor holds both generation locks and retains the artifact guards.
        void collect_session_ordinary_ack(
            const std::filesystem::path& cache, const std::filesystem::path& discovery_journal,
            const std::filesystem::path& ordinary_lift_root, const t_json& session_inputs,
            const std::vector<std::uint8_t>& original_image, const s_elf_mapping& original_mapping,
            s_ordinary_miss_progress& ordinary_progress, std::map<std::uint32_t, t_json>& journal_entries,
            t_json& journal, t_json& original_journal, std::set<std::uint32_t>& ordinary_blocks,
            t_json& ordinary_admissions, bool stream_output, const auto& validate_ordinary_inputs)
        {
            if (!ordinary_progress.pending)
            {
                return;
            }
            const auto accepted = ordinary_progress.pending_folder / "accepted.txt";
            if (!std::filesystem::exists(accepted) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(accepted)))
            {
                return;
            }
            validate_ordinary_inputs();
            const auto& pending = *ordinary_progress.pending;
            const auto expected = std::to_string(json_unsigned(pending.at("record").at("entry"))) + "\n";
            require(digest_regular_file(accepted).sha256 == hash_bytes(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(expected.data()), expected.size())) &&
                pending.at("plan_sha256") == digest_regular_file(ordinary_progress.pending_folder / "plan.txt").sha256 &&
                pending.at("record").at("ir_sha256") == digest_regular_file(ordinary_progress.pending_folder / "module.ll").sha256,
                "ordinary discovery acknowledgement or staged identity differs");
            const auto entry = validate_session_discovery_record(pending.at("record"), original_image, original_mapping);
            const auto [it, inserted] = journal_entries.emplace(entry, pending.at("record"));
            require(inserted || it->second == pending.at("record"), "conflicting original discovery evidence");
            require(journal_entries.size() <= 4096u, "original discovery entry budget exceeded");
            if (inserted)
            {
                publish_discovery_journal(cache, discovery_journal, journal_entries, journal, original_journal);
            }
            publish_retained_ordinary_lift(ordinary_lift_root, journal, session_inputs, ordinary_progress.pending_folder, pending);
            for (const auto& value : json_array(pending.at("blocks")))
            {
                ordinary_blocks.insert(patch_pc(value));
            }
            ordinary_admissions.push_back(pending);
            if (stream_output)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - ordinary_progress.started).count();
                std::cout << "Native backend: ORC miss " << hex_word(entry)
                    << " acknowledged and journal verified (" << elapsed << " ms)" << std::endl;
            }
            ordinary_progress.pending.reset();
        }

        void validate_stopped_patch_inputs(const std::filesystem::path& executable_elf,
            const std::filesystem::path& metadata, const std::filesystem::path& tools,
            const std::filesystem::path& dest, const std::optional<s_data_patch_selection>& data_patch,
            const std::optional<s_data_patch_selection>& combined_ram,
            bool overlay_patch, const std::optional<s_orc_bridge>& orc_bridge,
            const native_session_patch::s_session_patch_stage& patch_stage,
            const native_session_admission::s_session_patch_selection& patch_selection)
        {
            const auto& code = patch_selection.code;
            const auto& patch = patch_selection.patch;
            const auto& ram_patch = patch_selection.ram_patch;
            if (data_patch)
            {
                require(patch.at("plan_sha256") == digest_regular_file(patch_stage.patch_plan).sha256 &&
                    (code ? prepare_code_patch(executable_elf, metadata, *data_patch, tools,
                            overlay_patch || orc_bridge.has_value(), orc_bridge.has_value(),
                            overlay_patch || orc_bridge.has_value()).receipt :
                        prepare_data_patch(executable_elf, metadata, *data_patch)) == patch,
                    "patch inputs changed during execution");
                if (combined_ram)
                {
                    validate_combined_session_patch(executable_elf, metadata, dest,
                        combined_ram, ram_patch, patch, patch_stage.projected_link);
                    require(ram_patch.at("plan_sha256") == digest_regular_file(patch_stage.ram_plan).sha256,
                        "combined RAM plan changed");
                }
                if (code)
                {
                    require(patch.at("projected_elf_sha256") == digest_regular_file(dest / "projected/patched.elf").sha256 &&
                        patch_stage.projected_link.at("metadata_sha256") == digest_regular_file(dest / "projected/ir/matched-metadata.json").sha256,
                        "projected patch inputs changed");
                    if (!orc_bridge)
                    {
                        verify_digest(from_utf8(json_text(patch_stage.projected_link.at("library"))),
                            patch_stage.projected_link.at("library_sha256"), patch_stage.projected_link.at("library_size"));
                        require(patch_stage.projected_link.at("link_sha256") ==
                            digest_regular_file(dest / "projected/link/native-link.json").sha256 &&
                            patch_stage.projected_link.at("batch_sha256") ==
                            digest_regular_file(dest / "projected/batch/native-batch.json").sha256,
                            "projected patch receipts changed");
                    }
                }
            }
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
        const auto [bridge, executable, dest, mixed] = validate_session_request(runner, runner_sha256,
            session, max_dispatches, timeout_ms, miss_budget, workers, persist_discovery,
            data_patch, executable_patch, combined_ram, sparse_patch, overlay_patch, orc_bridge,
            live_groups, diagnostic_masks, replay, stream_output, expected_selection, direct,
            deferred_preparation);
        const c_file_lock ir_lock(shared_ir_lock_path(metadata));
        const auto cache = std::filesystem::absolute(directory).lexically_normal();
        require(std::filesystem::is_directory(cache) && std::filesystem::canonical(cache) == cache,
            "native generation cache must be an ordinary existing directory");
        const c_file_lock pointer_lock(cache / ".native-active.lock");
        const native_activation_detail::s_session_generation generation_inputs{
            metadata, recompiler, source, tools, compiler, emitter, cache, profile};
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
        const auto [direct_plan, replay_plan] = validate_session_plans(direct, replay, dest,
            executable_elf, profile, workers, max_dispatches, timeout_ms, miss_budget,
            persist_discovery, expected_selection, data_patch, combined_ram, executable_patch,
            sparse_patch, overlay_patch, live_groups, orc_bridge, bridge);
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
        const auto patch_selection = validate_session_patch_selection(
            executable_elf, metadata, tools, data_patch, combined_ram, replay_plan,
            orc_bridge, executable_patch, sparse_patch, overlay_patch, mixed, live_groups, miss_budget);
        const auto& [ram_patch, code, scheduled_code, scheduled_ram, patch] = patch_selection;
        require(std::filesystem::create_directory(dest), "session directory appeared");
        const auto report = dest / "runner-report.json";
        auto request = prepare_session_process_request(executable, executable_elf, library,
            dest, report, max_dispatches, stream_output, replay_plan, direct_plan, direct);
        const auto patch_stage = prepare_session_patch_locked(elf, executable_elf,
            generation_inputs, dest, workers, runner_sha256, sparse_patch,
                overlay_patch, full_stage, stream_output, orc_bridge, replay_plan, data_patch,
                combined_ram, patch_selection, selection, session_inputs, request);
        const auto validate_combined = [&]()
        {
            validate_combined_session_patch(executable_elf, metadata, dest,
                combined_ram, ram_patch, patch, patch_stage.projected_link);
        };
        request.environment = replay_plan ? replay_plan->environment : t_options{{"PS2_HOST_AUDIO", "0"}};
        if (direct_plan)
        {
            request.environment = direct_plan->at("session_environment").get<t_options>();
        }
        if (session_inputs.contains("arithmetic_policy"))
        {
            const auto& policy = json_text(session_inputs.at("arithmetic_policy"));
            verify_arithmetic_query(recompiler, dest, dest / "ee-arithmetic-policy.log",
                policy, json_text(session_inputs.at("host_sources").at("ee_recomp")));
            verify_arithmetic_query(executable, dest, dest / "runner-arithmetic-policy.log",
                policy, runner_sha256);
            const std::uint32_t vu1_abi = backend_detail::arithmetic_vu1_abi(policy);
            require(vu1_abi != 0u, "unsupported session arithmetic policy");
            verify_arithmetic_query(executable, dest, dest / "runner-vu1-aot-abi.log",
                std::to_string(vu1_abi), runner_sha256, "--vu1-aot-abi");
            if (replay_plan && !replay_plan->vu1_static_manifest.empty())
            {
                const auto marker = replay_plan->vu1_static_manifest.parent_path() /
                    "vu1-static-receipt.json";
                const auto marker_hash = digest_regular_file(marker).sha256;
                require(marker_hash == replay_plan->vu1_static_receipt_sha256,
                    "static VU1 receipt changed since planning");
                const auto receipt = read_manifest(marker);
                if (replay_plan->vu1_register_pilots)
                {
                    require(receipt.contains("register_pilots") &&
                        json_unsigned(receipt.at("register_pilots")) == *replay_plan->vu1_register_pilots,
                        "static VU1 register pilot mask differs");
                }
                if (receipt.contains("arithmetic_policy") || receipt.contains("vu1_aot_abi"))
                {
                    require(receipt.at("arithmetic_policy") == policy &&
                        json_unsigned(receipt.at("vu1_aot_abi")) == vu1_abi,
                        "static VU1 arithmetic policy differs");
                }
                else
                {
                    // Legacy receipts do not declare the policy. Their actual
                    // object metadata still has to pass the strict runner ABI.
                    require(vu1_abi == 20u, "approximate static VU1 requires policy receipt");
                }
                require(digest_regular_file(marker).sha256 == marker_hash,
                    "static VU1 policy receipt changed");
            }
            request.environment["PS2_EE_ARITHMETIC_POLICY"] = policy;
        }
        if (overlay_patch || orc_bridge)
        {
            request.environment["PS2_EE_DIRECT_DISPATCH"] = "1";
        }
        const auto object_cache = prepare_session_object_cache(orc_bridge.has_value() || unpatched_orc,
            cache, effective_bridge, effective_bridge_hash, selection, runner_sha256, request.environment);
        const auto validate_overlay = [&](bool acknowledged)
        {
            validate_session_overlay(acknowledged, overlay_patch, orc_bridge,
                patch_stage.projected_link, dest, bridge, object_cache.directory);
        };
        validate_overlay(false);
        prepare_scheduled_patch_controls(dest, patch_stage.projected_link, scheduled_code, scheduled_ram, request);
        auto live_controls = prepare_live_patch_controls(live_groups,
                executable_elf, dest, code, data_patch, combined_ram, patch_stage.projected_link,
                diagnostic_masks, replay_plan, request);
        const auto collect_live_acks = [&]()
        {
            collect_session_live_acks(live_groups, live_controls);
        };
        if (live_groups)
        {
            request.on_poll = collect_live_acks;
        }
        const bool ordinary_discovery = (orc_bridge.has_value() || unpatched_orc) && miss_budget != 0;
        const auto ordinary_guards = guard_ordinary_discovery(ordinary_discovery, executable_elf, elf_hash,
            executable, runner_sha256, library, selection, effective_bridge, effective_bridge_hash,
            recompiler, session_inputs, stream_output);
        const auto original_image = ordinary_discovery ? read_elf_bytes(executable_elf) : std::vector<std::uint8_t>{};
        const auto original_mapping = ordinary_discovery ? load_segments(original_image) : s_elf_mapping{};
        const auto discovery_journal = cache / "jit-discovery.json";
        const auto ordinary_lift_root = cache / "jit-lifts";
        s_ordinary_miss_progress ordinary_progress;
        t_json ordinary_admissions = t_json::array();
        const auto journal_on_disk = [&]()
        {
            return read_discovery_journal(discovery_journal);
        };
        auto ordinary_ownership = ordinary_discovery ?
            read_ordinary_ownership(metadata, code, dest, patch_stage.projected_link) : s_ordinary_ownership{};
        auto ordinary_journal = ordinary_discovery ?
            initialise_ordinary_journal(ordinary_lift_root, discovery_journal, session_inputs,
                elf_hash, original_image, original_mapping) : s_ordinary_journal{};
        const auto validate_ordinary_inputs = [&]()
        {
            require(ordinary_discovery && ordinary_guards.artifacts.size() == 5u,
                "ordinary discovery artifact authentication missing");
            for (const auto& artifact : ordinary_guards.artifacts)
            {
                artifact->verify();
            }
            require(digest_regular_file(cache / "native-active.json").sha256 == active_hash &&
                journal_on_disk() == ordinary_journal.original, "ordinary discovery inputs changed");
            if (code)
            {
                require(patch.at("plan_sha256") == digest_regular_file(patch_stage.patch_plan).sha256 &&
                    prepare_code_patch(executable_elf, metadata, *data_patch, tools, true, true, true).receipt == patch &&
                    patch.at("projected_elf_sha256") == digest_regular_file(dest / "projected/patched.elf").sha256 &&
                    patch_stage.projected_link.at("metadata_sha256") == digest_regular_file(dest / "projected/ir/matched-metadata.json").sha256,
                    "patched discovery inputs changed");
                validate_overlay(true);
            }
            if (combined_ram)
            {
                validate_combined();
                require(ram_patch.at("plan_sha256") == digest_regular_file(patch_stage.ram_plan).sha256,
                    "patched discovery RAM plan changed");
            }
        };
        const auto collect_ordinary = [&]()
        {
            collect_session_ordinary_ack(cache, discovery_journal, ordinary_lift_root, session_inputs,
                original_image, original_mapping, ordinary_progress, ordinary_journal.entries, ordinary_journal.current,
                ordinary_journal.original, ordinary_ownership.blocks, ordinary_admissions, stream_output, validate_ordinary_inputs);
        };
        request.timeout_ms = timeout_ms;
        // Both locks are already held; never reacquire the same OS lock.
        require(digest_regular_file(executable).sha256 == runner_sha256 &&
            digest_regular_file(library).sha256 == json_text(selection.at("library_sha256")),
            "launch artifacts changed");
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
                const auto miss_request = read_cache_miss_request(request_path, sequence);
                if (!miss_request)
                {
                    return;
                }
                std::string response = "STOP";
                if (expanded_functions < miss_budget && ordinary_discovery)
                {
                    collect_ordinary();
                    response = stage_session_ordinary_miss(protocol, sequence, *miss_request,
                        recompiler, executable_elf, original_image, original_mapping,
                        ordinary_ownership.reserved, ordinary_ownership.blocks, ordinary_journal.entries, ordinary_lift_root,
                        ordinary_journal.current, session_inputs, ordinary_progress, stream_output, validate_ordinary_inputs);
                    ++responses;
                    ++expanded_functions;
                }
                else if (expanded_functions < miss_budget)
                {
                    auto staged = stage_session_aot_miss(executable_elf, generation_inputs,
                        dest, workers, elf_hash, sequence,
                        *miss_request, table_limit, miss_budget, expanded_functions, stream_output,
                        sibling_tables, chain);
                    response = std::move(staged.response);
                    ++responses;
                    expanded_functions += staged.added;
                }
                else
                {
                    budget_reached = true;
                }
                publish_cache_miss_response(protocol, suffix, sequence, response,
                    request_path, miss_request->sha256, stream_output);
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
            require(live_controls.live_acks.size() == diagnostic_masks.size() + 1,
                "diagnostic live group acknowledgements incomplete");
        }
        if (ordinary_discovery)
        {
            collect_ordinary();
            require(!ordinary_progress.pending, "unacknowledged ordinary discovery admission");
            require(digest_regular_file(effective_bridge).sha256 == effective_bridge_hash &&
                journal_on_disk() == ordinary_journal.original, "ordinary discovery bridge or journal changed");
            // The common closing generation check below also covers discovery.
            // Do not rescan the same immutable baseline for each consumer.
        }
        validate_stopped_patch_inputs(executable_elf, metadata, tools, dest, data_patch,
            combined_ram, overlay_patch, orc_bridge, patch_stage, patch_selection);
        validate_overlay(!result.timed_out && result.exit_code != 1 && result.exit_code != 2);
        if (orc_bridge || unpatched_orc)
        {
            validate_session_object_cache(effective_bridge, effective_bridge_hash, object_cache);
        }
        const auto closing_generation_ms = finalise_session_caches_locked(elf, generation_inputs, dest, session_inputs,
            selection, ordinary_discovery, orc_bridge || overlay_patch || full_stage,
            !result.timed_out && result.exit_code != 1 && result.exit_code != 2,
            patch_stage, stream_output);
        const auto replacement_chain = validate_replacement_chain(chain, executable_elf,
            metadata, recompiler, source, tools);
        t_json stopped = nullptr;
        if (!result.timed_out && std::filesystem::exists(report))
        {
            stopped = read_stopped_runtime_report(report, max_dispatches);
        }
        require(digest_regular_file(executable).sha256 == runner_sha256 &&
            digest_regular_file(executable_elf).sha256 == elf_hash &&
            digest_regular_file(library).sha256 == json_text(selection.at("library_sha256")) &&
            digest_regular_file(cache / "native-active.json").sha256 == active_hash,
            "session artifacts changed during execution");
        const auto publication = publish_session_append_locked(persist_discovery, chain, result,
            stopped, request, executable_elf, generation_inputs, selection, replay, direct);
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
                t_json{{"hits", ordinary_progress.lift_hits}, {"misses", ordinary_progress.lift_misses}} : t_json(nullptr)},
            {"ordinary_discovery_artifact_guards", ordinary_discovery ?
                t_json{{"guarded", ordinary_guards.guarded}, {"full_hash", ordinary_guards.artifacts.size() - ordinary_guards.guarded}} :
                t_json(nullptr)},
            {"ordinary_discovery_journal", ordinary_discovery ? ordinary_journal.original : t_json(nullptr)},
            {"live_groups", live_groups ? t_json{{"status", live_controls.live_status}, {"plan_sha256", live_controls.group_plan_hash},
                {"acknowledgements", live_controls.live_acks}, {"active_mask", live_controls.live_mask ? t_json(*live_controls.live_mask) : t_json(nullptr)}} :
                t_json(nullptr)},
            {"expansion_budget_reached", budget_reached},
            {"replacement", chain.empty() ? t_json(nullptr) : chain.back().receipt},
            {"replacement_chain", replacement_chain}, {"publication", publication}, {"data_patch", code ? ram_patch : patch},
            {"code_patch", code ? patch : t_json(nullptr)}, {"projected_link", patch_stage.projected_link},
            {"orc_bridge_sha256", effective_bridge.empty() ? t_json(nullptr) : t_json(effective_bridge_hash)},
            {"patch_stage_cache", (orc_bridge || overlay_patch || full_stage) ? t_json{{"key", patch_cache_key(patch_stage.stage_inputs)},
                {"hit", patch_stage.stage_cache_hit}} : t_json(nullptr)},
            {"raw_lift_cache", t_json{{"hits", patch_stage.raw_cache.hits}, {"misses", patch_stage.raw_cache.misses}}},
            {"orc_object_cache", (orc_bridge || unpatched_orc) ? t_json(utf8(object_cache.directory)) : t_json(nullptr)},
            {"replacement_sha256", chain.empty() ? t_json(nullptr) : t_json(chain.back().receipt_sha256)},
            {"runtime_launch_allowed", false}};
        if (direct_plan)
        {
            receipt["direct_plan"] = *direct_plan;
            receipt["published_outputs"] = direct->phase != e_direct_phase::boot_expansion &&
                !result.timed_out && (result.exit_code == 0 || result.exit_code == 3 ||
                    result.exit_code == 4) && !stopped.is_null() ?
                publish_direct_preparation_outputs(*direct_plan, dest) : t_json::object();
        }
        publish_session_receipt(dest, receipt, finishing_started, stream_output);
        return receipt;
    }

}
