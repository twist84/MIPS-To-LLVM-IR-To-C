#include "native_activation_detail.h"
#include "native_patch_compilation.h"
#include "ps2_backend/catalogue.h"
#include "ps2_backend/inventory.h"

#include <algorithm>
#include <fstream>
#include <set>
#include <utility>

namespace ps2_backend::native_patch_detail
{
    using native_activation_detail::require;

    std::vector<s_live_owner> read_live_owners(const std::filesystem::path& stage, const t_json& admission)
    {
        const auto inventory = stage / "inventory.txt";
        require(digest_regular_file(inventory).sha256 == json_text(admission.at("inventory_sha256")),
            "live group inventory differs");
        std::ifstream input(inventory, std::ios::binary);
        std::string magic, trailing;
        unsigned count{};
        require(static_cast<bool>(input >> magic >> count) && count > 0 && count <= 128u &&
            (magic == "EE_PATCH_JIT_V1" || magic == "EE_PATCH_JIT_V2" || magic == "EE_PATCH_JIT_V3"),
            "live groups require a V1, V2 or V3 inventory; restart required");
        std::vector<s_live_owner> owners;
        const auto& plans = json_object(admission.at("plans"));
        std::size_t consumed{};
        std::uint32_t previous{};
        const auto read_plan = [&](const std::string& name, std::uint32_t entry, bool paired)
        {
            const auto folder = stage / name;
            const auto& receipt = plans.at(name);
            const auto plan = folder / "plan.txt";
            require(receipt.at("entry") == entry && receipt.at("sha256") == digest_regular_file(plan).sha256,
                "live group plan identity differs");
            std::ifstream stream(plan, std::ios::binary);
            std::string header, symbol, extra;
            std::uint32_t root{}, words{}, blocks{};
            require(static_cast<bool>(stream >> header >> root >> words >> blocks >> symbol) &&
                header == "EE_JIT_V1" && root == entry && symbol == "ee_fn_" + hex_word(entry) &&
                words > 0 && words <= 65536u && blocks > 0 && blocks <= words,
                "invalid live group owner plan");
            s_live_owner owner;
            owner.entry = entry;
            owner.paired = paired;
            for (std::uint32_t i = 0; i < words; ++i)
            {
                std::uint32_t pc{}, word{};
                require(static_cast<bool>(stream >> pc >> word) && (pc & 3u) == 0 &&
                    owner.words.insert(pc).second, "invalid live group instruction");
            }
            for (std::uint32_t i = 0; i < blocks; ++i)
            {
                std::uint32_t pc{};
                require(static_cast<bool>(stream >> pc) && owner.words.contains(pc) &&
                    owner.blocks.insert(pc).second, "invalid live group block");
            }
            require(owner.blocks.contains(entry) && !(stream >> extra) && !stream.bad(),
                "incomplete live group owner plan");
            ++consumed;
            return owner;
        };
        for (unsigned i = 0; i < count; ++i)
        {
            std::uint32_t entry{}, original{}, added_count{}, paired_flag{};
            require(static_cast<bool>(input >> entry) && entry > previous && (entry & 3u) == 0,
                "invalid live group inventory entry");
            previous = entry;
            original = entry;
            std::set<std::uint32_t> added;
            if (magic != "EE_PATCH_JIT_V1")
            {
                require(static_cast<bool>(input >> original >> added_count) && added_count <= 128u,
                    "invalid expanded group inventory");
                for (std::uint32_t j = 0; j < added_count; ++j)
                {
                    std::uint32_t pc{};
                    require(static_cast<bool>(input >> pc) && (pc & 3u) == 0 && added.insert(pc).second,
                        "invalid live group added block");
                }
            }
            if (magic == "EE_PATCH_JIT_V3")
            {
                require(static_cast<bool>(input >> paired_flag) && paired_flag <= 1u,
                    "invalid live group paired flag");
            }
            auto owner = read_plan("owner-" + hex_word(entry), entry, paired_flag != 0);
            owner.original_owner = original;
            owner.added = std::move(added);
            require(std::includes(owner.blocks.begin(), owner.blocks.end(), owner.added.begin(),
                owner.added.end()), "live group added block differs");
            if (owner.paired)
            {
                const auto other = read_plan("original-" + hex_word(entry), entry, true);
                require(original == 0 && owner.blocks == other.blocks && owner.words == other.words &&
                    owner.added == owner.blocks, "live group paired ownership differs");
            }
            owners.push_back(std::move(owner));
        }
        require(!(input >> trailing) && !input.bad() && consumed == plans.size() &&
            digest_regular_file(inventory).sha256 == json_text(admission.at("inventory_sha256")),
            "live group inventory changed");
        return owners;
    }

    t_json prepare_live_group_plan(const std::filesystem::path& elf, const s_code_patch& code,
        const s_data_patch_selection& selection, const std::optional<s_data_patch_selection>& ram,
        const std::filesystem::path& stage, const t_json& admission)
    {
        require(code.file_data.empty() && !code.structure, "file-backed or structural patch requires restart");
        const auto catalogue = inspect_catalogue(elf, selection.directory);
        require(catalogue && catalogue->patch.sha256 == selection.sha256, "live group catalogue differs");
        const auto data = read_elf_bytes(elf);
        require(hash_bytes(data) == json_text(code.receipt.at("elf_sha256")), "live group original ELF differs");
        std::map<std::string, std::set<std::uint32_t>> per_group;
        std::map<std::uint32_t, std::set<std::string>> word_groups;
        std::map<std::string, std::string> reasons;
        std::vector<std::string> names;
        for (const auto& value : json_array(code.receipt.at("groups")))
        {
            const auto name = json_text(value);
            names.push_back(name);
            const std::vector<std::string> one{name};
            const auto spans = normalize_executable_writes(data, select_groups(catalogue->patch, one));
            bool boot = false, reversible = true;
            auto& addresses = per_group[name];
            for (const auto& span : spans)
            {
                const auto pc = span.write.address;
                const auto& row = code.rows.at(pc);
                word_groups[pc].insert(name);
                if (code.changed.contains(pc))
                {
                    addresses.insert(pc);
                }
                boot = boot || span.write.timing == 0;
                const auto projected = span.write.value;
                if (row.original != projected)
                {
                    const auto opcode = row.original >> 26;
                    reversible = reversible && (row.original >> 16) == (projected >> 16) &&
                        (opcode == 9u || opcode == 13u || opcode == 15u);
                }
            }
            if (addresses.empty())
            {
                reasons[name] = "No reversible changed instruction";
            }
            if (boot || !reversible)
            {
                reasons[name] = boot ? "Boot patch requires restart" : "Non-reversible executable change";
            }
        }
        for (const auto& [pc, groups] : word_groups)
        {
            (void)pc;
            if (groups.size() > 1)
            {
                for (const auto& name : groups)
                {
                    reasons[name] = "Shared executable word";
                }
            }
        }
        std::set<std::uint32_t> covered;
        for (const auto& owner : read_live_owners(stage, admission))
        {
            std::set<std::string> groups;
            for (const auto pc : owner.words)
            {
                if (code.changed.contains(pc))
                {
                    covered.insert(pc);
                    require(word_groups.contains(pc), "live group misses changed word");
                    const auto& members = word_groups.at(pc);
                    groups.insert(members.begin(), members.end());
                }
            }
            if (groups.size() > 1)
            {
                for (const auto& name : groups)
                {
                    reasons[name] = "Shared compiled owner";
                }
            }
            if (!owner.paired && (owner.original_owner != owner.entry || !owner.added.empty()))
            {
                for (const auto& name : groups)
                {
                    reasons[name] = "Unpaired or changed dispatch ownership";
                }
            }
        }
        require(covered == code.changed, "live groups do not cover changed instructions");
        std::map<std::uint32_t, std::uint32_t> code_bits, ram_bits;
        std::uint32_t allowed{};
        unsigned bit_index{};
        t_json groups = t_json::array();
        const auto append = [&](const std::string& name, const std::set<std::uint32_t>& addresses, bool is_ram)
        {
            if (addresses.empty())
            {
                reasons.try_emplace(name, "No eligible writes");
            }
            if (bit_index >= 32u)
            {
                reasons.try_emplace(name, "Live group limit reached");
            }
            std::uint32_t bit{};
            if (!reasons.contains(name))
            {
                bit = 1u << bit_index++;
                allowed |= bit;
                auto& mapping = is_ram ? ram_bits : code_bits;
                for (const auto pc : addresses)
                {
                    require(mapping.emplace(pc, bit).second, "live group addresses overlap");
                }
            }
            groups.push_back(t_json{{"name", name}, {"kind", is_ram ? "ram" : "executable"}, {"bit", bit},
                {"reason", reasons.contains(name) ? reasons.at(name) :
                    is_ram ? "Live pause/resume writes" : "Live toggle"}});
        };
        for (const auto& name : names)
        {
            append(name, per_group.at(name), false);
        }
        if (ram)
        {
            require(ram->sha256 == selection.sha256, "live RAM catalogue differs");
            const auto preview = preview_selection(*catalogue, ram->groups);
            for (const auto& name : preview.groups)
            {
                const std::vector<std::string> one{name};
                const auto writes = select_groups(catalogue->patch, one);
                std::set<std::uint32_t> addresses;
                for (const auto& write : writes)
                {
                    addresses.insert(write.address);
                }
                append(name, addresses, true);
            }
        }
        std::string plan = "EE_PATCH_GROUPS_V1\n" + std::to_string(allowed) + "\n";
        for (const auto* mapping : {&code_bits, &ram_bits})
        {
            require(mapping->size() <= 4096u, "live group plan exceeds runner budget");
            plan += std::to_string(mapping->size()) + "\n";
            for (const auto& [pc, bit] : *mapping)
            {
                plan += std::to_string(pc) + " " + std::to_string(bit) + "\n";
            }
        }
        const t_json status{{"schema", "ee-patch-groups-v1"}, {"allowed", allowed}, {"groups", groups}};
        require(digest_regular_file(catalogue->path).sha256 == selection.sha256,
            "live group patch source changed");
        return t_json{{"plan", plan}, {"status", status}};
    }

    std::string live_field(std::string_view value)
    {
        constexpr char digits[] = "0123456789abcdef";
        std::string result;
        for (const unsigned char ch : value)
        {
            result.push_back(digits[ch >> 4]);
            result.push_back(digits[ch & 15u]);
        }
        return result;
    }
}
