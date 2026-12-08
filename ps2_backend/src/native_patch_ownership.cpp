#include "native_activation_detail.h"
#include "native_patch_detail.h"

#include <algorithm>
#include <set>
#include <utility>

namespace ps2_backend::native_patch_detail
{
    using native_activation_detail::require;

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
