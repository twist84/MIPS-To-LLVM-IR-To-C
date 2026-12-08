#include "native_activation_detail.h"
#include "native_patch_compilation.h"
#include "ps2_backend/function_ownership.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/process.h"

#include <algorithm>
#include <fstream>
#include <utility>

namespace ps2_backend::native_patch_detail
{
    using native_activation_detail::require;
    using native_activation_detail::utf8;
    using native_activation_detail::from_utf8;
    using native_activation_detail::verify_digest;

    static t_json raw_lift_words(const t_json& fn, const std::filesystem::path& elf, std::uint32_t entry)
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
    static constexpr bool valid_ordinary_lift_counts(std::uint64_t occurrences,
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
        s_raw_lift_cache* cache, bool ordinary_discovery)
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
}
