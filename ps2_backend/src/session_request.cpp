#include "session_detail.h"
#include "ps2_backend/session.h"

#include <limits>
#include <stdexcept>
#include <utility>

namespace ps2_backend
{
    using session_detail::from_utf8;
    using session_detail::trim;
    using session_detail::in;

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
                    else if (name == "fixed_rtc_utc")
                    {
                        preset.fixed_rtc_utc = json_unsigned(raw);
                    }
                    else if (name == "deterministic_batch_limit")
                    {
                        const auto limit = json_unsigned(raw);
                        if (limit != 8u && limit != 16u && limit != 32u)
                        {
                            throw std::runtime_error("invalid P40 deterministic batch limit");
                        }
                        preset.deterministic_batch_limit = static_cast<std::uint32_t>(limit);
                    }
                    else if (name == "require_native_vu1")
                    {
                        preset.require_native_vu1 = json_boolean(raw);
                    }
                    else if (name == "observation_join")
                    {
                        preset.observation_join = json_boolean(raw);
                    }
                    else if (name == "worker_profile")
                    {
                        preset.worker_profile = json_boolean(raw);
                    }
                    else if (name == "join_profile")
                    {
                        preset.join_profile = json_boolean(raw);
                    }
                    else if (name == "gs_packed_direct")
                    {
                        preset.gs_packed_direct = json_boolean(raw);
                    }
                    else if (name == "vu1_aot")
                    {
                        preset.vu1_aot = json_text(raw);
                        if (!in(preset.vu1_aot, {"auto", "off", "static"}))
                        {
                            throw std::runtime_error("invalid native P40 VU1 mode");
                        }
                    }
                    else if (name == "vu1_register_pilots")
                    {
                        const auto mask = json_unsigned(raw);
                        if (mask != 0u && mask != 256u)
                        {
                            throw std::runtime_error("unsupported P40 VU1 register pilots");
                        }
                        preset.vu1_register_pilots = static_cast<std::uint32_t>(mask);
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
                if (preset.vu1_aot == "off" && (!preset.vu1_static_manifest.empty() ||
                    preset.vu1_register_pilots))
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
}
