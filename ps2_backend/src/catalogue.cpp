#include "ps2_backend/catalogue.h"
#include "ps2_backend/options.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace ps2_backend
{
    namespace
    {
        std::string hash_bytes(std::span<const std::uint8_t> data)
        {
            c_sha256 sha;
            sha.update(data);
            return sha.finish();
        }

        std::string classify_group(std::span<const std::uint8_t> data, const s_elf_mapping& mapping,
                                   const s_patch_file& patch, const s_patch_group& group)
        {
            if (group.writes.empty())
            {
                return "empty";
            }
            try
            {
                const auto writes = select_groups(patch, std::span<const std::string>(&group.name, 1));
                std::set<std::string> kinds;
                for (const auto& write : writes)
                {
                    kinds.insert(classify_write(data, mapping, write));
                }
                return kinds.contains("review") ? "review" : kinds.size() > 1 ? "mixed" : *kinds.begin();
            }
            catch (const std::runtime_error&)
            {
                return "review";
            }
        }

        std::vector<std::string> consolidated_video_groups()
        {
            std::vector<std::string> consolidated;
            for (const std::string_view resolution : {"512x448", "640x480"})
            {
                for (const std::string_view aspect : {"4:3", "16:9", "21:9", "32:9"})
                {
                        const auto prefix = "Native progressive " + std::string(resolution) + " - ";
                        consolidated.push_back(prefix + std::string(aspect));
                        if (aspect != "4:3")
                        {
                            consolidated.push_back(prefix + "Widescreen " + std::string(aspect));
                        }
                }
            }
            return consolidated;
        }

        bool control_character(unsigned char ch)
        {
            return ch < 32u || ch == 127u;
        }

        std::string transport_field(std::string_view value)
        {
            constexpr char digits[] = "0123456789abcdef";
            std::string result;
            for (const unsigned char ch : value)
            {
                result.push_back(digits[ch >> 4]);
                result.push_back(digits[ch & 15u]);
            }
            return result;
        }

        std::string json_names(std::span<const std::string> names)
        {
            std::string result = "[";
            for (const auto& name : names)
            {
                if (result.size() > 1)
                {
                    result += ",";
                }
                result += json_string(name);
            }
            return result + "]";
        }
    }

    s_mixed_partition partition_mixed_selection(std::span<const std::uint8_t> data,
        const s_patch_file& patch, std::span<const std::string> executable_groups,
        std::span<const std::string> data_groups)
    {
        std::vector<std::string> names(executable_groups.begin(), executable_groups.end());
        names.insert(names.end(), data_groups.begin(), data_groups.end());
        const auto selected = select_groups(patch, names);
        const auto mapping = load_segments(data);
        s_mixed_partition result{{patch.gametitle, {}, patch.sha256}, {}, {}};
        std::size_t coverage = 0;
        for (const auto& group : patch.groups)
        {
            const bool executable = std::find(executable_groups.begin(), executable_groups.end(),
                group.name) != executable_groups.end();
            if (!executable && std::find(data_groups.begin(), data_groups.end(), group.name) == data_groups.end())
            {
                continue;
            }
            s_patch_group code{group.name, group.metadata, {}};
            bool has_ram = false;
            for (const auto& write : group.writes)
            {
                const auto kind = classify_write(data, mapping, write);
                if (kind == "executable" && executable)
                {
                    code.writes.push_back(write);
                }
                else if (kind == "ram")
                {
                    result.ram.push_back(write);
                    has_ram = true;
                }
                else
                {
                    throw std::runtime_error("unsupported write in selected group");
                }
                ++coverage;
            }
            if (executable)
            {
                if (code.writes.empty())
                {
                    throw std::runtime_error("no executable writes in selected group");
                }
                if (has_ram)
                {
                    result.mixed.push_back(group.name);
                }
                result.executable.groups.push_back(std::move(code));
            }
        }
        if (coverage != selected.size())
        {
            throw std::runtime_error("mixed selection coverage differs");
        }
        return result;
    }

    std::string partition_json(const s_mixed_partition& partition)
    {
        return "{\"executable\":" + patch_json(partition.executable) +
            ",\"ram\":" + patch_writes_json(partition.ram) +
            ",\"mixed\":" + json_names(partition.mixed) + "}";
    }

    std::optional<s_catalogue> inspect_catalogue(const std::filesystem::path& elf,
                                                 const std::filesystem::path& directory)
    {
        const auto identity = game_identity(elf);
        const auto data = read_elf_bytes(elf);
        if (hash_bytes(data) != identity.sha256)
        {
            throw std::runtime_error("ELF changed during catalogue inspection");
        }
        const auto path = discover_pnach(directory, identity.crc);
        if (!path)
        {
            return std::nullopt;
        }
        s_catalogue catalogue{identity, *path, read_pnach(*path), {}};
        const auto mapping = load_segments(data);
        for (const auto& group : catalogue.patch.groups)
        {
            catalogue.kinds.push_back(classify_group(data, mapping, catalogue.patch, group));
        }
        const auto current = game_identity(elf);
        if (current.sha256 != identity.sha256 || current.crc != identity.crc ||
            current.size != identity.size || read_pnach(*path).sha256 != catalogue.patch.sha256 ||
            discover_pnach(directory, identity.crc) != path)
        {
            throw std::runtime_error("catalogue inputs changed");
        }
        return catalogue;
    }

    std::vector<std::string> incompatible_video_groups(std::string_view name)
    {
        const std::vector<std::string> wide{"Widescreen 16:9", "Widescreen 21:9", "Widescreen 32:9"};
        const std::vector<std::string> progressive{"Native progressive 480p",
            "Native progressive 480p - Experimental"};
        const std::string no_interlacing = "No Interlacing";
        const auto consolidated = consolidated_video_groups();
        std::vector<std::string> result;
        const auto append = [&](const std::vector<std::string>& values)
        {
            for (const auto& value : values)
            {
                if (value != name)
                {
                    result.push_back(value);
                }
            }
        };
        if (std::find(consolidated.begin(), consolidated.end(), name) != consolidated.end())
        {
            append(consolidated);
            append(wide);
            append(progressive);
            result.push_back(no_interlacing);
        }
        else if (std::find(wide.begin(), wide.end(), name) != wide.end())
        {
            append(wide);
            append(consolidated);
        }
        else if (name == no_interlacing)
        {
            append(progressive);
            append(consolidated);
        }
        else if (std::find(progressive.begin(), progressive.end(), name) != progressive.end())
        {
            result.push_back(no_interlacing);
            append(progressive);
            append(consolidated);
        }
        return result;
    }

    s_selection_preview preview_selection(const s_catalogue& catalogue, std::span<const std::string> names)
    {
        if (catalogue.kinds.size() != catalogue.patch.groups.size())
        {
            throw std::runtime_error("invalid catalogue classification");
        }
        for (const auto& name : names)
        {
            for (const auto& other : incompatible_video_groups(name))
            {
                if (std::find(names.begin(), names.end(), other) != names.end())
                {
                    throw std::runtime_error("incompatible video patches");
                }
            }
        }
        select_groups(catalogue.patch, names);
        s_selection_preview preview;
        for (std::size_t i = 0; i < catalogue.patch.groups.size(); ++i)
        {
            const auto& group = catalogue.patch.groups[i];
            if (std::find(names.begin(), names.end(), group.name) == names.end())
            {
                continue;
            }
            if (catalogue.kinds[i] != "executable" && catalogue.kinds[i] != "mixed" &&
                catalogue.kinds[i] != "ram")
            {
                throw std::runtime_error("selection contains empty or review group");
            }
            preview.groups.push_back(group.name);
            if (const auto found = group.metadata.find("gsaspectratio"); found != group.metadata.end())
            {
                preview.aspect = found->second;
            }
        }
        return preview;
    }

    std::string catalogue_json(const s_catalogue& catalogue)
    {
        const auto path = catalogue.path.u8string();
        std::string result = "{\"game\":" + json_string(catalogue.identity.key) +
            ",\"identity\":" + identity_json(catalogue.identity) +
            ",\"path\":" + json_string(std::string_view(reinterpret_cast<const char*>(path.data()), path.size())) +
            ",\"key\":" + json_string(catalogue.identity.sha256 + ":" + catalogue.patch.sha256) +
            ",\"patch\":" + patch_json(catalogue.patch) + ",\"groups\":[";
        for (std::size_t i = 0; i < catalogue.patch.groups.size(); ++i)
        {
            const auto& group = catalogue.patch.groups[i];
            if (i != 0)
            {
                result += ",";
            }
            result += "{\"name\":" + json_string(group.name) +
                ",\"metadata\":" + options_json(group.metadata) +
                ",\"write_count\":" + std::to_string(group.writes.size()) +
                ",\"kind\":" + json_string(catalogue.kinds.at(i)) + "}";
        }
        return result + "]}";
    }

    std::string catalogue_transport(const s_catalogue& catalogue)
    {
        if (catalogue.kinds.size() != catalogue.patch.groups.size() || catalogue.patch.groups.size() > 4096u)
        {
            throw std::runtime_error("invalid launcher catalogue size");
        }
        const auto consolidated = consolidated_video_groups();
        std::string result = "MIPS_PATCH_CATALOGUE_V3\n" + catalogue.identity.sha256 +
            ":" + catalogue.patch.sha256 + "\n";
        for (std::size_t i = 0; i < catalogue.patch.groups.size(); ++i)
        {
            const auto& group = catalogue.patch.groups[i];
            const auto& kind = catalogue.kinds.at(i);
            if (group.name.empty() || std::any_of(group.name.begin(), group.name.end(), control_character))
            {
                throw std::runtime_error("unsupported control character or empty patch group name");
            }
            const auto metadata = [&](const char* key)
            {
                const auto found = group.metadata.find(key);
                return found == group.metadata.end() ? std::string{} : found->second;
            };
            auto description = metadata("description");
            for (auto& ch : description)
            {
                if (control_character(static_cast<unsigned char>(ch)))
                {
                    ch = ' ';
                }
            }
            const bool boot = std::any_of(group.writes.begin(), group.writes.end(),
                [](const auto& write) { return write.timing == 0; });
            const bool restart = kind == "mixed" ||
                std::find(consolidated.begin(), consolidated.end(), group.name) != consolidated.end();
            std::string conflicts;
            for (const auto& other : incompatible_video_groups(group.name))
            {
                conflicts += std::to_string(other.size()) + ":" + other;
            }
            result += transport_field(group.name) + "\t" + kind + "\t" +
                std::to_string(group.writes.size()) + "\t" + metadata("gsaspectratio") + "\t" +
                transport_field(description) + "\t" + (boot ? "1" : "0") + "\t" +
                transport_field(conflicts) + "\t" + (restart ? "1" : "0") + "\n";
            if (result.size() > 4u * 1024u * 1024u)
            {
                throw std::runtime_error("launcher catalogue exceeds transport limit");
            }
        }
        return result + "END\n";
    }

    std::string preview_json(const s_selection_preview& preview)
    {
        return "{\"groups\":" + json_names(preview.groups) + ",\"aspect\":" +
            (preview.aspect ? json_string(*preview.aspect) : "null") + ",\"runtime_launch_allowed\":false}";
    }
}
