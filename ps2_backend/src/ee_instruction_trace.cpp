#include "ps2_backend/ee_instruction_trace.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace ps2_backend
{
    namespace
    {
        constexpr std::size_t max_records = 1000000;
        constexpr std::string_view whitespace = " \t\r\n\v\f";

        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        struct s_input
        {
            std::vector<std::uint8_t> bytes;
            std::string sha256;

            std::string_view text() const
            {
                return {bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data()), bytes.size()};
            }
        };

        s_input read_input(const std::filesystem::path& path)
        {
            const auto before = digest_regular_file(path);
            auto bytes = read_elf_bytes(path);
            c_sha256 sha;
            sha.update(bytes);
            require(before.size == bytes.size() && before.sha256 == sha.finish(),
                "instruction trace input changed");
            return {std::move(bytes), before.sha256};
        }

        std::string_view trim(std::string_view text)
        {
            const auto first = text.find_first_not_of(whitespace);
            const auto last = text.find_last_not_of(whitespace);
            return first == text.npos ? std::string_view{} : text.substr(first, last - first + 1);
        }

        std::string_view read_line(std::string_view text, std::size_t& offset)
        {
            const auto end = text.find('\n', offset);
            const auto line = text.substr(offset, end == text.npos ? text.npos : end - offset);
            offset = end == text.npos ? text.size() : end + 1;
            return trim(line);
        }

        std::uint64_t number(std::string_view text)
        {
            text = trim(text);
            int base = 10;
            if (text.starts_with("0x") || text.starts_with("0X"))
            {
                base = 16;
                text.remove_prefix(2);
            }
            require(!text.empty(), "missing instruction trace integer");
            std::uint64_t result{};
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result, base);
            require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size(),
                "invalid instruction trace integer");
            return result;
        }

        std::uint32_t word(std::uint64_t value)
        {
            require(value <= std::numeric_limits<std::uint32_t>::max(), "instruction trace word overflow");
            return static_cast<std::uint32_t>(value);
        }

        std::uint64_t report_number(const t_json& value)
        {
            return value.is_string() ? number(json_text(value)) : json_unsigned(value);
        }

        std::string pc_text(std::uint32_t pc)
        {
            std::string result = "0x00000000";
            constexpr std::string_view digits = "0123456789abcdef";
            for (std::size_t i = result.size(); i > 2; --i)
            {
                result[i - 1] = digits[pc & 15u];
                pc >>= 4;
            }
            return result;
        }

        struct s_row
        {
            std::uint64_t ordinal{};
            std::uint32_t pc{}, opcode{};
        };

        struct s_table
        {
            std::vector<s_row> rows;
            std::string footer;
        };

        s_table read_table(std::string_view text, bool reference)
        {
            if (text.starts_with("\xef\xbb\xbf"))
            {
                text.remove_prefix(3);
            }
            std::size_t offset{};
            const std::string_view header = reference ? "cycle,pc,opcode_word" : "attempt,pc,opcode_word";
            require(read_line(text, offset) == header, "invalid instruction trace header");
            s_table result;
            for (; offset < text.size();)
            {
                const auto line = read_line(text, offset);
                if (line.empty())
                {
                    continue;
                }
                if (line.starts_with("#"))
                {
                    require(!reference && result.footer.empty(), "unexpected instruction trace footer");
                    result.footer = std::string(line);
                    continue;
                }
                require(result.footer.empty(), "instruction trace record after footer");
                require(result.rows.size() < max_records, "instruction trace record limit exceeded");
                const auto first = line.find(',');
                const auto second = first == line.npos ? line.npos : line.find(',', first + 1);
                require(first != line.npos && second != line.npos &&
                    line.find(',', second + 1) == line.npos, "invalid instruction trace columns");
                const s_row row{number(line.substr(0, first)),
                    word(number(line.substr(first + 1, second - first - 1))),
                    word(number(line.substr(second + 1)))};
                require((row.pc & 3u) == 0, "unaligned instruction trace PC");
                require(result.rows.empty() || row.ordinal > result.rows.back().ordinal ||
                    (reference && row.ordinal == result.rows.back().ordinal), "nonmonotonic instruction trace ordinal");
                result.rows.push_back(row);
            }
            require(!result.rows.empty(), "empty instruction trace");
            return result;
        }

        struct s_footer
        {
            bool truncated{};
            std::uint32_t lower{}, upper{};
        };

        s_footer read_footer(std::string_view text)
        {
            constexpr std::string_view prefix = "# truncated=";
            require(text.starts_with(prefix), "missing bounded trace footer");
            text.remove_prefix(prefix.size());
            const bool truncated = text.starts_with("true range=");
            const std::string_view flag = truncated ? "true range=" : "false range=";
            require(text.starts_with(flag), "malformed bounded trace footer");
            text.remove_prefix(flag.size());
            constexpr std::string_view hex = "0123456789abcdefABCDEF";
            require(text.size() == 21 && text.starts_with("0x") && text.substr(10, 3) == ":0x" &&
                text.substr(2, 8).find_first_not_of(hex) == text.npos &&
                text.substr(13, 8).find_first_not_of(hex) == text.npos, "malformed trace filter range");
            const auto lower = word(number(text.substr(0, 10)));
            const auto upper = word(number(text.substr(11)));
            require(lower <= upper && ((lower | upper) & 3u) == 0, "invalid trace filter range");
            return {truncated, lower, upper};
        }

        t_json check_loop(const std::vector<s_row>& rows, std::string_view text)
        {
            std::vector<std::uint32_t> pattern;
            for (;;)
            {
                const auto end = text.find(',');
                const auto pc = word(number(text.substr(0, end)));
                require((pc & 3u) == 0 && pattern.size() < max_records, "invalid loop PC pattern");
                pattern.push_back(pc);
                if (end == text.npos)
                {
                    break;
                }
                text.remove_prefix(end + 1);
            }
            const auto first = std::find_if(rows.begin(), rows.end(),
                [&](const s_row& row) { return row.pc == pattern.front(); });
            require(first != rows.end(), "loop entry absent from capture");
            const auto prefix = static_cast<std::size_t>(first - rows.begin());
            const auto size = rows.size() - prefix;
            for (std::size_t i = 0; i < size; ++i)
            {
                const auto& row = rows[prefix + i];
                require(row.pc == pattern[i % pattern.size()], "captured loop PC mismatch");
                require(i == 0 || row.ordinal - rows[prefix + i - 1].ordinal == 1,
                    "noncontiguous captured loop attempts");
            }
            require(size % pattern.size() == 0, "capture ends mid-pattern");
            return t_json{{"prefix_entries", prefix}, {"captured_loop_attempts", size},
                {"captured_complete_iterations", size / pattern.size()},
                {"loop_first_attempt", first->ordinal}, {"loop_last_captured_attempt", rows.back().ordinal}};
        }

        t_json compare_reference(const std::vector<s_row>& native, const std::vector<s_row>& external,
            bool truncated, std::string_view provenance)
        {
            require(external.size() >= native.size() && (truncated || external.size() == native.size()),
                "reference capture length differs");
            for (std::size_t i = 0; i < native.size(); ++i)
            {
                require(native[i].pc == external[i].pc && native[i].opcode == external[i].opcode,
                    "reference PC/opcode mismatch");
            }
            const auto first = external.front().ordinal;
            const auto last = external[native.size() - 1].ordinal;
            return t_json{{"claimed_provenance", std::string(provenance)},
                {"external_timing_independently_verified", false},
                {"records_compared", native.size()}, {"reference_has_additional_records", external.size() > native.size()},
                {"reference_first_cycle", first}, {"reference_last_matched_cycle", last},
                {"reference_matched_cycle_span", last - first}};
        }
    }

    t_json inspect_ee_instruction_trace(const std::filesystem::path& native,
        const std::filesystem::path& report, std::string_view loop,
        const std::filesystem::path& reference, std::string_view provenance)
    {
        require(reference.empty() == provenance.empty(), "reference requires explicit provenance");
        const auto input = read_input(native);
        const auto table = read_table(input.text(), false);
        const auto footer = read_footer(table.footer);
        const auto& rows = table.rows;
        for (const auto& row : rows)
        {
            require(row.pc >= footer.lower && row.pc <= footer.upper, "guest PC outside trace filter");
        }
        const auto last = rows.back().ordinal;
        t_json result{{"schema", "ee-instruction-order-validation-v1"},
            {"runtime_launch_allowed", false}, {"attempts_are_cycles", false},
            {"native_sha256", input.sha256}, {"native_entries", rows.size()},
            {"first_captured_attempt", rows.front().ordinal}, {"last_captured_attempt", last},
            {"truncated", footer.truncated}, {"range_start", pc_text(footer.lower)}, {"range_end", pc_text(footer.upper)}};
        if (!report.empty())
        {
            const auto evidence = read_input(report);
            const auto data = parse_json(evidence.text());
            const auto attempts = report_number(data.at("guest_instruction_attempts"));
            require(attempts >= last && data.at("snapshot_kind") == "stopped", "invalid terminal trace report");
            result["terminal"] = {{"exit_name", data.value("exit_name", t_json(nullptr))},
                {"final_pc", pc_text(word(report_number(data.at("final_pc"))))},
                {"dispatches", data.value("dispatches", t_json(nullptr))},
                {"guest_instruction_attempts", attempts}, {"attempts_after_last_captured", attempts - last}};
            result["report_sha256"] = evidence.sha256;
        }
        if (loop != "-")
        {
            result["verified_captured_loop"] = check_loop(rows, loop);
        }
        if (!reference.empty())
        {
            const auto evidence = read_input(reference);
            const auto external = read_table(evidence.text(), true);
            result["reference"] = compare_reference(rows, external.rows, footer.truncated, provenance);
            result["reference_sha256"] = evidence.sha256;
        }
        require(digest_regular_file(native).sha256 == input.sha256 &&
            (report.empty() || digest_regular_file(report).sha256 == json_text(result.at("report_sha256"))) &&
            (reference.empty() || digest_regular_file(reference).sha256 == json_text(result.at("reference_sha256"))),
            "instruction trace input changed");
        return result;
    }
}
