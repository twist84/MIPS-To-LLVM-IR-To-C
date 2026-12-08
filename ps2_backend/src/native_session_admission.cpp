#include "native_session_admission.h"
#include "native_activation_detail.h"
#include "ps2_backend/catalogue.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <utility>

namespace ps2_backend::native_session_admission
{
    using native_activation_detail::require;
    using native_activation_detail::from_utf8;
    using native_patch_detail::prepare_code_patch;
    using native_patch_detail::sparse_patch_owners;

    s_session_admission_paths validate_session_request(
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
        const t_json* deferred_preparation)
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
        auto bridge = orc_bridge ? std::filesystem::absolute(orc_bridge->library).lexically_normal() : std::filesystem::path{};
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
        auto executable = std::filesystem::absolute(runner).lexically_normal();
        require(valid_sha256(runner_sha256) &&
            digest_regular_file(executable).sha256 == runner_sha256, "runner digest differs");
        auto dest = std::filesystem::absolute(session).lexically_normal();
        require(std::filesystem::is_directory(dest.parent_path()) &&
            std::filesystem::canonical(dest.parent_path()) == dest.parent_path() &&
            !std::filesystem::exists(dest) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(dest)),
            "session directory must be fresh");
        return {std::move(bridge), std::move(executable), std::move(dest), mixed};
    }


    s_session_admission_plans validate_session_plans(
        const std::optional<s_direct_preparation_request>& direct,
        const std::optional<s_native_replay_request>& replay, const std::filesystem::path& dest,
        const std::filesystem::path& executable_elf, unsigned profile, unsigned workers,
        std::uint32_t max_dispatches, std::uint32_t timeout_ms, unsigned miss_budget,
        bool persist_discovery, const std::optional<t_json>& expected_selection,
        const std::optional<s_data_patch_selection>& data_patch,
        const std::optional<s_data_patch_selection>& combined_ram,
        bool executable_patch, bool sparse_patch, bool overlay_patch, bool live_groups,
        const std::optional<s_orc_bridge>& orc_bridge, const std::filesystem::path& bridge)
    {
        auto direct_plan = direct ? std::optional<t_json>(plan_direct_preparation_session(*direct, dest)) : std::nullopt;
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
        auto replay_plan = replay ? std::optional<s_native_replay_plan>(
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
        return {std::move(direct_plan), std::move(replay_plan)};
    }


    s_session_patch_selection validate_session_patch_selection(
        const std::filesystem::path& executable_elf, const std::filesystem::path& metadata,
        const std::filesystem::path& tools, const std::optional<s_data_patch_selection>& data_patch,
        const std::optional<s_data_patch_selection>& combined_ram,
        const std::optional<s_native_replay_plan>& replay_plan,
        const std::optional<s_orc_bridge>& orc_bridge, bool executable_patch,
        bool sparse_patch, bool overlay_patch, bool mixed, bool live_groups, unsigned miss_budget)
    {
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
        auto ram_patch = combined_ram ?
            prepare_data_patch(executable_elf, metadata, *combined_ram) : t_json(nullptr);
        auto code = executable_patch ? std::optional<s_code_patch>(
            prepare_code_patch(executable_elf, metadata, *data_patch, tools,
                        overlay_patch || orc_bridge.has_value(), orc_bridge.has_value(),
                        overlay_patch || orc_bridge.has_value())) : std::nullopt;
        auto scheduled_code = replay_plan && replay_plan->patch ?
            replay_plan->patch->code_toggle_fields : std::vector<std::uint32_t>{};
        auto scheduled_ram = replay_plan && replay_plan->patch ?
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
        auto patch = code ? code->receipt :
            data_patch ? prepare_data_patch(executable_elf, metadata, *data_patch) : t_json(nullptr);
        return {std::move(ram_patch), std::move(code), std::move(scheduled_code), std::move(scheduled_ram), std::move(patch)};
    }
}
