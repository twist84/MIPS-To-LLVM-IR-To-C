#include "ps2_backend/ee_ir_profile_receipt.h"
#include "backend_detail.h"
#include "backend_digest_detail.h"

#include <algorithm>
#include <initializer_list>
#include <set>
#include <string_view>

namespace ps2_backend
{
    namespace
    {
        using backend_detail::require;

        void keys(const t_json& value, std::initializer_list<const char*> names)
        {
            require(json_object(value).size() == names.size(), "unexpected EE IR profile receipt fields");
            for (const auto* name : names)
            {
                require(value.contains(name), "missing EE IR profile receipt field");
            }
        }

        const std::string& bounded_text(const t_json& value, std::size_t maximum, bool allow_empty = false)
        {
            const auto& text = json_text(value);
            require((allow_empty || !text.empty()) && text.size() <= maximum &&
                text.find('\0') == text.npos, "invalid EE IR profile identity text");
            return text;
        }

        const std::string& digest(const t_json& value)
        {
            const auto& text = bounded_text(value, 64);
            require(text.size() == 64 && std::ranges::all_of(text, [](char ch)
            {
                return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
            }), "invalid EE IR profile SHA-256");
            return text;
        }

        bool llvm_version(std::string_view text)
        {
            if (!text.starts_with("22."))
            {
                return false;
            }
            text.remove_prefix(3);
            const auto dot = text.find('.');
            const auto digits = [](std::string_view part)
            {
                return !part.empty() && std::ranges::all_of(part, [](char ch)
                {
                    return ch >= '0' && ch <= '9';
                });
            };
            return dot != text.npos && digits(text.substr(0, dot)) && digits(text.substr(dot + 1));
        }

        void validate_identity(const t_json& identity, bool& orc)
        {
            keys(identity, {"kind", "llvm_version", "sdk_sha256", "target_triple", "target_cpu",
                "target_features", "instrumentation_policy", "pipeline_sha256", "input_inventory_sha256",
                "elf_sha256", "generation_sha256", "training_library_sha256", "training_bridge_sha256",
                "training_runner_sha256", "modules"});
            const auto& kind = json_text(identity.at("kind"));
            require(kind == "aot-ir" || kind == "orc-ir", "expected guest IR instrumentation profile");
            orc = kind == "orc-ir";
            require(llvm_version(bounded_text(identity.at("llvm_version"), 32)), "expected exact LLVM 22 version");
            bounded_text(identity.at("target_triple"), 256);
            bounded_text(identity.at("target_cpu"), 256, true);
            bounded_text(identity.at("target_features"), 16384, true);
            require(json_text(identity.at("instrumentation_policy")) ==
                (orc ? "orc-ir-atomic-edge-v1" : "clang-ir-atomic-v1"),
                "EE IR instrumentation policy differs");
            for (const auto* name : {"sdk_sha256", "pipeline_sha256", "input_inventory_sha256",
                "elf_sha256", "generation_sha256", "training_library_sha256", "training_bridge_sha256",
                "training_runner_sha256"})
            {
                digest(identity.at(name));
            }

            const auto& modules = json_array(identity.at("modules"));
            require(!modules.empty() && modules.size() <= (orc ? 4096u : 100000u),
                "invalid EE IR profile module count");
            const std::uint64_t budget = orc ? 4u * 1024u * 1024u : 64u * 1024u * 1024u;
            std::uint64_t total = 0;
            std::set<std::string> names;
            std::string_view previous_module;
            for (const auto& module : modules)
            {
                keys(module, {"symbol", "ir_sha256", "instrumented_ir_sha256", "functions"});
                const auto& symbol = bounded_text(module.at("symbol"), 4096);
                require(previous_module.empty() || previous_module < symbol,
                    "unordered or duplicate EE IR profile module");
                previous_module = symbol;
                digest(module.at("ir_sha256"));
                if (orc)
                {
                    require(module.at("instrumented_ir_sha256").is_null(), "ORC layout must derive from canonical IR");
                }
                else
                {
                    digest(module.at("instrumented_ir_sha256"));
                }
                const auto& functions = json_array(module.at("functions"));
                require(!functions.empty() && functions.size() <= 100000u, "invalid EE IR profile function count");
                std::string_view previous_name;
                for (const auto& function : functions)
                {
                    keys(function, {"name", "cfg_hash", "counter_count", "value_site_counts"});
                    const auto& name = bounded_text(function.at("name"), 4096);
                    require((previous_name.empty() || previous_name < name) && names.insert(name).second,
                        "unordered, duplicate or conflicting EE IR profile function");
                    previous_name = name;
                    json_unsigned(function.at("cfg_hash"));
                    const auto count = json_unsigned(function.at("counter_count"));
                    require(count > 0 && count <= budget - total, "EE IR profile counter budget exceeded");
                    total += count;
                    const auto& sites = json_array(function.at("value_site_counts"));
                    require(sites.size() == 3u, "invalid EE IR value-site layout");
                    for (const auto& site : sites)
                    {
                        const auto size = json_unsigned(site);
                        require(size <= 65535u && (!orc || size == 0u), "unsupported EE IR value-site layout");
                    }
                }
            }
        }
    }

    std::string ee_ir_profile_identity(const t_json& receipt)
    {
        keys(receipt, {"schema", "identity", "reference_session_sha256", "training_session_sha256",
            "raw_profile_sha256s", "indexed_profile_sha256"});
        require(json_text(receipt.at("schema")) == "ps2-ee-ir-profile-v1", "unknown EE IR profile schema");
        bool orc = false;
        const auto& identity = receipt.at("identity");
        validate_identity(identity, orc);
        digest(receipt.at("reference_session_sha256"));
        digest(receipt.at("training_session_sha256"));
        digest(receipt.at("indexed_profile_sha256"));
        const auto& raw = json_array(receipt.at("raw_profile_sha256s"));
        require(orc ? raw.empty() : (!raw.empty() && raw.size() <= 4096u),
            "unexpected raw EE IR profile inventory");
        std::set<std::string> raw_digests;
        for (const auto& item : raw)
        {
            require(raw_digests.insert(digest(item)).second, "duplicate raw EE IR profile digest");
        }

        // Training session and generated profile bytes vary between valid
        // repetitions. The reference workload and complete compiler/module
        // identity must match; compare these without discarding any fields.
        return backend_detail::sha256_text(canonical_json(t_json{
            {"identity", identity}, {"reference_session_sha256", receipt.at("reference_session_sha256")}}));
    }

    void require_compatible_ee_ir_profiles(const t_json& first, const t_json& second)
    {
        require(ee_ir_profile_identity(first) == ee_ir_profile_identity(second),
            "incompatible EE IR profile identities");
        require(first.at("training_session_sha256") != second.at("training_session_sha256"),
            "duplicate EE IR profile training session");
    }
}
