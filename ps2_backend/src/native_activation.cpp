#include "native_activation_detail.h"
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
        using native_activation_detail::s_replacement_prefix;
        using native_activation_detail::link_staged_miss_locked;
        using native_activation_detail::select_native_generation_locked;
    }

    namespace
    {
        using native_patch_detail::s_code_patch;
        using native_patch_detail::s_guarded_table;
        using native_patch_detail::t_wrapper_targets;
        using native_patch_detail::hash_bytes;
        using native_patch_detail::hex_word;
        using native_patch_detail::mapped_word;
        using native_patch_detail::guarded_tables;
        using native_patch_detail::prepare_code_patch;
        using native_patch_detail::instruction_set;
        using native_patch_detail::wrapper_candidates;
        using native_patch_detail::certify_wrapper;
        using native_patch_detail::certify_split_record;
        using native_patch_detail::certify_trampoline;
        using native_patch_detail::sparse_patch_owners;

        using native_patch_detail::s_raw_lift_cache;
        using native_patch_detail::lift_pair_arm;
        using native_patch_detail::publish_raw_lifts;
        using native_patch_detail::patch_cache_key;
        using native_patch_detail::patch_stage_locator;
        using native_patch_detail::require_patch_cache_directory;
        using native_patch_detail::read_live_owners;
        using native_patch_detail::prepare_live_group_plan;
        using native_patch_detail::live_field;
        using native_patch_detail::patch_stage_receipt;
        using native_patch_detail::patch_stage_files;
        using native_patch_detail::restore_patch_stage;
        using native_patch_detail::publish_patch_stage;
        using native_patch_detail::link_code_patch;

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

        void write_control(const std::filesystem::path& path, std::string_view bytes)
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

        struct s_cache_miss_request
        {
            std::string address;
            std::uint32_t pc;
            std::string sha256;
        };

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

        struct s_ordinary_artifact_guards
        {
            std::vector<std::unique_ptr<c_authenticated_file>> artifacts;
            std::size_t guarded = 0;
        };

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

        struct s_ordinary_ownership
        {
            std::set<std::uint32_t> reserved, blocks;
        };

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

        struct s_ordinary_journal
        {
            t_json current = nullptr;
            t_json original = nullptr;
            std::map<std::uint32_t, t_json> entries;
        };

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

        struct s_aot_miss_response
        {
            std::string response;
            unsigned added;
        };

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

        void validate_stopped_patch_inputs(const std::filesystem::path& executable_elf,
            const std::filesystem::path& metadata, const std::filesystem::path& tools,
            const std::filesystem::path& dest, const std::optional<s_data_patch_selection>& data_patch,
            const std::optional<s_data_patch_selection>& combined_ram, const std::optional<s_code_patch>& code,
            bool overlay_patch, const std::optional<s_orc_bridge>& orc_bridge,
            const std::filesystem::path& patch_plan, const t_json& patch,
            const std::filesystem::path& ram_plan, const t_json& ram_patch, const t_json& projected_link,
            const auto& validate_combined)
        {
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
        }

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


        struct s_session_admission_paths
        {
            std::filesystem::path bridge;
            std::filesystem::path executable;
            std::filesystem::path dest;
            bool mixed{};
        };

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

        struct s_session_admission_plans
        {
            std::optional<t_json> direct_plan;
            std::optional<s_native_replay_plan> replay_plan;
        };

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

        struct s_session_patch_selection
        {
            t_json ram_patch;
            std::optional<s_code_patch> code;
            std::vector<std::uint32_t> scheduled_code;
            std::vector<std::uint32_t> scheduled_ram;
            t_json patch;
        };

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
        const auto [ram_patch, code, scheduled_code, scheduled_ram, patch] = validate_session_patch_selection(
            executable_elf, metadata, tools, data_patch, combined_ram, replay_plan,
            orc_bridge, executable_patch, sparse_patch, overlay_patch, mixed, live_groups, miss_budget);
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
            validate_session_overlay(acknowledged, overlay_patch, orc_bridge,
                projected_link, dest, bridge, object_cache);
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
            collect_session_live_acks(live_groups, control, live_path, group_plan_hash,
                group_status_hash, group_catalogue_hash, live_status, live_acks, live_mask);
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
            read_ordinary_ownership(metadata, code, dest, projected_link) : s_ordinary_ownership{};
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
                    auto staged = stage_session_aot_miss(executable_elf, metadata, recompiler, source,
                        tools, compiler, emitter, cache, dest, profile, workers, elf_hash, sequence,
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
            require(live_acks.size() == diagnostic_masks.size() + 1,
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
            combined_ram, code, overlay_patch, orc_bridge, patch_plan, patch, ram_plan,
            ram_patch, projected_link, validate_combined);
        validate_overlay(!result.timed_out && result.exit_code != 1 && result.exit_code != 2);
        if (orc_bridge || unpatched_orc)
        {
            require(digest_regular_file(effective_bridge).sha256 == effective_bridge_hash, "ORC bridge changed");
            require_patch_cache_directory(object_cache);
            const auto marker = object_cache / "identity.json";
            require(digest_regular_file(marker).sha256 == object_cache_marker_hash &&
                read_manifest(marker) == object_cache_identity, "ORC object cache namespace changed");
        }
        const auto closing_generation_ms = finalise_session_caches_locked(elf, metadata,
            recompiler, source, tools, compiler, emitter, cache, dest, profile, session_inputs,
            selection, ordinary_discovery, orc_bridge || overlay_patch || full_stage,
            !result.timed_out && result.exit_code != 1 && result.exit_code != 2,
            stage_inputs, stage_cache, stage_cache_hit, projected_link, raw_cache, stream_output);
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
            stopped, request, executable_elf, metadata, recompiler, source, tools, compiler,
            emitter, cache, profile, selection, replay, direct);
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
            {"live_groups", live_groups ? t_json{{"status", live_status}, {"plan_sha256", group_plan_hash},
                {"acknowledgements", live_acks}, {"active_mask", live_mask ? t_json(*live_mask) : t_json(nullptr)}} :
                t_json(nullptr)},
            {"expansion_budget_reached", budget_reached},
            {"replacement", chain.empty() ? t_json(nullptr) : chain.back().receipt},
            {"replacement_chain", replacement_chain}, {"publication", publication}, {"data_patch", code ? ram_patch : patch},
            {"code_patch", code ? patch : t_json(nullptr)}, {"projected_link", projected_link},
            {"orc_bridge_sha256", effective_bridge.empty() ? t_json(nullptr) : t_json(effective_bridge_hash)},
            {"patch_stage_cache", (orc_bridge || overlay_patch || full_stage) ? t_json{{"key", patch_cache_key(stage_inputs)},
                {"hit", stage_cache_hit}} : t_json(nullptr)},
            {"raw_lift_cache", t_json{{"hits", raw_cache.hits}, {"misses", raw_cache.misses}}},
            {"orc_object_cache", (orc_bridge || unpatched_orc) ? t_json(utf8(object_cache)) : t_json(nullptr)},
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
