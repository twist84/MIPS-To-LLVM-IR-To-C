#include "native_cli_detail.h"
#include "ps2_backend/native_emit.h"
#include "ps2_backend/file_lock.h"
#include "ps2_backend/live_miss.h"
#include "ps2_backend/append_publication.h"
#include "ps2_backend/inventory.h"

#include <charconv>
#include <iostream>
#include <optional>
#include <string_view>

namespace ps2_backend::native_cli_detail
{
    int prepare_disc(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        const bool configured = command == "prepare-disc-config";
        const int offset = configured ? 1 : 0;
        const auto mode = argc == 12 + offset ?
            argument_text(argv[11 + offset]) : std::string("prepare");
        const bool existing = mode == "existing" || mode == "reuse" || mode == "relink";
        const bool recover = mode == "recover";
        if (mode != "prepare" && !existing && !recover)
        {
            throw std::runtime_error("invalid maintenance preparation mode");
        }
        // The existing locked preparation engine owns every source,
        // profile, generation and recovery decision. Never defer
        // authentication in a standalone maintenance operation.
        const auto workspace = configured ? std::filesystem::canonical(argv[2]) :
            std::filesystem::path(argv[2]);
        const auto recompiler = configured ? ps2_backend::direct_build_recompiler(
            build_selection(workspace, argv[4], argv[5])) : std::filesystem::path(argv[4]);
        std::cout << ps2_backend::prepare_disc_generation(workspace, argv[3], recompiler,
            argv[5 + offset], argv[6 + offset], argv[7 + offset],
            std::filesystem::canonical(argv[0]),
            parse_number(argv[8 + offset], e_numeric_limit::profile), parse_number(argv[9 + offset], e_numeric_limit::workers),
            parse_number(argv[10 + offset], e_numeric_limit::timeout_ms), false, existing || recover, recover,
            mode == "relink", mode == "reuse", false).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int prepare_generation(t_cli_char** argv)
    {
        const ps2_backend::c_file_lock lock(ps2_backend::shared_ir_lock_path(argv[3]));
        std::cout << ps2_backend::prepare_native_generation(argv[2], argv[3], argv[4],
            argv[5], argv[6], argv[7], std::filesystem::canonical(argv[0]),
            argv[8], parse_number(argv[9], e_numeric_limit::profile), parse_number(argv[10], e_numeric_limit::workers)).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int activate_generation(int argc, t_cli_char** argv)
    {
        std::optional<ps2_backend::s_previous_batch> candidate;
        if (argc == 12)
        {
            const auto hash = std::filesystem::path(argv[11]).u8string();
            candidate = ps2_backend::s_previous_batch{argv[10],
                std::string(reinterpret_cast<const char*>(hash.data()), hash.size())};
        }
        std::cout << ps2_backend::select_native_generation(argv[2], argv[3], argv[4],
            argv[5], argv[6], argv[7], std::filesystem::canonical(argv[0]),
            argv[8], parse_number(argv[9], e_numeric_limit::profile), candidate).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int reconstruct_ir_backup(t_cli_char** argv)
    {
        std::cout << ps2_backend::reconstruct_ir_backup(argv[2], argv[3], argv[4],
            argv[5], argv[6], argument_text(argv[7]), argument_text(argv[8]), argv[9],
            parse_number(argv[10], e_numeric_limit::timeout_ms)).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int reconstruct_known_ir(t_cli_char** argv)
    {
        const auto hash = std::filesystem::path(argv[7]).u8string();
        std::cout << ps2_backend::reconstruct_known_ir(argv[2], argv[3], argv[4], argv[5], argv[6],
            std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size()),
            argv[8], parse_number(argv[9], e_numeric_limit::timeout_ms)).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int recover_append(t_cli_char** argv)
    {
        const ps2_backend::c_file_lock lock(ps2_backend::shared_ir_lock_path(argv[3]));
        const auto hash = std::filesystem::path(argv[7]).u8string();
        std::cout << ps2_backend::recover_live_append(argv[2], argv[3], argv[4], argv[5], argv[6],
            std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size())).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int stage_miss(t_cli_char** argv)
    {
        const ps2_backend::c_file_lock lock(ps2_backend::shared_ir_lock_path(argv[3]));
        const auto raw = std::filesystem::path(argv[8]).u8string();
        auto value = std::string_view(reinterpret_cast<const char*>(raw.data()), raw.size());
        int base = 10;
        if (value.starts_with("0x") || value.starts_with("0X"))
        {
            value.remove_prefix(2);
            base = 16;
        }
        std::uint32_t pc{};
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), pc, base);
        if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
        {
            throw std::runtime_error("invalid cache miss PC");
        }
        std::cout << ps2_backend::stage_live_miss(argv[2], argv[3], argv[4],
            argv[5], argv[6], argv[7], pc).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int link_miss(t_cli_char** argv)
    {
        const auto hash = std::filesystem::path(argv[11]).u8string();
        std::cout << ps2_backend::link_staged_miss(argv[2], argv[3], argv[4], argv[5],
            argv[6], argv[7], std::filesystem::canonical(argv[0]), argv[8],
            parse_number(argv[9], e_numeric_limit::profile), argv[10],
            std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size()),
            argv[12], parse_number(argv[13], e_numeric_limit::workers)).dump() << '\n';
        return std::cout ? 0 : 1;
    }
}
