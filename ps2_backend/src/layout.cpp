#include "ps2_backend/layout.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace ps2_backend
{
    namespace
    {
        // Python's upper() followed by replacement of non-ASCII characters.
        // All exceptional non-ASCII mappings that yield ASCII or multiple
        // codepoints are recorded here (Unicode 15.1/Python 3.13).
        std::string_view sanitized_upper(std::uint32_t code)
        {
            constexpr std::pair<std::uint32_t, std::string_view> aliases[]{
                {0xdf, "SS"}, {0x131, "I"}, {0x149, "_N"}, {0x17f, "S"},
                {0x1f0, "J_"}, {0x390, "___"}, {0x3b0, "___"}, {0x587, "__"},
                {0x1e96, "H_"}, {0x1e97, "T_"}, {0x1e98, "W_"}, {0x1e99, "Y_"},
                {0x1e9a, "A_"}, {0x1f50, "__"}, {0x1f52, "___"}, {0x1f54, "___"},
                {0x1f56, "___"}, {0x1fb2, "__"}, {0x1fb3, "__"}, {0x1fb4, "__"},
                {0x1fb6, "__"}, {0x1fb7, "___"}, {0x1fbc, "__"}, {0x1fc2, "__"},
                {0x1fc3, "__"}, {0x1fc4, "__"}, {0x1fc6, "__"}, {0x1fc7, "___"},
                {0x1fcc, "__"}, {0x1fd2, "___"}, {0x1fd3, "___"}, {0x1fd6, "__"},
                {0x1fd7, "___"}, {0x1fe2, "___"}, {0x1fe3, "___"}, {0x1fe4, "__"},
                {0x1fe6, "__"}, {0x1fe7, "___"}, {0x1ff2, "__"}, {0x1ff3, "__"},
                {0x1ff4, "__"}, {0x1ff6, "__"}, {0x1ff7, "___"}, {0x1ffc, "__"},
                {0xfb00, "FF"}, {0xfb01, "FI"}, {0xfb02, "FL"}, {0xfb03, "FFI"},
                {0xfb04, "FFL"}, {0xfb05, "ST"}, {0xfb06, "ST"}
            };
            if ((code >= 0x1f80 && code <= 0x1faf) || (code >= 0xfb13 && code <= 0xfb17))
            {
                return "__";
            }
            for (const auto& [key, value] : aliases)
            {
                if (code == key)
                {
                    return value;
                }
            }
            return "_";
        }

        std::string game_name(const std::filesystem::path& elf)
        {
            const auto name = elf.filename().u8string();
            std::string result;
            for (std::size_t i = 0; i < name.size();)
            {
                const auto lead = static_cast<std::uint32_t>(name[i++]);
                if (lead < 128)
                {
                    const auto upper = lead >= 'a' && lead <= 'z' ? lead - 32 : lead;
                    result.push_back((upper >= 'A' && upper <= 'Z') ||
                        (upper >= '0' && upper <= '9') || upper == '.' || upper == '_' ||
                        upper == '-' ? static_cast<char>(upper) : '_');
                    continue;
                }
                const unsigned count = lead >= 0xc2 && lead <= 0xdf ? 1u :
                    lead >= 0xe0 && lead <= 0xef ? 2u : lead >= 0xf0 && lead <= 0xf4 ? 3u : 0u;
                if (count == 0 || count > name.size() - i)
                {
                    throw std::runtime_error("ELF filename is not valid UTF-8");
                }
                std::uint32_t code = lead & (0x7fu >> (count + 1));
                for (unsigned n = 0; n < count; ++n)
                {
                    const auto ch = static_cast<std::uint32_t>(name[i++]);
                    if ((ch & 0xc0u) != 0x80u)
                    {
                        throw std::runtime_error("ELF filename is not valid UTF-8");
                    }
                    code = (code << 6) | (ch & 0x3fu);
                }
                if ((count == 2 && code < 0x800) || (count == 3 && code < 0x10000) ||
                    (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff)
                {
                    throw std::runtime_error("ELF filename is not valid UTF-8");
                }
                result += sanitized_upper(code);
            }
            const auto first = result.find_first_not_of('.');
            result = first == result.npos ? "" : result.substr(first, 120);
            const auto last = result.find_last_not_of('.');
            result.resize(last == result.npos ? 0 : last + 1);
            if (result.empty())
            {
                result = "ELF";
            }
            const auto stem = std::string_view(result).substr(0, result.find('.'));
            if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
                (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
                 stem.back() >= '1' && stem.back() <= '9'))
            {
                result.insert(result.begin(), '_');
            }
            return result;
        }

        std::string crc_hex(std::uint32_t crc)
        {
            constexpr char digits[] = "0123456789ABCDEF";
            std::string result;
            for (int shift = 28; shift >= 0; shift -= 4)
            {
                result.push_back(digits[(crc >> shift) & 15u]);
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

        // The legacy writer emits a flat object of two ASCII strings and an
        // unsigned integer. Accept arbitrary field order/JSON whitespace,
        // but reject duplicate/unknown fields and noncanonical encodings.
        bool matching_marker(std::string_view input, const s_elf_identity& identity)
        {
            const auto skip = [&]()
            {
                const auto first = input.find_first_not_of(" \t\r\n");
                input.remove_prefix(first == input.npos ? input.size() : first);
            };
            const auto take = [&](char ch)
            {
                skip();
                if (input.empty() || input.front() != ch)
                {
                    return false;
                }
                input.remove_prefix(1);
                return true;
            };
            const auto string = [&]() -> std::string_view
            {
                if (!take('"'))
                {
                    return {};
                }
                const auto end = input.find('"');
                if (end == input.npos)
                {
                    return {};
                }
                const auto value = input.substr(0, end);
                input.remove_prefix(end + 1);
                return value;
            };
            if (!take('{'))
            {
                return false;
            }
            unsigned seen = 0;
            for (unsigned i = 0; i < 3; ++i)
            {
                if (i != 0 && !take(','))
                {
                    return false;
                }
                const auto key = string();
                if (!take(':'))
                {
                    return false;
                }
                unsigned bit = 0;
                if (key == "crc" && string() == identity.crc)
                {
                    bit = 1;
                }
                else if (key == "sha256" && string() == identity.sha256)
                {
                    bit = 2;
                }
                else if (key == "size")
                {
                    skip();
                    std::uint64_t size{};
                    const auto end = input.find_first_not_of("0123456789");
                    const auto digits = input.substr(0, end);
                    if (digits.empty() || (digits.size() > 1 && digits.front() == '0'))
                    {
                        return false;
                    }
                    const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), size);
                    if (parsed.ec == std::errc{} && parsed.ptr == digits.data() + digits.size() &&
                        size == identity.size)
                    {
                        bit = 4;
                        input.remove_prefix(digits.size());
                    }
                }
                if (bit == 0 || (seen & bit) != 0)
                {
                    return false;
                }
                seen |= bit;
            }
            if (!take('}'))
            {
                return false;
            }
            skip();
            return seen == 7 && input.empty();
        }

        void inspect_marker(const std::filesystem::path& directory, const s_elf_identity& identity)
        {
            const auto marker = directory / "elf-identity.json";
            if (unsafe_link(directory) || unsafe_link(marker))
            {
                throw std::runtime_error("ELF identity directory or marker is a symlink/reparse point");
            }
            if (!std::filesystem::exists(marker))
            {
                return;
            }
            if (!std::filesystem::is_regular_file(marker) || std::filesystem::file_size(marker) > 4096)
            {
                throw std::runtime_error("invalid ELF identity marker");
            }
            std::ifstream stream(marker, std::ios::binary);
            std::array<char, 4097> buffer{};
            stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            if (stream.bad() || !stream.eof() || !matching_marker(
                std::string_view(buffer.data(), static_cast<std::size_t>(stream.gcount())), identity))
            {
                throw std::runtime_error("ELF checksum/name collision or invalid identity marker");
            }
        }
    }

    s_elf_identity game_identity(const std::filesystem::path& elf)
    {
        if (!std::filesystem::is_regular_file(elf))
        {
            throw std::runtime_error("ELF input is not a regular file");
        }
        const auto size = std::filesystem::file_size(elf);
        const auto stamp = std::filesystem::last_write_time(elf);
        std::ifstream stream(elf, std::ios::binary);
        if (!stream)
        {
            throw std::runtime_error("cannot open ELF");
        }
        c_sha256 sha;
        std::array<std::uint8_t, 65536> buffer{};
        std::uint32_t crc = 0;
        std::uint64_t total = 0;
        for (;;)
        {
            stream.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const auto count = static_cast<std::size_t>(stream.gcount());
            if (stream.bad() || (stream.fail() && !stream.eof()) || count > size - total)
            {
                throw std::runtime_error("ELF read failed or input changed");
            }
            sha.update(std::span<const std::uint8_t>(buffer.data(), count));
            // Full reads are multiples of four; ignore only the final partial word.
            for (std::size_t i = 0; i + 4 <= count; i += 4)
            {
                crc ^= static_cast<std::uint32_t>(buffer[i]) |
                    (static_cast<std::uint32_t>(buffer[i + 1]) << 8) |
                    (static_cast<std::uint32_t>(buffer[i + 2]) << 16) |
                    (static_cast<std::uint32_t>(buffer[i + 3]) << 24);
            }
            total += count;
            if (stream.eof())
            {
                break;
            }
        }
        if (total != size || std::filesystem::file_size(elf) != size ||
            std::filesystem::last_write_time(elf) != stamp)
        {
            throw std::runtime_error("ELF input changed during identity calculation");
        }
        const auto hex = crc_hex(crc);
        return {game_name(elf) + "_" + hex, hex, sha.finish(), total};
    }

    std::string identity_json(const s_elf_identity& identity)
    {
        return "{\n  \"crc\": \"" + identity.crc + "\",\n  \"sha256\": \"" +
            identity.sha256 + "\",\n  \"size\": " + std::to_string(identity.size) + "\n}\n";
    }

    s_game_layout inspect_game_layout(const std::filesystem::path& workspace,
                                     const std::filesystem::path& elf)
    {
        const auto root = std::filesystem::weakly_canonical(workspace);
        auto identity = game_identity(elf);
        const auto generated = root / "generated" / identity.key;
        const auto runtime = root / "runtime" / identity.key;
        inspect_marker(generated, identity);
        inspect_marker(runtime, identity);
        return {std::move(identity), generated, runtime, generated / "ee",
                runtime / "recovery" / "ee-known-manifests"};
    }
}
