#include "ps2_backend/ee_ir_aot_training.h"
#include "ps2_backend/inventory.h"
#include "backend_detail.h"
#include "backend_digest_detail.h"
#include "backend_filesystem_detail.h"
#include "backend_path_detail.h"
#include "backend_input_detail.h"

#include <llvm/Object/ObjectFile.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/TargetParser/Triple.h>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace ps2_backend
{
    namespace
    {
        using backend_detail::require;
        using backend_detail::generic_path_utf8;

        std::filesystem::path path(std::string_view value)
        {
            require(!value.empty() && value.find('\0') == value.npos, "invalid training link path");
            return backend_detail::path_from_utf8(value);
        }

        void write_fresh(const std::filesystem::path& file, std::string_view contents)
        {
            require(!backend_detail::path_exists_or_symlink(file), "training link file already exists");
            std::ofstream stream(file, std::ios::binary);
            stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
            stream.close();
            require(static_cast<bool>(stream), "training link file write failed");
        }

        t_json environment()
        {
            t_json result = t_json::object();
            for (const auto* key : {"PATH", "INCLUDE", "LIB", "LIBPATH", "CPATH", "C_INCLUDE_PATH",
                "CPLUS_INCLUDE_PATH", "SDKROOT", "LIBRARY_PATH", "COMPILER_PATH", "GCC_EXEC_PREFIX",
                "VCToolsInstallDir", "WindowsSdkDir", "WindowsSDKVersion", "CL", "_CL_",
                "SOURCE_DATE_EPOCH", "CCC_OVERRIDE_OPTIONS", "CLANG_CONFIG_FILE_SYSTEM_DIR",
                "CLANG_CONFIG_FILE_USER_DIR"})
            {
                const char* value = std::getenv(key);
                result[key] = value ? t_json(value) : t_json(nullptr);
            }
            require(result.at("CCC_OVERRIDE_OPTIONS").is_null() ||
                result.at("CCC_OVERRIDE_OPTIONS") == "", "Clang argument overrides refused");
            return result;
        }

        t_json headers(const std::filesystem::path& source)
        {
            t_json result = t_json::object();
            for (const auto* name : {"include", "src/runtime"})
            {
                const auto root = source / name;
                require(std::filesystem::is_directory(root), "missing training runtime header root");
                for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
                {
                    require(!entry.is_symlink(), "redirected training runtime header");
                    const auto extension = entry.path().extension();
                    if (entry.is_regular_file() && (extension == ".h" || extension == ".hpp" ||
                        extension == ".inc" || extension == ".inl"))
                    {
                        result[generic_path_utf8(entry.path().lexically_relative(source))] =
                            digest_regular_file(entry.path()).sha256;
                    }
                }
            }
            return result;
        }

        void run(const std::vector<std::string>& argv, const std::filesystem::path& log)
        {
            require(!argv.empty() && !backend_detail::path_exists_or_symlink(log), "invalid training link command");
            std::vector<llvm::StringRef> args;
            for (const auto& arg : argv)
            {
                require(arg.find('\0') == arg.npos, "invalid training link argument");
                args.emplace_back(arg);
            }
            const auto output = generic_path_utf8(log);
            const std::array<std::optional<llvm::StringRef>, 3> redirects{
                llvm::StringRef(""), llvm::StringRef(output), std::nullopt};
            std::string error;
            const int status = llvm::sys::ExecuteAndWait(args.front(), args, std::nullopt,
                redirects, 600, 0, &error);
            if (status != 0)
            {
                throw std::runtime_error("training link command failed: " + output + " " + error);
            }
        }

        std::filesystem::path resource_root(const std::filesystem::path& log)
        {
            const auto bytes = backend_detail::read_authenticated_input(log, "Clang resource log changed");
            auto text = bytes.text();
            for (; !text.empty() && (text.back() == '\n' || text.back() == '\r');)
            {
                text.remove_suffix(1);
            }
            require(!text.empty() && text.find_first_of("\r\n") == text.npos, "invalid Clang resource directory");
            return std::filesystem::canonical(path(text));
        }
    }

    t_json execute_ee_aot_training_link(const std::filesystem::path& metadata,
        const std::filesystem::path& reference_generation, std::string_view generation_sha256,
        const std::filesystem::path& training_batch, std::string_view batch_sha256,
        const std::filesystem::path& source, const std::filesystem::path& driver,
        const std::filesystem::path& profile_runtime, std::string_view profile_runtime_sha256,
        const std::filesystem::path& destination)
    {
        const auto root = std::filesystem::absolute(destination).lexically_normal();
        require(std::filesystem::is_directory(root.parent_path()) &&
            std::filesystem::canonical(root.parent_path()) == root.parent_path() &&
            !backend_detail::path_exists_or_symlink(root), "training library directory must be fresh");
        const auto source_root = std::filesystem::canonical(source);
        const auto clang = std::filesystem::absolute(driver).lexically_normal();
        const auto runtime = std::filesystem::canonical(profile_runtime);
#ifdef _WIN32
        const auto library = root / "game.dll";
#else
        const auto library = root / "game.so";
#endif
        const auto plan = plan_ee_aot_training_link(metadata, reference_generation, generation_sha256,
            training_batch, batch_sha256, source_root, clang, runtime, profile_runtime_sha256, library);
        c_authenticated_file driver_guard(std::filesystem::canonical(clang), json_text(plan.at("compiler_sha256")));
        c_authenticated_file runtime_guard(runtime, profile_runtime_sha256);
        const auto compiler_environment = environment();
        const auto header_hashes = headers(source_root);
        const auto reference_link = read_manifest(reference_generation / "link" / "native-link.json");
        t_json expected_headers = t_json::object();
        for (const auto& [name, hash] : json_object(reference_link.at("header_sha256")))
        {
            expected_headers[generic_path_utf8(path(name))] = hash;
        }
        require(header_hashes == expected_headers, "training runtime headers differ from reference");
        require(std::filesystem::create_directory(root), "training library directory appeared");
        // Retain failed output without a completion marker.
        const auto resource_log = root / "resource-dir.log";
        run({generic_path_utf8(clang), "--no-default-config", "-print-resource-dir"}, resource_log);
        const auto resource = resource_root(resource_log);
        const auto runtime_relative = runtime.lexically_relative(resource / "lib");
        const auto runtime_name = generic_path_utf8(runtime.filename());
        require(!runtime_relative.empty() && *runtime_relative.begin() != ".." &&
            (runtime_name == "clang_rt.profile-x86_64.lib" ||
                runtime_name == "libclang_rt.profile-x86_64.a" || runtime_name == "libclang_rt.profile.a"),
            "profile archive is not from the selected Clang resource library");

        const auto dispatch = path(json_text(plan.at("dispatch_source_path")));
        const auto response = path(json_text(plan.at("response_path")));
        require(dispatch.parent_path() == root && response.parent_path() == root,
            "training link output path differs");
        write_fresh(dispatch, json_text(plan.at("dispatch_source")));
        write_fresh(response, json_text(plan.at("response_file")));
        const auto dispatch_hash = digest_regular_file(dispatch).sha256;
        const auto response_hash = digest_regular_file(response).sha256;
        t_json support = t_json::array();
        std::size_t index = 0;
        for (const auto& command : json_array(plan.at("compile_commands")))
        {
            auto argv = command.get<std::vector<std::string>>();
            require(argv.size() >= 5u && argv[argv.size() - 2u] == "-o", "unexpected support compile command");
            const auto object = path(argv.back());
            require(object.parent_path() == root && !backend_detail::path_exists_or_symlink(object),
                "unexpected support object output");
            argv.insert(argv.begin() + 1, "--no-default-config");
            const auto log = root / ("compile-" + std::to_string(index++) + ".log");
            run(argv, log);
            const auto digest = digest_regular_file(object);
            require(digest.size > 0, "empty training support object");
            support.push_back({{"object", generic_path_utf8(object.filename())}, {"sha256", digest.sha256},
                {"size", digest.size}, {"argv", argv}, {"log_sha256", digest_regular_file(log).sha256}});
        }
        auto argv = plan.at("link_command").get<std::vector<std::string>>();
        argv.insert(argv.begin() + 1, "--no-default-config");
        const auto link_log = root / "link.log";
        run(argv, link_log);
        const auto output = backend_detail::read_authenticated_input(library, "linked training library changed");
        const auto bytes = output.text();
        auto buffer = llvm::MemoryBuffer::getMemBufferCopy(llvm::StringRef(bytes.data(), bytes.size()));
        auto binary = llvm::object::ObjectFile::createObjectFile(buffer->getMemBufferRef());
        if (!binary)
        {
            throw std::runtime_error(llvm::toString(binary.takeError()));
        }
        const llvm::Triple target(json_text(plan.at("pipeline").at("target_triple")));
        require(!(*binary)->isRelocatableObject() && (*binary)->getArch() == llvm::Triple::x86_64 &&
            ((target.isOSBinFormatCOFF() && (*binary)->isCOFF()) ||
                (target.isOSBinFormatELF() && (*binary)->isELF())), "training library target differs");

        // Replan with an unused filename: all input-derived content must
        // still match, including rederived layouts and guest object hashes.
        const auto check = plan_ee_aot_training_link(metadata, reference_generation, generation_sha256,
            training_batch, batch_sha256, source_root, clang, runtime, profile_runtime_sha256, root / "recheck");
        for (const auto* key : {"generation_sha256", "training_batch_sha256", "input_inventory_sha256",
            "compiler_sha256", "training_compiler_sha256", "profile_runtime_sha256", "pipeline",
            "metadata_sha256", "source_sha256", "objects", "layouts", "dispatch_source", "response_file"})
        {
            require(check.at(key) == plan.at(key), "training link plan changed");
        }
        require(headers(source_root) == header_hashes && environment() == compiler_environment &&
            digest_regular_file(dispatch).sha256 == dispatch_hash &&
            digest_regular_file(response).sha256 == response_hash &&
            digest_regular_file(library).sha256 == output.sha256, "training link evidence changed");
        for (const auto& row : support)
        {
            const auto digest = digest_regular_file(root / path(json_text(row.at("object"))));
            require(digest.sha256 == json_text(row.at("sha256")) && digest.size == json_unsigned(row.at("size")),
                "training support object changed");
        }
        driver_guard.verify();
        runtime_guard.verify();
        const t_json receipt{{"schema", "ps2-ee-ir-aot-link-v1"}, {"complete", true},
            {"plan", plan}, {"plan_sha256", backend_detail::sha256_text(canonical_json(plan))},
            {"compiler_environment", compiler_environment}, {"header_sha256", header_hashes},
            {"resource_directory", generic_path_utf8(resource)}, {"resource_log_sha256", digest_regular_file(resource_log).sha256},
            {"dispatch_sha256", dispatch_hash}, {"response_sha256", response_hash},
            {"support_objects", support}, {"link_argv", argv}, {"link_log_sha256", digest_regular_file(link_log).sha256},
            {"library", generic_path_utf8(library.filename())}, {"library_sha256", output.sha256},
            {"library_size", output.bytes.size()}, {"runtime_launch_allowed", false}, {"profile_qualified", false}};
        write_fresh(root / "training-link.json.tmp", receipt.dump(2) + "\n");
        std::filesystem::rename(root / "training-link.json.tmp", root / "training-link.json");
        return receipt;
    }
}
