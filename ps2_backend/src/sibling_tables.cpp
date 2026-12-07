#include "ps2_backend/sibling_tables.h"

#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>

namespace ps2_backend
{
    namespace
    {
        std::uint32_t word(std::span<const std::uint8_t> image, std::size_t offset)
        {
            return static_cast<std::uint32_t>(image[offset]) |
                (static_cast<std::uint32_t>(image[offset + 1]) << 8) |
                (static_cast<std::uint32_t>(image[offset + 2]) << 16) |
                (static_cast<std::uint32_t>(image[offset + 3]) << 24);
        }

        bool executable(const s_elf_mapping& mapping, std::uint32_t pc)
        {
            // Match the stricter native lift admission boundary: never
            // speculate into zero-fill or an ambiguous overlapping mapping.
            std::size_t owners = 0;
            bool backed = false;
            const auto end = static_cast<std::uint64_t>(pc) + 4;
            for (const auto& segment : mapping.segments)
            {
                if (pc >= segment.address && end <=
                    static_cast<std::uint64_t>(segment.address) + segment.memsz)
                {
                    ++owners;
                    backed = (segment.flags & 1u) != 0 &&
                        end <= static_cast<std::uint64_t>(segment.address) + segment.filesz;
                }
            }
            return pc != 0 && (pc & 3u) == 0 && owners == 1 && backed;
        }

        std::uint32_t signed16(std::uint32_t value)
        {
            const auto low = value & 0xffffu;
            return (low & 0x8000u) != 0 ? low | 0xffff0000u : low;
        }

        std::vector<std::uint32_t> neighbors(const std::vector<std::uint32_t>& words,
            std::uint32_t anchor, unsigned limit)
        {
            std::vector<std::uint32_t> result;
            const auto found = std::find(words.begin(), words.end(), anchor);
            if (found == words.end() || limit == 0)
            {
                return result;
            }
            const auto index = static_cast<std::size_t>(found - words.begin());
            std::set<std::uint32_t> seen{anchor};
            const auto consider = [&](std::size_t position)
            {
                const auto pc = words[position];
                if (result.size() < limit && seen.insert(pc).second)
                {
                    result.push_back(pc);
                }
            };
            // At equal distance, the left neighbor precedes the right one.
            for (std::size_t distance = 1; distance < words.size() && result.size() < limit; ++distance)
            {
                if (distance <= index)
                {
                    consider(index - distance);
                }
                if (distance < words.size() - index)
                {
                    consider(index + distance);
                }
            }
            return result;
        }
    }

    c_sibling_tables::c_sibling_tables(std::span<const std::uint8_t> image)
    {
        const auto mapping = load_segments(image);
        const auto table_words = [&](std::uint32_t address, std::uint32_t count)
        {
            std::vector<std::uint32_t> result;
            if ((address & 3u) != 0)
            {
                return result;
            }
            // Require a single file-backed table (no competing mapping).
            const s_load_segment* owner = nullptr;
            const auto end = static_cast<std::uint64_t>(address) + 4u * count;
            for (const auto& segment : mapping.segments)
            {
                if (address < static_cast<std::uint64_t>(segment.address) + segment.memsz &&
                    end > segment.address)
                {
                    if (owner != nullptr || address < segment.address ||
                        end > static_cast<std::uint64_t>(segment.address) + segment.filesz)
                    {
                        return result;
                    }
                    owner = &segment;
                }
            }
            if (owner != nullptr)
            {
                const auto offset = static_cast<std::size_t>(owner->offset) + address - owner->address;
                for (std::uint32_t i = 0; i < count; ++i)
                {
                    const auto target = word(image, offset + 4u * i);
                    if (!executable(mapping, target))
                    {
                        result.clear();
                        break;
                    }
                    result.push_back(target);
                }
            }
            return result;
        };
        for (const auto& segment : mapping.segments)
        {
            const std::size_t first = (0u - segment.address) & 3u;
            const auto length = static_cast<std::size_t>(segment.filesz);
            const auto file = static_cast<std::size_t>(segment.offset);
            std::vector<std::uint32_t> run;
            const auto finish = [&]()
            {
                if (run.size() >= 4)
                {
                    const std::set<std::uint32_t> distinct(run.begin(), run.end());
                    if (distinct.size() >= 4)
                    {
                        m_pointer_runs.push_back({std::move(run), distinct.size()});
                    }
                }
                run.clear();
            };
            for (std::size_t offset = first; offset + 4 <= length; offset += 4)
            {
                const auto candidate = word(image, file + offset);
                if (executable(mapping, candidate))
                {
                    run.push_back(candidate);
                }
                else
                {
                    finish();
                }
                if ((segment.flags & 1u) == 0 || offset < 32)
                {
                    continue;
                }
                // Same guarded SLTIU/BEQ, LUI/SLL/ADDIU/ADDU, LW, JR
                // sequence as the legacy live pointer-table reference.
                const auto jr = candidate;
                const auto index = (jr >> 21) & 31u;
                if ((jr & 0xfc1fffffu) != 8u || index == 0 || index == 31)
                {
                    continue;
                }
                std::array<std::uint32_t, 8> sequence{};
                for (std::size_t i = 0; i < sequence.size(); ++i)
                {
                    sequence[i] = word(image, file + offset - 32 + 4 * i);
                }
                const auto [bound, guard, delay, upper, shift, lower, add, load] = sequence;
                const auto predicate = (bound >> 16) & 31u;
                const auto count = bound & 0xffffu;
                const auto base = (upper >> 16) & 31u;
                const bool delay_copy = (delay & 0xfc1f07ffu) == 0x2du &&
                    ((delay >> 11) & 31u) != index;
                const auto add_rs = (add >> 21) & 31u;
                const auto add_rt = (add >> 16) & 31u;
                if (!(bound >> 26 == 0x0bu && ((bound >> 21) & 31u) == index &&
                    predicate != 0 && predicate != index && count >= 2 && count <= 128 &&
                    guard >> 26 == 4u && ((guard >> 21) & 31u) == predicate &&
                    ((guard >> 16) & 31u) == 0 && (delay == 0 || delay_copy) &&
                    upper >> 26 == 0x0fu && base != 0 && base != index &&
                    shift >> 26 == 0 && (shift & 63u) == 0 && ((shift >> 21) & 31u) == 0 &&
                    ((shift >> 16) & 31u) == index && ((shift >> 11) & 31u) == index &&
                    ((shift >> 6) & 31u) == 2 &&
                    lower >> 26 == 9u && ((lower >> 21) & 31u) == base &&
                    ((lower >> 16) & 31u) == base &&
                    add >> 26 == 0 && (add & 63u) == 0x21u && ((add >> 11) & 31u) == index &&
                    ((add_rs == index && add_rt == base) || (add_rs == base && add_rt == index)) &&
                    load >> 26 == 0x23u && ((load >> 21) & 31u) == index &&
                    ((load >> 16) & 31u) == index && (load & 0xffffu) == 0))
                {
                    continue;
                }
                const auto jr_pc = segment.address + static_cast<std::uint32_t>(offset);
                const auto guard_target = jr_pc - 24u + 4u * signed16(guard);
                if (static_cast<std::uint64_t>(guard_target) >= jr_pc - 20u &&
                    static_cast<std::uint64_t>(guard_target) <= static_cast<std::uint64_t>(jr_pc) + 4u)
                {
                    continue;
                }
                auto words = table_words(((upper & 0xffffu) << 16) + signed16(lower), count);
                if (!words.empty())
                {
                    m_guarded_tables.push_back(std::move(words));
                }
            }
            finish();
        }
    }

    std::vector<std::uint32_t> c_sibling_tables::pointers(std::uint32_t anchor, unsigned limit) const
    {
        if (limit > 128)
        {
            throw std::runtime_error("sibling limit exceeds 128");
        }
        const s_run* best = nullptr;
        if (limit != 0 && anchor != 0 && (anchor & 3u) == 0)
        {
            for (const auto& run : m_pointer_runs)
            {
                if (std::find(run.words.begin(), run.words.end(), anchor) != run.words.end() &&
                    (best == nullptr || run.distinct > best->distinct ||
                        (run.distinct == best->distinct && run.words.size() < best->words.size())))
                {
                    best = &run;
                }
            }
        }
        return best == nullptr ? std::vector<std::uint32_t>{} : neighbors(best->words, anchor, limit);
    }

    std::vector<std::uint32_t> c_sibling_tables::guarded(std::uint32_t anchor, unsigned limit) const
    {
        if (limit > 128)
        {
            throw std::runtime_error("sibling limit exceeds 128");
        }
        if (limit != 0 && anchor != 0 && (anchor & 3u) == 0)
        {
            for (const auto& words : m_guarded_tables)
            {
                if (std::find(words.begin(), words.end(), anchor) != words.end())
                {
                    return neighbors(words, anchor, limit);
                }
            }
        }
        return {};
    }
}
