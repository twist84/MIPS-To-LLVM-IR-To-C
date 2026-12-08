#include "inventory_detail.h"
#include "inventory_hash.h"
#include "ps2_backend/inventory.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <thread>
#include <array>
#include <fstream>
#include <limits>
#include <iterator>
#include <utility>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

namespace ps2_backend::inventory_detail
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
}

namespace ps2_backend
{
    namespace
    {
        using inventory_detail::redirected;
        using inventory_detail::require;
        using inventory_detail::present;
        using inventory_detail::ordinary_directory;
        using inventory_detail::ordinary_file;
        using inventory_detail::c_file_sha256;
    }

    t_json inspect_artifact_inventory(const std::filesystem::path& directory, bool ir_only)
    {
        constexpr std::size_t max_entries = 100000;
        constexpr std::uint64_t max_total_bytes = 64ull * 1024u * 1024u * 1024u;
        const auto root = std::filesystem::absolute(directory).lexically_normal();
        const auto enumerate = [&]()
        {
            ordinary_directory(root);
            std::map<std::string, std::filesystem::path> files;
            std::size_t entries{};
            for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
            {
                require(++entries <= max_entries, "artifact inventory entry limit exceeded");
                const auto& path = entry.path();
                const auto relative = path.lexically_relative(root);
                const auto utf8 = relative.generic_u8string();
                require(!utf8.empty() && utf8.size() <= 4096 &&
                    std::distance(relative.begin(), relative.end()) <= 32,
                    "artifact inventory path limit exceeded");
                require(!redirected(path), "redirected artifact inventory entry");
                if (entry.is_directory())
                {
                    ordinary_directory(path);
                    continue;
                }
                ordinary_file(path);
                if (ir_only && path.extension() != ".ll" && path.extension() != ".bc")
                {
                    continue;
                }
                const std::string name(reinterpret_cast<const char*>(utf8.data()), utf8.size());
                require(files.emplace(name, path).second, "duplicate artifact inventory path");
            }
            require(!files.empty(), "empty artifact inventory");
            return files;
        };
        const auto files = enumerate();
        std::vector<std::filesystem::path> paths;
        paths.reserve(files.size());
        std::uint64_t planned{};
        for (const auto& [name, path] : files)
        {
            (void)name;
            const auto size = std::filesystem::file_size(path);
            require(size <= max_total_bytes - planned, "artifact inventory byte limit exceeded");
            planned += size;
            paths.push_back(path);
        }
        const auto digests = digest_regular_files(paths);
        require(enumerate() == files, "artifact inventory changed");
        const auto closing = digest_regular_files(paths);
        t_json rows = t_json::object();
        std::uint64_t total{};
        std::size_t index{};
        for (const auto& [name, path] : files)
        {
            (void)path;
            const auto& digest = digests[index];
            require(digest.size == closing[index].size && digest.sha256 == closing[index].sha256,
                "artifact inventory bytes changed");
            require(digest.size <= max_total_bytes - total, "artifact inventory byte limit exceeded");
            total += digest.size;
            rows[name] = {{"sha256", digest.sha256}, {"size_bytes", digest.size}};
            ++index;
        }
        require(enumerate() == files, "artifact inventory changed");
        return {{"schema", "ps2-artifact-inventory-v1"}, {"mode", ir_only ? "ir" : "all"},
            {"file_count", files.size()}, {"total_bytes", total}, {"files", std::move(rows)},
            {"runtime_launch_allowed", false}};
    }

    t_json verify_artifact_inventory(const std::filesystem::path& directory,
        const std::filesystem::path& receipt, std::string_view expected_sha256)
    {
        const auto root = std::filesystem::absolute(directory).lexically_normal();
        const auto manifest = std::filesystem::absolute(receipt).lexically_normal();
        ordinary_directory(root);
        ordinary_file(manifest);
        // Check the canonical ancestor chain using ordinary-path checks above.
        // On Windows use equivalent() for case-insensitive directory identity.
        for (auto parent = manifest.parent_path(); !parent.empty(); parent = parent.parent_path())
        {
            require(!std::filesystem::equivalent(parent, root), "artifact receipt must be outside inventory");
            if (parent == parent.parent_path())
            {
                break;
            }
        }
        require(valid_sha256(expected_sha256), "invalid expected artifact receipt digest");
        const auto size = std::filesystem::file_size(manifest);
        require(size > 0 && size <= 256u * 1024u * 1024u, "artifact receipt size limit exceeded");
        std::ifstream stream(manifest, std::ios::binary);
        std::string bytes(static_cast<std::size_t>(size), '\0');
        stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        require(static_cast<bool>(stream) && stream.peek() == std::char_traits<char>::eof() &&
            !stream.bad(), "artifact receipt read failed");
        c_file_sha256 hash;
        hash.update({reinterpret_cast<std::uint8_t*>(bytes.data()), bytes.size()});
        require(hash.finish() == expected_sha256, "artifact receipt SHA-256 differs");
        const auto expected = parse_json(bytes);
        require(expected.is_object() && expected.contains("schema") &&
            expected.at("schema") == "ps2-artifact-inventory-v1" &&
            expected.contains("mode") && expected.at("mode").is_string(), "invalid artifact receipt schema");
        const auto& mode = json_text(expected.at("mode"));
        require(mode == "all" || mode == "ir", "invalid artifact receipt mode");
        auto actual = inspect_artifact_inventory(root, mode == "ir");
        require(canonical_json(actual) == canonical_json(expected), "artifact inventory differs");
        const auto closing = digest_regular_file(manifest);
        require(closing.size == size && closing.sha256 == expected_sha256, "artifact receipt changed");
        return actual;
    }

    bool valid_sha256(std::string_view value)
    {
        return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char ch)
        {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        });
    }

    std::vector<s_file_digest> digest_regular_files(const std::vector<std::filesystem::path>& paths)
    {
        std::vector<s_file_digest> digests(paths.size());
        const auto workers = paths.size() < 16u ? 1u :
            std::clamp(std::thread::hardware_concurrency(), 1u, 4u);
        if (workers == 1u)
        {
            for (std::size_t i = 0; i < paths.size(); ++i)
            {
                digests[i] = digest_regular_file(paths[i]);
            }
        }
        else
        {
            std::atomic_size_t next{0};
            std::vector<std::exception_ptr> failures(paths.size());
            {
                std::vector<std::jthread> threads;
                threads.reserve(workers);
                for (unsigned i = 0; i < workers; ++i)
                {
                    threads.emplace_back([&]()
                    {
                        for (;;)
                        {
                            const auto index = next.fetch_add(1, std::memory_order_relaxed);
                            if (index >= paths.size())
                            {
                                break;
                            }
                            try
                            {
                                digests[index] = digest_regular_file(paths[index]);
                            }
                            catch (...)
                            {
                                failures[index] = std::current_exception();
                            }
                        }
                    });
                }
            }
            for (const auto& failure : failures)
            {
                if (failure)
                {
                    std::rethrow_exception(failure);
                }
            }
        }
        return digests;
    }

    t_json read_manifest(const std::filesystem::path& raw)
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
}
