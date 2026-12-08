#include "direct_detail.h"
#include "ps2_backend/file_lock.h"
#include "ps2_backend/inventory.h"

#include <stdexcept>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

namespace ps2_backend::direct_detail
{
    std::string_view diagnostic_leaf(std::string_view name)
    {
        constexpr std::pair<std::string_view, std::string_view> leaves[]{
            {"--report", "runner-report.json"},
            {"--trace-instructions", "instructions.log"},
            {"--gs-snapshot", "gs-display.ppm"},
            {"--gs-upload-snapshot", "gs-upload.ppm"},
            {"--gs-webgpu-snapshot", "gs-webgpu.ppm"},
            {"--report.performance.csv", "runner-report.json.performance.csv"},
            {"--report.pc-profile.csv", "runner-report.json.pc-profile.csv"},
            {"--gs-webgpu-snapshot.display", "gs-webgpu-display.ppm"}};
        for (const auto& [key, leaf] : leaves)
        {
            if (key == name)
            {
                return leaf;
            }
        }
        return {};
    }

    bool reserved_diagnostic(std::string_view name, const std::filesystem::path& path,
                             const std::filesystem::path& runtime)
    {
        if (path.parent_path() != runtime)
        {
            return false;
        }
        const auto file = path_text(path.filename());
        if (name == "--report")
        {
            return file == "first-boot.json" || file == "quick-probe.json";
        }
        if (name == "--report.performance.csv" || name == "--report.pc-profile.csv")
        {
            const std::string suffix(name.substr(8));
            return file == "first-boot.json" + suffix || file == "quick-probe.json" + suffix;
        }
        return (name == "--gs-snapshot" && file == "gs-display.ppm") ||
            (name == "--gs-upload-snapshot" && file == "gs-upload.ppm") ||
            (name == "--gs-webgpu-snapshot" && file == "gs-webgpu.ppm") ||
            (name == "--gs-webgpu-snapshot.display" && file == "gs-webgpu-display.ppm");
    }

    t_json output_identity(const std::filesystem::path& path)
    {
        if (std::filesystem::weakly_canonical(path) != path ||
            std::filesystem::is_symlink(std::filesystem::symlink_status(path)))
        {
            throw std::runtime_error("redirected Direct diagnostic output");
        }
        if (!std::filesystem::exists(path))
        {
            return nullptr;
        }
        const auto digest = digest_regular_file(path);
        return t_json{{"sha256", digest.sha256}, {"size", digest.size}};
    }
}

namespace ps2_backend
{
    using direct_detail::path_text;
    using direct_detail::from_text;
    using direct_detail::diagnostic_leaf;
    using direct_detail::reserved_diagnostic;
    using direct_detail::output_identity;

    t_json publish_direct_preparation_outputs(const t_json& plan,
                                       const std::filesystem::path& session)
    {
        // Prior identities were captured before execution. Only cooperating
        // native publishers are serialized; legacy clients do not take this lock.
        const auto runtime = from_text(json_text(plan.at("diagnostic_runtime")));
        const c_file_lock lock(runtime / ".native-direct-outputs.lock");
        auto published = t_json::object();
        for (const auto& [name, leaf] : json_object(plan.at("staged_outputs")))
        {
            const auto& file = json_text(leaf);
            if (diagnostic_leaf(name).empty() || file != diagnostic_leaf(name))
            {
                throw std::runtime_error("invalid Direct staged output");
            }
            const auto from = session / from_text(file);
            const auto to = from_text(json_text(plan.at("diagnostic_targets").at(name)));
            const auto& previous = plan.at("diagnostic_previous").at(name);
            if (output_identity(to) != previous ||
                (!previous.is_null() && !reserved_diagnostic(name, to, runtime)))
            {
                throw std::runtime_error("Direct output destination changed");
            }
            const auto incoming = output_identity(from);
            if (incoming.is_null() && previous.is_null())
            {
                continue;
            }
            t_json entry{{"path", path_text(to)}, {"sha256", incoming.is_null() ?
                t_json(nullptr) : incoming.at("sha256")}};
            if (!previous.is_null())
            {
                const auto backup = session / from_text("previous-" + file);
                if (!std::filesystem::copy_file(to, backup) ||
                    output_identity(backup) != previous || output_identity(to) != previous)
                {
                    throw std::runtime_error("Direct previous output preservation failed");
                }
                entry["previous_sha256"] = previous.at("sha256");
                entry["previous_file"] = path_text(backup.filename());
            }
            if (incoming.is_null())
            {
                if (output_identity(to) != previous || !std::filesystem::remove(to))
                {
                    throw std::runtime_error("Direct stale output retirement failed");
                }
                entry["retired"] = true;
                published[name] = std::move(entry);
                continue;
            }
            std::filesystem::create_directories(to.parent_path());
            if (std::filesystem::canonical(to.parent_path()) != to.parent_path())
            {
                throw std::runtime_error("redirected Direct diagnostic parent");
            }
            // Stage on the destination filesystem, not the session filesystem.
            const auto stage = to.parent_path() / (".native-direct-stage-" + file);
            if (!std::filesystem::create_directory(stage))
            {
                throw std::runtime_error("Direct diagnostic staging exists");
            }
            const auto pending = stage / "output";
            try
            {
                if (!std::filesystem::copy_file(from, pending) ||
                    output_identity(pending) != incoming || output_identity(from) != incoming ||
                    output_identity(to) != previous)
                {
                    throw std::runtime_error("Direct diagnostic staging differs");
                }
                if (previous.is_null())
                {
                    std::filesystem::create_hard_link(pending, to);
                }
                else
                {
#ifdef _WIN32
                    if (!MoveFileExW(pending.c_str(), to.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                    {
                        throw std::runtime_error("Direct diagnostic replacement failed");
                    }
#else
                    std::filesystem::rename(pending, to);
#endif
                }
                if (output_identity(to) != incoming)
                {
                    throw std::runtime_error("Direct output publication differs");
                }
            }
            catch (...)
            {
                std::error_code ignored;
                std::filesystem::remove(pending, ignored);
                std::filesystem::remove(stage, ignored);
                throw;
            }
            std::error_code ignored;
            std::filesystem::remove(pending, ignored);
            std::filesystem::remove(stage, ignored);
            published[name] = std::move(entry);
        }
        return published;
    }
}
