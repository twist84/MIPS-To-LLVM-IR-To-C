#include "backend_digest_detail.h"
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
        return backend_detail::sha256_bytes(bytes);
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

    bool sparse_straight_replacement(const s_code_word& row)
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


}
