#include "archive_detail.h"
#include "backend_path_detail.h"

#include <charconv>
#include <exception>
#include <iostream>

namespace
{
    using namespace ps2_backend::archive_detail;

    template<typename Char>
    int run(int argc, Char** argv)
    {
        try
        {
            const auto command = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
            constexpr auto usage =
                "Usage: ps2_backend_archive_cli stage-ir-archive ARCHIVE SHA256 FRESH_DIRECTORY\n"
                "       ps2_backend_archive_cli create-ir-archive BACKUP zip|7z LEVEL FRESH_DIRECTORY\n"
                "       ps2_backend_archive_cli runtime-archive ARCHIVE SHA256 FRESH_SCRATCH [FIRST_DISPATCH LAST_DISPATCH]\n";
            const auto ascii = [](const Char* arg)
            {
                return ps2_backend::backend_detail::generic_path_utf8(std::filesystem::path(arg));
            };
            if (command == "--help")
            {
                std::cout << usage << archive_version_string() << '\n';
                return 0;
            }
            if (argc == 5 && command == "stage-ir-archive")
            {
                std::cout << stage_archive(argv[2], ascii(argv[3]), argv[4]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (argc == 6 && command == "create-ir-archive")
            {
                std::cout << create_archive(argv[2], ascii(argv[3]), ascii(argv[4]), argv[5]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if ((argc == 5 || argc == 7) && command == "runtime-archive")
            {
                const auto parse = [](const std::string& value)
                {
                    std::uint64_t result{};
                    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
                    require(parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size(),
                        "invalid dispatch window");
                    return result;
                };
                const auto first = argc == 7 ? parse(ascii(argv[5])) : 35000000u;
                const auto last = argc == 7 ? parse(ascii(argv[6])) : 39500000u;
                std::cout << observe_runtime_archive(argv[2], ascii(argv[3]), argv[4], first, last).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            std::cerr << usage;
            return 2;
        }
        catch (const std::exception& error)
        {
            std::cerr << "PS2 archive refused: " << error.what() << '\n';
            return 1;
        }
    }
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    return run(argc, argv);
}
#else
int main(int argc, char** argv)
{
    return run(argc, argv);
}
#endif
