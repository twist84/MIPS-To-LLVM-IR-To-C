#include "ps2_backend/data_patch.h"
#include "ps2_backend/catalogue.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <set>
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

        std::uint32_t pc_value(const t_json& value)
        {
            std::uint64_t result{};
            if (value.is_string())
            {
                auto text = std::string_view(json_text(value));
                int base = 10;
                if (text.starts_with("0x") || text.starts_with("0X"))
                {
                    text.remove_prefix(2);
                    base = 16;
                }
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result, base);
                require(!text.empty() && parsed.ec == std::errc{} &&
                    parsed.ptr == text.data() + text.size(), "invalid instruction owner PC");
            }
            else
            {
                result = json_unsigned(value);
            }
            require(result <= 0xfffffffcu && (result & 3u) == 0, "invalid aligned instruction owner PC");
            return static_cast<std::uint32_t>(result);
        }

        std::string hex_word(std::uint32_t value)
        {
            constexpr char digits[] = "0123456789abcdef";
            std::string result;
            for (int shift = 28; shift >= 0; shift -= 4)
            {
                result.push_back(digits[(value >> shift) & 15u]);
            }
            return result;
        }

        std::string hash_text(std::string_view text)
        {
            c_sha256 hash;
            hash.update(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
            return hash.finish();
        }
    }

    void validate_data_patch_writes(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, std::span<const s_patch_write> writes)
    {
        require(!writes.empty() && writes.size() <= 4096, "invalid RAM patch count");
        const auto meta = read_manifest(metadata);
        const auto data = read_elf_bytes(elf);
        const auto mapping = load_segments(data);
        std::set<std::uint32_t> wanted;
        for (const auto& write : writes)
        {
            require(write.timing == 1 && classify_write(data, mapping, write) == "ram",
                "RAM patch must be timing-1 BSS or unmapped RAM");
            const auto first = write.address & ~3u;
            const auto last = (write.address + write.width - 1u) & ~3u;
            for (auto pc = first; pc <= last; pc += 4)
            {
                wanted.insert(pc);
            }
        }
        for (const auto& fn : json_array(meta.at("functions")))
        {
            const auto& pcs = json_array(fn.at("owned_instruction_pcs"));
            require(json_unsigned(fn.at("insn_count")) == pcs.size(), "incomplete instruction ownership");
            std::set<std::uint32_t> unique;
            for (const auto& item : pcs)
            {
                const auto pc = pc_value(item);
                require(unique.insert(pc).second, "duplicate instruction ownership");
                require(!wanted.contains(pc), "RAM patch overlaps an owned instruction");
            }
        }
    }

    std::vector<s_patch_write> select_ram_patch_writes(const std::filesystem::path& elf,
        const s_catalogue& catalogue, const s_data_patch_selection& selection)
    {
        require(catalogue.patch.sha256 == selection.sha256, "RAM patch catalogue differs");
        const auto preview = preview_selection(catalogue, selection.groups);
        if (!selection.partition_mixed)
        {
            return select_groups(catalogue.patch, preview.groups);
        }
        std::vector<std::string> mixed, ram;
        for (std::size_t i = 0; i < catalogue.patch.groups.size(); ++i)
        {
            const auto& group = catalogue.patch.groups[i];
            if (std::find(preview.groups.begin(), preview.groups.end(), group.name) == preview.groups.end())
            {
                continue;
            }
            const auto& kind = catalogue.kinds.at(i);
            require(kind == "mixed" || kind == "ram", "invalid mixed RAM arm");
            (kind == "mixed" ? mixed : ram).push_back(group.name);
        }
        const auto data = read_elf_bytes(elf);
        require(!mixed.empty() && digest_regular_file(elf).sha256 == catalogue.identity.sha256,
            "mixed RAM selection identity differs");
        const auto partition = partition_mixed_selection(data, catalogue.patch, mixed, ram);
        require(partition.mixed == mixed && !partition.ram.empty(), "mixed RAM partition differs");
        return partition.ram;
    }

    t_json prepare_data_patch(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const s_data_patch_selection& selection)
    {
        require(!selection.groups.empty() && valid_sha256(selection.sha256),
            "explicit authenticated RAM patch selection required");
        const auto catalogue = inspect_catalogue(elf, selection.directory);
        require(catalogue.has_value() && catalogue->patch.sha256 == selection.sha256 &&
            digest_regular_file(catalogue->path).sha256 == selection.sha256,
            "CRC-matched patch source differs");
        const auto preview = preview_selection(*catalogue, selection.groups);
        const auto writes = select_ram_patch_writes(elf, *catalogue, selection);
        require(!writes.empty() && writes.size() <= 4096, "invalid RAM patch count");
        const auto meta_hash = digest_regular_file(metadata).sha256;
        validate_data_patch_writes(elf, metadata, writes);
        std::string plan = "ps2-data-vsync-v1\n" + std::to_string(writes.size()) + "\n";
        for (const auto& write : writes)
        {
            plan += hex_word(write.address) + " " + std::to_string(write.width) + " " +
                hex_word(write.value) + "\n";
        }
        require(digest_regular_file(elf).sha256 == catalogue->identity.sha256 &&
            digest_regular_file(metadata).sha256 == meta_hash &&
            digest_regular_file(catalogue->path).sha256 == selection.sha256 &&
            discover_pnach(selection.directory, catalogue->identity.crc) == catalogue->path,
            "RAM patch inputs changed");
        t_json receipt{{"schema", "ps2-native-data-patch-v1"}, {"elf_sha256", catalogue->identity.sha256},
            {"metadata_sha256", meta_hash}, {"patch_sha256", selection.sha256},
            {"groups", preview.groups}, {"writes", writes.size()}, {"plan", plan},
            {"plan_sha256", hash_text(plan)}};
        if (selection.partition_mixed)
        {
            receipt["partition_mixed"] = true;
        }
        return receipt;
    }
}
