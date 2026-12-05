#include "ps2_backend/native_emit.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/link_plan.h"

#include <llvm/Support/Program.h>

#include <array>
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

        void run_command(const t_json& command, const std::filesystem::path& directory, std::size_t index)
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
            const auto log = directory / ("command-" + std::to_string(index) + ".log");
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
        const std::filesystem::path& directory)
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
        const auto plan = plan_data_link(metadata, batch, receipt_sha256, root, compiler, library);
        const auto headers = header_hashes(root);
        require(std::filesystem::create_directory(dest), "link directory appeared");
        try
        {
            write_file(from_utf8(json_text(plan.at("dispatch_source_path"))),
                json_text(plan.at("dispatch_source")));
            write_file(from_utf8(json_text(plan.at("response_path"))),
                json_text(plan.at("response_file")));
            std::size_t index = 0;
            for (const auto& command : json_array(plan.at("compile_commands")))
            {
                run_command(command, dest, index++);
            }
            run_command(plan.at("link_command"), dest, index);
            const auto result = digest_regular_file(library);
            require(result.size != 0, "empty linked library");
            // Re-plan using an unused filename, so the planner's fresh-output
            // contract remains intact. Compare all input-derived fields.
            const auto check = plan_data_link(metadata, batch, receipt_sha256, root, compiler,
                dest / "revalidation-only");
            for (const char* field : {"metadata_sha256", "batch_sha256", "compiler_sha256",
                "source_sha256", "objects", "dispatch_source", "response_file"})
            {
                require(plan.at(field) == check.at(field), "link plan inputs changed");
            }
            require(header_hashes(root) == headers, "runtime headers changed during link");
            const t_json receipt{{"schema", "ps2-experimental-data-link-v1"},
                {"complete", true}, {"metadata_sha256", plan.at("metadata_sha256")},
                {"batch_sha256", plan.at("batch_sha256")}, {"target", target},
                {"compiler_sha256", plan.at("compiler_sha256")},
                {"source_sha256", plan.at("source_sha256")}, {"header_sha256", headers},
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
