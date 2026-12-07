#include "native_activation_detail.h"
#include "native_patch_detail.h"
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

    std::string hash_bytes(std::span<const std::uint8_t> bytes)
    {
        c_sha256 hash;
        hash.update(bytes);
        return hash.finish();
    }

    std::string hex_word(std::uint32_t value)
    {
        constexpr char digits[] = "0123456789abcdef";
        std::string result;
        for (int shift = 28; shift >= 0; shift -= 4)
        {
            result.push_back(digits[(value >> shift) & 15u]);
        }
        return result;
    }

    // Unlike an arbitrary pointer scan, this reads only unambiguously
    // mapped file-backed words, optionally requiring executable PT_LOAD.
    std::optional<std::uint32_t> mapped_word(std::span<const std::uint8_t> image,
        const s_elf_mapping& mapping, std::int64_t pc, bool executable)
    {
        std::optional<std::uint32_t> result;
        if (pc >= 0 && pc <= 0xfffffffcu && (pc & 3) == 0)
        {
            const s_load_segment* found = nullptr;
            for (const auto& segment : mapping.segments)
            {
                const auto end = static_cast<std::int64_t>(segment.address) + segment.memsz;
                if (pc < end && pc + 4 > segment.address)
                {
                    if (found)
                    {
                        return std::nullopt;
                    }
                    found = &segment;
                }
            }
            if (found && pc >= found->address &&
                pc + 4 <= static_cast<std::int64_t>(found->address) + found->filesz &&
                (!executable || (found->flags & 1u) != 0))
            {
                const auto offset = static_cast<std::size_t>(found->offset + pc - found->address);
                require(offset <= image.size() && image.size() - offset >= 4u, "table word outside ELF");
                result = static_cast<std::uint32_t>(image[offset]) |
                    (static_cast<std::uint32_t>(image[offset + 1]) << 8) |
                    (static_cast<std::uint32_t>(image[offset + 2]) << 16) |
                    (static_cast<std::uint32_t>(image[offset + 3]) << 24);
            }
        }
        return result;
    }

    static std::int64_t signed_low(std::uint32_t word)
    {
        return static_cast<std::int64_t>(word & 0xffffu) - ((word & 0x8000u) ? 0x10000 : 0);
    }

    std::vector<s_guarded_table> guarded_tables(std::span<const std::uint8_t> image,
        const s_patch_inventory& inventory, const std::set<std::uint32_t>& missing)
    {
        const auto mapping = load_segments(image);
        std::vector<s_guarded_table> result;
        std::set<std::uint32_t> all_roots;
        for (const auto& [pc, owners] : inventory.words)
        {
            if (owners.size() != 1 || pc > 0xffffffd8u)
            {
                continue;
            }
            const auto first = mapped_word(image, mapping, pc, true);
            if (!first || (*first >> 26) != 11u)
            {
                continue;
            }
            const auto owner = *owners.begin();
            const auto contains_block = [&](std::uint32_t address)
            {
                const auto found = inventory.blocks.find(address);
                return found != inventory.blocks.end() && found->second.contains(owner);
            };
            if (!contains_block(pc + 12u))
            {
                continue;
            }
            std::vector<std::uint32_t> w;
            for (std::uint32_t i = 0; i < 10u; ++i)
            {
                const auto address = pc + i * 4u;
                const auto found = inventory.words.find(address);
                const auto word = mapped_word(image, mapping, address, true);
                if (found == inventory.words.end() || found->second != owners || !word)
                {
                    break;
                }
                w.push_back(*word);
            }
            if (w.size() != 10u)
            {
                continue;
            }
            const auto index = (w[0] >> 21) & 31u;
            const auto pred = (w[0] >> 16) & 31u;
            const auto count = w[0] & 0xffffu;
            const auto base = (w[3] >> 16) & 31u;
            if (count == 0 || count > 256u || index == 0 || pred == 0 || base == 0 ||
                index == pred || index == base || (w[1] >> 16) != ((4u << 10) | (pred << 5)) ||
                (w[3] >> 21) != (15u << 5) ||
                w[4] != ((index << 16) | (index << 11) | (2u << 6)) ||
                (w[5] >> 16) != ((9u << 10) | (base << 5) | base) ||
                (w[6] != ((base << 21) | (index << 16) | (index << 11) | 0x21u) &&
                 w[6] != ((index << 21) | (base << 16) | (index << 11) | 0x21u)) ||
                w[7] != ((35u << 26) | (index << 21) | (index << 16)) ||
                w[8] != ((index << 21) | 8u) || w[9] != 0)
            {
                continue;
            }
            if (w[2] != 0)
            {
                const auto rd = (w[2] >> 11) & 31u;
                const auto op = w[2] & 63u;
                if ((w[2] >> 26) != 0 || (w[2] & 0x7c0u) != 0 ||
                    (op != 0x21u && op != 0x25u && op != 0x2du) ||
                    rd == 0 || rd == index || rd == pred || rd == base ||
                    (((w[2] >> 21) & 31u) != 0 && ((w[2] >> 16) & 31u) != 0))
                {
                    continue;
                }
            }
            const auto fallback = static_cast<std::int64_t>(pc) + 8 + 4 * signed_low(w[1]);
            const auto table = (static_cast<std::int64_t>(w[3] & 0xffffu) << 16) + signed_low(w[5]);
            if (!mapped_word(image, mapping, fallback, true) ||
                !contains_block(static_cast<std::uint32_t>(fallback)) || table < 0 ||
                table + 4 * static_cast<std::int64_t>(count) > 0x100000000ll || (table & 3) != 0)
            {
                continue;
            }
            s_guarded_table candidate{owner, pc, static_cast<std::uint32_t>(fallback),
                static_cast<std::uint32_t>(table), w, {}, {}};
            for (std::uint32_t i = 0; i < count; ++i)
            {
                const auto slot = static_cast<std::uint32_t>(table + 4 * static_cast<std::int64_t>(i));
                const auto target = mapped_word(image, mapping, slot, false);
                if (inventory.words.contains(slot) || !target ||
                    !mapped_word(image, mapping, *target, true))
                {
                    break;
                }
                candidate.slots.push_back(*target);
                if (!inventory.blocks.contains(*target))
                {
                    candidate.roots.insert(*target);
                }
            }
            if (candidate.slots.size() != count || candidate.roots.empty())
            {
                continue;
            }
            bool nearby = false;
            for (const auto target : candidate.roots)
            {
                for (const auto word : missing)
                {
                    nearby = nearby || (word >= target && word - target <= 0x1000u);
                }
            }
            if (nearby)
            {
                require(candidate.roots.size() <= 32u, "jump-table target budget exceeded");
                all_roots.insert(candidate.roots.begin(), candidate.roots.end());
                result.push_back(std::move(candidate));
                require(result.size() <= 16u && all_roots.size() <= 128u,
                    "jump-table probe budget exceeded");
            }
        }
        return result;
    }

    static bool immediate_alu_replacement(std::uint32_t original, std::uint32_t projected)
    {
        // Non-trapping, non-control-flow immediate ALU operations:
        // ADDIU, SLTI, SLTIU, ANDI, ORI, XORI and LUI.
        // LUI's unused source field must be zero.
        const auto supported = [](std::uint32_t word)
        {
            const auto opcode = word >> 26;
            return opcode >= 9u && opcode <= 15u &&
                (opcode != 15u || ((word >> 21) & 31u) == 0u);
        };
        constexpr std::uint32_t register_mask = 0x03ff0000u;
        return supported(original) && supported(projected) &&
            (original & register_mask) == (projected & register_mask);
    }

    // Restart-only, full-word boot substitutions needed by the
    // documented progressive video setup. No control transfers, new
    // dispatch roots, changes to store displacement or injected code.
    static constexpr bool boot_straight_replacement(std::uint32_t original, std::uint32_t projected)
    {
        const auto immediate = [](std::uint32_t word)
        {
            const auto opcode = word >> 26;
            return opcode >= 9u && opcode <= 15u &&
                (opcode != 15u || ((word >> 21) & 31u) == 0u);
        };
        return ((original >> 26) == 43u && (projected >> 26) == 43u &&
                (original & 0xffffu) == (projected & 0xffffu)) ||
            (original == 0 && immediate(projected)) ||
            (projected == 0 && immediate(original));
    }

    static_assert(boot_straight_replacement(0xac6030f0u, 0xac6230f0u));
    static_assert(boot_straight_replacement(0xac403148u, 0xac603148u));
    static_assert(boot_straight_replacement(0, 0x24040002u));
    static_assert(boot_straight_replacement(0x24150280u, 0));
    static_assert(!boot_straight_replacement(0xac6030f0u, 0xac6230f4u));
    static_assert(!boot_straight_replacement(0x0c040010u, 0));
    static_assert(!boot_straight_replacement(0, 0x10000001u));
    static_assert(!boot_straight_replacement(0, 0x3c220009u));

    static bool sparse_straight_replacement(const s_code_word& row)
    {
        return immediate_alu_replacement(row.original, row.projected) ||
            (row.timing == 0 && row.mask == 0xffffffffu &&
             boot_straight_replacement(row.original, row.projected));
    }

    static std::map<std::uint32_t, std::uint32_t> known_file_data_words(
        const t_json& manifest, const std::string& elf_sha256)
    {
        require(manifest.at("schema") == "ps2-file-data-words-v1", "invalid file-backed data manifest");
        const auto& images = json_object(manifest.at("images"));
        std::map<std::uint32_t, std::uint32_t> result;
        if (images.contains(elf_sha256))
        {
            for (const auto& [address, value] : json_object(images.at(elf_sha256).at("original_words")))
            {
                const auto pc = patch_pc(t_json(address));
                const auto& text = json_text(value);
                std::uint32_t word{};
                require(text.size() == 10 && (text.starts_with("0x") || text.starts_with("0X")),
                    "invalid file-backed data manifest value");
                const auto parsed = std::from_chars(text.data() + 2, text.data() + text.size(), word, 16);
                require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() &&
                    pc > 0 && pc < ee_ram_size && result.emplace(pc, word).second,
                    "invalid file-backed data manifest word");
            }
        }
        return result;
    }

    static std::set<std::uint32_t> pc_range(std::uint32_t begin, std::uint32_t end)
    {
        std::set<std::uint32_t> result;
        for (auto pc = begin; pc < end; pc += 4u)
        {
            result.insert(pc);
        }
        return result;
    }

    static std::vector<std::uint8_t> structural_region(std::span<const std::uint8_t> image,
        std::uint32_t start, std::uint32_t end)
    {
        const auto mapping = load_segments(image);
        const s_load_segment* found = nullptr;
        for (const auto& segment : mapping.segments)
        {
            if ((segment.flags & 1u) != 0 && segment.address <= start &&
                static_cast<std::uint64_t>(end) <= static_cast<std::uint64_t>(segment.address) + segment.filesz)
            {
                require(found == nullptr, "ambiguous structural rewrite region");
                found = &segment;
            }
        }
        require(found != nullptr && start < end, "structural rewrite is not executable file storage");
        const auto offset = static_cast<std::size_t>(found->offset) + start - found->address;
        require(offset <= image.size() && end - start <= image.size() - offset,
            "structural rewrite region outside ELF");
        const auto region = image.subspan(offset, end - start);
        return {region.begin(), region.end()};
    }

    static std::optional<s_structural_rewrite> certified_structure(const t_json& manifest,
        const std::string& elf_sha256, std::span<const std::uint8_t> original,
        std::span<const std::uint8_t> projected, const t_json& meta,
        const std::map<std::uint32_t, s_code_word>& rows)
    {
        require(manifest.at("schema") == "ps2-structural-rewrites-v1", "invalid structural rewrite manifest");
        const auto& images = json_object(manifest.at("images"));
        std::optional<s_structural_rewrite> result;
        if (images.contains(elf_sha256))
        {
            const auto inventory = patch_inventory(meta);
            const auto old_mapping = load_segments(original);
            const auto new_mapping = load_segments(projected);
            for (const auto& spec : json_array(images.at(elf_sha256)))
            {
                const auto owner = patch_pc(spec.at("owner"));
                const auto helper = patch_pc(spec.at("helper"));
                const auto tail = patch_pc(spec.at("tail"));
                const auto tail_end = patch_pc(spec.at("tail_end"));
                const auto end = patch_pc(spec.at("end"));
                const auto hook_owner = patch_pc(spec.at("hook_owner"));
                const auto hook_pc = patch_pc(spec.at("hook_pc"));
                require(owner > 0 && owner < helper && helper < tail && tail < tail_end &&
                    tail_end <= end && end <= ee_ram_size && end - owner <= 4096u &&
                    hook_owner != owner && hook_pc > 0, "invalid structural rewrite range");
                auto words = pc_range(owner, end);
                bool hit = false;
                for (const auto pc : words)
                {
                    hit = hit || rows.contains(pc);
                }
                if (!hit)
                {
                    continue;
                }
                require(!result, "multiple structural rewrite candidates");
                std::set<std::uint32_t> blocks;
                for (const auto& item : json_array(spec.at("original_blocks")))
                {
                    require(blocks.insert(patch_pc(item)).second, "duplicate structural block");
                }
                const t_json* original_owner = nullptr;
                for (const auto& fn : json_array(meta.at("functions")))
                {
                    if (patch_pc(fn.at("vaddr")) == owner)
                    {
                        original_owner = &fn;
                        break;
                    }
                }
                require(original_owner && json_unsigned(original_owner->at("unsupported_count")) == 0,
                    "structural owner missing or unsupported");
                std::set<std::uint32_t> actual_words, actual_blocks;
                for (const auto& pc : json_array(original_owner->at("owned_instruction_pcs")))
                {
                    actual_words.insert(patch_pc(pc));
                }
                for (const auto& pc : json_array(original_owner->at("block_pcs")))
                {
                    actual_blocks.insert(patch_pc(pc));
                }
                require(actual_words == words && actual_blocks == blocks &&
                    inventory.words.contains(hook_pc) &&
                    inventory.words.at(hook_pc) == std::set<std::uint32_t>{hook_owner},
                    "structural rewrite original ownership differs");
                for (const auto pc : words)
                {
                    require(inventory.words.at(pc) == std::set<std::uint32_t>{owner},
                        "structural rewrite shared instruction");
                }
                for (const auto pc : blocks)
                {
                    require(inventory.blocks.at(pc) == std::set<std::uint32_t>{owner},
                        "structural rewrite shared dispatch");
                }
                require(hash_bytes(structural_region(original, owner, end)) ==
                    json_text(spec.at("original_sha256")), "structural original bytes differ");
                const auto projected_hash = hash_bytes(structural_region(projected, owner, end));
                const auto& variants = json_object(spec.at("variants"));
                require(variants.contains(projected_hash), "structural projected bytes are not certified");
                const auto& variant = variants.at(projected_hash);
                auto checked = words;
                checked.insert(hook_pc);
                for (const auto pc : checked)
                {
                    if (pc != hook_pc && !rows.contains(pc))
                    {
                        continue;
                    }
                    require(rows.contains(pc) && rows.at(pc).timing == 1 && rows.at(pc).mask == 0xffffffffu,
                        "structural rewrite requires explicit timing-1 word writes");
                    const auto& row = rows.at(pc);
                    require(mapped_word(original, old_mapping, pc, true) == row.original &&
                        mapped_word(projected, new_mapping, pc, true) == row.projected,
                        "structural rewrite projection differs");
                }
                const auto parse_word = [](const t_json& value)
                {
                    const auto& raw = json_text(value);
                    std::uint32_t word{};
                    require(raw.size() == 10 && (raw.starts_with("0x") || raw.starts_with("0X")),
                        "invalid structural hook word");
                    const auto parsed = std::from_chars(raw.data() + 2, raw.data() + raw.size(), word, 16);
                    require(parsed.ec == std::errc{} && parsed.ptr == raw.data() + raw.size(),
                        "invalid structural hook word");
                    return word;
                };
                require(rows.at(hook_pc).original == parse_word(spec.at("hook_old_word")) &&
                    rows.at(hook_pc).projected == parse_word(variant.at("hook_word")),
                    "structural hook identity differs");
                const bool borrow = json_boolean(variant.at("borrow_tail"));
                auto borrowed = borrow ? pc_range(tail, tail_end) : std::set<std::uint32_t>{};
                auto padding = pc_range(borrow ? tail_end : tail, end);
                for (const auto pc : padding)
                {
                    require(!inventory.blocks.contains(pc) && rows.contains(pc) && rows.at(pc).projected == 0,
                        "structural padding is not explicit non-entry storage");
                }
                for (const auto pc : borrowed)
                {
                    require(!inventory.blocks.contains(pc) && rows.contains(pc),
                        "structural borrowed tail is not explicit non-entry storage");
                }
                result = s_structural_rewrite{owner, helper, hook_owner, hook_pc,
                    {{owner, pc_range(owner, helper)}, {helper, pc_range(helper, tail)}},
                    std::move(blocks), std::move(borrowed), std::move(padding), std::move(words)};
            }
        }
        return result;
    }

    s_code_patch prepare_code_patch(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const s_data_patch_selection& selection,
        const std::filesystem::path& tools, bool allow_boot, bool allow_injected, bool allow_pairs)
    {
        require(!selection.groups.empty() && valid_sha256(selection.sha256), "explicit executable patch required");
        const auto catalogue = inspect_catalogue(elf, selection.directory);
        require(catalogue && catalogue->patch.sha256 == selection.sha256 &&
            digest_regular_file(catalogue->path).sha256 == selection.sha256, "patch source differs");
        const auto preview = preview_selection(*catalogue, selection.groups);
        const auto data = read_elf_bytes(elf);
        const auto writes = selection.partition_mixed ?
            select_groups(partition_mixed_selection(data, catalogue->patch, preview.groups, {}).executable,
                preview.groups) : select_groups(catalogue->patch, preview.groups);
        const auto spans = normalize_executable_writes(data, writes);
        require(!spans.empty() && spans.size() <= 4096, "invalid executable patch count");
        const auto meta_hash = digest_regular_file(metadata).sha256;
        const auto meta = read_manifest(metadata);
        std::set<std::uint32_t> owners;
        for (const auto& fn : json_array(meta.at("functions")))
        {
            const auto& pcs = json_array(fn.at("owned_instruction_pcs"));
            require(json_unsigned(fn.at("insn_count")) == pcs.size(), "incomplete instruction ownership");
            std::set<std::uint32_t> unique;
            for (const auto& pc : pcs)
            {
                require(unique.insert(patch_pc(pc)).second, "duplicate instruction ownership");
            }
            owners.insert(unique.begin(), unique.end());
        }
        std::map<std::uint32_t, std::uint32_t> known_data;
        std::string data_manifest_hash;
        const auto data_manifest = tools.parent_path() / "common/ps2_patch_data_words.json";
        if (allow_injected)
        {
            data_manifest_hash = digest_regular_file(data_manifest).sha256;
            known_data = known_file_data_words(read_manifest(data_manifest), catalogue->identity.sha256);
            require(digest_regular_file(data_manifest).sha256 == data_manifest_hash,
                "file-backed data manifest changed");
        }
        std::set<std::uint32_t> file_data;
        std::vector<s_patch_write> words;
        bool timed = false;
        for (const auto& span : spans)
        {
            require((span.write.timing == 1 || (allow_boot && span.write.timing == 0)) &&
                (owners.contains(span.write.address) || ((allow_injected || allow_pairs) && span.write.timing == 1)),
                "executable patch requires owned instructions with supported timing");
            timed = timed || span.write.timing == 0;
            words.push_back(span.write);
        }
        const auto rows = analyze_projection(data, words);
        std::string plan = timed ? "ps2-executable-vsync-v3\n" : "ps2-executable-vsync-v2\n";
        plan += std::to_string(rows.size()) + "\n";
        std::set<std::uint32_t> changed, boot_changed, missing_original;
        bool immediate_alu_only = true;
        std::map<std::uint32_t, s_code_word> patch_rows;
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            const auto& row = rows[i];
            require(row.status == "file_backed" && row.executable &&
                spans[i].byte_mask != 0, "invalid executable patch projection");
            if (known_data.contains(row.write.address))
            {
                require(row.write.timing == 1 && spans[i].byte_mask == 0xffffffffu &&
                    row.old_word == known_data.at(row.write.address) && !owners.contains(row.write.address),
                    "file-backed data word fails original identity, mask, timing or ownership");
                file_data.insert(row.write.address);
            }
            require(owners.contains(row.write.address) || file_data.contains(row.write.address) ||
                (row.write.timing == 1 && (allow_injected ||
                 (allow_pairs && row.old_word != 0 && row.old_word != row.write.value))),
                "unowned executable word requires injection or paired certification");
            if (!owners.contains(row.write.address) && !file_data.contains(row.write.address) &&
                row.old_word != 0 && row.old_word != row.write.value)
            {
                missing_original.insert(row.write.address);
            }
            require(patch_rows.emplace(row.write.address, s_code_word{row.old_word,
                row.write.value, row.write.timing, spans[i].byte_mask}).second, "duplicate patch word");
            if (row.old_word != row.write.value && !file_data.contains(row.write.address))
            {
                changed.insert(row.write.address);
                if (row.write.timing == 0)
                {
                    boot_changed.insert(row.write.address);
                }
                immediate_alu_only = immediate_alu_only &&
                    sparse_straight_replacement(patch_rows.at(row.write.address));
            }
            plan += hex_word(row.write.address) + " " + hex_word(row.old_word) + " " +
                hex_word(row.write.value) + " " + hex_word(spans[i].byte_mask);
            if (timed)
            {
                plan += " " + std::to_string(row.write.timing);
            }
            plan += "\n";
        }
        require(!timed || !boot_changed.empty(), "boot selection has no changed boot words");
        require(file_data.empty() || (!timed && !changed.empty()),
            "file-backed data requires a timing-1 executable replacement selection");
        auto image = project_words(data, words);
        std::optional<s_structural_rewrite> structure;
        std::string structure_hash;
        if (allow_injected)
        {
            const auto structure_manifest = tools.parent_path() / "common/ps2_patch_structural_rewrites.json";
            structure_hash = digest_regular_file(structure_manifest).sha256;
            structure = certified_structure(read_manifest(structure_manifest), catalogue->identity.sha256,
                data, image, meta, patch_rows);
            require(digest_regular_file(structure_manifest).sha256 == structure_hash,
                "structural rewrite manifest changed");
            require(!structure || (!timed && missing_original.empty()),
                "structural rewrite requires timing-1 and no paired table expansion");
        }
        std::vector<s_guarded_table> tables;
        if (!missing_original.empty())
        {
            require(allow_pairs && !timed && missing_original.size() <= 16u,
                "missing original words require bounded timing-1 paired certification");
            const auto inventory = patch_inventory(meta);
            tables = guarded_tables(data, inventory, missing_original);
            require(!tables.empty(), "no guarded jump table covers missing original words");
        }
        require(digest_regular_file(elf).sha256 == catalogue->identity.sha256 &&
            digest_regular_file(metadata).sha256 == meta_hash &&
            digest_regular_file(catalogue->path).sha256 == selection.sha256 &&
            discover_pnach(selection.directory, catalogue->identity.crc) == catalogue->path,
            "executable patch inputs changed");
        const auto plan_hash = hash_bytes(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(plan.data()), plan.size()));
        t_json receipt{{"schema", "ps2-native-code-patch-v1"}, {"elf_sha256", catalogue->identity.sha256},
            {"metadata_sha256", meta_hash}, {"patch_sha256", selection.sha256},
            {"groups", preview.groups}, {"words", rows.size()}, {"plan", plan},
            {"plan_sha256", plan_hash}, {"projected_elf_sha256", hash_bytes(image)}};
        if (selection.partition_mixed)
        {
            receipt["partition_mixed"] = true;
        }
        if (!file_data.empty())
        {
            require(digest_regular_file(data_manifest).sha256 == data_manifest_hash,
                "file-backed data manifest changed");
            receipt["file_data_manifest_sha256"] = data_manifest_hash;
            receipt["file_backed_data_words"] = file_data;
        }
        if (structure)
        {
            receipt["structural_manifest_sha256"] = structure_hash;
            receipt["structural_owner"] = structure->owner;
        }
        return {std::move(receipt), std::move(image), std::move(changed), std::move(boot_changed),
            immediate_alu_only, allow_injected, std::move(patch_rows), std::move(file_data),
            std::move(missing_original), std::move(tables), std::move(structure)};
    }

    static std::optional<std::uint32_t> direct_jump_target(std::uint32_t pc, std::uint32_t word, unsigned opcode = 2u)
    {
        std::optional<std::uint32_t> result;
        if ((word >> 26) == opcode)
        {
            result = ((pc + 4u) & 0xf0000000u) | ((word & 0x03ffffffu) << 2);
        }
        return result;
    }

    // Match the existing Python straight-line trampoline certificate.
    static bool straight_injected_word(std::uint32_t word, bool wrapper = false)
    {
        const auto opcode = word >> 26;
        bool supported = false;
        switch (opcode)
        {
            case 9u:
            case 13u:
            case 15u:
                supported = ((word >> 16) & 31u) != 31u;
                break;
            case 0u:
            {
                const auto function = word & 63u;
                supported = ((word >> 11) & 31u) != 31u &&
                    (function == 0u || function == 2u || function == 3u || function == 18u ||
                     function == 24u || function == 26u || function == 33u || function == 35u);
                break;
            }
            case 49u:
                supported = !wrapper;
                break;
            case 17u:
                supported = !wrapper && (((word >> 21) & 31u) == 4u ||
                    (((word >> 21) & 31u) == 16u && (word & 63u) <= 2u));
                break;
            default:
                break;
        }
        return supported;
    }

    std::set<std::uint32_t> instruction_set(const t_json& fn, const char* key)
    {
        std::set<std::uint32_t> result;
        for (const auto& item : json_array(fn.at(key)))
        {
            const auto pc = patch_pc(item);
            require(pc != 0 && result.insert(pc).second, "invalid patch owner inventory");
        }
        return result;
    }

    t_wrapper_targets wrapper_candidates(const s_code_patch& patch, const t_json& original)
    {
        t_wrapper_targets result;
        if (patch.allow_injected)
        {
            std::map<std::uint32_t, const t_json*> owners;
            std::map<std::uint32_t, std::set<std::uint32_t>> words, blocks;
            for (const auto& fn : json_array(original.at("functions")))
            {
                const auto entry = patch_pc(fn.at("vaddr"));
                require(owners.emplace(entry, &fn).second, "duplicate original owner");
                for (const auto pc : instruction_set(fn, "owned_instruction_pcs"))
                {
                    words[pc].insert(entry);
                }
                for (const auto pc : instruction_set(fn, "block_pcs"))
                {
                    blocks[pc].insert(entry);
                }
            }
            for (const auto pc : patch.changed)
            {
                if (!words.contains(pc))
                {
                    continue;
                }
                const auto& row = patch.rows.at(pc);
                const auto old_target = direct_jump_target(pc, row.original, 3u);
                const auto target = direct_jump_target(pc, row.projected, 3u);
                if (!old_target || !target || old_target == target || words.contains(*target))
                {
                    continue;
                }
                require(row.timing == 1 && patch.boot_changed.empty() && patch.rows.contains(*target) &&
                    owners.contains(*old_target) && blocks.contains(*old_target) &&
                    blocks.at(*old_target) == std::set<std::uint32_t>{*old_target} &&
                    words.at(pc).size() == 1, "wrapper call lacks unique original ownership");
                const auto& callee = *owners.at(*old_target);
                require(json_unsigned(callee.at("unsupported_count")) == 0,
                    "wrapper callee contains unsupported instructions");
                for (const auto word : instruction_set(callee, "owned_instruction_pcs"))
                {
                    require(!patch.changed.contains(word), "wrapper callee is changed");
                }
                for (const auto block : instruction_set(callee, "block_pcs"))
                {
                    require(blocks.at(block) == std::set<std::uint32_t>{*old_target},
                        "wrapper callee has shared dispatch");
                }
                require(result[*target].emplace(pc, *old_target).second,
                    "duplicate wrapper call site");
            }
        }
        return result;
    }

    std::set<std::uint32_t> certify_wrapper(const s_code_patch& patch,
        const t_wrapper_calls& calls, const t_json& original, const t_json& projected,
        std::uint32_t entry, const std::set<std::uint32_t>& all_words,
        const std::set<std::uint32_t>& all_blocks)
    {
        std::set<std::uint32_t> targets, words, blocks;
        for (const auto& [site, target] : calls)
        {
            (void)site;
            targets.insert(target);
        }
        require(targets.size() == 1 || (targets.size() == 2 && calls.size() == 2),
            "ambiguous injected call target");
        for (const auto& callee : json_array(original.at("functions")))
        {
            if (targets.contains(patch_pc(callee.at("vaddr"))))
            {
                const auto owned = instruction_set(callee, "owned_instruction_pcs");
                const auto dispatch = instruction_set(callee, "block_pcs");
                words.insert(owned.begin(), owned.end());
                blocks.insert(dispatch.begin(), dispatch.end());
            }
        }
        require(!words.empty() && !blocks.empty(), "wrapper callee metadata missing");
        const auto actual_words = instruction_set(projected, "owned_instruction_pcs");
        const auto actual_blocks = instruction_set(projected, "block_pcs");
        require(!all_blocks.contains(entry) && !blocks.contains(entry) &&
            patch_pc(projected.at("vaddr")) == entry &&
            projected.at("host_symbol") == "ee_fn_" + hex_word(entry) &&
            json_unsigned(projected.at("unsupported_count")) == 0 &&
            json_unsigned(projected.at("insn_count")) == actual_words.size() &&
            std::includes(actual_words.begin(), actual_words.end(), words.begin(), words.end()) &&
            std::includes(actual_words.begin(), actual_words.end(), actual_blocks.begin(), actual_blocks.end()) &&
            std::includes(actual_blocks.begin(), actual_blocks.end(), blocks.begin(), blocks.end()),
            "wrapper does not retain complete original callee");
        std::set<std::uint32_t> extra;
        for (const auto pc : actual_words)
        {
            if (!words.contains(pc))
            {
                extra.insert(pc);
            }
        }
        require(extra.size() >= 3 && extra.size() <= 64 && *extra.begin() == entry,
            "invalid wrapper cave span");
        const auto tail = *extra.rbegin() - 4u;
        std::uint64_t expected = entry;
        for (const auto pc : extra)
        {
            require(pc == expected && !all_words.contains(pc) && patch.rows.contains(pc),
                "wrapper cave is not an explicit unowned contiguous span");
            const auto& row = patch.rows.at(pc);
            require(row.timing == 1 && row.original == 0, "wrapper cave is not originally zero");
            expected += 4u;
        }
        const auto word = [&](std::uint32_t pc)
        {
            return patch.rows.at(pc).projected;
        };
        std::set<std::uint32_t> published{entry};
        if (targets.size() == 1)
        {
            for (const auto pc : extra)
            {
                if (pc < tail)
                {
                    require(straight_injected_word(word(pc), true), "unsupported wrapper prefix");
                }
                else if (pc == tail)
                {
                    require(direct_jump_target(pc, word(pc)) == *targets.begin(), "wrapper J tail differs");
                }
                else
                {
                    require(word(pc) == 0, "wrapper delay slot must be zero");
                }
            }
        }
        else
        {
            std::optional<std::uint32_t> branch;
            for (const auto pc : extra)
            {
                const auto opcode = word(pc) >> 26;
                if (opcode == 4u || opcode == 5u)
                {
                    require(!branch, "conditional wrapper requires exactly one forward branch");
                    branch = pc;
                }
            }
            require(branch && *branch >= 4u && extra.contains(*branch - 4u),
                "conditional wrapper lacks RA predicate");
            const auto predicate = word(*branch - 4u);
            const auto instruction = word(*branch);
            const auto reg = (predicate >> 16) & 31u;
            const auto mask = predicate & 0xffffu;
            require((predicate >> 26) == 12u && ((predicate >> 21) & 31u) == 31u &&
                reg != 0u && reg != 31u && mask != 0u &&
                ((instruction >> 21) & 31u) == reg && ((instruction >> 16) & 31u) == 0u,
                "conditional wrapper branch is not controlled by ANDI of RA");
            const auto offset = instruction & 0xffffu;
            require(offset > 0u && offset < 0x8000u, "conditional wrapper requires a forward branch");
            const auto taken64 = static_cast<std::uint64_t>(*branch) + 4u + 4u * offset;
            const auto fallthrough64 = static_cast<std::uint64_t>(*branch) + 8u;
            require(fallthrough64 < taken64 && taken64 <= tail && taken64 - 8u >= fallthrough64,
                "conditional wrapper branch leaves its bounded cave");
            const auto taken = static_cast<std::uint32_t>(taken64);
            const auto fallthrough = static_cast<std::uint32_t>(fallthrough64);
            const auto first_tail = taken - 8u;
            const auto first_target = direct_jump_target(first_tail, word(first_tail));
            const auto second_target = direct_jump_target(tail, word(tail));
            require(first_target && second_target &&
                std::set<std::uint32_t>{*first_target, *second_target} == targets &&
                word(first_tail + 4u) == 0u && word(tail + 4u) == 0u,
                "conditional wrapper tail destinations differ from original callees");
            const std::set<std::uint32_t> excluded{*branch - 4u, *branch, first_tail,
                first_tail + 4u, tail, tail + 4u};
            for (const auto pc : extra)
            {
                if (!excluded.contains(pc))
                {
                    require(straight_injected_word(word(pc), true),
                        "unsupported conditional wrapper arithmetic");
                }
            }
            for (const auto& [site, target] : calls)
            {
                const bool nonzero = ((site + 8u) & mask) != 0u;
                const bool branch_taken = (instruction >> 26) == 5u ? nonzero : !nonzero;
                require((branch_taken ? *second_target : *first_target) == target,
                    "conditional wrapper RA predicate redirects to wrong original callee");
            }
            published.insert(taken);
            published.insert(fallthrough);
        }
        for (const auto pc : published)
        {
            require(!all_blocks.contains(pc), "wrapper dispatch overlaps original owner");
            blocks.insert(pc);
        }
        require(actual_blocks == blocks, "wrapper dispatch coverage differs");
        return published;
    }

    std::set<std::uint32_t> certify_split_record(const s_structural_rewrite& structure,
        std::uint32_t entry, const t_json& fn, const std::set<std::uint32_t>& all_blocks)
    {
        const auto words = instruction_set(fn, "owned_instruction_pcs");
        const auto blocks = instruction_set(fn, "block_pcs");
        require(patch_pc(fn.at("vaddr")) == entry && fn.at("host_symbol") == "ee_fn_" + hex_word(entry) &&
            json_unsigned(fn.at("unsupported_count")) == 0 &&
            json_unsigned(fn.at("insn_count")) == words.size() && words == structure.roots.at(entry) &&
            blocks.contains(entry) && std::includes(words.begin(), words.end(), blocks.begin(), blocks.end()),
            "structural split lift coverage differs");
        std::set<std::uint32_t> added;
        for (const auto pc : blocks)
        {
            if (!all_blocks.contains(pc))
            {
                added.insert(pc);
            }
            else
            {
                require(structure.original_blocks.contains(pc), "structural split overlaps unrelated dispatch");
            }
        }
        return added;
    }

    std::set<std::uint32_t> certify_trampoline(const s_code_patch& patch,
        const t_json& original, const t_json& projected,
        const std::set<std::uint32_t>& all_words, const std::set<std::uint32_t>& all_blocks,
        const t_wrapper_targets& wrappers)
    {
        const auto words = instruction_set(original, "owned_instruction_pcs");
        const auto blocks = instruction_set(original, "block_pcs");
        const auto actual_words = instruction_set(projected, "owned_instruction_pcs");
        const auto actual_blocks = instruction_set(projected, "block_pcs");
        require(json_unsigned(projected.at("insn_count")) == actual_words.size() &&
            std::includes(actual_words.begin(), actual_words.end(), words.begin(), words.end()) &&
            std::includes(actual_blocks.begin(), actual_blocks.end(), blocks.begin(), blocks.end()) &&
            std::includes(actual_words.begin(), actual_words.end(), actual_blocks.begin(), actual_blocks.end()),
            "projected trampoline loses original ownership");
        std::set<std::uint32_t> extra, new_blocks;
        for (const auto pc : actual_words)
        {
            if (!words.contains(pc))
            {
                extra.insert(pc);
            }
        }
        for (const auto pc : actual_blocks)
        {
            if (!blocks.contains(pc))
            {
                new_blocks.insert(pc);
            }
        }
        std::optional<std::uint32_t> source;
        std::optional<std::uint32_t> target;
        for (const auto pc : words)
        {
            if (patch.changed.contains(pc))
            {
                const auto& row = patch.rows.at(pc);
                const auto old_call = direct_jump_target(pc, row.original, 3u);
                const auto new_call = direct_jump_target(pc, row.projected, 3u);
                const bool wrapper_call = old_call && new_call && wrappers.contains(*new_call) &&
                    wrappers.at(*new_call).contains(pc) && wrappers.at(*new_call).at(pc) == *old_call;
                const bool structural_hook = patch.structure && pc == patch.structure->hook_pc &&
                    patch_pc(original.at("vaddr")) == patch.structure->hook_owner;
                if (structural_hook && patch.structure->borrowed.empty() && extra.empty() && new_blocks.empty())
                {
                    continue;
                }
                if (!sparse_straight_replacement(row) && !wrapper_call)
                {
                    require(!source && row.timing == 1, "trampoline requires one timing-1 hook");
                    source = pc;
                    target = direct_jump_target(pc, row.projected);
                    require(target && extra.contains(*target), "trampoline hook must redirect to new instructions");
                }
            }
        }
        if (!extra.empty() || !new_blocks.empty() || source)
        {
            require(patch.allow_injected && patch.boot_changed.empty() && source && target &&
                *source <= 0xfffffff4u && extra.size() >= 3 && extra.size() <= 64 &&
                *extra.begin() == *target, "invalid trampoline span or timing");
            const auto resume = *source + 8u;
            const auto tail = *extra.rbegin() - 4u;
            require(words.contains(resume) && new_blocks == std::set<std::uint32_t>{*target, resume},
                "trampoline dispatch delta differs");
            for (const auto pc : new_blocks)
            {
                require(!all_blocks.contains(pc), "trampoline overlaps original dispatch");
            }
            const bool borrowed = patch.structure && patch_pc(original.at("vaddr")) == patch.structure->hook_owner &&
                *source == patch.structure->hook_pc && !patch.structure->borrowed.empty();
            require(!borrowed || extra == patch.structure->borrowed, "borrowed trampoline span differs");
            std::uint64_t expected = *target;
            for (const auto pc : extra)
            {
                require(pc == expected && (borrowed || !all_words.contains(pc)) && patch.rows.contains(pc),
                    "trampoline is not an explicit certified contiguous span");
                const auto& row = patch.rows.at(pc);
                require(row.timing == 1 && (borrowed || row.original == 0),
                    "trampoline cave is not originally zero or certified borrowed storage");
                if (pc < tail)
                {
                    require(straight_injected_word(row.projected), "unsupported trampoline prefix");
                }
                else if (pc == tail)
                {
                    require(direct_jump_target(pc, row.projected) == resume, "trampoline J tail differs");
                }
                else
                {
                    require(row.projected == 0 || straight_injected_word(row.projected),
                        "unsupported trampoline delay slot");
                }
                expected += 4u;
            }
            const auto displaced = patch.rows.at(*source).original;
            const auto replacement = patch.rows.at(*target).projected;
            require(displaced == replacement || ((displaced >> 26) == 15u &&
                (displaced >> 16) == (replacement >> 16)), "trampoline loses displaced instruction");
        }
        return new_blocks;
    }

    std::set<std::uint32_t> sparse_patch_owners(const s_code_patch& patch, const t_json& original)
    {
        require((patch.immediate_alu_only || patch.allow_injected) && !patch.changed.empty(),
            "sparse patch requires supported straight replacements or certified injection");
        std::set<std::uint32_t> all_words;
        for (const auto& fn : json_array(original.at("functions")))
        {
            const auto words = instruction_set(fn, "owned_instruction_pcs");
            all_words.insert(words.begin(), words.end());
        }
        const auto wrappers = wrapper_candidates(patch, original);
        for (const auto pc : patch.changed)
        {
            const auto& row = patch.rows.at(pc);
            if (patch.structure && (patch.structure->words.contains(pc) || pc == patch.structure->hook_pc))
            {
                continue;
            }
            if (!sparse_straight_replacement(row))
            {
                const auto target = direct_jump_target(pc, row.projected);
                const auto old_call = direct_jump_target(pc, row.original, 3u);
                const auto new_call = direct_jump_target(pc, row.projected, 3u);
                const bool wrapper_call = old_call && new_call && wrappers.contains(*new_call) &&
                    wrappers.at(*new_call).contains(pc) && wrappers.at(*new_call).at(pc) == *old_call;
                if (!(patch.allow_injected && patch.boot_changed.empty() && row.timing == 1 &&
                    (!all_words.contains(pc) || wrapper_call || (target && !all_words.contains(*target) &&
                     patch.changed.contains(*target)))))
                {
                    throw std::runtime_error("unsupported sparse replacement or trampoline hook: PC=0x" +
                        hex_word(pc) + " original=0x" + hex_word(row.original) + " projected=0x" +
                        hex_word(row.projected) + " mask=0x" + hex_word(row.mask) +
                        " timing=" + std::to_string(row.timing));
                }
            }
        }
        std::map<std::uint32_t, std::size_t> block_owners;
        std::set<std::uint32_t> covered, affected;
        const auto& functions = json_array(original.at("functions"));
        for (const auto& fn : functions)
        {
            for (const auto& pc : json_array(fn.at("block_pcs")))
            {
                ++block_owners[patch_pc(pc)];
            }
            bool hit = false;
            bool boot = false;
            bool vsync = false;
            for (const auto& pc : json_array(fn.at("owned_instruction_pcs")))
            {
                const auto address = patch_pc(pc);
                if (patch.changed.contains(address))
                {
                    covered.insert(address);
                    hit = true;
                    boot = boot || patch.boot_changed.contains(address);
                    vsync = vsync || !patch.boot_changed.contains(address);
                }
            }
            if (hit)
            {
                require(!(boot && vsync), "boot and VSync changes share a compiled owner");
                require(json_unsigned(fn.at("unsupported_count")) == 0 &&
                    affected.insert(patch_pc(fn.at("vaddr"))).second,
                    "unsupported or duplicate sparse patch owner");
            }
        }
        require((!affected.empty() || !patch.tables.empty()) && affected.size() + wrappers.size() <= 128,
            "sparse patch owner coverage or budget differs");
        for (const auto pc : patch.changed)
        {
            require(covered.contains(pc) || patch.missing_original.contains(pc) ||
                (patch.allow_injected && !all_words.contains(pc)),
                "sparse patch owner coverage differs");
        }
        for (const auto& fn : functions)
        {
            if (affected.contains(patch_pc(fn.at("vaddr"))))
            {
                for (const auto& pc : json_array(fn.at("block_pcs")))
                {
                    require(block_owners.at(patch_pc(pc)) == 1,
                        "sparse patch has shared dispatch ownership");
                }
            }
        }
        for (const auto& [entry, calls] : wrappers)
        {
            for (const auto& [site, callee] : calls)
            {
                (void)site;
                require(!affected.contains(callee), "wrapper original callee overlaps affected owners");
            }
            require(affected.insert(entry).second, "wrapper root overlaps affected owners");
        }
        if (patch.structure)
        {
            require(affected.contains(patch.structure->owner) && affected.contains(patch.structure->hook_owner) &&
                affected.insert(patch.structure->helper).second && affected.size() <= 128u,
                "invalid structural split owner inventory");
        }
        return affected;
    }

}
