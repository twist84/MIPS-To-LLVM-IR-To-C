#include "ps2_backend/native_emit.h"

#include <exception>
#include <iostream>
#include <stdexcept>

namespace
{
    template <typename Char>
    int run(int argc, Char** argv)
    {
        try
        {
            const auto command = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
            if (command == "native-target" && argc == 2)
            {
                std::cout << ps2_backend::native_target_identity().dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "emit-one" && argc == 5)
            {
                const std::filesystem::path profile(argv[4]);
                const auto text = profile.native();
                if (text.size() != 1 || text.front() < '0' || text.front() > '5')
                {
                    throw std::runtime_error("emit profile must be 0-5");
                }
                std::cout << ps2_backend::emit_native_module(argv[2], argv[3],
                    static_cast<unsigned>(text.front() - '0')).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            std::cerr << "Usage: ps2_backend_llvm_cli native-target\n"
                "       ps2_backend_llvm_cli emit-one INPUT.ll FRESH_DIRECTORY PROFILE\n";
            return command == "--help" ? 0 : 2;
        }
        catch (const std::exception& error)
        {
            std::cerr << "Native LLVM emission refused: " << error.what() << '\n';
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
