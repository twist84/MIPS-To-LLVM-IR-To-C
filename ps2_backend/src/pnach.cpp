#include "ps2_backend/pnach.h"
#include "ps2_backend/options.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <set>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

namespace ps2_backend
{
    namespace
    {
        constexpr std::size_t maximum_size = 16u * 1024u * 1024u;

        struct s_scalar
        {
            std::uint32_t code;
            std::size_t length;
        };

        s_scalar decode(std::string_view text)
        {
            const auto lead = static_cast<unsigned char>(text.front());
            if (lead < 128)
            {
                return {lead, 1};
            }
            const std::size_t length = lead >= 0xc2 && lead <= 0xdf ? 2 :
                lead >= 0xe0 && lead <= 0xef ? 3 : lead >= 0xf0 && lead <= 0xf4 ? 4 : 0;
            if (length == 0 || text.size() < length)
            {
                throw std::runtime_error("invalid PNACH UTF-8");
            }
            std::uint32_t code = lead & (0x7fu >> length);
            for (std::size_t i = 1; i < length; ++i)
            {
                const auto ch = static_cast<unsigned char>(text[i]);
                if ((ch & 0xc0u) != 0x80u)
                {
                    throw std::runtime_error("invalid PNACH UTF-8");
                }
                code = (code << 6) | (ch & 0x3fu);
            }
            if ((length == 3 && code < 0x800) || (length == 4 && code < 0x10000) ||
                (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff)
            {
                throw std::runtime_error("invalid PNACH UTF-8");
            }
            return {code, length};
        }

        bool whitespace(std::uint32_t code)
        {
            return (code >= 9 && code <= 13) || (code >= 0x1c && code <= 0x20) ||
                code == 0x85 || code == 0xa0 || code == 0x1680 ||
                (code >= 0x2000 && code <= 0x200a) || code == 0x2028 || code == 0x2029 ||
                code == 0x202f || code == 0x205f || code == 0x3000;
        }

        bool newline(std::uint32_t code)
        {
            return (code >= 10 && code <= 13) || (code >= 0x1c && code <= 0x1e) ||
                code == 0x85 || code == 0x2028 || code == 0x2029;
        }

        std::string_view trim(std::string_view text)
        {
            std::size_t first = text.size(), end = 0;
            for (std::size_t i = 0; i < text.size();)
            {
                const auto scalar = decode(text.substr(i));
                if (!whitespace(scalar.code))
                {
                    first = std::min(first, i);
                    end = i + scalar.length;
                }
                i += scalar.length;
            }
            return end == 0 ? std::string_view{} : text.substr(first, end - first);
        }

        std::string lower(std::string_view text)
        {
            std::string result(text);
            for (char& ch : result)
            {
                if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch + ('a' - 'A'));
                }
            }
            return result;
        }

        bool hex_word(std::string_view text)
        {
            return text.size() == 8 && std::all_of(text.begin(), text.end(), [](char ch)
            {
                return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
                    (ch >= 'A' && ch <= 'F');
            });
        }

        std::uint32_t hex_value(std::string_view text)
        {
            std::uint32_t result{};
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result, 16);
            if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
            {
                throw std::runtime_error("invalid hexadecimal word");
            }
            return result;
        }

        std::vector<std::string_view> split(std::string_view value, char separator)
        {
            std::vector<std::string_view> result;
            for (;;)
            {
                const auto end = value.find(separator);
                result.push_back(trim(value.substr(0, end)));
                if (end == value.npos)
                {
                    break;
                }
                value.remove_prefix(end + 1);
            }
            return result;
        }

        bool unsafe_link(const std::filesystem::path& path)
        {
            const bool symlink = std::filesystem::is_symlink(std::filesystem::symlink_status(path));
#ifdef _WIN32
            const DWORD attributes = GetFileAttributesW(path.c_str());
            return symlink || (attributes != INVALID_FILE_ATTRIBUTES &&
                (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
#else
            return symlink;
#endif
        }

        void parse_line(s_patch_file& patch, std::set<std::string>& names,
                        std::string_view raw, std::size_t number)
        {
            const auto line = trim(raw.substr(0, raw.find("//")));
            if (line.empty())
            {
                return;
            }
            const auto fail = [&](const char* reason)
            {
                throw std::runtime_error("PNACH line " + std::to_string(number) + ": " + reason);
            };
            if (line.front() == '[')
            {
                if (line.back() != ']' || line.size() <= 2)
                {
                    fail("invalid group header");
                }
                const auto name = trim(line.substr(1, line.size() - 2));
                if (name.empty() || !names.emplace(name).second)
                {
                    fail("empty or duplicate group");
                }
                patch.groups.push_back({std::string(name), {}, {}});
                return;
            }
            const auto equals = line.find('=');
            if (equals == line.npos)
            {
                fail("expected nonempty key=value");
            }
            const auto key = lower(trim(line.substr(0, equals)));
            const auto value = trim(line.substr(equals + 1));
            if (value.empty())
            {
                fail("expected nonempty key=value");
            }
            if (key == "gametitle")
            {
                if (!patch.groups.empty() || !patch.gametitle.empty())
                {
                    fail("gametitle must occur once before groups");
                }
                patch.gametitle = value;
                return;
            }
            if (patch.groups.empty())
            {
                fail("directive outside named group");
            }
            auto& group = patch.groups.back();
            if (key == "author" || key == "description" || key == "gsaspectratio")
            {
                if (key == "gsaspectratio" && value != "4:3" && value != "16:9" &&
                    value != "21:9" && value != "32:9")
                {
                    fail("unsupported aspect ratio");
                }
                if (!group.metadata.emplace(key, value).second)
                {
                    fail("duplicate metadata");
                }
                return;
            }
            if (key != "patch")
            {
                fail("unsupported directive");
            }
            const auto parts = split(value, ',');
            if (parts.size() != 5)
            {
                fail("expected five patch fields");
            }
            if ((parts[0] != "0" && parts[0] != "1" && parts[0] != "2") ||
                lower(parts[1]) != "ee")
            {
                fail("unsupported timing or CPU");
            }
            if (!hex_word(parts[2]) || !hex_word(parts[4]))
            {
                fail("expected eight hexadecimal digits");
            }
            const auto code = hex_value(parts[2]);
            const auto data = hex_value(parts[4]);
            const auto kind = lower(parts[3]);
            unsigned width = 0;
            std::uint32_t address = code;
            if (kind == "extended")
            {
                const auto type = code >> 28;
                if (type > 2)
                {
                    fail("unsupported extended write type");
                }
                width = 1u << type;
                address = code & 0x0fffffffu;
            }
            else if (kind == "byte" || kind == "short" || kind == "word")
            {
                width = kind == "byte" ? 1u : kind == "short" ? 2u : 4u;
                if (code >= 0x20000000u && code < 0x22000000u)
                {
                    address -= 0x20000000u;
                }
            }
            else
            {
                fail("unsupported direct write type");
            }
            if (static_cast<std::uint64_t>(address) + width > ee_ram_size ||
                data >= (std::uint64_t{1} << (width * 8)))
            {
                fail("out-of-range EE RAM write or value");
            }
            group.writes.push_back({static_cast<unsigned>(parts[0].front() - '0'),
                                    address, data, number, width});
        }
    }

    s_patch_file parse_pnach(std::string_view bytes)
    {
        if (bytes.size() > maximum_size)
        {
            throw std::runtime_error("PNACH exceeds 16 MiB limit");
        }
        c_sha256 sha;
        sha.update(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
        s_patch_file patch;
        patch.sha256 = sha.finish();
        if (bytes.starts_with("\xef\xbb\xbf"))
        {
            bytes.remove_prefix(3);
        }
        std::set<std::string> names;
        std::size_t number = 1;
        std::size_t start = 0;
        for (std::size_t i = 0; i < bytes.size();)
        {
            const auto scalar = decode(bytes.substr(i));
            if (newline(scalar.code))
            {
                parse_line(patch, names, bytes.substr(start, i - start), number++);
                i += scalar.length;
                if (scalar.code == 13 && i < bytes.size() && bytes[i] == '\n')
                {
                    ++i;
                }
                start = i;
            }
            else
            {
                i += scalar.length;
            }
        }
        if (start < bytes.size())
        {
            parse_line(patch, names, bytes.substr(start), number);
        }
        if (patch.groups.empty())
        {
            throw std::runtime_error("PNACH requires named patch groups");
        }
        return patch;
    }

    s_patch_file read_pnach(const std::filesystem::path& path)
    {
        if (unsafe_link(path) || !std::filesystem::is_regular_file(path))
        {
            throw std::runtime_error("patch must be a regular file");
        }
        const auto size = std::filesystem::file_size(path);
        const auto stamp = std::filesystem::last_write_time(path);
        if (size > maximum_size)
        {
            throw std::runtime_error("PNACH exceeds 16 MiB limit");
        }
        std::ifstream stream(path, std::ios::binary);
        if (!stream)
        {
            throw std::runtime_error("cannot open PNACH");
        }
        std::string bytes(static_cast<std::size_t>(size), '\0');
        stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!stream || stream.peek() != std::char_traits<char>::eof() || stream.bad() ||
            std::filesystem::file_size(path) != size || std::filesystem::last_write_time(path) != stamp)
        {
            throw std::runtime_error("PNACH read failed or input changed");
        }
        return parse_pnach(bytes);
    }

    std::optional<std::filesystem::path> discover_pnach(const std::filesystem::path& directory,
                                                      std::string_view crc)
    {
        if (!hex_word(crc))
        {
            throw std::runtime_error("expected an eight-digit ELF CRC");
        }
        if (!std::filesystem::exists(directory))
        {
            return std::nullopt;
        }
        const auto target = lower(crc) + ".pnach";
        std::optional<std::filesystem::path> result;
        for (const auto& entry : std::filesystem::directory_iterator(directory))
        {
            const auto name = entry.path().filename().u8string();
            if (lower(std::string_view(reinterpret_cast<const char*>(name.data()), name.size())) == target)
            {
                if (result)
                {
                    throw std::runtime_error("ambiguous CRC patch files");
                }
                result = entry.path();
            }
        }
        if (result && (unsafe_link(*result) || !std::filesystem::is_regular_file(*result)))
        {
            throw std::runtime_error("patch must be a regular file");
        }
        return result;
    }

    std::vector<s_patch_write> select_groups(const s_patch_file& patch,
                                            std::span<const std::string> names)
    {
        std::set<std::string> selected(names.begin(), names.end());
        if (selected.size() != names.size())
        {
            throw std::runtime_error("duplicate group selection");
        }
        std::vector<s_patch_write> result;
        std::map<std::uint32_t, std::uint32_t> spans;
        std::optional<std::string> aspect;
        for (const auto& group : patch.groups)
        {
            if (selected.erase(group.name) == 0)
            {
                continue;
            }
            if (group.writes.empty())
            {
                throw std::runtime_error("empty patch group");
            }
            if (const auto found = group.metadata.find("gsaspectratio"); found != group.metadata.end())
            {
                if (aspect && *aspect != found->second)
                {
                    throw std::runtime_error("conflicting aspect-ratio metadata");
                }
                aspect = found->second;
            }
            for (const auto& write : group.writes)
            {
                if ((write.width != 1 && write.width != 2 && write.width != 4) ||
                    static_cast<std::uint64_t>(write.address) + write.width > ee_ram_size ||
                    write.value >= (std::uint64_t{1} << (8 * write.width)) || write.timing > 2)
                {
                    throw std::runtime_error("invalid selected patch write");
                }
                const auto end = write.address + write.width;
                const auto next = spans.lower_bound(write.address);
                if ((next != spans.end() && next->first < end) ||
                    (next != spans.begin() && std::prev(next)->second > write.address))
                {
                    throw std::runtime_error("overlapping selected write");
                }
                spans.emplace_hint(next, write.address, end);
                result.push_back(write);
            }
        }
        if (!selected.empty())
        {
            throw std::runtime_error("unknown patch group");
        }
        return result;
    }

    std::string patch_writes_json(std::span<const s_patch_write> writes)
    {
        std::string result = "[";
        for (const auto& write : writes)
        {
            if (result.size() > 1)
            {
                result += ",";
            }
            result += "{\"timing\":" + std::to_string(write.timing) +
                ",\"address\":" + std::to_string(write.address) +
                ",\"value\":" + std::to_string(write.value) +
                ",\"line\":" + std::to_string(write.line) +
                ",\"width\":" + std::to_string(write.width) + "}";
        }
        return result + "]";
    }

    std::string patch_json(const s_patch_file& patch)
    {
        std::string result = "{\"gametitle\":" + json_string(patch.gametitle) +
            ",\"sha256\":" + json_string(patch.sha256) + ",\"groups\":[";
        bool first = true;
        for (const auto& group : patch.groups)
        {
            if (!first)
            {
                result += ",";
            }
            first = false;
            result += "{\"name\":" + json_string(group.name) +
                ",\"metadata\":" + options_json(group.metadata) +
                ",\"writes\":" + patch_writes_json(group.writes) + "}";
        }
        return result + "]}";
    }
}
