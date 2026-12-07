#include "ps2_backend/ir_overlap.h"
#include "ps2_backend/ir_diagnostics.h"
#include "ps2_backend/inventory.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ps2_backend
{
    namespace
    {
        using t_pcs = std::set<std::uint32_t>;
        using t_rank = std::vector<t_json>;

        // Retain only the best N candidates. Equal keys retain traversal order.
        template <typename Less>
        void rank_row(t_rank& rows, t_json row, std::size_t top, Less less)
        {
            if (rows.size() < top || less(row, rows.back()))
            {
                rows.insert(std::upper_bound(rows.begin(), rows.end(), row, less), std::move(row));
                if (rows.size() > top)
                {
                    rows.pop_back();
                }
            }
        }

        auto rank_by(const char* count, const char* tie)
        {
            return [=](const t_json& left, const t_json& right)
            {
                const auto a = left.at(count).get<std::uint64_t>();
                const auto b = right.at(count).get<std::uint64_t>();
                return a != b ? a > b : left.at(tie) < right.at(tie);
            };
        }

        struct s_block
        {
            t_pcs members, internal, external;
            bool operator==(const s_block&) const = default;
        };

        using t_graph = std::map<std::uint32_t, s_block>;

        struct s_module
        {
            std::string name;
            t_pcs pcs, blocks;
            t_graph graph;
        };

        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        bool subset(const t_pcs& left, const t_pcs& right)
        {
            return std::includes(right.begin(), right.end(), left.begin(), left.end());
        }

        t_pcs intersect(const t_pcs& left, const t_pcs& right)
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

        // Equal observed membership and edges only. Exclude open regions,
        // terminal-free cycles and components with paths into such cycles.
        std::vector<t_pcs> shared_tails(const t_graph& left, const t_graph& right)
        {
            t_pcs shared;
            std::map<std::uint32_t, t_pcs> predecessors;
            for (const auto& [pc, block] : left)
            {
                const auto found = right.find(pc);
                if (found != right.end() && found->second == block && !block.members.empty())
                {
                    shared.insert(pc);
                    for (const auto target : block.internal)
                    {
                        predecessors[target].insert(pc);
                    }
                }
            }
            std::vector<std::uint32_t> pending;
            for (const auto pc : shared)
            {
                if (!subset(left.at(pc).internal, shared))
                {
                    pending.push_back(pc);
                }
            }
            for (; !pending.empty();)
            {
                const auto pc = pending.back();
                pending.pop_back();
                if (shared.erase(pc) != 0)
                {
                    for (const auto pred : predecessors[pc])
                    {
                        if (shared.contains(pred))
                        {
                            pending.push_back(pred);
                        }
                    }
                }
            }
            t_pcs reachable;
            for (const auto pc : shared)
            {
                if (left.at(pc).internal.empty())
                {
                    reachable.insert(pc);
                    pending.push_back(pc);
                }
            }
            for (; !pending.empty();)
            {
                const auto pc = pending.back();
                pending.pop_back();
                for (const auto pred : predecessors[pc])
                {
                    if (shared.contains(pred) && reachable.insert(pred).second)
                    {
                        pending.push_back(pred);
                    }
                }
            }
            std::vector<t_pcs> regions;
            for (; !reachable.empty();)
            {
                const auto first = *reachable.begin();
                reachable.erase(first);
                t_pcs component{first};
                pending.push_back(first);
                for (; !pending.empty();)
                {
                    const auto pc = pending.back();
                    pending.pop_back();
                    const auto visit = [&](const t_pcs& adjacent)
                    {
                        for (const auto next : adjacent)
                        {
                            if (reachable.erase(next) != 0)
                            {
                                component.insert(next);
                                pending.push_back(next);
                            }
                        }
                    };
                    visit(predecessors[pc]);
                    visit(left.at(pc).internal);
                }
                if (component.size() > 1 && std::all_of(component.begin(), component.end(),
                    [&](const auto pc) { return subset(left.at(pc).internal, component); }))
                {
                    regions.push_back(std::move(component));
                }
            }
            return regions;
        }

        using t_paths = t_module_paths;

        t_paths list_modules(const std::filesystem::path& root)
        {
            t_paths paths;
            for (const auto& entry : std::filesystem::directory_iterator(root))
            {
                if (entry.path().extension() == ".ll")
                {
                    const auto u8 = entry.path().filename().u8string();
                    const std::string name(u8.begin(), u8.end());
                    paths.emplace(name, entry.path());
                }
            }
            require(!paths.empty() && paths.size() <= 65536, "invalid IR directory module count");
            return paths;
        }
    }

    void rank_ir_modules(t_json& report, std::size_t top)
    {
        require(top > 0 && top <= max_ir_rank, "invalid IR ranking limit");
        t_rank overlaps, objects, executable;
        for (const auto& source : json_array(report.at("module_details")))
        {
            auto row = source;
            const auto shared = row.at("shared_guest_pcs").get<std::uint64_t>();
            row["shared_guest_percent"] = 100.0 * static_cast<double>(shared) /
                static_cast<double>(row.at("guest_pcs").get<std::uint64_t>());
            if (row.contains("object_file_bytes"))
            {
                rank_row(objects, row, top, rank_by("object_file_bytes", "module"));
                rank_row(executable, row, top, rank_by("native_executable_bytes", "module"));
            }
            else
            {
                row["object_file_bytes"] = nullptr;
                row["native_executable_bytes"] = nullptr;
            }
            if (shared != 0)
            {
                rank_row(overlaps, std::move(row), top, rank_by("shared_guest_pcs", "module"));
            }
        }
        report["largest_overlaps"] = std::move(overlaps);
        report["largest_native_modules"] = std::move(objects);
        report["largest_native_executable_modules"] = std::move(executable);
    }

    t_json inspect_ir_paths(const t_module_paths& paths, const s_discovery_inputs* discovery, std::size_t top)
    {
        require(top <= max_ir_rank, "invalid IR ranking limit");
        require(!paths.empty() && paths.size() <= 65536, "invalid IR module count");
        std::vector<s_module> modules;
        std::map<std::uint32_t, std::vector<std::size_t>> owners;
        std::map<std::uint32_t, std::uint64_t> block_counts;
        std::map<std::pair<std::uint32_t, t_pcs>, std::size_t> terminals;
        t_pcs annotations;
        std::uint64_t bytes{}, total_pcs{}, total_blocks{}, repeated{}, switches{};
        t_json hashes = t_json::object();
        for (const auto& [name, path] : paths)
        {
            const auto report = inspect_ee_ir(path);
            hashes[name] = report.at("sha256");
            bytes += json_unsigned(report.at("size"));
            const auto& scan = report.at("scan");
            auto pcs = scan.at("pcs").get<t_pcs>();
            if (pcs.empty())
            {
                continue;
            }
            auto blocks = scan.at("blocks").get<t_pcs>();
            const auto unique = scan.at("annotations").get<t_pcs>();
            annotations.insert(unique.begin(), unique.end());
            repeated += json_unsigned(scan.at("annotation_occurrences")) - unique.size();
            switches += json_boolean(scan.at("has_switch")) ? 1u : 0u;
            total_pcs += pcs.size();
            total_blocks += blocks.size();
            for (const auto pc : pcs)
            {
                owners[pc].push_back(modules.size());
            }
            for (const auto pc : blocks)
            {
                ++block_counts[pc];
            }
            t_graph graph;
            for (const auto& row : json_array(scan.at("graph")))
            {
                const auto pc = row.at("pc").get<std::uint32_t>();
                graph.emplace(pc, s_block{row.at("members").get<t_pcs>(),
                    row.at("internal").get<t_pcs>(), row.at("external").get<t_pcs>()});
            }
            for (const auto& row : json_array(scan.at("terminals")))
            {
                ++terminals[{row.at("pc").get<std::uint32_t>(), row.at("members").get<t_pcs>()}];
            }
            modules.push_back({name, std::move(pcs), std::move(blocks), std::move(graph)});
        }
        require(!modules.empty(), "no guest instruction annotations found");

        std::set<std::size_t> contained, partial;
        std::uint64_t equal_pairs{}, contained_pairs{}, partial_pairs{}, pc_only_pairs{}, tail_count{};
        t_json tails = t_json::array();
        t_rank ranked_tails;
        for (std::size_t i = 0; i < modules.size(); ++i)
        {
            const auto& left = modules[i];
            std::set<std::size_t> candidates;
            for (const auto pc : left.pcs)
            {
                for (const auto j : owners.at(pc))
                {
                    if (j > i)
                    {
                        candidates.insert(j);
                    }
                }
            }
            for (const auto j : candidates)
            {
                const auto& right = modules[j];
                const auto common = intersect(left.blocks, right.blocks);
                if (common.size() > 1)
                {
                    for (const auto& region : shared_tails(left.graph, right.graph))
                    {
                        ++tail_count;
                        t_pcs members;
                        for (const auto pc : region)
                        {
                            const auto& block = left.graph.at(pc);
                            members.insert(block.members.begin(), block.members.end());
                        }
                        t_json row{{"modules", {left.name, right.name}},
                            {"guest_blocks", region.size()}, {"guest_pcs", members.size()},
                            {"block_starts", region}};
                        if (top != 0)
                        {
                            rank_row(ranked_tails, std::move(row), top, rank_by("guest_pcs", "modules"));
                        }
                        else
                        {
                            tails.push_back(std::move(row));
                        }
                    }
                }
                if (left.pcs == right.pcs && left.blocks == right.blocks)
                {
                    ++equal_pairs;
                    contained.insert(i);
                    contained.insert(j);
                }
                else if (subset(left.pcs, right.pcs) && subset(left.blocks, right.blocks))
                {
                    ++contained_pairs;
                    contained.insert(i);
                }
                else if (subset(right.pcs, left.pcs) && subset(right.blocks, left.blocks))
                {
                    ++contained_pairs;
                    contained.insert(j);
                }
                else if (!common.empty())
                {
                    ++partial_pairs;
                    partial.insert(i);
                    partial.insert(j);
                }
                else
                {
                    ++pc_only_pairs;
                }
            }
        }
        t_json rows = t_json::array();
        std::uint64_t overlapping{};
        for (std::size_t i = 0; i < modules.size(); ++i)
        {
            const auto& module = modules[i];
            const auto shared_pcs = std::count_if(module.pcs.begin(), module.pcs.end(),
                [&](const auto pc) { return owners.at(pc).size() > 1; });
            const auto shared_blocks = std::count_if(module.blocks.begin(), module.blocks.end(),
                [&](const auto pc) { return block_counts.at(pc) > 1; });
            overlapping += shared_pcs != 0 ? 1u : 0u;
            rows.push_back(t_json{{"module", module.name}, {"guest_pcs", module.pcs.size()},
                {"guest_blocks", module.blocks.size()}, {"shared_guest_pcs", shared_pcs},
                {"shared_block_starts", shared_blocks}, {"wholly_contained", contained.contains(i)},
                {"partially_overlapping", partial.contains(i)}});
        }
        const auto attribution = discovery ? attribute_discovery(*discovery, hashes, owners, rows) : t_json(nullptr);
        for (const auto& [name, path] : paths)
        {
            require(digest_regular_file(path).sha256 == json_text(hashes.at(name)),
                "IR module changed during overlap inspection");
        }
        const auto multiple = std::count_if(owners.begin(), owners.end(),
            [](const auto& row) { return row.second.size() > 1; });
        const auto multiple_blocks = std::count_if(block_counts.begin(), block_counts.end(),
            [](const auto& row) { return row.second > 1; });
        const auto shared_terminals = std::count_if(terminals.begin(), terminals.end(),
            [](const auto& row) { return row.second > 1; });
        t_json result{{"schema", "ps2-ee-ir-overlap-v1"}, {"runtime_launch_allowed", false},
            {"ir_hashes", hashes}, {"modules_scanned", paths.size()}, {"aggregate_ir_bytes", bytes},
            {"guest_modules", modules.size()}, {"unique_guest_pcs", owners.size()},
            {"unique_annotated_or_counted_guest_pcs", owners.size()}, {"unique_annotated_guest_pcs", annotations.size()},
            {"module_scoped_guest_pcs", total_pcs}, {"cross_module_excess_pc_copies", total_pcs - owners.size()},
            {"pcs_in_multiple_modules", multiple}, {"within_module_excess_annotations", repeated},
            {"guest_modules_with_entry_switch", switches}, {"unique_block_starts", block_counts.size()},
            {"module_scoped_block_starts", total_blocks}, {"cross_module_excess_block_copies", total_blocks - block_counts.size()},
            {"blocks_in_multiple_modules", multiple_blocks}, {"wholly_contained_modules", contained.size()},
            {"strict_containment_pairs", contained_pairs}, {"equal_cfg_coverage_pairs", equal_pairs},
            {"partially_overlapping_modules", partial.size()}, {"partial_overlap_pairs", partial_pairs},
            {"pc_only_overlap_pairs", pc_only_pairs}, {"overlapping_modules", overlapping},
            {"shared_terminal_block_candidates", shared_terminals},
            {"multi_block_shared_tail_pair_regions", tail_count}, {"shared_tail_regions", tails},
            {"module_details", rows}};
        if (discovery)
        {
            result["discovery"] = attribution;
        }
        if (top != 0)
        {
            t_rank duplicated, ranked_terminals;
            for (const auto& [pc, group] : owners)
            {
                if (group.size() > 1)
                {
                    rank_row(duplicated, t_json{{"pc", pc}, {"module_count", group.size()}},
                        top, rank_by("module_count", "pc"));
                }
            }
            // The ordered terminal map supplies the member-set tie break for
            // equal counts and PCs; rank_row preserves equal-key order.
            for (const auto& [key, count] : terminals)
            {
                if (count > 1)
                {
                    rank_row(ranked_terminals, t_json{{"pc", key.first},
                        {"guest_pcs", key.second.size()}, {"module_count", count},
                        {"members", key.second}}, top, rank_by("module_count", "pc"));
                }
            }
            for (auto& row : ranked_terminals)
            {
                const auto pc = row.at("pc").get<std::uint32_t>();
                const auto members = row.at("members").get<t_pcs>();
                t_json names = t_json::array();
                for (const auto& module : modules)
                {
                    const auto block = module.graph.find(pc);
                    if (block != module.graph.end() && block->second.internal.empty() &&
                        block->second.members == members)
                    {
                        names.push_back(module.name);
                        if (names.size() == top)
                        {
                            break;
                        }
                    }
                }
                row.erase("members");
                row["modules"] = std::move(names);
            }
            result.erase("shared_tail_regions");
            result["rank_limit"] = top;
            result["largest_shared_tail_regions"] = std::move(ranked_tails);
            result["largest_shared_terminal_blocks"] = std::move(ranked_terminals);
            result["most_duplicated_pcs"] = std::move(duplicated);
            result["cross_module_excess_pc_percent"] = 100.0 *
                static_cast<double>(total_pcs - owners.size()) / static_cast<double>(total_pcs);
            rank_ir_modules(result, top);
        }
        return result;
    }

    t_json inspect_ir_overlap(const std::filesystem::path& directory, const s_discovery_inputs* discovery, std::size_t top)
    {
        const auto root = std::filesystem::absolute(directory).lexically_normal();
        require(std::filesystem::is_directory(root) && std::filesystem::canonical(root) == root,
            "IR directory must be ordinary");
        const auto paths = list_modules(root);
        const auto result = inspect_ir_paths(paths, discovery, top);
        require(list_modules(root) == paths, "IR directory inventory changed");
        return result;
    }
}
