#include "ps2_backend/native_emit.h"
#include "ps2_backend/inventory.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <fstream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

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

        std::filesystem::path from_utf8(std::string_view text)
        {
            require(!text.empty() && text.find('\0') == text.npos, "invalid module path");
            return std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(text.data()), text.size()));
        }

        std::string utf8(const std::filesystem::path& path)
        {
            const auto text = path.u8string();
            return std::string(reinterpret_cast<const char*>(text.data()), text.size());
        }

        std::string module_name(const std::filesystem::path& path)
        {
            const auto name = utf8(path.stem());
            require(path.extension() == ".ll" && !name.empty() && name.size() <= 128 &&
                std::all_of(name.begin(), name.end(), [](char ch)
                {
                    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
                }), "unsupported module basename");
            auto folded = name;
            for (char& ch : folded)
            {
                if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch + ('a' - 'A'));
                }
            }
            require(folded != "con" && folded != "prn" && folded != "aux" &&
                folded != "nul" && !(folded.size() == 4 &&
                    (folded.starts_with("com") || folded.starts_with("lpt")) &&
                    folded.back() >= '1' && folded.back() <= '9'), "reserved module basename");
            return folded;
        }

        struct s_module
        {
            std::filesystem::path input;
            std::string name;
            std::string hash;
        };

        void write_receipt(const std::filesystem::path& path, const t_json& receipt)
        {
            std::ofstream stream(path, std::ios::binary);
            stream << receipt.dump(2) << '\n';
            stream.close();
            require(static_cast<bool>(stream), "batch receipt write failed");
        }

        void verify_row(const t_json& row, const s_module& module, const t_json& identity)
        {
            require(row.at("schema") == "ps2-native-module-emission-v1" &&
                row.at("emitter") == "llvm-cpp-sdk" &&
                row.at("llvm_version") == identity.at("target").at("llvm_version") &&
                row.at("target_triple") == identity.at("target").at("triple") &&
                row.at("optimization_level") == identity.at("profile") &&
                row.at("native_target") == (identity.at("profile") == 5 ?
                    identity.at("target") : t_json(nullptr)) &&
                row.at("ir_sha256") == module.hash &&
                row.at("object") == module.name + ".o" &&
                json_boolean(row.at("runtime_launch_allowed")) == false &&
                valid_sha256(json_text(row.at("sha256"))) &&
                json_unsigned(row.at("size_bytes")) > 0, "incompatible module receipt");
        }

        void verify_object(const std::filesystem::path& path, const t_json& row)
        {
            const auto digest = digest_regular_file(path);
            require(digest.sha256 == json_text(row.at("sha256")) &&
                digest.size == json_unsigned(row.at("size_bytes")), "object digest or size differs");
        }
    }

    t_json emit_native_batch(const std::filesystem::path& manifest,
        const std::filesystem::path& output, const std::filesystem::path& emitter,
        unsigned profile, unsigned workers, const std::optional<s_previous_batch>& previous)
    {
        require(profile <= 5 && workers >= 1 && workers <= 64, "invalid profile or worker count");
        const auto manifest_path = std::filesystem::absolute(manifest).lexically_normal();
        const auto manifest_hash = digest_regular_file(manifest_path).sha256;
        const auto inputs = read_manifest(manifest_path);
        require(inputs.is_array() && !inputs.empty() && inputs.size() <= 100000,
            "expected nonempty bounded JSON module list");
        std::vector<s_module> modules;
        std::set<std::string> names;
        for (const auto& entry : inputs)
        {
            auto path = from_utf8(json_text(entry));
            if (!path.is_absolute())
            {
                require(!path.has_root_name() && !path.has_root_directory(), "ambiguous module path");
                path = manifest_path.parent_path() / path;
            }
            path = path.lexically_normal();
            require(names.insert(module_name(path)).second, "duplicate module basename");
            modules.push_back({path, utf8(path.stem()), digest_regular_file(path).sha256});
        }
        const auto destination = std::filesystem::absolute(output).lexically_normal();
        require(!std::filesystem::exists(destination) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(destination)) &&
            std::filesystem::is_directory(destination.parent_path()) &&
            std::filesystem::canonical(destination.parent_path()) == destination.parent_path(),
            "batch output must be fresh with ordinary parent");

        const auto emitter_hash = digest_regular_file(emitter).sha256;
        const t_json identity{{"emitter_sha256", emitter_hash}, {"target", native_target_identity()},
            {"profile", profile}};
        t_json previous_rows = t_json::object();
        std::filesystem::path previous_receipt;
        if (previous)
        {
            require(valid_sha256(previous->receipt_sha256), "invalid previous receipt hash");
            previous_receipt = std::filesystem::absolute(previous->directory).lexically_normal() /
                "native-batch.json";
            require(digest_regular_file(previous_receipt).sha256 == previous->receipt_sha256,
                "previous receipt digest differs");
            const auto old = read_manifest(previous_receipt);
            require(old.at("schema") == "ps2-native-batch-v1" &&
                json_boolean(old.at("complete")) && old.at("identity") == identity &&
                !json_boolean(old.at("runtime_launch_allowed")), "incompatible previous batch");
            for (const auto& row : json_array(old.at("modules")))
            {
                const auto& name = json_text(row.at("name"));
                require(name == utf8(from_utf8(name).filename()) &&
                    module_name(from_utf8(name + ".ll")) != "" &&
                    !previous_rows.contains(name), "invalid previous module name");
                previous_rows[name] = row.at("receipt");
            }
        }

        // Reserve the fresh output directory exclusively. The completion
        // receipt is published last; partial directories cannot be reused.
        require(std::filesystem::create_directory(destination), "batch output appeared");
        try
        {
            std::vector<t_json> rows(modules.size());
            std::atomic<std::size_t> next{};
            std::atomic<bool> stopped{};
            std::exception_ptr failure;
            std::mutex failure_mutex;
            const auto count = std::min<std::size_t>(workers, modules.size());
            const auto work = [&]()
            {
                try
                {
                    for (; !stopped.load();)
                    {
                        const auto index = next.fetch_add(1);
                        if (index >= modules.size())
                        {
                            break;
                        }
                        const auto& module = modules[index];
                        const auto directory = destination / from_utf8(module.name);
                        t_json receipt;
                        bool reused = false;
                        if (previous_rows.contains(module.name) &&
                            previous_rows.at(module.name).at("ir_sha256") == module.hash)
                        {
                            receipt = previous_rows.at(module.name);
                            verify_row(receipt, module, identity);
                            const auto old = previous_receipt.parent_path() / from_utf8(module.name) /
                                from_utf8(module.name + ".o");
                            verify_object(old, receipt);
                            require(std::filesystem::create_directory(directory), "module directory appeared");
                            const auto object = directory / from_utf8(module.name + ".o");
                            std::filesystem::copy_file(old, object);
                            verify_object(object, receipt);
                            write_receipt(directory / "native-emission.json", receipt);
                            reused = true;
                        }
                        else
                        {
                            receipt = emit_native_module(module.input, directory, profile);
                            verify_row(receipt, module, identity);
                        }
                        rows[index] = t_json{{"name", module.name}, {"receipt", receipt}, {"reused", reused}};
                    }
                }
                catch (...)
                {
                    const std::lock_guard lock(failure_mutex);
                    if (!failure)
                    {
                        failure = std::current_exception();
                    }
                    stopped.store(true);
                }
            };
            {
                std::vector<std::jthread> threads;
                threads.reserve(count);
                for (std::size_t i = 0; i < count; ++i)
                {
                    threads.emplace_back(work);
                }
            } // Join all workers before checking or publishing.
            if (failure)
            {
                std::rethrow_exception(failure);
            }
            std::size_t reused = 0;
            for (std::size_t i = 0; i < modules.size(); ++i)
            {
                const auto& module = modules[i];
                require(digest_regular_file(module.input).sha256 == module.hash, "IR changed during batch");
                verify_object(destination / from_utf8(module.name) / from_utf8(module.name + ".o"),
                    rows[i].at("receipt"));
                reused += json_boolean(rows[i].at("reused")) ? 1u : 0u;
            }
            require(digest_regular_file(manifest_path).sha256 == manifest_hash &&
                digest_regular_file(emitter).sha256 == emitter_hash &&
                (!previous || digest_regular_file(previous_receipt).sha256 == previous->receipt_sha256),
                "batch identity changed before completion");
            const t_json receipt{{"schema", "ps2-native-batch-v1"}, {"complete", true},
                {"identity", identity}, {"input_manifest_sha256", manifest_hash},
                {"workers", count}, {"reused_objects", reused}, {"object_count", rows.size()},
                {"previous_manifest_sha256", previous ? t_json(previous->receipt_sha256) : t_json(nullptr)},
                {"modules", rows}, {"runtime_launch_allowed", false}};
            const auto temporary = destination / "native-batch.json.tmp";
            write_receipt(temporary, receipt);
            std::filesystem::rename(temporary, destination / "native-batch.json");
            return receipt;
        }
        catch (...)
        {
            // Only this invocation's newly reserved directory is removed.
            std::error_code ignored;
            std::filesystem::remove_all(destination, ignored);
            throw;
        }
    }
}
