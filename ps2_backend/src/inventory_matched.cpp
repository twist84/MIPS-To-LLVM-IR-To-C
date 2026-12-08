#include "inventory_detail.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <limits>
#include <set>

namespace ps2_backend
{
    namespace
    {
        using inventory_detail::require;
        using inventory_detail::present;
        using inventory_detail::ordinary_directory;

        std::string filename(const std::filesystem::path& path)
        {
            const auto value = path.filename().u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }

        bool valid_name(std::string_view name, std::string_view suffix)
        {
            if (name.size() <= suffix.size() || !name.ends_with(suffix) ||
                !std::all_of(name.begin(), name.end(), [](char ch)
                {
                    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
                }))
            {
                return false;
            }
            return true;
        }

        t_options hash_map(const t_json& data, std::string_view suffix)
        {
            t_options result;
            for (const auto& [name, hash] : json_object(data))
            {
                require(valid_name(name, suffix) && valid_sha256(json_text(hash)), "invalid module identity");
                result.emplace(name, json_text(hash));
            }
            require(!result.empty(), "empty module inventory");
            return result;
        }

        std::filesystem::path scope(const std::filesystem::path& folder)
        {
            ordinary_directory(folder);
            const auto arm = folder.parent_path();
            const auto generation = arm.parent_path();
            const auto game = generation.parent_path();
            const auto id = filename(generation);
            const auto tail = std::string_view(id).substr(std::min(id.size(), std::size_t{8}));
            require((filename(folder) == "ir" || filename(folder) == "objects") &&
                (filename(arm) == "original" || filename(arm) == "projected") &&
                id.starts_with("matched-") && tail.size() == 24 &&
                std::all_of(tail.begin(), tail.end(), [](char ch)
                { return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'); }) &&
                filename(game.parent_path()) == "patches" &&
                filename(game.parent_path().parent_path()) == "generated", "invalid matched inventory scope");
            ordinary_directory(game);
            return game;
        }
    }

    t_module_paths resolve_module_inventory(const std::filesystem::path& raw, const t_options& expected,
                                      const std::map<std::string, std::uint64_t>& sizes)
    {
        const auto folder = std::filesystem::absolute(raw).lexically_normal();
        const auto game = scope(folder);
        const auto kind = filename(folder);
        const std::string suffix = kind == "ir" ? ".ll" : ".o";
        const auto inventory = folder / (kind == "ir" ? "ee_functions.json" : "objects.json");
        const auto index = folder / "shared-modules.json";
        require(!expected.empty(), "empty expected inventory");
        for (const auto& [name, hash] : expected)
        {
            require(valid_name(name, suffix) && valid_sha256(hash), "invalid expected module identity");
        }
        require(sizes.empty() || sizes.size() == expected.size(), "invalid object size inventory");
        const auto verify = [&](const std::filesystem::path& path, const std::string& name,
                                const std::string& hash)
        {
            const auto digest = digest_regular_file(path);
            require(digest.sha256 == hash, "module digest mismatch");
            if (!sizes.empty())
            {
                require(sizes.contains(name) && digest.size == sizes.at(name), "module size mismatch");
            }
        };
        const auto inventory_hash = digest_regular_file(inventory).sha256;
        const bool shared = present(index);
        std::string index_hash;
        if (shared)
        {
            index_hash = digest_regular_file(index).sha256;
            const auto data = read_manifest(index);
            require(json_text(data.at("schema")) == "ps2-shared-modules-v1" &&
                json_text(data.at("kind")) == kind &&
                json_text(data.at("inventory_sha256")) == inventory_hash &&
                hash_map(data.at("modules"), suffix) == expected, "shared index differs from expected inventory");
        }
        for (const auto& entry : std::filesystem::directory_iterator(folder))
        {
            const auto name = filename(entry.path());
            if (name.ends_with(suffix))
            {
                require(expected.contains(name), "unowned local module");
            }
        }
        t_module_paths verified;
        for (const auto& [name, hash] : expected)
        {
            const auto local = folder / name;
            if (!shared || present(local))
            {
                verify(local, name, hash);
            }
            if (shared)
            {
                const auto blob = game / ".shared-modules" / kind / hash.substr(0, 2) / (hash + suffix);
                verify(blob, name, hash);
                verified.emplace(name, blob);
            }
            else
            {
                verified.emplace(name, local);
            }
        }
        require(digest_regular_file(inventory).sha256 == inventory_hash &&
            present(index) == shared && (!shared || digest_regular_file(index).sha256 == index_hash),
            "inventory changed during verification");
        return verified;
    }

    t_options verify_module_inventory(const std::filesystem::path& folder, const t_options& expected,
        const std::map<std::string, std::uint64_t>& sizes)
    {
        (void)resolve_module_inventory(folder, expected, sizes);
        return expected;
    }

    s_matched_inventory verify_matched_generation(const std::filesystem::path& raw)
    {
        const auto generation = std::filesystem::absolute(raw).lexically_normal();
        ordinary_directory(generation);
        const auto marker = generation / "matched-comparison.json";
        const auto receipt_hash = digest_regular_file(marker).sha256;
        const auto receipt = read_manifest(marker);
        const auto& key = json_text(receipt.at("key"));
        const auto encoded = canonical_json(receipt.at("inputs"));
        c_sha256 sha;
        sha.update(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(encoded.data()), encoded.size()));
        require(json_text(receipt.at("schema")) == "ps2-matched-patch-ir-v1" &&
            json_boolean(receipt.at("complete")) && !json_boolean(receipt.at("runtime_executed")) &&
            key == sha.finish() && filename(generation) == "matched-" + key.substr(0, 24),
            "invalid matched generation identity");
        s_matched_inventory result;
        result.key = key;
        const auto found_native = json_object(receipt).find("native");
        result.native = found_native != json_object(receipt).end() &&
            !found_native->second.is_null();
        const auto add = [](std::uint64_t& total, std::uint64_t value)
        {
            require(value <= std::numeric_limits<std::uint64_t>::max() - total,
                "inventory total overflow");
            total += value;
        };

        for (const char* arm : {"original", "projected"})
        {
            const auto ir = generation / arm / "ir";
            const auto meta_path = ir / "ee_functions.json";
            const auto& row = receipt.at("arms").at(arm);
            const auto hashes = hash_map(row.at("ir_sha256"), ".ll");
            const auto meta_hash = json_text(row.at("metadata_sha256"));
            require(valid_sha256(meta_hash) && digest_regular_file(meta_path).sha256 == meta_hash,
                "matched IR metadata digest differs");
            const auto meta = read_manifest(meta_path);
            const auto& functions = json_array(meta.at("functions"));
            require(json_unsigned(row.at("modules")) == hashes.size() &&
                json_unsigned(meta.at("function_count")) == hashes.size() &&
                functions.size() == hashes.size(), "matched IR metadata count differs");
            std::set<std::string> owned;
            for (const auto& function : functions)
            {
                const auto& name = json_text(function.at("ir_path"));
                require(hashes.contains(name) && owned.insert(name).second, "matched IR ownership differs");
            }
            verify_module_inventory(ir, hashes);
            require(digest_regular_file(meta_path).sha256 == meta_hash, "IR metadata changed");
            add(result.ir_modules, static_cast<std::uint64_t>(hashes.size()));
            if (!result.native)
            {
                continue;
            }

            const auto& native = found_native->second;
            require(json_boolean(native.at("complete")) &&
                native.at("sample_unchanged").is_null(),
                "incomplete or sampled native inventory");
            const auto objects = generation / arm / "objects";
            const auto object_path = objects / "objects.json";
            const auto manifest_hash = json_text(native.at("manifest_sha256").at(arm));
            require(valid_sha256(manifest_hash) && digest_regular_file(object_path).sha256 == manifest_hash,
                "object manifest digest differs");
            const auto manifest = read_manifest(object_path);
            const auto backend = json_object(manifest).find("backend");
            const auto& rows = json_array(manifest.at("objects"));
            require(json_boolean(manifest.at("complete")) &&
                (backend == json_object(manifest).end() || json_text(backend->second) == "llvm") &&
                json_text(manifest.at("path_format")) == "manifest-relative-v1" &&
                rows.size() == hashes.size() &&
                json_unsigned(manifest.at("object_count")) == rows.size() &&
                json_unsigned(manifest.at("input_module_count")) == rows.size(),
                "invalid matched object manifest");
            for (const auto& [name, value] : json_object(native.at("target")))
            {
                require(canonical_json(manifest.at(name)) == canonical_json(value), "native target identity differs");
            }
            t_options object_hashes;
            std::map<std::string, std::uint64_t> sizes;
            std::set<std::string> inputs;
            std::uint64_t bytes = 0;
            for (const auto& object : rows)
            {
                const auto& input_path = json_text(object.at("input"));
                const auto separator = input_path.find_last_of("/\\");
                const auto input = input_path.substr(separator == input_path.npos ? 0 : separator + 1);
                const auto& name = json_text(object.at("object"));
                const auto& hash = json_text(object.at("sha256"));
                const auto size = json_unsigned(object.at("size_bytes"));
                require(valid_name(input, ".ll") && hashes.contains(input) &&
                    inputs.insert(input).second && hashes.at(input) == json_text(object.at("ir_sha256")) &&
                    name == input.substr(0, input.size() - 3) + ".o" &&
                    valid_sha256(hash) && size > 0 && object_hashes.emplace(name, hash).second,
                    "invalid matched object row");
                sizes.emplace(name, size);
                add(bytes, size);
            }
            require(bytes == json_unsigned(manifest.at("object_bytes")), "object byte total differs");
            verify_module_inventory(objects, object_hashes, sizes);
            require(digest_regular_file(object_path).sha256 == manifest_hash, "object manifest changed");
            add(result.object_modules, static_cast<std::uint64_t>(rows.size()));
            add(result.object_bytes, bytes);
        }
        require(digest_regular_file(marker).sha256 == receipt_hash, "matched receipt changed");
        return result;
    }

    std::string matched_inventory_json(const s_matched_inventory& inventory)
    {
        return "{\"key\":" + json_string(inventory.key) +
            ",\"ir_modules\":" + std::to_string(inventory.ir_modules) +
            ",\"object_modules\":" + std::to_string(inventory.object_modules) +
            ",\"object_bytes\":" + std::to_string(inventory.object_bytes) +
            ",\"native\":" + (inventory.native ? "true" : "false") +
            ",\"runtime_launch_allowed\":false}";
    }
}
