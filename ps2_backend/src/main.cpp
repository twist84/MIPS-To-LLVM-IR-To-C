#include "ps2_backend/disc.h"

#include <exception>
#include <iostream>
#include <string_view>

namespace
{
    template <typename Char>
    int run(int argc, Char** argv)
    {
        const auto command = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
        if (command == "--help")
        {
            std::cout << "Usage: ps2_backend_cli resolve-boot [disc-directory]\n";
            return 0;
        }
        if (command != "resolve-boot" || argc > 3)
        {
            std::cerr << "Usage: ps2_backend_cli resolve-boot [disc-directory]\n";
            return 2;
        }
        try
        {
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
            std::cerr << "PS2 boot resolution failed: " << error.what() << '\n';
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
