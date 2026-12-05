#include "ps2_backend/projection.h"
#include "ps2_backend/options.h"
#include "ps2_backend/layout.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <set>
#include <stdexcept>

namespace ps2_backend
{
    namespace
    {
        std::uint32_t read_word(std::span<const std::uint8_t> data, std::size_t offset)
        {
            if (offset > data.size() || data.size() - offset < 4)
            {
                throw std::runtime_error("truncated ELF word");
            }
            return static_cast<std::uint32_t>(data[offset]) |
                (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                (static_cast<std::uint32_t>(data[offset + 3]) << 24);
        }

        std::uint16_t read_half(std::span<const std::uint8_t> data, std::size_t offset)
        {
            if (offset > data.size() || data.size() - offset < 2)
            {
                throw std::runtime_error("truncated ELF halfword");
            }
            return static_cast<std::uint16_t>(data[offset] |
                (static_cast<std::uint32_t>(data[offset + 1]) << 8));
        }

        std::uint64_t end_address(const s_load_segment& segment)
        {
            return static_cast<std::uint64_t>(segment.address) + segment.memsz;
        }

        std::uint64_t end_file_address(const s_load_segment& segment)
        {
            return static_cast<std::uint64_t>(segment.address) + segment.filesz;
        }

        bool overlaps(std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint64_t d)
        {
            return a < d && b > c;
        }

        std::vector<const s_load_segment*> matches(const s_elf_mapping& mapping,
                                                    std::uint32_t address, unsigned width)
        {
            std::vector<const s_load_segment*> result;
            for (const auto& segment : mapping.segments)
            {
                if (overlaps(address, static_cast<std::uint64_t>(address) + width,
                             segment.address, end_address(segment)))
                {
                    result.push_back(&segment);
                }
            }
            return result;
        }

        bool valid_write(const s_patch_write& write)
        {
            return (write.width == 1 || write.width == 2 || write.width == 4) &&
                static_cast<std::uint64_t>(write.address) + write.width <= ee_ram_size &&
                write.value < (std::uint64_t{1} << (write.width * 8)) && write.timing <= 2;
        }

        s_projection_row analyze_word(std::span<const std::uint8_t> data,
                                      const s_elf_mapping& mapping, const s_patch_write& write)
        {
            if (!valid_write(write) || write.width != 4 || write.address % 4 != 0)
            {
                throw std::runtime_error("static projection requires aligned 32-bit EE writes");
            }
            s_projection_row row{};
            row.write = write;
            const auto found = matches(mapping, write.address, 4);
            if (found.size() != 1)
            {
                row.status = found.empty() ? "unmapped" : "ambiguous";
                return row;
            }
            const auto& segment = *found.front();
            row.segment = segment.index;
            row.executable = (segment.flags & 1u) != 0;
            const auto end = static_cast<std::uint64_t>(write.address) + 4;
            if (write.address < segment.address || end > end_address(segment))
            {
                row.status = "partial_mapping";
            }
            else if (end > end_file_address(segment))
            {
                row.status = "not_file_backed";
            }
            else
            {
                const auto offset = static_cast<std::uint64_t>(segment.offset) +
                    write.address - segment.address;
                const bool protected_header = std::any_of(mapping.protected_ranges.begin(),
                    mapping.protected_ranges.end(), [&](const auto& range)
                    {
                        return overlaps(offset, offset + 4, range.first, range.second);
                    });
                const bool aliased = std::any_of(mapping.segments.begin(), mapping.segments.end(),
                    [&](const auto& other)
                    {
                        return other.index != segment.index && other.filesz != 0 &&
                            overlaps(offset, offset + 4, other.offset,
                                static_cast<std::uint64_t>(other.offset) + other.filesz);
                    });
                if (protected_header)
                {
                    row.status = "protected_header";
                }
                else if (aliased)
                {
                    row.status = "aliased_file_offset";
                }
                else
                {
                    row.status = "file_backed";
                    row.file_offset = offset;
                    row.old_word = read_word(data, static_cast<std::size_t>(offset));
                }
            }
            return row;
        }

        std::vector<s_executable_span> normalize(std::span<const std::uint8_t> data,
            const s_elf_mapping& mapping, std::span<const s_patch_write> writes)
        {
            if (writes.empty())
            {
                throw std::runtime_error("no selected writes");
            }
            std::vector<s_executable_span> result;
            std::map<std::uint32_t, std::size_t> indices;
            for (const auto& write : writes)
            {
                if (!valid_write(write))
                {
                    throw std::runtime_error("invalid typed executable write");
                }
                for (unsigned i = 0; i < write.width; ++i)
                {
                    const auto address = write.address + i;
                    const auto pc = address & ~std::uint32_t{3};
                    const auto [found, inserted] = indices.try_emplace(pc, result.size());
                    if (inserted)
                    {
                        const auto row = analyze_word(data, mapping, {write.timing, pc, 0, write.line, 4});
                        if (row.status != "file_backed" || !row.executable)
                        {
                            throw std::runtime_error("typed patch word is not file-backed executable memory");
                        }
                        result.push_back({{write.timing, pc, row.old_word, write.line, 4}, 0, {}});
                    }
                    auto& word = result[found->second];
                    const auto shift = (address - pc) * 8;
                    const auto mask = std::uint32_t{0xff} << shift;
                    if ((word.byte_mask & mask) != 0 || word.write.timing != write.timing)
                    {
                        throw std::runtime_error("overlapping patch bytes or mixed word timing");
                    }
                    const auto byte = (write.value >> (i * 8)) & 0xffu;
                    word.write.value = (word.write.value & ~mask) | (byte << shift);
                    word.byte_mask |= mask;
                    word.source_lines.push_back(write.line);
                }
            }
            for (auto& word : result)
            {
                std::sort(word.source_lines.begin(), word.source_lines.end());
                word.source_lines.erase(std::unique(word.source_lines.begin(), word.source_lines.end()),
                                        word.source_lines.end());
            }
            return result;
        }

        std::string hex_word(std::uint32_t value)
        {
            constexpr char digits[] = "0123456789ABCDEF";
            std::string result = "0x";
            for (int shift = 28; shift >= 0; shift -= 4)
            {
                result.push_back(digits[(value >> shift) & 15u]);
            }
            return result;
        }
    }

    std::vector<std::uint8_t> read_elf_bytes(const std::filesystem::path& elf)
    {
        constexpr std::uint64_t maximum = 256u * 1024u * 1024u;
        if (!std::filesystem::is_regular_file(elf))
        {
            throw std::runtime_error("ELF is not a regular file");
        }
        const auto size = std::filesystem::file_size(elf);
        const auto stamp = std::filesystem::last_write_time(elf);
        if (size > maximum)
        {
            throw std::runtime_error("ELF inspection exceeds 256 MiB limit");
        }
        std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
        std::ifstream stream(elf, std::ios::binary);
        if (!stream)
        {
            throw std::runtime_error("cannot open ELF");
        }
        if (!data.empty())
        {
            stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
        }
        if (!stream || stream.peek() != std::char_traits<char>::eof() || stream.bad() ||
            std::filesystem::file_size(elf) != size || std::filesystem::last_write_time(elf) != stamp)
        {
            throw std::runtime_error("ELF read failed or input changed");
        }
        return data;
    }

    s_elf_mapping load_segments(std::span<const std::uint8_t> data)
    {
        constexpr std::array<std::uint8_t, 7> ident{0x7f, 'E', 'L', 'F', 1, 1, 1};
        if (data.size() < 52 || !std::equal(ident.begin(), ident.end(), data.begin()) ||
            read_half(data, 16) != 2 || read_half(data, 18) != 8 || read_word(data, 20) != 1 ||
            read_half(data, 40) != 52)
        {
            throw std::runtime_error("expected ELF32 little-endian MIPS ET_EXEC");
        }
        const auto phoff = read_word(data, 28);
        const auto shoff = read_word(data, 32);
        const auto phnum = read_half(data, 44);
        const auto shnum = read_half(data, 48);
        const auto phend = static_cast<std::uint64_t>(phoff) + 32u * phnum;
        if (phoff < 52 || read_half(data, 42) != 32 || phnum == 0 ||
            phnum == 0xffff || phend > data.size())
        {
            throw std::runtime_error("unsupported or truncated program headers");
        }
        s_elf_mapping mapping;
        mapping.protected_ranges = {{0, 52}, {phoff, phend}};
        if (shoff != 0)
        {
            const auto shend = static_cast<std::uint64_t>(shoff) + 40u * shnum;
            if (shnum == 0 || read_half(data, 46) != 40 || shend > data.size())
            {
                throw std::runtime_error("unsupported or truncated section headers");
            }
            mapping.protected_ranges.emplace_back(shoff, shend);
        }
        else if (shnum != 0)
        {
            throw std::runtime_error("missing section header table");
        }
        for (std::size_t i = 0; i < phnum; ++i)
        {
            const auto offset = static_cast<std::size_t>(phoff) + i * 32;
            if (read_word(data, offset) != 1)
            {
                continue;
            }
            const s_load_segment segment{i, read_word(data, offset + 4),
                read_word(data, offset + 8), read_word(data, offset + 16),
                read_word(data, offset + 20), read_word(data, offset + 24)};
            if (segment.filesz > segment.memsz ||
                static_cast<std::uint64_t>(segment.offset) + segment.filesz > data.size() ||
                end_address(segment) > (std::uint64_t{1} << 32))
            {
                throw std::runtime_error("invalid PT_LOAD segment");
            }
            if (segment.memsz != 0)
            {
                mapping.segments.push_back(segment);
            }
        }
        if (mapping.segments.empty())
        {
            throw std::runtime_error("no PT_LOAD segments");
        }
        return mapping;
    }

    std::vector<s_projection_row> analyze_projection(std::span<const std::uint8_t> data,
                                                    std::span<const s_patch_write> writes)
    {
        const auto mapping = load_segments(data);
        std::set<std::uint32_t> seen;
        std::vector<s_projection_row> result;
        for (const auto& write : writes)
        {
            if (!seen.insert(write.address).second)
            {
                throw std::runtime_error("duplicate EE word write");
            }
            result.push_back(analyze_word(data, mapping, write));
        }
        return result;
    }

    std::vector<s_executable_span> normalize_executable_writes(std::span<const std::uint8_t> data,
                                                               std::span<const s_patch_write> writes)
    {
        return normalize(data, load_segments(data), writes);
    }

    std::string classify_write(std::span<const std::uint8_t> data, const s_elf_mapping& mapping,
                               const s_patch_write& write)
    {
        if (!valid_write(write) || write.timing > 1)
        {
            return "review";
        }
        const auto found = matches(mapping, write.address, write.width);
        if (found.empty())
        {
            return write.timing == 1 ? "ram" : "review";
        }
        if (found.size() != 1)
        {
            return "review";
        }
        const auto& segment = *found.front();
        const auto end = static_cast<std::uint64_t>(write.address) + write.width;
        if (write.address < segment.address || end > end_address(segment))
        {
            return "review";
        }
        if (write.address >= end_file_address(segment))
        {
            return write.timing == 1 ? "ram" : "review";
        }
        if (end <= end_file_address(segment) && (segment.flags & 1u) != 0)
        {
            try
            {
                normalize(data, mapping, std::span<const s_patch_write>(&write, 1));
                return "executable";
            }
            catch (const std::runtime_error&)
            {
                return "review";
            }
        }
        return "review";
    }

    std::vector<std::uint8_t> project_words(std::span<const std::uint8_t> data,
                                           std::span<const s_patch_write> writes)
    {
        if (writes.empty())
        {
            throw std::runtime_error("no selected writes");
        }
        const auto rows = analyze_projection(data, writes);
        if (std::any_of(rows.begin(), rows.end(), [](const auto& row)
            { return row.status != "file_backed"; }))
        {
            throw std::runtime_error("unprojectable selected writes");
        }
        std::vector<std::uint8_t> output(data.begin(), data.end());
        for (const auto& row : rows)
        {
            for (unsigned i = 0; i < 4; ++i)
            {
                output[static_cast<std::size_t>(row.file_offset) + i] =
                    static_cast<std::uint8_t>(row.write.value >> (8 * i));
            }
        }
        return output;
    }

    std::string projection_report_json(std::span<const std::uint8_t> data,
        const s_patch_file& patch, std::span<const std::string> names, bool normalized, bool project)
    {
        const auto identity = [](std::span<const std::uint8_t> bytes)
        {
            c_sha256 sha;
            sha.update(bytes);
            std::uint32_t crc = 0;
            for (std::size_t i = 0; i + 4 <= bytes.size(); i += 4)
            {
                crc ^= read_word(bytes, i);
            }
            return identity_json({"", hex_word(crc).substr(2), sha.finish(),
                static_cast<std::uint64_t>(bytes.size())});
        };
        const auto selected = select_groups(patch, names);
        auto writes = selected;
        std::vector<s_executable_span> spans;
        if (normalized)
        {
            spans = normalize_executable_writes(data, selected);
            writes.clear();
            for (const auto& span : spans)
            {
                writes.push_back(span.write);
            }
        }
        const auto rows = analyze_projection(data, writes);
        const bool projectable = std::all_of(rows.begin(), rows.end(), [](const auto& row)
            { return row.status == "file_backed"; });
        std::string result = "{\"schema\":\"";
        result += normalized ? "ps2-static-patch-projection-v2" : "ps2-static-patch-projection-v1";
        result += "\",\"original_elf\":" + identity(data) +
            ",\"patch_sha256\":" + json_string(patch.sha256) + ",\"groups\":[";
        bool first = true;
        for (const auto& group : patch.groups)
        {
            if (std::find(names.begin(), names.end(), group.name) != names.end())
            {
                if (!first)
                {
                    result += ",";
                }
                first = false;
                result += json_string(group.name);
            }
        }
        result += "],\"writes\":" + projection_json(rows) +
            ",\"projectable\":" + (projectable ? "true" : "false") +
            ",\"projected\":" + (project ? "true" : "false") +
            ",\"runtime_timing_implemented\":false";
        if (normalized)
        {
            const auto encoded = normalized_json(spans);
            // This is the serialization of our own typed span object, not an
            // externally supplied JSON document.
            const auto end = encoded.find("],\"writes\":");
            result += ",\"source_writes\":" + patch_writes_json(selected) +
                ",\"executable_spans\":" + encoded.substr(9, end - 8);
        }
        if (project)
        {
            const auto output = project_words(data, writes);
            result += ",\"projected_elf\":" + identity(output);
        }
        return result + "}";
    }

    std::string projection_json(std::span<const s_projection_row> rows)
    {
        std::string result = "[";
        for (const auto& row : rows)
        {
            if (result.size() > 1)
            {
                result += ",";
            }
            result += "{\"address\":" + json_string(hex_word(row.write.address)) +
                ",\"new_word\":" + json_string(hex_word(row.write.value)) +
                ",\"timing\":" + std::to_string(row.write.timing) +
                ",\"line\":" + std::to_string(row.write.line) + ",\"status\":" + json_string(row.status);
            if (row.segment)
            {
                result += ",\"segment\":" + std::to_string(*row.segment) +
                    ",\"executable\":" + (row.executable ? "true" : "false");
            }
            if (row.status == "file_backed")
            {
                result += ",\"file_offset\":" + std::to_string(row.file_offset) +
                    ",\"old_word\":" + json_string(hex_word(row.old_word));
            }
            result += "}";
        }
        return result + "]";
    }

    std::string normalized_json(std::span<const s_executable_span> spans)
    {
        std::vector<s_patch_write> writes;
        std::string result = "{\"spans\":[";
        bool first = true;
        for (const auto& span : spans)
        {
            writes.push_back(span.write);
            if (!first)
            {
                result += ",";
            }
            first = false;
            result += "{\"address\":" + json_string(hex_word(span.write.address)) +
                ",\"byte_mask\":" + json_string(hex_word(span.byte_mask)) + ",\"source_lines\":[";
            for (std::size_t i = 0; i < span.source_lines.size(); ++i)
            {
                result += (i == 0 ? "" : ",") + std::to_string(span.source_lines[i]);
            }
            result += "]}";
        }
        return result + "],\"writes\":" + patch_writes_json(writes) + "}";
    }
}
