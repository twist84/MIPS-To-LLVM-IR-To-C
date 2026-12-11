#include "ps2_backend/ee_ir_aot_training.h"
#include "ps2_backend/ee_ir_pgo_layout.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/process.h"
#include "backend_detail.h"
#include "backend_digest_detail.h"
#include "backend_input_detail.h"
#include "backend_path_detail.h"
#include "backend_filesystem_detail.h"

#include <llvm/Config/llvm-config.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>

#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace ps2_backend
{
    namespace
    {
        using backend_detail::require;
        using backend_detail::native_path_utf8;

        void write_fresh(const std::filesystem::path& path, std::string_view bytes)
        {
            require(!backend_detail::path_exists_or_symlink(path), "training output already exists");
            std::ofstream stream(path, std::ios::binary);
            stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            stream.close();
            require(static_cast<bool>(stream), "training output write failed");
        }

        t_json compiler_environment()
        {
            t_json values = t_json::object();
            for (const auto* name : {"PATH", "INCLUDE", "LIB", "LIBPATH", "CPATH",
                "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "SDKROOT", "LIBRARY_PATH",
                "COMPILER_PATH", "GCC_EXEC_PREFIX", "SOURCE_DATE_EPOCH", "CL", "_CL_",
                "CCC_OVERRIDE_OPTIONS", "CLANG_CONFIG_FILE_SYSTEM_DIR", "CLANG_CONFIG_FILE_USER_DIR"})
            {
                const char* value = std::getenv(name);
                values[name] = value ? t_json(value) : t_json(nullptr);
            }
            require(values.at("CCC_OVERRIDE_OPTIONS").is_null() ||
                values.at("CCC_OVERRIDE_OPTIONS") == "", "Clang driver argument overrides refused");
            return values;
        }

        void run(const std::filesystem::path& compiler, const std::filesystem::path& cwd,
            const std::filesystem::path& log, const std::vector<std::string>& args)
        {
            s_process_request request{};
            request.executable = compiler;
            request.working_directory = cwd;
            request.log = log;
            request.arguments = args;
            request.timeout_ms = 600000u;
            const auto result = supervise_process(request);
            require(!result.timed_out && result.exit_code == 0, "Clang training emission failed");
        }
    }

    t_json emit_ee_aot_training_object(const std::filesystem::path& input,
        std::string_view input_sha256, std::string_view symbol,
        const std::filesystem::path& compiler, std::string_view compiler_sha256,
        const std::filesystem::path& destination)
    {
        const auto root = std::filesystem::absolute(destination).lexically_normal();
        require(std::filesystem::is_directory(root.parent_path()) &&
            std::filesystem::canonical(root.parent_path()) == root.parent_path() &&
            !backend_detail::path_exists_or_symlink(root), "training emission destination must be fresh");
        require(input.extension() == ".ll" && valid_sha256(input_sha256) &&
            valid_sha256(compiler_sha256), "invalid training emission identity");
        const auto original = backend_detail::read_authenticated_input(input, "canonical IR changed");
        require(original.sha256 == input_sha256 && !original.bytes.empty() &&
            original.bytes.size() <= 32u * 1024u * 1024u, "canonical training IR differs");
        const auto clang = std::filesystem::canonical(compiler);
        c_authenticated_file compiler_guard(clang, compiler_sha256);
        const auto environment = compiler_environment();
        const auto triple = llvm::sys::getDefaultTargetTriple();
        const llvm::Triple target(triple);
        require(target.getArch() == llvm::Triple::x86_64 &&
            (target.isOSBinFormatELF() || target.isOSBinFormatCOFF()),
            "training object pilot requires x86-64 ELF or COFF");

        // Explicit conservative target for this initial isolated pilot.
        // Do not identify it as the existing selective profile-5 emitter.
        std::vector<std::string> common{"--no-default-config", "--target=" + triple,
            "-march=x86-64", "-O2", "-Wno-override-module"};
        if (target.isOSBinFormatELF())
        {
            common.push_back("-fPIC");
        }
        auto generate = common;
        generate.insert(generate.end(), {"-fprofile-generate", "-fprofile-update=atomic",
            "-S", "-emit-llvm", "canonical.ll", "-o", "lowered.ll"});
        auto emit = common;
        emit.insert(emit.end(), {"-Xclang", "-disable-llvm-passes", "-c", "lowered.ll", "-o", "module.o"});
        const t_json pipeline{{"policy", "clang-ir-atomic-v1"}, {"target_triple", triple},
            {"target_cpu", "x86-64"}, {"generate_argv", generate}, {"emit_argv", emit}};
        const auto pipeline_sha256 = backend_detail::sha256_text(canonical_json(pipeline));

        require(std::filesystem::create_directory(root), "training emission destination appeared");
        // Failed directories intentionally remain without a completion marker.
        const auto canonical = root / "canonical.ll";
        const auto lowered = root / "lowered.ll";
        const auto object = root / "module.o";
        write_fresh(canonical, original.text());
        c_authenticated_file source_guard(canonical, input_sha256);
        run(clang, root, root / "version.log", {"--no-default-config", "--version"});
        const auto version = backend_detail::read_authenticated_input(root / "version.log", "Clang version log changed");
        const std::string version_prefix = std::string("clang version ") + LLVM_VERSION_STRING;
        const auto version_pos = version.text().find(version_prefix);
        require(version_pos != version.text().npos &&
            (version_pos + version_prefix.size() == version.text().size() ||
                version.text().at(version_pos + version_prefix.size()) == ' ' ||
                version.text().at(version_pos + version_prefix.size()) == '\r' ||
                version.text().at(version_pos + version_prefix.size()) == '\n'),
            "training Clang version differs from LLVM SDK");

        run(clang, root, root / "generate.log", generate);
        source_guard.verify();
        compiler_guard.verify();
        const auto instrumented = backend_detail::read_authenticated_input(lowered, "lowered IR changed");
        const auto layout = derive_ee_aot_ir_layout(instrumented.text(), instrumented.sha256, input_sha256, symbol);
        c_authenticated_file lowered_guard(lowered, instrumented.sha256);
        run(clang, root, root / "emit.log", emit);
        lowered_guard.verify();
        source_guard.verify();
        compiler_guard.verify();
        const auto binary = digest_regular_file(object);
        require(binary.size > 0 && digest_regular_file(input).sha256 == input_sha256 &&
            compiler_environment() == environment, "training object or compiler inputs changed");

        const auto sections = inspect_ee_aot_training_object(object, binary.sha256, layout, triple);
        const t_json result{{"schema", "ps2-ee-ir-aot-object-v1"}, {"complete", true},
            {"llvm_version", LLVM_VERSION_STRING}, {"compiler", native_path_utf8(clang)},
            {"compiler_sha256", std::string(compiler_sha256)}, {"compiler_environment", environment},
            {"pipeline", pipeline}, {"pipeline_sha256", pipeline_sha256}, {"layout", layout},
            {"canonical", "canonical.ll"}, {"lowered", "lowered.ll"}, {"object", "module.o"},
            {"object_sha256", binary.sha256}, {"object_size", binary.size}, {"object_observation", sections},
            {"version_log_sha256", version.sha256},
            {"generate_log_sha256", digest_regular_file(root / "generate.log").sha256},
            {"emit_log_sha256", digest_regular_file(root / "emit.log").sha256},
            {"runtime_launch_allowed", false}};
        write_fresh(root / "training-object.json", result.dump(2) + "\n");
        return result;
    }
}
