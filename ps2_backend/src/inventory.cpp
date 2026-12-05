#include "ps2_backend/inventory.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

namespace ps2_backend
{
    namespace
    {
        bool redirected(const std::filesystem::path& path)
        {
            if (std::filesystem::is_symlink(std::filesystem::symlink_status(path)))
            {
                return true;
            }
#ifdef _WIN32
            const DWORD attributes = GetFileAttributesW(path.c_str());
            return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
            return false;
#endif
        }

        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        bool present(const std::filesystem::path& path)
        {
            return std::filesystem::exists(path) || redirected(path);
        }

        void ordinary_directory(const std::filesystem::path& path)
        {
            require(std::filesystem::is_directory(path) && !redirected(path), "invalid cache directory");
            require(std::filesystem::canonical(path) == path, "redirected cache directory");
            for (auto parent = path.parent_path(); !parent.empty(); parent = parent.parent_path())
            {
                require(!redirected(parent), "redirected cache ancestor");
                if (parent == parent.parent_path())
                {
                    break;
                }
            }
        }

        void ordinary_file(const std::filesystem::path& path)
        {
            ordinary_directory(path.parent_path());
            require(!redirected(path) && std::filesystem::is_regular_file(path), "invalid cache file");
        }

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

        t_options hash_map(const s_json& data, std::string_view suffix)
        {
            t_options result;
            for (const auto& [name, hash] : data.object())
            {
                require(valid_name(name, suffix) && valid_sha256(hash.string()), "invalid module identity");
                result.emplace(name, hash.string());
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

    bool valid_sha256(std::string_view value)
    {
        return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char ch)
        {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        });
    }

    s_file_digest digest_regular_file(const std::filesystem::path& raw)
    {
        const auto path = std::filesystem::absolute(raw).lexically_normal();
        ordinary_file(path);
        const auto size = std::filesystem::file_size(path);
        const auto stamp = std::filesystem::last_write_time(path);
        std::ifstream stream(path, std::ios::binary);
        require(static_cast<bool>(stream), "cannot open cache file");
        std::array<std::uint8_t, 65536> buffer{};
        c_sha256 hash;
        std::uint64_t total = 0;
        for (;;)
        {
            stream.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const auto count = static_cast<std::size_t>(stream.gcount());
            require(!stream.bad() && (!stream.fail() || stream.eof()) &&
                count <= size - total, "cache file changed or read failed");
            hash.update(std::span<const std::uint8_t>(buffer.data(), count));
            total += count;
            if (stream.eof())
            {
                break;
            }
        }
        ordinary_file(path);
        require(total == size && std::filesystem::file_size(path) == size &&
            std::filesystem::last_write_time(path) == stamp, "cache file changed during digest");
        return {hash.finish(), total};
    }

    s_json read_manifest(const std::filesystem::path& raw)
    {
        const auto path = std::filesystem::absolute(raw).lexically_normal();
        ordinary_file(path);
        const auto size = std::filesystem::file_size(path);
        const auto stamp = std::filesystem::last_write_time(path);
        require(size <= 256u * 1024u * 1024u, "manifest exceeds 256 MiB limit");
        std::ifstream stream(path, std::ios::binary);
        require(static_cast<bool>(stream), "cannot open manifest");
        std::string bytes(static_cast<std::size_t>(size), '\0');
        stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        require(static_cast<bool>(stream) && stream.peek() == std::char_traits<char>::eof() &&
            !stream.bad(), "manifest read failed or changed");
        ordinary_file(path);
        require(std::filesystem::file_size(path) == size &&
            std::filesystem::last_write_time(path) == stamp, "manifest changed during read");
        return parse_json(bytes);
    }

    t_options verify_module_inventory(const std::filesystem::path& raw, const t_options& expected,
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
            require(data.at("schema").string() == "ps2-shared-modules-v1" &&
                data.at("kind").string() == kind &&
                data.at("inventory_sha256").string() == inventory_hash &&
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
        t_options verified;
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
            }
            verified.emplace(name, hash);
        }
        require(digest_regular_file(inventory).sha256 == inventory_hash &&
            present(index) == shared && (!shared || digest_regular_file(index).sha256 == index_hash),
            "inventory changed during verification");
        return verified;
    }

    s_matched_inventory verify_matched_generation(const std::filesystem::path& raw)
    {
        const auto generation = std::filesystem::absolute(raw).lexically_normal();
        ordinary_directory(generation);
        const auto marker = generation / "matched-comparison.json";
        const auto receipt_hash = digest_regular_file(marker).sha256;
        const auto receipt = read_manifest(marker);
        const auto& key = receipt.at("key").string();
        const auto encoded = canonical_json(receipt.at("inputs"));
        c_sha256 sha;
        sha.update(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(encoded.data()), encoded.size()));
        require(receipt.at("schema").string() == "ps2-matched-patch-ir-v1" &&
            receipt.at("complete").boolean() && !receipt.at("runtime_executed").boolean() &&
            key == sha.finish() && filename(generation) == "matched-" + key.substr(0, 24),
            "invalid matched generation identity");
        s_matched_inventory result;
        result.key = key;
        const auto found_native = receipt.object().find("native");
        result.native = found_native != receipt.object().end() &&
            !std::holds_alternative<std::nullptr_t>(found_native->second.value);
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
            const auto meta_hash = row.at("metadata_sha256").string();
            require(valid_sha256(meta_hash) && digest_regular_file(meta_path).sha256 == meta_hash,
                "matched IR metadata digest differs");
            const auto meta = read_manifest(meta_path);
            const auto& functions = meta.at("functions").array();
            require(row.at("modules").unsigned_number() == hashes.size() &&
                meta.at("function_count").unsigned_number() == hashes.size() &&
                functions.size() == hashes.size(), "matched IR metadata count differs");
            std::set<std::string> owned;
            for (const auto& function : functions)
            {
                const auto& name = function.at("ir_path").string();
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
            require(native.at("complete").boolean() &&
                std::holds_alternative<std::nullptr_t>(native.at("sample_unchanged").value),
                "incomplete or sampled native inventory");
            const auto objects = generation / arm / "objects";
            const auto object_path = objects / "objects.json";
            const auto manifest_hash = native.at("manifest_sha256").at(arm).string();
            require(valid_sha256(manifest_hash) && digest_regular_file(object_path).sha256 == manifest_hash,
                "object manifest digest differs");
            const auto manifest = read_manifest(object_path);
            const auto backend = manifest.object().find("backend");
            const auto& rows = manifest.at("objects").array();
            require(manifest.at("complete").boolean() &&
                (backend == manifest.object().end() || backend->second.string() == "llvm") &&
                manifest.at("path_format").string() == "manifest-relative-v1" &&
                rows.size() == hashes.size() &&
                manifest.at("object_count").unsigned_number() == rows.size() &&
                manifest.at("input_module_count").unsigned_number() == rows.size(),
                "invalid matched object manifest");
            for (const auto& [name, value] : native.at("target").object())
            {
                require(manifest.at(name) == value, "native target identity differs");
            }
            t_options object_hashes;
            std::map<std::string, std::uint64_t> sizes;
            std::set<std::string> inputs;
            std::uint64_t bytes = 0;
            for (const auto& object : rows)
            {
                const auto& input_path = object.at("input").string();
                const auto separator = input_path.find_last_of("/\\");
                const auto input = input_path.substr(separator == input_path.npos ? 0 : separator + 1);
                const auto& name = object.at("object").string();
                const auto& hash = object.at("sha256").string();
                const auto size = object.at("size_bytes").unsigned_number();
                require(valid_name(input, ".ll") && hashes.contains(input) &&
                    inputs.insert(input).second && hashes.at(input) == object.at("ir_sha256").string() &&
                    name == input.substr(0, input.size() - 3) + ".o" &&
                    valid_sha256(hash) && size > 0 && object_hashes.emplace(name, hash).second,
                    "invalid matched object row");
                sizes.emplace(name, size);
                add(bytes, size);
            }
            require(bytes == manifest.at("object_bytes").unsigned_number(), "object byte total differs");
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
