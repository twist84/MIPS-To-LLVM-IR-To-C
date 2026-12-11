#include "native_cli_detail.h"
#include "ps2_backend/native_emit.h"
#include "ps2_backend/native_iop.h"
#include "ps2_backend/native_vu1.h"

#include <iostream>
#include <optional>
#include <string_view>

namespace ps2_backend::native_cli_detail
{
    int build_vu1_static(int argc, t_cli_char** argv)
    {
        std::uint32_t register_pilots = 0u;
        if (argc == 7)
        {
            if (argument_text(argv[6]) != "--register-pilots=256")
            {
                throw std::runtime_error("unsupported native VU1 register pilots");
            }
            register_pilots = 256u;
        }
        std::cout << ps2_backend::build_native_vu1_static(argv[2], argv[3], argv[4], argv[5],
            register_pilots).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int build_iop_aot(t_cli_char** argv)
    {
        std::cout << ps2_backend::build_native_iop(argv[2], argv[3], argv[4], argv[5]).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int native_target()
    {
        std::cout << ps2_backend::native_target_identity().dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int verify_ir(t_cli_char** argv)
    {
        std::cout << ps2_backend::verify_native_ir(argv[2]).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int emit_one(t_cli_char** argv)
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

    int emit_batch(int argc, t_cli_char** argv)
    {
        std::optional<ps2_backend::s_previous_batch> previous;
        if (argc == 8)
        {
            const auto hash = std::filesystem::path(argv[7]).u8string();
            previous = ps2_backend::s_previous_batch{argv[6],
                std::string(reinterpret_cast<const char*>(hash.data()), hash.size())};
        }
        std::cout << ps2_backend::emit_native_batch(argv[2], argv[3],
            std::filesystem::canonical(argv[0]), parse_number(argv[4], e_numeric_limit::profile),
            parse_number(argv[5], e_numeric_limit::workers), previous).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int link_batch(int argc, t_cli_char** argv)
    {
        const auto hash = std::filesystem::path(argv[4]).u8string();
        std::optional<ps2_backend::s_previous_batch> previous;
        if (argc == 10)
        {
            const auto old_hash = std::filesystem::path(argv[9]).u8string();
            previous = ps2_backend::s_previous_batch{argv[8],
                std::string(reinterpret_cast<const char*>(old_hash.data()), old_hash.size())};
        }
        std::cout << ps2_backend::execute_data_link(argv[2], argv[3],
            std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size()),
            argv[5], argv[6], argv[7], previous).dump() << '\n';
        return std::cout ? 0 : 1;
    }
}
