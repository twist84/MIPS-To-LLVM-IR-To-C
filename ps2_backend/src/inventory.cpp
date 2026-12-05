#include "ps2_backend/inventory.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <fstream>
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

    t_options verify_module_inventory(const std::filesystem::path& raw, const t_options& expected)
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
                require(digest_regular_file(local).sha256 == hash, "local module digest mismatch");
            }
            if (shared)
            {
                const auto blob = game / ".shared-modules" / kind / hash.substr(0, 2) / (hash + suffix);
                require(digest_regular_file(blob).sha256 == hash, "shared module digest mismatch");
            }
            verified.emplace(name, hash);
        }
        require(digest_regular_file(inventory).sha256 == inventory_hash &&
            present(index) == shared && (!shared || digest_regular_file(index).sha256 == index_hash),
            "inventory changed during verification");
        return verified;
    }
}
