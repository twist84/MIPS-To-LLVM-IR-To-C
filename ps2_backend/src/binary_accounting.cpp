#include "ps2_backend/binary_accounting.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace ps2_backend
{
    namespace
    {
        using t_bytes = std::span<const std::uint8_t>;

        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        bool in_range(t_bytes data, std::uint64_t offset, std::uint64_t length)
        {
            return offset <= data.size() && length <= data.size() - offset;
        }

        std::uint64_t read_le(t_bytes data, std::uint64_t offset, unsigned width)
        {
            require(in_range(data, offset, width), "truncated binary field");
            std::uint64_t value{};
            for (unsigned i = 0; i < width; ++i)
            {
                value |= static_cast<std::uint64_t>(data[static_cast<std::size_t>(offset) + i]) << (8u * i);
            }
            return value;
        }

        template <std::size_t N>
        bool magic(t_bytes data, std::uint64_t offset, const std::array<std::uint8_t, N>& expected)
        {
            return in_range(data, offset, N) &&
                std::equal(expected.begin(), expected.end(), data.subspan(static_cast<std::size_t>(offset), N).begin());
        }

        void add(std::uint64_t& total, std::uint64_t size, t_bytes data)
        {
            require(total <= data.size() && size <= data.size() - total,
                "section byte total exceeds file size");
            total += size;
        }

        struct s_coff_table
        {
            std::uint64_t offset{}, count{};
            bool pe{}, bigobj{};
            std::uint64_t machine{};
            std::uint64_t optional{};
        };

        s_coff_table coff_table(t_bytes data)
        {
            s_coff_table result;
            std::uint64_t header{};
            result.pe = magic(data, 0, std::array<std::uint8_t, 2>{'M', 'Z'});
            if (result.pe)
            {
                header = read_le(data, 60, 4);
                require(magic(data, header, std::array<std::uint8_t, 4>{'P', 'E', 0, 0}),
                    "invalid PE signature");
                header += 4;
            }
            result.bigobj = !result.pe &&
                magic(data, 0, std::array<std::uint8_t, 4>{0, 0, 255, 255});
            if (result.bigobj)
            {
                constexpr std::array<std::uint8_t, 16> guid{
                    0xc7, 0xa1, 0xba, 0xd1, 0xee, 0xba, 0xa9, 0x4b,
                    0xaf, 0x20, 0xfa, 0xf6, 0x6a, 0xa4, 0xdc, 0xb8};
                require(in_range(data, 0, 56) && magic(data, 12, guid), "unsupported COFF anonymous object");
                result.machine = read_le(data, 6, 2);
                result.count = read_le(data, 44, 4);
                result.offset = 56;
            }
            else
            {
                require(in_range(data, header, 20), "truncated COFF header");
                result.machine = read_le(data, header, 2);
                result.count = read_le(data, header + 2, 2);
                result.optional = read_le(data, header + 16, 2);
                result.offset = header + 20 + result.optional;
                require(result.machine == 0x14c || result.machine == 0x8664 ||
                    result.machine == 0xaa64 || result.machine == 0x1c4, "unsupported COFF machine");
            }
            require(result.count != 0 && in_range(data, result.offset, result.count * 40),
                "invalid COFF section table");
            return result;
        }

        t_json native_sections(t_bytes data)
        {
            std::uint64_t total{}, virtual_total{};
            if (magic(data, 0, std::array<std::uint8_t, 4>{0x7f, 'E', 'L', 'F'}))
            {
                require(in_range(data, 0, 16) && data[5] == 1 &&
                    (data[4] == 1 || data[4] == 2), "unsupported native ELF");
                const bool wide = data[4] == 2;
                require(in_range(data, 0, wide ? 64 : 52), "truncated native ELF header");
                const auto offset = read_le(data, wide ? 40 : 32, wide ? 8 : 4);
                const auto stride = read_le(data, wide ? 58 : 46, 2);
                const auto count = read_le(data, wide ? 60 : 48, 2);
                require(count != 0 && stride >= (wide ? 64u : 40u) &&
                    in_range(data, offset, stride * count), "invalid or extended native ELF section table");
                for (std::uint64_t i = 0; i < count; ++i)
                {
                    const auto row = offset + stride * i;
                    const auto kind = read_le(data, row + 4, 4);
                    const auto flags = read_le(data, row + 8, wide ? 8 : 4);
                    if ((flags & 4u) != 0 && kind != 8)
                    {
                        const auto position = read_le(data, row + (wide ? 24 : 16), wide ? 8 : 4);
                        const auto size = read_le(data, row + (wide ? 32 : 20), wide ? 8 : 4);
                        require(in_range(data, position, size), "executable ELF section outside file");
                        add(total, size, data);
                    }
                }
                return t_json{{"executable_bytes", total}, {"virtual_executable_bytes", nullptr}};
            }
            const auto table = coff_table(data);
            for (std::uint64_t i = 0; i < table.count; ++i)
            {
                const auto row = table.offset + 40 * i;
                const auto flags = read_le(data, row + 36, 4);
                if ((flags & 0x20000020u) != 0)
                {
                    const auto size = read_le(data, row + 16, 4);
                    const auto position = read_le(data, row + 20, 4);
                    const auto virt = read_le(data, row + 8, 4);
                    require(size == 0 || (position != 0 && in_range(data, position, size)),
                        "executable COFF section outside file");
                    add(total, size, data);
                    virtual_total += virt != 0 ? virt : size;
                }
            }
            return t_json{{"executable_bytes", total},
                {"virtual_executable_bytes", table.pe ? t_json(virtual_total) : t_json(nullptr)}};
        }

        t_json coff_payload(t_bytes data)
        {
            const auto table = coff_table(data);
            require(!table.pe && (table.bigobj || (table.machine == 0x8664 && table.optional == 0)),
                "expected AMD64 COFF or bigobj object");
            std::uint64_t executable{}, initialized{}, excluded{}, accounted{};
            for (std::uint64_t i = 0; i < table.count; ++i)
            {
                const auto row = table.offset + 40 * i;
                const auto size = read_le(data, row + 16, 4);
                const auto position = read_le(data, row + 20, 4);
                const auto flags = read_le(data, row + 36, 4);
                if ((flags & 0x80u) != 0 || size == 0)
                {
                    continue;
                }
                require(position != 0 && in_range(data, position, size), "COFF section outside object");
                add(accounted, size, data);
                if ((flags & 0x02000a00u) != 0 || (flags & 0xe0000000u) == 0)
                {
                    excluded += size;
                }
                else if ((flags & 0x20000020u) != 0)
                {
                    executable += size;
                }
                else if ((flags & 0x40u) != 0)
                {
                    initialized += size;
                }
                else
                {
                    excluded += size;
                }
            }
            return t_json{{"executable_payload", executable}, {"initialized_payload", initialized},
                {"file_payload", executable + initialized}, {"excluded_section_payload", excluded},
                {"other_object_bytes", data.size() - accounted}};
        }
    }

    t_json binary_accounting(std::span<const std::uint8_t> data, std::string_view mode)
    {
        if (mode == "guest")
        {
            const auto mapping = load_segments(data);
            std::uint64_t bytes{};
            for (const auto& segment : mapping.segments)
            {
                if ((segment.flags & 1u) != 0)
                {
                    // Count per segment, as in the historical reader; shared
                    // file ranges may deliberately be mapped more than once.
                    bytes += segment.filesz;
                }
            }
            return t_json{{"executable_bytes", bytes}};
        }
        if (mode == "native")
        {
            return native_sections(data);
        }
        if (mode == "coff-payload")
        {
            return coff_payload(data);
        }
        throw std::runtime_error("invalid binary accounting mode");
    }

    t_json inspect_binary_accounting(const std::filesystem::path& path, std::string_view mode)
    {
        const auto before = digest_regular_file(path);
        const auto data = read_elf_bytes(path);
        c_sha256 sha;
        sha.update(data);
        require(data.size() == before.size && sha.finish() == before.sha256 &&
            digest_regular_file(path).sha256 == before.sha256, "binary changed during inspection");
        return t_json{{"schema", "ps2-binary-accounting-v1"}, {"mode", mode},
            {"sha256", before.sha256}, {"size", before.size}, {"accounting", binary_accounting(data, mode)},
            {"runtime_launch_allowed", false}};
    }
}
