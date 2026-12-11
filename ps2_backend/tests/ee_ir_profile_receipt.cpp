#include "ps2_backend/ee_ir_profile_receipt.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
    using ps2_backend::t_json;

    void require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    template<typename t_callback>
    void refused(t_callback callback)
    {
        bool rejected = false;
        try
        {
            callback();
        }
        catch (const std::exception&)
        {
            rejected = true;
        }
        require(rejected, "invalid EE IR profile receipt accepted");
    }

    t_json receipt()
    {
        const std::string hash(64, 'a');
        return {
            {"schema", "ps2-ee-ir-profile-v1"},
            {"identity", {
                {"kind", "aot-ir"}, {"llvm_version", "22.1.8"}, {"sdk_sha256", hash},
                {"target_triple", "x86_64-pc-windows-msvc"}, {"target_cpu", "generic"},
                {"target_features", ""}, {"instrumentation_policy", "clang-ir-atomic-v1"},
                {"pipeline_sha256", hash}, {"input_inventory_sha256", hash}, {"elf_sha256", hash},
                {"generation_sha256", hash}, {"training_library_sha256", hash},
                {"training_bridge_sha256", hash}, {"training_runner_sha256", hash},
                {"modules", t_json::array({
                    {{"symbol", "ee_fn_00000004"}, {"ir_sha256", hash}, {"instrumented_ir_sha256", hash}, {"functions", t_json::array({
                        {{"name", "ee_fn_00000004"}, {"cfg_hash", 7u}, {"counter_count", 2u}, {"value_site_counts", t_json::array({0u, 0u, 0u})}}})}},
                    {{"symbol", "ee_fn_00000008"}, {"ir_sha256", hash}, {"instrumented_ir_sha256", hash}, {"functions", t_json::array({
                        {{"name", "ee_fn_00000008"}, {"cfg_hash", 8u}, {"counter_count", 3u}, {"value_site_counts", t_json::array({0u, 0u, 0u})}}})}}
                })}
            }},
            {"reference_session_sha256", hash}, {"training_session_sha256", std::string(64, 'b')},
            {"raw_profile_sha256s", t_json::array({hash})}, {"indexed_profile_sha256", hash}
        };
    }

    void test_receipts()
    {
        using ps2_backend::ee_ir_profile_identity;
        using ps2_backend::require_compatible_ee_ir_profiles;
        const auto first = receipt();
        auto second = first;
        second["training_session_sha256"] = std::string(64, 'c');
        second["raw_profile_sha256s"][0] = std::string(64, 'd');
        second["indexed_profile_sha256"] = std::string(64, 'e');
        require(ee_ir_profile_identity(first).size() == 64, "missing identity digest");
        require_compatible_ee_ir_profiles(first, second);
        refused([&] { require_compatible_ee_ir_profiles(first, first); });
        for (const auto* field : {"sdk_sha256", "pipeline_sha256", "input_inventory_sha256",
            "elf_sha256", "generation_sha256", "training_library_sha256", "training_bridge_sha256",
            "training_runner_sha256"})
        {
            auto changed = second;
            changed["identity"][field] = std::string(64, 'f');
            refused([&] { require_compatible_ee_ir_profiles(first, changed); });
        }
        for (const auto* field : {"target_triple", "target_cpu", "target_features"})
        {
            auto changed = second;
            changed["identity"][field] = "different";
            refused([&] { require_compatible_ee_ir_profiles(first, changed); });
        }
        auto changed = second;
        changed["identity"]["llvm_version"] = "22.1.9";
        refused([&] { require_compatible_ee_ir_profiles(first, changed); });
        changed["identity"]["llvm_version"] = "17.0.0";
        refused([&] { ee_ir_profile_identity(changed); });
        changed = second;
        changed["reference_session_sha256"] = std::string(64, 'f');
        refused([&] { require_compatible_ee_ir_profiles(first, changed); });
        changed = second;
        changed["identity"]["modules"][0]["ir_sha256"] = std::string(64, 'f');
        refused([&] { require_compatible_ee_ir_profiles(first, changed); });
        for (const auto* field : {"cfg_hash", "counter_count"})
        {
            changed = second;
            changed["identity"]["modules"][0]["functions"][0][field] = 100u;
            refused([&] { require_compatible_ee_ir_profiles(first, changed); });
        }
        changed = second;
        changed["identity"]["modules"][1]["functions"][0]["name"] = "ee_fn_00000004";
        refused([&] { ee_ir_profile_identity(changed); });
        changed = second;
        changed["identity"]["modules"][0]["functions"][0]["counter_count"] = 0u;
        refused([&] { ee_ir_profile_identity(changed); });
        changed["identity"]["modules"][0]["functions"][0]["counter_count"] = 0xffffffffffffffffull;
        refused([&] { ee_ir_profile_identity(changed); });
        changed = second;
        changed["identity"]["kind"] = "host-front-end";
        refused([&] { ee_ir_profile_identity(changed); });
        changed["identity"]["kind"] = "orc-ir";
        changed["identity"]["instrumentation_policy"] = "orc-ir-atomic-edge-v1";
        refused([&] { ee_ir_profile_identity(changed); });
        changed["raw_profile_sha256s"] = t_json::array();
        for (auto& module : changed["identity"]["modules"])
        {
            module["instrumented_ir_sha256"] = nullptr;
        }
        require(ee_ir_profile_identity(changed) != ee_ir_profile_identity(first), "AOT and ORC identities conflated");
        refused([&] { require_compatible_ee_ir_profiles(first, changed); });
        changed = second;
        changed["indexed_profile_sha256"] = "invalid";
        refused([&] { ee_ir_profile_identity(changed); });
        changed = second;
        changed["raw_profile_sha256s"].push_back(changed["raw_profile_sha256s"][0]);
        refused([&] { ee_ir_profile_identity(changed); });
        changed = second;
        changed["identity"]["modules"][0]["functions"][0]["value_site_counts"][0] = 1u;
        refused([&] { require_compatible_ee_ir_profiles(first, changed); });
        changed = second;
        changed["identity"]["modules"][0]["instrumented_ir_sha256"] = std::string(64, 'f');
        refused([&] { require_compatible_ee_ir_profiles(first, changed); });
        changed = second;
        changed["identity"]["modules"].erase(0);
        refused([&] { require_compatible_ee_ir_profiles(first, changed); });
        changed = second;
        changed["identity"].erase("sdk_sha256");
        refused([&] { ee_ir_profile_identity(changed); });
        changed = second;
        changed["qualified"] = true;
        refused([&] { ee_ir_profile_identity(changed); });
    }
}

int main()
{
    try
    {
        test_receipts();
        std::cout << "EE IR profile receipt identity checks passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
