#include "ps2_backend/native_emit.h"
#include "ps2_backend/file_lock.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/link_plan.h"
#include "ps2_backend/provenance.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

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
            return std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(text.data()), text.size()));
        }

        bool valid_generation(std::string_view name)
        {
            return name.starts_with("generation-") && name.size() > 11 && name.size() <= 128 &&
                std::all_of(name.begin() + 11, name.end(), [](char ch)
                {
                    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
                        ch == '_' || ch == '-';
                });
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

        t_json environment()
        {
            t_json result = t_json::object();
            for (const char* name : {"PATH", "INCLUDE", "LIB", "LIBPATH", "CPATH",
                "CPLUS_INCLUDE_PATH", "CXXFLAGS", "SDKROOT", "LIBRARY_PATH",
                "COMPILER_PATH", "GCC_EXEC_PREFIX", "VCToolsInstallDir",
                "WindowsSdkDir", "WindowsSDKVersion", "CL", "_CL_", "SOURCE_DATE_EPOCH"})
            {
                const char* value = std::getenv(name);
                result[name] = value == nullptr ? t_json(nullptr) : t_json(value);
            }
            return result;
        }

        void verify_digest(const std::filesystem::path& path, const t_json& hash, const t_json& size)
        {
            const auto actual = digest_regular_file(path);
            require(hash == actual.sha256 && json_unsigned(size) == actual.size &&
                actual.size > 0, "generation artifact differs");
        }

        void replace_pointer(const std::filesystem::path& cache, const t_json& pointer)
        {
            const auto active = cache / "native-active.json";
            if (std::filesystem::exists(active) ||
                std::filesystem::is_symlink(std::filesystem::symlink_status(active)))
            {
                (void)digest_regular_file(active);
            }
            const auto staging = cache / ".native-active-staging";
            require(std::filesystem::create_directory(staging), "active pointer staging exists");
            try
            {
                const auto file = staging / "pointer.json";
                std::ofstream stream(file, std::ios::binary);
                stream << pointer.dump(2) << '\n';
                stream.close();
                require(static_cast<bool>(stream), "active pointer write failed");
#ifdef _WIN32
                require(MoveFileExW(file.c_str(), active.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0, "active pointer replacement failed");
#else
                std::filesystem::rename(file, active);
#endif
            }
            catch (...)
            {
                std::error_code ignored;
                std::filesystem::remove_all(staging, ignored);
                throw;
            }
            std::error_code ignored;
            std::filesystem::remove(staging, ignored);
        }
    }

    t_json select_native_generation(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile,
        const std::optional<s_previous_batch>& candidate)
    {
        const c_file_lock ir_lock(shared_ir_lock_path(metadata));
        const auto cache = std::filesystem::absolute(directory).lexically_normal();
        require(std::filesystem::is_directory(cache) && std::filesystem::canonical(cache) == cache,
            "native generation cache must be an ordinary existing directory");
        const c_file_lock pointer_lock(cache / ".native-active.lock");
        const auto active = cache / "native-active.json";
        const auto meta = std::filesystem::absolute(metadata).lexically_normal();
        const auto root = std::filesystem::canonical(source);
        std::string name, expected_hash;
        if (candidate)
        {
            name = utf8(candidate->directory);
            expected_hash = candidate->receipt_sha256;
        }
        else
        {
            const auto pointer = read_manifest(active);
            require(pointer.at("schema") == "ps2-native-active-v1" &&
                pointer.at("metadata") == utf8(meta) &&
                json_unsigned(pointer.at("profile")) == profile &&
                !json_boolean(pointer.at("runtime_launch_allowed")), "incompatible active pointer");
            name = json_text(pointer.at("generation"));
            expected_hash = json_text(pointer.at("generation_sha256"));
        }
        require(valid_generation(name) && valid_sha256(expected_hash), "invalid generation name or digest");
        const auto generation = cache / from_utf8(name);
        const auto marker = generation / "generation.json";
        require(digest_regular_file(marker).sha256 == expected_hash, "generation receipt digest differs");
        const auto receipt = read_manifest(marker);
        const auto current = [&]()
        {
            return verify_shared_source(elf, meta, translation_sources(elf, recompiler, root, tools, false));
        };
        const auto inputs = current();
        const auto emitter_hash = digest_regular_file(emitter).sha256;
        const auto compiler_hash = digest_regular_file(std::filesystem::canonical(compiler)).sha256;
        const auto target = native_target_identity();
        require(receipt.at("schema") == "ps2-native-source-generation-v1" &&
            json_boolean(receipt.at("complete")) && !json_boolean(receipt.at("runtime_launch_allowed")) &&
            json_unsigned(receipt.at("profile")) == profile && receipt.at("inputs") == inputs &&
            receipt.at("target") == target && receipt.at("emitter_sha256") == emitter_hash &&
            receipt.at("compiler_sha256") == compiler_hash, "stale native generation");
        const auto batch_dir = generation / "batch";
        const auto batch_path = batch_dir / "native-batch.json";
        const auto batch_hash = digest_regular_file(batch_path).sha256;
        const auto batch = read_manifest(batch_path);
        require(receipt.at("batch_sha256") == batch_hash &&
            batch.at("identity").at("emitter_sha256") == emitter_hash &&
            batch.at("identity").at("target") == target &&
            json_unsigned(batch.at("identity").at("profile")) == profile, "batch identity differs");
        const auto linked_path = generation / "link" / "native-link.json";
        const auto linked_hash = digest_regular_file(linked_path).sha256;
        const auto linked = read_manifest(linked_path);
#ifdef _WIN32
        const std::string library_name = "game.dll";
#elif defined(__APPLE__)
        const std::string library_name = "game.dylib";
#else
        const std::string library_name = "game.so";
#endif
        const auto library = generation / "link" / library_name;
        require(receipt.at("link_sha256") == linked_hash &&
            linked.at("schema") == "ps2-experimental-data-link-v2" &&
            json_boolean(linked.at("complete")) && !json_boolean(linked.at("runtime_launch_allowed")) &&
            linked.at("library") == library_name && receipt.at("library") == "link/" + library_name &&
            linked.at("batch_sha256") == batch_hash && linked.at("target") == target &&
            linked.at("metadata_sha256") == inputs.at("metadata_sha256") &&
            linked.at("compiler_sha256") == compiler_hash &&
            linked.at("library_sha256") == receipt.at("library_sha256") &&
            linked.at("library_size") == receipt.at("library_size"), "linked identity differs");
        verify_digest(library, receipt.at("library_sha256"), receipt.at("library_size"));
        const auto plan = plan_data_link(meta, batch_dir, batch_hash, root, compiler,
            generation / "link" / "validation-only");
        require(linked.at("source_sha256") == plan.at("source_sha256") &&
            linked.at("function_count") == plan.at("objects").size() &&
            linked.at("header_sha256") == header_hashes(root) &&
            linked.at("compile_identity").at("environment") == environment() &&
            linked.at("compile_identity").at("source_root") == utf8(root), "current link inputs differ");
        const auto& runtime_objects = json_object(linked.at("runtime_objects"));
        require(runtime_objects.size() == 7, "incomplete runtime inventory");
        for (const char* key : {"ee_memory", "ee_unaligned", "ee_exceptions", "ee_vu0",
            "recompiled_functions", "ee_dispatcher", "ee_dispatch_data_glue"})
        {
            const auto& row = runtime_objects.at(key);
            const auto filename = library_name + "." + key + ".o";
            require(row.at("object") == filename, "invalid runtime object name");
            verify_digest(generation / "link" / filename, row.at("sha256"), row.at("size_bytes"));
        }
        require(current() == inputs && digest_regular_file(marker).sha256 == expected_hash &&
            digest_regular_file(batch_path).sha256 == batch_hash &&
            digest_regular_file(linked_path).sha256 == linked_hash &&
            digest_regular_file(emitter).sha256 == emitter_hash &&
            digest_regular_file(std::filesystem::canonical(compiler)).sha256 == compiler_hash,
            "generation inputs changed before selection");
        verify_digest(library, receipt.at("library_sha256"), receipt.at("library_size"));
        const t_json pointer{{"schema", "ps2-native-active-v1"}, {"generation", name},
            {"generation_sha256", expected_hash}, {"metadata", utf8(meta)}, {"profile", profile},
            {"runtime_launch_allowed", false}};
        if (candidate)
        {
            replace_pointer(cache, pointer);
        }
        return t_json{{"pointer", pointer}, {"library", utf8(library)},
            {"library_sha256", receipt.at("library_sha256")}, {"runtime_launch_allowed", false}};
    }
}
