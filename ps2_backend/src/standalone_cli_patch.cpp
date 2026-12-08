#include "standalone_cli_detail.h"
#include "ps2_backend/disc.h"
#include "ps2_backend/layout.h"
#include "ps2_backend/pnach.h"
#include "ps2_backend/catalogue.h"
#include "ps2_backend/options.h"
#include "ps2_backend/projection.h"

#include <charconv>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace ps2_backend::standalone_cli_detail
{
    int launcher_catalogue(t_cli_char** argv)
    {
        const auto elf = ps2_backend::resolve_boot_elf(argv[2]);
        const auto catalogue = ps2_backend::inspect_catalogue(elf,
            std::filesystem::absolute(argv[3]).lexically_normal());
        if (!catalogue)
        {
            throw std::runtime_error("no matching PNACH");
        }
        std::cout << ps2_backend::catalogue_transport(*catalogue);
        return std::cout ? 0 : 1;
    }

    int projection_report(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        const auto data = ps2_backend::read_elf_bytes(argv[2]);
        const auto patch = ps2_backend::read_pnach(argv[3]);
        std::vector<std::string> names;
        std::vector<std::string> ram;
        if (command == "projection-report")
        {
            const auto mode = utf8_argument(argv[4]);
            if (mode != "audit" && mode != "normalized-audit" &&
                mode != "project" && mode != "normalized-project")
            {
                throw std::runtime_error("invalid projection report mode");
            }
            for (int i = 5; i < argc; ++i)
            {
                names.push_back(utf8_argument(argv[i]));
            }
            std::cout << ps2_backend::projection_report_json(data, patch, names,
                mode.starts_with("normalized-"), mode.ends_with("project")) << '\n';
        }
        else
        {
            bool separator = false;
            for (int i = 4; i < argc; ++i)
            {
                auto name = utf8_argument(argv[i]);
                if (name == "--")
                {
                    if (separator)
                    {
                        throw std::runtime_error("duplicate partition separator");
                    }
                    separator = true;
                }
                else
                {
                    (separator ? ram : names).push_back(std::move(name));
                }
            }
            if (!separator)
            {
                throw std::runtime_error("partition requires -- separator");
            }
            std::cout << ps2_backend::partition_json(
                ps2_backend::partition_mixed_selection(data, patch, names, ram)) << '\n';
        }
        return std::cout ? 0 : 1;
    }

    int projection(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        std::vector<std::string> names;
        for (int i = 4; i < argc; ++i)
        {
            names.push_back(utf8_argument(argv[i]));
        }
        if (command == "catalogue" || command == "catalogue-preview")
        {
            const auto catalogue = ps2_backend::inspect_catalogue(argv[2], argv[3]);
            if (command == "catalogue")
            {
                std::cout << (catalogue ? ps2_backend::catalogue_json(*catalogue) : "null") << '\n';
            }
            else
            {
                if (!catalogue)
                {
                    throw std::runtime_error("no matching PNACH");
                }
                std::cout << ps2_backend::preview_json(ps2_backend::preview_selection(*catalogue, names)) << '\n';
            }
        }
        else
        {
            const auto data = ps2_backend::read_elf_bytes(argv[2]);
            const auto patch = ps2_backend::read_pnach(argv[3]);
            const auto writes = ps2_backend::select_groups(patch, names);
            std::cout << (command == "projection" ?
                ps2_backend::projection_json(ps2_backend::analyze_projection(data, writes)) :
                ps2_backend::normalized_json(ps2_backend::normalize_executable_writes(data, writes))) << '\n';
        }
        return std::cout ? 0 : 1;
    }

    int pnach(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        const auto patch = ps2_backend::read_pnach(argv[2]);
        if (command == "pnach")
        {
            std::cout << ps2_backend::patch_json(patch) << '\n';
        }
        else
        {
            std::vector<std::string> names;
            for (int i = 3; i < argc; ++i)
            {
                names.push_back(utf8_argument(argv[i]));
            }
            std::cout << ps2_backend::patch_writes_json(ps2_backend::select_groups(patch, names)) << '\n';
        }
        return std::cout ? 0 : 1;
    }

    int find_pnach(t_cli_char** argv)
    {
        const auto path = ps2_backend::discover_pnach(argv[2], utf8_argument(argv[3]));
        if (path)
        {
            const auto value = path->u8string();
            std::cout << ps2_backend::json_string(std::string_view(
                reinterpret_cast<const char*>(value.data()), value.size())) << '\n';
        }
        else
        {
            std::cout << "null\n";
        }
        return std::cout ? 0 : 1;
    }

    int identity(t_cli_char** argv)
    {
        std::cout << ps2_backend::identity_json(ps2_backend::game_identity(argv[2]));
        return std::cout ? 0 : 1;
    }

    int layout(int argc, t_cli_char** argv)
    {
        const auto workspace = argc == 4 ? std::filesystem::path(argv[3]) :
            std::filesystem::current_path();
        std::cout << ps2_backend::inspect_game_layout(workspace, argv[2]).identity.key << '\n';
        return std::cout ? 0 : 1;
    }

    int resolve_boot(int argc, t_cli_char** argv)
    {
        const auto path = ps2_backend::resolve_boot_elf(
            argc == 3 ? std::filesystem::path(argv[2]) : std::filesystem::path("PS2_GAME"));
        const auto utf8 = path.u8string();
        std::cout.write(reinterpret_cast<const char*>(utf8.data()),
                        static_cast<std::streamsize>(utf8.size()));
        std::cout << '\n';
        return std::cout ? 0 : 1;
    }
}
