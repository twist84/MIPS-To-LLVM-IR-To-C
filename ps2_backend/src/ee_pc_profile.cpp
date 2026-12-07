#include "ps2_backend/ee_pc_profile.h"
#include "ps2_backend/function_ownership.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <cstddef>
#include <vector>

namespace ps2_backend
{
    namespace
    {
        using t_counts = std::array<std::uint64_t, 6>;
        using t_owner = std::pair<std::uint32_t, std::string>;
        constexpr std::array<const char*, 6> names{"calls", "dispatches", "instructions",
            "idle_charged", "native_boundary_ns", "nested_ns"};
        constexpr std::string_view csv_header =
            "pc,calls,dispatches,instructions,idle_charged,native_boundary_ns,nested_ns";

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
            require(before.size == bytes.size() && before.sha256 == sha.finish(), "profile input changed");
            return {std::move(bytes), before.sha256};
        }

        std::string_view line_at(std::string_view text, std::size_t& offset)
        {
            const auto end = text.find('\n', offset);
            auto line = text.substr(offset, end == text.npos ? text.npos : end - offset);
            offset = end == text.npos ? text.size() : end + 1;
            if (line.ends_with('\r'))
            {
                line.remove_suffix(1);
            }
            return line;
        }

        std::uint64_t number(std::string_view value)
        {
            std::uint64_t result{};
            require(!value.empty(), "missing profile counter");
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
            require(parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size(),
                "invalid profile counter");
            return result;
        }

        std::uint64_t take_number(std::string_view& line, std::string_view suffix)
        {
            const auto pos = line.find(suffix);
            require(pos != line.npos, "invalid PC profile summary");
            const auto result = number(line.substr(0, pos));
            line.remove_prefix(pos + suffix.size());
            return result;
        }

        struct s_summary
        {
            std::uint64_t count{}, instructions{}, idle{}, nested_enabled{}, nested{}, native{};
        };

        s_summary read_summary(std::string_view text, bool nested_enabled)
        {
            constexpr std::string_view prefix = "EE profile: ";
            std::optional<s_summary> result;
            for (std::size_t offset = 0; offset < text.size();)
            {
                auto line = line_at(text, offset);
                // The runner may also print unrelated EE profile lines.
                if (!line.starts_with(prefix) || line.find(" entry PCs, ") == line.npos)
                {
                    continue;
                }
                require(!result, "ambiguous PC profile summary");
                line.remove_prefix(prefix.size());
                s_summary summary;
                summary.count = take_number(line, " entry PCs, ");
                summary.instructions = take_number(line,
                    " guest instructions (ranked by inclusive native boundary time; compilation excluded) idle_charged=");
                summary.idle = take_number(line, " nested_profile=");
                summary.nested_enabled = take_number(line, " nested_ns=");
                summary.nested = take_number(line, " native_ns=");
                summary.native = number(line);
                result = summary;
            }
            require(result.has_value(), "missing PC profile summary");
            const auto summary = *result;
            require(summary.count > 0 && summary.count <= 1000000 && summary.native > 0 &&
                summary.nested_enabled == static_cast<std::uint64_t>(nested_enabled) &&
                (nested_enabled ? summary.nested > 0 && summary.nested <= summary.native : summary.nested == 0),
                "unexpected PC profile accounting");
            return summary;
        }

        struct s_owner_index
        {
            std::map<std::uint32_t, t_owner> candidates;
            t_pc_owners blocks;
        };

        s_owner_index index_owners(const t_json& metadata)
        {
            const auto& functions = json_array(metadata.at("functions"));
            require(!functions.empty() && json_unsigned(metadata.at("function_count")) == functions.size(),
                "invalid owner metadata");
            s_owner_index result;
            std::set<std::uint32_t> entries;
            for (const auto& fn : functions)
            {
                const auto owner = patch_pc(fn.at("vaddr"));
                require(owner != 0 && entries.insert(owner).second, "invalid or duplicate function owner");
                const auto& path = json_text(fn.at("ir_path"));
                const auto pos = path.find_last_of("/\\");
                const auto module = pos == path.npos ? path : path.substr(pos + 1);
                require(module.ends_with(".ll"), "invalid function module");
                for (const auto& pc_value : json_array(fn.at("block_pcs")))
                {
                    const auto pc = patch_pc(pc_value);
                    // Preserve the historical metadata-order candidate;
                    // record all other candidates instead of claiming ownership.
                    result.candidates.try_emplace(pc, owner, module);
                    require(result.blocks[pc].insert(owner).second, "duplicate owner block PC");
                }
            }
            return result;
        }

        struct s_row
        {
            std::uint32_t pc{};
            t_owner owner;
            t_counts counts{};
        };

        std::string_view token(std::string_view& line, bool final)
        {
            const auto end = line.find(',');
            require((end == line.npos) == final, "PC profile columns differ");
            const auto value = line.substr(0, end);
            line = final ? std::string_view{} : line.substr(end + 1);
            return value;
        }

        s_row parse_row(std::string_view line, const s_owner_index& index, bool nested_enabled)
        {
            s_row row;
            row.pc = patch_pc(t_json(std::string(token(line, false))));
            for (std::size_t i = 0; i < row.counts.size(); ++i)
            {
                row.counts[i] = number(token(line, i + 1 == row.counts.size()));
            }
            require(row.counts[0] > 0 && row.counts[3] <= row.counts[2] &&
                row.counts[5] <= row.counts[4] && (nested_enabled || row.counts[5] == 0),
                "invalid PC profile row");
            const auto found = index.candidates.find(row.pc);
            row.owner = found == index.candidates.end() ? t_owner{0, "unresolved"} : found->second;
            return row;
        }

        void add(t_counts& target, const t_counts& source)
        {
            for (std::size_t i = 0; i < target.size(); ++i)
            {
                require(source[i] <= std::numeric_limits<std::uint64_t>::max() - target[i],
                    "PC profile counter overflow");
                target[i] += source[i];
            }
        }

        t_json counts_json(const t_counts& counts)
        {
            auto result = t_json::object();
            for (std::size_t i = 0; i < counts.size(); ++i)
            {
                result[names[i]] = counts[i];
            }
            return result;
        }

        t_json owner_json(const t_owner& owner, const t_counts& counts)
        {
            auto result = counts_json(counts);
            result["owner"] = owner.first;
            result["module"] = owner.second;
            return result;
        }

        void hash_text(c_sha256& sha, std::string_view text)
        {
            sha.update(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
        }

        std::string count_identity(const std::map<std::uint32_t, s_row>& rows)
        {
            c_sha256 sha;
            hash_text(sha, "[");
            bool separator = false;
            for (const auto& [pc, row] : rows)
            {
                if (separator)
                {
                    hash_text(sha, ",");
                }
                separator = true;
                // Exact compact Python sorted-list identity; timing is excluded.
                const auto item = t_json::array({pc, row.counts[0], row.counts[1],
                    row.counts[2], row.counts[3]}).dump();
                hash_text(sha, item);
            }
            hash_text(sha, "]");
            return sha.finish();
        }
    }

    t_json inspect_ee_pc_profile(const std::filesystem::path& csv,
        const std::filesystem::path& log, const std::filesystem::path& metadata,
        bool nested_enabled, std::uint64_t first, std::uint64_t last)
    {
        require(first < last, "invalid dispatch window");
        const auto csv_input = read_input(csv);
        const auto log_input = read_input(log);
        const auto meta_input = read_input(metadata);
        const auto summary = read_summary(log_input.text(), nested_enabled);
        const auto index = index_owners(parse_json(meta_input.text()));
        const auto text = csv_input.text();
        std::size_t offset{};
        require(line_at(text, offset) == csv_header, "PC profile columns differ");
        std::map<std::uint32_t, s_row> rows;
        std::map<t_owner, t_counts> groups;
        t_counts totals{};
        std::uint64_t ambiguous{}, ambiguous_native{};
        for (; offset < text.size();)
        {
            const auto line = line_at(text, offset);
            if (line.empty())
            {
                continue;
            }
            require(rows.size() < summary.count, "too many PC profile rows");
            const auto row = parse_row(line, index, nested_enabled);
            require(rows.emplace(row.pc, row).second, "duplicate PC profile row");
            add(totals, row.counts);
            add(groups[row.owner], row.counts);
            const auto found = index.blocks.find(row.pc);
            if (found != index.blocks.end() && found->second.size() > 1)
            {
                ++ambiguous;
                ambiguous_native += row.counts[4];
            }
        }
        require(rows.size() == summary.count && totals[2] == summary.instructions &&
            totals[3] == summary.idle && totals[4] == summary.native && totals[5] == summary.nested &&
            totals[1] > 0 && totals[0] >= totals[1], "PC profile CSV totals differ");
        const auto window = last - first;
        require((totals[1] >= window || window - totals[1] <= 1024) &&
            (totals[1] <= window || totals[1] - window <= 1025),
            "late PC profile dispatch coverage differs");

        std::vector<const s_row*> ranked;
        ranked.reserve(rows.size());
        for (const auto& [pc, row] : rows)
        {
            (void)pc;
            ranked.push_back(&row);
        }
        const auto top = std::min<std::size_t>(100, ranked.size());
        std::partial_sort(ranked.begin(), ranked.begin() + static_cast<std::ptrdiff_t>(top), ranked.end(),
            [](const s_row* left, const s_row* right)
            {
                return left->counts[4] != right->counts[4] ?
                    left->counts[4] > right->counts[4] : left->pc < right->pc;
            });
        auto top_entries = t_json::array();
        for (std::size_t i = 0; i < top; ++i)
        {
            const auto& row = *ranked[i];
            auto item = owner_json(row.owner, row.counts);
            item["pc"] = row.pc;
            top_entries.push_back(std::move(item));
        }
        std::vector<std::pair<t_owner, t_counts>> owners(groups.begin(), groups.end());
        std::sort(owners.begin(), owners.end(), [](const auto& left, const auto& right)
        {
            return left.second[4] != right.second[4] ? left.second[4] > right.second[4] : left.first < right.first;
        });
        auto owner_rows = t_json::array();
        std::uint64_t unresolved{};
        for (const auto& [owner, counts] : owners)
        {
            owner_rows.push_back(owner_json(owner, counts));
            if (owner.first == 0)
            {
                unresolved += counts[4];
            }
        }
        require(digest_regular_file(csv).sha256 == csv_input.sha256 &&
            digest_regular_file(log).sha256 == log_input.sha256 &&
            digest_regular_file(metadata).sha256 == meta_input.sha256, "PC profile input changed");
        return t_json{{"schema", "ps2-ee-pc-profile-v1"}, {"runtime_launch_allowed", false},
            {"sha256", csv_input.sha256}, {"log_sha256", log_input.sha256},
            {"metadata_sha256", meta_input.sha256}, {"first", first}, {"last", last},
            {"totals", counts_json(totals)}, {"unique_pcs", rows.size()}, {"unique_owners", owners.size()},
            {"count_identity", count_identity(rows)}, {"nested_enabled", nested_enabled},
            {"non_idle_instructions", totals[2] - totals[3]}, {"unresolved_native_ns", unresolved},
            {"ambiguous_pcs", ambiguous}, {"ambiguous_native_ns", ambiguous_native},
            {"top_entries", top_entries}, {"owners", owner_rows}, {"ownership_is_lookup_candidate", true}};
    }

    namespace
    {
        // Keep the exact integral and half-unit parts for sorting without
        // overflowing a uint64 sum or losing ordering in floating point.
        using t_mean = std::pair<std::uint64_t, bool>;
        using t_pair = std::array<std::uint64_t, 2>;

        t_mean mean_parts(const t_pair& values)
        {
            const auto remainder = (values[0] % 2) + (values[1] % 2);
            return {values[0] / 2 + values[1] / 2 + remainder / 2, remainder % 2 != 0};
        }

        t_json mean_json(const t_mean& mean)
        {
            return mean.second ? t_json(static_cast<double>(mean.first) + 0.5) : t_json(mean.first);
        }

        struct s_pair_row
        {
            t_owner owner;
            t_pair times{}, nested{}, attempts{}, remaining{};
            t_mean mean_native{};
        };
    }

    t_json inspect_ee_pc_profile_pair(const std::filesystem::path& csv_a,
        const std::filesystem::path& log_a, const std::filesystem::path& csv_b,
        const std::filesystem::path& log_b, const std::filesystem::path& metadata,
        bool nested_enabled, std::uint64_t first, std::uint64_t last)
    {
        const std::array<t_json, 2> profiles{
            inspect_ee_pc_profile(csv_a, log_a, metadata, nested_enabled, first, last),
            inspect_ee_pc_profile(csv_b, log_b, metadata, nested_enabled, first, last)};
        require(profiles[0].at("metadata_sha256") == profiles[1].at("metadata_sha256"),
            "paired profile metadata differs");
        std::map<t_owner, s_pair_row> joined;
        for (std::size_t i = 0; i < profiles.size(); ++i)
        {
            for (const auto& row : json_array(profiles[i].at("owners")))
            {
                const t_owner key{patch_pc(row.at("owner")), json_text(row.at("module"))};
                auto& group = joined[key];
                group.owner = key;
                group.times[i] = json_unsigned(row.at("native_boundary_ns"));
                group.nested[i] = json_unsigned(row.at("nested_ns"));
                group.attempts[i] = json_unsigned(row.at("instructions")) - json_unsigned(row.at("idle_charged"));
                group.remaining[i] = group.times[i] - group.nested[i];
            }
        }
        std::vector<s_pair_row> ranked;
        ranked.reserve(joined.size());
        for (auto& [key, row] : joined)
        {
            (void)key;
            row.mean_native = mean_parts(row.times);
            ranked.push_back(std::move(row));
        }
        std::sort(ranked.begin(), ranked.end(), [](const s_pair_row& left, const s_pair_row& right)
        {
            return left.mean_native != right.mean_native ? left.mean_native > right.mean_native : left.owner < right.owner;
        });
        auto owners = t_json::array();
        for (const auto& row : ranked)
        {
            owners.push_back(t_json{{"owner", row.owner.first}, {"module", row.owner.second},
                {"native_ns", row.times}, {"nested_ns", row.nested},
                {"remaining_ns", row.remaining}, {"non_idle_instructions", row.attempts},
                {"mean_nested_ns", mean_json(mean_parts(row.nested))},
                {"mean_remaining_ns", mean_json(mean_parts(row.remaining))},
                {"mean_native_ns", mean_json(row.mean_native)}});
        }
        require(digest_regular_file(csv_a).sha256 == json_text(profiles[0].at("sha256")) &&
            digest_regular_file(log_a).sha256 == json_text(profiles[0].at("log_sha256")) &&
            digest_regular_file(csv_b).sha256 == json_text(profiles[1].at("sha256")) &&
            digest_regular_file(log_b).sha256 == json_text(profiles[1].at("log_sha256")) &&
            digest_regular_file(metadata).sha256 == json_text(profiles[0].at("metadata_sha256")),
            "paired PC profile input changed");
        return t_json{{"schema", "ps2-ee-pc-profile-pair-v1"}, {"runtime_launch_allowed", false},
            {"ownership_is_lookup_candidate", true}, {"matched_execution_proven", false},
            {"count_identity_match", profiles[0].at("count_identity") == profiles[1].at("count_identity")},
            {"profiles", profiles}, {"owners", owners}};
    }
}
