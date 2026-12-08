#include "native_cli_detail.h"
#include "backend_path_detail.h"
#include "ps2_backend/native_emit.h"
#include "ps2_backend/file_lock.h"
#include "ps2_backend/live_miss.h"
#include "ps2_backend/append_publication.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/native_iop.h"
#include "ps2_backend/native_vu1.h"

#include <exception>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace ps2_backend::native_cli_detail;

    template <typename Char>
    int run(int argc, Char** argv)
    {
        try
        {
            const auto command = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
            if (command == "probe-ntfs" && argc == 3)
            {
                return probe_ntfs(argv);
            }
            if (command == "probe-ntfs-inventory" && (argc == 3 || argc == 4))
            {
                return probe_ntfs_inventory(argc, argv);
            }
            if (command == "build-vu1-static" && argc == 6)
            {
                return build_vu1_static(argv);
            }
            if (command == "build-iop-aot" && argc == 6)
            {
                return build_iop_aot(argv);
            }
            if (command == "native-target" && argc == 2)
            {
                return native_target();
            }
            if (command == "verify-ir" && argc == 3)
            {
                return verify_ir(argv);
            }
            if (command == "emit-one" && argc == 5)
            {
                return emit_one(argv);
            }
            if (command == "emit-batch" && (argc == 6 || argc == 8))
            {
                return emit_batch(argc, argv);
            }
            if (command == "link-batch" && (argc == 8 || argc == 10))
            {
                return link_batch(argc, argv);
            }
            if ((command == "run-direct-game" || command == "run-direct-game-stream" ||
                 command == "run-direct-boot" || command == "run-direct-boot-stream") && argc >= 11)
            {
                return run_direct(command, argc, argv);
            }
            if ((command == "run-disc-config" || command == "run-disc-config-stream") && argc == 14)
            {
                // Resolve the exact single/multi-config tools and pin the
                // runner digest. Dispatch the same typed replay entry point
                // in-process; no shell, Python or second supervisor.
                const auto workspace = std::filesystem::canonical(argv[2]);
                const auto [recompiler, runner] = ps2_backend::direct_build_tools(
                    build_selection(workspace, argv[4], argv[5]));
                const auto runner_hash = ps2_backend::digest_regular_file(runner).sha256;
                const std::vector<std::filesystem::path> arguments{
                    argv[0], command == "run-disc-config-stream" ?
                        "run-disc-session-stream" : "run-disc-session",
                    workspace, argv[3], recompiler, argv[6], argv[7], argv[8],
                    argv[11], argv[12], runner, runner_hash, argv[9], argv[10], argv[13]};
                std::vector<std::basic_string<Char>> values;
                values.reserve(arguments.size());
                for (const auto& argument : arguments)
                {
                    values.push_back(argument.native());
                }
                std::vector<Char*> pointers;
                pointers.reserve(values.size() + 1);
                for (auto& value : values)
                {
                    pointers.push_back(value.data());
                }
                pointers.push_back(nullptr);
                return run(static_cast<int>(values.size()), pointers.data());
            }
            if ((command == "run-disc-session" || command == "run-disc-session-stream") && argc == 15)
            {
                return run_disc_session(command, argv);
            }
            if ((command == "prepare-disc" && (argc == 11 || argc == 12)) ||
                (command == "prepare-disc-config" && (argc == 12 || argc == 13)))
            {
                return prepare_disc(command, argc, argv);
            }
            if (command == "prepare-generation" && argc == 11)
            {
                return prepare_generation(argv);
            }
            if ((command == "activate-generation" && argc == 12) ||
                (command == "check-active" && argc == 10))
            {
                return activate_generation(argc, argv);
            }
            if ((command == "run-active" && argc == 15) ||
                ((command == "run-active-live" || command == "run-active-live-persist") && argc == 17))
            {
                return run_active(command, argc, argv);
            }
            if ((command == "run-active-data" || command == "run-active-code" || command == "run-active-combined" || command == "run-active-code-sparse" || command == "run-active-overlay" || command == "run-active-jit" ||
                 command == "run-active-combined-sparse" || command == "run-active-combined-jit" ||
                 command == "run-active-jit-discover" || command == "run-active-combined-jit-discover" ||
                 command == "run-active-jit-groups" || command == "run-active-combined-jit-groups") && argc >= 18)
            {
                return run_active_patch(command, argc, argv);
            }
            if (command == "reconstruct-ir-backup" && argc == 11)
            {
                return reconstruct_ir_backup(argv);
            }
            if (command == "reconstruct-known-ir" && argc == 10)
            {
                return reconstruct_known_ir(argv);
            }
            if (command == "recover-append" && argc == 8)
            {
                return recover_append(argv);
            }
            if (command == "stage-miss" && argc == 9)
            {
                return stage_miss(argv);
            }
            if (command == "link-miss" && argc == 14)
            {
                return link_miss(argv);
            }
            std::cerr << "Usage: ps2_backend_llvm_cli native-target\n"
                "       ps2_backend_llvm_cli probe-ntfs FILE\n"
                "       ps2_backend_llvm_cli probe-ntfs-inventory DIRECTORY [MIN_CHECKPOINT_BYTES]\n"
                "       ps2_backend_llvm_cli build-vu1-static CAPTURE VU1_RECOMP COMPILER FRESH_STATIC_DIRECTORY\n"
                "       ps2_backend_llvm_cli build-iop-aot CAPTURE IOP_RECOMP COMPILER OUTPUT\n"
                "       ps2_backend_llvm_cli verify-ir INPUT.ll|DIRECTORY\n"
                "       ps2_backend_llvm_cli emit-one INPUT.ll FRESH_DIRECTORY PROFILE\n"
                "       ps2_backend_llvm_cli emit-batch INPUTS_JSON FRESH_DIRECTORY PROFILE WORKERS [PREVIOUS RECEIPT_SHA256]\n"
                "       ps2_backend_llvm_cli link-batch META BATCH RECEIPT_SHA256 SOURCE COMPILER FRESH_DIRECTORY [PREVIOUS LINK_RECEIPT_SHA256]\n"
                "       ps2_backend_llvm_cli run-disc-session WORKSPACE DISC RECOMP SOURCE TOOLS COMPILER PROFILE WORKERS RUNNER SHA256 SESSION SETTINGS_JSON MISS_BUDGET\n"
                "       ps2_backend_llvm_cli run-disc-session-stream (same arguments; live output and guest exit status)\n"
                "       ps2_backend_llvm_cli run-disc-config|run-disc-config-stream WORKSPACE DISC BUILD CONFIG SOURCE TOOLS COMPILER SESSION SETTINGS_JSON PROFILE WORKERS MISS_BUDGET\n"
                "       ps2_backend_llvm_cli run-direct-game|run-direct-boot WORKSPACE RECOMP SOURCE TOOLS COMPILER RUNNER SHA SESSION [OPTIONS...]\n"
                "       ps2_backend_llvm_cli run-direct-game-stream|run-direct-boot-stream (same arguments; live output and guest exit status)\n"
                "       ps2_backend_llvm_cli prepare-disc WORKSPACE DISC RECOMP SOURCE TOOLS COMPILER PROFILE WORKERS TIMEOUT_MS [prepare|existing|reuse|relink|recover]\n"
                "       ps2_backend_llvm_cli prepare-disc-config WORKSPACE DISC BUILD CONFIG SOURCE TOOLS COMPILER PROFILE WORKERS TIMEOUT_MS [prepare|existing|reuse|relink|recover]\n"
                "       ps2_backend_llvm_cli prepare-generation ELF META RECOMP SOURCE TOOLS COMPILER FRESH_DIRECTORY PROFILE WORKERS\n"
                "       ps2_backend_llvm_cli activate-generation ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE GENERATION SHA256\n"
                "       ps2_backend_llvm_cli check-active ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE\n"
                "       ps2_backend_llvm_cli run-active ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE RUNNER RUNNER_SHA256 SESSION MAX_DISPATCHES TIMEOUT_MS\n"
                "       ps2_backend_llvm_cli run-active-live ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE RUNNER RUNNER_SHA256 SESSION MAX_DISPATCHES TIMEOUT_MS MISS_BUDGET WORKERS\n"
                "       ps2_backend_llvm_cli run-active-live-persist (same arguments as run-active-live)\n"
                "       ps2_backend_llvm_cli run-active-data (run-active arguments) PATCH_DIRECTORY PATCH_SHA256 GROUP [GROUP ...]\n"
                "       ps2_backend_llvm_cli run-active-code (same arguments as run-active-data)\n"
                "       ps2_backend_llvm_cli run-active-code-sparse (same arguments as run-active-code)\n"
                "       ps2_backend_llvm_cli run-active-overlay (same arguments as run-active-code)\n"
                "       ps2_backend_llvm_cli run-active-jit (run-active arguments) PATCH_DIRECTORY PATCH_SHA256 BRIDGE BRIDGE_SHA256 GROUP [GROUP ...]\n"
                "       ps2_backend_llvm_cli run-active-combined (run-active arguments) PATCH_DIRECTORY PATCH_SHA256 CODE_GROUP [CODE_GROUP ...] -- RAM_GROUP [RAM_GROUP ...]\n"
                "       ps2_backend_llvm_cli run-active-combined-sparse (same arguments as run-active-combined)\n"
                "       ps2_backend_llvm_cli run-active-combined-jit (run-active arguments) PATCH_DIRECTORY PATCH_SHA256 BRIDGE BRIDGE_SHA256 CODE_GROUP [CODE_GROUP ...] -- RAM_GROUP [RAM_GROUP ...]\n"
                "       ps2_backend_llvm_cli run-active-jit-discover (run-active-jit arguments with MISS_BUDGET after BRIDGE_SHA256)\n"
                "       ps2_backend_llvm_cli run-active-combined-jit-discover (run-active-combined-jit arguments with MISS_BUDGET after BRIDGE_SHA256)\n"
                "       ps2_backend_llvm_cli reconstruct-known-ir ELF RECOMP SOURCE TOOLS MANIFEST MANIFEST_SHA256 FRESH_DIRECTORY TIMEOUT_MS\n"
                "       ps2_backend_llvm_cli reconstruct-ir-backup ELF RECOMP SOURCE TOOLS BACKUP INVENTORY_SHA256 MANIFEST_RELATIVE FRESH_DIRECTORY TIMEOUT_MS\n"
                "       ps2_backend_llvm_cli recover-append ELF META RECOMP SOURCE TOOLS JOURNAL_SHA256\n"
                "       ps2_backend_llvm_cli stage-miss ELF META RECOMP SOURCE TOOLS FRESH_DIRECTORY PC\n"
                "       ps2_backend_llvm_cli link-miss ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE STAGE STAGE_SHA256 FRESH_DIRECTORY WORKERS\n";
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
