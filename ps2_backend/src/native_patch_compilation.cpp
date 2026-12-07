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
#ifdef _WIN32
#include <windows.h>
#endif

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

    struct s_patch_pair
    {
        s_pair_lift original, projected;
        std::set<std::uint32_t> blocks;
    };

    static std::map<std::uint32_t, s_patch_pair> prepare_table_pairs(const s_code_patch& patch,
        const t_json& metadata, const std::filesystem::path& original_elf,
        const std::filesystem::path& projected_elf, const std::filesystem::path& recompiler,
        const std::filesystem::path& dest, s_raw_lift_cache* raw_cache)
    {
        std::map<std::uint32_t, s_patch_pair> result;
        if (patch.tables.empty())
        {
            return result;
        }
        const auto inventory = patch_inventory(metadata);
        const auto original = read_elf_bytes(original_elf);
        require(hash_bytes(original) == json_text(patch.receipt.at("elf_sha256")), "paired original ELF changed");
        const auto original_mapping = load_segments(original);
        const auto projected_mapping = load_segments(patch.image);
        const auto folder = dest / "paired";
        require(std::filesystem::create_directory(folder), "cannot reserve paired case directory");
        std::map<std::uint32_t, s_pair_lift> originals;
        const s_guarded_table* selected = nullptr;
        for (const auto& table : patch.tables)
        {
            std::set<std::uint32_t> coverage;
            for (const auto entry : table.roots)
            {
                if (!originals.contains(entry))
                {
                    originals.emplace(entry, lift_pair_arm(recompiler, original_elf,
                        folder / ("original-" + hex_word(entry)), entry, raw_cache));
                }
                const auto words = instruction_set(originals.at(entry).function, "owned_instruction_pcs");
                for (const auto pc : words)
                {
                    if (patch.missing_original.contains(pc))
                    {
                        coverage.insert(pc);
                    }
                }
            }
            if (!coverage.empty())
            {
                require(!selected && coverage == patch.missing_original,
                    "ambiguous or incomplete guarded table original coverage");
                selected = &table;
            }
        }
        require(selected != nullptr, "no guarded table has complete original coverage");
        const auto projected_tables = guarded_tables(patch.image, inventory, patch.missing_original);
        require(std::find(projected_tables.begin(), projected_tables.end(), *selected) != projected_tables.end(),
            "covering jump-table guard or slots changed");
        std::set<std::uint32_t> covered, published;
        for (const auto entry : selected->roots)
        {
            auto a = originals.at(entry);
            auto b = lift_pair_arm(recompiler, projected_elf,
                folder / ("projected-" + hex_word(entry)), entry, raw_cache);
            const auto words = instruction_set(a.function, "owned_instruction_pcs");
            const auto blocks = instruction_set(a.function, "block_pcs");
            require(words == instruction_set(b.function, "owned_instruction_pcs") &&
                blocks == instruction_set(b.function, "block_pcs"), "paired case CFG differs");
            for (const auto pc : words)
            {
                const auto old_word = mapped_word(original, original_mapping, pc, true);
                const auto new_word = mapped_word(patch.image, projected_mapping, pc, true);
                require(old_word && new_word && !patch.file_data.contains(pc) &&
                    (!inventory.words.contains(pc) ||
                     inventory.words.at(pc) == std::set<std::uint32_t>{selected->owner}),
                    "paired case overlaps unrelated instruction ownership");
                if (old_word != new_word)
                {
                    require(!inventory.words.contains(pc) && patch.changed.contains(pc) &&
                        patch.rows.at(pc).original == *old_word && patch.rows.at(pc).projected == *new_word,
                        "paired case word identity differs");
                    covered.insert(pc);
                }
            }
            std::set<std::uint32_t> publish;
            for (const auto pc : blocks)
            {
                require(!inventory.blocks.contains(pc) ||
                    inventory.blocks.at(pc) == std::set<std::uint32_t>{selected->owner},
                    "paired case overlaps unrelated dispatch");
                if (!inventory.blocks.contains(pc) && !selected->roots.contains(pc) && !published.contains(pc))
                {
                    publish.insert(pc);
                }
            }
            require(!inventory.blocks.contains(entry) && publish.insert(entry).second &&
                publish.size() <= 128u, "invalid paired case dispatch budget");
            published.insert(publish.begin(), publish.end());
            result.emplace(entry, s_patch_pair{std::move(a), std::move(b), std::move(publish)});
        }
        require(std::includes(covered.begin(), covered.end(), patch.missing_original.begin(),
            patch.missing_original.end()), "paired cases do not cover every missing original word");
        require(digest_regular_file(original_elf).sha256 == json_text(patch.receipt.at("elf_sha256")) &&
            digest_regular_file(projected_elf).sha256 == json_text(patch.receipt.at("projected_elf_sha256")),
            "paired case ELF changed during lifting");
        return result;
    }

    std::string patch_cache_key(const t_json& inputs)
    {
        const auto bytes = canonical_json(inputs);
        return hash_bytes(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
    }

    // Directory names are locators only. Keep the full digest and
    // complete input identity in the authenticated manifest, even
    // when shortening paths for Windows' traditional MAX_PATH limit.
    std::string patch_stage_locator(const t_json& inputs)
    {
        return patch_cache_key(inputs).substr(0, 32);
    }

    void require_patch_cache_directory(const std::filesystem::path& directory)
    {
        require(std::filesystem::is_directory(directory) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(directory)) &&
            std::filesystem::canonical(directory) == directory,
            "redirected patch stage cache directory");
    }

    std::vector<s_live_owner> read_live_owners(const std::filesystem::path& stage, const t_json& admission)
    {
        const auto inventory = stage / "inventory.txt";
        require(digest_regular_file(inventory).sha256 == json_text(admission.at("inventory_sha256")),
            "live group inventory differs");
        std::ifstream input(inventory, std::ios::binary);
        std::string magic, trailing;
        unsigned count{};
        require(static_cast<bool>(input >> magic >> count) && count > 0 && count <= 128u &&
            (magic == "EE_PATCH_JIT_V1" || magic == "EE_PATCH_JIT_V2" || magic == "EE_PATCH_JIT_V3"),
            "live groups require a V1, V2 or V3 inventory; restart required");
        std::vector<s_live_owner> owners;
        const auto& plans = json_object(admission.at("plans"));
        std::size_t consumed{};
        std::uint32_t previous{};
        const auto read_plan = [&](const std::string& name, std::uint32_t entry, bool paired)
        {
            const auto folder = stage / name;
            const auto& receipt = plans.at(name);
            const auto plan = folder / "plan.txt";
            require(receipt.at("entry") == entry && receipt.at("sha256") == digest_regular_file(plan).sha256,
                "live group plan identity differs");
            std::ifstream stream(plan, std::ios::binary);
            std::string header, symbol, extra;
            std::uint32_t root{}, words{}, blocks{};
            require(static_cast<bool>(stream >> header >> root >> words >> blocks >> symbol) &&
                header == "EE_JIT_V1" && root == entry && symbol == "ee_fn_" + hex_word(entry) &&
                words > 0 && words <= 65536u && blocks > 0 && blocks <= words,
                "invalid live group owner plan");
            s_live_owner owner;
            owner.entry = entry;
            owner.paired = paired;
            for (std::uint32_t i = 0; i < words; ++i)
            {
                std::uint32_t pc{}, word{};
                require(static_cast<bool>(stream >> pc >> word) && (pc & 3u) == 0 &&
                    owner.words.insert(pc).second, "invalid live group instruction");
            }
            for (std::uint32_t i = 0; i < blocks; ++i)
            {
                std::uint32_t pc{};
                require(static_cast<bool>(stream >> pc) && owner.words.contains(pc) &&
                    owner.blocks.insert(pc).second, "invalid live group block");
            }
            require(owner.blocks.contains(entry) && !(stream >> extra) && !stream.bad(),
                "incomplete live group owner plan");
            ++consumed;
            return owner;
        };
        for (unsigned i = 0; i < count; ++i)
        {
            std::uint32_t entry{}, original{}, added_count{}, paired_flag{};
            require(static_cast<bool>(input >> entry) && entry > previous && (entry & 3u) == 0,
                "invalid live group inventory entry");
            previous = entry;
            original = entry;
            std::set<std::uint32_t> added;
            if (magic != "EE_PATCH_JIT_V1")
            {
                require(static_cast<bool>(input >> original >> added_count) && added_count <= 128u,
                    "invalid expanded group inventory");
                for (std::uint32_t j = 0; j < added_count; ++j)
                {
                    std::uint32_t pc{};
                    require(static_cast<bool>(input >> pc) && (pc & 3u) == 0 && added.insert(pc).second,
                        "invalid live group added block");
                }
            }
            if (magic == "EE_PATCH_JIT_V3")
            {
                require(static_cast<bool>(input >> paired_flag) && paired_flag <= 1u,
                    "invalid live group paired flag");
            }
            auto owner = read_plan("owner-" + hex_word(entry), entry, paired_flag != 0);
            owner.original_owner = original;
            owner.added = std::move(added);
            require(std::includes(owner.blocks.begin(), owner.blocks.end(), owner.added.begin(),
                owner.added.end()), "live group added block differs");
            if (owner.paired)
            {
                const auto other = read_plan("original-" + hex_word(entry), entry, true);
                require(original == 0 && owner.blocks == other.blocks && owner.words == other.words &&
                    owner.added == owner.blocks, "live group paired ownership differs");
            }
            owners.push_back(std::move(owner));
        }
        require(!(input >> trailing) && !input.bad() && consumed == plans.size() &&
            digest_regular_file(inventory).sha256 == json_text(admission.at("inventory_sha256")),
            "live group inventory changed");
        return owners;
    }

    t_json prepare_live_group_plan(const std::filesystem::path& elf, const s_code_patch& code,
        const s_data_patch_selection& selection, const std::optional<s_data_patch_selection>& ram,
        const std::filesystem::path& stage, const t_json& admission)
    {
        require(code.file_data.empty() && !code.structure, "file-backed or structural patch requires restart");
        const auto catalogue = inspect_catalogue(elf, selection.directory);
        require(catalogue && catalogue->patch.sha256 == selection.sha256, "live group catalogue differs");
        const auto data = read_elf_bytes(elf);
        require(hash_bytes(data) == json_text(code.receipt.at("elf_sha256")), "live group original ELF differs");
        std::map<std::string, std::set<std::uint32_t>> per_group;
        std::map<std::uint32_t, std::set<std::string>> word_groups;
        std::map<std::string, std::string> reasons;
        std::vector<std::string> names;
        for (const auto& value : json_array(code.receipt.at("groups")))
        {
            const auto name = json_text(value);
            names.push_back(name);
            const std::vector<std::string> one{name};
            const auto spans = normalize_executable_writes(data, select_groups(catalogue->patch, one));
            bool boot = false, reversible = true;
            auto& addresses = per_group[name];
            for (const auto& span : spans)
            {
                const auto pc = span.write.address;
                const auto& row = code.rows.at(pc);
                word_groups[pc].insert(name);
                if (code.changed.contains(pc))
                {
                    addresses.insert(pc);
                }
                boot = boot || span.write.timing == 0;
                const auto projected = span.write.value;
                if (row.original != projected)
                {
                    const auto opcode = row.original >> 26;
                    reversible = reversible && (row.original >> 16) == (projected >> 16) &&
                        (opcode == 9u || opcode == 13u || opcode == 15u);
                }
            }
            if (addresses.empty())
            {
                reasons[name] = "No reversible changed instruction";
            }
            if (boot || !reversible)
            {
                reasons[name] = boot ? "Boot patch requires restart" : "Non-reversible executable change";
            }
        }
        for (const auto& [pc, groups] : word_groups)
        {
            (void)pc;
            if (groups.size() > 1)
            {
                for (const auto& name : groups)
                {
                    reasons[name] = "Shared executable word";
                }
            }
        }
        std::set<std::uint32_t> covered;
        for (const auto& owner : read_live_owners(stage, admission))
        {
            std::set<std::string> groups;
            for (const auto pc : owner.words)
            {
                if (code.changed.contains(pc))
                {
                    covered.insert(pc);
                    require(word_groups.contains(pc), "live group misses changed word");
                    const auto& members = word_groups.at(pc);
                    groups.insert(members.begin(), members.end());
                }
            }
            if (groups.size() > 1)
            {
                for (const auto& name : groups)
                {
                    reasons[name] = "Shared compiled owner";
                }
            }
            if (!owner.paired && (owner.original_owner != owner.entry || !owner.added.empty()))
            {
                for (const auto& name : groups)
                {
                    reasons[name] = "Unpaired or changed dispatch ownership";
                }
            }
        }
        require(covered == code.changed, "live groups do not cover changed instructions");
        std::map<std::uint32_t, std::uint32_t> code_bits, ram_bits;
        std::uint32_t allowed{};
        unsigned bit_index{};
        t_json groups = t_json::array();
        const auto append = [&](const std::string& name, const std::set<std::uint32_t>& addresses, bool is_ram)
        {
            if (addresses.empty())
            {
                reasons.try_emplace(name, "No eligible writes");
            }
            if (bit_index >= 32u)
            {
                reasons.try_emplace(name, "Live group limit reached");
            }
            std::uint32_t bit{};
            if (!reasons.contains(name))
            {
                bit = 1u << bit_index++;
                allowed |= bit;
                auto& mapping = is_ram ? ram_bits : code_bits;
                for (const auto pc : addresses)
                {
                    require(mapping.emplace(pc, bit).second, "live group addresses overlap");
                }
            }
            groups.push_back(t_json{{"name", name}, {"kind", is_ram ? "ram" : "executable"}, {"bit", bit},
                {"reason", reasons.contains(name) ? reasons.at(name) :
                    is_ram ? "Live pause/resume writes" : "Live toggle"}});
        };
        for (const auto& name : names)
        {
            append(name, per_group.at(name), false);
        }
        if (ram)
        {
            require(ram->sha256 == selection.sha256, "live RAM catalogue differs");
            const auto preview = preview_selection(*catalogue, ram->groups);
            for (const auto& name : preview.groups)
            {
                const std::vector<std::string> one{name};
                const auto writes = select_groups(catalogue->patch, one);
                std::set<std::uint32_t> addresses;
                for (const auto& write : writes)
                {
                    addresses.insert(write.address);
                }
                append(name, addresses, true);
            }
        }
        std::string plan = "EE_PATCH_GROUPS_V1\n" + std::to_string(allowed) + "\n";
        for (const auto* mapping : {&code_bits, &ram_bits})
        {
            require(mapping->size() <= 4096u, "live group plan exceeds runner budget");
            plan += std::to_string(mapping->size()) + "\n";
            for (const auto& [pc, bit] : *mapping)
            {
                plan += std::to_string(pc) + " " + std::to_string(bit) + "\n";
            }
        }
        const t_json status{{"schema", "ee-patch-groups-v1"}, {"allowed", allowed}, {"groups", groups}};
        require(digest_regular_file(catalogue->path).sha256 == selection.sha256,
            "live group patch source changed");
        return t_json{{"plan", plan}, {"status", status}};
    }

    std::string live_field(std::string_view value)
    {
        constexpr char digits[] = "0123456789abcdef";
        std::string result;
        for (const unsigned char ch : value)
        {
            result.push_back(digits[ch >> 4]);
            result.push_back(digits[ch & 15u]);
        }
        return result;
    }

    static const char* patch_library_extension()
    {
#ifdef _WIN32
        return ".dll";
#elif defined(__APPLE__)
        return ".dylib";
#else
        return ".so";
#endif
    }

    // Persist paths relative to the projected session, and rebase only
    // the three known library fields into a fresh private directory.
    t_json patch_stage_receipt(t_json receipt, const std::filesystem::path& folder, bool restore)
    {
        if (!json_boolean(receipt.at("jit")))
        {
            const std::string extension = patch_library_extension();
            const auto convert = [&](t_json& value, const std::string& relative)
            {
                const auto path = (folder / from_utf8(relative)).lexically_normal();
                // The live receipt may use native or generic separators.
                // Only the exact expected absolute path is permitted.
                if (restore)
                {
                    require(value == relative, "invalid cached overlay relative path");
                }
                else
                {
                    require(from_utf8(json_text(value)).lexically_normal() == path,
                        "invalid overlay receipt library path");
                }
                value = restore ? utf8(path) : relative;
            };
            convert(receipt.at("library"), "link/game" + extension);
            if (json_boolean(receipt.at("overlay")))
            {
                auto& admission = receipt.at("admission");
                convert(admission.at("library"), "native-overlay/projected" + extension);
                if (admission.contains("original_library"))
                {
                    convert(admission.at("original_library"), "native-overlay/original" + extension);
                }
            }
        }
        return receipt;
    }

    // Only private runner inputs and their provenance receipts are
    // cached. Never restore acknowledgements or session logs. An AOT
    // cache is a launch partition, not a reusable object generation.
    t_json patch_stage_files(const std::filesystem::path& folder, const t_json& inputs,
        const t_json& receipt)
    {
        require_patch_cache_directory(folder);
        const bool overlay = json_boolean(receipt.at("overlay"));
        const auto lowered = json_unsigned(receipt.at("lowered_functions"));
        if (inputs.at("schema") == "ps2-native-full-stage-inputs-v1")
        {
            require(!overlay && !json_boolean(receipt.at("jit")) &&
                !json_boolean(receipt.at("sparse_lowering")) && receipt.at("admission").is_null() &&
                lowered > 0 && receipt.at("total_functions") == lowered &&
                receipt.at("linked_functions") == lowered, "invalid full patch receipt");
            const auto library = std::string("link/game") + patch_library_extension();
            require(receipt.at("library") == library, "invalid full patch library path");
            t_json result = t_json::object();
            const auto add = [&](const std::string& name, const t_json& expected)
            {
                const auto path = folder / from_utf8(name);
                require_patch_cache_directory(path.parent_path());
                const auto digest = digest_regular_file(path);
                require(digest.size > 0 && expected == digest.sha256, "full patch stage file differs");
                result[name] = t_json{{"sha256", digest.sha256}, {"size", digest.size}};
            };
            add("patched.elf", inputs.at("patch").at("projected_elf_sha256"));
            add("ir/matched-metadata.json", receipt.at("metadata_sha256"));
            add("batch/native-batch.json", receipt.at("batch_sha256"));
            add("link/native-link.json", receipt.at("link_sha256"));
            add(library, receipt.at("library_sha256"));
            const auto meta = read_manifest(folder / "ir/matched-metadata.json");
            const auto batch = read_manifest(folder / "batch/native-batch.json");
            const auto link = read_manifest(folder / "link/native-link.json");
            require(json_unsigned(meta.at("function_count")) == lowered &&
                json_array(meta.at("functions")).size() == lowered &&
                batch.at("schema") == "ps2-native-batch-v1" && json_boolean(batch.at("complete")) &&
                !json_boolean(batch.at("runtime_launch_allowed")) &&
                json_array(batch.at("modules")).size() == lowered &&
                link.at("schema") == "ps2-experimental-data-link-v2" && json_boolean(link.at("complete")) &&
                !json_boolean(link.at("runtime_launch_allowed")) &&
                link.at("metadata_sha256") == receipt.at("metadata_sha256") &&
                link.at("batch_sha256") == receipt.at("batch_sha256") &&
                link.at("library") == std::string("game") + patch_library_extension() &&
                link.at("library_sha256") == receipt.at("library_sha256") &&
                link.at("library_size") == receipt.at("library_size") &&
                result.at(library).at("size") == receipt.at("library_size") &&
                json_unsigned(link.at("function_count")) == lowered &&
                link.at("compiler_sha256") == inputs.at("compiler") &&
                link.at("target") == batch.at("identity").at("target") &&
                batch.at("identity").at("emitter_sha256") == inputs.at("emitter") &&
                batch.at("identity").at("profile") == inputs.at("selection").at("pointer").at("profile"),
                "full patch stage provenance differs");
            return result;
        }
        require(json_boolean(receipt.at("sparse_lowering")) &&
            json_boolean(receipt.at("jit")) != overlay &&
            (overlay ? inputs.at("schema") == "ps2-native-aot-stage-inputs-v1" :
                inputs.at("schema") == "ps2-native-orc-stage-inputs-v1") &&
            (overlay ? json_unsigned(receipt.at("linked_functions")) == lowered :
                receipt.at("library").is_null() && json_unsigned(receipt.at("linked_functions")) == 0) &&
            lowered > 0 && lowered <= 128u, "invalid cached patch stage receipt");
        const auto& admission = receipt.at("admission");
        const auto& plans = json_object(admission.at("plans"));
        require(!plans.empty() && plans.size() <= 256u, "invalid cached patch owner count");
        t_json result = t_json::object();
        const auto add = [&](const std::string& name, const t_json& expected)
        {
            const auto path = folder / from_utf8(name);
            require_patch_cache_directory(path.parent_path());
            const auto digest = digest_regular_file(path);
            require(digest.size != 0 && expected == digest.sha256, "cached patch stage file differs");
            result[name] = t_json{{"sha256", digest.sha256}, {"size", digest.size}};
        };
        add("patched.elf", inputs.at("patch").at("projected_elf_sha256"));
        add("ir/matched-metadata.json", receipt.at("metadata_sha256"));
        add("admission/inventory.txt", admission.at("inventory_sha256"));
        std::set<std::uint32_t> entries;
        for (const auto& [name, plan] : plans)
        {
            const auto entry = patch_pc(plan.at("entry"));
            const auto owner = "owner-" + hex_word(entry);
            const auto original = "original-" + hex_word(entry);
            require(entry != 0 && (name == owner || name == original) &&
                plans.contains(owner), "invalid cached patch owner path");
            if (name == owner)
            {
                require(entries.insert(entry).second, "duplicate cached patch owner");
            }
            const auto prefix = "admission/" + name + "/";
            add(prefix + "plan.txt", plan.at("sha256"));
            if (!overlay || name == original)
            {
                add(prefix + "module.ll", plan.at("ir_sha256"));
                require(result.at(prefix + "module.ll").at("size") == plan.at("ir_size") &&
                    json_unsigned(plan.at("ir_size")) <= 16u * 1024u * 1024u,
                    "cached patch IR size differs");
            }
        }
        require(entries.size() == json_unsigned(receipt.at("lowered_functions")),
            "cached patch owner count differs");
        const auto meta = read_manifest(folder / "ir/matched-metadata.json");
        const auto& functions = json_array(meta.at("functions"));
        require(functions.size() == entries.size() &&
            json_unsigned(meta.at("function_count")) == entries.size(),
            "cached patch metadata count differs");
        for (const auto& fn : functions)
        {
            require(entries.erase(patch_pc(fn.at("vaddr"))) == 1 &&
                json_unsigned(fn.at("unsupported_count")) == 0,
                "cached patch metadata owner differs");
        }
        require(entries.empty(), "cached patch metadata incomplete");
        if (overlay)
        {
            const std::string extension = patch_library_extension();
            const auto library = "link/game" + extension;
            const auto projected = "native-overlay/projected" + extension;
            require(receipt.at("library") == library && admission.at("library") == projected,
                "invalid cached projected library path");
            const auto partition = [&](const std::string& prefix, const std::string& metadata_hash,
                const t_json& batch_hash, const t_json& link_hash, const t_json& library_hash,
                const t_json& library_size, std::uint64_t count)
            {
                add(prefix + "batch/native-batch.json", batch_hash);
                add(prefix + "link/native-link.json", link_hash);
                const auto batch = read_manifest(folder / from_utf8(prefix + "batch/native-batch.json"));
                const auto link = read_manifest(folder / from_utf8(prefix + "link/native-link.json"));
                require(batch.at("schema") == "ps2-native-batch-v1" && json_boolean(batch.at("complete")) &&
                    !json_boolean(batch.at("runtime_launch_allowed")) &&
                    json_array(batch.at("modules")).size() == count &&
                    link.at("schema") == "ps2-experimental-data-link-v2" && json_boolean(link.at("complete")) &&
                    !json_boolean(link.at("runtime_launch_allowed")) &&
                    link.at("metadata_sha256") == metadata_hash && link.at("batch_sha256") == batch_hash &&
                    link.at("library") == "game" + extension &&
                    link.at("library_sha256") == library_hash && link.at("library_size") == library_size &&
                    json_unsigned(link.at("function_count")) == count &&
                    link.at("compiler_sha256") == inputs.at("compiler") &&
                    link.at("target") == batch.at("identity").at("target") &&
                    batch.at("identity").at("emitter_sha256") == inputs.at("emitter") &&
                    batch.at("identity").at("profile") == inputs.at("selection").at("pointer").at("profile"),
                    "cached AOT partition provenance differs");
            };
            partition("", json_text(receipt.at("metadata_sha256")), receipt.at("batch_sha256"),
                receipt.at("link_sha256"), receipt.at("library_sha256"), receipt.at("library_size"), lowered);
            add(library, receipt.at("library_sha256"));
            add(projected, receipt.at("library_sha256"));
            require(result.at(library).at("size") == receipt.at("library_size") &&
                result.at(projected).at("size") == receipt.at("library_size"), "cached AOT library size differs");
            const auto paired = plans.size() - lowered;
            require(admission.contains("original_library") == (paired != 0), "cached paired library presence differs");
            if (paired != 0)
            {
                const auto original = "native-overlay/original" + extension;
                require(admission.at("original_library") == original &&
                    json_unsigned(admission.at("original_linked_functions")) == paired,
                    "invalid cached original library path or count");
                add("original-partition/metadata.json", admission.at("original_metadata_sha256"));
                partition("original-partition/", json_text(admission.at("original_metadata_sha256")),
                    admission.at("original_batch_sha256"), admission.at("original_link_sha256"),
                    admission.at("original_library_sha256"), admission.at("original_library_size"), paired);
                add(original, admission.at("original_library_sha256"));
                require(result.at(original).at("size") == admission.at("original_library_size"),
                    "cached original AOT library size differs");
            }
        }
        return result;
    }

    static void copy_patch_stage(const std::filesystem::path& source, const std::filesystem::path& target,
        const t_json& files)
    {
        require(std::filesystem::create_directory(target), "patch stage destination exists");
        for (const auto& [name, record] : json_object(files))
        {
            const auto path = target / from_utf8(name);
            std::filesystem::create_directories(path.parent_path());
            require_patch_cache_directory(path.parent_path());
            require(std::filesystem::copy_file(source / from_utf8(name), path), "patch stage copy failed");
            verify_digest(path, record.at("sha256"), record.at("size"));
        }
    }

    static const char* patch_stage_schema(const t_json& inputs)
    {
        const auto& schema = inputs.at("schema");
        if (schema == "ps2-native-full-stage-inputs-v1")
        {
            return "ps2-native-full-stage-cache-v1";
        }
        return schema == "ps2-native-aot-stage-inputs-v1" ?
            "ps2-native-aot-stage-cache-v1" : "ps2-native-orc-stage-cache-v1";
    }

    std::optional<t_json> restore_patch_stage(const std::filesystem::path& cache,
        const std::filesystem::path& target, const t_json& inputs)
    {
        if (!std::filesystem::exists(cache) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(cache)))
        {
            return std::nullopt;
        }
        require_patch_cache_directory(cache);
        const auto marker = cache / "manifest.json";
        const auto digest = digest_regular_file(marker);
        const auto manifest = read_manifest(marker);
        const auto schema = patch_stage_schema(inputs);
        require(manifest.at("schema") == schema &&
            manifest.at("inputs") == inputs && manifest.at("key") == patch_cache_key(inputs) &&
            utf8(cache.filename()) == patch_stage_locator(inputs), "patch stage cache identity differs");
        const auto& receipt = manifest.at("receipt");
        const auto files = patch_stage_files(cache, inputs, receipt);
        require(files == manifest.at("files"), "patch stage cache inventory differs");
        copy_patch_stage(cache, target, files);
        require(patch_stage_files(target, inputs, receipt) == files &&
            patch_stage_files(cache, inputs, receipt) == files &&
            digest_regular_file(marker).sha256 == digest.sha256, "patch stage cache changed during restore");
        return patch_stage_receipt(receipt, target, true);
    }

    void publish_patch_stage(const std::filesystem::path& cache,
        const std::filesystem::path& source, const t_json& inputs, const t_json& live_receipt)
    {
        const auto receipt = patch_stage_receipt(live_receipt, source, false);
        const auto files = patch_stage_files(source, inputs, receipt);
        require_patch_cache_directory(cache.parent_path());
        require(utf8(cache.filename()) == patch_stage_locator(inputs), "invalid patch stage locator");
        require(!std::filesystem::exists(cache) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(cache)),
            "patch stage cache publication collision");
        const auto pending = cache.parent_path() / (".pending-" + utf8(cache.filename()));
        require(std::filesystem::create_directory(pending), "patch stage publication pending");
        try
        {
            const auto candidate = pending / "stage";
            copy_patch_stage(source, candidate, files);
            require(patch_stage_files(candidate, inputs, receipt) == files &&
                patch_stage_files(source, inputs, receipt) == files,
                "patch stage changed during publication");
            const auto schema = patch_stage_schema(inputs);
            const t_json manifest{{"schema", schema},
                {"key", patch_cache_key(inputs)}, {"inputs", inputs}, {"receipt", receipt}, {"files", files}};
            std::ofstream output(candidate / "manifest.json", std::ios::binary);
            output << manifest.dump(2) << '\n';
            output.close();
            require(static_cast<bool>(output), "patch stage manifest write failed");
            std::filesystem::rename(candidate, cache);
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(pending, ignored);
            throw;
        }
        std::filesystem::remove(pending);
    }

    t_json link_code_patch(const s_code_patch& patch, const std::filesystem::path& original_elf,
        const std::filesystem::path& metadata,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& base, const std::filesystem::path& dest, unsigned profile, unsigned workers,
        bool sparse, bool overlay, bool jit, s_raw_lift_cache* raw_cache)
    {
        const bool partition = overlay || jit;
        const auto before = read_manifest(metadata);
        const auto& old = json_array(before.at("functions"));
        auto affected = sparse ? sparse_patch_owners(patch, before) : std::set<std::uint32_t>{};
        const auto wrappers = wrapper_candidates(patch, before);
        require(std::filesystem::create_directory(dest), "cannot reserve projected patch directory");
        const auto projected = dest / "patched.elf";
        std::ofstream image(projected, std::ios::binary);
        image.write(reinterpret_cast<const char*>(patch.image.data()),
            static_cast<std::streamsize>(patch.image.size()));
        image.close();
        require(static_cast<bool>(image) &&
            patch.receipt.at("projected_elf_sha256") == digest_regular_file(projected).sha256,
            "projected ELF write failed");
        const auto pairs = prepare_table_pairs(patch, before, original_elf, projected, recompiler, dest, raw_cache);
        require(pairs.empty() || jit || overlay, "paired case admission requires a sparse partition");
        const auto regular_count = affected.size();
        require(regular_count + pairs.size() <= 128u, "replacement owner budget exceeded");
        const auto ir = dest / "ir";
        s_process_request request;
        request.executable = std::filesystem::absolute(recompiler).lexically_normal();
        request.working_directory = dest;
        request.log = dest / "recompiler.log";
        request.arguments = {utf8(projected), utf8(ir)};
        if (sparse)
        {
            std::string entries = "--functions=";
            for (const auto pc : affected)
            {
                if (entries.back() != '=')
                {
                    entries += ",";
                }
                entries += "0x" + hex_word(pc);
            }
            request.arguments.push_back(entries);
        }
        request.timeout_ms = 600000;
        t_json next = before;
        if (!sparse || regular_count != 0)
        {
            const auto result = supervise_process(request);
            require(!result.timed_out && result.exit_code == 0, "projected recompiler failed");
            next = read_manifest(ir / "ee_functions.json");
            const auto expected = sparse ? regular_count : old.size();
            require(json_array(next.at("functions")).size() == expected &&
                json_unsigned(next.at("function_count")) == expected &&
                next.at("entry_point") == before.at("entry_point"), "projected discovery differs from original");
        }
        else
        {
            require(std::filesystem::create_directory(ir), "cannot reserve paired metadata directory");
            next["functions"] = t_json::array();
        }
        const auto& functions = json_array(next.at("functions"));
        const auto lowered = sparse ? regular_count + pairs.size() : old.size();
        std::map<std::uint32_t, const t_json*> by_entry;
        for (const auto& fn : functions)
        {
            require(by_entry.emplace(patch_pc(fn.at("vaddr")), &fn).second, "duplicate projected function entry");
        }
        std::set<std::uint32_t> all_words, all_blocks, covered_words, published_blocks;
        std::map<std::uint32_t, std::set<std::uint32_t>> dispatch_additions;
        if (patch.allow_injected || !pairs.empty())
        {
            for (const auto& fn : old)
            {
                const auto words = instruction_set(fn, "owned_instruction_pcs");
                const auto blocks = instruction_set(fn, "block_pcs");
                all_words.insert(words.begin(), words.end());
                all_blocks.insert(blocks.begin(), blocks.end());
            }
        }
        t_json ordered = t_json::array();
        t_json modules = t_json::array();
        t_ir_paths paths;
        const auto previous = read_manifest(base / "generation.json");
        for (const auto& fn : old)
        {
            const auto entry = patch_pc(fn.at("vaddr"));
            const auto& filename = json_text(fn.at("ir_path"));
            if (sparse && !affected.contains(entry))
            {
                if (partition)
                {
                    continue;
                }
                const auto leaf = from_utf8(filename);
                require(leaf == leaf.filename() && leaf.extension() == ".ll",
                    "invalid original IR basename");
                const auto path = std::filesystem::absolute(metadata).lexically_normal().parent_path() / leaf;
                require(previous.at("inputs").at("ir_hashes").at(filename) ==
                    digest_regular_file(path).sha256, "unchanged patch IR differs");
                require(paths.emplace(filename, path).second, "duplicate original patch module");
                modules.push_back(utf8(path));
                ordered.push_back(fn);
                continue;
            }
            auto candidate = *by_entry.at(entry);
            if (sparse)
            {
                require(json_unsigned(candidate.at("unsupported_count")) == 0,
                    "projected sparse patch owner contains unsupported instructions");
            }
            if (patch.allow_injected)
            {
                require(candidate.at("vaddr") == fn.at("vaddr") &&
                    candidate.at("host_symbol") == fn.at("host_symbol"),
                    "projected trampoline entry identity differs");
                const auto added = patch.structure && entry == patch.structure->owner ?
                    certify_split_record(*patch.structure, entry, candidate, all_blocks) :
                    certify_trampoline(patch, fn, candidate, all_words, all_blocks, wrappers);
                dispatch_additions.emplace(entry, added);
                const auto words = instruction_set(candidate, "owned_instruction_pcs");
                const auto blocks = instruction_set(candidate, "block_pcs");
                covered_words.insert(words.begin(), words.end());
                for (const auto pc : blocks)
                {
                    require(published_blocks.insert(pc).second, "patch dispatch additions overlap");
                }
            }
            else
            {
                for (const char* key : {"vaddr", "host_symbol", "block_pcs", "owned_instruction_pcs", "insn_count"})
                {
                    require(candidate.at(key) == fn.at(key), "projected function ownership differs");
                }
                if (!pairs.empty())
                {
                    dispatch_additions.emplace(entry, std::set<std::uint32_t>{});
                    const auto words = instruction_set(candidate, "owned_instruction_pcs");
                    const auto blocks = instruction_set(candidate, "block_pcs");
                    covered_words.insert(words.begin(), words.end());
                    for (const auto pc : blocks)
                    {
                        require(published_blocks.insert(pc).second, "paired partition dispatch overlaps");
                    }
                }
            }
            const auto raw = from_utf8(json_text(candidate.at("ir_path")));
            const auto path = (raw.is_absolute() ? raw : ir / raw).lexically_normal();
            require(path.parent_path() == ir && path.extension() == ".ll" &&
                path.filename() == from_utf8(json_text(fn.at("ir_path"))), "projected module name differs");
            (void)digest_regular_file(path);
            candidate["ir_path"] = utf8(path.filename());
            require(paths.emplace(filename, path).second, "duplicate projected patch module");
            modules.push_back(utf8(path));
            ordered.push_back(std::move(candidate));
        }
        if (patch.structure)
        {
            const auto entry = patch.structure->helper;
            auto candidate = *by_entry.at(entry);
            const auto added = certify_split_record(*patch.structure, entry, candidate, all_blocks);
            require(added.contains(entry), "structural helper is not a new dispatch entry");
            dispatch_additions.emplace(entry, added);
            const auto words = instruction_set(candidate, "owned_instruction_pcs");
            const auto blocks = instruction_set(candidate, "block_pcs");
            for (const auto pc : words)
            {
                require(covered_words.insert(pc).second, "structural helper instruction overlaps");
            }
            for (const auto pc : blocks)
            {
                require(published_blocks.insert(pc).second, "structural helper dispatch overlaps");
            }
            const auto raw = from_utf8(json_text(candidate.at("ir_path")));
            const auto path = (raw.is_absolute() ? raw : ir / raw).lexically_normal();
            require(path.parent_path() == ir && path.extension() == ".ll", "invalid structural helper IR path");
            (void)digest_regular_file(path);
            const auto filename = utf8(path.filename());
            candidate["ir_path"] = filename;
            require(paths.emplace(filename, path).second, "duplicate structural helper module");
            modules.push_back(utf8(path));
            ordered.push_back(std::move(candidate));
        }
        for (const auto& [entry, calls] : wrappers)
        {
            auto candidate = *by_entry.at(entry);
            const auto added = certify_wrapper(patch, calls, before, candidate, entry, all_words, all_blocks);
            for (const auto pc : added)
            {
                require(published_blocks.insert(pc).second, "wrapper dispatch overlaps another owner");
            }
            dispatch_additions.emplace(entry, added);
            const auto words = instruction_set(candidate, "owned_instruction_pcs");
            covered_words.insert(words.begin(), words.end());
            const auto raw = from_utf8(json_text(candidate.at("ir_path")));
            const auto path = (raw.is_absolute() ? raw : ir / raw).lexically_normal();
            require(path.parent_path() == ir && path.extension() == ".ll", "invalid wrapper IR path");
            (void)digest_regular_file(path);
            const auto filename = utf8(path.filename());
            candidate["ir_path"] = filename;
            require(paths.emplace(filename, path).second, "duplicate wrapper patch module");
            modules.push_back(utf8(path));
            ordered.push_back(std::move(candidate));
        }
        for (const auto& [entry, pair] : pairs)
        {
            require(affected.insert(entry).second, "paired root overlaps another replacement");
            for (const auto pc : pair.blocks)
            {
                require(published_blocks.insert(pc).second, "paired dispatch overlaps another replacement");
            }
            dispatch_additions.emplace(entry, pair.blocks);
            const auto words = instruction_set(pair.projected.function, "owned_instruction_pcs");
            covered_words.insert(words.begin(), words.end());
            auto candidate = pair.projected.function;
            if (overlay)
            {
                candidate["block_pcs"] = pair.blocks;
            }
            const auto filename = utf8(pair.projected.module.filename());
            candidate["ir_path"] = filename;
            require(paths.emplace(filename, pair.projected.module).second, "duplicate paired patch module");
            modules.push_back(utf8(pair.projected.module));
            ordered.push_back(std::move(candidate));
        }
        std::map<std::uint32_t, std::uint32_t> retired;
        if (patch.structure)
        {
            for (const auto pc : patch.structure->borrowed)
            {
                require(covered_words.contains(pc), "structural borrowed tail was not lifted");
            }
            for (const auto pc : patch.structure->padding)
            {
                require(!covered_words.contains(pc) && !published_blocks.contains(pc),
                    "structural padding is still executable");
                covered_words.insert(pc);
            }
            for (const auto pc : patch.structure->original_blocks)
            {
                if (!published_blocks.contains(pc))
                {
                    require(pc != patch.structure->owner, "structural rewrite retires original entry");
                    retired.emplace(pc, patch.structure->owner);
                }
            }
        }
        if (patch.allow_injected || !pairs.empty())
        {
            for (const auto& [pc, row] : patch.rows)
            {
                if (patch.file_data.contains(pc))
                {
                    require(!all_words.contains(pc) && !all_blocks.contains(pc) &&
                        !covered_words.contains(pc) && !published_blocks.contains(pc),
                        "file-backed data overlaps instruction or dispatch ownership");
                }
                else
                {
                    require((row.original == row.projected && all_words.contains(pc)) ||
                        covered_words.contains(pc), "patch includes uncovered instruction words");
                }
            }
        }
        if (sparse)
        {
            next = before;
            next["elf"] = "../patched.elf";
        }
        next["functions"] = ordered;
        if (partition)
        {
            next["entry_point"] = *affected.begin();
            next["function_count"] = ordered.size();
            next["functions_discovered"] = ordered.size();
        }
        const auto normalized = ir / "matched-metadata.json";
        std::ofstream meta(normalized, std::ios::binary);
        meta << next.dump(2) << '\n';
        meta.close();
        require(static_cast<bool>(meta), "projected metadata write failed");
        const auto manifest = dest / "inputs.json";
        std::ofstream inputs(manifest, std::ios::binary);
        inputs << modules.dump(2) << '\n';
        inputs.close();
        require(static_cast<bool>(inputs), "projected input list write failed");
        t_json admission = nullptr;
        if (partition)
        {
            const auto stage = dest / "admission";
            require(std::filesystem::create_directory(stage), "cannot reserve patch admission directory");
            const bool structural = patch.structure.has_value();
            const bool file_data = !patch.file_data.empty();
            const bool paired = !pairs.empty();
            const bool expanded = structural || file_data || paired || std::any_of(dispatch_additions.begin(), dispatch_additions.end(),
                [](const auto& item)
                {
                    return !item.second.empty();
                });
            std::string inventory = structural ? "EE_PATCH_JIT_V5\n" :
                file_data ? "EE_PATCH_JIT_V4\n" : paired ? "EE_PATCH_JIT_V3\n" :
                expanded ? "EE_PATCH_JIT_V2\n" : "EE_PATCH_JIT_V1\n";
            inventory += std::to_string(affected.size()) + "\n";
            t_json plans = t_json::object();
            // The original recompiler JSON has been replaced by this
            // point. Use an owning index of the validated ordered rows.
            std::map<std::uint32_t, const t_json*> admitted;
            for (const auto& fn : ordered)
            {
                require(admitted.emplace(patch_pc(fn.at("vaddr")), &fn).second,
                    "duplicate admission entry");
            }
            for (const auto entry : affected)
            {
                inventory += std::to_string(entry);
                if (expanded)
                {
                    const auto& added = dispatch_additions.at(entry);
                    const auto original_owner = wrappers.contains(entry) || pairs.contains(entry) ? 0u :
                        patch.structure && entry == patch.structure->helper ? patch.structure->owner : entry;
                    inventory += " " + std::to_string(original_owner) + " " + std::to_string(added.size());
                    for (const auto pc : added)
                    {
                        inventory += " " + std::to_string(pc);
                    }
                }
                if (file_data || paired || structural)
                {
                    inventory += pairs.contains(entry) ? " 1" : " 0";
                }
                inventory += "\n";
                const auto& fn = *admitted.at(entry);
                std::set<std::uint32_t> words, blocks;
                for (const auto& value : json_array(fn.at("owned_instruction_pcs")))
                {
                    require(words.insert(patch_pc(value)).second, "duplicate overlay instruction");
                }
                for (const auto& value : json_array(fn.at("block_pcs")))
                {
                    const auto pc = patch_pc(value);
                    require(words.contains(pc) && blocks.insert(pc).second, "invalid overlay block");
                }
                if (wrappers.contains(entry) || pairs.contains(entry))
                {
                    // Keep the full lifted callee in the IR/word plan,
                    // but never publish its existing AOT dispatch PCs.
                    blocks = dispatch_additions.at(entry);
                }
                const auto symbol = "ee_fn_" + hex_word(entry);
                require(entry != 0 && blocks.contains(entry) && words.size() <= 65536 &&
                    fn.at("host_symbol") == symbol, "invalid overlay plan identity");
                std::vector<s_patch_write> reads;
                for (const auto pc : words)
                {
                    reads.push_back({1, pc, 0, 0, 4});
                }
                const auto rows = analyze_projection(patch.image, reads);
                std::string body = "EE_JIT_V1\n" + std::to_string(entry) + " " +
                    std::to_string(words.size()) + " " + std::to_string(blocks.size()) + " " + symbol + "\n";
                for (const auto& row : rows)
                {
                    require(row.status == "file_backed" && row.executable, "overlay instruction is not executable");
                    body += std::to_string(row.write.address) + " " + std::to_string(row.old_word) + "\n";
                }
                for (const auto pc : blocks)
                {
                    body += std::to_string(pc) + "\n";
                }
                const auto owner = "owner-" + hex_word(entry);
                require(std::filesystem::create_directory(stage / owner), "overlay owner folder exists");
                const auto plan = stage / owner / "plan.txt";
                std::ofstream output(plan, std::ios::binary);
                output << body;
                output.close();
                require(static_cast<bool>(output), "overlay plan write failed");
                plans[owner] = t_json{{"entry", entry}, {"sha256", digest_regular_file(plan).sha256}};
                if (jit)
                {
                    const auto& module = paths.at(json_text(fn.at("ir_path")));
                    const auto digest = digest_regular_file(module);
                    require(digest.size > 0 && digest.size <= 16u * 1024u * 1024u,
                        "JIT owner IR size exceeds bridge limits");
                    const auto target = stage / owner / "module.ll";
                    require(std::filesystem::copy_file(module, target), "JIT owner IR copy failed");
                    verify_digest(target, t_json(digest.sha256), t_json(digest.size));
                    plans[owner]["ir_sha256"] = digest.sha256;
                    plans[owner]["ir_size"] = digest.size;
                }
                if (pairs.contains(entry))
                {
                    const auto& pair = pairs.at(entry);
                    const auto original_name = "original-" + hex_word(entry);
                    const auto original_folder = stage / original_name;
                    require(std::filesystem::create_directory(original_folder), "paired original folder exists");
                    const auto original_words = analyze_projection(read_elf_bytes(original_elf), reads);
                    std::string original_body = "EE_JIT_V1\n" + std::to_string(entry) + " " +
                        std::to_string(words.size()) + " " + std::to_string(blocks.size()) + " " + symbol + "\n";
                    for (const auto& row : original_words)
                    {
                        require(row.status == "file_backed" && row.executable, "original paired word is not executable");
                        original_body += std::to_string(row.write.address) + " " + std::to_string(row.old_word) + "\n";
                    }
                    for (const auto pc : blocks)
                    {
                        original_body += std::to_string(pc) + "\n";
                    }
                    const auto original_plan = original_folder / "plan.txt";
                    std::ofstream original_output(original_plan, std::ios::binary);
                    original_output << original_body;
                    original_output.close();
                    require(static_cast<bool>(original_output), "paired original plan write failed");
                    const auto digest = digest_regular_file(pair.original.module);
                    require(digest.size > 0 && digest.size <= 16u * 1024u * 1024u,
                        "paired original IR size exceeds bridge limits");
                    const auto target = original_folder / "module.ll";
                    require(std::filesystem::copy_file(pair.original.module, target), "paired original IR copy failed");
                    verify_digest(target, t_json(digest.sha256), t_json(digest.size));
                    plans[original_name] = t_json{{"entry", entry},
                        {"sha256", digest_regular_file(original_plan).sha256},
                        {"ir_sha256", digest.sha256}, {"ir_size", digest.size}};
                }
            }
            if (file_data || structural)
            {
                inventory += std::to_string(patch.file_data.size()) + "\n";
                for (const auto pc : patch.file_data)
                {
                    inventory += std::to_string(pc) + "\n";
                }
            }
            if (structural)
            {
                inventory += std::to_string(retired.size()) + "\n";
                for (const auto& [pc, owner] : retired)
                {
                    inventory += std::to_string(pc) + " " + std::to_string(owner) + "\n";
                }
                inventory += std::to_string(patch.structure->padding.size()) + "\n";
                for (const auto pc : patch.structure->padding)
                {
                    inventory += std::to_string(pc) + "\n";
                }
            }
            const auto file = stage / "inventory.txt";
            std::ofstream output(file, std::ios::binary);
            output << inventory;
            output.close();
            require(static_cast<bool>(output), "overlay inventory write failed");
            admission = t_json{{"inventory_sha256", digest_regular_file(file).sha256},
                {"plans", plans}};
        }
        if (jit)
        {
            require(patch.receipt.at("projected_elf_sha256") == digest_regular_file(projected).sha256 &&
                patch.receipt.at("metadata_sha256") == digest_regular_file(metadata).sha256,
                "JIT patch inputs changed");
            return t_json{{"library", nullptr}, {"metadata_sha256", digest_regular_file(normalized).sha256},
                {"sparse_lowering", true}, {"lowered_functions", lowered}, {"total_functions", old.size()},
                {"overlay", false}, {"jit", true}, {"linked_functions", 0u}, {"admission", admission}};
        }
        const auto batch_dir = dest / "batch";
        const auto batch = emit_native_batch(manifest, batch_dir, emitter, profile, workers,
            s_previous_batch{base / "batch", json_text(previous.at("batch_sha256"))});
        const auto batch_hash = digest_regular_file(batch_dir / "native-batch.json").sha256;
        require(!sparse || overlay || json_unsigned(batch.at("reused_objects")) >= old.size() - lowered,
            "sparse patch did not reuse unchanged guest objects");
        const auto linked = execute_data_link(normalized, batch_dir, batch_hash, source, compiler,
            dest / "link", s_previous_batch{base / "link", json_text(previous.at("link_sha256"))}, paths);
        require(patch.receipt.at("projected_elf_sha256") == digest_regular_file(projected).sha256 &&
            patch.receipt.at("metadata_sha256") == digest_regular_file(metadata).sha256 &&
            linked.at("metadata_sha256") == digest_regular_file(normalized).sha256,
            "projected link inputs changed");
        const auto library = dest / "link" / from_utf8(json_text(linked.at("library")));
        verify_digest(library, linked.at("library_sha256"), linked.at("library_size"));
        if (overlay)
        {
            const auto native = dest / "native-overlay";
            require(std::filesystem::create_directory(native), "cannot reserve overlay library directory");
            const auto overlay_library = native / (std::string("projected") + utf8(library.extension()));
            require(std::filesystem::copy_file(library, overlay_library), "overlay library copy failed");
            verify_digest(overlay_library, linked.at("library_sha256"), linked.at("library_size"));
            admission["library"] = utf8(overlay_library);
            if (!pairs.empty())
            {
                // The original partition contains only certified paired
                // roots, not unchanged whole-game AOT functions.
                const auto original_dest = dest / "original-partition";
                require(std::filesystem::create_directory(original_dest), "original partition exists");
                t_json original_meta = before;
                t_json original_functions = t_json::array();
                t_json original_modules = t_json::array();
                t_ir_paths original_paths;
                for (const auto& [entry, pair] : pairs)
                {
                    auto fn = pair.original.function;
                    const auto filename = utf8(pair.original.module.filename());
                    fn["ir_path"] = filename;
                    fn["block_pcs"] = pair.blocks;
                    require(original_paths.emplace(filename, pair.original.module).second,
                        "duplicate original paired module");
                    original_modules.push_back(utf8(pair.original.module));
                    original_functions.push_back(std::move(fn));
                }
                original_meta["entry_point"] = pairs.begin()->first;
                original_meta["function_count"] = original_functions.size();
                original_meta["functions_discovered"] = original_functions.size();
                original_meta["functions"] = original_functions;
                const auto original_metadata = original_dest / "metadata.json";
                const auto original_manifest = original_dest / "inputs.json";
                const auto write_json = [](const std::filesystem::path& path, const t_json& value)
                {
                    std::ofstream output(path, std::ios::binary);
                    output << value.dump(2) << '\n';
                    output.close();
                    require(static_cast<bool>(output), "original partition manifest write failed");
                };
                write_json(original_metadata, original_meta);
                write_json(original_manifest, original_modules);
                const auto original_batch = original_dest / "batch";
                (void)emit_native_batch(original_manifest, original_batch, emitter, profile, workers,
                    s_previous_batch{base / "batch", json_text(previous.at("batch_sha256"))});
                const auto original_batch_hash = digest_regular_file(original_batch / "native-batch.json").sha256;
                const auto original_link_dir = original_dest / "link";
                const auto original_link = execute_data_link(original_metadata, original_batch,
                    original_batch_hash, source, compiler, original_link_dir,
                    s_previous_batch{base / "link", json_text(previous.at("link_sha256"))}, original_paths);
                const auto original_library = original_link_dir /
                    from_utf8(json_text(original_link.at("library")));
                verify_digest(original_library, original_link.at("library_sha256"), original_link.at("library_size"));
                const auto published = native / (std::string("original") + utf8(original_library.extension()));
                require(std::filesystem::copy_file(original_library, published), "original overlay copy failed");
                verify_digest(published, original_link.at("library_sha256"), original_link.at("library_size"));
                admission["original_library"] = utf8(published);
                admission["original_library_sha256"] = original_link.at("library_sha256");
                admission["original_library_size"] = original_link.at("library_size");
                admission["original_metadata_sha256"] = digest_regular_file(original_metadata).sha256;
                admission["original_batch_sha256"] = original_batch_hash;
                admission["original_link_sha256"] = digest_regular_file(original_link_dir / "native-link.json").sha256;
                admission["original_linked_functions"] = pairs.size();
            }
        }
        return t_json{{"library", utf8(library)}, {"library_sha256", linked.at("library_sha256")},
            {"library_size", linked.at("library_size")}, {"batch_sha256", batch_hash},
            {"metadata_sha256", linked.at("metadata_sha256")},
            {"sparse_lowering", sparse}, {"lowered_functions", lowered}, {"total_functions", old.size()},
            {"overlay", overlay}, {"jit", false}, {"linked_functions", ordered.size()}, {"admission", admission},
            {"link_sha256", digest_regular_file(dest / "link/native-link.json").sha256},
            {"reused_guest_objects", batch.at("reused_objects")},
            {"reused_runtime_objects", linked.at("reused_runtime_objects")}};
    }
}
