#include "standalone_cli_detail.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/provenance.h"
#include "ps2_backend/link_plan.h"
#include "ps2_backend/options.h"

#include <charconv>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace ps2_backend::standalone_cli_detail
{
    int create_backup(const std::filesystem::path& command, t_cli_char** argv)
    {
        const auto inventory = command == "create-ir-backup" ?
            ps2_backend::create_ir_backup(argv[2], argv[3]) :
            ps2_backend::stage_ir_backup(argv[2], argv[3]);
        std::cout << inventory.dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int inspect_backup(const std::filesystem::path& command, t_cli_char** argv)
    {
        const auto inventory = command == "plan-ir-backup" ?
            ps2_backend::plan_ir_backup(argv[2]) : ps2_backend::verify_ir_backup(argv[2]);
        std::cout << inventory.dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int link_plan(t_cli_char** argv)
    {
        std::cout << ps2_backend::plan_data_link(argv[2], argv[3], utf8_argument(argv[4]),
            argv[5], argv[6], argv[7]).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int translation(const std::filesystem::path& command, t_cli_char** argv)
    {
        const auto mode = utf8_argument(argv[6]);
        if (mode != "0" && mode != "1")
        {
            throw std::runtime_error("certificate mode must be 0 or 1");
        }
        const auto sources = ps2_backend::translation_sources(
            argv[2], argv[3], argv[4], argv[5], mode == "1");
        if (command == "source-fingerprints")
        {
            const ps2_backend::t_json result{{"host", sources.host.current},
                {"guest", sources.guest.current}, {"host_legacy", sources.host.legacy},
                {"guest_legacy", sources.guest.legacy}};
            std::cout << result.dump() << '\n';
        }
        else
        {
            const auto profile = utf8_argument(argv[10]);
            if (profile.size() != 1 || profile.front() < '0' || profile.front() > '5')
            {
                throw std::runtime_error("invalid emit profile");
            }
            std::cout << ps2_backend::verify_translation_cache(argv[7], argv[8], argv[9],
                sources, static_cast<unsigned>(profile.front() - '0')).dump() << '\n';
        }
        return std::cout ? 0 : 1;
    }

    int verify_matched(t_cli_char** argv)
    {
        std::cout << ps2_backend::matched_inventory_json(
            ps2_backend::verify_matched_generation(argv[2])) << '\n';
        return std::cout ? 0 : 1;
    }

    int verify_artifact_inventory(t_cli_char** argv)
    {
        std::cout << ps2_backend::verify_artifact_inventory(argv[2], argv[3],
            utf8_argument(argv[4])).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int artifact_inventory(t_cli_char** argv)
    {
        const auto mode = utf8_argument(argv[3]);
        if (mode != "all" && mode != "ir")
        {
            throw std::runtime_error("expected artifact inventory mode all or ir");
        }
        std::cout << ps2_backend::inspect_artifact_inventory(argv[2], mode == "ir").dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int verify_inventory(t_cli_char** argv)
    {
        const auto manifest = ps2_backend::read_manifest(argv[3]);
        ps2_backend::t_options expected;
        for (const auto& [name, hash] : ps2_backend::json_object(manifest))
        {
            expected.emplace(name, ps2_backend::json_text(hash));
        }
        std::cout << ps2_backend::options_json(ps2_backend::verify_module_inventory(argv[2], expected)) << '\n';
        return std::cout ? 0 : 1;
    }
}
