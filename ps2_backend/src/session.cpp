#include "ps2_backend/session.h"
#include "ps2_backend/disc.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/catalogue.h"
#include "ps2_backend/sha256.h"

#include <fstream>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <limits>
#include <iterator>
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
            auto path = expand_current_user_path(raw);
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

        bool in(std::string_view value, std::initializer_list<std::string_view> choices)
        {
            return std::find(choices.begin(), choices.end(), value) != choices.end();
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

        // Admit only the canonical generated static inventory format, not
        // arbitrary executable CMake text or unidentified legacy objects.
        std::string static_vu1_identity(const std::filesystem::path& folder)
        {
#ifdef _WIN32
            constexpr std::string_view extension = ".obj";
#else
            constexpr std::string_view extension = ".o";
#endif
            const auto receipt_path = folder / "vu1-static-receipt.json";
            const auto receipt_hash = digest_regular_file(receipt_path).sha256;
            const auto receipt = read_manifest(receipt_path);
            if (receipt.value("backend", std::string("llvm")) != "llvm" ||
                receipt.value("table_backend", std::string("llvm")) != "llvm")
            {
                throw std::runtime_error("P40 requires a static LLVM VU1 inventory");
            }
            const auto& programs = json_array(receipt.at("programs"));
            if (programs.empty() || programs.size() > 65536u)
            {
                throw std::runtime_error("invalid static VU1 program count");
            }
            std::string manifest = "set(EE_VU1_AOT_OBJECTS\n";
            std::string identities;
            const auto append = [&](const std::string& name, const t_json& expected)
            {
                const auto& hash = json_text(expected);
                if (!valid_sha256(hash) || digest_regular_file(folder / name).sha256 != hash)
                {
                    throw std::runtime_error("static VU1 object digest differs");
                }
                manifest += "    \"${CMAKE_CURRENT_LIST_DIR}/" + name + "\"\n";
                identities += hash + "\n";
            };
            append("table" + std::string(extension), receipt.at("table_sha256"));
            for (std::size_t index = 0; index < programs.size(); ++index)
            {
                const auto& row = programs.at(index);
                const auto name = "program_" + std::to_string(index) + std::string(extension);
                if (json_text(row.at("object")) != name)
                {
                    throw std::runtime_error("invalid static VU1 object order");
                }
                append(name, row.at("object_sha256"));
            }
            manifest += ")\n";
            const auto manifest_path = folder / "vu1-objects.cmake";
            const auto manifest_digest = digest_regular_file(manifest_path);
            if (manifest_digest.size > 8u * 1024u * 1024u)
            {
                throw std::runtime_error("static VU1 manifest too large");
            }
            // Python writes platform-native line endings. Compare the
            // canonical text in text mode but bind the exact on-disk bytes.
            std::ifstream input(manifest_path);
            const std::string actual((std::istreambuf_iterator<char>(input)),
                std::istreambuf_iterator<char>());
            if (actual != manifest ||
                digest_regular_file(manifest_path).sha256 != manifest_digest.sha256 ||
                digest_regular_file(receipt_path).sha256 != receipt_hash)
            {
                throw std::runtime_error("static VU1 manifest or receipt differs");
            }
            const auto identity = "ps2-vu1-static-v1\n" + manifest_digest.sha256 + "\n" + identities;
            c_sha256 hash;
            hash.update(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(identity.data()), identity.size()));
            return hash.finish();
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

    std::filesystem::path expand_current_user_path(std::string_view raw)
    {
        auto path = from_utf8(raw);
        if (!raw.empty() && raw.front() == '~')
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
        return path;
    }

    void validate_presentation_options(std::string_view aspect, std::string_view scale,
                                       std::string_view texture_upscale, std::string_view deinterlace)
    {

        if (!in(aspect, {"4:3", "16:9", "21:9", "32:9", "native", "1:1"}) ||
            !in(scale, {"1", "2", "3", "4"}) || !in(texture_upscale, {"0", "2"}) ||
            !in(deinterlace, {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"}))
        {
            throw std::runtime_error("invalid native presentation settings");
        }
    }

    std::string presentation_input_path(const std::filesystem::path& root,
                                        const std::filesystem::path& path, bool card)
    {
        const auto resolved = resolve_path(root, utf8_path(path));
        const auto digest = digest_regular_file(resolved);
        if (card && digest.size != 8650752u)
        {
            throw std::runtime_error("memory card must be an 8650752-byte raw image");
        }
        return utf8_path(resolved);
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

    s_native_replay_request read_native_replay_request(const std::filesystem::path& workspace,
        const std::filesystem::path& disc, const t_json& settings)
    {
        s_native_replay_request result;
        result.session.workspace = workspace;
        result.session.disc = disc;
        for (const auto& [key, value] : json_object(settings))
        {
            if (key == "runtime")
            {
                for (const auto& [name, raw] : json_object(value))
                {
                    result.session.runtime.emplace(name, json_text(raw));
                }
            }
            else if (key == "p40")
            {
                s_p40_options preset;
                for (const auto& [name, raw] : json_object(value))
                {
                    if (name == "max_dispatches")
                    {
                        const auto limit = json_unsigned(raw);
                        if (limit == 0 || limit > std::numeric_limits<std::uint32_t>::max())
                        {
                            throw std::runtime_error("invalid P40 dispatch limit");
                        }
                        preset.max_dispatches = static_cast<std::uint32_t>(limit);
                    }
                    else if (name == "vu1_aot")
                    {
                        preset.vu1_aot = json_text(raw);
                        if (!in(preset.vu1_aot, {"auto", "off", "static"}))
                        {
                            throw std::runtime_error("invalid native P40 VU1 mode");
                        }
                    }
                    else if (name == "vu1_static_manifest")
                    {
                        const auto& path = json_text(raw);
                        if (trim(path).empty())
                        {
                            throw std::runtime_error("empty P40 static VU1 manifest path");
                        }
                        preset.vu1_static_manifest = expand_current_user_path(path);
                    }
                    else if (name == "host_audio")
                    {
                        preset.host_audio = json_boolean(raw);
                    }
                    else if (name == "listen")
                    {
                        preset.listen = json_boolean(raw);
                    }
                    else if (name == "headless")
                    {
                        preset.headless = json_boolean(raw);
                    }
                    else if (name == "sync_vu1")
                    {
                        preset.sync_vu1 = json_boolean(raw);
                    }
                    else if (name == "sync_gs")
                    {
                        preset.sync_gs = json_boolean(raw);
                    }
                    else if (name == "runtime_profile")
                    {
                        preset.runtime_profile = json_boolean(raw);
                    }
                    else if (name == "hotspots")
                    {
                        preset.hotspots = json_boolean(raw);
                    }
                    else if (name == "boundary_timing")
                    {
                        preset.boundary_timing = json_boolean(raw);
                    }
                    else if (name == "overlap_profile")
                    {
                        preset.overlap_profile = json_boolean(raw);
                    }
                    else
                    {
                        throw std::runtime_error("unknown native P40 setting: " + name);
                    }
                }
                if (preset.vu1_aot == "off" && !preset.vu1_static_manifest.empty())
                {
                    throw std::runtime_error("P40 capture-only mode cannot select a static manifest");
                }
                result.p40 = std::move(preset);
            }
            else if (key == "patch")
            {
                s_native_patch_request patch;
                for (const auto& [name, raw] : json_object(value))
                {
                    if (name == "directory" || name == "bridge")
                    {
                        const auto& path = json_text(raw);
                        if (path.empty() || path.find('\0') != path.npos)
                        {
                            throw std::runtime_error("invalid native patch path");
                        }
                        (name == "directory" ? patch.directory : patch.bridge) = from_utf8(path);
                    }
                    else if (name == "catalogue_key")
                    {
                        patch.catalogue_key = json_text(raw);
                    }
                    else if (name == "mode")
                    {
                        patch.mode = json_text(raw);
                    }
                    else if (name == "bridge_sha256")
                    {
                        patch.bridge_sha256 = json_text(raw);
                    }
                    else if (name == "groups")
                    {
                        for (const auto& group : json_array(raw))
                        {
                            patch.groups.push_back(json_text(group));
                        }
                    }
                    else if (name == "live")
                    {
                        patch.live = json_boolean(raw);
                    }
                    else if (name == "prepare_missing")
                    {
                        patch.prepare_missing = json_boolean(raw);
                    }
                    else
                    {
                        throw std::runtime_error("unknown native patch setting: " + name);
                    }
                }
                result.patch = std::move(patch);
            }
            else if (key == "parent_hwnd")
            {
                if (!value.is_null())
                {
                    result.session.parent_hwnd = json_unsigned(value);
                }
            }
            else if (key == "discard_card_writes")
            {
                result.discard_card_writes = json_boolean(value);
            }
            else if (key == "speed")
            {
                result.session.speed = json_text(value);
            }
            else if (key == "aspect")
            {
                result.aspect = json_text(value);
            }
            else if (key == "scale")
            {
                result.scale = json_text(value);
            }
            else if (key == "texture_upscale")
            {
                result.texture_upscale = json_text(value);
            }
            else if (key == "deinterlace")
            {
                result.deinterlace = json_text(value);
            }
            else if (key == "orc_bridge_sha256")
            {
                result.orc_bridge_sha256 = json_text(value);
            }
            else if (key == "aspect_file" || key == "deinterlace_file" || key == "memcard" || key == "orc_bridge")
            {
                const auto& raw = json_text(value);
                if (raw.find('\0') != raw.npos)
                {
                    throw std::runtime_error("invalid presentation or memory card path");
                }
                auto path = from_utf8(raw);
                if (key == "aspect_file")
                {
                    result.aspect_file = std::move(path);
                }
                else if (key == "deinterlace_file")
                {
                    result.deinterlace_file = std::move(path);
                }
                else if (key == "orc_bridge")
                {
                    result.orc_bridge = std::move(path);
                }
                else
                {
                    result.memcard = std::move(path);
                }
            }
            else
            {
                throw std::runtime_error("unknown native replay setting: " + key);
            }
        }
        if (result.p40)
        {
            auto& runtime = result.session.runtime;
            const auto& preset = *result.p40;
            const auto mode = runtime.find("session_mode");
            if (mode != runtime.end() && mode->second != "Full replay")
            {
                throw std::runtime_error("P40 requires Full replay");
            }
            runtime["session_mode"] = "Full replay";
            runtime["window"] = preset.headless ? "0" : "1";
            runtime["snapshot"] = preset.headless ? "0" : "1";
            runtime["numeric_max_expansion_dispatches"] = std::to_string(preset.max_dispatches);
            runtime["numeric_max_replay_dispatches"] = std::to_string(preset.max_dispatches);
            runtime["numeric_boot_timeout_seconds"] = "600";
            runtime["numeric_ps2_report_snapshot_ms"] = "2000";
            runtime["numeric_ps2_dispatch_trace_every"] = "1024";
            result.session.speed = preset.listen ? "100" : "0";
        }
        return result;
    }

    s_native_replay_plan plan_native_replay(const s_native_replay_request& request,
        const std::filesystem::path& session)
    {
        std::vector<std::string> settings;
        for (const auto& [key, value] : request.session.runtime)
        {
            settings.push_back(key + "=" + value);
        }
        const auto config = parse_runtime_options(settings);
        const auto enabled = [&](const char* key) { return config.at(key) == "1"; };
        const auto& mode = config.at("session_mode");
        if (request.p40 && (mode != "Full replay" || request.patch))
        {
            throw std::runtime_error("native P40 requires unpatched Full replay");
        }
        if (mode == "Recover translation cache")
        {
            if (request.patch || enabled("unpatched_orc") || enabled("accept_ir") ||
                request.session.parent_hwnd || !request.orc_bridge.empty() || !request.orc_bridge_sha256.empty() ||
                !request.aspect_file.empty() || !request.deinterlace_file.empty())
            {
                throw std::runtime_error("native recovery requires unpatched verified IR; accepting new IR requires legacy recovery");
            }
            const auto core = plan_unpatched_session(request.session);
            s_native_replay_plan plan;
            plan.recover = true;
            const auto root = std::filesystem::canonical(request.session.workspace);
            plan.disc = std::filesystem::canonical(request.session.disc.is_absolute() ?
                request.session.disc : root / request.session.disc);
            plan.elf = resolve_boot_elf(plan.disc);
            const auto found = core.session.environment.find("BOOT_TIMEOUT_SECONDS");
            std::uint32_t seconds = 600u;
            if (found != core.session.environment.end())
            {
                const auto& raw = found->second;
                const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), seconds);
                if (parsed.ec != std::errc{} || parsed.ptr != raw.data() + raw.size() ||
                    seconds == 0 || seconds > 86400u)
                {
                    throw std::runtime_error("native recovery timeout exceeds limit");
                }
            }
            plan.timeout_ms = seconds * 1000u;
            return plan;
        }
        // Headless Automatic cannot choose from directory existence.
        // Preflight both candidate modes; execution resolves the choice
        // using the authenticated preparation receipt.
        const bool automatic = mode == "Automatic" && !request.patch && !enabled("unpatched_orc");
        const bool graphical_automatic = automatic && (enabled("window") || enabled("snapshot"));
        if (automatic && !graphical_automatic)
        {
            auto candidate = request;
            candidate.session.runtime["session_mode"] = "Quick probe";
            (void)plan_native_replay(candidate, session);
            candidate.session.runtime["session_mode"] = "Full replay";
            auto plan = plan_native_replay(candidate, session);
            plan.automatic_pending = true;
            return plan;
        }
        const bool quick_probe = mode == "Quick probe" && !request.patch && !enabled("unpatched_orc");
        const bool matched = mode == "Matched neutral/Cross" && !request.patch && !enabled("unpatched_orc");
        if ((mode != "Full replay" && !graphical_automatic && !quick_probe && !matched) ||
            enabled("accept_ir") || (!matched && (!enabled("precompile_all") ||
            !enabled("cache_miss_resume") || !enabled("fast_overlays"))))
        {
            throw std::runtime_error("native replay requires Full replay, unpatched Automatic, Quick probe or matched known-IR replay");
        }
        const auto code_toggle_fields = parse_hybrid_fields(config.at("hybrid_toggle"));
        const auto ram_toggle_fields = parse_hybrid_fields(config.at("hybrid_data_toggle"));
        if ((!code_toggle_fields.empty() || !ram_toggle_fields.empty()) && !request.patch)
        {
            throw std::runtime_error("scheduled toggles require a selected patch");
        }
        validate_presentation_options(request.aspect, request.scale, request.texture_upscale, request.deinterlace);
        const auto root = std::filesystem::canonical(request.session.workspace);
        const auto dest = std::filesystem::absolute(session).lexically_normal();
        // The native supervisor owns the miss protocol. Reuse the
        // existing session planner for all non-ORC settings; unlike the
        // legacy batch orchestration it can also run bounded headless ORC.
        auto session_request = request.session;
        session_request.runtime["unpatched_orc"] = "0";
        auto core = plan_unpatched_session(session_request);
        s_native_replay_plan plan;
        plan.quick_probe = quick_probe;
        plan.matched = matched;
        plan.disc = std::filesystem::canonical(request.session.disc.is_absolute() ?
            request.session.disc : root / request.session.disc);
        plan.elf = resolve_boot_elf(plan.disc);
        plan.environment = std::move(core.session.environment);
        plan.output_directories = std::move(core.output_directories);
        auto& env = plan.environment;
        if (request.p40)
        {
            const auto& preset = *request.p40;
            const auto layout = inspect_game_layout(root, plan.elf);
            auto manifest = layout.generated / "vu1" / "static" / "vu1-objects.cmake";
            if (!preset.vu1_static_manifest.empty())
            {
                const auto& selected = preset.vu1_static_manifest;
                if (preset.vu1_aot == "off" || (!selected.is_absolute() &&
                    (selected.has_root_name() || selected.has_root_directory())))
                {
                    throw std::runtime_error("invalid P40 static VU1 selection");
                }
                manifest = std::filesystem::absolute(root / selected).lexically_normal();
                if (manifest.filename() != "vu1-objects.cmake")
                {
                    throw std::runtime_error("P40 requires a canonical static VU1 manifest filename");
                }
            }
            if (preset.vu1_aot == "static" || !preset.vu1_static_manifest.empty() ||
                (preset.vu1_aot == "auto" && (std::filesystem::exists(manifest) ||
                    std::filesystem::is_symlink(std::filesystem::symlink_status(manifest)))))
            {
                plan.vu1_static_manifest = manifest;
                env["PS2_VU1_STATIC_IDENTITY"] = static_vu1_identity(manifest.parent_path());
                env["PS2_VU1_AOT"] = "static";
            }
            else
            {
                // A static-linked runner would otherwise auto-select its
                // embedded table even when the caller selected capture-only.
                env["PS2_VU1_STATIC_IDENTITY"] = "off";
            }
            const auto capture = layout.generated / "vu1" / "capture";
            require_directory_destination(capture);
            plan.output_directories.push_back(capture);
            env["PS2_VU1_AOT_CAPTURE_MISSES"] = utf8_path(capture);
            env["PS2_HOST_AUDIO"] = preset.host_audio.value_or(preset.listen) ? "1" : "0";
            env["PS2_RUNTIME_PROFILE"] = preset.runtime_profile ? "1" : "0";
            env["PS2_REPORT_HOTSPOTS"] = preset.hotspots ? "1" : "0";
            env["PS2_REPORT_BOUNDARY_TIMING"] = preset.boundary_timing ? "1" : "0";
            env["PS2_VU1_NATIVE_OVERLAP_PROFILE"] = preset.overlap_profile ? "1" : "0";
            env["PS2_TRACE_BUFFERED"] = "1";
            env["PS2_REPORT_PROGRESS_EVERY"] = "8192";
            env["PS2_WINDOW_PUMP_STRIDE"] = "64";
            env["PS2_EE_DIRECT_DISPATCH"] = "1";
            env["PS2_VU1_ASYNC"] = preset.sync_vu1 ? "0" : "1";
            // The GS worker and GPU VRAM authority require an initialized
            // WebGPU bridge. A CPU-only headless runner has neither.
            env["PS2_GS_ASYNC"] = preset.headless || preset.sync_gs ? "0" : "1";
            env["PS2_VU1_JOIN_AT_FIELD"] = "0";
            env["PS2_GS_GPU_VRAM"] = preset.headless ? "0" : "1";
            env["PS2_GIF_IMAGE_DIGEST"] = "0";
            const auto iop = layout.generated / "iop" / "aot" / "modules";
            if (!enabled("runtime_iop_aot_enabled") && contains_iop_library(iop))
            {
                env["PS2_IOP_AOT"] = utf8_path(iop);
            }
        }
        if (enabled("unpatched_orc"))
        {
            if (request.patch || request.orc_bridge.empty() || !valid_sha256(request.orc_bridge_sha256))
            {
                throw std::runtime_error("unpatched ORC requires an explicit authenticated bridge and no patch selection");
            }
            plan.orc_bridge = resolve_path(root, utf8_path(request.orc_bridge));
            plan.orc_bridge_sha256 = request.orc_bridge_sha256;
            if (digest_regular_file(plan.orc_bridge).sha256 != plan.orc_bridge_sha256)
            {
                throw std::runtime_error("unpatched ORC bridge digest differs");
            }
            env["PS2_EE_DIRECT_DISPATCH"] = "1";
            env["PS2_EE_JIT_LIBRARY"] = utf8_path(plan.orc_bridge);
        }
        else if (!request.orc_bridge.empty() || !request.orc_bridge_sha256.empty())
        {
            throw std::runtime_error("unexpected unpatched ORC bridge");
        }
        if (const auto build = env.find("PS2_IOP_AOT_BUILD_OUT"); build != env.end())
        {
            plan.iop_build_out = from_utf8(build->second);
            env.erase(build);
            const auto capture = from_utf8(env.at("PS2_IOP_AOT_CAPTURE"));
            const auto layout = inspect_game_layout(root, plan.elf);
            const auto inside = [](const std::filesystem::path& parent, const std::filesystem::path& child)
            {
                const auto relative = child.lexically_relative(parent);
                return !relative.empty() && *relative.begin() != "..";
            };
            const auto overlaps = [&](const std::filesystem::path& path)
            {
                return inside(path, plan.iop_build_out) || inside(plan.iop_build_out, path);
            };
            const auto modules = plan.iop_build_out / "modules";
            if (overlaps(capture) || overlaps(plan.disc) || overlaps(layout.ee) ||
                overlaps(dest) || overlaps(root / "r5900") || overlaps(root / "tools_r5900") ||
                (std::filesystem::exists(modules) &&
                    (!std::filesystem::is_directory(modules) || !std::filesystem::is_empty(modules))) ||
                std::filesystem::is_symlink(std::filesystem::symlink_status(modules)))
            {
                throw std::runtime_error("unsafe native IOP bootstrap destination");
            }
        }
        const auto consume_number = [&](const char* key, std::uint32_t fallback, std::uint32_t maximum)
        {
            const auto found = env.find(key);
            if (found == env.end())
            {
                return fallback;
            }
            std::uint32_t value{};
            const auto& raw = found->second;
            const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), value);
            if (parsed.ec != std::errc{} || parsed.ptr != raw.data() + raw.size() || value > maximum)
            {
                throw std::runtime_error("native replay numeric limit exceeded");
            }
            env.erase(found);
            return value;
        };
        plan.max_dispatches = quick_probe ?
            consume_number("MAX_EXPANSION_DISPATCHES", 100000u, 0xffffffffu) :
            consume_number("MAX_REPLAY_DISPATCHES", 6000000u, 0xffffffffu);
        const auto seconds = consume_number("BOOT_TIMEOUT_SECONDS", quick_probe ? 120u : 600u, matched ? 3600u : 86400u);
        if (quick_probe)
        {
            plan.probe_miss_limit = std::min(128u, consume_number("EXPANSION_PER_PASS", 128u, 1024u));
            plan.probe_passes = consume_number("EXPANSION_PASSES", 8u, 64u);
        }
        if (plan.max_dispatches == 0 || seconds == 0)
        {
            throw std::runtime_error("native replay requires nonzero dispatch and timeout limits");
        }
        plan.timeout_ms = seconds * 1000u;
        const auto sif = consume_number("SIF_POLL_LIMIT", 2048u, 0xffffffffu);
        const auto yields = consume_number("LOOP_YIELD_RESUMES", 16u, 0xffffffffu);
        for (const char* key : {"PRECOMPILE_ALL", "MAX_EXPANSION_DISPATCHES", "MAX_REPLAY_DISPATCHES", "EXPANSION_PASSES",
            "EXPANSION_PER_PASS", "EMIT_JOBS", "EE_WEBGPU_WINDOW", "EE_WEBGPU_SNAPSHOT"})
        {
            env.erase(key);
        }
        auto& args = plan.arguments;
        args = {"--max-dispatches=" + std::to_string(plan.max_dispatches), "--loop-budget=1000000",
            "--loop-yield-resumes=" + std::to_string(matched ? 16u : yields),
            "--sif-poll-limit=" + std::to_string(matched ? 2048u : sif),
            "--hle-startup", "--kseg-ram", "--ee-clock=reference-compat",
            "--disc-folder=" + utf8_path(plan.disc), "--report=" + utf8_path(dest / "runner-report.json")};
        if (!quick_probe && !matched)
        {
            // Preserve the original Full replay argument order.
            args.insert(args.end() - 2, "--trace");
        }
        for (const auto& [key, flag] : {std::pair{"PS2_WATCH_WORD", "--watch-word="},
            std::pair{"PS2_TRACE_STORE", "--trace-store="}, std::pair{"PS2_TRACE_V0", "--trace-v0="}})
        {
            if (const auto found = env.find(key); found != env.end())
            {
                args.emplace_back(std::string(flag) + found->second);
                env.erase(found);
            }
        }
        if (!quick_probe && !matched && enabled("window"))
        {
            args.emplace_back("--gs-webgpu-window");
            args.push_back("--speed-percent=" + request.session.speed);
        }
        if (!quick_probe && !matched && enabled("snapshot"))
        {
            args.push_back("--gs-snapshot=" + utf8_path(dest / "gs-display.ppm"));
            args.push_back("--gs-upload-snapshot=" + utf8_path(dest / "gs-upload.ppm"));
            args.push_back("--gs-webgpu-snapshot=" + utf8_path(dest / "gs-webgpu.ppm"));
        }
        if (config.at("pad_profile") == "Cross replay")
        {
            env["PS2_PAD0_CROSS_FIRST_POLL"] = "200";
            env["PS2_PAD0_CROSS_POLL_COUNT"] = "8";
        }
        env["EE_WEBGPU_ASPECT"] = request.aspect;
        if (request.patch)
        {
            const auto& wanted = *request.patch;
            if (wanted.directory.empty() || wanted.groups.empty() || wanted.groups.size() > 128u)
            {
                throw std::runtime_error("native patch selection requires explicit groups and directory");
            }
            const auto directory = resolve_path(root, utf8_path(wanted.directory));
            const auto catalogue = inspect_catalogue(plan.elf, directory);
            if (!catalogue || catalogue->identity.sha256 + ":" + catalogue->patch.sha256 != wanted.catalogue_key)
            {
                throw std::runtime_error("ELF or PNACH changed; refresh the patch catalogue");
            }
            const auto preview = preview_selection(*catalogue, wanted.groups);
            std::vector<std::string> code, ram, mixed, pure_ram;
            std::optional<std::string> aspect;
            for (std::size_t i = 0; i < catalogue->patch.groups.size(); ++i)
            {
                const auto& group = catalogue->patch.groups[i];
                if (std::find(preview.groups.begin(), preview.groups.end(), group.name) == preview.groups.end())
                {
                    continue;
                }
                const auto& kind = catalogue->kinds.at(i);
                if (kind == "executable")
                {
                    code.push_back(group.name);
                }
                else if (kind == "ram")
                {
                    ram.push_back(group.name);
                    pure_ram.push_back(group.name);
                }
                else if (kind == "mixed")
                {
                    code.push_back(group.name);
                    ram.push_back(group.name);
                    mixed.push_back(group.name);
                }
                else
                {
                    throw std::runtime_error("unsupported native patch group");
                }
                if (const auto item = group.metadata.find("gsaspectratio"); item != group.metadata.end())
                {
                    if (aspect && *aspect != item->second)
                    {
                        throw std::runtime_error("selected groups have conflicting aspect ratios");
                    }
                    aspect = item->second;
                }
            }
            if (!mixed.empty())
            {
                if (wanted.mode != "hybrid-jit" || wanted.live ||
                    !code_toggle_fields.empty() || !ram_toggle_fields.empty())
                {
                    throw std::runtime_error("mixed groups require restart-only Hybrid JIT");
                }
                const auto partition = partition_mixed_selection(read_elf_bytes(plan.elf),
                    catalogue->patch, code, pure_ram);
                if (partition.mixed != mixed || partition.ram.empty())
                {
                    throw std::runtime_error("mixed selection partition differs");
                }
            }
            s_native_patch_plan patch;
            patch.catalogue_key = wanted.catalogue_key;
            patch.mode = wanted.mode;
            patch.live = wanted.live;
            patch.prepare_missing = wanted.prepare_missing;
            patch.executable = !code.empty();
            patch.primary = {directory, catalogue->patch.sha256, patch.executable ? code : ram, !mixed.empty()};
            if (patch.executable && !ram.empty())
            {
                patch.ram = s_data_patch_selection{directory, catalogue->patch.sha256, ram, !mixed.empty()};
            }
            if (patch.mode == "hybrid-jit" && patch.executable)
            {
                if (wanted.bridge.empty() || !valid_sha256(wanted.bridge_sha256))
                {
                    throw std::runtime_error("Hybrid JIT requires an authenticated native ORC bridge");
                }
                patch.bridge = resolve_path(root, utf8_path(wanted.bridge));
                patch.bridge_sha256 = wanted.bridge_sha256;
                if (digest_regular_file(patch.bridge).sha256 != patch.bridge_sha256)
                {
                    throw std::runtime_error("native replay ORC bridge digest differs");
                }
            }
            else if (patch.mode == "sparse-aot" && patch.executable && ram.empty())
            {
                patch.overlay = true;
            }
            else if (patch.mode != "authenticated")
            {
                throw std::runtime_error("native patch mode requires Hybrid JIT, executable-only Sparse AOT or Authenticated");
            }
            if (patch.prepare_missing && (patch.mode != "authenticated" || !patch.executable))
            {
                throw std::runtime_error("prepare_missing requires an authenticated executable selection");
            }
            if ((patch.bridge.empty() && (!wanted.bridge.empty() || !wanted.bridge_sha256.empty() ||
                (patch.live && !patch.overlay))) ||
                (!patch.executable && patch.primary.groups.empty()))
            {
                throw std::runtime_error("incompatible native patch bridge or live group request");
            }
            patch.code_toggle_fields = code_toggle_fields;
            patch.ram_toggle_fields = ram_toggle_fields;
            const bool scheduled = !code_toggle_fields.empty() || !ram_toggle_fields.empty();
            if ((scheduled && (patch.live || (patch.mode != "hybrid-jit" && patch.mode != "sparse-aot"))) ||
                (!code_toggle_fields.empty() && (!patch.executable || patch.ram || !ram_toggle_fields.empty())) ||
                (!ram_toggle_fields.empty() && !patch.ram))
            {
                throw std::runtime_error("scheduled toggles require isolated executable or combined RAM hybrid selection, without live control");
            }
            if (aspect)
            {
                if (!in(*aspect, {"4:3", "16:9", "21:9", "32:9", "native", "1:1"}))
                {
                    throw std::runtime_error("unsupported patch aspect ratio");
                }
                env["EE_WEBGPU_ASPECT"] = *aspect;
            }
            plan.patch = std::move(patch);
        }
        env["PS2_SCALE"] = request.scale;
        env["PS2_TEXTURE_UPSCALE"] = request.texture_upscale;
        env["EE_WEBGPU_DEINTERLACE"] = request.deinterlace;
        const auto input_file = [&](const std::filesystem::path& path, const char* key, bool card)
        {
            if (!path.empty())
            {
                env[key] = presentation_input_path(root, path, card);
            }
        };
        if (!quick_probe && !matched)
        {
            input_file(request.aspect_file, "EE_WEBGPU_ASPECT_FILE", false);
            input_file(request.deinterlace_file, "EE_WEBGPU_DEINTERLACE_FILE", false);
        }
        else if (!request.aspect_file.empty() || !request.deinterlace_file.empty())
        {
            throw std::runtime_error("headless diagnostic modes do not accept live presentation files");
        }
        const auto default_card = root / "runtime" / "memcards" / "slot1.ps2";
        if (request.p40 && request.memcard.empty() && std::filesystem::exists(default_card))
        {
            input_file(default_card, "PS2_MEMCARD", true);
        }
        else
        {
            input_file(request.memcard, "PS2_MEMCARD", true);
        }
        if (quick_probe || matched || request.discard_card_writes)
        {
            args.emplace_back("--memcard-discard-writes");
        }
        return plan;
    }

    t_json native_replay_plan_json(const s_native_replay_plan& plan)
    {
        auto directories = t_json::array();
        for (const auto& path : plan.output_directories)
        {
            directories.push_back(utf8_path(path));
        }
        t_json patch = nullptr;
        if (plan.patch)
        {
            const auto& selected = *plan.patch;
            patch = t_json{{"mode", selected.mode}, {"catalogue_key", selected.catalogue_key},
                {"directory", utf8_path(selected.primary.directory)}, {"sha256", selected.primary.sha256},
                {"groups", selected.primary.groups}, {"ram_groups", selected.ram ?
                    t_json(selected.ram->groups) : t_json::array()},
                {"executable", selected.executable}, {"overlay", selected.overlay}, {"live", selected.live},
                {"partition_mixed", selected.primary.partition_mixed}, {"prepare_missing", selected.prepare_missing},
                {"bridge", utf8_path(selected.bridge)}, {"bridge_sha256", selected.bridge_sha256},
                {"code_toggle_fields", selected.code_toggle_fields}, {"ram_toggle_fields", selected.ram_toggle_fields}};
        }
        return t_json{{"disc", utf8_path(plan.disc)}, {"elf", utf8_path(plan.elf)}, {"patch", patch},
            {"orc_bridge", utf8_path(plan.orc_bridge)}, {"orc_bridge_sha256", plan.orc_bridge_sha256},
            {"arguments", plan.arguments}, {"environment", plan.environment},
            {"iop_build_out", utf8_path(plan.iop_build_out)},
            {"vu1_static_manifest", utf8_path(plan.vu1_static_manifest)},
            {"output_directories", directories}, {"max_dispatches", plan.max_dispatches},
            {"timeout_ms", plan.timeout_ms}, {"quick_probe", plan.quick_probe},
            {"probe_miss_limit", plan.probe_miss_limit}, {"probe_passes", plan.probe_passes},
            {"automatic_pending", plan.automatic_pending}, {"matched", plan.matched}, {"recover", plan.recover}};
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
            result += json_string(utf8_path(plan.output_directories[i]));
        }
        return result + "]}";
    }
}
