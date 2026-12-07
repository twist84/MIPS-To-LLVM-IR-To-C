#include "ps2_backend/ir_diagnostics.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <charconv>
#include <cstdint>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <stdexcept>

namespace ps2_backend
{
    namespace
    {
        using t_pcs = std::set<std::uint32_t>;
        using t_members = std::map<std::uint32_t, t_pcs>;

        std::uint32_t parse_pc(std::string_view text, int base)
        {
            if (base == 16)
            {
                text.remove_prefix(2);
            }
            std::uint32_t value{};
            const auto result = std::from_chars(text.data(), text.data() + text.size(), value, base);
            if (text.empty() || result.ec != std::errc{} || result.ptr != text.data() + text.size())
            {
                throw std::runtime_error("emitted IR diagnostic PC exceeds uint32 or is invalid");
            }
            return value;
        }

        t_pcs intersection(const t_pcs& left, const t_pcs& right)
        {
            t_pcs result;
            for (const auto pc : left)
            {
                if (right.contains(pc))
                {
                    result.insert(pc);
                }
            }
            return result;
        }

        std::string_view strip(std::string_view text)
        {
            const auto first = text.find_first_not_of(" \t\r\n\v\f");
            return first == text.npos ? std::string_view{} :
                text.substr(first, text.find_last_not_of(" \t\r\n\v\f") - first + 1);
        }
    }

    t_json scan_ee_ir(std::string_view text)
    {
        static const std::regex annotation(R"(^\s*; (0x[0-9a-fA-F]+): )");
        static const std::regex label(R"(^bb_(0x[0-9a-fA-F]+):)");
        static const std::regex entry_case(R"(^\s*i32 [0-9]+, label %bb_(0x[0-9a-fA-F]+)\s*$)");
        static const std::regex count_pc(R"(\bcall void @ee_count_guest_instruction\(ptr %rt, i32 ([0-9]+), i32 )");
        static const std::regex edge(R"(\blabel %bb_(0x[0-9a-fA-F]+)\b)");
        static const std::regex guest(R"(^define\b.*@ee_fn_[0-9a-fA-F]+\()");
        t_pcs annotations, counted, cases, labels;
        t_members members, edges;
        std::uint64_t occurrences{};
        std::optional<std::uint32_t> current;
        bool saw_switch = false, in_switch = false, in_guest = false, saw_definition = false;

        for (std::size_t offset = 0; offset < text.size();)
        {
            const auto end = text.find('\n', offset);
            const auto line = text.substr(offset, end == text.npos ? text.npos : end - offset);
            offset = end == text.npos ? text.size() : end + 1;
            std::match_results<std::string_view::const_iterator> match;
            const auto capture_pc = [&](int base)
            {
                return parse_pc(match[1].str(), base);
            };

            if (line.starts_with("define "))
            {
                if (in_guest)
                {
                    break;
                }
                saw_definition = true;
                in_guest = std::regex_search(line.begin(), line.end(), guest);
            }
            if (saw_definition && !in_guest)
            {
                continue;
            }
            if (in_guest && strip(line) == "}")
            {
                break;
            }
            if (line.find("switch i32 ") != line.npos &&
                line.find("label %dispatch_unknown [") != line.npos)
            {
                saw_switch = in_switch = true;
            }
            if (in_switch)
            {
                if (std::regex_search(line.begin(), line.end(), match, entry_case))
                {
                    cases.insert(capture_pc(16));
                }
                if (strip(line) == "]")
                {
                    in_switch = false;
                }
            }
            if (std::regex_search(line.begin(), line.end(), match, label))
            {
                current = capture_pc(16);
                labels.insert(*current);
            }
            if (std::regex_search(line.begin(), line.end(), match, annotation))
            {
                const auto pc = capture_pc(16);
                annotations.insert(pc);
                ++occurrences;
                if (current)
                {
                    members[*current].insert(pc);
                }
            }
            if (std::regex_search(line.begin(), line.end(), match, count_pc))
            {
                const auto pc = capture_pc(10);
                counted.insert(pc);
                if (current)
                {
                    members[*current].insert(pc);
                }
            }
            if (current)
            {
                using t_iterator = std::regex_iterator<std::string_view::const_iterator>;
                for (auto it = t_iterator(line.begin(), line.end(), edge); it != t_iterator{}; ++it)
                {
                    const auto& target = (*it)[1];
                    edges[*current].insert(parse_pc(target.str(), 16));
                }
            }
        }

        t_pcs blocks;
        if (saw_switch)
        {
            blocks = intersection(cases, labels);
        }
        else
        {
            for (const auto pc : labels)
            {
                if (members.contains(pc))
                {
                    blocks.insert(pc);
                }
            }
        }
        blocks.erase(0);
        auto pcs = annotations;
        pcs.insert(counted.begin(), counted.end());
        t_json graph = t_json::array();
        t_json terminals = t_json::array();
        for (const auto pc : blocks)
        {
            const auto internal = intersection(edges[pc], blocks);
            t_pcs external;
            for (const auto target : edges[pc])
            {
                if (!blocks.contains(target))
                {
                    external.insert(target);
                }
            }
            graph.push_back(t_json{{"pc", pc}, {"members", members[pc]},
                {"internal", internal}, {"external", external}});
            if (!members[pc].empty() && internal.empty())
            {
                terminals.push_back(t_json{{"pc", pc}, {"members", members[pc]}});
            }
        }
        return t_json{{"pcs", pcs}, {"blocks", blocks}, {"annotation_occurrences", occurrences},
            {"annotations", annotations}, {"terminals", terminals}, {"has_switch", saw_switch},
            {"graph", graph}};
    }

    t_json inspect_ee_ir(const std::filesystem::path& path)
    {
        const auto before = digest_regular_file(path);
        const auto data = read_elf_bytes(path);
        c_sha256 sha;
        sha.update(data);
        if (before.size != data.size() || before.sha256 != sha.finish())
        {
            throw std::runtime_error("IR changed during read");
        }
        const std::string_view text(data.empty() ? "" : reinterpret_cast<const char*>(data.data()), data.size());
        const auto result = scan_ee_ir(text);
        if (digest_regular_file(path).sha256 != before.sha256)
        {
            throw std::runtime_error("IR changed during inspection");
        }
        return t_json{{"schema", "ps2-ee-ir-diagnostics-v1"}, {"sha256", before.sha256},
            {"size", before.size}, {"scan", result}, {"runtime_launch_allowed", false}};
    }
}
