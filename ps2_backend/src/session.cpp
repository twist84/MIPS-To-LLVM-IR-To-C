#include "ps2_backend/session.h"
#include "ps2_backend/disc.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

namespace ps2_backend
{
    namespace
    {
        std::string utf8_path(const std::filesystem::path& path)
        {
            const auto value = path.u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }

        std::filesystem::path from_utf8(std::string_view raw)
        {
            std::u8string value;
            value.reserve(raw.size());
            for (unsigned char ch : raw)
            {
                value.push_back(static_cast<char8_t>(ch));
            }
            return std::filesystem::path(value);
        }

        std::string_view trim(std::string_view value)
        {
            const auto first = value.find_first_not_of(" \t\r\n\v\f");
            return first == value.npos ? std::string_view{} :
                value.substr(first, value.find_last_not_of(" \t\r\n\v\f") - first + 1);
        }

        std::filesystem::path home_directory()
        {
#ifdef _WIN32
            const DWORD needed = GetEnvironmentVariableW(L"USERPROFILE", nullptr, 0);
            if (needed != 0)
            {
                std::wstring value(needed, L'\0');
                const auto count = GetEnvironmentVariableW(L"USERPROFILE", value.data(), needed);
                if (count != 0 && count < needed)
                {
                    value.resize(count);
                    return std::filesystem::path(value);
                }
            }
#else
            if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0')
            {
                return std::filesystem::path(home);
            }
#endif
            throw std::runtime_error("cannot resolve current user home directory");
        }

        std::filesystem::path resolve_path(const std::filesystem::path& root,
                                          std::string_view raw)
        {
            raw = trim(raw);
            if (raw.empty())
            {
                throw std::runtime_error("required path is empty");
            }
            auto path = from_utf8(raw);
            if (raw.front() == '~')
            {
                if (raw.size() == 1)
                {
                    path = home_directory();
                }
                else if (raw[1] == '/'
#ifdef _WIN32
                    || raw[1] == '\\'
#endif
                )
                {
                    path = home_directory() / from_utf8(raw.substr(2));
                }
                else
                {
                    throw std::runtime_error("named-user home expansion is not supported");
                }
            }
            if (!path.is_absolute())
            {
                if (path.has_root_name() || path.has_root_directory())
                {
                    throw std::runtime_error("ambiguous rooted or drive-relative path");
                }
                path = root / path;
            }
            return std::filesystem::weakly_canonical(path);
        }

        bool contains_iop_library(const std::filesystem::path& path)
        {
            if (std::filesystem::is_regular_file(path))
            {
                return true;
            }
            if (!std::filesystem::is_directory(path))
            {
                return false;
            }
            for (const auto& entry : std::filesystem::directory_iterator(path))
            {
                auto name = utf8_path(entry.path().filename());
#ifdef _WIN32
                for (char& ch : name)
                {
                    if (ch >= 'A' && ch <= 'Z')
                    {
                        ch = static_cast<char>(ch + ('a' - 'A'));
                    }
                }
                constexpr std::string_view suffix = ".dll";
#else
                constexpr std::string_view suffix = ".so";
#endif
                if (name.ends_with(suffix) && entry.is_regular_file())
                {
                    return true;
                }
            }
            return false;
        }

        void require_directory_destination(const std::filesystem::path& path)
        {
            // Reject a non-directory ancestor before any output is prepared.
            for (auto parent = path; !parent.empty(); parent = parent.parent_path())
            {
                if (std::filesystem::exists(parent) && !std::filesystem::is_directory(parent))
                {
                    throw std::runtime_error("output destination or ancestor is not a directory");
                }
                if (parent == parent.parent_path())
                {
                    break;
                }
            }
        }

        std::uint32_t frame_interval(std::string_view raw)
        {
            raw = trim(raw);
            if (raw.empty())
            {
                throw std::runtime_error("frame interval must be 1-4294967295");
            }
            std::uint32_t value{};
            const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), value);
            if (parsed.ec != std::errc{} || parsed.ptr != raw.data() + raw.size() || value == 0)
            {
                throw std::runtime_error("frame interval must be 1-4294967295");
            }
            return value;
        }

        void add_output(s_unpatched_plan& plan, const char* key, const std::filesystem::path& path,
                        std::string value)
        {
            require_directory_destination(path);
            plan.session.environment[key] = std::move(value);
            if (std::find(plan.output_directories.begin(), plan.output_directories.end(), path) ==
                plan.output_directories.end())
            {
                plan.output_directories.push_back(path);
            }
        }
    }

    s_unpatched_plan plan_unpatched_session(const s_session_request& request)
    {
        const auto root = std::filesystem::canonical(request.workspace);
        if (!std::filesystem::is_directory(root))
        {
            throw std::runtime_error("workspace is not a directory");
        }
        const auto disc = std::filesystem::canonical(request.disc.is_absolute() ?
            request.disc : root / request.disc);
        const auto elf = resolve_boot_elf(disc);
        const auto layout = inspect_game_layout(root, elf);

        std::vector<std::string> settings;
        for (const auto& [key, value] : request.runtime)
        {
            settings.push_back(key + "=" + value);
        }
        const auto config = parse_runtime_options(settings);
        const auto get = [&](const char* key) -> const std::string& { return config.at(key); };
        const auto enabled = [&](const char* key) { return get(key) == "1"; };
        const auto& mode = get("session_mode");
        const bool matched = mode == "Matched neutral/Cross";
        const bool recover = mode == "Recover translation cache";
        const bool graphical = mode == "Full replay" || mode == "Automatic";

        auto core = config;
        for (const char* key : {"unpatched_orc", "runtime_iop_aot_enabled", "runtime_iop_verify",
            "runtime_iop_capture_enabled", "runtime_dump_ram_enabled", "runtime_frame_dir_enabled"})
        {
            core.at(key) = "0";
        }
        s_unpatched_plan plan;
        plan.session = plan_session_core(core);
        auto& env = plan.session.environment;

        const auto defaults = runtime_defaults();
        const auto runtime_path = [&](const char* key, const std::filesystem::path& canonical)
        {
            const auto& raw = get(key);
            const auto& initial = defaults.at(key);
            if (raw == initial || raw == utf8_path(root / from_utf8(initial)))
            {
                return std::filesystem::weakly_canonical(canonical);
            }
            return resolve_path(root, raw);
        };

        if (!recover)
        {
            if (enabled("runtime_iop_aot_enabled"))
            {
                const auto path = runtime_path("runtime_iop_aot", layout.generated / "iop" / "aot" / "modules");
                if (contains_iop_library(path))
                {
                    env["PS2_IOP_AOT"] = utf8_path(path);
                }
                else if (!matched && enabled("runtime_iop_capture_enabled") &&
                    path.filename() == "modules" &&
                    (!std::filesystem::exists(path) || std::filesystem::is_directory(path)))
                {
                    if (enabled("runtime_iop_verify"))
                    {
                        throw std::runtime_error("IOP AOT verification requires a compiled library");
                    }
                    require_directory_destination(path);
                    env["PS2_IOP_AOT_BUILD_OUT"] = utf8_path(path.parent_path());
                }
                else
                {
                    throw std::runtime_error("no IOP AOT libraries found");
                }
            }
            if (enabled("runtime_iop_verify"))
            {
                if (!env.contains("PS2_IOP_AOT"))
                {
                    throw std::runtime_error("IOP AOT verification requires an existing library");
                }
                env["PS2_IOP_AOT_VERIFY"] = "1";
            }
            if (!matched)
            {
                if (enabled("runtime_iop_capture_enabled"))
                {
                    const auto path = runtime_path("runtime_iop_capture", layout.generated / "iop" / "capture");
                    add_output(plan, "PS2_IOP_AOT_CAPTURE", path, utf8_path(path));
                }
                if (enabled("runtime_frame_dir_enabled") && graphical &&
                    (enabled("window") || enabled("snapshot")))
                {
                    const auto path = runtime_path("runtime_frame_dir", layout.runtime / "frames");
                    add_output(plan, "PS2_FRAME_DUMP", path,
                        utf8_path(path) + ":" + std::to_string(frame_interval(get("runtime_frame_interval"))));
                }
                if (enabled("runtime_dump_ram_enabled"))
                {
                    const auto path = runtime_path("runtime_dump_ram", layout.runtime / "ee-ram.bin");
                    if (std::filesystem::is_directory(path))
                    {
                        throw std::runtime_error("RAM dump requires a file");
                    }
                    add_output(plan, "PS2_DUMP_RAM", path.parent_path(), utf8_path(path));
                }
            }
        }

        if (enabled("unpatched_orc"))
        {
            if (mode != "Full replay" || !enabled("window") ||
                !enabled("cache_miss_resume") || !enabled("fast_overlays") || request.bridge.empty())
            {
                throw std::runtime_error("ORC requires Full replay, window, resume, overlays and bridge");
            }
            const auto bridge = resolve_path(root, utf8_path(request.bridge));
            if (!std::filesystem::is_regular_file(bridge))
            {
                throw std::runtime_error("ORC bridge is not a regular file");
            }
            env["PS2_EE_JIT_LIBRARY"] = utf8_path(bridge);
            env["PS2_EE_DIRECT_DISPATCH"] = "1";
            env["PS2_SKIP_HEADLESS_EXPANSION"] = "1";
        }

        if (request.parent_hwnd)
        {
            if (*request.parent_hwnd == 0 || !graphical || !enabled("window"))
            {
                throw std::runtime_error("embedded viewport requires a graphical session and nonzero HWND");
            }
            env["PS2_GS_PARENT_HWND"] = std::to_string(*request.parent_hwnd);
        }
        if (request.speed != "0" && request.speed != "50" && request.speed != "100" &&
            request.speed != "150" && request.speed != "200")
        {
            throw std::runtime_error("invalid guest speed");
        }
        env["PS2_DISC_ROOT"] = utf8_path(disc);
        env["PS2_SPEED_PERCENT"] = request.speed;
        return plan;
    }

    std::string unpatched_plan_json(const s_unpatched_plan& plan)
    {
        auto result = session_options_json(plan.session);
        result.pop_back();
        result += ",\"output_directories\":[";
        for (std::size_t i = 0; i < plan.output_directories.size(); ++i)
        {
            if (i != 0)
            {
                result += ",";
            }
            // Reuse the core JSON escaping helper via a single-element object.
            const auto encoded = options_json({{"path", utf8_path(plan.output_directories[i])}});
            result += encoded.substr(8, encoded.size() - 9);
        }
        return result + "]}";
    }
}
