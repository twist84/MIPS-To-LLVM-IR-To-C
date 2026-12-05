#include "ps2_backend/native_emit.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/link_plan.h"

#include <llvm/Support/Program.h>

#include <array>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

namespace ps2_backend
{
    namespace
    {
        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        std::string utf8(const std::filesystem::path& path)
        {
            const auto value = path.u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }

        std::filesystem::path from_utf8(std::string_view text)
        {
            require(!text.empty() && text.find('\0') == text.npos, "invalid path");
            return std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(text.data()), text.size()));
        }

        void write_file(const std::filesystem::path& path, std::string_view text)
        {
            require(!std::filesystem::exists(path), "link output already exists");
            std::ofstream stream(path, std::ios::binary);
            stream.write(text.data(), static_cast<std::streamsize>(text.size()));
            stream.close();
            require(static_cast<bool>(stream), "link output write failed");
        }

        t_json header_hashes(const std::filesystem::path& source)
        {
            t_json result = t_json::object();
            for (const char* name : {"include", "src/runtime"})
            {
                const auto root = source / name;
                require(std::filesystem::is_directory(root), "missing runtime header root");
                for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
                {
                    require(!entry.is_symlink(), "redirected runtime header entry");
                    const auto extension = entry.path().extension();
                    if (entry.is_regular_file() && (extension == ".h" || extension == ".hpp" ||
                        extension == ".inc" || extension == ".inl"))
                    {
                        result[utf8(entry.path().lexically_relative(source))] =
                            digest_regular_file(entry.path()).sha256;
                    }
                }
            }
            return result;
        }

        void run_command(const t_json& command, const std::filesystem::path& directory, std::size_t index,
                         const std::optional<std::filesystem::path>& stdout_file = {})
        {
            const auto values = command.get<std::vector<std::string>>();
            require(!values.empty(), "empty compiler argv");
            std::vector<llvm::StringRef> args;
            args.reserve(values.size());
            for (const auto& value : values)
            {
                require(value.find('\0') == value.npos, "invalid compiler argument");
                args.emplace_back(value);
            }
            const auto log = stdout_file.value_or(directory / ("command-" + std::to_string(index) + ".log"));
            const auto log_path = utf8(log);
            // Keep stdout reserved for the machine-readable receipt. LLVM
            // uses native process creation, not shell evaluation.
            const std::array<std::optional<llvm::StringRef>, 3> redirects{
                llvm::StringRef(""), llvm::StringRef(log_path), std::nullopt};
            std::string error;
            const int status = llvm::sys::ExecuteAndWait(args.front(), args, std::nullopt,
                redirects, 600, 0, &error);
            if (status != 0)
            {
                std::ifstream stream(log, std::ios::binary);
                std::array<char, 4096> text{};
                stream.read(text.data(), static_cast<std::streamsize>(text.size()));
                throw std::runtime_error("native link command " + std::to_string(index) +
                    " failed (" + std::to_string(status) + "): " + error + " " +
                    std::string(text.data(), static_cast<std::size_t>(stream.gcount())));
            }
        }
    }

    t_json execute_data_link(const std::filesystem::path& metadata,
        const std::filesystem::path& batch, std::string_view receipt_sha256,
        const std::filesystem::path& source, const std::filesystem::path& compiler,
        const std::filesystem::path& directory, const std::optional<s_previous_batch>& previous,
        const t_ir_paths& ir_paths)
    {
        const auto dest = std::filesystem::absolute(directory).lexically_normal();
        const auto root = std::filesystem::canonical(source);
        require(std::filesystem::is_directory(dest.parent_path()) &&
            std::filesystem::canonical(dest.parent_path()) == dest.parent_path() &&
            !std::filesystem::exists(dest) && !std::filesystem::is_symlink(
                std::filesystem::symlink_status(dest)), "link directory must be fresh");
#ifdef _WIN32
        const auto library = dest / "game.dll";
#elif defined(__APPLE__)
        const auto library = dest / "game.dylib";
#else
        const auto library = dest / "game.so";
#endif
        const auto batch_receipt = read_manifest(batch / "native-batch.json");
        const auto target = native_target_identity();
        require(batch_receipt.at("identity").at("target") == target,
            "batch target differs from current LLVM SDK/host");
        const auto plan = plan_data_link(metadata, batch, receipt_sha256, root, compiler, library, ir_paths);
        const auto headers = header_hashes(root);
        // Capture inputs that can affect native compilation independently of
        // guest IR. Preprocessed contents also bind transitive SDK headers
        // and compiler-defined macros, not just repository headers.
        const auto environment = []()
        {
            t_json values = t_json::object();
            for (const char* name : {"PATH", "INCLUDE", "LIB", "LIBPATH", "CPATH",
                "CPLUS_INCLUDE_PATH", "CXXFLAGS", "SDKROOT", "LIBRARY_PATH",
                "COMPILER_PATH", "GCC_EXEC_PREFIX", "VCToolsInstallDir",
                "WindowsSdkDir", "WindowsSDKVersion", "CL", "_CL_", "SOURCE_DATE_EPOCH"})
            {
                const char* value = std::getenv(name);
                values[name] = value == nullptr ? t_json(nullptr) : t_json(value);
            }
            return values;
        };
        const auto compiler_environment = environment();
        const t_json compile_identity{{"compiler_sha256", plan.at("compiler_sha256")},
            {"target", target}, {"source_root", utf8(root)}, {"environment", compiler_environment}};
        t_json old_objects = t_json::object();
        std::filesystem::path old_receipt;
        if (previous)
        {
            old_receipt = std::filesystem::absolute(previous->directory).lexically_normal() / "native-link.json";
            require(valid_sha256(previous->receipt_sha256) &&
                digest_regular_file(old_receipt).sha256 == previous->receipt_sha256,
                "previous link receipt digest differs");
            const auto old = read_manifest(old_receipt);
            require(old.at("schema") == "ps2-experimental-data-link-v2" &&
                json_boolean(old.at("complete")) && !json_boolean(old.at("runtime_launch_allowed")),
                "invalid previous link receipt");
            if (old.at("compile_identity") == compile_identity)
            {
                old_objects = old.at("runtime_objects");
                (void)json_object(old_objects);
            }
        }
        require(std::filesystem::create_directory(dest), "link directory appeared");
        try
        {
            write_file(from_utf8(json_text(plan.at("dispatch_source_path"))),
                json_text(plan.at("dispatch_source")));
            write_file(from_utf8(json_text(plan.at("response_path"))),
                json_text(plan.at("response_file")));
            std::size_t index = 0;
            std::size_t reused = 0;
            t_json runtime_objects = t_json::object();
            for (const auto& command : json_array(plan.at("compile_commands")))
            {
                if (index == 0)
                {
                    // Dispatch data depends on the guest inventory; always
                    // regenerate it, even if every runtime object is reused.
                    run_command(command, dest, index++);
                    continue;
                }
                auto argv = command.get<std::vector<std::string>>();
                require(argv.size() >= 5 && argv[argv.size() - 4] == "-c" &&
                    argv[argv.size() - 2] == "-o", "unexpected runtime compiler command");
                const auto source_path = from_utf8(argv[argv.size() - 3]);
                const auto object_path = from_utf8(argv.back());
                const auto key = utf8(source_path.stem());
                const auto object_name = utf8(object_path.filename());
                require(object_path.parent_path() == dest &&
                    !runtime_objects.contains(key), "unexpected runtime object path");

                // Compile exactly the preprocessed snapshot used in the key,
                // preventing a different header expansion from being cached.
                auto preprocess = argv;
                preprocess[preprocess.size() - 4] = "-E";
                preprocess.resize(preprocess.size() - 2);
                const auto snapshot = dest / (key + ".ii");
                run_command(t_json(preprocess), dest, index * 2 + 100, snapshot);
                const auto preprocessed_hash = digest_regular_file(snapshot).sha256;
                auto flags = argv;
                flags.resize(flags.size() - 4);
                const t_json identity{{"argv", flags}, {"source", utf8(source_path)},
                    {"preprocessed_sha256", preprocessed_hash}};
                bool hit = false;
                if (old_objects.contains(key))
                {
                    const auto& old = old_objects.at(key);
                    if (old.at("identity") == identity)
                    {
                        // Never accept a receipt-controlled relative path.
                        // The library filename is fixed for this platform.
                        const auto old_name = utf8(library.filename()) + "." + key + ".o";
                        require(old.at("object") == old_name, "invalid previous runtime object path");
                        const auto prior = old_receipt.parent_path() / from_utf8(old_name);
                        const auto digest = digest_regular_file(prior);
                        require(old.at("sha256") == digest.sha256 &&
                            json_unsigned(old.at("size_bytes")) == digest.size &&
                            digest.size != 0, "previous runtime object digest differs");
                        require(std::filesystem::copy_file(prior, object_path), "runtime object copy failed");
                        require(digest_regular_file(object_path).sha256 == digest.sha256,
                            "copied runtime object digest differs");
                        hit = true;
                        ++reused;
                    }
                }
                if (!hit)
                {
                    auto compile = flags;
                    compile.insert(compile.end(), {"-x", "c++-cpp-output", "-c",
                        utf8(snapshot), "-o", utf8(object_path)});
                    run_command(t_json(compile), dest, index * 2 + 101);
                }
                const auto digest = digest_regular_file(object_path);
                require(digest.size != 0 && digest_regular_file(snapshot).sha256 == preprocessed_hash,
                    "runtime object or preprocessed snapshot differs");
                runtime_objects[key] = t_json{{"identity", identity}, {"object", object_name},
                    {"sha256", digest.sha256}, {"size_bytes", digest.size}, {"reused", hit}};
                std::filesystem::remove(snapshot);
                ++index;
            }
            run_command(plan.at("link_command"), dest, index);
            const auto result = digest_regular_file(library);
            require(result.size != 0, "empty linked library");
            // Re-plan using an unused filename, so the planner's fresh-output
            // contract remains intact. Compare all input-derived fields.
            const auto check = plan_data_link(metadata, batch, receipt_sha256, root, compiler,
                dest / "revalidation-only", ir_paths);
            for (const char* field : {"metadata_sha256", "batch_sha256", "compiler_sha256",
                "source_sha256", "objects", "dispatch_source", "response_file"})
            {
                require(plan.at(field) == check.at(field), "link plan inputs changed");
            }
            require(header_hashes(root) == headers && environment() == compiler_environment &&
                (!previous || digest_regular_file(old_receipt).sha256 == previous->receipt_sha256),
                "runtime headers, environment or prior receipt changed during link");
            for (const auto& [key, row] : json_object(runtime_objects))
            {
                (void)key;
                const auto digest = digest_regular_file(dest / from_utf8(json_text(row.at("object"))));
                require(row.at("sha256") == digest.sha256 && json_unsigned(row.at("size_bytes")) == digest.size,
                    "runtime object changed before receipt publication");
            }
            const t_json receipt{{"schema", "ps2-experimental-data-link-v2"},
                {"complete", true}, {"metadata_sha256", plan.at("metadata_sha256")},
                {"batch_sha256", plan.at("batch_sha256")}, {"target", target},
                {"compiler_sha256", plan.at("compiler_sha256")},
                {"source_sha256", plan.at("source_sha256")}, {"header_sha256", headers},
                {"compile_identity", compile_identity}, {"runtime_objects", runtime_objects},
                {"reused_runtime_objects", reused},
                {"function_count", plan.at("objects").size()},
                {"library", utf8(library.filename())}, {"library_sha256", result.sha256},
                {"library_size", result.size}, {"runtime_launch_allowed", false}};
            const auto temporary = dest / "native-link.json.tmp";
            write_file(temporary, receipt.dump(2) + "\n");
            std::filesystem::rename(temporary, dest / "native-link.json");
            return receipt;
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(dest, ignored);
            throw;
        }
    }
}
