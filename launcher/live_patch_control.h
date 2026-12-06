#pragma once

#include "protocol.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>

namespace launcher
{
    struct s_live_group
    {
        std::uint32_t bit{};
        std::string kind;
        std::string reason;
    };

    struct s_live_catalogue
    {
        std::uint32_t allowed{};
        std::map<std::string, s_live_group> groups;
    };

    inline std::optional<std::uint32_t> parse_mask(std::string_view value)
    {
        std::uint32_t mask{};
        const auto end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data(), end, mask);
        if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != end)
        {
            return std::nullopt;
        }
        return mask;
    }

    inline std::optional<std::uint32_t> read_live_ack(std::istream& stream)
    {
        std::string line;
        if (!std::getline(stream, line) || stream.eof() || line.size() > 10 ||
            stream.peek() != std::char_traits<char>::eof())
        {
            return std::nullopt;
        }
        return parse_mask(line);
    }

    inline std::optional<s_live_catalogue> parse_live_catalogue(
        std::istream& stream, const std::vector<std::string>& expected)
    {
        std::string line;
        if (!std::getline(stream, line) || line != "MIPS_LIVE_GROUPS_V1" ||
            !std::getline(stream, line))
        {
            return std::nullopt;
        }
        const auto allowed = parse_mask(line);
        if (!allowed)
        {
            return std::nullopt;
        }
        s_live_catalogue result{};
        std::uint32_t bits{};
        while (std::getline(stream, line))
        {
            if (line == "END")
            {
                if (stream.peek() != std::char_traits<char>::eof() ||
                    result.groups.size() != expected.size() || bits != *allowed)
                {
                    return std::nullopt;
                }
                result.allowed = bits;
                return result;
            }
            std::vector<std::string_view> fields;
            std::string_view rest(line);
            for (;;)
            {
                const auto tab = rest.find('\t');
                fields.push_back(rest.substr(0, tab));
                if (tab == std::string_view::npos)
                {
                    break;
                }
                rest.remove_prefix(tab + 1);
            }
            if (fields.size() != 4 || result.groups.size() >= expected.size())
            {
                return std::nullopt;
            }
            const auto name = decode_field(fields[0]);
            const auto bit = parse_mask(fields[1]);
            const auto reason = decode_field(fields[3]);
            if (!name || !contains_name(expected, *name) || !bit || !reason ||
                (*bit && ((*bit & (*bit - 1)) || (bits & *bit))) ||
                (fields[2] != "executable" && fields[2] != "ram") ||
                !result.groups.emplace(*name, s_live_group{*bit, std::string(fields[2]), *reason}).second)
            {
                return std::nullopt;
            }
            bits |= *bit;
        }
        return std::nullopt;
    }

    class c_live_patch_control
    {
    public:
        bool begin(const std::filesystem::path& session, const std::vector<std::string>& names)
        {
            reset();
            for (unsigned i = 1; i <= 4096; ++i)
            {
                const auto path = session / ("live-" + std::to_string(i));
                std::error_code error;
                if (std::filesystem::create_directory(path, error))
                {
                    if (!std::filesystem::create_directory(path / "control", error))
                    {
                        return false;
                    }
                    m_path = path;
                    m_names = names;
                    m_pending = true;
                    m_status = "Waiting for certified live group acknowledgement";
                    return true;
                }
                if (error)
                {
                    return false;
                }
            }
            return false;
        }

        // Native supervisor exclusively publishes this directory and
        // its immutable catalogue. The GUI waits; it never creates it.
        bool await_native(const std::filesystem::path& path, const std::vector<std::string>& names)
        {
            reset();
            std::error_code error;
            if (names.empty() || !path.is_absolute())
            {
                return false;
            }
            const auto status = std::filesystem::symlink_status(path, error);
            if (status.type() != std::filesystem::file_type::not_found ||
                (error && error != std::errc::no_such_file_or_directory))
            {
                return false;
            }
            m_path = path;
            m_names = names;
            m_pending = true;
            m_status = "Waiting for certified live group acknowledgement";
            return true;
        }

        void reset()
        {
            m_path.clear();
            m_names.clear();
            m_catalogue.reset();
            m_sequence = 0;
            m_expected = 0;
            m_mask = 0;
            m_pending = false;
            m_disabled = false;
            m_status.clear();
        }

        bool active() const { return !m_path.empty(); }
        const std::filesystem::path& path() const { return m_path; }
        const std::string& status() const { return m_status; }

        void suspend()
        {
            m_disabled = true;
            m_status = "Closing session; live controls disabled";
        }

        bool can_toggle(const std::string& name) const
        {
            if (!m_catalogue || m_pending || m_disabled)
            {
                return false;
            }
            const auto group = m_catalogue->groups.find(name);
            return group != m_catalogue->groups.end() && group->second.bit != 0;
        }

        bool checked(const std::string& name) const
        {
            if (!m_catalogue)
            {
                return contains_name(m_names, name);
            }
            const auto group = m_catalogue->groups.find(name);
            return group != m_catalogue->groups.end() &&
                (!group->second.bit || (m_mask & group->second.bit));
        }

        std::string reason(const std::string& name) const
        {
            if (!m_catalogue)
            {
                return contains_name(m_names, name) ? m_status : "Restart required";
            }
            const auto group = m_catalogue->groups.find(name);
            if (group == m_catalogue->groups.end())
            {
                return "Restart required";
            }
            return group->second.bit ? group->second.reason : "Restart required: " + group->second.reason;
        }

        void poll()
        {
            if (!active() || !m_pending || m_disabled)
            {
                return;
            }
            if (!m_catalogue)
            {
                const auto metadata = m_path / "native-groups.txt";
                std::error_code error;
                if (!std::filesystem::exists(metadata, error))
                {
                    if (error)
                    {
                        fail("Cannot read live group metadata");
                    }
                    return;
                }
                std::ifstream input(metadata, std::ios::binary);
                const auto size = std::filesystem::file_size(metadata, error);
                if (error || size > 4u * 1024u * 1024u)
                {
                    fail("Invalid live group metadata size");
                    return;
                }
                auto catalogue = parse_live_catalogue(input, m_names);
                if (!catalogue)
                {
                    fail("Live group metadata refused; see Output");
                    return;
                }
                m_expected = catalogue->allowed;
                m_mask = catalogue->allowed;
                m_catalogue = std::move(catalogue);
            }
            const auto receipt = m_path / "control" / ("ack-" + std::to_string(m_sequence) + ".txt");
            std::error_code error;
            if (!std::filesystem::exists(receipt, error))
            {
                if (error)
                {
                    fail("Cannot read live group acknowledgement");
                }
                return;
            }
            const auto size = std::filesystem::file_size(receipt, error);
            if (error || size > 11)
            {
                fail("Invalid live group acknowledgement size");
                return;
            }
            std::ifstream input(receipt, std::ios::binary);
            const auto mask = read_live_ack(input);
            if (!mask || *mask != m_expected || (*mask & ~m_catalogue->allowed))
            {
                fail("Live group acknowledgement differs from requested state");
                return;
            }
            m_mask = *mask;
            m_pending = false;
            m_status = m_catalogue->allowed ? "Live group state acknowledged" :
                "All prepared groups require restart";
        }

        void request(const std::string& name)
        {
            if (!can_toggle(name))
            {
                return;
            }
            if (m_sequence == (std::numeric_limits<std::uint64_t>::max)())
            {
                fail("Live request sequence exhausted");
                return;
            }
            const auto desired = m_mask ^ m_catalogue->groups.at(name).bit;
            const auto sequence = m_sequence + 1;
            const auto target = m_path / "control" / ("request-" + std::to_string(sequence) + ".txt");
            auto temporary = target;
            temporary.replace_extension(".tmp");
            std::error_code error;
            if (std::filesystem::exists(target, error) || error ||
                std::filesystem::exists(temporary, error) || error)
            {
                fail("Live request already exists or is inaccessible");
                return;
            }
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            output << desired << '\n';
            output.close();
            if (!output)
            {
                fail("Cannot write live request");
                return;
            }
            std::filesystem::rename(temporary, target, error);
            if (error)
            {
                fail("Cannot publish live request");
                return;
            }
            m_sequence = sequence;
            m_expected = desired;
            m_pending = true;
            m_status = "Waiting for VBlank acknowledgement";
        }

    private:
        void fail(const char* message)
        {
            m_disabled = true;
            m_status = message;
        }

        std::filesystem::path m_path;
        std::vector<std::string> m_names;
        std::optional<s_live_catalogue> m_catalogue;
        std::uint64_t m_sequence{};
        std::uint32_t m_expected{};
        std::uint32_t m_mask{};
        bool m_pending{};
        bool m_disabled{};
        std::string m_status;
    };
}
