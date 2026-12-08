#pragma once

#include "backend_detail.h"
#include "ps2_backend/json.h"

#include <archive.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>

namespace ps2_backend::archive_detail
{
    inline constexpr std::uint64_t max_total = 16ull * 1024ull * 1024ull * 1024ull;
    inline constexpr std::uint64_t max_file = 256ull * 1024ull * 1024ull;
    inline constexpr std::size_t max_entries = 262144u;

    using ps2_backend::backend_detail::require;

    inline void check_archive(int status, struct archive* reader)
    {
        if (status != ARCHIVE_OK)
        {
            const char* message = archive_error_string(reader);
            throw std::runtime_error(message ? message : "archive read failed");
        }
    }

    inline std::string lower_ascii(std::string value)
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
    inline void validate_component(std::string_view part)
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

    inline std::filesystem::path register_path(std::string name, bool directory,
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
        std::string_view expected, const std::filesystem::path& raw_destination);

    ps2_backend::t_json create_archive(const std::filesystem::path& raw_source,
        std::string_view format, const std::string& level,
        const std::filesystem::path& raw_destination);

    ps2_backend::t_json observe_runtime_archive(const std::filesystem::path& raw_archive,
        std::string_view expected, const std::filesystem::path& raw_scratch,
        std::uint64_t first_dispatch, std::uint64_t last_dispatch);
}
