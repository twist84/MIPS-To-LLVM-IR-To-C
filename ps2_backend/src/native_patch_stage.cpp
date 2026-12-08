#include "native_activation_detail.h"
#include "native_patch_compilation.h"
#include "ps2_backend/inventory.h"

#include <fstream>
#include <set>
#include <span>

namespace ps2_backend::native_patch_detail
{
    using native_activation_detail::require;
    using native_activation_detail::utf8;
    using native_activation_detail::from_utf8;
    using native_activation_detail::verify_digest;

    std::string patch_cache_key(const t_json& inputs)
    {
        const auto bytes = canonical_json(inputs);
        return hash_bytes(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
    }

    // Directory names are locators only. Keep the full digest and
    // complete input identity in the authenticated manifest, even
    // when shortening paths for Windows' traditional MAX_PATH limit.
    std::string patch_stage_locator(const t_json& inputs)
    {
        return patch_cache_key(inputs).substr(0, 32);
    }

    void require_patch_cache_directory(const std::filesystem::path& directory)
    {
        require(std::filesystem::is_directory(directory) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(directory)) &&
            std::filesystem::canonical(directory) == directory,
            "redirected patch stage cache directory");
    }

    static const char* patch_library_extension()
    {
#ifdef _WIN32
        return ".dll";
#elif defined(__APPLE__)
        return ".dylib";
#else
        return ".so";
#endif
    }

    // Persist paths relative to the projected session, and rebase only
    // the three known library fields into a fresh private directory.
    t_json patch_stage_receipt(t_json receipt, const std::filesystem::path& folder, bool restore)
    {
        if (!json_boolean(receipt.at("jit")))
        {
            const std::string extension = patch_library_extension();
            const auto convert = [&](t_json& value, const std::string& relative)
            {
                const auto path = (folder / from_utf8(relative)).lexically_normal();
                // The live receipt may use native or generic separators.
                // Only the exact expected absolute path is permitted.
                if (restore)
                {
                    require(value == relative, "invalid cached overlay relative path");
                }
                else
                {
                    require(from_utf8(json_text(value)).lexically_normal() == path,
                        "invalid overlay receipt library path");
                }
                value = restore ? utf8(path) : relative;
            };
            convert(receipt.at("library"), "link/game" + extension);
            if (json_boolean(receipt.at("overlay")))
            {
                auto& admission = receipt.at("admission");
                convert(admission.at("library"), "native-overlay/projected" + extension);
                if (admission.contains("original_library"))
                {
                    convert(admission.at("original_library"), "native-overlay/original" + extension);
                }
            }
        }
        return receipt;
    }

    // Only private runner inputs and their provenance receipts are
    // cached. Never restore acknowledgements or session logs. An AOT
    // cache is a launch partition, not a reusable object generation.
    t_json patch_stage_files(const std::filesystem::path& folder, const t_json& inputs,
        const t_json& receipt)
    {
        require_patch_cache_directory(folder);
        const bool overlay = json_boolean(receipt.at("overlay"));
        const auto lowered = json_unsigned(receipt.at("lowered_functions"));
        if (inputs.at("schema") == "ps2-native-full-stage-inputs-v1")
        {
            require(!overlay && !json_boolean(receipt.at("jit")) &&
                !json_boolean(receipt.at("sparse_lowering")) && receipt.at("admission").is_null() &&
                lowered > 0 && receipt.at("total_functions") == lowered &&
                receipt.at("linked_functions") == lowered, "invalid full patch receipt");
            const auto library = std::string("link/game") + patch_library_extension();
            require(receipt.at("library") == library, "invalid full patch library path");
            t_json result = t_json::object();
            const auto add = [&](const std::string& name, const t_json& expected)
            {
                const auto path = folder / from_utf8(name);
                require_patch_cache_directory(path.parent_path());
                const auto digest = digest_regular_file(path);
                require(digest.size > 0 && expected == digest.sha256, "full patch stage file differs");
                result[name] = t_json{{"sha256", digest.sha256}, {"size", digest.size}};
            };
            add("patched.elf", inputs.at("patch").at("projected_elf_sha256"));
            add("ir/matched-metadata.json", receipt.at("metadata_sha256"));
            add("batch/native-batch.json", receipt.at("batch_sha256"));
            add("link/native-link.json", receipt.at("link_sha256"));
            add(library, receipt.at("library_sha256"));
            const auto meta = read_manifest(folder / "ir/matched-metadata.json");
            const auto batch = read_manifest(folder / "batch/native-batch.json");
            const auto link = read_manifest(folder / "link/native-link.json");
            require(json_unsigned(meta.at("function_count")) == lowered &&
                json_array(meta.at("functions")).size() == lowered &&
                batch.at("schema") == "ps2-native-batch-v1" && json_boolean(batch.at("complete")) &&
                !json_boolean(batch.at("runtime_launch_allowed")) &&
                json_array(batch.at("modules")).size() == lowered &&
                link.at("schema") == "ps2-experimental-data-link-v2" && json_boolean(link.at("complete")) &&
                !json_boolean(link.at("runtime_launch_allowed")) &&
                link.at("metadata_sha256") == receipt.at("metadata_sha256") &&
                link.at("batch_sha256") == receipt.at("batch_sha256") &&
                link.at("library") == std::string("game") + patch_library_extension() &&
                link.at("library_sha256") == receipt.at("library_sha256") &&
                link.at("library_size") == receipt.at("library_size") &&
                result.at(library).at("size") == receipt.at("library_size") &&
                json_unsigned(link.at("function_count")) == lowered &&
                link.at("compiler_sha256") == inputs.at("compiler") &&
                link.at("target") == batch.at("identity").at("target") &&
                batch.at("identity").at("emitter_sha256") == inputs.at("emitter") &&
                batch.at("identity").at("profile") == inputs.at("selection").at("pointer").at("profile"),
                "full patch stage provenance differs");
            return result;
        }
        require(json_boolean(receipt.at("sparse_lowering")) &&
            json_boolean(receipt.at("jit")) != overlay &&
            (overlay ? inputs.at("schema") == "ps2-native-aot-stage-inputs-v1" :
                inputs.at("schema") == "ps2-native-orc-stage-inputs-v1") &&
            (overlay ? json_unsigned(receipt.at("linked_functions")) == lowered :
                receipt.at("library").is_null() && json_unsigned(receipt.at("linked_functions")) == 0) &&
            lowered > 0 && lowered <= 128u, "invalid cached patch stage receipt");
        const auto& admission = receipt.at("admission");
        const auto& plans = json_object(admission.at("plans"));
        require(!plans.empty() && plans.size() <= 256u, "invalid cached patch owner count");
        t_json result = t_json::object();
        const auto add = [&](const std::string& name, const t_json& expected)
        {
            const auto path = folder / from_utf8(name);
            require_patch_cache_directory(path.parent_path());
            const auto digest = digest_regular_file(path);
            require(digest.size != 0 && expected == digest.sha256, "cached patch stage file differs");
            result[name] = t_json{{"sha256", digest.sha256}, {"size", digest.size}};
        };
        add("patched.elf", inputs.at("patch").at("projected_elf_sha256"));
        add("ir/matched-metadata.json", receipt.at("metadata_sha256"));
        add("admission/inventory.txt", admission.at("inventory_sha256"));
        std::set<std::uint32_t> entries;
        for (const auto& [name, plan] : plans)
        {
            const auto entry = patch_pc(plan.at("entry"));
            const auto owner = "owner-" + hex_word(entry);
            const auto original = "original-" + hex_word(entry);
            require(entry != 0 && (name == owner || name == original) &&
                plans.contains(owner), "invalid cached patch owner path");
            if (name == owner)
            {
                require(entries.insert(entry).second, "duplicate cached patch owner");
            }
            const auto prefix = "admission/" + name + "/";
            add(prefix + "plan.txt", plan.at("sha256"));
            if (!overlay || name == original)
            {
                add(prefix + "module.ll", plan.at("ir_sha256"));
                require(result.at(prefix + "module.ll").at("size") == plan.at("ir_size") &&
                    json_unsigned(plan.at("ir_size")) <= 16u * 1024u * 1024u,
                    "cached patch IR size differs");
            }
        }
        require(entries.size() == json_unsigned(receipt.at("lowered_functions")),
            "cached patch owner count differs");
        const auto meta = read_manifest(folder / "ir/matched-metadata.json");
        const auto& functions = json_array(meta.at("functions"));
        require(functions.size() == entries.size() &&
            json_unsigned(meta.at("function_count")) == entries.size(),
            "cached patch metadata count differs");
        for (const auto& fn : functions)
        {
            require(entries.erase(patch_pc(fn.at("vaddr"))) == 1 &&
                json_unsigned(fn.at("unsupported_count")) == 0,
                "cached patch metadata owner differs");
        }
        require(entries.empty(), "cached patch metadata incomplete");
        if (overlay)
        {
            const std::string extension = patch_library_extension();
            const auto library = "link/game" + extension;
            const auto projected = "native-overlay/projected" + extension;
            require(receipt.at("library") == library && admission.at("library") == projected,
                "invalid cached projected library path");
            const auto partition = [&](const std::string& prefix, const std::string& metadata_hash,
                const t_json& batch_hash, const t_json& link_hash, const t_json& library_hash,
                const t_json& library_size, std::uint64_t count)
            {
                add(prefix + "batch/native-batch.json", batch_hash);
                add(prefix + "link/native-link.json", link_hash);
                const auto batch = read_manifest(folder / from_utf8(prefix + "batch/native-batch.json"));
                const auto link = read_manifest(folder / from_utf8(prefix + "link/native-link.json"));
                require(batch.at("schema") == "ps2-native-batch-v1" && json_boolean(batch.at("complete")) &&
                    !json_boolean(batch.at("runtime_launch_allowed")) &&
                    json_array(batch.at("modules")).size() == count &&
                    link.at("schema") == "ps2-experimental-data-link-v2" && json_boolean(link.at("complete")) &&
                    !json_boolean(link.at("runtime_launch_allowed")) &&
                    link.at("metadata_sha256") == metadata_hash && link.at("batch_sha256") == batch_hash &&
                    link.at("library") == "game" + extension &&
                    link.at("library_sha256") == library_hash && link.at("library_size") == library_size &&
                    json_unsigned(link.at("function_count")) == count &&
                    link.at("compiler_sha256") == inputs.at("compiler") &&
                    link.at("target") == batch.at("identity").at("target") &&
                    batch.at("identity").at("emitter_sha256") == inputs.at("emitter") &&
                    batch.at("identity").at("profile") == inputs.at("selection").at("pointer").at("profile"),
                    "cached AOT partition provenance differs");
            };
            partition("", json_text(receipt.at("metadata_sha256")), receipt.at("batch_sha256"),
                receipt.at("link_sha256"), receipt.at("library_sha256"), receipt.at("library_size"), lowered);
            add(library, receipt.at("library_sha256"));
            add(projected, receipt.at("library_sha256"));
            require(result.at(library).at("size") == receipt.at("library_size") &&
                result.at(projected).at("size") == receipt.at("library_size"), "cached AOT library size differs");
            const auto paired = plans.size() - lowered;
            require(admission.contains("original_library") == (paired != 0), "cached paired library presence differs");
            if (paired != 0)
            {
                const auto original = "native-overlay/original" + extension;
                require(admission.at("original_library") == original &&
                    json_unsigned(admission.at("original_linked_functions")) == paired,
                    "invalid cached original library path or count");
                add("original-partition/metadata.json", admission.at("original_metadata_sha256"));
                partition("original-partition/", json_text(admission.at("original_metadata_sha256")),
                    admission.at("original_batch_sha256"), admission.at("original_link_sha256"),
                    admission.at("original_library_sha256"), admission.at("original_library_size"), paired);
                add(original, admission.at("original_library_sha256"));
                require(result.at(original).at("size") == admission.at("original_library_size"),
                    "cached original AOT library size differs");
            }
        }
        return result;
    }

    static void copy_patch_stage(const std::filesystem::path& source, const std::filesystem::path& target,
        const t_json& files)
    {
        require(std::filesystem::create_directory(target), "patch stage destination exists");
        for (const auto& [name, record] : json_object(files))
        {
            const auto path = target / from_utf8(name);
            std::filesystem::create_directories(path.parent_path());
            require_patch_cache_directory(path.parent_path());
            require(std::filesystem::copy_file(source / from_utf8(name), path), "patch stage copy failed");
            verify_digest(path, record.at("sha256"), record.at("size"));
        }
    }

    static const char* patch_stage_schema(const t_json& inputs)
    {
        const auto& schema = inputs.at("schema");
        if (schema == "ps2-native-full-stage-inputs-v1")
        {
            return "ps2-native-full-stage-cache-v1";
        }
        return schema == "ps2-native-aot-stage-inputs-v1" ?
            "ps2-native-aot-stage-cache-v1" : "ps2-native-orc-stage-cache-v1";
    }

    std::optional<t_json> restore_patch_stage(const std::filesystem::path& cache,
        const std::filesystem::path& target, const t_json& inputs)
    {
        if (!std::filesystem::exists(cache) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(cache)))
        {
            return std::nullopt;
        }
        require_patch_cache_directory(cache);
        const auto marker = cache / "manifest.json";
        const auto digest = digest_regular_file(marker);
        const auto manifest = read_manifest(marker);
        const auto schema = patch_stage_schema(inputs);
        require(manifest.at("schema") == schema &&
            manifest.at("inputs") == inputs && manifest.at("key") == patch_cache_key(inputs) &&
            utf8(cache.filename()) == patch_stage_locator(inputs), "patch stage cache identity differs");
        const auto& receipt = manifest.at("receipt");
        const auto files = patch_stage_files(cache, inputs, receipt);
        require(files == manifest.at("files"), "patch stage cache inventory differs");
        copy_patch_stage(cache, target, files);
        require(patch_stage_files(target, inputs, receipt) == files &&
            patch_stage_files(cache, inputs, receipt) == files &&
            digest_regular_file(marker).sha256 == digest.sha256, "patch stage cache changed during restore");
        return patch_stage_receipt(receipt, target, true);
    }

    void publish_patch_stage(const std::filesystem::path& cache,
        const std::filesystem::path& source, const t_json& inputs, const t_json& live_receipt)
    {
        const auto receipt = patch_stage_receipt(live_receipt, source, false);
        const auto files = patch_stage_files(source, inputs, receipt);
        require_patch_cache_directory(cache.parent_path());
        require(utf8(cache.filename()) == patch_stage_locator(inputs), "invalid patch stage locator");
        require(!std::filesystem::exists(cache) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(cache)),
            "patch stage cache publication collision");
        const auto pending = cache.parent_path() / (".pending-" + utf8(cache.filename()));
        require(std::filesystem::create_directory(pending), "patch stage publication pending");
        try
        {
            const auto candidate = pending / "stage";
            copy_patch_stage(source, candidate, files);
            require(patch_stage_files(candidate, inputs, receipt) == files &&
                patch_stage_files(source, inputs, receipt) == files,
                "patch stage changed during publication");
            const auto schema = patch_stage_schema(inputs);
            const t_json manifest{{"schema", schema},
                {"key", patch_cache_key(inputs)}, {"inputs", inputs}, {"receipt", receipt}, {"files", files}};
            std::ofstream output(candidate / "manifest.json", std::ios::binary);
            output << manifest.dump(2) << '\n';
            output.close();
            require(static_cast<bool>(output), "patch stage manifest write failed");
            std::filesystem::rename(candidate, cache);
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(pending, ignored);
            throw;
        }
        std::filesystem::remove(pending);
    }
}
