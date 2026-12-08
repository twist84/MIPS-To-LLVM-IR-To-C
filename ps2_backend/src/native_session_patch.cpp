#include "native_session_patch.h"
#include "native_activation_detail.h"
#include "ps2_backend/catalogue.h"

#include <fstream>
#include <iostream>

namespace ps2_backend::native_session_patch
{
    using native_activation_detail::require;
    using native_activation_detail::utf8;
    using native_activation_detail::from_utf8;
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
}
