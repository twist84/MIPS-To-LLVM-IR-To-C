#include "ps2_backend/link_plan.h"
#include "ps2_backend/inventory.h"

#include <algorithm>
#include <charconv>
#include <limits>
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
            const auto text = path.generic_u8string();
            return std::string(reinterpret_cast<const char*>(text.data()), text.size());
        }

        std::filesystem::path from_utf8(std::string_view text)
        {
            require(!text.empty() && text.find('\0') == text.npos, "invalid path");
            return std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(text.data()), text.size()));
        }

        bool identifier(std::string_view text)
        {
            const auto alpha = [](char ch)
            {
                return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
            };
            return !text.empty() && text.size() <= 256 && alpha(text.front()) &&
                std::all_of(text.begin(), text.end(), [&](char ch)
                { return alpha(ch) || (ch >= '0' && ch <= '9'); });
        }

        std::uint32_t number(const t_json& value)
        {
            std::uint64_t result{};
            if (value.is_string())
            {
                auto text = std::string_view(json_text(value));
                int base = 10;
                if (text.starts_with("0x") || text.starts_with("0X"))
                {
                    base = 16;
                    text.remove_prefix(2);
                }
                require(!text.empty(), "empty dispatch address");
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result, base);
                require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size(),
                    "invalid dispatch address");
            }
            else
            {
                result = json_unsigned(value);
            }
            require(result <= std::numeric_limits<std::uint32_t>::max(), "dispatch address exceeds uint32");
            return static_cast<std::uint32_t>(result);
        }

        std::string hex(std::uint32_t value)
        {
            constexpr char digits[] = "0123456789abcdef";
            std::string result = "0x";
            for (int shift = 28; shift >= 0; shift -= 4)
            {
                result.push_back(digits[(value >> shift) & 15u]);
            }
            return result + "u";
        }

        std::string array(const std::vector<std::uint32_t>& values)
        {
            std::string result;
            for (std::size_t i = 0; i < values.size(); ++i)
            {
                result += i == 0 ? "    " : i % 8 == 0 ? ",\n    " : ", ";
                result += hex(values[i]);
            }
            return result;
        }

        std::string response_arg(const std::filesystem::path& path)
        {
            const auto text = utf8(path);
            require(text.find_first_of("\"\r\n") == text.npos, "unsupported response-file path");
            return "\"" + text + "\"\n";
        }
    }

    static t_json plan_data_link_impl(const std::filesystem::path& metadata,
        const std::filesystem::path& batch, std::string_view receipt_sha256,
        const std::filesystem::path& source, const std::filesystem::path& compiler,
        const std::filesystem::path& output, const t_ir_paths& ir_paths,
        const t_json* verified_source, c_incremental_inventory* inventory)
    {
        const auto meta_path = std::filesystem::absolute(metadata).lexically_normal();
        const auto batch_path = std::filesystem::absolute(batch).lexically_normal();
        const auto receipt_path = batch_path / "native-batch.json";
        const auto meta_hash = digest_regular_file(meta_path).sha256;
        require(valid_sha256(receipt_sha256) &&
            digest_regular_file(receipt_path).sha256 == receipt_sha256, "batch receipt hash differs");
        const auto receipt = read_manifest(receipt_path);
        const auto meta = read_manifest(meta_path);
        require(receipt.at("schema") == "ps2-native-batch-v1" &&
            json_boolean(receipt.at("complete")) && !json_boolean(receipt.at("runtime_launch_allowed")),
            "invalid experimental batch");
        const auto& functions = json_array(meta.at("functions"));
        const auto& rows = json_array(receipt.at("modules"));
        require(!functions.empty() && functions.size() <= 100000 && functions.size() == rows.size() &&
            json_unsigned(receipt.at("object_count")) == rows.size(), "function/object inventory count differs");
        require(ir_paths.empty() || ir_paths.size() == functions.size(), "explicit IR inventory count differs");
        if (verified_source)
        {
            require(ir_paths.empty() && verified_source->at("metadata_sha256") == meta_hash &&
                json_object(verified_source->at("ir_hashes")).size() == functions.size(),
                "verified source inventory differs");
        }
        const auto count = static_cast<std::uint32_t>(functions.size());
        require(number(meta.value("function_count", t_json(count))) == count, "function count differs");

        std::map<std::string, const t_json*> by_name;
        for (const auto& row : rows)
        {
            const auto& name = json_text(row.at("name"));
            require(!name.empty() && name.size() <= 128 &&
                std::all_of(name.begin(), name.end(), [](char ch)
                {
                    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
                }) && by_name.emplace(name, &row.at("receipt")).second, "invalid batch module name");
        }

        std::set<std::string> symbols, used;
        std::vector<std::string> entries;
        std::vector<std::uint32_t> addresses, offsets{0}, pcs;
        t_json objects = t_json::array();
        std::vector<std::filesystem::path> digest_paths;
        std::vector<const t_json*> digest_receipts;
        digest_paths.reserve(functions.size() * 2u);
        digest_receipts.reserve(functions.size());
        std::string response;
        std::string dispatch = "/* Generated by link_native_objects.py --data-dispatch. */\n";
        for (const auto& fn : functions)
        {
            const auto& symbol = json_text(fn.at("host_symbol"));
            require(identifier(symbol) && symbols.insert(symbol).second, "invalid or duplicate host symbol");
            const auto raw = from_utf8(json_text(fn.at("ir_path")));
            auto ir = (raw.is_absolute() ? raw : meta_path.parent_path() / raw).lexically_normal();
            if (!ir_paths.empty())
            {
                require(raw == raw.filename() && ir_paths.contains(utf8(raw)), "missing explicit IR path");
                ir = ir_paths.at(utf8(raw));
                require(ir.is_absolute() && ir.filename() == raw, "explicit IR path basename differs");
            }
            else
            {
                require(ir.parent_path() == meta_path.parent_path(), "IR outside metadata directory");
            }
            require(ir.extension() == ".ll", "invalid IR extension");
            const auto name = utf8(ir.stem());
            require(by_name.contains(name) && used.insert(name).second, "unmatched or duplicate function IR");
            const auto& item = *by_name.at(name);
            require(item.at("schema") == "ps2-native-module-emission-v1" &&
                item.at("emitter") == "llvm-cpp-sdk" &&
                item.at("object") == name + ".o" &&
                item.at("optimization_level") == receipt.at("identity").at("profile") &&
                item.at("target_triple") == receipt.at("identity").at("target").at("triple") &&
                item.at("llvm_version") == receipt.at("identity").at("target").at("llvm_version") &&
                !json_boolean(item.at("runtime_launch_allowed")), "module provenance differs");
            const auto& definitions = json_array(item.at("defined_symbols"));
            require(std::find(definitions.begin(), definitions.end(), t_json(symbol)) != definitions.end(),
                "object receipt does not define function symbol");
            const auto object = batch_path / from_utf8(name) / from_utf8(name + ".o");
            if (verified_source)
            {
                const auto& hashes = verified_source->at("ir_hashes");
                const auto key = utf8(ir.filename());
                require(raw == raw.filename() && hashes.contains(key) &&
                    valid_sha256(json_text(hashes.at(key))) &&
                    item.at("ir_sha256") == hashes.at(key), "module provenance differs");
            }
            else
            {
                digest_paths.push_back(ir);
            }
            digest_paths.push_back(object);
            digest_receipts.push_back(&item);
            objects.push_back(utf8(object));
            response += response_arg(object);
            addresses.push_back(number(fn.at("vaddr")));
            const auto& blocks = json_array(fn.at("block_pcs"));
            require(!blocks.empty() && blocks.size() <= 1000000 &&
                blocks.size() <= std::numeric_limits<std::uint32_t>::max() - pcs.size(),
                "invalid dispatch block count");
            std::set<std::uint32_t> unique;
            for (const auto& block : blocks)
            {
                const auto pc = number(block);
                require(unique.insert(pc).second, "duplicate block PC within function");
                pcs.push_back(pc);
            }
            offsets.push_back(static_cast<std::uint32_t>(pcs.size()));
            entries.push_back(symbol);
            dispatch += "extern unsigned int " + symbol + "(void*, void*);\n";
        }
        std::vector<s_file_digest> digests;
        if (inventory)
        {
            require(verified_source && digest_paths.size() == digest_receipts.size(),
                "incremental object verification requires authenticated source");
            std::vector<s_expected_file> files;
            files.reserve(digest_paths.size());
            for (std::size_t i = 0; i < digest_paths.size(); ++i)
            {
                files.push_back({digest_paths[i], json_text(digest_receipts[i]->at("sha256"))});
            }
            digests = inventory->verify(files).digests;
        }
        else
        {
            digests = digest_regular_files(digest_paths);
        }
        for (std::size_t i = 0; i < digest_receipts.size(); ++i)
        {
            const auto& item = *digest_receipts[i];
            if (!verified_source)
            {
                require(item.at("ir_sha256") == digests[i * 2u].sha256, "module provenance differs");
            }
            const auto& object_digest = digests[verified_source ? i : i * 2u + 1u];
            require(item.at("sha256") == object_digest.sha256 &&
                json_unsigned(item.at("size_bytes")) == object_digest.size && object_digest.size != 0,
                "object digest or size differs");
        }
        dispatch += "const unsigned int ee_dispatch_data_function_count = " + std::to_string(count) + "u;\n";
        dispatch += "const unsigned int ee_dispatch_data_entry_point = " + hex(number(meta.at("entry_point"))) + ";\n";
        dispatch += "const unsigned int ee_dispatch_data_functions_discovered = " +
            std::to_string(number(meta.value("functions_discovered", t_json(count)))) + "u;\n";
        dispatch += "const unsigned int ee_dispatch_data_vaddrs[] = {\n" + array(addresses) + "\n};\n";
        dispatch += "const unsigned int ee_dispatch_data_block_offsets[] = {\n" + array(offsets) + "\n};\n";
        dispatch += "const unsigned int ee_dispatch_data_block_pcs[] = {\n" + array(pcs) + "\n};\n";
        dispatch += "unsigned int (*const ee_dispatch_data_entries[])(void*, void*) = {\n";
        for (const auto& symbol : entries)
        {
            dispatch += "    " + symbol + ",\n";
        }
        dispatch += "};\n";

        const auto root = std::filesystem::canonical(source);
        // Preserve the driver basename (clang++ may be a symlink to clang).
        const auto driver = std::filesystem::absolute(compiler).lexically_normal();
        const auto driver_hash = digest_regular_file(std::filesystem::canonical(driver)).sha256;
        const auto dest = std::filesystem::absolute(output).lexically_normal();
#ifdef _WIN32
        auto driver_name = utf8(driver.filename());
        for (char& ch : driver_name)
        {
            if (ch >= 'A' && ch <= 'Z')
            {
                ch = static_cast<char>(ch + ('a' - 'A'));
            }
        }
        require(driver_name == "clang++.exe" || driver_name == "clang++", "Windows requires clang++");
#endif
        require(!std::filesystem::exists(dest) && !std::filesystem::is_symlink(
            std::filesystem::symlink_status(dest)), "link output must be fresh");
        const auto data_source = from_utf8(utf8(dest) + ".dispatch-data.c");
        const auto data_object = from_utf8(utf8(dest) + ".dispatch-data.o");
        const auto response_path = from_utf8(utf8(dest) + ".objects.rsp");
        const std::vector<std::string> includes{"-I" + utf8(root / "include"),
            "-I" + utf8(root / "include/ee"), "-I" + utf8(root / "src/runtime")};
        std::vector<std::string> runtime_flags{"-std=c++23", "-O2"};
        std::vector<std::string> data_flags{"-x", "c", "-O0"};
        std::vector<std::string> link{utf8(driver), "-std=c++23", "-O2"};
#ifdef _WIN32
        link.push_back("-shared");
#elif defined(__APPLE__)
        link.insert(link.end(), {"-dynamiclib", "-fPIC"});
        runtime_flags.push_back("-fPIC");
        data_flags.push_back("-fPIC");
#else
        link.insert(link.end(), {"-shared", "-fPIC", "-Wl,--no-undefined"});
        runtime_flags.push_back("-fPIC");
        data_flags.push_back("-fPIC");
#endif
        link.insert(link.end(), includes.begin(), includes.end());
        link.push_back("@" + utf8(response_path));
        t_json commands = t_json::array();
        t_json source_hashes = t_json::object();
        std::vector<std::string> compile_data{utf8(driver)};
        compile_data.insert(compile_data.end(), data_flags.begin(), data_flags.end());
        compile_data.insert(compile_data.end(), {"-c", utf8(data_source), "-o", utf8(data_object)});
        commands.push_back(compile_data);
        for (const char* relative : {"src/runtime/ee_memory.cpp", "src/runtime/ee_unaligned.cpp",
            "src/runtime/ee_exceptions.cpp", "src/runtime/ee_vu0.cpp", "src/ee/recompiled_functions.cpp",
            "src/ee/ee_dispatcher.cpp", "src/runtime/ee_dispatch_data_glue.cpp"})
        {
            const auto path = root / relative;
            source_hashes[relative] = digest_regular_file(path).sha256;
            const auto object = utf8(dest) + "." + utf8(path.stem()) + ".o";
            std::vector<std::string> command{utf8(driver)};
            command.insert(command.end(), runtime_flags.begin(), runtime_flags.end());
            command.insert(command.end(), includes.begin(), includes.end());
            command.insert(command.end(), {"-c", utf8(path), "-o", object});
            commands.push_back(command);
            link.push_back(object);
        }
        link.push_back(utf8(data_object));
        link.insert(link.end(), {"-o", utf8(dest)});
        require(digest_regular_file(meta_path).sha256 == meta_hash &&
            digest_regular_file(receipt_path).sha256 == receipt_sha256, "link inputs changed");
        return t_json{{"schema", "ps2-experimental-data-link-plan-v1"}, {"metadata_sha256", meta_hash},
            {"batch_sha256", receipt_sha256}, {"compiler_sha256", driver_hash}, {"source_sha256", source_hashes},
            {"objects", objects}, {"dispatch_source", dispatch}, {"dispatch_source_path", utf8(data_source)},
            {"response_file", response}, {"response_path", utf8(response_path)}, {"compile_commands", commands},
            {"link_command", link}, {"runtime_launch_allowed", false}};
    }

    t_json plan_data_link(const std::filesystem::path& metadata,
        const std::filesystem::path& batch, std::string_view receipt_sha256,
        const std::filesystem::path& source, const std::filesystem::path& compiler,
        const std::filesystem::path& output, const t_ir_paths& ir_paths)
    {
        return plan_data_link_impl(metadata, batch, receipt_sha256, source, compiler, output, ir_paths, nullptr, nullptr);
    }

    t_json plan_data_link_verified_source(const std::filesystem::path& metadata,
        const std::filesystem::path& batch, std::string_view receipt_sha256,
        const std::filesystem::path& source, const std::filesystem::path& compiler,
        const std::filesystem::path& output, const t_json& verified_source,
        c_incremental_inventory* inventory)
    {
        return plan_data_link_impl(metadata, batch, receipt_sha256, source, compiler, output, {}, &verified_source, inventory);
    }
}
