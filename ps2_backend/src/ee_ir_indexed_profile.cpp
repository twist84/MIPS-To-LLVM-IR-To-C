#include "ps2_backend/ee_ir_indexed_profile.h"
#include "ps2_backend/ee_ir_profile_receipt.h"
#include "backend_detail.h"
#include "backend_digest_detail.h"

#include <llvm/Config/llvm-config.h>
#include <llvm/ProfileData/InstrProf.h>
#include <llvm/ProfileData/InstrProfReader.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/MemoryBuffer.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace ps2_backend
{
    namespace
    {
        using backend_detail::require;

        struct s_expected_record
        {
            std::uint64_t cfg_hash{};
            std::uint64_t counter_count{};
            t_json value_site_counts;
            bool present{};
            bool exercised{};
        };

        using t_expected_records = std::map<std::string, s_expected_record>;

        t_expected_records expected_records(const t_json& modules)
        {
            t_expected_records result;
            for (const auto& module : modules)
            {
                for (const auto& function : module.at("functions"))
                {
                    const auto inserted = result.emplace(json_text(function.at("name")),
                        s_expected_record{json_unsigned(function.at("cfg_hash")),
                            json_unsigned(function.at("counter_count")), function.at("value_site_counts"), false, false});
                    require(inserted.second, "duplicate expected EE IR profile record");
                }
            }
            return result;
        }
    }

    t_json inspect_ee_ir_indexed_profile(const t_json& receipt, std::string_view bytes)
    {
        const auto identity_sha256 = ee_ir_profile_identity(receipt);
        const auto& identity = receipt.at("identity");
        require(json_text(identity.at("llvm_version")) == LLVM_VERSION_STRING,
            "profile reader LLVM version differs from receipt");
        constexpr std::size_t k_max_profile_bytes = 1024u * 1024u * 1024u;
        require(!bytes.empty() && bytes.size() <= k_max_profile_bytes, "invalid indexed EE IR profile size");
        require(backend_detail::sha256_text(bytes) == json_text(receipt.at("indexed_profile_sha256")),
            "indexed EE IR profile digest differs");

        auto opened = llvm::IndexedInstrProfReader::create(
            llvm::MemoryBuffer::getMemBufferCopy(llvm::StringRef(bytes.data(), bytes.size())));
        if (!opened)
        {
            throw std::runtime_error(llvm::toString(opened.takeError()));
        }
        auto& reader = **opened;
        const bool orc = json_text(identity.at("kind")) == "orc-ir";
        require(reader.getVersion() == llvm::IndexedInstrProf::Version &&
            reader.isIRLevelProfile() && !reader.hasCSIRLevelProfile() &&
            !reader.hasSingleByteCoverage() && !reader.functionEntryOnly() &&
            !reader.hasMemoryProfile() && !reader.hasTemporalProfile() &&
            !reader.instrLoopEntriesEnabled(), "unsupported indexed EE IR profile kind or version");
        if (orc)
        {
            require(reader.getProfileKind() == llvm::InstrProfKind::IRInstrumentation,
                "unexpected ORC counter profile flags");
        }

        const auto& modules = identity.at("modules");
        auto expected = expected_records(modules);
        std::map<std::string, t_json> observed;
        std::uint64_t total_counters = 0;
        for (const auto& record : reader)
        {
            const auto name = record.Name.str();
            auto match = expected.find(name);
            require(match != expected.end(), "unexpected indexed EE IR profile record");
            auto& entry = match->second;
            require(!entry.present, "duplicate or conflicting indexed EE IR profile record");
            require(record.Hash == entry.cfg_hash, "indexed EE IR profile CFG hash differs");
            require(record.Counts.size() == entry.counter_count,
                "indexed EE IR profile counter layout differs");
            require(record.BitmapBytes.empty(), "unsupported EE IR profile bitmap data");
            if (orc)
            {
                require(record.getNumValueKinds() == 0, "unexpected ORC value profile data");
            }
            entry.present = true;
            entry.exercised = std::ranges::any_of(record.Counts, [](std::uint64_t count)
            {
                return count != 0;
            });
            total_counters += entry.counter_count;
            t_json value_sites = t_json::array();
            for (std::uint32_t kind = llvm::IPVK_First; kind <= llvm::IPVK_Last; ++kind)
            {
                value_sites.push_back(record.getNumValueSites(kind));
            }
            require(value_sites == entry.value_site_counts, "indexed EE IR profile value-site layout differs");
            // Do not reconstruct AOT profiles from this report: original
            // indexed bytes retain their value data for the LLVM merger.
            observed.emplace(name, t_json{{"name", name}, {"cfg_hash", record.Hash},
                {"counts", record.Counts}, {"value_site_counts", value_sites},
                {"exercised", entry.exercised}});
        }
        if (auto error = reader.getError())
        {
            throw std::runtime_error(llvm::toString(std::move(error)));
        }

        t_json missing = t_json::array();
        t_json unexercised = t_json::array();
        t_json records = t_json::array();
        for (const auto& [name, entry] : expected)
        {
            if (!entry.present)
            {
                missing.push_back(name);
            }
            else
            {
                records.push_back(observed.at(name));
                if (!entry.exercised)
                {
                    unexercised.push_back(name);
                }
            }
        }

        t_json module_coverage = t_json::array();
        bool all_modules_exercised = true;
        for (const auto& module : modules)
        {
            std::size_t present = 0;
            std::size_t exercised = 0;
            const auto& functions = module.at("functions");
            for (const auto& function : functions)
            {
                const auto& entry = expected.at(json_text(function.at("name")));
                present += entry.present ? 1u : 0u;
                exercised += entry.exercised ? 1u : 0u;
            }
            all_modules_exercised = all_modules_exercised && exercised != 0;
            module_coverage.push_back({{"symbol", module.at("symbol")}, {"expected", functions.size()},
                {"present", present}, {"exercised", exercised}});
        }

        // Cold AOT functions can legitimately have zero counts. An admitted
        // ORC module must have been exercised by the stopped training replay.
        const bool coverage_eligible = missing.empty() && (!orc || all_modules_exercised);
        return {{"schema", "ps2-ee-ir-indexed-coverage-v1"}, {"identity_sha256", identity_sha256},
            {"indexed_profile_sha256", receipt.at("indexed_profile_sha256")},
            {"indexed_version", reader.getVersion()},
            {"profile_kind", static_cast<unsigned>(reader.getProfileKind())},
            {"counter_count", total_counters}, {"records", records}, {"missing_records", missing},
            {"unexercised_records", unexercised}, {"modules", module_coverage},
            {"coverage_eligible", coverage_eligible}, {"runtime_launch_allowed", false}};
    }
}
