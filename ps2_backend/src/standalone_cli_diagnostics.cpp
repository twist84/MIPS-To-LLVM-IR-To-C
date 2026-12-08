#include "standalone_cli_detail.h"
#include "ps2_backend/disc.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/pnach.h"
#include "ps2_backend/binary_accounting.h"
#include "ps2_backend/function_ownership.h"
#include "ps2_backend/ir_diagnostics.h"
#include "ps2_backend/ir_overlap.h"
#include "ps2_backend/object_audit.h"
#include "ps2_backend/runtime_report.h"
#include "ps2_backend/runtime_timing.h"
#include "ps2_backend/runtime_capture.h"
#include "ps2_backend/ee_pc_profile.h"
#include "ps2_backend/vu1_worker_profile.h"
#include "ps2_backend/m2_dispatch_trace.h"
#include "ps2_backend/ee_instruction_trace.h"
#include "ps2_backend/vu0_trace.h"
#include "ps2_backend/sibling_tables.h"
#include "ps2_backend/iop_catalogue.h"
#include "ps2_backend/iop_capture.h"
#include "ps2_backend/vu1_capture.h"

#include <charconv>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace ps2_backend::standalone_cli_detail
{
    int table_siblings(t_cli_char** argv)
    {
        const auto parse = [](std::string_view text)
        {
            std::uint32_t value{};
            int base = 10;
            if (text.starts_with("0x") || text.starts_with("0X"))
            {
                text.remove_prefix(2);
                base = 16;
            }
            const auto result = std::from_chars(text.data(), text.data() + text.size(), value, base);
            if (text.empty() || result.ec != std::errc{} || result.ptr != text.data() + text.size())
            {
                throw std::runtime_error("invalid table-sibling PC or limit");
            }
            return value;
        };
        const auto pc = parse(utf8_argument(argv[3]));
        const auto limit = parse(utf8_argument(argv[4]));
        const auto image = ps2_backend::read_elf_bytes(argv[2]);
        const ps2_backend::c_sibling_tables tables(image);
        std::cout << ps2_backend::t_json{{"pointer", tables.pointers(pc, limit)},
            {"guarded", tables.guarded(pc, limit)}}.dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int ir_object_audit(int argc, std::size_t rank_limit, t_cli_char** argv)
    {
        std::filesystem::path elf, library;
        if (argc >= 6)
        {
            if (std::filesystem::path(argv[4]) != "-")
            {
                elf = argv[4];
            }
            if (std::filesystem::path(argv[5]) != "-")
            {
                library = argv[5];
            }
        }
        ps2_backend::s_discovery_inputs inputs;
        if (argc >= 9)
        {
            inputs.metadata = argv[6];
            if (std::filesystem::path(argv[7]) != "-")
            {
                inputs.snapshot = argv[7];
            }
            if (std::filesystem::path(argv[8]) != "-")
            {
                inputs.ledger = argv[8];
                inputs.elf = elf;
            }
            for (int i = 9; i < argc; ++i)
            {
                inputs.logs.emplace_back(argv[i]);
            }
        }
        std::cout << ps2_backend::inspect_ir_objects(argv[2], argv[3], elf, library,
            argc >= 9 ? &inputs : nullptr, rank_limit).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int ir_overlap(int argc, std::size_t rank_limit, t_cli_char** argv)
    {
        ps2_backend::s_discovery_inputs inputs;
        if (argc >= 7)
        {
            inputs.metadata = argv[3];
            if (std::filesystem::path(argv[4]) != "-")
            {
                inputs.snapshot = argv[4];
            }
            if (std::filesystem::path(argv[5]) != "-")
            {
                inputs.elf = argv[5];
            }
            if (std::filesystem::path(argv[6]) != "-")
            {
                inputs.ledger = argv[6];
            }
            for (int i = 7; i < argc; ++i)
            {
                inputs.logs.emplace_back(argv[i]);
            }
        }
        std::cout << ps2_backend::inspect_ir_overlap(argv[2], argc >= 7 ? &inputs : nullptr, rank_limit).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int stopped_report(t_cli_char** argv)
    {
        const auto value = utf8_argument(argv[3]);
        std::uint64_t maximum{};
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), maximum);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
        {
            throw std::runtime_error("invalid maximum dispatch count");
        }
        std::cout << ps2_backend::read_stopped_runtime_report(argv[2], maximum).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int runtime_diagnostic(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        const auto parse = [](std::string_view value)
        {
            std::uint64_t result{};
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
            {
                throw std::runtime_error("invalid dispatch window");
            }
            return result;
        };
        const bool capture = command == "runtime-capture";
        const int window = capture ? 7 : 5;
        const auto first = argc > window ? parse(utf8_argument(argv[window])) : 35000000u;
        const auto last = argc > window ? parse(utf8_argument(argv[window + 1])) : 39500000u;
        if (capture)
        {
            const auto raw = std::filesystem::path(argv[5]);
            const auto display = std::filesystem::path(argv[6]);
            std::cout << ps2_backend::inspect_runtime_capture(argv[2], argv[3], argv[4],
                raw == "-" ? std::filesystem::path{} : raw,
                display == "-" ? std::filesystem::path{} : display, first, last).dump() << '\n';
        }
        else
        {
            std::cout << ps2_backend::inspect_runtime_timing(argv[2], argv[3], argv[4], first, last).dump() << '\n';
        }
        return std::cout ? 0 : 1;
    }

    int runtime_observation(t_cli_char** argv)
    {
        std::cout << ps2_backend::inspect_runtime_observation(argv[2], argv[3]).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int ir_diagnostics(t_cli_char** argv)
    {
        std::cout << ps2_backend::inspect_ee_ir(argv[2]).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int vu0_trace_compare(t_cli_char** argv)
    {
        try
        {
            const auto result = ps2_backend::compare_vu0_traces(argv[2], argv[3]);
            if (result.mismatch_count == 0)
            {
                std::cout << "VU0 traces match exactly\n";
                return std::cout ? 0 : 2;
            }
            std::cout << "VU0 trace mismatch: " << result.mismatch_count << " difference(s)\n";
            for (const auto& message : result.mismatches)
            {
                std::cout << "  " << message << '\n';
            }
            if (result.mismatch_count > result.mismatches.size())
            {
                std::cout << "  ... " << result.mismatch_count - result.mismatches.size()
                    << " additional difference(s)\n";
            }
            return std::cout ? 1 : 2;
        }
        catch (const std::exception& error)
        {
            std::cerr << "trace error: " << error.what() << '\n';
            return 2;
        }
    }

    int ee_instruction_trace(int argc, t_cli_char** argv)
    {
        const auto report = argc >= 5 && std::filesystem::path(argv[3]) != "-" ?
            std::filesystem::path(argv[3]) : std::filesystem::path{};
        const auto loop = argc >= 5 ? utf8_argument(argv[4]) : std::string("-");
        const auto reference = argc == 7 ? std::filesystem::path(argv[5]) : std::filesystem::path{};
        const auto provenance = argc == 7 ? utf8_argument(argv[6]) : std::string{};
        if (argc == 7 && (reference.empty() || provenance.empty()))
        {
            throw std::runtime_error("reference and provenance required");
        }
        std::cout << ps2_backend::inspect_ee_instruction_trace(argv[2], report, loop,
            reference, provenance).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int m2_dispatch_trace(int argc, t_cli_char** argv)
    {
        const auto parse = [](std::string_view value)
        {
            std::uint64_t result{};
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
            {
                throw std::runtime_error("invalid M2 trace limit");
            }
            return result;
        };
        const auto top = argc >= 6 ? parse(utf8_argument(argv[4])) : 12u;
        const auto maximum = argc >= 6 ? parse(utf8_argument(argv[5])) : 200000u;
        const auto catalog = argc >= 7 && std::filesystem::path(argv[6]) != "-" ?
            std::filesystem::path(argv[6]) : std::filesystem::path{};
        const auto revision = argc == 8 ? ps2_backend::t_json(utf8_argument(argv[7])) :
            ps2_backend::t_json(nullptr);
        std::cout << ps2_backend::inspect_m2_dispatch_trace(argv[2], argv[3],
            top, maximum, catalog, revision).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int vu1_worker_compare(t_cli_char** argv)
    {
        const auto mode = utf8_argument(argv[4]);
        if (mode != "slots" && mode != "packed-p8")
        {
            throw std::runtime_error("invalid VU1 worker comparison mode");
        }
        std::cout << ps2_backend::compare_vu1_worker_profiles(argv[2], argv[3],
            mode == "packed-p8").dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int ee_pc_profile(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        const bool paired = command == "ee-pc-profile-pair";
        const int mode_index = paired ? 7 : 5;
        const auto mode = utf8_argument(argv[mode_index]);
        if (mode != "nested" && mode != "flat")
        {
            throw std::runtime_error("invalid EE PC profile mode");
        }
        const auto parse = [](std::string_view value)
        {
            std::uint64_t result{};
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
            {
                throw std::runtime_error("invalid dispatch window");
            }
            return result;
        };
        const auto first = argc > mode_index + 1 ? parse(utf8_argument(argv[mode_index + 1])) : 35000000u;
        const auto last = argc > mode_index + 1 ? parse(utf8_argument(argv[mode_index + 2])) : 39500000u;
        if (paired)
        {
            std::cout << ps2_backend::inspect_ee_pc_profile_pair(argv[2], argv[3], argv[4], argv[5],
                argv[6], mode == "nested", first, last).dump() << '\n';
        }
        else
        {
            std::cout << ps2_backend::inspect_ee_pc_profile(argv[2], argv[3], argv[4],
                mode == "nested", first, last).dump() << '\n';
        }
        return std::cout ? 0 : 1;
    }

    int function_ownership(int argc, t_cli_char** argv)
    {
        std::vector<std::uint32_t> queries;
        for (int i = 3; i < argc; ++i)
        {
            queries.push_back(ps2_backend::patch_pc(ps2_backend::t_json(utf8_argument(argv[i]))));
        }
        std::cout << ps2_backend::inspect_function_ownership(argv[2], queries).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int binary_accounting(t_cli_char** argv)
    {
        std::cout << ps2_backend::inspect_binary_accounting(argv[3], utf8_argument(argv[2])).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int vu1_capture_plan(t_cli_char** argv)
    {
        std::cout << ps2_backend::vu1_capture_plan(argv[2]).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int iop_capture_plan(t_cli_char** argv)
    {
        std::cout << ps2_backend::inspect_iop_captures(argv[2]).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int iop_loadfile(t_cli_char** argv)
    {
        std::cout << ps2_backend::reconcile_iop_loadfile(ps2_backend::read_manifest(argv[2]),
            argv[3], utf8_argument(argv[4])).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int iop_catalogue(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        ps2_backend::t_json result;
        if (command == "iop-irx-imports")
        {
            result = ps2_backend::inspect_irx_imports(argv[2]);
        }
        else if (command == "iop-disc-catalogue")
        {
            result = ps2_backend::inspect_iop_catalogue(argv[2], argv[3]);
        }
        else
        {
            std::vector<std::string> names;
            for (int i = 4; i < argc; ++i)
            {
                names.push_back(utf8_argument(argv[i]));
            }
            result = ps2_backend::select_iop_bootstrap(argv[2], argv[3], names);
        }
        std::cout << result.dump() << '\n';
        return std::cout ? 0 : 1;
    }
}
