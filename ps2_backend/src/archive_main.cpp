#include "ps2_backend/inventory.h"

#include <archive.h>
#include <archive_entry.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

namespace
{
    constexpr std::uint64_t max_total = 16ull * 1024ull * 1024ull * 1024ull;
    constexpr std::uint64_t max_file = 256ull * 1024ull * 1024ull;
    constexpr std::size_t max_entries = 262144u;

    void require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    void check_archive(int status, struct archive* reader)
    {
        if (status != ARCHIVE_OK)
        {
            const char* message = archive_error_string(reader);
            throw std::runtime_error(message ? message : "archive read failed");
        }
    }

    std::string lower_ascii(std::string value)
    {
        for (auto& ch : value)
        {
            if (ch >= 'A' && ch <= 'Z')
            {
                ch = static_cast<char>(ch + ('a' - 'A'));
            }
        }
        return value;
    }

    // Deliberately portable historical cache names, not general extraction.
    // Avoid Windows aliases, ADS, device names, traversal and case collisions.
    void validate_component(std::string_view part)
    {
        require(!part.empty() && part.size() <= 128u && part != "." &&
            part != ".." && part.back() != '.', "unsafe archive path component");
        for (const char ch : part)
        {
            require((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.',
                "nonportable archive path component");
        }
        const auto stem = lower_ascii(std::string(part.substr(0, part.find('.'))));
        require(stem != "con" && stem != "prn" && stem != "aux" && stem != "nul" &&
            !(stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) &&
                stem[3] >= '0' && stem[3] <= '9'), "reserved archive path component");
    }

    struct s_path_record
    {
        std::string spelling;
        bool directory{};
        bool explicit_entry{};
    };

    std::filesystem::path register_path(std::string name, bool directory,
        std::map<std::string, s_path_record>& seen)
    {
        if (directory && name.ends_with('/'))
        {
            name.pop_back();
        }
        require(!name.empty() && name.size() <= 512u, "invalid archive path length");
        std::size_t begin = 0;
        std::size_t depth = 0;
        for (;;)
        {
            const auto end = name.find('/', begin);
            const bool final = end == std::string::npos;
            validate_component(std::string_view(name).substr(begin,
                final ? std::string::npos : end - begin));
            require(++depth <= 16u, "archive path is too deep");
            const auto prefix = name.substr(0, final ? name.size() : end);
            const bool is_directory = !final || directory;
            const auto key = lower_ascii(prefix);
            const auto [it, inserted] = seen.try_emplace(key,
                s_path_record{prefix, is_directory, final});
            if (!inserted)
            {
                require(it->second.spelling == prefix && it->second.directory == is_directory &&
                    (!final || (is_directory && !it->second.explicit_entry)),
                    "duplicate or colliding archive path");
                if (final)
                {
                    it->second.explicit_entry = true;
                }
            }
            require(seen.size() <= max_entries, "too many archive paths");
            if (final)
            {
                break;
            }
            begin = end + 1;
        }
        return std::filesystem::path(name);
    }

    struct s_reader_deleter
    {
        void operator()(struct archive* reader) const
        {
            (void)archive_read_free(reader);
        }
    };

    ps2_backend::t_json stage_archive(const std::filesystem::path& raw_archive,
        std::string_view expected, const std::filesystem::path& raw_destination)
    {
        const auto input = std::filesystem::absolute(raw_archive).lexically_normal();
        const auto destination = std::filesystem::absolute(raw_destination).lexically_normal();
        require(ps2_backend::valid_sha256(expected), "invalid archive SHA-256");
        const auto digest = ps2_backend::digest_regular_file(input);
        require(digest.sha256 == expected && digest.size <= max_total,
            "archive identity or size mismatch");
        ps2_backend::require_fresh_ir_backup_directory(destination);
        std::unique_ptr<struct archive, s_reader_deleter> reader(archive_read_new());
        require(static_cast<bool>(reader), "cannot allocate archive reader");
        check_archive(archive_read_support_filter_none(reader.get()), reader.get());
        check_archive(archive_read_support_format_7zip(reader.get()), reader.get());
        check_archive(archive_read_support_format_zip(reader.get()), reader.get());
#ifdef _WIN32
        check_archive(archive_read_open_filename_w(reader.get(), input.c_str(), 65536), reader.get());
#else
        check_archive(archive_read_open_filename(reader.get(), input.c_str(), 65536), reader.get());
#endif
        require(std::filesystem::create_directory(destination), "archive destination appeared");
        try
        {
            std::map<std::string, s_path_record> seen;
            std::uint64_t total = 0;
            std::size_t entries = 0;
            bool receipt = false;
            std::array<char, 65536> buffer{};
            for (;;)
            {
                struct archive_entry* entry = nullptr;
                const auto status = archive_read_next_header(reader.get(), &entry);
                if (status == ARCHIVE_EOF)
                {
                    break;
                }
                check_archive(status, reader.get());
                require(entry && ++entries <= max_entries, "too many archive entries");
                require(!archive_entry_hardlink(entry) && !archive_entry_symlink(entry) &&
                    archive_entry_is_encrypted(entry) == 0 && archive_entry_sparse_count(entry) == 0,
                    "linked, encrypted or sparse archive entry");
                const auto type = archive_entry_filetype(entry);
                const bool directory = type == AE_IFDIR;
                require(directory || type == AE_IFREG, "unsupported archive entry type");
                const auto* name = archive_entry_pathname_utf8(entry);
                require(name, "archive path is not UTF-8");
                const auto relative = register_path(name, directory, seen);
                if (directory)
                {
                    require(!archive_entry_size_is_set(entry) || archive_entry_size(entry) == 0,
                        "nonempty archive directory entry");
                    check_archive(archive_read_data_skip(reader.get()), reader.get());
                    continue;
                }
                const bool is_receipt = relative == "backup-inventory.json";
                require(is_receipt || ps2_backend::is_ir_backup_file(relative),
                    "unexpected recovery archive payload");
                receipt = receipt || is_receipt;
                require(archive_entry_size_is_set(entry) && archive_entry_size(entry) >= 0,
                    "missing archive entry size");
                const auto size = static_cast<std::uint64_t>(archive_entry_size(entry));
                require(size <= max_file && size <= max_total - total, "archive expansion limit");
                total += size;
                const auto output = destination / relative;
                std::filesystem::create_directories(output.parent_path());
                require(!std::filesystem::exists(output) &&
                    !std::filesystem::is_symlink(std::filesystem::symlink_status(output)),
                    "archive output appeared");
                std::ofstream stream(output, std::ios::binary);
                require(static_cast<bool>(stream), "cannot create archive output");
                std::uint64_t written = 0;
                for (;;)
                {
                    const auto count = archive_read_data(reader.get(), buffer.data(), buffer.size());
                    require(count >= 0, "archive payload read failed");
                    if (count == 0)
                    {
                        break;
                    }
                    const auto bytes = static_cast<std::uint64_t>(count);
                    require(bytes <= size - written && bytes <= buffer.size(), "archive payload exceeds size");
                    stream.write(buffer.data(), static_cast<std::streamsize>(count));
                    require(static_cast<bool>(stream), "archive payload write failed");
                    written += bytes;
                }
                stream.close();
                require(static_cast<bool>(stream) && written == size, "archive payload size mismatch");
            }
            require(receipt && archive_read_has_encrypted_entries(reader.get()) <= 0,
                "missing recovery receipt or encrypted archive");
            check_archive(archive_read_close(reader.get()), reader.get());
            const auto closing = ps2_backend::digest_regular_file(input);
            require(closing.sha256 == expected && closing.size == digest.size, "archive changed during staging");
            return ps2_backend::verify_ir_backup(destination);
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(destination, ignored);
            throw;
        }
    }

    struct s_writer_deleter
    {
        void operator()(struct archive* writer) const
        {
            (void)archive_write_free(writer);
        }
    };

    struct s_entry_deleter
    {
        void operator()(struct archive_entry* entry) const
        {
            archive_entry_free(entry);
        }
    };

    void write_archive(const std::filesystem::path& output, const std::filesystem::path& source,
        const std::map<std::string, ps2_backend::s_file_digest>& files,
        std::string_view format, const std::string& level)
    {
        std::unique_ptr<struct archive, s_writer_deleter> writer(archive_write_new());
        require(static_cast<bool>(writer), "cannot allocate archive writer");
        const bool seven_zip = format == "7z";
        check_archive(seven_zip ? archive_write_set_format_7zip(writer.get()) :
            archive_write_set_format_zip(writer.get()), writer.get());
        check_archive(archive_write_set_format_option(writer.get(), nullptr,
            "compression", seven_zip ? "lzma2" : "deflate"), writer.get());
        check_archive(archive_write_set_format_option(writer.get(), nullptr,
            "compression-level", level.c_str()), writer.get());
        check_archive(archive_write_set_bytes_per_block(writer.get(), 0), writer.get());
#ifdef _WIN32
        check_archive(archive_write_open_filename_w(writer.get(), output.c_str()), writer.get());
#else
        check_archive(archive_write_open_filename(writer.get(), output.c_str()), writer.get());
#endif
        std::array<char, 65536> buffer{};
        for (const auto& [name, digest] : files)
        {
            std::unique_ptr<struct archive_entry, s_entry_deleter> entry(archive_entry_new());
            require(static_cast<bool>(entry), "cannot allocate archive entry");
            archive_entry_set_pathname(entry.get(), name.c_str());
            archive_entry_set_filetype(entry.get(), AE_IFREG);
            archive_entry_set_perm(entry.get(), 0644);
            archive_entry_set_size(entry.get(), static_cast<la_int64_t>(digest.size));
            archive_entry_set_mtime(entry.get(), 315532800, 0);
            check_archive(archive_write_header(writer.get(), entry.get()), writer.get());

            const auto path = source / std::filesystem::path(name);
            const auto before = ps2_backend::digest_regular_file(path);
            require(before.sha256 == digest.sha256 && before.size == digest.size,
                "archive source file changed");
            std::ifstream stream(path, std::ios::binary);
            require(static_cast<bool>(stream), "cannot read archive source");
            std::uint64_t remaining = digest.size;
            for (; remaining != 0;)
            {
                const auto count = static_cast<std::size_t>(
                    remaining < buffer.size() ? remaining : buffer.size());
                stream.read(buffer.data(), static_cast<std::streamsize>(count));
                require(static_cast<bool>(stream), "archive source read failed");
                const auto written = archive_write_data(writer.get(), buffer.data(), count);
                require(written >= 0 && static_cast<std::uint64_t>(written) == count,
                    "archive payload write failed");
                remaining -= count;
            }
            require(stream.peek() == std::char_traits<char>::eof() && !stream.bad(),
                "archive source size changed");
            check_archive(archive_write_finish_entry(writer.get()), writer.get());
        }
        check_archive(archive_write_close(writer.get()), writer.get());
    }

    ps2_backend::t_json create_archive(const std::filesystem::path& raw_source,
        std::string_view format, const std::string& level,
        const std::filesystem::path& raw_destination)
    {
        require(format == "7z" || format == "zip", "unsupported archive format");
        require(level.size() == 1 && level[0] >= '1' && level[0] <= '9',
            "archive compression level must be 1-9");
        const auto source = std::filesystem::absolute(raw_source).lexically_normal();
        const auto destination = std::filesystem::absolute(raw_destination).lexically_normal();
        ps2_backend::require_fresh_ir_backup_directory(destination);
        const auto relative = destination.parent_path().lexically_relative(source);
        require(relative.empty() || *relative.begin() == "..",
            "archive destination must be outside the source");

        const auto receipt = source / "backup-inventory.json";
        const auto receipt_digest = ps2_backend::digest_regular_file(receipt);
        const auto inventory = ps2_backend::verify_ir_backup(source);
        std::map<std::string, s_path_record> seen;
        std::map<std::string, ps2_backend::s_file_digest> files;
        std::uint64_t total = 0;
        const auto add = [&](const std::string& name, const ps2_backend::s_file_digest& digest)
        {
            (void)register_path(name, false, seen);
            require(digest.size <= max_file && digest.size <= max_total - total,
                "archive expansion limit");
            total += digest.size;
            require(files.emplace(name, digest).second && files.size() <= max_entries,
                "duplicate or excessive archive files");
        };
        add("backup-inventory.json", receipt_digest);
        for (const auto& [name, record] : ps2_backend::json_object(inventory.at("files")))
        {
            add(name, {ps2_backend::json_text(record.at("sha256")),
                ps2_backend::json_unsigned(record.at("size"))});
        }
        require(std::filesystem::create_directory(destination), "archive destination appeared");
        try
        {
            const auto pending = destination / "backup.pending";
            const auto verification = destination / "verification";
            const auto name = format == "7z" ? "backup.7z" : "backup.zip";
            const auto output = destination / name;
            write_archive(pending, source, files, format, level);
            const auto digest = ps2_backend::digest_regular_file(pending);
            require(stage_archive(pending, digest.sha256, verification) == inventory &&
                ps2_backend::digest_regular_file(verification / "backup-inventory.json").sha256 ==
                    receipt_digest.sha256, "archive round-trip inventory differs");
            require(ps2_backend::verify_ir_backup(source) == inventory &&
                ps2_backend::digest_regular_file(receipt).sha256 == receipt_digest.sha256,
                "archive source changed during creation");
            std::filesystem::remove_all(verification);
            require(!std::filesystem::exists(verification), "archive verification cleanup failed");
            require(!std::filesystem::exists(output) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(output)),
                "archive output appeared");
            std::filesystem::rename(pending, output);
            const auto final_digest = ps2_backend::digest_regular_file(output);
            require(final_digest.sha256 == digest.sha256 && final_digest.size == digest.size,
                "published archive differs");
            return {{"schema", "ps2-ir-archive-v1"}, {"archive", name},
                {"format", format}, {"compression_level", level[0] - '0'},
                {"sha256", final_digest.sha256}, {"size", final_digest.size},
                {"inventory_sha256", receipt_digest.sha256},
                {"files", files.size()}, {"expanded_bytes", total},
                {"round_trip_verified", true}};
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(destination, ignored);
            throw;
        }
    }

    template<typename Char>
    int run(int argc, Char** argv)
    {
        try
        {
            const auto command = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
            constexpr auto usage =
                "Usage: ps2_backend_archive_cli stage-ir-archive ARCHIVE SHA256 FRESH_DIRECTORY\n"
                "       ps2_backend_archive_cli create-ir-archive BACKUP zip|7z LEVEL FRESH_DIRECTORY\n";
            const auto ascii = [](const Char* arg)
            {
                const auto text = std::filesystem::path(arg).generic_u8string();
                return std::string(text.begin(), text.end());
            };
            if (command == "--help")
            {
                std::cout << usage << archive_version_string() << '\n';
                return 0;
            }
            if (argc == 5 && command == "stage-ir-archive")
            {
                std::cout << stage_archive(argv[2], ascii(argv[3]), argv[4]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (argc == 6 && command == "create-ir-archive")
            {
                std::cout << create_archive(argv[2], ascii(argv[3]), ascii(argv[4]), argv[5]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            std::cerr << usage;
            return 2;
        }
        catch (const std::exception& error)
        {
            std::cerr << "PS2 archive refused: " << error.what() << '\n';
            return 1;
        }
    }
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    return run(argc, argv);
}
#else
int main(int argc, char** argv)
{
    return run(argc, argv);
}
#endif
