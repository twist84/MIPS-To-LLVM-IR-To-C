#include "native_session_discovery.h"
#include "native_patch_compilation.h"
#include "ps2_backend/function_ownership.h"
#include "ps2_backend/provenance.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

namespace ps2_backend::native_session_discovery
{
    using native_activation_detail::require;
    using native_activation_detail::utf8;
    using native_activation_detail::from_utf8;
    using native_activation_detail::verify_digest;
    using native_activation_detail::link_staged_miss_locked;
    using native_patch_detail::mapped_word;
    using native_patch_detail::hash_bytes;
    using native_patch_detail::patch_cache_key;
    using native_patch_detail::require_patch_cache_directory;

    std::uint32_t validate_session_discovery_record(const t_json& record,
        const std::vector<std::uint8_t>& original_image, const s_elf_mapping& original_mapping)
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
    }

    t_json read_discovery_journal(const std::filesystem::path& discovery_journal)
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
    }

    std::optional<s_cache_miss_request> read_cache_miss_request(
        const std::filesystem::path& request_path, unsigned sequence)
    {
        if (!std::filesystem::exists(request_path) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(request_path)))
        {
            return std::nullopt;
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
        return s_cache_miss_request{std::move(address), pc, request_digest.sha256};
    }

    void publish_cache_miss_response(const std::filesystem::path& protocol,
        const std::string& suffix, unsigned sequence, const std::string& response,
        const std::filesystem::path& request_path, const std::string& request_hash,
        bool stream_output)
    {
        require(digest_regular_file(request_path).sha256 == request_hash,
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
    }

    // Caller holds both generation locks and has validated the runner acknowledgement.
    void publish_discovery_journal(const std::filesystem::path& cache,
        const std::filesystem::path& discovery_journal,
        const std::map<std::uint32_t, t_json>& journal_entries,
        t_json& journal, t_json& original_journal)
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
            require(static_cast<bool>(output) && read_discovery_journal(discovery_journal) == original_journal,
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

    std::filesystem::path ordinary_lift_location(const std::filesystem::path& ordinary_lift_root,
        const t_json& journal, const t_json& session_inputs, const t_json& record)
    {
        // The journal authenticates the exact IR bytes, not cached
        // metadata or the native object. Keep different lifters separate.
        const t_json identity{{"schema", "ps2-native-ordinary-lift-v1"},
            {"journal", journal.at("identity")},
            {"recompiler", session_inputs.at("host_sources").at("ee_recomp")},
            {"record", record}};
        return ordinary_lift_root / patch_cache_key(identity).substr(0, 32);
    }
    bool ordinary_lift_exists(const std::filesystem::path& path)
    {
        return std::filesystem::exists(path) ||
            std::filesystem::is_symlink(std::filesystem::symlink_status(path));
    }

    // Caller has verified the acknowledgement and published the journal.
    void publish_retained_ordinary_lift(const std::filesystem::path& ordinary_lift_root,
        const t_json& journal, const t_json& session_inputs,
        const std::filesystem::path& pending_folder, const t_json& pending)
    {
        // Publish only after the runner acknowledgement and durable
        // journal replacement. The journal remains the independent
        // digest authority; a cached file alone cannot admit an entry.
        require_patch_cache_directory(ordinary_lift_root);
        const auto retained = ordinary_lift_location(ordinary_lift_root, journal, session_inputs, pending.at("record"));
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
    }

    s_ordinary_artifact_guards guard_ordinary_discovery(bool ordinary_discovery,
        const std::filesystem::path& executable_elf, std::string_view elf_hash,
        const std::filesystem::path& executable, std::string_view runner_sha256,
        const std::filesystem::path& library, const t_json& selection,
        const std::filesystem::path& effective_bridge, std::string_view effective_bridge_hash,
        const std::filesystem::path& recompiler, const t_json& session_inputs, bool stream_output)
    {
        s_ordinary_artifact_guards guards;
        if (ordinary_discovery)
        {
            const auto protect = [&](const std::filesystem::path& path, std::string_view expected)
            {
                auto artifact = std::make_unique<c_authenticated_file>(path, expected);
                guards.guarded += artifact->guarded() ? 1u : 0u;
                guards.artifacts.push_back(std::move(artifact));
            };
            protect(executable_elf, elf_hash);
            protect(executable, runner_sha256);
            protect(library, json_text(selection.at("library_sha256")));
            protect(effective_bridge, effective_bridge_hash);
            protect(std::filesystem::absolute(recompiler).lexically_normal(),
                json_text(session_inputs.at("host_sources").at("ee_recomp")));
            if (stream_output)
            {
                std::cout << "Native backend: ORC immutable artifacts guarded " << guards.guarded
                    << "/" << guards.artifacts.size() << "; remaining use full hashes" << std::endl;
            }
        }
        return guards;
    }

    s_ordinary_ownership read_ordinary_ownership(const std::filesystem::path& metadata,
        const std::optional<s_code_patch>& code, const std::filesystem::path& dest,
        const t_json& projected_link)
    {
        s_ordinary_ownership ownership;
        const auto original_meta = read_manifest(metadata);
        const auto inventory = patch_inventory(original_meta);
        for (const auto& [pc, owners] : inventory.blocks)
        {
            (void)owners;
            ownership.blocks.insert(pc);
        }
        if (code)
        {
            for (const auto& [pc, row] : code->rows)
            {
                (void)row;
                ownership.reserved.insert(pc);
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
                    ownership.reserved.insert(pc);
                }
                for (std::uint32_t i = 0; i < block_count; ++i)
                {
                    std::uint32_t pc{};
                    require(static_cast<bool>(input >> pc), "incomplete patch block reservation");
                    ownership.reserved.insert(pc);
                }
                require(!(input >> extra) && !input.bad(), "trailing patch plan reservation");
            }
            if (code->structure)
            {
                ownership.reserved.insert(code->structure->original_blocks.begin(), code->structure->original_blocks.end());
            }
        }
        return ownership;
    }

    s_ordinary_journal initialise_ordinary_journal(const std::filesystem::path& ordinary_lift_root,
        const std::filesystem::path& discovery_journal, const t_json& session_inputs,
        const std::string& elf_hash, const std::vector<std::uint8_t>& original_image,
        const s_elf_mapping& original_mapping)
    {
        s_ordinary_journal state;
        // Use the source inventory just authenticated by session admission.
        const auto lowering = canonical_json(session_inputs.at("guest_sources"));
        std::filesystem::create_directory(ordinary_lift_root);
        require_patch_cache_directory(ordinary_lift_root);
        const auto lowering_hash = hash_bytes(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(lowering.data()), lowering.size()));
        state.current = t_json{{"schema", "ee-jit-discovery-v1"},
            {"identity", {{"elf_sha256", elf_hash}, {"lowering_sha256", lowering_hash}, {"patch", "none"}}},
            {"entries", t_json::array()}};
        state.original = read_discovery_journal(discovery_journal);
        if (!state.original.is_null())
        {
            require(json_object(state.original).size() == 3 &&
                state.original.at("schema") == state.current.at("schema") &&
                state.original.at("identity") == state.current.at("identity") &&
                json_array(state.original.at("entries")).size() <= 4096u,
                "original discovery journal identity differs");
            for (const auto& record : json_array(state.original.at("entries")))
            {
                require(state.entries.emplace(validate_session_discovery_record(record, original_image, original_mapping), record).second,
                    "duplicate original discovery entry");
            }
            state.current = state.original;
        }
        return state;
    }

    // Both generation locks are held by the session supervisor.
    s_aot_miss_response stage_session_aot_miss(
        const std::filesystem::path& executable_elf, const std::filesystem::path& metadata,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& compiler,
        const std::filesystem::path& emitter, const std::filesystem::path& cache,
        const std::filesystem::path& dest, unsigned profile, unsigned workers,
        const std::string& elf_hash, unsigned sequence, const s_cache_miss_request& miss_request,
        unsigned table_limit, unsigned miss_budget, unsigned expanded_functions, bool stream_output,
        std::optional<c_sibling_tables>& sibling_tables, std::vector<s_replacement_prefix>& chain)
    {
        const auto& address = miss_request.address;
        const auto pc = miss_request.pc;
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
        const auto replacement_dir = dest / ("replacement-" + std::to_string(sequence));
        auto replacement = link_staged_miss_locked(executable_elf, metadata, recompiler,
            source, tools, compiler, emitter, cache, profile, stage, stage_hash,
            replacement_dir, workers, previous, stream_output);
        const auto replacement_hash = digest_regular_file(replacement_dir / "replacement.json").sha256;
        const auto next_library = replacement_dir / from_utf8(json_text(replacement.at("library")));
        verify_digest(next_library, replacement.at("library_sha256"), replacement.at("library_size"));
        auto response = utf8(next_library);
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
        chain.push_back({std::move(prefix), replacement_dir, std::move(replacement), replacement_hash});
        return {std::move(response), static_cast<unsigned>(added)};
    }
}
