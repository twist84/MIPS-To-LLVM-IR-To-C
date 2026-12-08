#include "native_session_patch.h"
#include "native_activation_detail.h"
#include "ps2_backend/catalogue.h"

#include <charconv>
#include <fstream>
#include <iostream>

namespace ps2_backend::native_session_patch
{
    using native_activation_detail::require;
    using native_activation_detail::utf8;
    using native_activation_detail::from_utf8;
    using native_activation_detail::verify_digest;
    using native_patch_detail::hash_bytes;
    using native_patch_detail::read_live_owners;
    using native_patch_detail::prepare_live_group_plan;
    using native_patch_detail::live_field;
    using native_activation_detail::select_native_generation_locked;
    using native_patch_detail::prepare_code_patch;
    using native_patch_detail::require_patch_cache_directory;
    using native_patch_detail::patch_stage_locator;
    using native_patch_detail::restore_patch_stage;
    using native_patch_detail::link_code_patch;
    using native_patch_detail::patch_stage_files;
    using native_patch_detail::patch_stage_receipt;

    void validate_combined_session_patch(const std::filesystem::path& executable_elf,
        const std::filesystem::path& metadata, const std::filesystem::path& dest,
        const std::optional<s_data_patch_selection>& combined_ram, const t_json& ram_patch,
        const t_json& patch, const t_json& projected_link)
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
    }

    s_session_patch_stage prepare_session_patch_locked(const std::filesystem::path& elf,
        const std::filesystem::path& executable_elf, const std::filesystem::path& metadata,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& compiler,
        const std::filesystem::path& emitter, const std::filesystem::path& cache,
        const std::filesystem::path& dest, unsigned profile, unsigned workers,
        std::string_view runner_sha256, bool sparse_patch, bool overlay_patch, bool full_stage,
        bool stream_output, const std::optional<s_orc_bridge>& orc_bridge,
        const std::optional<s_native_replay_plan>& replay_plan,
        const std::optional<s_data_patch_selection>& data_patch,
        const std::optional<s_data_patch_selection>& combined_ram,
        const std::optional<s_code_patch>& code, const t_json& patch, const t_json& ram_patch,
        const t_json& selection, const t_json& session_inputs, s_process_request& request)
    {
        s_session_patch_stage stage;
        auto& [patch_plan, projected_link, stage_inputs, stage_cache, stage_cache_hit, raw_cache, ram_plan] = stage;
        patch_plan = dest / (code ? "code-vsync.txt" : "data-vsync.txt");
        ram_plan = dest / "data-vsync.txt";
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
                    validate_combined_session_patch(executable_elf, metadata, dest,
                        combined_ram, ram_patch, patch, projected_link);
                    std::ofstream plan_ram(ram_plan, std::ios::binary);
                    plan_ram << json_text(ram_patch.at("plan"));
                    plan_ram.close();
                    require(static_cast<bool>(plan_ram) && ram_patch.at("plan_sha256") ==
                        digest_regular_file(ram_plan).sha256, "combined RAM plan write failed");
                    request.arguments.push_back("--patch-data-vsync-plan=" + utf8(ram_plan));
                }
            }
        }
        return stage;
    }

    void validate_session_overlay(bool acknowledged, bool overlay_patch,
        const std::optional<s_orc_bridge>& orc_bridge, const t_json& projected_link,
        const std::filesystem::path& dest, const std::filesystem::path& bridge,
        const std::filesystem::path& object_cache)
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
    }

    static void write_control(const std::filesystem::path& path, std::string_view bytes)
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
    }

    void collect_session_live_acks(bool live_groups, const std::filesystem::path& control,
        const std::filesystem::path& live_path, const std::string& group_plan_hash,
        const std::string& group_status_hash, const std::string& group_catalogue_hash,
        const t_json& live_status, t_json& live_acks, std::optional<std::uint32_t>& live_mask)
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
    }

    void prepare_scheduled_patch_controls(const std::filesystem::path& dest,
        const t_json& projected_link, const std::vector<std::uint32_t>& scheduled_code,
        const std::vector<std::uint32_t>& scheduled_ram, s_process_request& request)
    {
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
    }

    s_live_patch_controls prepare_live_patch_controls(bool live_groups,
        const std::filesystem::path& executable_elf, const std::filesystem::path& dest,
        const std::optional<s_code_patch>& code, const std::optional<s_data_patch_selection>& data_patch,
        const std::optional<s_data_patch_selection>& combined_ram, const t_json& projected_link,
        const std::vector<std::uint32_t>& diagnostic_masks,
        const std::optional<s_native_replay_plan>& replay_plan, s_process_request& request)
    {
        s_live_patch_controls state;
        auto& [live_status, live_acks, live_mask, group_plan_hash, group_status_hash,
            group_catalogue_hash, live_path, control] = state;
        (void)live_acks;
        (void)live_mask;
        live_path = dest / "live";
        control = live_path / "control";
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
        return state;
    }
}
