#include "ps2_backend/vu1_capture.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <regex>
#include <stdexcept>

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
            return std::string(value.begin(), value.end());
        }
    }

    std::vector<s_vu1_capture> inspect_vu1_captures(const std::filesystem::path& capture)
    {
        const auto directory = std::filesystem::absolute(capture).lexically_normal();
        require(std::filesystem::is_directory(directory) &&
            std::filesystem::canonical(directory) == directory, "invalid VU1 capture directory");
        const std::regex pattern(R"(^([0-9a-f]{4})-([0-9a-f]{16})-(0|[1-9]|1[0-5])\.bin$)");
        std::vector<s_vu1_capture> rows;
        for (const auto& file : std::filesystem::directory_iterator(directory))
        {
            if (file.path().extension() != ".bin")
            {
                continue;
            }
            const auto name = utf8(file.path().filename());
            std::smatch match;
            require(std::regex_match(name, match, pattern), "invalid VU1 capture filename");
            const auto pc = static_cast<std::uint32_t>(std::stoul(match[1].str(), nullptr, 16));
            require(pc < 16384u && (pc & 7u) == 0, "invalid VU1 capture entry");
            const auto digest = digest_regular_file(file.path());
            require(digest.size == 16384u, "VU1 capture must contain exactly 16 KiB");
            std::array<std::uint8_t, 16384> bytes{};
            std::ifstream input(file.path(), std::ios::binary);
            input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            c_sha256 sha;
            sha.update(bytes);
            require(input && input.peek() == std::char_traits<char>::eof() && !input.bad() &&
                sha.finish() == digest.sha256 && digest_regular_file(file.path()).sha256 == digest.sha256,
                "VU1 capture changed during read");
            std::uint64_t hash = 14695981039346656037ull;
            for (const auto byte : bytes)
            {
                hash ^= byte;
                hash *= 1099511628211ull;
            }
            require(hash == std::stoull(match[2].str(), nullptr, 16), "VU1 capture filename hash differs");
            rows.push_back({name, digest.sha256, pc});
            require(rows.size() <= 65536u, "too many VU1 captures");
        }
        std::sort(rows.begin(), rows.end(), [](const auto& left, const auto& right)
        {
            return left.name < right.name;
        });
        require(!rows.empty(), "no VU1 captures");
        return rows;
    }

    t_json vu1_capture_plan(const std::filesystem::path& capture)
    {
        const auto root = std::filesystem::absolute(capture).lexically_normal();
        const auto captures = inspect_vu1_captures(root);
        t_json rows = t_json::array();
        for (const auto& row : captures)
        {
            rows.push_back(t_json{{"capture", row.name}, {"capture_sha256", row.sha256},
                {"entry_pc", row.pc}});
        }
        return t_json{{"schema", "ps2-native-vu1-capture-plan-v1"}, {"capture", utf8(root)},
            {"programs", rows}, {"runtime_launch_allowed", false}};
    }
}
