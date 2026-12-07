#include "ps2_backend/m2_dispatch_trace.h"
#include "ps2_backend/runtime_report.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <type_traits>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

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
                "M2 trace input changed");
            return {std::move(bytes), before.sha256};
        }

        constexpr std::string_view whitespace = " \t\r\n\v\f";

        std::string_view trim(std::string_view line)
        {
            const auto first = line.find_first_not_of(whitespace);
            const auto last = line.find_last_not_of(whitespace);
            return first == line.npos ? std::string_view{} : line.substr(first, last - first + 1);
        }

        bool consume(std::string_view& line, std::string_view prefix)
        {
            const bool matched = line.starts_with(prefix);
            if (matched)
            {
                line.remove_prefix(prefix.size());
            }
            return matched;
        }

        std::string_view take(std::string_view& line, std::string_view characters)
        {
            const auto end = line.find_first_not_of(characters);
            const auto value = line.substr(0, end);
            line = end == line.npos ? std::string_view{} : line.substr(end);
            return value;
        }

        std::uint64_t number(std::string_view value, int base)
        {
            std::uint64_t result{};
            require(!value.empty(), "missing M2 trace counter");
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result, base);
            require(parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size(),
                "M2 trace counter overflow");
            return result;
        }

        using t_edge = std::pair<std::uint32_t, std::uint32_t>;
        struct s_record
        {
            std::uint64_t index{};
            t_edge edge;
            std::string reason;
        };

        std::optional<s_record> parse_record(std::string_view line)
        {
            constexpr std::string_view decimal = "0123456789";
            constexpr std::string_view hex = "0123456789abcdefABCDEF";
            if (!consume(line, "dispatch="))
            {
                return std::nullopt;
            }
            const auto index = take(line, decimal);
            if (index.empty() || !consume(line, " pc=0x"))
            {
                return std::nullopt;
            }
            const auto from = take(line, hex);
            if (from.empty() || !consume(line, " -> 0x"))
            {
                return std::nullopt;
            }
            const auto to = take(line, hex);
            if (to.empty() || !consume(line, " reason="))
            {
                return std::nullopt;
            }
            const auto reason = take(line, "ABCDEFGHIJKLMNOPQRSTUVWXYZ_");
            if (reason.empty() || !consume(line, "(") || take(line, decimal).empty() ||
                !consume(line, ") status=") || take(line, decimal).empty())
            {
                return std::nullopt;
            }
            const auto source = number(from, 16);
            const auto destination = number(to, 16);
            require(source <= std::numeric_limits<std::uint32_t>::max() &&
                destination <= std::numeric_limits<std::uint32_t>::max(), "M2 trace PC overflow");
            return s_record{number(index, 10),
                {static_cast<std::uint32_t>(source), static_cast<std::uint32_t>(destination)},
                std::string(reason)};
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

        using t_pc_counts = std::map<std::uint32_t, std::uint64_t>;
        using t_edge_counts = std::map<t_edge, std::uint64_t>;
        struct s_counts
        {
            std::uint64_t count{};
            t_pc_counts pcs;
            t_edge_counts edges;

            void add(const s_record& row)
            {
                ++count;
                ++pcs[row.edge.first];
                ++edges[row.edge];
            }
        };

        template<typename Key>
        t_json rank(const std::map<Key, std::uint64_t>& counts, std::size_t limit)
        {
            std::vector<std::pair<Key, std::uint64_t>> rows(counts.begin(), counts.end());
            const auto top = std::min(limit, rows.size());
            std::partial_sort(rows.begin(), rows.begin() + static_cast<std::ptrdiff_t>(top), rows.end(),
                [](const auto& left, const auto& right)
                {
                    return left.second != right.second ? left.second > right.second : left.first < right.first;
                });
            auto result = t_json::array();
            for (std::size_t i = 0; i < top; ++i)
            {
                const auto& [key, count] = rows[i];
                if constexpr (std::is_same_v<Key, t_edge>)
                {
                    result.push_back(t_json{{"from_pc", pc_text(key.first)}, {"to_pc", pc_text(key.second)},
                        {"samples", count}});
                }
                else
                {
                    result.push_back(t_json{{"pc", pc_text(key)}, {"samples", count}});
                }
            }
            return result;
        }

        t_json event_fields(std::string_view line)
        {
            constexpr std::array<std::string_view, 9> fields{"cause", "channel", "seq", "server",
                "method", "path", "load_status", "started", "epc"};
            auto result = t_json::object();
            for (; !line.empty();)
            {
                const auto first = line.find_first_not_of(whitespace);
                if (first == line.npos)
                {
                    break;
                }
                line.remove_prefix(first);
                const auto end = line.find_first_of(whitespace);
                const auto token = line.substr(0, end);
                line = end == line.npos ? std::string_view{} : line.substr(end);
                const auto eq = token.find('=');
                if (eq == token.npos || eq + 1 == token.size())
                {
                    continue;
                }
                const auto key = token.substr(0, eq);
                if (std::find(fields.begin(), fields.end(), key) != fields.end())
                {
                    result[std::string(key)] = std::string(token.substr(eq + 1));
                }
            }
            return result;
        }

        std::string basename(const std::filesystem::path& path)
        {
            const auto name = path.filename().u8string();
            return {name.begin(), name.end()};
        }
    }

    t_json inspect_m2_dispatch_trace(const std::filesystem::path& log,
        const std::filesystem::path& report, std::uint64_t top, std::uint64_t max_records,
        const std::filesystem::path& catalog, const t_json& revision)
    {
        require(top >= 1 && top <= 64 && max_records >= 1 && max_records <= 1000000,
            "invalid M2 trace limits");
        require(revision.is_null() || revision.is_string(), "invalid M2 trace revision label");
        const auto final = read_runtime_report(report);
        const auto& data = final.data;
        if (data.contains("snapshot_kind"))
        {
            require(data.at("snapshot_kind") == "stopped", "terminal runtime report required");
        }
        const auto dispatches = json_unsigned(data.at("dispatches"));
        const auto input = read_input(log);
        const auto text = input.text();
        constexpr std::array<std::pair<const char*, const char*>, 3> needles{{
            {"intc_irq", "HLE INTC IRQ:"}, {"dmac_irq", "HLE DMAC IRQ:"},
            {"committed_sif_rpc", "IOP HLE RPC committed:"}}};
        t_json events = t_json::object();
        for (const auto& [key, needle] : needles)
        {
            (void)needle;
            events[key] = {{"count", 0u}, {"first", nullptr}, {"last", nullptr}};
        }
        std::map<std::uint64_t, s_record> observations;
        std::uint64_t raw{}, repeated{}, line_number{};
        bool limit_exceeded = false;
        t_json command = nullptr;
        t_json preceding = nullptr;
        for (std::size_t offset = 0; offset < text.size();)
        {
            const auto end = text.find('\n', offset);
            const auto line = text.substr(offset, end == text.npos ? text.npos : end - offset);
            offset = end == text.npos ? text.size() : end + 1;
            ++line_number;
            const auto stripped = trim(line);
            if (stripped.starts_with("+ ") && stripped.find("ee_game_runner") != stripped.npos)
            {
                command = std::string(stripped.substr(2));
            }
            const auto record = parse_record(line);
            if (record)
            {
                if (record->index == 0 || record->index > dispatches)
                {
                    continue;
                }
                ++raw;
                const auto found = observations.find(record->index);
                if (found != observations.end())
                {
                    ++repeated;
                    found->second = *record;
                }
                else if (observations.size() >= max_records)
                {
                    limit_exceeded = true;
                }
                else
                {
                    observations.emplace(record->index, *record);
                }
                preceding = record->index;
            }
            for (const auto& [key, needle] : needles)
            {
                if (line.find(needle) == line.npos)
                {
                    continue;
                }
                auto& event = events[key];
                const t_json observation{{"line", line_number}, {"preceding_trace_dispatch", preceding},
                    {"fields", event_fields(line)}};
                event["count"] = json_unsigned(event.at("count")) + 1;
                if (event.at("first").is_null())
                {
                    event["first"] = observation;
                }
                event["last"] = observation;
            }
        }
        s_counts all;
        std::array<s_counts, 3> phase_counts;
        const std::array<std::uint64_t, 4> boundaries{0, std::min<std::uint64_t>(dispatches, 6000),
            std::min<std::uint64_t>(dispatches, 12500), dispatches};
        std::map<std::string, std::uint64_t> reasons;
        for (const auto& [index, record] : observations)
        {
            all.add(record);
            ++reasons[record.reason];
            const std::size_t phase = index <= boundaries[1] ? 0u : index <= boundaries[2] ? 1u : 2u;
            phase_counts[phase].add(record);
        }
        const auto rank_limit = static_cast<std::size_t>(top);
        auto phases = t_json::array();
        for (std::size_t i = 0; i < phase_counts.size(); ++i)
        {
            if (boundaries[i + 1] > boundaries[i])
            {
                phases.push_back(t_json{{"from_dispatch_exclusive", boundaries[i]},
                    {"to_dispatch_inclusive", boundaries[i + 1]},
                    {"observed_dispatch_indices", phase_counts[i].count},
                    {"hot_pcs", rank(phase_counts[i].pcs, rank_limit)},
                    {"hot_transitions", rank(phase_counts[i].edges, rank_limit)}});
            }
        }
        const auto flag = [&](std::string_view needle)
        {
            return command.is_null() ? t_json(nullptr) :
                t_json(json_text(command).find(needle) != std::string::npos);
        };
        t_json result{{"schema", "ee-m2-dispatch-log-analysis-v1"},
            {"source", "existing_guest_trace_and_final_report"},
            {"observation_unit", "last_native_dispatch_record_per_index"},
            {"runtime_launch_allowed", false},
            {"dispatches_reported", dispatches}, {"trace_records", raw},
            {"distinct_dispatch_indices", observations.size()}, {"repeated_dispatch_indices", repeated},
            {"indices_not_observed", dispatches - static_cast<std::uint64_t>(observations.size())},
            {"record_limit", max_records}, {"record_limit_exceeded", limit_exceeded},
            {"final_runner_command", command}, {"final_runner_flags", {
                {"webgpu_snapshot_requested", flag("--gs-webgpu-snapshot")},
                {"cpu_display_snapshot_requested", flag("--gs-snapshot")},
                {"cpu_upload_snapshot_requested", flag("--gs-upload-snapshot")},
                {"reference_compat_clock_requested", flag("--ee-clock=reference-compat")}}},
            {"event_counts", events}, {"guest_clock", {
                {"source", data.value("ee_cycle_source", t_json(nullptr))},
                {"gs_fields_started", data.value("gs_fields_started", t_json(nullptr))},
                {"scheduler_yields", data.value("scheduler_yields", t_json(nullptr))},
                {"guest_instruction_attempts", data.value("guest_instruction_attempts", t_json(nullptr))}}},
            {"hot_pcs", rank(all.pcs, rank_limit)}, {"hot_transitions", rank(all.edges, rank_limit)},
            {"exit_reasons", reasons}, {"phases", phases},
            {"limitations", {"trace_has_host_dispatch_boundaries_not_every_guest_instruction",
                "preceding_trace_dispatch_for_events_is_not_a_cycle_timestamp",
                "late_events_must_be_checked_against_guest_owned_state",
                "absence_from_log_is_not_proof_that_a_hardware_event_could_not_occur",
                "pc_to_wait_predicate_requires_guest_elf_disassembly"}},
            {"inputs", {{"boot_log", basename(log)}, {"boot_log_sha256", input.sha256},
                {"report", basename(report)}, {"report_sha256", final.sha256}}},
            {"revision", revision}};
        if (!catalog.empty())
        {
            const auto evidence = read_input(catalog);
            const auto parsed = parse_json(evidence.text());
            require(parsed.at("schema") == "iop-disc-catalog-v1", "invalid IOP catalogue schema");
            const auto count = parsed.value("runtime_rpc_commit_count", t_json(nullptr));
            const auto logged = events.at("committed_sif_rpc").at("count");
            if (!count.is_null())
            {
                (void)json_unsigned(count);
            }
            result["inputs"]["catalog"] = basename(catalog);
            result["inputs"]["catalog_sha256"] = evidence.sha256;
            result["catalog_evidence"] = {{"elf_sha256", parsed.value("elf_sha256", t_json(nullptr))},
                {"elf_sha256_provenance", "catalog_field_not_rehashed_elf"},
                {"rpc_commits_reported", count}, {"rpc_commits_logged", logged},
                {"rpc_count_agrees", count == logged}};
        }
        require(digest_regular_file(log).sha256 == input.sha256 &&
            digest_regular_file(report).sha256 == final.sha256 &&
            (catalog.empty() || digest_regular_file(catalog).sha256 ==
                json_text(result.at("inputs").at("catalog_sha256"))), "M2 trace input changed");
        return result;
    }
}
