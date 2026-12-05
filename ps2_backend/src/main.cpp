#include "ps2_backend/disc.h"
#include "ps2_backend/layout.h"
#include "ps2_backend/options.h"

#include <exception>
#include <iostream>
#include <string_view>
#include <type_traits>

namespace
{
    template <typename Char>
    std::string utf8_argument(const Char* value)
    {
        // On Windows wmain supplies UTF-16. No shell parsing or locale
        // conversions are applied to the already separated arguments.
        if constexpr (std::is_same_v<Char, wchar_t>)
        {
            const auto utf8 = std::filesystem::path(value).u8string();
            return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
        }
        else
        {
            return value;
        }
    }

    template <typename Char>
    int run(int argc, Char** argv)
    {
        const auto command = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
        constexpr const char* usage = "Usage: ps2_backend_cli resolve-boot [disc-directory]\n"
            "       ps2_backend_cli identity ELF\n"
            "       ps2_backend_cli layout ELF [workspace]\n"
            "       ps2_backend_cli runtime-options|session-core [key=value ...]\n"
            "       ps2_backend_cli toggle-fields|pad-script VALUE\n";
        if (command == "--help")
        {
            std::cout << usage;
            return 0;
        }
        if (!((command == "resolve-boot" && argc <= 3) ||
              (command == "identity" && argc == 3) || (command == "layout" && (argc == 3 || argc == 4)) ||
              command == "runtime-options" || command == "session-core" ||
              ((command == "toggle-fields" || command == "pad-script") && argc == 3)))
        {
            std::cerr << usage;
            return 2;
        }
        try
        {
            if (command == "runtime-options" || command == "session-core")
            {
                std::vector<std::string> args;
                for (int i = 2; i < argc; ++i)
                {
                    args.push_back(utf8_argument(argv[i]));
                }
                const auto options = ps2_backend::parse_runtime_options(args);
                std::cout << (command == "runtime-options" ? ps2_backend::options_json(options) :
                    ps2_backend::session_options_json(ps2_backend::plan_session_core(options))) << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "toggle-fields")
            {
                const auto fields = ps2_backend::parse_hybrid_fields(utf8_argument(argv[2]));
                std::cout << '[';
                for (std::size_t i = 0; i < fields.size(); ++i)
                {
                    std::cout << (i == 0 ? "" : ",") << fields[i];
                }
                std::cout << "]\n";
                return std::cout ? 0 : 1;
            }
            if (command == "pad-script")
            {
                std::cout << ps2_backend::options_json({{"script", ps2_backend::validate_pad_script(
                    utf8_argument(argv[2]))}}) << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "identity")
            {
                std::cout << ps2_backend::identity_json(ps2_backend::game_identity(argv[2]));
                return std::cout ? 0 : 1;
            }
            if (command == "layout")
            {
                const auto workspace = argc == 4 ? std::filesystem::path(argv[3]) :
                    std::filesystem::current_path();
                std::cout << ps2_backend::inspect_game_layout(workspace, argv[2]).identity.key << '\n';
                return std::cout ? 0 : 1;
            }
            const auto path = ps2_backend::resolve_boot_elf(
                argc == 3 ? std::filesystem::path(argv[2]) : std::filesystem::path("PS2_GAME"));
            const auto utf8 = path.u8string();
            std::cout.write(reinterpret_cast<const char*>(utf8.data()),
                            static_cast<std::streamsize>(utf8.size()));
            std::cout << '\n';
            return std::cout ? 0 : 1;
        }
        catch (const std::exception& error)
        {
            std::cerr << "PS2 backend refused: " << error.what() << '\n';
            return 1;
        }
    }
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    return run(argc, argv);
}
