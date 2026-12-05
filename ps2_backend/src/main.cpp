#include "ps2_backend/disc.h"
#include "ps2_backend/layout.h"

#include <exception>
#include <iostream>
#include <string_view>

namespace
{
    template <typename Char>
    int run(int argc, Char** argv)
    {
        const auto command = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
        constexpr const char* usage = "Usage: ps2_backend_cli resolve-boot [disc-directory]\n"
            "       ps2_backend_cli identity ELF\n"
            "       ps2_backend_cli layout ELF [workspace]\n";
        if (command == "--help")
        {
            std::cout << usage;
            return 0;
        }
        if (!((command == "resolve-boot" && argc <= 3) ||
              (command == "identity" && argc == 3) || (command == "layout" && (argc == 3 || argc == 4))))
        {
            std::cerr << usage;
            return 2;
        }
        try
        {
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
