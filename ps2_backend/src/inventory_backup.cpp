#include "inventory_detail.h"
#include "ps2_backend/inventory.h"

#include <algorithm>
#include <fstream>

namespace ps2_backend
{
    using inventory_detail::redirected;
    using inventory_detail::require;
    using inventory_detail::present;
    using inventory_detail::ordinary_directory;
    using inventory_detail::ordinary_file;

    namespace
    {
        using t_backup_files = std::map<std::string, std::filesystem::path>;

        bool recovery_backup_file(const std::filesystem::path& relative)
        {
            auto part = relative.begin();
            for (; part != relative.end(); ++part)
            {
                const auto name = part->generic_u8string();
                if (name != u8"O1" && name != u8"O2" && name != u8"O3" &&
                    name != u8"IR-O2" && name != u8"O2-native" && !name.starts_with(u8"legacy-"))
                {
                    break;
                }
            }
            if (part == relative.end())
            {
                return false;
            }
            const auto first = part->generic_u8string();
            ++part;
            if (part == relative.end())
            {
                return first == u8"translation-cache.json" || first == u8"shared-ir.json";
            }
            const auto second = part->generic_u8string();
            ++part;
            return part == relative.end() &&
                ((first == u8"ir" && (second.ends_with(u8".ll") ||
                    second == u8"ee_functions.json" || second == u8".shared-ir-provenance.json")) ||
                    (first == u8"objects" && second == u8"objects.json"));
        }

        t_backup_files enumerate_backup_files(const std::filesystem::path& root,
            bool filter_displaced = false)
        {
            t_backup_files files;
            const auto receipt = root / "backup-inventory.json";
            ordinary_directory(root);
            for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
            {
                const auto& path = entry.path();
                require(!redirected(path), "redirected IR backup entry");
                if (entry.is_directory())
                {
                    ordinary_directory(path);
                }
                else
                {
                    ordinary_file(path);
                    if (path != receipt)
                    {
                        const auto relative = path.lexically_relative(root);
                        if (!recovery_backup_file(relative))
                        {
                            require(filter_displaced, "unexpected IR backup file");
                            continue;
                        }
                        const auto name = relative.generic_u8string();
                        require(files.emplace(std::string(name.begin(), name.end()), path).second,
                            "duplicate IR backup path");
                    }
                }
            }
            return files;
        }

        std::vector<std::filesystem::path> backup_paths(const t_backup_files& files)
        {
            std::vector<std::filesystem::path> paths;
            paths.reserve(files.size());
            for (const auto& [name, path] : files)
            {
                (void)name;
                paths.push_back(path);
            }
            return paths;
        }
        t_json backup_inventory(const t_backup_files& files)
        {
            const auto digests = digest_regular_files(backup_paths(files));
            t_json records = t_json::object();
            std::size_t index = 0;
            for (const auto& [name, path] : files)
            {
                (void)path;
                const auto& digest = digests.at(index++);
                records[name] = {{"size", digest.size}, {"sha256", digest.sha256}};
            }
            return {{"schema", "ee-recovery-ir-backup-v1"}, {"files", records}};
        }

        void require_backup_destination(const std::filesystem::path& source,
            const std::filesystem::path& destination)
        {
            ordinary_directory(destination.parent_path());
            require(!present(destination), "IR backup destination must be fresh");
            const auto relative = destination.parent_path().lexically_relative(source);
            require(relative.empty() || *relative.begin() == "..",
                "IR backup destination must be outside the source");
        }

        void copy_backup_files(const std::filesystem::path& source,
            const std::filesystem::path& destination, const t_backup_files& files)
        {
            for (const auto& [name, path] : files)
            {
                (void)name;
                ordinary_file(path);
                const auto output = destination / path.lexically_relative(source);
                std::filesystem::create_directories(output.parent_path());
                ordinary_directory(output.parent_path());
                require(!present(output) && std::filesystem::copy_file(path, output),
                    "IR backup copy failed");
                ordinary_file(output);
            }
        }
    }

    bool is_ir_backup_file(const std::filesystem::path& relative)
    {
        return recovery_backup_file(relative);
    }

    void require_fresh_ir_backup_directory(const std::filesystem::path& raw)
    {
        const auto destination = std::filesystem::absolute(raw).lexically_normal();
        ordinary_directory(destination.parent_path());
        require(!present(destination), "IR backup destination must be fresh");
    }

    t_json plan_ir_backup(const std::filesystem::path& raw)
    {
        const auto root = std::filesystem::absolute(raw).lexically_normal();
        ordinary_directory(root);
        const auto receipt = root / "backup-inventory.json";
        require(!present(receipt), "IR backup inventory already exists");
        const auto files = enumerate_backup_files(root);
        const auto inventory = backup_inventory(files);
        require(enumerate_backup_files(root) == files && !present(receipt),
            "IR backup inventory changed during planning");
        return inventory;
    }

    t_json verify_ir_backup(const std::filesystem::path& raw)
    {
        const auto root = std::filesystem::absolute(raw).lexically_normal();
        ordinary_directory(root);
        const auto receipt = root / "backup-inventory.json";
        const auto receipt_hash = digest_regular_file(receipt).sha256;
        const auto inventory = read_manifest(receipt);
        require(json_text(inventory.at("schema")) == "ee-recovery-ir-backup-v1",
            "unsupported IR backup inventory");
        const auto& expected = json_object(inventory.at("files"));

        const auto files = enumerate_backup_files(root);
        require(files.size() == expected.size(), "IR backup inventory/hash mismatch");
        std::vector<std::filesystem::path> paths;
        paths.reserve(files.size());
        for (const auto& [name, path] : files)
        {
            require(expected.contains(name), "IR backup inventory/hash mismatch");
            const auto& record = json_object(expected.at(name));
            require(record.size() == 2 && record.contains("size") && record.contains("sha256") &&
                valid_sha256(json_text(record.at("sha256"))), "invalid IR backup file record");
            (void)json_unsigned(record.at("size"));
            paths.push_back(path);
        }
        const auto digests = digest_regular_files(paths);
        std::size_t index = 0;
        for (const auto& [name, path] : files)
        {
            (void)path;
            const auto& record = expected.at(name);
            const auto& digest = digests.at(index++);
            require(digest.size == json_unsigned(record.at("size")) &&
                digest.sha256 == json_text(record.at("sha256")), "IR backup inventory/hash mismatch");
        }
        require(enumerate_backup_files(root) == files && digest_regular_file(receipt).sha256 == receipt_hash,
            "IR backup inventory changed during verification");
        return inventory;
    }

    t_json create_ir_backup(const std::filesystem::path& raw_source,
        const std::filesystem::path& raw_destination)
    {
        const auto source = std::filesystem::absolute(raw_source).lexically_normal();
        const auto destination = std::filesystem::absolute(raw_destination).lexically_normal();
        ordinary_directory(source);
        require_backup_destination(source, destination);
        const auto source_receipt = source / "backup-inventory.json";
        require(!present(source_receipt), "source already has an IR backup inventory");
        const auto files = enumerate_backup_files(source, true);
        require(!files.empty(), "no recovery files in displaced tree");
        require(std::any_of(files.begin(), files.end(), [](const auto& entry)
        {
            return entry.second.extension() == ".ll";
        }), "no IR modules in displaced tree");
        const auto inventory = backup_inventory(files);
        require(std::filesystem::create_directory(destination), "IR backup destination appeared");
        try
        {
            ordinary_directory(destination);
            copy_backup_files(source, destination, files);
            require(plan_ir_backup(destination) == inventory, "copied IR backup differs");
            require(enumerate_backup_files(source, true) == files &&
                backup_inventory(files) == inventory && !present(source_receipt),
                "displaced IR backup source changed during copy");
            const auto receipt = destination / "backup-inventory.json";
            require(!present(receipt), "IR backup receipt appeared");
            std::ofstream stream(receipt, std::ios::binary);
            stream << inventory.dump(2) << '\n';
            stream.close();
            require(static_cast<bool>(stream), "IR backup receipt write failed");
            require(verify_ir_backup(destination) == inventory, "created IR backup differs");
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(destination, ignored);
            throw;
        }
        return inventory;
    }

    t_json stage_ir_backup(const std::filesystem::path& raw_source,
        const std::filesystem::path& raw_destination)
    {
        const auto source = std::filesystem::absolute(raw_source).lexically_normal();
        const auto destination = std::filesystem::absolute(raw_destination).lexically_normal();
        ordinary_directory(source);
        require_backup_destination(source, destination);
        const auto source_receipt = source / "backup-inventory.json";
        const auto receipt_hash = digest_regular_file(source_receipt).sha256;
        const auto inventory = verify_ir_backup(source);
        const auto files = enumerate_backup_files(source);
        require(std::filesystem::create_directory(destination), "IR backup destination appeared");
        try
        {
            ordinary_directory(destination);
            copy_backup_files(source, destination, files);
            require(plan_ir_backup(destination).at("files") == inventory.at("files"),
                "staged IR backup differs");
            require(verify_ir_backup(source) == inventory &&
                digest_regular_file(source_receipt).sha256 == receipt_hash,
                "IR backup source changed during staging");
            const auto receipt = destination / "backup-inventory.json";
            require(!present(receipt) && std::filesystem::copy_file(source_receipt, receipt),
                "IR backup receipt copy failed");
            require(digest_regular_file(receipt).sha256 == receipt_hash &&
                verify_ir_backup(destination) == inventory, "staged IR backup receipt differs");
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(destination, ignored);
            throw;
        }
        return inventory;
    }
}
