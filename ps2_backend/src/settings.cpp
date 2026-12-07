#include "ps2_backend/settings.h"
#include "ps2_backend/direct.h"
#include "ps2_backend/catalogue.h"
#include "ps2_backend/disc.h"

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <iterator>
#include <utility>

namespace ps2_backend
{
    namespace
    {
        t_json lookup(const t_json& saved, const char* key)
        {
            if (saved.is_object())
            {
                const auto found = saved.find(key);
                if (found != saved.end())
                {
                    return *found;
                }
            }
            return nullptr;
        }

        bool safe_text(const std::string& value)
        {
            return value.size() <= 8192 && std::none_of(value.begin(), value.end(),
                [](unsigned char ch) { return ch < 32 || ch == 127; });
        }

        bool true_value(const t_json& value)
        {
            return value.is_boolean() && json_boolean(value);
        }

        std::filesystem::path saved_path(const t_options& values, const char* key,
                                         const char* fallback)
        {
            const auto found = values.find(key);
            const std::string value = found == values.end() ? fallback : found->second;
            return std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(value.data()), value.size()));
        }

        void migrate_patch_selection(const t_json& saved, t_options& values,
                                     const std::filesystem::path& workspace)
        {
            const auto selections = lookup(saved, "patch_preview_selections");
            try
            {
                const auto elf = resolve_boot_elf(workspace / saved_path(values, "disc", "PS2_GAME"));
                const auto catalogue = inspect_catalogue(elf,
                    workspace / saved_path(values, "patch", "runtime/patches"));
                if (catalogue && selections.is_object())
                {
                    const auto key = catalogue->identity.sha256 + ":" + catalogue->patch.sha256;
                    const auto found = selections.find(key);
                    if (found != selections.end() && found->is_array())
                    {
                        std::vector<std::string> names;
                        for (const auto& name : *found)
                        {
                            if (!name.is_string() || json_text(name).empty() ||
                                !safe_text(json_text(name)) ||
                                std::find(names.begin(), names.end(), json_text(name)) != names.end())
                            {
                                return;
                            }
                            names.push_back(json_text(name));
                        }
                        if (!names.empty())
                        {
                            const auto preview = preview_selection(*catalogue, names);
                            std::string packed;
                            for (const auto& name : preview.groups)
                            {
                                packed += std::to_string(name.size()) + ":" + name;
                                if (!safe_text(packed))
                                {
                                    throw std::runtime_error("selection exceeds settings limit");
                                }
                            }
                            values.emplace("patch_key", key);
                            values.emplace("patch_groups", packed);
                        }
                    }
                }
            }
            catch (const std::exception&)
            {
                values["migration_note"] = "Previous patch selection could not be verified.";
            }
        }
    }

    t_options migrate_legacy_settings(const t_json& saved,
                                      const std::filesystem::path& workspace)
    {
        auto values = migrate_legacy_runtime_settings(saved);
        constexpr std::pair<const char*, const char*> paths[] = {
            {"disc", "disc"}, {"patch", "patch_directory"}, {"runner", "executable"},
            {"bridge", "hybrid_bridge"}, {"card", "card"}};
        for (const auto& [key, old] : paths)
        {
            const auto raw = lookup(saved, old);
            if (raw.is_string() && safe_text(json_text(raw)))
            {
                values.emplace(key, json_text(raw));
            }
        }
        const auto aspect = lookup(saved, "display_aspect");
        if (aspect.is_string() && safe_text(json_text(aspect)))
        {
            values["aspect"] = aspect == "4:3 (PS2)" ? "4:3" :
                aspect == "Native pixels" ? "native" : json_text(aspect);
        }
        const auto scale = lookup(saved, "resolution_scale");
        if (scale == "1x" || scale == "2x" || scale == "3x" || scale == "4x")
        {
            values["scale"] = json_text(scale).substr(0, 1);
        }
        values["upscale"] = lookup(saved, "texture_upscale") == "2x (Scale2x)" ? "1" : "0";
        constexpr const char* deinterlace[] = {"Automatic", "Off", "Weave (TFF)", "Weave (BFF)",
            "Bob (TFF)", "Bob (BFF)", "Blend (TFF)", "Blend (BFF)", "Adaptive (TFF)", "Adaptive (BFF)"};
        const auto mode = lookup(saved, "deinterlace");
        for (std::size_t i = 0; i < std::size(deinterlace); ++i)
        {
            if (mode == deinterlace[i])
            {
                values["deinterlace"] = std::to_string(i);
            }
        }
        const auto speed = lookup(saved, "speed");
        if (speed == "Unlimited")
        {
            values["speed"] = "0";
        }
        else if (speed == "50%" || speed == "100%" || speed == "150%" || speed == "200%")
        {
            const auto& text = json_text(speed);
            values["speed"] = text.substr(0, text.size() - 1);
        }
        const auto budget = lookup(saved, "hybrid_discovery");
        if (budget.is_string())
        {
            const auto& text = json_text(budget);
            const auto first = text.find_first_not_of('0');
            const auto digits = first == text.npos ? std::string_view("0") :
                std::string_view(text).substr(first);
            unsigned number{};
            const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), number);
            if (!text.empty() && safe_text(text) && parsed.ec == std::errc{} &&
                parsed.ptr == digits.data() + digits.size() && number <= 128)
            {
                values["discovery"] = text;
            }
        }
        for (const auto& [key, old] : {std::pair{"idle_skip", "hybrid_idle"},
                                      std::pair{"embed", "embed_game_window"}})
        {
            const auto found = saved.find(old);
            values[key] = found == saved.end() || true_value(*found) ? "1" : "0";
        }
        constexpr std::pair<const char*, const char*> patch_modes[] = {
            {"Authenticated", "authenticated"}, {"Optimized (retained)", "optimized"},
            {"Hybrid JIT", "hybrid-jit"}, {"Sparse AOT", "sparse-aot"}};
        for (const auto& [old, key] : patch_modes)
        {
            if (lookup(saved, "patch_launch_mode") == old)
            {
                values["patch_mode"] = key;
                values["prepare_missing"] = true_value(lookup(saved, "patch_prepare_missing")) ? "1" : "0";
                migrate_patch_selection(saved, values, workspace);
                break;
            }
        }
        migrate_direct_settings(saved, values, workspace);
        return values;
    }

    std::string settings_transport(const t_options& values)
    {
        constexpr char hex[] = "0123456789abcdef";
        std::string result = "MIPS_LAUNCHER_SETTINGS_V1\n";
        for (const auto& [key, value] : values)
        {
            if (!safe_text(value))
            {
                throw std::runtime_error("invalid migrated settings field");
            }
            result += key + '\t';
            for (unsigned char ch : value)
            {
                result.push_back(hex[ch >> 4]);
                result.push_back(hex[ch & 15]);
            }
            result.push_back('\n');
        }
        return result + "END\n";
    }
}
