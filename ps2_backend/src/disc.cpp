#include "ps2_backend/disc.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace ps2_backend
{
    namespace
    {
        std::string ascii_lower(std::string_view input)
        {
            std::string result(input);
            for (char& ch : result)
            {
                if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch + ('a' - 'A'));
                }
            }
            return result;
        }

        // Guest components are ASCII. Only these non-ASCII Unicode characters
        // casefold entirely to ASCII under Python's casefold semantics.
        // Match them as well, so an alias cannot hide an ambiguous file.
        std::optional<std::string> fold_component(const std::filesystem::path& component)
        {
            const auto utf8 = component.u8string();
            constexpr std::array<std::pair<std::u8string_view, std::string_view>, 11> aliases{{
                {u8"\u00df", "ss"}, {u8"\u017f", "s"}, {u8"\u1e9e", "ss"},
                {u8"\u212a", "k"}, {u8"\ufb00", "ff"}, {u8"\ufb01", "fi"},
                {u8"\ufb02", "fl"}, {u8"\ufb03", "ffi"}, {u8"\ufb04", "ffl"},
                {u8"\ufb05", "st"}, {u8"\ufb06", "st"}
            }};
            std::string result;
            std::u8string_view remaining(utf8);
            for (; !remaining.empty();)
            {
                if (remaining.front() < 128)
                {
                    result.push_back(static_cast<char>(remaining.front()));
                    remaining.remove_prefix(1);
                    continue;
                }
                const auto alias = std::find_if(aliases.begin(), aliases.end(),
                    [&](const auto& item) { return remaining.starts_with(item.first); });
                if (alias == aliases.end())
                {
                    return std::nullopt;
                }
                result += alias->second;
                remaining.remove_prefix(alias->first.size());
            }
            return ascii_lower(result);
        }

        bool unsafe_link(const std::filesystem::path& path)
        {
            const bool symlink = std::filesystem::is_symlink(std::filesystem::symlink_status(path));
#ifdef _WIN32
            // Junctions and other reparse points are not trusted disc entries.
            const DWORD attributes = GetFileAttributesW(path.c_str());
            return symlink || (attributes != INVALID_FILE_ATTRIBUTES &&
                (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
#else
            return symlink;
#endif
        }

        std::optional<std::filesystem::path> find_component(const std::filesystem::path& directory,
                                               const std::vector<std::string>& names)
        {
            std::vector<std::string> accepted;
            for (const auto& name : names)
            {
                accepted.push_back(ascii_lower(name));
            }
            std::optional<std::filesystem::path> match;
            for (const auto& entry : std::filesystem::directory_iterator(directory))
            {
                const auto folded = fold_component(entry.path().filename());
                if (!folded || std::find(accepted.begin(), accepted.end(), *folded) == accepted.end())
                {
                    continue;
                }
                if (match)
                {
                    throw std::runtime_error("ambiguous case-insensitive disc path");
                }
                match = entry.path();
            }
            if (match && unsafe_link(*match))
            {
                throw std::runtime_error("symlinks and reparse points are not allowed in disc paths");
            }
            return match;
        }

        std::filesystem::path select_component(const std::filesystem::path& directory,
                                               const std::vector<std::string>& names)
        {
            const auto match = find_component(directory, names);
            if (!match)
            {
                throw std::runtime_error("BOOT2 file not found in extracted disc");
            }
            return *match;
        }

        std::string_view trim(std::string_view value)
        {
            constexpr std::string_view whitespace = " \t\n\r\v\f\x1c\x1d\x1e\x1f";
            const auto first = value.find_first_not_of(whitespace);
            if (first == value.npos)
            {
                return {};
            }
            const auto last = value.find_last_not_of(whitespace);
            return value.substr(first, last - first + 1);
        }

        std::string read_boot_entry(const std::filesystem::path& cnf)
        {
            if (!std::filesystem::is_regular_file(cnf))
            {
                throw std::runtime_error("SYSTEM.CNF is not a regular file");
            }
            std::ifstream stream(cnf, std::ios::binary);
            if (!stream)
            {
                throw std::runtime_error("cannot open SYSTEM.CNF");
            }
            constexpr std::size_t limit = 1024u * 1024u;
            std::string content;
            for (char ch{}; stream.get(ch);)
            {
                if (static_cast<unsigned char>(ch) > 127)
                {
                    throw std::runtime_error("SYSTEM.CNF must be ASCII");
                }
                if (content.size() == limit)
                {
                    throw std::runtime_error("SYSTEM.CNF exceeds the 1 MiB limit");
                }
                content.push_back(ch);
            }
            if (!stream.eof() || stream.bad())
            {
                throw std::runtime_error("cannot read SYSTEM.CNF");
            }

            std::optional<std::string> boot;
            std::string_view remaining(content);
            for (; !remaining.empty();)
            {
                const auto end = remaining.find_first_of("\r\n\v\f\x1c\x1d\x1e");
                const auto line = remaining.substr(0, end);
                const auto equals = line.find('=');
                if (equals != line.npos && ascii_lower(trim(line.substr(0, equals))) == "boot2")
                {
                    if (boot)
                    {
                        throw std::runtime_error("SYSTEM.CNF must define exactly one nonempty BOOT2 entry");
                    }
                    boot = trim(line.substr(equals + 1));
                }
                remaining.remove_prefix(end == remaining.npos ? remaining.size() : end + 1);
            }
            if (!boot || boot->empty())
            {
                throw std::runtime_error("SYSTEM.CNF must define exactly one nonempty BOOT2 entry");
            }
            return *boot;
        }

        std::vector<std::string> guest_components(std::string entry)
        {
            if (entry.size() > 2 && entry.front() == '"' && entry.back() == '"')
            {
                entry = entry.substr(1, entry.size() - 2);
            }
            constexpr std::string_view device = "cdrom0:";
            if (ascii_lower(entry.substr(0, device.size())) != device)
            {
                throw std::runtime_error("SYSTEM.CNF BOOT2 must be a cdrom0: file path");
            }
            std::replace(entry.begin(), entry.end(), '\\', '/');
            const auto start = entry.find_first_not_of('/', device.size());
            if (start == std::string::npos)
            {
                throw std::runtime_error("SYSTEM.CNF BOOT2 contains an unsafe or invalid path");
            }
            std::string_view path(entry);
            path.remove_prefix(start);
            std::vector<std::string> parts;
            for (;;)
            {
                const auto end = path.find('/');
                const auto part = path.substr(0, end);
                if (parts.size() >= 16 || part.empty() || part == "." || part == ".." ||
                    part.size() > 128 || part.find_first_of(":*?\"<>|") != part.npos ||
                    std::any_of(part.begin(), part.end(), [](unsigned char ch)
                        { return ch < 0x21 || ch > 0x7e; }))
                {
                    throw std::runtime_error("SYSTEM.CNF BOOT2 contains an unsafe or invalid path");
                }
                parts.emplace_back(part);
                if (end == path.npos)
                {
                    break;
                }
                path.remove_prefix(end + 1);
            }
            return parts;
        }

        std::vector<std::string> last_names(const std::string& name)
        {
            std::vector<std::string> names{name};
            const auto semicolon = name.rfind(';');
            if (semicolon != name.npos)
            {
                const auto version = std::string_view(name).substr(semicolon + 1);
                if (semicolon == 0 || version.empty() ||
                    !std::all_of(version.begin(), version.end(), [](char ch)
                        { return ch >= '0' && ch <= '9'; }))
                {
                    throw std::runtime_error("SYSTEM.CNF BOOT2 contains an invalid ISO version");
                }
                names.push_back(name.substr(0, semicolon));
            }
            return names;
        }
    }

    std::optional<std::vector<std::string>> parse_disc_irx(std::string_view guest)
    {
        std::string path(guest);
        std::replace(path.begin(), path.end(), '\\', '/');
        if (!ascii_lower(path).starts_with("cdrom0:"))
        {
            return std::nullopt;
        }
        const auto start = path.find_first_not_of('/', 7);
        if (start == path.npos)
        {
            return std::nullopt;
        }
        std::string_view remaining(path);
        remaining.remove_prefix(start);
        std::vector<std::string> parts;
        for (;;)
        {
            const auto end = remaining.find('/');
            const auto part = remaining.substr(0, end);
            if (parts.size() == 16 || part.empty() || part == "." || part == ".." ||
                part.size() > 128 || part.find(':') != part.npos ||
                std::any_of(part.begin(), part.end(), [](unsigned char ch)
                    { return ch < 32 || ch > 126; }))
            {
                return std::nullopt;
            }
            parts.emplace_back(part);
            if (end == remaining.npos)
            {
                break;
            }
            remaining.remove_prefix(end + 1);
        }
        const auto leaf = ascii_lower(parts.back());
        const auto version = leaf.rfind(';');
        const auto name = leaf.substr(0, version);
        if (name.size() <= 4 || !name.ends_with(".irx") ||
            (version != leaf.npos && (version + 1 == leaf.size() ||
                !std::all_of(leaf.begin() + static_cast<std::ptrdiff_t>(version + 1),
                    leaf.end(), [](char ch) { return ch >= '0' && ch <= '9'; }))))
        {
            return std::nullopt;
        }
        return parts;
    }

    std::optional<std::filesystem::path> resolve_disc_irx(
        const std::filesystem::path& disc_root, std::string_view guest)
    {
        const auto parts = parse_disc_irx(guest);
        if (!parts)
        {
            return std::nullopt;
        }
        if (unsafe_link(disc_root) || !std::filesystem::is_directory(disc_root))
        {
            throw std::runtime_error("disc root is not a regular directory");
        }
        auto current = std::filesystem::canonical(disc_root);
        for (std::size_t i = 0; i < parts->size(); ++i)
        {
            if (!std::filesystem::is_directory(current))
            {
                return std::nullopt;
            }
            const auto match = find_component(current,
                i + 1 == parts->size() ? last_names(parts->back()) :
                std::vector<std::string>{parts->at(i)});
            if (!match)
            {
                return std::nullopt;
            }
            current = *match;
        }
        if (!std::filesystem::is_regular_file(current))
        {
            return std::nullopt;
        }
        return current;
    }

    std::filesystem::path resolve_boot_elf(const std::filesystem::path& disc_root)
    {
        if (unsafe_link(disc_root) || !std::filesystem::is_directory(disc_root))
        {
            throw std::runtime_error("PS2_GAME is not a regular directory");
        }
        auto current = std::filesystem::canonical(disc_root);
        const auto cnf = select_component(current, {"SYSTEM.CNF"});
        const auto parts = guest_components(read_boot_entry(cnf));
        const auto names = last_names(parts.back());
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            const bool last = i + 1 == parts.size();
            current = select_component(current, last ? names : std::vector<std::string>{parts[i]});
            if (!last && !std::filesystem::is_directory(current))
            {
                throw std::runtime_error("BOOT2 intermediate path is not a directory");
            }
        }
        if (!std::filesystem::is_regular_file(current))
        {
            throw std::runtime_error("BOOT2 target is not a file");
        }
        return std::filesystem::canonical(current);
    }
}
