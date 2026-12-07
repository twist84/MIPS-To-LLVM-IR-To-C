#include "ps2_backend/native_iop.h"
#include "ps2_backend/iop_capture.h"
#include "ps2_backend/native_emit.h"
#include "ps2_backend/file_lock.h"
#include "ps2_backend/process.h"

#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Program.h>

#include <array>
#include <fstream>
#include <iostream>
#include <set>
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
            return std::string(value.begin(), value.end());
        }

        std::filesystem::path from_utf8(std::string_view value)
        {
            return std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(value.data()), value.size()));
        }

        bool contains_path(const std::filesystem::path& parent, const std::filesystem::path& child)
        {
            const auto relative = child.lexically_relative(parent);
            return !relative.empty() && *relative.begin() != "..";
        }

        bool absent(const std::filesystem::path& path)
        {
            return !std::filesystem::exists(path) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(path));
        }

        void write_json(const std::filesystem::path& path, const t_json& value)
        {
            require(absent(path), "IOP evidence destination already exists");
            std::ofstream stream(path, std::ios::binary);
            stream << value.dump(2) << '\n';
            stream.close();
            require(static_cast<bool>(stream), "IOP evidence write failed");
        }

        t_json file_identity(const std::filesystem::path& path)
        {
            const auto digest = digest_regular_file(path);
            require(digest.size != 0, "empty IOP build artifact");
            return t_json{{"sha256", digest.sha256}, {"size", digest.size}};
        }

        void verify_empty_modules(const std::filesystem::path& path)
        {
            require(absent(path) || (std::filesystem::is_directory(path) &&
                std::filesystem::canonical(path) == path && std::filesystem::is_empty(path)),
                "IOP modules destination must be absent or empty; existing libraries are never replaced");
        }

        void link_module(const std::filesystem::path& driver, const std::filesystem::path& library,
            const std::filesystem::path& code, const std::filesystem::path& table,
            const std::filesystem::path& log)
        {
            std::vector<std::string> argv{utf8(driver), "--no-default-config",
                "--driver-mode=gcc", "-shared", "-fuse-ld=lld", "-o",
                utf8(library), utf8(code), utf8(table)};
#ifdef _WIN32
            argv.insert(argv.end(), {"-nostdlib", "-Wl,/noentry", "-Wl,/timestamp:0"});
#endif
            std::vector<llvm::StringRef> args;
            for (const auto& value : argv)
            {
                args.emplace_back(value);
            }
            const auto path = utf8(log);
            const std::array<std::optional<llvm::StringRef>, 3> redirects{
                llvm::StringRef(""), llvm::StringRef(path), llvm::StringRef(path)};
            std::string error;
            const auto status = llvm::sys::ExecuteAndWait(args.front(), args, std::nullopt,
                redirects, 600, 0, &error);
            if (status != 0)
            {
                throw std::runtime_error("IOP native link failed (" + std::to_string(status) +
                    "): " + error + "; see " + path);
            }
        }
    }

    t_json build_native_iop(const std::filesystem::path& capture,
        const std::filesystem::path& recompiler, const std::filesystem::path& compiler,
        const std::filesystem::path& output, bool stream_output)
    {
        const auto inputs = inspect_iop_captures(capture);
        const auto input_root = from_utf8(json_text(inputs.at("capture")));
        const auto lifter = std::filesystem::canonical(recompiler);
        const auto driver = std::filesystem::absolute(compiler).lexically_normal();
        const auto driver_file = std::filesystem::canonical(driver);
        const auto dest = std::filesystem::absolute(output).lexically_normal();
        require(std::filesystem::weakly_canonical(dest) == dest &&
            !contains_path(dest, input_root) && !contains_path(input_root, dest) &&
            !contains_path(dest, lifter) && !contains_path(dest, driver_file),
            "IOP output overlaps inputs or is redirected");
        const auto lifter_identity = file_identity(lifter);
        const auto compiler_identity = file_identity(driver_file);
        const auto target = native_target_identity();
        std::filesystem::create_directories(dest);
        require(std::filesystem::canonical(dest) == dest, "redirected IOP output");
        const c_file_lock lock(dest / ".native-iop.lock");
        const auto modules = dest / "modules";
        verify_empty_modules(modules);
        std::filesystem::path stage;
        for (unsigned i = 1; i <= 4096; ++i)
        {
            const auto candidate = dest / ("native-build-" + std::to_string(i));
            if (absent(candidate) && std::filesystem::create_directory(candidate))
            {
                stage = candidate;
                break;
            }
        }
        require(!stage.empty(), "IOP build evidence limit reached");
        const auto staged = stage / "captures";
        const auto ir = stage / "ir";
        const auto objects = stage / "objects";
        const auto libraries = stage / "modules";
        for (const auto& folder : {staged, ir, objects, libraries})
        {
            require(std::filesystem::create_directory(folder), "IOP stage directory appeared");
        }
        write_json(stage / "capture-plan.json", inputs);
        std::set<std::string> expected_ir;
        for (const auto& row : json_array(inputs.at("modules")))
        {
            const auto& stem = json_text(row.at("stem"));
            const auto binary = staged / (stem + ".bin");
            std::filesystem::copy_file(from_utf8(json_text(row.at("binary_path"))), binary);
            require(digest_regular_file(binary).sha256 == json_text(row.at("binary_sha256")),
                "staged IOP capture differs");
            // The existing lifter reads exactly these three fields with a
            // space-sensitive parser. Keep the full original metadata in
            // the authenticated capture plan, not as ambiguous parser input.
            write_json(staged / (stem + ".json"), t_json{{"name", row.at("name")},
                {"base", row.at("base")}, {"hash", row.at("hash")}});
            expected_ir.insert(stem + ".ll");
            expected_ir.insert(stem + ".table.ll");
        }
        require(inspect_iop_captures(input_root) == inputs, "IOP captures changed before lifting");
        s_process_request request;
        request.executable = lifter;
        request.working_directory = stage;
        request.log = stage / "lifter.log";
        request.arguments = {utf8(staged), utf8(ir)};
        request.timeout_ms = 600000;
        request.relay_output = stream_output;
        const auto lifted = supervise_process(request);
        require(!lifted.timed_out && lifted.exit_code == 0, "IOP lifter failed");
        std::set<std::string> emitted;
        for (const auto& item : std::filesystem::directory_iterator(ir))
        {
            (void)file_identity(item.path());
            emitted.insert(utf8(item.path().filename()));
        }
        require(emitted == expected_ir, "IOP lifter output inventory differs");
        t_json artifacts = t_json::array();
#ifdef _WIN32
        constexpr const char* suffix = ".dll";
#else
        constexpr const char* suffix = ".so";
#endif
        for (const auto& row : json_array(inputs.at("modules")))
        {
            const auto& stem = json_text(row.at("stem"));
            if (stream_output)
            {
                std::cout << "Native backend: Compiling IOP module " << stem << std::endl;
            }
            const auto code = ir / (stem + ".ll");
            const auto table = ir / (stem + ".table.ll");
            const auto code_dir = objects / (stem + "-code");
            const auto table_dir = objects / (stem + "-table");
            // Profile 4 is the existing SDK full O2 IR + O2 backend path.
            const auto code_receipt = emit_native_module(code, code_dir, 4);
            const auto table_receipt = emit_native_module(table, table_dir, 4);
            const auto code_obj = code_dir / from_utf8(json_text(code_receipt.at("object")));
            const auto table_obj = table_dir / from_utf8(json_text(table_receipt.at("object")));
            const auto library = libraries / (stem + suffix);
            link_module(driver, library, code_obj, table_obj, stage / (stem + "-link.log"));
            require(digest_regular_file(code_obj).sha256 == json_text(code_receipt.at("sha256")) &&
                digest_regular_file(table_obj).sha256 == json_text(table_receipt.at("sha256")) &&
                digest_regular_file(code).sha256 == json_text(code_receipt.at("ir_sha256")) &&
                digest_regular_file(table).sha256 == json_text(table_receipt.at("ir_sha256")),
                "IOP emission changed during linking");
            artifacts.push_back(t_json{{"stem", stem}, {"library", utf8(library.filename())},
                {"identity", file_identity(library)}, {"code", code_receipt}, {"table", table_receipt}});
        }
        const t_json receipt{{"schema", "ps2-native-iop-build-v1"}, {"capture_plan", inputs},
            {"lifter", lifter_identity}, {"compiler", compiler_identity}, {"target", target},
            {"profile", 4}, {"artifacts", artifacts}, {"complete", true},
            {"evidence", utf8(stage)}, {"modules", utf8(modules)},
            {"guest_activation", "runtime-linked-text-hash"}};
        // Publish the library inventory as one directory, with its receipt.
        // Failed builds retain private evidence but expose no loadable module
        // directory; existing libraries are never overwritten.
        write_json(libraries / "native-iop-build.json", receipt);
        require(inspect_iop_captures(input_root) == inputs &&
            file_identity(lifter) == lifter_identity && file_identity(driver_file) == compiler_identity &&
            std::filesystem::canonical(driver) == driver_file && native_target_identity() == target,
            "IOP build inputs changed");
        for (const auto& artifact : artifacts)
        {
            require(file_identity(libraries / from_utf8(json_text(artifact.at("library")))) ==
                artifact.at("identity"), "IOP library changed before publication");
        }
        verify_empty_modules(modules);
        if (!absent(modules))
        {
            require(std::filesystem::remove(modules), "cannot retire empty IOP modules directory");
        }
        std::filesystem::rename(libraries, modules);
        return receipt;
    }
}
