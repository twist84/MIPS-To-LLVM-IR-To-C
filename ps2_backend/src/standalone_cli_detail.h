#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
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
}
