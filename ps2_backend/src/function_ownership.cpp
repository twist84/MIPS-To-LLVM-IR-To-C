#include "ps2_backend/function_ownership.h"
#include "ps2_backend/inventory.h"

#include <charconv>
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

        t_json summarize(const t_pc_owners& owners)
        {
            std::uint64_t references{}, shared{};
            for (const auto& [pc, entries] : owners)
            {
                (void)pc;
                references += entries.size();
                shared += entries.size() > 1 ? 1u : 0u;
            }
            return t_json{{"unique_pcs", owners.size()}, {"owner_references", references},
                {"multi_owner_pcs", shared}};
        }

        t_json lookup(const t_pc_owners& owners, std::uint32_t pc)
        {
            const auto found = owners.find(pc);
            return found == owners.end() ? t_json::array() : t_json(found->second);
        }
    }

    std::uint32_t patch_pc(const t_json& item)
    {
        std::uint64_t value{};
        if (item.is_string())
        {
            auto text = std::string_view(json_text(item));
            int base = 10;
            if (text.starts_with("0x") || text.starts_with("0X"))
            {
                text.remove_prefix(2);
                base = 16;
            }
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, base);
            require(!text.empty() && parsed.ec == std::errc{} &&
                parsed.ptr == text.data() + text.size(), "invalid patch owner PC");
        }
        else
        {
            value = json_unsigned(item);
        }
        require(value <= 0xfffffffcu && (value & 3u) == 0, "invalid patch owner PC");
        return static_cast<std::uint32_t>(value);
    }

    s_patch_inventory patch_inventory(const t_json& metadata)
    {
        s_patch_inventory result;
        std::set<std::uint32_t> entries;
        const auto& functions = json_array(metadata.at("functions"));
        require(json_unsigned(metadata.at("function_count")) == functions.size(),
            "incomplete original patch inventory");
        for (const auto& fn : functions)
        {
            const auto entry = patch_pc(fn.at("vaddr"));
            require(entry != 0u && entries.insert(entry).second, "duplicate original entry");
            std::set<std::uint32_t> words, blocks;
            for (const auto& value : json_array(fn.at("owned_instruction_pcs")))
            {
                require(words.insert(patch_pc(value)).second, "duplicate original instruction");
            }
            for (const auto& value : json_array(fn.at("block_pcs")))
            {
                const auto pc = patch_pc(value);
                require(words.contains(pc) && blocks.insert(pc).second, "invalid original block");
                result.blocks[pc].insert(entry);
            }
            require(blocks.contains(entry) && words.size() == json_unsigned(fn.at("insn_count")),
                "incomplete original owner");
            for (const auto pc : words)
            {
                result.words[pc].insert(entry);
            }
        }
        return result;
    }

    t_json inspect_function_ownership(const std::filesystem::path& metadata,
        std::span<const std::uint32_t> queries)
    {
        const auto before = digest_regular_file(metadata);
        const auto meta = read_manifest(metadata);
        const auto inventory = patch_inventory(meta);
        t_json rows = t_json::array();
        for (const auto pc : queries)
        {
            rows.push_back(t_json{{"pc", pc}, {"instruction_owners", lookup(inventory.words, pc)},
                {"block_owners", lookup(inventory.blocks, pc)}});
        }
        require(digest_regular_file(metadata).sha256 == before.sha256,
            "function metadata changed during inspection");
        return t_json{{"schema", "ps2-function-ownership-v1"}, {"metadata_sha256", before.sha256},
            {"function_count", meta.at("function_count")}, {"instructions", summarize(inventory.words)},
            {"blocks", summarize(inventory.blocks)}, {"queries", rows}, {"runtime_launch_allowed", false}};
    }
}
