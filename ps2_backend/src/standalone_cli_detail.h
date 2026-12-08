#pragma once

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

namespace ps2_backend::standalone_cli_detail
{
#ifdef _WIN32
    using t_cli_char = wchar_t;
#else
    using t_cli_char = char;
#endif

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

    inline std::uint64_t parse_decimal(std::string_view value, const char* message)
    {
        std::uint64_t result{};
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
        {
            throw std::runtime_error(message);
        }
        return result;
    }

    int table_siblings(t_cli_char** argv);
    int ir_object_audit(int argc, std::size_t rank_limit, t_cli_char** argv);
    int ir_overlap(int argc, std::size_t rank_limit, t_cli_char** argv);
    int stopped_report(t_cli_char** argv);
    int runtime_diagnostic(const std::filesystem::path& command, int argc, t_cli_char** argv);
    int runtime_observation(t_cli_char** argv);
    int ir_diagnostics(t_cli_char** argv);
    int vu0_trace_compare(t_cli_char** argv);
    int ee_instruction_trace(int argc, t_cli_char** argv);
    int m2_dispatch_trace(int argc, t_cli_char** argv);
    int vu1_worker_compare(t_cli_char** argv);
    int ee_pc_profile(const std::filesystem::path& command, int argc, t_cli_char** argv);
    int function_ownership(int argc, t_cli_char** argv);
    int binary_accounting(t_cli_char** argv);
    int vu1_capture_plan(t_cli_char** argv);
    int iop_capture_plan(t_cli_char** argv);
    int iop_loadfile(t_cli_char** argv);
    int iop_catalogue(const std::filesystem::path& command, int argc, t_cli_char** argv);

    int create_backup(const std::filesystem::path& command, t_cli_char** argv);
    int inspect_backup(const std::filesystem::path& command, t_cli_char** argv);
    int link_plan(t_cli_char** argv);
    int translation(const std::filesystem::path& command, t_cli_char** argv);
    int verify_matched(t_cli_char** argv);
    int verify_artifact_inventory(t_cli_char** argv);
    int artifact_inventory(t_cli_char** argv);
    int verify_inventory(t_cli_char** argv);
    int migrate_settings(const std::filesystem::path& command, t_cli_char** argv);
    int direct_help(t_cli_char** argv);
    int direct_preview(int argc, t_cli_char** argv);
    int direct_plan(int argc, t_cli_char** argv);
    int direct_runner(const std::filesystem::path& command, int argc, t_cli_char** argv);
    int direct_options(t_cli_char** argv);
    int direct_defaults(t_cli_char** argv);
    int supervise(t_cli_char** argv);
    int native_replay_plan(t_cli_char** argv);
    int session_plan(int argc, t_cli_char** argv);
    int runtime_options(const std::filesystem::path& command, int argc, t_cli_char** argv);
    int toggle_fields(t_cli_char** argv);
    int pad_script(t_cli_char** argv);
    int launcher_catalogue(t_cli_char** argv);
    int projection_report(const std::filesystem::path& command, int argc, t_cli_char** argv);
    int projection(const std::filesystem::path& command, int argc, t_cli_char** argv);
    int pnach(const std::filesystem::path& command, int argc, t_cli_char** argv);
    int find_pnach(t_cli_char** argv);
    int identity(t_cli_char** argv);
    int layout(int argc, t_cli_char** argv);
    int resolve_boot(int argc, t_cli_char** argv);
}
