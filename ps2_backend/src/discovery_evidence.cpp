#include "ps2_backend/discovery_evidence.h"
#include "ps2_backend/function_ownership.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <charconv>
#include <optional>
#include <stdexcept>

namespace ps2_backend
{
    namespace
    {
        using t_pcs = std::set<std::uint32_t>;

        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        std::string hex_pc(std::uint32_t pc)
        {
            char digits[8]{};
            const auto result = std::to_chars(digits, digits + sizeof(digits), pc, 16);
            return "0x" + std::string(digits, result.ptr);
        }

        struct s_input
        {
            std::filesystem::path path;
            std::string sha256;
        };

        std::string read_input(const std::filesystem::path& path, std::vector<s_input>& checks)
        {
            const auto before = digest_regular_file(path);
            const auto bytes = read_elf_bytes(path);
            c_sha256 sha;
            sha.update(bytes);
            require(before.size == bytes.size() && before.sha256 == sha.finish(), "discovery input changed");
            checks.push_back({path, before.sha256});
            return std::string(bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        void merge(t_discovery_sources& destination, const t_discovery_sources& source)
        {
            for (const auto& [pc, labels] : source)
            {
                destination[pc].insert(labels.begin(), labels.end());
            }
        }

        t_discovery_sources source_map(const t_json& data)
        {
            t_discovery_sources result;
            for (const auto& [key, values] : json_object(data))
            {
                const auto pc = patch_pc(t_json(key));
                require(!result.contains(pc), "duplicate normalized discovery address");
                auto& labels = result[pc];
                for (const auto& label : json_array(values))
                {
                    const auto& name = json_text(label);
                    require(!name.empty(), "empty discovery source");
                    labels.insert(name);
                }
            }
            return result;
        }
    }

    t_discovery_sources collect_discovery_evidence(std::string_view text)
    {
        constexpr std::pair<std::string_view, std::string_view> prefixes[] = {
            {"live cache-miss: PC=", "runtime_cache_miss"},
            {"auto-expand: compiling reachable PC ", "runtime_cache_miss"},
            {"auto-expand: guest-reached PC ", "runtime_cache_miss"},
            {"auto-expand: compiling table sibling PC ", "runtime_table_sibling"}
        };
        t_discovery_sources result;
        for (std::size_t offset = 0; offset < text.size();)
        {
            const auto end = text.find('\n', offset);
            const auto line = text.substr(offset, end == text.npos ? text.npos : end - offset);
            offset = end == text.npos ? text.size() : end + 1;
            for (const auto& [prefix, label] : prefixes)
            {
                if (!line.starts_with(prefix))
                {
                    continue;
                }
                auto value = line.substr(prefix.size());
                if (!value.starts_with("0x"))
                {
                    continue;
                }
                value.remove_prefix(2);
                const auto length = value.find_first_not_of("0123456789abcdefABCDEF");
                value = value.substr(0, length);
                if (!value.empty())
                {
                    const auto pc = patch_pc(t_json("0x" + std::string(value)));
                    result[pc].insert(std::string(label));
                }
                break;
            }
        }
        return result;
    }

    t_json attribute_discovery(const s_discovery_inputs& inputs, const t_json& ir_hashes,
        const t_module_coverage& owners, t_json& module_rows)
    {
        std::vector<s_input> checks;
        const auto metadata = parse_json(read_input(inputs.metadata, checks));
        const auto& functions = json_array(metadata.at("functions"));
        require(!functions.empty() && functions.size() == ir_hashes.size(), "discovery metadata inventory differs");
        if (metadata.contains("function_count"))
        {
            require(json_unsigned(metadata.at("function_count")) == functions.size(),
                "discovery function count differs");
        }
        t_pcs static_entries;
        if (metadata.contains("discovered_entries"))
        {
            for (const auto& pc : json_array(metadata.at("discovered_entries")))
            {
                static_entries.insert(patch_pc(pc));
            }
        }
        t_discovery_sources sources, evidence;
        if (!inputs.snapshot.empty())
        {
            sources = source_map(parse_json(read_input(inputs.snapshot, checks)).at("entry_sources"));
            t_pcs snapshot_entries;
            for (const auto& [pc, labels] : sources)
            {
                (void)labels;
                snapshot_entries.insert(pc);
            }
            require(snapshot_entries == static_entries, "discovery snapshot entry inventory differs");
        }
        for (const auto& path : inputs.logs)
        {
            merge(evidence, collect_discovery_evidence(read_input(path, checks)));
        }
        require(inputs.elf.empty() == inputs.ledger.empty(), "ledger and original ELF must be supplied together");
        if (!inputs.ledger.empty())
        {
            const auto elf = digest_regular_file(inputs.elf);
            checks.push_back({inputs.elf, elf.sha256});
            const auto ledger = parse_json(read_input(inputs.ledger, checks));
            require(ledger.at("elf_sha256") == elf.sha256, "runtime evidence belongs to a different ELF");
            merge(evidence, source_map(ledger.at("entries")));
        }

        t_pcs entries = static_entries;
        for (const auto& [pc, labels] : sources)
        {
            (void)labels;
            entries.insert(pc);
        }
        for (const auto& [pc, labels] : evidence)
        {
            (void)labels;
            entries.insert(pc);
        }
        std::map<std::string, std::size_t> module_index;
        for (std::size_t i = 0; i < module_rows.size(); ++i)
        {
            module_index.emplace(json_text(module_rows[i].at("module")), i);
        }
        std::map<std::uint32_t, std::size_t> module_entries;
        std::map<std::size_t, std::size_t> order;
        t_module_coverage dispatch;
        std::set<std::string> names;
        t_pcs function_entries;
        for (std::size_t position = 0; position < functions.size(); ++position)
        {
            const auto& fn = functions[position];
            const auto pc = patch_pc(fn.at("vaddr"));
            auto name = json_text(fn.at("ir_path"));
            const auto separator = name.find_last_of("/\\");
            if (separator != name.npos)
            {
                name.erase(0, separator + 1);
            }
            require(function_entries.insert(pc).second && names.insert(name).second &&
                ir_hashes.contains(name), "duplicate or missing metadata module");
            entries.insert(pc);
            const auto found = module_index.find(name);
            if (found == module_index.end())
            {
                continue;
            }
            const auto index = found->second;
            order.emplace(index, position);
            module_entries.emplace(pc, index);
            if (fn.contains("block_pcs"))
            {
                t_pcs blocks;
                for (const auto& block : json_array(fn.at("block_pcs")))
                {
                    require(blocks.insert(patch_pc(block)).second, "duplicate metadata dispatch PC");
                }
                for (const auto block : blocks)
                {
                    dispatch[block].push_back(index);
                }
            }
        }

        std::map<std::string, std::uint64_t> counts, shared_by_source;
        std::uint64_t confirmed{}, nonstatic{};
        t_json rows = t_json::object();
        for (const auto pc : entries)
        {
            auto labels = sources[pc];
            labels.insert(evidence[pc].begin(), evidence[pc].end());
            const auto found = module_entries.find(pc);
            std::optional<std::size_t> index;
            if (found != module_entries.end())
            {
                index = found->second;
            }
            if (static_entries.contains(pc) && sources[pc].empty())
            {
                labels.insert("static_unattributed");
            }
            if (!static_entries.contains(pc) && index && evidence[pc].empty())
            {
                labels.insert("nonstatic_inventory_unattributed");
            }
            if (labels.empty())
            {
                labels.insert("unattributed");
            }
            std::uint64_t other{}, earlier{}, other_dispatch{};
            if (const auto coverage = owners.find(pc); coverage != owners.end())
            {
                for (const auto owner : coverage->second)
                {
                    if (!index || owner != *index)
                    {
                        ++other;
                        if (index && order.contains(owner) && order.at(owner) < order.at(*index))
                        {
                            ++earlier;
                        }
                    }
                }
            }
            for (const auto owner : dispatch[pc])
            {
                other_dispatch += !index || owner != *index ? 1u : 0u;
            }
            t_json name = nullptr;
            if (index)
            {
                auto& row = module_rows[*index];
                name = row.at("module");
                row["entry_pc"] = hex_pc(pc);
                row["discovery_sources"] = labels;
                row["earlier_inventory_modules_covering_entry"] = earlier;
                if (row.at("shared_guest_pcs").get<std::uint64_t>() != 0)
                {
                    for (const auto& label : labels)
                    {
                        ++shared_by_source[label];
                    }
                }
            }
            for (const auto& label : labels)
            {
                ++counts[label];
            }
            confirmed += labels.contains("runtime_cache_miss") && other != 0 ? 1u : 0u;
            nonstatic += !static_entries.contains(pc) && earlier != 0 ? 1u : 0u;
            rows[hex_pc(pc)] = t_json{{"sources", labels}, {"module", name},
                {"other_native_modules_covering_pc", other}, {"earlier_inventory_modules_covering_pc", earlier},
                {"other_dispatch_owners", other_dispatch}};
        }
        t_json hashes = t_json::array();
        for (const auto& check : checks)
        {
            require(digest_regular_file(check.path).sha256 == check.sha256, "discovery evidence changed");
            const auto u8 = check.path.u8string();
            hashes.push_back(t_json{{"path", std::string(u8.begin(), u8.end())}, {"sha256", check.sha256}});
        }
        return t_json{{"static_entries", static_entries.size()}, {"static_source_snapshot_available", !inputs.snapshot.empty()},
            {"sources_count", counts}, {"overlapping_modules_by_source", shared_by_source},
            {"confirmed_runtime_misses_covered_by_other_modules", confirmed},
            {"nonstatic_entries_covered_by_earlier_inventory", nonstatic}, {"entries", rows},
            {"input_hashes", hashes}, {"logs_elf_authenticated", false},
            {"limitations", {"source categories are non-exclusive; missing historic logs cannot prove a runtime cache miss",
                "earlier inventory order is not necessarily historical compilation order after recovery",
                "dispatch ownership is distinct from native code coverage",
                "historical logs and static snapshot are caller-supplied evidence; only ledger ELF digest is checked"}}};
    }
}
