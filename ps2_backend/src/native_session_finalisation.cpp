#include "native_session_finalisation.h"
#include "ps2_backend/append_publication.h"
#include "ps2_backend/provenance.h"

#include <fstream>
#include <iostream>

namespace ps2_backend::native_session_finalisation
{
    using native_activation_detail::require;
    using native_activation_detail::utf8;
    using native_activation_detail::from_utf8;
    using native_activation_detail::verify_digest;
    using native_activation_detail::archive_native_inventory;
    using native_activation_detail::select_native_generation_locked;
    using native_patch_detail::publish_patch_stage;
    using native_patch_detail::publish_raw_lifts;

    // Both generation locks remain held through the closing validation and publishers.
    t_json finalise_session_caches_locked(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& cache, const std::filesystem::path& dest,
        unsigned profile, const t_json& session_inputs, const t_json& selection,
        bool ordinary_discovery, bool stage_validation, bool successful_stop,
        const t_json& stage_inputs, const std::filesystem::path& stage_cache,
        bool stage_cache_hit, const t_json& projected_link, const s_raw_lift_cache& raw_cache,
        bool stream_output)
    {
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
        return closing_generation_ms;
    }

    void publish_session_receipt(const std::filesystem::path& dest, const t_json& receipt,
        std::chrono::steady_clock::time_point finishing_started, bool stream_output)
    {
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
    }

    t_json validate_replacement_chain(const std::vector<s_replacement_prefix>& chain,
        const std::filesystem::path& executable_elf, const std::filesystem::path& metadata,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools)
    {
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
        return replacement_chain;
    }

    // Caller retains the shared IR and active pointer locks through publication.
    t_json publish_session_append_locked(bool persist_discovery,
        const std::vector<s_replacement_prefix>& chain, const s_process_result& result,
        const t_json& stopped, const s_process_request& request,
        const std::filesystem::path& executable_elf, const std::filesystem::path& metadata,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& compiler,
        const std::filesystem::path& emitter, const std::filesystem::path& cache,
        unsigned profile, const t_json& selection,
        const std::optional<s_native_replay_request>& replay,
        const std::optional<s_direct_preparation_request>& direct)
    {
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
        return publication;
    }
}
