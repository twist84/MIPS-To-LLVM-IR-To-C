#include "ps2_backend/iop_capture.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace ps2_backend
{
    namespace
    {
        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        std::string utf8(const std::filesystem::path& path)
        {
            const auto value = path.u8string();
            return std::string(value.begin(), value.end());
        }

        std::string lower(std::string value)
        {
            for (auto& ch : value)
            {
                if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch - 'A' + 'a');
                }
            }
            return value;
        }

        std::string safe_name(std::string_view raw)
        {
            std::string name;
            for (const unsigned char ch : raw)
            {
                // JSON has already validated UTF-8. Substitute one
                // underscore per non-ASCII codepoint, not per byte.
                if ((ch & 0xc0u) == 0x80u)
                {
                    continue;
                }
                const bool valid = (ch >= 'A' && ch <= 'Z') ||
                    (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
                name.push_back(valid ? static_cast<char>(ch) : '_');
            }
            if (name.empty())
            {
                name = "module";
            }
            const auto folded = lower(name);
            if (folded == "con" || folded == "prn" || folded == "aux" || folded == "nul" ||
                (folded.size() == 4 && (folded.starts_with("com") || folded.starts_with("lpt")) &&
                    folded.back() >= '1' && folded.back() <= '9'))
            {
                name.insert(name.begin(), '_');
            }
            require(name.size() <= 128, "IOP capture name exceeds portable bound");
            return name;
        }

        std::uint32_t word(std::span<const std::uint8_t> bytes, std::size_t pos)
        {
            return static_cast<std::uint32_t>(bytes[pos]) |
                (static_cast<std::uint32_t>(bytes[pos + 1]) << 8) |
                (static_cast<std::uint32_t>(bytes[pos + 2]) << 16) |
                (static_cast<std::uint32_t>(bytes[pos + 3]) << 24);
        }

        std::string recover_export(std::span<const std::uint8_t> bytes, const t_json& metadata)
        {
            const auto found = metadata.find("exports");
            if (found == metadata.end() || !found->is_array())
            {
                return {};
            }
            std::set<std::uint32_t> known;
            for (const auto& entry : *found)
            {
                if (!entry.is_number_unsigned() || json_unsigned(entry) == 0 ||
                    json_unsigned(entry) > std::numeric_limits<std::uint32_t>::max())
                {
                    return {};
                }
                known.insert(static_cast<std::uint32_t>(json_unsigned(entry)));
            }
            if (known.empty())
            {
                return {};
            }
            for (std::size_t offset = 0; offset + 24 <= bytes.size(); offset += 4)
            {
                if (word(bytes, offset) != 0x41c00000u)
                {
                    continue;
                }
                std::string name;
                bool valid = true;
                for (std::size_t pos = offset + 12; pos < offset + 20 && bytes[pos] != 0; ++pos)
                {
                    if (bytes[pos] < 0x21 || bytes[pos] > 0x7e)
                    {
                        valid = false;
                        break;
                    }
                    name.push_back(static_cast<char>(bytes[pos]));
                }
                if (!valid || name.empty())
                {
                    continue;
                }
                bool has_entry = false;
                for (std::size_t ordinal = 0; ordinal < 1024; ++ordinal)
                {
                    const auto pos = offset + 20 + ordinal * 4;
                    if (pos + 4 > bytes.size())
                    {
                        break;
                    }
                    const auto entry = word(bytes, pos);
                    if (entry == 0)
                    {
                        if (pos + 8 <= bytes.size() && known.contains(word(bytes, pos + 4)))
                        {
                            continue; // Existing loader's single-hole rule.
                        }
                        if (has_entry)
                        {
                            return name;
                        }
                        break;
                    }
                    if ((entry & 3u) != 0 || !known.contains(entry))
                    {
                        break;
                    }
                    has_entry = true;
                }
            }
            return {};
        }

        std::string optional_text(const t_json& meta, const char* key)
        {
            const auto value = meta.find(key);
            return value != meta.end() && value->is_string() ? json_text(*value) : std::string{};
        }

        std::string hex32(std::uint32_t value)
        {
            constexpr char digits[] = "0123456789abcdef";
            std::string result(8, '0');
            for (std::size_t i = 0; i < 8; ++i)
            {
                result[7 - i] = digits[value & 15u];
                value >>= 4;
            }
            return result;
        }
    }

    t_json inspect_iop_captures(const std::filesystem::path& capture)
    {
        const auto root = std::filesystem::absolute(capture).lexically_normal();
        require(std::filesystem::is_directory(root) && std::filesystem::canonical(root) == root,
            "IOP capture directory must be ordinary");
        std::vector<std::filesystem::path> paths;
        for (const auto& item : std::filesystem::directory_iterator(root))
        {
            if (item.path().extension() == ".json")
            {
                require(paths.size() < 1024, "too many IOP capture records");
                paths.push_back(item.path());
            }
        }
        require(!paths.empty(), "no captured IOP modules");
        std::sort(paths.begin(), paths.end(), [](const auto& left, const auto& right)
        {
            return utf8(left.filename()) < utf8(right.filename());
        });
        t_json rows = t_json::array();
        std::map<std::string, unsigned> counts;
        std::uint64_t total_bytes = 0;
        for (const auto& path : paths)
        {
            const auto metadata_digest = digest_regular_file(path);
            require(metadata_digest.size <= 1024u * 1024u, "IOP capture metadata exceeds bound");
            auto metadata = read_manifest(path);
            auto binary = path;
            binary.replace_extension(".bin");
            const auto binary_digest = digest_regular_file(binary);
            require(binary_digest.size > 0 && binary_digest.size <= 2u * 1024u * 1024u &&
                (binary_digest.size & 3u) == 0 && total_bytes + binary_digest.size <= 256u * 1024u * 1024u,
                "IOP capture text is empty, unaligned or exceeds bound");
            total_bytes += binary_digest.size;
            const auto bytes = read_elf_bytes(binary);
            c_sha256 sha;
            sha.update(bytes);
            require(sha.finish() == binary_digest.sha256 && bytes.size() == binary_digest.size &&
                digest_regular_file(path).sha256 == metadata_digest.sha256 &&
                digest_regular_file(binary).sha256 == binary_digest.sha256, "IOP capture changed");
            const auto base = json_unsigned(metadata.at("base"));
            require(base <= std::numeric_limits<std::uint32_t>::max() && (base & 3u) == 0 &&
                base + bytes.size() <= (std::uint64_t{1} << 32) &&
                json_unsigned(metadata.at("text_size")) == bytes.size(), "invalid IOP capture range");
            const auto digest = lower(json_text(metadata.at("hash")));
            std::uint64_t expected{};
            const auto parsed = std::from_chars(digest.data(), digest.data() + digest.size(), expected, 16);
            require(!digest.empty() && digest.size() <= 16 && parsed.ec == std::errc{} &&
                parsed.ptr == digest.data() + digest.size(), "invalid IOP capture hash");
            std::uint64_t actual = 14695981039346656037ull;
            for (const auto byte : bytes)
            {
                actual ^= byte;
                actual *= 1099511628211ull;
            }
            require(actual == expected, "IOP capture hash mismatch");

            const auto& original_name = json_text(metadata.at("name"));
            auto name = optional_text(metadata, "source_name");
            if (name.empty())
            {
                if (original_name == "CRI_ADX_Driver")
                {
                    name = "CRI_ADXI";
                }
                else if (original_name == "ARIKA_IOP_Control_Driver")
                {
                    name = "ARKD_DVD";
                }
                else
                {
                    name = optional_text(metadata, "export_library");
                    if (name.empty())
                    {
                        name = recover_export(bytes, metadata);
                    }
                    if (name.empty())
                    {
                        name = original_name;
                    }
                }
            }
            name = safe_name(name);
            ++counts[lower(name)];
            metadata["name"] = name;
            rows.push_back(t_json{{"metadata_path", utf8(path)}, {"binary_path", utf8(binary)},
                {"metadata_sha256", metadata_digest.sha256}, {"binary_sha256", binary_digest.sha256},
                {"text_size", binary_digest.size}, {"name", name}, {"base", base},
                {"hash", digest}, {"staged_metadata", metadata}});
        }
        std::set<std::string> used;
        for (auto& row : rows)
        {
            const auto& name = json_text(row.at("name"));
            auto stem = name;
            if (counts.at(lower(name)) > 1)
            {
                stem += '@' + hex32(static_cast<std::uint32_t>(json_unsigned(row.at("base"))));
                if (counts.contains(lower(stem)) || used.contains(lower(stem)))
                {
                    stem += '-' + json_text(row.at("hash"));
                }
                const auto candidate = stem;
                for (unsigned serial = 2; counts.contains(lower(stem)) || used.contains(lower(stem)); ++serial)
                {
                    stem = candidate + '-' + std::to_string(serial);
                }
            }
            require(used.insert(lower(stem)).second, "duplicate IOP staged module name");
            row["stem"] = stem;
        }
        return t_json{{"schema", "ps2-native-iop-capture-plan-v1"}, {"capture", utf8(root)},
            {"modules", rows}, {"text_bytes", total_bytes}, {"runtime_launch_allowed", false}};
    }
}
