#include "direct_detail.h"
#include "ps2_backend/disc.h"
#include "ps2_backend/layout.h"
#include "ps2_backend/session.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/iop_catalogue.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <thread>

namespace ps2_backend
{
    namespace
    {
        using direct_detail::path_text;
        using direct_detail::from_text;
        using direct_detail::tools;
        using direct_detail::options_for;
        using direct_detail::lines;
        using direct_detail::packed_field;
        using direct_detail::validate_argument;

        std::filesystem::path input_path(const std::filesystem::path& workspace, std::string_view text)
        {
            if (text.empty())
            {
                throw std::runtime_error("empty Direct input path");
            }
            return std::filesystem::canonical(workspace / expand_current_user_path(text));
        }

        std::filesystem::path output_path(const std::filesystem::path& workspace, std::string_view text)
        {
            if (text.empty())
            {
                throw std::runtime_error("empty Direct output path");
            }
            return std::filesystem::weakly_canonical(workspace / expand_current_user_path(text));
        }

        std::uint32_t bounded_number(std::string_view text, std::uint32_t minimum,
                                     std::uint32_t maximum, std::string_view option)
        {
            std::uint32_t value{};
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
            if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
                value < minimum || value > maximum)
            {
                throw std::runtime_error("invalid Direct numeric option: " + std::string(option));
            }
            return value;
        }

        std::string_view trim_ascii(std::string_view value)
        {
            const auto first = value.find_first_not_of(" \t\r\n\v\f");
            return first == value.npos ? std::string_view{} :
                value.substr(first, value.find_last_not_of(" \t\r\n\v\f") - first + 1);
        }

        std::vector<std::filesystem::path> read_irx_list(const std::filesystem::path& file)
        {
            const auto digest = digest_regular_file(file);
            if (digest.size > 1024u * 1024u)
            {
                throw std::runtime_error("IOP IRX list exceeds 1 MiB");
            }
            std::ifstream stream(file, std::ios::binary);
            std::string raw(static_cast<std::size_t>(digest.size), '\0');
            stream.read(raw.data(), static_cast<std::streamsize>(raw.size()));
            if (!stream || stream.peek() != std::char_traits<char>::eof() ||
                digest_regular_file(file).sha256 != digest.sha256)
            {
                throw std::runtime_error("IOP IRX list changed or could not be read");
            }
            // Validate UTF-8 even in comments; accept the historical UTF-8 BOM.
            (void)t_json(raw).dump();
            if (raw.starts_with("\xef\xbb\xbf"))
            {
                raw.erase(0, 3);
            }
            std::vector<std::filesystem::path> result;
            for (const auto& line : lines(raw))
            {
                const auto value = trim_ascii(line);
                if (value.empty() || value.starts_with("#"))
                {
                    continue;
                }
                validate_argument(value);
                if (result.size() == 32u)
                {
                    throw std::runtime_error("maximum 32 IOP IRX modules");
                }
                const auto path = input_path(file.parent_path(), value);
                (void)digest_regular_file(path);
                result.push_back(path);
            }
            if (result.empty())
            {
                throw std::runtime_error("IOP IRX list contains no module paths");
            }
            return result;
        }

        struct s_preparation_arguments
        {
            std::string elf;
            std::map<std::string, std::vector<std::string>> values;
            std::set<std::string> flags;
        };

        s_preparation_arguments parse_preparation_arguments(std::string_view tool,
            std::span<const std::string> arguments)
        {
            if (tool != tools[0] && tool != tools[1])
            {
                throw std::runtime_error("expected Boot session or Game runner");
            }
            const auto descriptors = options_for(tool);
            s_preparation_arguments result;
            std::size_t packed_size{};
            if (arguments.size() > 256u)
            {
                throw std::runtime_error("Direct argument count exceeds limit");
            }
            for (std::size_t i = 0; i < arguments.size(); ++i)
            {
                const auto& arg = arguments[i];
                validate_argument(arg);
                packed_size += packed_field(arg).size();
                if (packed_size > 8192u)
                {
                    throw std::runtime_error("Direct argument transport exceeds limit");
                }
                if (!arg.starts_with("--"))
                {
                    if (!result.elf.empty() || arg.empty() || arg.starts_with("-"))
                    {
                        throw std::runtime_error("expected exactly one Direct ELF positional");
                    }
                    result.elf = arg;
                    continue;
                }
                const auto equals = arg.find('=');
                const auto name = arg.substr(0, equals);
                const auto found = std::find_if(descriptors.begin(), descriptors.end(),
                    [&](const auto& option) { return option.descriptor->name == name; });
                if (found == descriptors.end())
                {
                    throw std::runtime_error("unsupported Direct preparation option: " + name);
                }
                const auto kind = found->descriptor->kind;
                if (kind == "flag")
                {
                    if (equals != arg.npos || !result.flags.insert(name).second)
                    {
                        throw std::runtime_error("invalid or duplicate Direct flag: " + name);
                    }
                    continue;
                }
                std::string value;
                if (equals != arg.npos)
                {
                    value = arg.substr(equals + 1);
                }
                else
                {
                    if (++i >= arguments.size() || arguments[i].starts_with("--"))
                    {
                        throw std::runtime_error("missing Direct option value: " + name);
                    }
                    value = arguments[i];
                    validate_argument(value);
                    packed_size += packed_field(value).size();
                    if (packed_size > 8192u)
                    {
                        throw std::runtime_error("Direct argument transport exceeds limit");
                    }
                }
                auto& row = result.values[name];
                if ((!row.empty() && kind != "repeat") || value.empty())
                {
                    throw std::runtime_error("empty or duplicate Direct option: " + name);
                }
                row.push_back(std::move(value));
            }
            if (result.elf.empty())
            {
                throw std::runtime_error("Direct preparation requires an ELF");
            }
            return result;
        }
    }

    t_json direct_preparation_plan(const std::filesystem::path& workspace, std::string_view tool,
                                  std::span<const std::string> arguments)
    {
        const auto parsed = parse_preparation_arguments(tool, arguments);
        const bool boot = tool == tools[0];
        const auto root = std::filesystem::canonical(workspace);
        const auto value = [&](const char* name, const char* fallback = "")
        {
            const auto found = parsed.values.find(name);
            return found == parsed.values.end() ? std::string(fallback) : found->second.front();
        };
        const auto flag = [&](const char* name) { return parsed.flags.contains(name); };
        const auto number = [&](const char* name, const char* fallback, std::uint32_t min, std::uint32_t max)
        {
            return bounded_number(value(name, fallback), min, max, name);
        };
        const auto elf = input_path(root, parsed.elf);
        (void)digest_regular_file(elf);
        const auto disc_raw = value("--disc-folder");
        if (disc_raw.empty() || !value("--disc-image").empty())
        {
            throw std::runtime_error("native Direct preparation currently requires an extracted disc folder");
        }
        const auto disc = input_path(root, disc_raw);
        if (resolve_boot_elf(disc) != elf)
        {
            throw std::runtime_error("Direct ELF is not the selected disc BOOT2");
        }
        const auto layout = inspect_game_layout(root, elf);
        const auto work_raw = value("--work-dir");
        if (!work_raw.empty() && output_path(root, work_raw) != layout.ee)
        {
            throw std::runtime_error("native Direct preparation requires the canonical EE work directory");
        }
        const auto build = output_path(root, value("--build-dir", "build"));
        const auto configuration = value("--config", "Release");
        if (configuration != "Release" && configuration != "Debug" &&
            configuration != "RelWithDebInfo" && configuration != "MinSizeRel")
        {
            throw std::runtime_error("invalid Direct build configuration");
        }
        const auto functions = value("--functions", "entry");
        if (functions != "all")
        {
            throw std::runtime_error("native Direct preparation currently requires --functions=all");
        }
        if (flag("--replay-after-expand") || flag("--live-full-relink") || flag("--pdb") ||
            !value("--extra-functions").empty() || !value("--driver").empty())
        {
            throw std::runtime_error("unsupported native Direct compilation or expansion mode");
        }
        const bool reuse = flag("--no-recompile");
        const bool relink = flag("--relink-existing");
        const bool link_only = flag("--link-only");
        if (reuse && relink)
        {
            throw std::runtime_error("no-recompile and relink-existing are mutually exclusive");
        }
        const auto profile = number("--emit-opt", "0", 0, 5);
        const auto workers = number("--emit-jobs", "2", 1, 32);
        const auto seconds = number("--timeout-seconds", "10", 1, 3600);
        const auto dispatches = number("--max-dispatches", "10000", 1,
            std::numeric_limits<std::uint32_t>::max());
        const auto expansion_dispatches = boot && parsed.values.contains("--max-expansion-dispatches") ?
            number("--max-expansion-dispatches", "", 1, std::numeric_limits<std::uint32_t>::max()) : dispatches;
        const auto replay_dispatches = boot && parsed.values.contains("--max-replay-dispatches") ?
            number("--max-replay-dispatches", "", 1, std::numeric_limits<std::uint32_t>::max()) : dispatches;
        const auto expansion_passes = boot ? number("--expansion-passes", "2", 1, 64) : 0u;
        const auto miss_budget = boot ? number("--expansion-per-pass", "128", 1, 128) :
            number("--auto-expand", "0", 0, 128);
        const auto table_budget = number("--auto-expand-table", "24", 0, 128);
        if (link_only && miss_budget != 0)
        {
            throw std::runtime_error("link-only cannot expand guest functions");
        }
        const auto loop = number("--loop-budget", "0", 0, std::numeric_limits<std::uint32_t>::max());
        const auto yields = number("--loop-yield-resumes", "0", 0, std::numeric_limits<std::uint32_t>::max());
        const auto sif = number("--sif-poll-limit", "0", 0, std::numeric_limits<std::uint32_t>::max());
        if (yields != 0 && loop == 0)
        {
            throw std::runtime_error("loop-yield-resumes requires a positive loop budget");
        }
        const auto clock = value("--ee-clock", "reference-compat");
        if (clock != "reference-compat" && clock != "off")
        {
            throw std::runtime_error("invalid Direct EE clock");
        }
        const bool window = flag("--gs-webgpu-window");
        const bool quick = flag("--quick-probe");
        const bool snapshots = parsed.values.contains("--gs-snapshot") ||
            parsed.values.contains("--gs-upload-snapshot") || parsed.values.contains("--gs-webgpu-snapshot");
        if (quick && (window || snapshots))
        {
            throw std::runtime_error("Quick probe cannot produce graphical output");
        }
        if (boot && !value("--disc-root").empty() && input_path(root, value("--disc-root")) != disc)
        {
            throw std::runtime_error("native Direct catalog root must match the disc folder");
        }
        const auto automatic_irx = parsed.values.find("--iop-auto-irx");
        const bool catalogue_enabled = boot && !flag("--no-iop-catalog");
        if (automatic_irx != parsed.values.end() && (!catalogue_enabled ||
            parsed.values.contains("--iop-irx") || parsed.values.contains("--iop-irx-list")))
        {
            throw std::runtime_error("automatic IRX selection requires catalogue discovery and no manual IRX list");
        }
        t_json catalogue = nullptr;
        std::string catalogue_error;
        if (catalogue_enabled)
        {
            try
            {
                catalogue = inspect_iop_catalogue(elf, disc);
            }
            catch (const std::exception& error)
            {
                // Diagnostic discovery alone must not prevent boot. An
                // explicit bootstrap request, however, requires resolution.
                if (automatic_irx != parsed.values.end())
                {
                    throw;
                }
                catalogue_error = error.what();
            }
        }
        std::vector<std::filesystem::path> irx;
        const auto list = value("--iop-irx-list");
        const auto explicit_irx = parsed.values.find("--iop-irx");
        if (!list.empty())
        {
            if (explicit_irx != parsed.values.end())
            {
                throw std::runtime_error("explicit IRX and IRX list are mutually exclusive");
            }
            irx = read_irx_list(input_path(root, list));
        }
        else if (explicit_irx != parsed.values.end())
        {
            if (explicit_irx->second.size() > 32u)
            {
                throw std::runtime_error("maximum 32 IOP IRX modules");
            }
            for (const auto& item : explicit_irx->second)
            {
                const auto path = input_path(root, item);
                (void)digest_regular_file(path);
                irx.push_back(path);
            }
        }
        if (automatic_irx != parsed.values.end())
        {
            for (const auto& item : select_iop_bootstrap(catalogue, automatic_irx->second))
            {
                const auto path = from_text(json_text(item));
                (void)digest_regular_file(path);
                irx.push_back(path);
            }
        }
        const auto quantum = number("--iop-quantum", "256", 1, 65536);
        if (flag("--iop-start-all") && irx.empty())
        {
            throw std::runtime_error("IOP start-all requires IRX modules");
        }
        std::vector<std::string> common{"--loop-budget=" + std::to_string(loop),
            "--loop-yield-resumes=" + std::to_string(yields), "--ee-clock=" + clock,
            "--sif-poll-limit=" + std::to_string(sif), "--disc-folder=" + path_text(disc)};
        for (const auto& item : irx)
        {
            common.push_back("--iop-irx=" + path_text(item));
        }
        if (!irx.empty())
        {
            common.push_back("--iop-quantum=" + std::to_string(quantum));
            if (flag("--iop-start-all"))
            {
                common.emplace_back("--iop-start-all");
            }
        }
        for (const char* name : {"--hle-startup", "--kseg-ram"})
        {
            if (flag(name))
            {
                common.emplace_back(name);
            }
        }
        for (const char* name : {"--entry", "--stack", "--trace-entry", "--watch-word",
                                 "--trace-v0", "--trace-store", "--trace-instructions-window"})
        {
            if (parsed.values.contains(name))
            {
                // The underlying native runner retains address and interval
                // validation. Do not reinterpret literal guest addresses.
                common.push_back(std::string(name) + "=" + value(name));
            }
        }
        if (parsed.values.contains("--trace-instructions-window") &&
            !parsed.values.contains("--trace-instructions"))
        {
            throw std::runtime_error("instruction window requires an instruction trace");
        }
        if (parsed.values.contains("--kernel-ram"))
        {
            if (!flag("--kseg-ram"))
            {
                throw std::runtime_error("kernel RAM requires KSEG RAM");
            }
            const auto path = input_path(root, value("--kernel-ram"));
            if (digest_regular_file(path).size != 0x80000u)
            {
                throw std::runtime_error("kernel RAM must be exactly 512 KiB");
            }
            std::ifstream stream(path, std::ios::binary);
            char signature[4]{};
            if (!stream.read(signature, sizeof(signature)) ||
                (signature[0] == 'P' && signature[1] == 'K' &&
                 ((signature[2] == 3 && signature[3] == 4) ||
                  (signature[2] == 5 && signature[3] == 6) ||
                  (signature[2] == 7 && signature[3] == 8))))
            {
                throw std::runtime_error("kernel RAM must be raw bytes, not a ZIP archive");
            }
            common.push_back("--kernel-ram=" + path_text(path));
        }
        t_json outputs = t_json::object();
        std::set<std::filesystem::path> output_files;
        const auto append_output = [&](const char* name, const std::string& raw)
        {
            const auto path = (root / expand_current_user_path(raw)).lexically_normal();
            if (raw.empty() || std::filesystem::weakly_canonical(path) != path ||
                std::filesystem::is_symlink(std::filesystem::symlink_status(path)))
            {
                throw std::runtime_error("redirected or empty Direct diagnostic output");
            }
            // Preparation plans never permit diagnostic output into generated
            // guest caches. Execution must revalidate before opening anything.
            const auto relative = path.lexically_relative(root / "generated");
            if (path == elf || path == disc || path == root ||
                (!relative.empty() && *relative.begin() != "..") ||
                !output_files.insert(path).second ||
                std::filesystem::is_directory(path))
            {
                throw std::runtime_error("unsafe or overlapping Direct output");
            }
            outputs[name] = path_text(path);
        };
        for (const char* name : {"--report", "--trace-instructions", "--gs-snapshot",
                                 "--gs-upload-snapshot", "--gs-webgpu-snapshot"})
        {
            if (parsed.values.contains(name))
            {
                append_output(name, value(name));
            }
        }
        if (boot && !outputs.contains("--report"))
        {
            append_output("--report", path_text(layout.runtime / (quick ? "quick-probe.json" : "first-boot.json")));
        }
        const auto final_budget = boot ?
            (window || parsed.values.contains("--gs-webgpu-snapshot") ? miss_budget : 0u) : miss_budget;
        auto final_args = common;
        final_args.insert(final_args.begin(), "--max-dispatches=" + std::to_string(replay_dispatches));
        if (boot || flag("--trace"))
        {
            final_args.emplace_back("--trace");
        }
        if (flag("--memcard-discard-writes") || final_budget != 0)
        {
            final_args.emplace_back("--memcard-discard-writes");
        }
        for (const char* name : {"--trace-instructions", "--report", "--gs-snapshot",
                                 "--gs-upload-snapshot", "--gs-webgpu-snapshot"})
        {
            if (outputs.contains(name))
            {
                final_args.push_back(std::string(name) + "=" + json_text(outputs.at(name)));
            }
        }
        if (window)
        {
            final_args.emplace_back("--gs-webgpu-window");
            if (parsed.values.contains("--speed-percent"))
            {
                final_args.push_back("--speed-percent=" +
                    std::to_string(number("--speed-percent", "", 0, 1000)));
            }
        }
        auto expansion_args = common;
        expansion_args.insert(expansion_args.begin(), "--max-dispatches=" + std::to_string(expansion_dispatches));
        if (boot)
        {
            expansion_args.emplace_back("--memcard-discard-writes");
            for (const char* name : {"--trace-instructions", "--report"})
            {
                if (outputs.contains(name))
                {
                    expansion_args.push_back(std::string(name) + "=" + json_text(outputs.at(name)));
                }
            }
        }
        t_json pending = t_json::array();
        return t_json{{"schema", "ps2-native-direct-preparation-plan-v1"}, {"tool", tool},
            {"workspace", path_text(root)}, {"elf", path_text(elf)}, {"disc", path_text(disc)},
            {"work", path_text(layout.ee)}, {"build", path_text(build)}, {"configuration", configuration},
            {"profile", profile}, {"workers", workers}, {"timeout_ms", seconds * 1000u},
            {"max_dispatches", replay_dispatches}, {"expansion_dispatches", expansion_dispatches},
            {"no_recompile", reuse}, {"relink_existing", relink}, {"link_only", link_only},
            {"quick_probe", quick}, {"expansion_passes", expansion_passes}, {"miss_budget", miss_budget},
            {"final_miss_budget", final_budget}, {"auto_expand_table", table_budget},
            {"expansion_arguments", boot ? t_json(expansion_args) : t_json::array()},
            {"final_arguments", quick || link_only ? t_json::array() : t_json(final_args)},
            {"outputs", outputs}, {"pending", pending}, {"runtime_launch_allowed", false},
            {"iop_catalogue_enabled", catalogue_enabled}, {"iop_catalogue", catalogue},
            {"iop_catalogue_error", catalogue_error}};
    }
}
