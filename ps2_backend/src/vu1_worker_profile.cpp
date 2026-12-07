#include "ps2_backend/vu1_worker_profile.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace ps2_backend
{
    namespace
    {
        using t_identity = std::pair<std::uint64_t, std::string>;
        const std::set<t_identity> p6_targets{
            {0x0730, "80e18246ed4922d9"}, {0x0620, "a915d89f3ba0632f"}};
        const std::set<t_identity> p8_extra_targets{
            {0x0130, "d24243d85623a7b6"}, {0x0420, "98852bb5a156b5ea"},
            {0x05a0, "bf5c11d796155398"}};

        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        struct s_program
        {
            t_identity identity;
            std::uint64_t pairs{}, attempts{}, ns{};
        };

        struct s_profile
        {
            std::string sha256;
            t_json checkpoints;
            std::map<std::uint64_t, s_program> programs;
        };

        s_profile read_profile(const std::filesystem::path& path)
        {
            const auto before = digest_regular_file(path);
            const auto bytes = read_elf_bytes(path);
            c_sha256 sha;
            sha.update(bytes);
            require(before.size == bytes.size() && before.sha256 == sha.finish(),
                "worker profile input changed");
            const auto data = parse_json(std::string_view(bytes.empty() ? "" :
                reinterpret_cast<const char*>(bytes.data()), bytes.size()));
            const auto& rows = json_array(data.at("program_deltas"));
            require(rows.size() <= 1000000, "too many worker profile rows");
            (void)json_array(data.at("checkpoints"));
            s_profile result{before.sha256, data.at("checkpoints"), {}};
            for (const auto& row : rows)
            {
                const auto slot = json_unsigned(row.at("library_index"));
                const auto pc = json_unsigned(row.at("pc"));
                const auto& code = json_text(row.at("code_fnv1a64"));
                // Keep code identity opaque for parity with historical
                // receipts; equality is not independent code verification.
                require(pc <= std::numeric_limits<std::uint32_t>::max() &&
                    !code.empty(), "invalid worker registration identity");
                const s_program program{{pc, code},
                    json_unsigned(row.at("profiled_pairs")),
                    json_unsigned(row.at("profiled_attempts")),
                    json_unsigned(row.at("compiled_exclusive_ns"))};
                require(result.programs.emplace(slot, program).second,
                    "duplicate worker registration index");
            }
            return result;
        }

        t_json ns_per_pair(const s_program& program)
        {
            return program.pairs == 0 ? t_json(nullptr) :
                t_json(static_cast<double>(program.ns) / static_cast<double>(program.pairs));
        }
    }

    t_json compare_vu1_worker_profiles(const std::filesystem::path& control,
        const std::filesystem::path& expanded, bool packed_p8)
    {
        const auto before = read_profile(control);
        const auto after = read_profile(expanded);
        require(before.programs.size() == after.programs.size(),
            "worker profile registration indices differ");
        std::set<t_identity> seen_targets;
        auto rows = t_json::array();
        for (const auto& [slot, x] : before.programs)
        {
            const auto found = after.programs.find(slot);
            require(found != after.programs.end(), "worker profile registration indices differ");
            const auto& y = found->second;
            require(x.identity == y.identity, "worker profile registration identity changed");
            const bool extra = packed_p8 && p8_extra_targets.contains(x.identity);
            if (packed_p8 && (extra || p6_targets.contains(x.identity)))
            {
                require(x.pairs > 0 && y.pairs > 0 && x.ns > 0 && y.ns > 0 &&
                    seen_targets.insert(x.identity).second, "ambiguous or unmeasured hot packed identity");
            }
            const auto rate_x = ns_per_pair(x);
            const auto rate_y = ns_per_pair(y);
            const auto percent = !rate_x.is_null() && x.ns != 0 && !rate_y.is_null() ?
                t_json((rate_y.get<double>() / rate_x.get<double>() - 1.0) * 100.0) : t_json(nullptr);
            rows.push_back(t_json{{"library_index", slot}, {"pc", x.identity.first},
                {"code_fnv1a64", x.identity.second}, {"additional_transform", extra},
                {"control_pairs", x.pairs}, {"expanded_pairs", y.pairs},
                {"control_attempts", x.attempts}, {"expanded_attempts", y.attempts},
                {"control_ns", x.ns}, {"expanded_ns", y.ns},
                {"control_ns_per_pair", rate_x}, {"expanded_ns_per_pair", rate_y},
                {"ns_per_pair_change_percent", percent}});
        }
        require(!packed_p8 || seen_targets.size() == p6_targets.size() + p8_extra_targets.size(),
            "missing hot packed identity");
        require(digest_regular_file(control).sha256 == before.sha256 &&
            digest_regular_file(expanded).sha256 == after.sha256, "worker profile input changed");
        return t_json{{"schema", "ps2-vu1-worker-comparison-v1"},
            {"runtime_launch_allowed", false}, {"matched_execution_proven", false},
            {"mode", packed_p8 ? "packed-p8" : "slots"},
            {"control_sha256", before.sha256}, {"expanded_sha256", after.sha256},
            {"control_checkpoints", before.checkpoints}, {"expanded_checkpoints", after.checkpoints},
            {"checkpoints_match", before.checkpoints == after.checkpoints},
            {"programs", rows}};
    }
}
