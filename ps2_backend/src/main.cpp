#include "standalone_cli_detail.h"
#include "ps2_backend/ir_overlap.h"

#include <charconv>
#include <exception>
#include <iostream>
#include <string_view>

namespace
{
    using namespace ps2_backend::standalone_cli_detail;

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
                return create_backup(command, argv);
            }
            if (command == "plan-ir-backup" || command == "verify-ir-backup")
            {
                return inspect_backup(command, argv);
            }
            if (command == "migrate-settings" || command == "launcher-import-settings")
            {
                return migrate_settings(command, argv);
            }
            if (command == "table-siblings")
            {
                return table_siblings(argv);
            }
            if (command == "ir-object-audit")
            {
                return ir_object_audit(argc, rank_limit, argv);
            }
            if (command == "ir-overlap")
            {
                return ir_overlap(argc, rank_limit, argv);
            }
            if (command == "stopped-report")
            {
                return stopped_report(argv);
            }
            if (command == "runtime-timing" || command == "runtime-capture")
            {
                return runtime_diagnostic(command, argc, argv);
            }
            if (command == "runtime-observation")
            {
                return runtime_observation(argv);
            }
            if (command == "ir-diagnostics")
            {
                return ir_diagnostics(argv);
            }
            if (command == "vu0-trace-compare")
            {
                return vu0_trace_compare(argv);
            }
            if (command == "ee-instruction-trace")
            {
                return ee_instruction_trace(argc, argv);
            }
            if (command == "m2-dispatch-trace")
            {
                return m2_dispatch_trace(argc, argv);
            }
            if (command == "vu1-worker-compare")
            {
                return vu1_worker_compare(argv);
            }
            if (command == "ee-pc-profile" || command == "ee-pc-profile-pair")
            {
                return ee_pc_profile(command, argc, argv);
            }
            if (command == "function-ownership")
            {
                return function_ownership(argc, argv);
            }
            if (command == "binary-accounting")
            {
                return binary_accounting(argv);
            }
            if (command == "vu1-capture-plan")
            {
                return vu1_capture_plan(argv);
            }
            if (command == "iop-capture-plan")
            {
                return iop_capture_plan(argv);
            }
            if (command == "iop-loadfile")
            {
                return iop_loadfile(argv);
            }
            if (command == "iop-irx-imports" || command == "iop-disc-catalogue" || command == "iop-bootstrap")
            {
                return iop_catalogue(command, argc, argv);
            }
            if (command == "direct-preparation-help")
            {
                return direct_help(argv);
            }
            if (command == "direct-preparation-preview")
            {
                return direct_preview(argc, argv);
            }
            if (command == "direct-preparation-plan")
            {
                return direct_plan(argc, argv);
            }
            if (command == "direct-runner-preview" || command == "direct-runner-launch")
            {
                return direct_runner(command, argc, argv);
            }
            if (command == "direct-options")
            {
                return direct_options(argv);
            }
            if (command == "direct-defaults")
            {
                return direct_defaults(argv);
            }
            if (command == "launcher-catalogue")
            {
                return launcher_catalogue(argv);
            }
            if (command == "supervise")
            {
                return supervise(argv);
            }
            if (command == "link-plan")
            {
                return link_plan(argv);
            }
            if (command == "source-fingerprints" || command == "verify-translation")
            {
                return translation(command, argv);
            }
            if (command == "verify-matched")
            {
                return verify_matched(argv);
            }
            if (command == "verify-artifact-inventory")
            {
                return verify_artifact_inventory(argv);
            }
            if (command == "artifact-inventory")
            {
                return artifact_inventory(argv);
            }
            if (command == "verify-inventory")
            {
                return verify_inventory(argv);
            }
            if (command == "projection-report" || command == "partition")
            {
                return projection_report(command, argc, argv);
            }
            if (command == "projection" || command == "normalize" ||
                command == "catalogue" || command == "catalogue-preview")
            {
                return projection(command, argc, argv);
            }
            if (command == "pnach" || command == "pnach-select")
            {
                return pnach(command, argc, argv);
            }
            if (command == "find-pnach")
            {
                return find_pnach(argv);
            }
            if (command == "native-replay-plan")
            {
                return native_replay_plan(argv);
            }
            if (command == "session-plan")
            {
                return session_plan(argc, argv);
            }
            if (command == "runtime-options" || command == "session-core")
            {
                return runtime_options(command, argc, argv);
            }
            if (command == "toggle-fields")
            {
                return toggle_fields(argv);
            }
            if (command == "pad-script")
            {
                return pad_script(argv);
            }
            if (command == "identity")
            {
                return identity(argv);
            }
            if (command == "layout")
            {
                return layout(argc, argv);
            }
            return resolve_boot(argc, argv);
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
