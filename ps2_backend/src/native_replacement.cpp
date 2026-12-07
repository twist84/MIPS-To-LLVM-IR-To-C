#include "native_activation_detail.h"
#include "ps2_backend/file_lock.h"
#include "ps2_backend/link_plan.h"
#include "ps2_backend/provenance.h"
#include "ps2_backend/sha256.h"
#include "ps2_backend/sibling_tables.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>
#include <vector>

namespace ps2_backend
{
    namespace
    {
        using native_activation_detail::require;
        using native_activation_detail::utf8;
        using native_activation_detail::from_utf8;
        using native_activation_detail::verify_digest;
        using native_activation_detail::select_native_generation_locked;
        using native_activation_detail::link_staged_miss_locked;
    }

    t_json native_activation_detail::link_staged_miss_locked(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile, const std::filesystem::path& staged,
        std::string_view stage_sha256, const std::filesystem::path& output, unsigned workers,
        const s_replacement_prefix* previous, bool stream_output)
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
