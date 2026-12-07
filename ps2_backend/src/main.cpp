#include "ps2_backend/disc.h"
#include "ps2_backend/layout.h"
#include "ps2_backend/options.h"
#include "ps2_backend/session.h"
#include "ps2_backend/pnach.h"
#include "ps2_backend/catalogue.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/provenance.h"
#include "ps2_backend/link_plan.h"
#include "ps2_backend/process.h"
#include "ps2_backend/settings.h"
#include "ps2_backend/direct.h"
#include "ps2_backend/iop_catalogue.h"
#include "ps2_backend/iop_capture.h"
#include "ps2_backend/vu1_capture.h"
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

#include <charconv>
#include <stdexcept>

#include <exception>
#include <iostream>
#include <string_view>
#include <type_traits>
#include <utility>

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
            "       ps2_backend_cli binary-accounting guest|native|coff-payload FILE\n"
            "       ps2_backend_cli stopped-report REPORT MAX_DISPATCHES\n"
            "       ps2_backend_cli runtime-observation REPORT PROVENANCE\n"
            "       ps2_backend_cli runtime-timing REPORT PROVENANCE LOG [FIRST_DISPATCH LAST_DISPATCH]\n"
            "       ps2_backend_cli runtime-capture REPORT PROVENANCE LOG RAW_PPM|- DISPLAY_PPM|- [FIRST_DISPATCH LAST_DISPATCH]\n"
            "       ps2_backend_cli ee-pc-profile CSV LOG METADATA nested|flat [FIRST_DISPATCH LAST_DISPATCH]\n"
            "       ps2_backend_cli ee-pc-profile-pair CSV_A LOG_A CSV_B LOG_B METADATA nested|flat [FIRST_DISPATCH LAST_DISPATCH]\n"
            "       ps2_backend_cli vu1-worker-compare CONTROL EXPANDED slots|packed-p8\n"
            "       ps2_backend_cli m2-dispatch-trace LOG REPORT [TOP MAX_RECORDS [CATALOG|- [REVISION]]]\n"
            "       ps2_backend_cli ee-instruction-trace NATIVE [REPORT|- LOOP_PCS|- [REFERENCE PROVENANCE]]\n"
            "       ps2_backend_cli vu0-trace-compare REFERENCE CANDIDATE\n"
            "       ps2_backend_cli function-ownership METADATA [PC ...]\n"
            "       ps2_backend_cli ir-diagnostics FILE | ir-overlap [--top=N] DIRECTORY\n"
            "       ps2_backend_cli ir-object-audit [--top=N] DIRECTORY OBJECTS_JSON [ELF|- LIBRARY|-]\n"
            "       ps2_backend_cli ir-object-audit [--top=N] DIRECTORY OBJECTS_JSON ELF|- LIBRARY|- METADATA SNAPSHOT|- LEDGER|- [LOG ...]\n"
            "       ps2_backend_cli ir-overlap [--top=N] DIRECTORY METADATA SNAPSHOT|- ELF|- LEDGER|- [LOG ...]\n"
            "       ps2_backend_cli table-siblings ELF PC LIMIT\n"
            "       ps2_backend_cli iop-irx-imports IRX | iop-disc-catalogue ELF DISC\n"
            "       ps2_backend_cli iop-bootstrap ELF DISC NAME [NAME ...]\n"
            "       ps2_backend_cli iop-loadfile CATALOGUE_JSON FINAL_LOG SHA256\n"
            "       ps2_backend_cli iop-capture-plan|vu1-capture-plan CAPTURE_DIRECTORY\n"
            "       ps2_backend_cli layout ELF [workspace]\n"
            "       ps2_backend_cli runtime-options|session-core [key=value ...]\n"
            "       ps2_backend_cli toggle-fields|pad-script VALUE\n"
            "       ps2_backend_cli session-plan WORKSPACE DISC BRIDGE|- SPEED HWND|- [key=value ...]\n"
            "       ps2_backend_cli native-replay-plan WORKSPACE DISC SESSION SETTINGS_JSON\n"
            "       ps2_backend_cli pnach FILE | pnach-select FILE [GROUP ...]\n"
            "       ps2_backend_cli find-pnach DIRECTORY CRC\n"
            "       ps2_backend_cli projection|normalize ELF PNACH [GROUP ...]\n"
            "       ps2_backend_cli catalogue ELF DIRECTORY | catalogue-preview ELF DIRECTORY [GROUP ...]\n"
            "       ps2_backend_cli launcher-catalogue DISC DIRECTORY\n"
            "       ps2_backend_cli migrate-settings|launcher-import-settings WORKSPACE LEGACY_JSON\n"
            "       ps2_backend_cli direct-options TOOL | direct-defaults WORKSPACE DISC TOOL\n"
            "       ps2_backend_cli direct-preparation-plan WORKSPACE TOOL ELF [OPTIONS...]\n"
            "       ps2_backend_cli direct-preparation-preview WORKSPACE TOOL CLI COMPILER SESSION [OPTIONS...]\n"
            "       ps2_backend_cli direct-preparation-help TOOL\n"
            "       ps2_backend_cli direct-runner-preview WORKSPACE RUNNER [OPTIONS...]\n"
            "       ps2_backend_cli direct-runner-launch WORKSPACE RUNNER SESSION_ROOT [OPTIONS...]\n"
            "       ps2_backend_cli projection-report ELF PNACH MODE [GROUP ...]\n"
            "       ps2_backend_cli partition ELF PNACH [CODE ...] -- [RAM ...]\n"
            "       ps2_backend_cli plan-ir-backup|verify-ir-backup DIRECTORY\n"
            "       ps2_backend_cli create-ir-backup|stage-ir-backup SOURCE FRESH_DIRECTORY\n"
            "       ps2_backend_cli artifact-inventory DIRECTORY all|ir\n"
            "       ps2_backend_cli verify-artifact-inventory DIRECTORY RECEIPT EXPECTED_SHA256\n"
            "       ps2_backend_cli verify-inventory DIRECTORY EXPECTED_HASHES_JSON\n"
            "       ps2_backend_cli verify-matched GENERATION\n"
            "       ps2_backend_cli source-fingerprints ELF RECOMP SOURCE TOOLS CERTIFICATES\n"
            "       ps2_backend_cli verify-translation ELF RECOMP SOURCE TOOLS CERTIFICATES CACHE META LIBRARY PROFILE\n"
            "       ps2_backend_cli supervise REQUEST_JSON\n";
        if (command == "--help")
        {
            std::cout << usage;
            return 0;
        }
        std::size_t rank_limit{};
        if ((command == "ir-overlap" || command == "ir-object-audit") && argc > 2)
        {
            const auto option = utf8_argument(argv[2]);
            if (option.starts_with("--top="))
            {
                const std::string_view value = std::string_view(option).substr(6);
                const auto parsed = std::from_chars(value.data(), value.data() + value.size(), rank_limit);
                if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
                    rank_limit == 0 || rank_limit > ps2_backend::max_ir_rank)
                {
                    std::cerr << "invalid --top limit (1..1000)\n";
                    return 2;
                }
                // Existing positional parsers retain their argument indices.
                ++argv;
                --argc;
            }
        }
        if (!((command == "resolve-boot" && argc <= 3) ||
              (command == "table-siblings" && argc == 5) ||
              (command == "binary-accounting" && argc == 4) ||
              ((command == "stopped-report" || command == "runtime-observation") && argc == 4) ||
              (command == "runtime-timing" && (argc == 5 || argc == 7)) ||
              (command == "runtime-capture" && (argc == 7 || argc == 9)) ||
              (command == "ee-pc-profile" && (argc == 6 || argc == 8)) ||
              (command == "ee-pc-profile-pair" && (argc == 8 || argc == 10)) ||
              (command == "vu1-worker-compare" && argc == 5) ||
              (command == "m2-dispatch-trace" && (argc == 4 || (argc >= 6 && argc <= 8))) ||
              (command == "ee-instruction-trace" && (argc == 3 || argc == 5 || argc == 7)) ||
              (command == "vu0-trace-compare" && argc == 4) ||
              (command == "function-ownership" && argc >= 3) ||
              (command == "ir-diagnostics" && argc == 3) ||
              (command == "ir-object-audit" && (argc == 4 || argc == 6 || argc >= 9)) ||
              (command == "ir-overlap" && (argc == 3 || argc >= 7)) ||
              (command == "iop-irx-imports" && argc == 3) ||
              (command == "iop-disc-catalogue" && argc == 4) ||
              (command == "iop-bootstrap" && argc >= 5) ||
              (command == "iop-loadfile" && argc == 5) ||
              ((command == "iop-capture-plan" || command == "vu1-capture-plan") && argc == 3) ||
              (command == "identity" && argc == 3) || (command == "layout" && (argc == 3 || argc == 4)) ||
              command == "runtime-options" || command == "session-core" ||
              (command == "session-plan" && argc >= 7) ||
              (command == "native-replay-plan" && argc == 6) ||
              (command == "pnach" && argc == 3) || (command == "pnach-select" && argc >= 3) ||
              (command == "find-pnach" && argc == 4) ||
              ((command == "projection" || command == "normalize" || command == "catalogue-preview") && argc >= 4) ||
              ((command == "catalogue" || command == "launcher-catalogue") && argc == 4) ||
              ((command == "plan-ir-backup" || command == "verify-ir-backup") && argc == 3) ||
              ((command == "create-ir-backup" || command == "stage-ir-backup") && argc == 4) ||
              (command == "artifact-inventory" && argc == 4) ||
              (command == "verify-artifact-inventory" && argc == 5) ||
              (command == "verify-inventory" && argc == 4) ||
              (command == "verify-matched" && argc == 3) ||
              (command == "source-fingerprints" && argc == 7) ||
              (command == "verify-translation" && argc == 11) ||
              (command == "link-plan" && argc == 8) ||
              (command == "supervise" && argc == 3) ||
              ((command == "migrate-settings" || command == "launcher-import-settings") && argc == 4) ||
              (command == "direct-options" && argc == 3) || (command == "direct-defaults" && argc == 5) ||
              (command == "direct-preparation-plan" && argc >= 5) ||
              (command == "direct-preparation-preview" && argc >= 8) ||
              (command == "direct-preparation-help" && argc == 3) ||
              (command == "direct-runner-preview" && argc >= 4) || (command == "direct-runner-launch" && argc >= 5) ||
              (command == "projection-report" && argc >= 5) || (command == "partition" && argc >= 5) ||
              ((command == "toggle-fields" || command == "pad-script") && argc == 3)))
        {
            std::cerr << usage;
            return 2;
        }
        try
        {
            if (command == "create-ir-backup" || command == "stage-ir-backup")
            {
                const auto inventory = command == "create-ir-backup" ?
                    ps2_backend::create_ir_backup(argv[2], argv[3]) :
                    ps2_backend::stage_ir_backup(argv[2], argv[3]);
                std::cout << inventory.dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "plan-ir-backup" || command == "verify-ir-backup")
            {
                const auto inventory = command == "plan-ir-backup" ?
                    ps2_backend::plan_ir_backup(argv[2]) : ps2_backend::verify_ir_backup(argv[2]);
                std::cout << inventory.dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "migrate-settings" || command == "launcher-import-settings")
            {
                const auto saved = ps2_backend::read_manifest(argv[3]);
                const auto values = ps2_backend::migrate_legacy_settings(saved, argv[2]);
                if (command == "migrate-settings")
                {
                    std::cout << ps2_backend::options_json(values) << '\n';
                }
                else
                {
                    std::cout << ps2_backend::settings_transport(values);
                }
                return std::cout ? 0 : 1;
            }
            if (command == "table-siblings")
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
            if (command == "ir-object-audit")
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
            if (command == "ir-overlap")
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
            if (command == "stopped-report")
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
            if (command == "runtime-timing" || command == "runtime-capture")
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
            if (command == "runtime-observation")
            {
                std::cout << ps2_backend::inspect_runtime_observation(argv[2], argv[3]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "ir-diagnostics")
            {
                std::cout << ps2_backend::inspect_ee_ir(argv[2]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "vu0-trace-compare")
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
            if (command == "ee-instruction-trace")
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
            if (command == "m2-dispatch-trace")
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
            if (command == "vu1-worker-compare")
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
            if (command == "ee-pc-profile" || command == "ee-pc-profile-pair")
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
            if (command == "function-ownership")
            {
                std::vector<std::uint32_t> queries;
                for (int i = 3; i < argc; ++i)
                {
                    queries.push_back(ps2_backend::patch_pc(ps2_backend::t_json(utf8_argument(argv[i]))));
                }
                std::cout << ps2_backend::inspect_function_ownership(argv[2], queries).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "binary-accounting")
            {
                std::cout << ps2_backend::inspect_binary_accounting(argv[3], utf8_argument(argv[2])).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "vu1-capture-plan")
            {
                std::cout << ps2_backend::vu1_capture_plan(argv[2]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "iop-capture-plan")
            {
                std::cout << ps2_backend::inspect_iop_captures(argv[2]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "iop-loadfile")
            {
                std::cout << ps2_backend::reconcile_iop_loadfile(ps2_backend::read_manifest(argv[2]),
                    argv[3], utf8_argument(argv[4])).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "iop-irx-imports" || command == "iop-disc-catalogue" || command == "iop-bootstrap")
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
            if (command == "direct-preparation-help")
            {
                std::cout << ps2_backend::direct_preparation_help(utf8_argument(argv[2]));
                return std::cout ? 0 : 1;
            }
            if (command == "direct-preparation-preview")
            {
                std::vector<std::string> args;
                for (int i = 7; i < argc; ++i)
                {
                    args.push_back(utf8_argument(argv[i]));
                }
                std::cout << ps2_backend::direct_preparation_preview(argv[2], utf8_argument(argv[3]),
                    argv[4], argv[5], argv[6], args);
                return std::cout ? 0 : 1;
            }
            if (command == "direct-preparation-plan")
            {
                std::vector<std::string> args;
                for (int i = 4; i < argc; ++i)
                {
                    args.push_back(utf8_argument(argv[i]));
                }
                std::cout << ps2_backend::direct_preparation_plan(argv[2], utf8_argument(argv[3]), args).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "direct-runner-preview" || command == "direct-runner-launch")
            {
                const bool launch = command == "direct-runner-launch";
                std::vector<std::string> args;
                for (int i = launch ? 5 : 4; i < argc; ++i)
                {
                    args.push_back(utf8_argument(argv[i]));
                }
                if (launch)
                {
                    return ps2_backend::direct_runner_launch(argv[2], argv[3], argv[4], args);
                }
                std::cout << ps2_backend::direct_runner_preview(argv[2], argv[3], args);
                return std::cout ? 0 : 1;
            }
            if (command == "direct-options")
            {
                std::cout << ps2_backend::direct_options_transport(utf8_argument(argv[2]));
                return std::cout ? 0 : 1;
            }
            if (command == "direct-defaults")
            {
                std::cout << ps2_backend::direct_defaults_transport(argv[2], argv[3], utf8_argument(argv[4]));
                return std::cout ? 0 : 1;
            }
            if (command == "launcher-catalogue")
            {
                const auto elf = ps2_backend::resolve_boot_elf(argv[2]);
                const auto catalogue = ps2_backend::inspect_catalogue(elf,
                    std::filesystem::absolute(argv[3]).lexically_normal());
                if (!catalogue)
                {
                    throw std::runtime_error("no matching PNACH");
                }
                std::cout << ps2_backend::catalogue_transport(*catalogue);
                return std::cout ? 0 : 1;
            }
            if (command == "supervise")
            {
                const auto manifest = ps2_backend::read_manifest(argv[2]);
                const auto path = [](const ps2_backend::t_json& value)
                {
                    const auto& text = ps2_backend::json_text(value);
                    if (text.empty() || text.find('\0') != text.npos)
                    {
                        throw std::runtime_error("invalid process path");
                    }
                    return std::filesystem::path(std::u8string(
                        reinterpret_cast<const char8_t*>(text.data()), text.size()));
                };
                ps2_backend::s_process_request request;
                request.executable = path(manifest.at("executable"));
                request.working_directory = path(manifest.at("working_directory"));
                request.log = path(manifest.at("log"));
                for (const auto& value : ps2_backend::json_array(manifest.at("arguments")))
                {
                    request.arguments.push_back(ps2_backend::json_text(value));
                }
                for (const auto& [key, value] : ps2_backend::json_object(manifest.at("environment")))
                {
                    request.environment.emplace(key, ps2_backend::json_text(value));
                }
                const auto timeout = ps2_backend::json_unsigned(manifest.at("timeout_ms"));
                if (timeout > 86400000u)
                {
                    throw std::runtime_error("process timeout exceeds one day");
                }
                request.timeout_ms = static_cast<std::uint32_t>(timeout);
                if (manifest.contains("shared_metadata"))
                {
                    request.shared_metadata = path(manifest.at("shared_metadata"));
                }
                if (manifest.contains("relay_output"))
                {
                    request.relay_output = ps2_backend::json_boolean(manifest.at("relay_output"));
                }
                const auto result = ps2_backend::supervise_process(request);
                if (request.relay_output)
                {
                    std::cerr << ps2_backend::t_json{{"exit_code", result.exit_code},
                        {"timed_out", result.timed_out}, {"runtime_launch_allowed", false}}.dump() << '\n';
                    return std::cout && std::cerr ? 0 : 1;
                }
                std::cout << ps2_backend::t_json{{"exit_code", result.exit_code},
                    {"timed_out", result.timed_out}, {"runtime_launch_allowed", false}}.dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "link-plan")
            {
                std::cout << ps2_backend::plan_data_link(argv[2], argv[3], utf8_argument(argv[4]),
                    argv[5], argv[6], argv[7]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "source-fingerprints" || command == "verify-translation")
            {
                const auto mode = utf8_argument(argv[6]);
                if (mode != "0" && mode != "1")
                {
                    throw std::runtime_error("certificate mode must be 0 or 1");
                }
                const auto sources = ps2_backend::translation_sources(
                    argv[2], argv[3], argv[4], argv[5], mode == "1");
                if (command == "source-fingerprints")
                {
                    const ps2_backend::t_json result{{"host", sources.host.current},
                        {"guest", sources.guest.current}, {"host_legacy", sources.host.legacy},
                        {"guest_legacy", sources.guest.legacy}};
                    std::cout << result.dump() << '\n';
                }
                else
                {
                    const auto profile = utf8_argument(argv[10]);
                    if (profile.size() != 1 || profile.front() < '0' || profile.front() > '5')
                    {
                        throw std::runtime_error("invalid emit profile");
                    }
                    std::cout << ps2_backend::verify_translation_cache(argv[7], argv[8], argv[9],
                        sources, static_cast<unsigned>(profile.front() - '0')).dump() << '\n';
                }
                return std::cout ? 0 : 1;
            }
            if (command == "verify-matched")
            {
                std::cout << ps2_backend::matched_inventory_json(
                    ps2_backend::verify_matched_generation(argv[2])) << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "verify-artifact-inventory")
            {
                std::cout << ps2_backend::verify_artifact_inventory(argv[2], argv[3],
                    utf8_argument(argv[4])).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "artifact-inventory")
            {
                const auto mode = utf8_argument(argv[3]);
                if (mode != "all" && mode != "ir")
                {
                    throw std::runtime_error("expected artifact inventory mode all or ir");
                }
                std::cout << ps2_backend::inspect_artifact_inventory(argv[2], mode == "ir").dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "verify-inventory")
            {
                const auto manifest = ps2_backend::read_manifest(argv[3]);
                ps2_backend::t_options expected;
                for (const auto& [name, hash] : ps2_backend::json_object(manifest))
                {
                    expected.emplace(name, ps2_backend::json_text(hash));
                }
                std::cout << ps2_backend::options_json(ps2_backend::verify_module_inventory(argv[2], expected)) << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "projection-report" || command == "partition")
            {
                const auto data = ps2_backend::read_elf_bytes(argv[2]);
                const auto patch = ps2_backend::read_pnach(argv[3]);
                std::vector<std::string> names;
                std::vector<std::string> ram;
                if (command == "projection-report")
                {
                    const auto mode = utf8_argument(argv[4]);
                    if (mode != "audit" && mode != "normalized-audit" &&
                        mode != "project" && mode != "normalized-project")
                    {
                        throw std::runtime_error("invalid projection report mode");
                    }
                    for (int i = 5; i < argc; ++i)
                    {
                        names.push_back(utf8_argument(argv[i]));
                    }
                    std::cout << ps2_backend::projection_report_json(data, patch, names,
                        mode.starts_with("normalized-"), mode.ends_with("project")) << '\n';
                }
                else
                {
                    bool separator = false;
                    for (int i = 4; i < argc; ++i)
                    {
                        auto name = utf8_argument(argv[i]);
                        if (name == "--")
                        {
                            if (separator)
                            {
                                throw std::runtime_error("duplicate partition separator");
                            }
                            separator = true;
                        }
                        else
                        {
                            (separator ? ram : names).push_back(std::move(name));
                        }
                    }
                    if (!separator)
                    {
                        throw std::runtime_error("partition requires -- separator");
                    }
                    std::cout << ps2_backend::partition_json(
                        ps2_backend::partition_mixed_selection(data, patch, names, ram)) << '\n';
                }
                return std::cout ? 0 : 1;
            }
            if (command == "projection" || command == "normalize" ||
                command == "catalogue" || command == "catalogue-preview")
            {
                std::vector<std::string> names;
                for (int i = 4; i < argc; ++i)
                {
                    names.push_back(utf8_argument(argv[i]));
                }
                if (command == "catalogue" || command == "catalogue-preview")
                {
                    const auto catalogue = ps2_backend::inspect_catalogue(argv[2], argv[3]);
                    if (command == "catalogue")
                    {
                        std::cout << (catalogue ? ps2_backend::catalogue_json(*catalogue) : "null") << '\n';
                    }
                    else
                    {
                        if (!catalogue)
                        {
                            throw std::runtime_error("no matching PNACH");
                        }
                        std::cout << ps2_backend::preview_json(ps2_backend::preview_selection(*catalogue, names)) << '\n';
                    }
                }
                else
                {
                    const auto data = ps2_backend::read_elf_bytes(argv[2]);
                    const auto patch = ps2_backend::read_pnach(argv[3]);
                    const auto writes = ps2_backend::select_groups(patch, names);
                    std::cout << (command == "projection" ?
                        ps2_backend::projection_json(ps2_backend::analyze_projection(data, writes)) :
                        ps2_backend::normalized_json(ps2_backend::normalize_executable_writes(data, writes))) << '\n';
                }
                return std::cout ? 0 : 1;
            }
            if (command == "pnach" || command == "pnach-select")
            {
                const auto patch = ps2_backend::read_pnach(argv[2]);
                if (command == "pnach")
                {
                    std::cout << ps2_backend::patch_json(patch) << '\n';
                }
                else
                {
                    std::vector<std::string> names;
                    for (int i = 3; i < argc; ++i)
                    {
                        names.push_back(utf8_argument(argv[i]));
                    }
                    std::cout << ps2_backend::patch_writes_json(ps2_backend::select_groups(patch, names)) << '\n';
                }
                return std::cout ? 0 : 1;
            }
            if (command == "find-pnach")
            {
                const auto path = ps2_backend::discover_pnach(argv[2], utf8_argument(argv[3]));
                if (path)
                {
                    const auto value = path->u8string();
                    std::cout << ps2_backend::json_string(std::string_view(
                        reinterpret_cast<const char*>(value.data()), value.size())) << '\n';
                }
                else
                {
                    std::cout << "null\n";
                }
                return std::cout ? 0 : 1;
            }
            if (command == "native-replay-plan")
            {
                const auto request = ps2_backend::read_native_replay_request(argv[2], argv[3],
                    ps2_backend::read_manifest(argv[5]));
                std::cout << ps2_backend::native_replay_plan_json(
                    ps2_backend::plan_native_replay(request, argv[4])).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "session-plan")
            {
                ps2_backend::s_session_request request;
                request.workspace = argv[2];
                request.disc = argv[3];
                if (utf8_argument(argv[4]) != "-")
                {
                    request.bridge = argv[4];
                }
                request.speed = utf8_argument(argv[5]);
                const auto hwnd = utf8_argument(argv[6]);
                if (hwnd != "-")
                {
                    std::uint64_t value{};
                    const auto parsed = std::from_chars(hwnd.data(), hwnd.data() + hwnd.size(), value);
                    if (parsed.ec != std::errc{} || parsed.ptr != hwnd.data() + hwnd.size())
                    {
                        throw std::runtime_error("invalid parent HWND");
                    }
                    request.parent_hwnd = value;
                }
                std::vector<std::string> args;
                for (int i = 7; i < argc; ++i)
                {
                    args.push_back(utf8_argument(argv[i]));
                }
                request.runtime = ps2_backend::parse_runtime_options(args);
                std::cout << ps2_backend::unpatched_plan_json(ps2_backend::plan_unpatched_session(request)) << '\n';
                return std::cout ? 0 : 1;
            }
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
