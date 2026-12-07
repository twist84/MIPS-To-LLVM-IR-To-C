#include "ps2_backend/native_vu1.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/file_lock.h"
#include "ps2_backend/process.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <fstream>
#include <regex>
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

        bool absent(const std::filesystem::path& path)
        {
            return !std::filesystem::exists(path) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(path));
        }

        bool inside(const std::filesystem::path& parent, const std::filesystem::path& child)
        {
            const auto relative = child.lexically_relative(parent);
            return !relative.empty() && *relative.begin() != "..";
        }

        std::string hash_bytes(std::string_view bytes)
        {
            c_sha256 hash;
            hash.update(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
            return hash.finish();
        }

        std::string read_bytes(const std::filesystem::path& path, std::uint64_t maximum)
        {
            const auto digest = digest_regular_file(path);
            require(digest.size != 0 && digest.size <= maximum, "invalid VU1 input size");
            std::ifstream input(path, std::ios::binary);
            std::string bytes(static_cast<std::size_t>(digest.size), '\0');
            input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            require(input && input.peek() == std::char_traits<char>::eof() &&
                hash_bytes(bytes) == digest.sha256 &&
                digest_regular_file(path).sha256 == digest.sha256, "VU1 input changed during read");
            return bytes;
        }

        void write_bytes(const std::filesystem::path& path, std::string_view bytes)
        {
            require(absent(path), "VU1 build destination already exists");
            std::ofstream output(path, std::ios::binary);
            output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            output.close();
            require(static_cast<bool>(output), "VU1 artifact write failed");
        }

        struct s_capture
        {
            std::string name, sha256;
            std::uint32_t pc{};
            bool operator==(const s_capture&) const = default;
        };

        std::vector<s_capture> inspect(const std::filesystem::path& directory)
        {
            require(std::filesystem::is_directory(directory) &&
                std::filesystem::canonical(directory) == directory, "invalid VU1 capture directory");
            const std::regex pattern(R"(^([0-9a-f]{4})-([0-9a-f]{16})-(0|[1-9]|1[0-5])\.bin$)");
            std::vector<s_capture> rows;
            for (const auto& file : std::filesystem::directory_iterator(directory))
            {
                if (file.path().extension() != ".bin")
                {
                    continue;
                }
                const auto name = utf8(file.path().filename());
                std::smatch match;
                require(std::regex_match(name, match, pattern), "invalid VU1 capture filename");
                const auto pc = static_cast<std::uint32_t>(std::stoul(match[1].str(), nullptr, 16));
                require(pc < 16384u && (pc & 7u) == 0, "invalid VU1 capture entry");
                const auto bytes = read_bytes(file.path(), 16384u);
                require(bytes.size() == 16384u, "VU1 capture must contain exactly 16 KiB");
                std::uint64_t hash = 14695981039346656037ull;
                for (unsigned char byte : bytes)
                {
                    hash ^= byte;
                    hash *= 1099511628211ull;
                }
                require(hash == std::stoull(match[2].str(), nullptr, 16), "VU1 capture filename hash differs");
                rows.push_back({name, hash_bytes(bytes), pc});
                require(rows.size() <= 65536u, "too many VU1 captures");
            }
            std::sort(rows.begin(), rows.end(), [](const auto& left, const auto& right)
            {
                return left.name < right.name;
            });
            require(!rows.empty(), "no VU1 captures");
            return rows;
        }

        void replace_all(std::string& text, std::string_view old, std::string_view replacement)
        {
            for (std::size_t pos = 0; (pos = text.find(old, pos)) != text.npos; pos += replacement.size())
            {
                text.replace(pos, old.size(), replacement);
            }
        }

        std::string package(std::string source, std::size_t index)
        {
            for (const std::string name : {"ee_vu1_aot_info", "ee_vu1_aot_code", "ee_vu1_program"})
            {
                const auto symbol = "@" + name + "(";
                const auto position = source.find(symbol);
                require(position != source.npos &&
                    source.find(symbol, position + symbol.size()) == source.npos,
                    "unexpected VU1 exported function inventory");
                source.replace(position, symbol.size(), "@" + name + "_" + std::to_string(index) + "(");
            }
            replace_all(source, "dso_local dllexport ", "dso_local hidden ");
            source = std::regex_replace(source, std::regex(R"((^|\n)@_fltused = [^\n]*\n)"), "$1");
#ifndef _WIN32
            source = std::regex_replace(source, std::regex(R"((^|\n)define dso_local (?!hidden ))"),
                "$1define dso_local hidden ");
#endif
            return source;
        }

        std::string table_ir(std::size_t count)
        {
            std::string declarations, rows;
            for (std::size_t index = 0; index < count; ++index)
            {
                const auto suffix = "_" + std::to_string(index);
                const auto info = "@ee_vu1_aot_info" + suffix;
                const auto code = "@ee_vu1_aot_code" + suffix;
                const auto entry = "@ee_vu1_program" + suffix;
                declarations += "declare hidden ptr " + info + "(...)\n";
                declarations += "declare hidden ptr " + code + "(...)\n";
                declarations += "declare hidden i32 " + entry + "(...)\n";
                if (index != 0)
                {
                    rows += ",\n";
                }
                rows += "[4 x ptr] [ptr " + info + ", ptr " + code + ", ptr " + entry + ", ptr null]";
            }
            const auto size = std::to_string(count);
            return declarations + "@programs = private constant [" + size + " x [4 x ptr]] [\n" +
                rows + "\n]\n@table = private constant {i32, i32, ptr} {i32 1, i32 " + size +
                ", ptr @programs}\ndefine dso_local ptr @ee_vu1_aot_static_table_v1() { ret ptr @table }\n";
        }

        s_process_result run_tool(const std::filesystem::path& executable,
            const std::filesystem::path& directory, const std::filesystem::path& log,
            const std::vector<std::string>& arguments)
        {
            s_process_request request;
            request.executable = executable;
            request.working_directory = directory;
            request.log = log;
            request.arguments = arguments;
            request.timeout_ms = 600000u;
            return supervise_process(request);
        }
    }

    t_json build_native_vu1_static(const std::filesystem::path& capture,
        const std::filesystem::path& recompiler, const std::filesystem::path& compiler,
        const std::filesystem::path& output)
    {
        const auto input = std::filesystem::absolute(capture).lexically_normal();
        const auto lifter = std::filesystem::canonical(recompiler);
        const auto driver = std::filesystem::absolute(compiler).lexically_normal();
        const auto driver_file = std::filesystem::canonical(driver);
        const auto dest = std::filesystem::absolute(output).lexically_normal();
        require(std::filesystem::is_directory(dest.parent_path()) &&
            std::filesystem::canonical(dest.parent_path()) == dest.parent_path() &&
            !inside(input, dest) && !inside(dest, input) && !inside(dest, lifter) &&
            !inside(dest, driver_file), "unsafe VU1 static output");
        const auto inputs = inspect(input);
        const auto lifter_hash = digest_regular_file(lifter).sha256;
        const auto compiler_hash = digest_regular_file(driver_file).sha256;
        const c_file_lock lock(dest.parent_path() / (utf8(dest.filename()) + ".native-vu1.lock"));
        require(absent(dest), "VU1 static output must be fresh");
        std::filesystem::path stage;
        for (unsigned i = 1; i <= 4096; ++i)
        {
            const auto candidate = dest.parent_path() /
                (utf8(dest.filename()) + ".native-vu1-stage-" + std::to_string(i));
            if (absent(candidate) && std::filesystem::create_directory(candidate))
            {
                stage = candidate;
                break;
            }
        }
        require(!stage.empty(), "VU1 static staging limit reached");
        const auto staged = stage / "captures";
        const auto publish = stage / "static";
        const auto ir_dir = publish / "ir";
        require(std::filesystem::create_directory(staged) &&
            std::filesystem::create_directory(publish) &&
            std::filesystem::create_directory(ir_dir), "VU1 stage directory appeared");
        const auto version = run_tool(driver_file, stage, stage / "compiler-version.log", {"--driver-mode=gcc", "--version"});
        require(!version.timed_out && version.exit_code == 0, "VU1 compiler version failed");
        const auto compiler_version = read_bytes(stage / "compiler-version.log", 65536u);
        require(compiler_version.find("clang version 22.") != compiler_version.npos,
            "VU1 static compilation requires Clang 22");
#ifdef _WIN32
        constexpr std::string_view extension = ".obj";
#else
        constexpr std::string_view extension = ".o";
#endif
        std::vector<std::string> flags{"--no-default-config", "--driver-mode=gcc", "-O3", "-Wno-override-module"};
#ifndef _WIN32
        flags.emplace_back("-fPIC");
#endif
        const auto compile = [&](const std::filesystem::path& ir, const std::filesystem::path& object)
        {
            const auto before = digest_regular_file(ir).sha256;
            auto args = flags;
            args.insert(args.end(), {"-c", utf8(ir), "-o", utf8(object)});
            const auto result = run_tool(driver_file, stage, stage / (utf8(object.filename()) + ".log"), args);
            require(!result.timed_out && result.exit_code == 0 &&
                digest_regular_file(object).size != 0 && digest_regular_file(ir).sha256 == before,
                "VU1 object compilation failed");
        };
        t_json programs = t_json::array(), interpreter_only = t_json::array();
        std::string manifest = "set(EE_VU1_AOT_OBJECTS\n    \"${CMAKE_CURRENT_LIST_DIR}/table" +
            std::string(extension) + "\"\n";
        for (const auto& item : inputs)
        {
            const auto binary = staged / item.name;
            std::filesystem::copy_file(input / item.name, binary);
            require(digest_regular_file(binary).sha256 == item.sha256, "VU1 staged capture differs");
            const auto raw = stage / (item.name + ".ll");
            const auto result = run_tool(lifter, stage, stage / (item.name + ".log"),
                {utf8(binary), std::to_string(item.pc), utf8(raw)});
            require(!result.timed_out && digest_regular_file(binary).sha256 == item.sha256,
                "VU1 lifter failed or changed capture");
            if (result.exit_code == 3)
            {
                require(absent(raw), "unsupported VU1 capture produced IR");
                interpreter_only.push_back(item.name);
                continue;
            }
            require(result.exit_code == 0, "VU1 lifter failed");
            const auto index = programs.size();
            const auto name = "program_" + std::to_string(index);
            const auto ir = ir_dir / (name + ".ll");
            const auto object_name = name + std::string(extension);
            const auto object = publish / object_name;
            write_bytes(ir, package(read_bytes(raw, 64u * 1024u * 1024u), index));
            compile(ir, object);
            programs.push_back(t_json{{"capture", item.name}, {"capture_sha256", item.sha256},
                {"entry_pc", item.pc}, {"ir_sha256", digest_regular_file(ir).sha256},
                {"object", object_name}, {"object_sha256", digest_regular_file(object).sha256}});
            manifest += "    \"${CMAKE_CURRENT_LIST_DIR}/" + object_name + "\"\n";
        }
        require(!programs.empty(), "no supported VU1 captures");
        const auto table = ir_dir / "table.ll";
        const auto table_object = publish / ("table" + std::string(extension));
        write_bytes(table, table_ir(programs.size()));
        compile(table, table_object);
        manifest += ")\n";
        write_bytes(publish / "vu1-objects.cmake", manifest);
        const t_json receipt{{"schema", "ps2-native-vu1-static-v1"}, {"backend", "llvm"},
            {"table_backend", "llvm"}, {"compiler", compiler_version}, {"compiler_flags", flags},
            {"compiler_sha256", compiler_hash}, {"recompiler_sha256", lifter_hash},
            {"target", "generic"}, {"scalar_readiness", false}, {"register_pilots", 0},
            {"profile_mul_corrections", false}, {"programs", programs},
            {"interpreter_only", interpreter_only}, {"table_sha256", digest_regular_file(table_object).sha256},
            {"table_ir_sha256", digest_regular_file(table).sha256},
            {"manifest_sha256", digest_regular_file(publish / "vu1-objects.cmake").sha256}};
        const auto receipt_bytes = receipt.dump(2) + "\n";
        write_bytes(publish / "vu1-static-receipt.json", receipt_bytes);
        require(inspect(input) == inputs && inspect(staged) == inputs &&
            digest_regular_file(lifter).sha256 == lifter_hash &&
            std::filesystem::canonical(driver) == driver_file &&
            digest_regular_file(driver_file).sha256 == compiler_hash &&
            digest_regular_file(table_object).sha256 == json_text(receipt.at("table_sha256")) &&
            digest_regular_file(table).sha256 == json_text(receipt.at("table_ir_sha256")) &&
            digest_regular_file(publish / "vu1-objects.cmake").sha256 == json_text(receipt.at("manifest_sha256")),
            "VU1 build inputs or table changed");
        for (std::size_t i = 0; i < programs.size(); ++i)
        {
            const auto& row = programs.at(i);
            require(digest_regular_file(publish / json_text(row.at("object"))).sha256 ==
                json_text(row.at("object_sha256")) &&
                digest_regular_file(ir_dir / ("program_" + std::to_string(i) + ".ll")).sha256 ==
                json_text(row.at("ir_sha256")), "VU1 program artifacts changed");
        }
        require(digest_regular_file(publish / "vu1-static-receipt.json").sha256 ==
            hash_bytes(receipt_bytes), "VU1 static receipt changed");
        require(absent(dest), "VU1 static destination appeared during compilation");
        std::filesystem::rename(publish, dest);
        return receipt;
    }
}
