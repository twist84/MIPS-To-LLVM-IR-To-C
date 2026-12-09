#include "ps2_backend/ee_ir_aot_training.h"
#include "ps2_backend/ee_ir_pgo_layout.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/link_plan.h"
#include "backend_detail.h"
#include "backend_digest_detail.h"
#include "backend_input_detail.h"
#include "backend_path_detail.h"

#include <llvm/TargetParser/Triple.h>

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ps2_backend
{
    namespace
    {
        using backend_detail::require;
        using backend_detail::generic_path_utf8;

        t_json read_bound(const std::filesystem::path& path, std::string_view expected,
            std::vector<s_expected_file>& files)
        {
            const auto input = backend_detail::read_authenticated_input(path, "training link receipt changed");
            require(valid_sha256(expected) && input.sha256 == expected, "training link receipt digest differs");
            files.push_back({path, input.sha256});
            return parse_json(input.text());
        }

        void bind_file(const std::filesystem::path& path, std::string_view expected,
            std::vector<s_expected_file>& files)
        {
            const auto digest = digest_regular_file(path);
            require(valid_sha256(expected) && digest.sha256 == expected && digest.size != 0,
                "training link artifact digest differs");
            files.push_back({path, digest.sha256});
        }

        std::string response_arg(const std::filesystem::path& path)
        {
            const auto text = generic_path_utf8(path);
            require(text.find_first_of("\"\r\n") == text.npos, "unsupported training response path");
            return "\"" + text + "\"\n";
        }
    }

    t_json plan_ee_aot_training_link(const std::filesystem::path& metadata,
        const std::filesystem::path& reference_generation, std::string_view generation_sha256,
        const std::filesystem::path& training_batch, std::string_view batch_sha256,
        const std::filesystem::path& source, const std::filesystem::path& driver,
        const std::filesystem::path& profile_runtime, std::string_view profile_runtime_sha256,
        const std::filesystem::path& output)
    {
        std::vector<s_expected_file> files;
        const auto generation_root = std::filesystem::canonical(reference_generation);
        const auto training_root = std::filesystem::canonical(training_batch);
        const auto generation = read_bound(generation_root / "generation.json", generation_sha256, files);
        const auto batch = read_bound(training_root / "training-batch.json", batch_sha256, files);
        require(generation.at("schema") == "ps2-native-source-generation-v1" &&
            json_boolean(generation.at("complete")) && json_unsigned(generation.at("profile")) == 5u &&
            !json_boolean(generation.at("runtime_launch_allowed")) &&
            batch.at("schema") == "ps2-ee-ir-aot-batch-v1" && json_boolean(batch.at("complete")) &&
            !json_boolean(batch.at("runtime_launch_allowed")) &&
            json_text(batch.at("generation_sha256")) == generation_sha256, "training/reference generation differs");

        const auto& inputs = generation.at("inputs");
        const auto meta_path = std::filesystem::canonical(metadata);
        const auto meta = read_bound(meta_path, json_text(inputs.at("metadata_sha256")), files);
        const auto& source_hashes = json_object(inputs.at("ir_hashes"));
        const auto& functions = json_array(meta.at("functions"));
        const auto& modules = json_array(batch.at("modules"));
        require(!functions.empty() && functions.size() == modules.size() &&
            source_hashes.size() == functions.size() &&
            json_unsigned(batch.at("object_count")) == functions.size(), "training link inventory differs");
        const auto& pipeline = batch.at("pipeline");
        const auto& triple = json_text(pipeline.at("target_triple"));
        require(pipeline.at("policy") == "clang-ir-atomic-v1" &&
            generation.at("target").at("triple") == triple, "training link target differs");
        const llvm::Triple target(triple);
        require(target.getArch() == llvm::Triple::x86_64 &&
            (target.isOSBinFormatELF() || target.isOSBinFormatCOFF()), "unsupported training link target");

        const auto reference_link = read_bound(generation_root / "link" / "native-link.json",
            json_text(generation.at("link_sha256")), files);
        require(reference_link.at("schema") == "ps2-experimental-data-link-v2" &&
            json_boolean(reference_link.at("complete")) &&
            reference_link.at("batch_sha256") == generation.at("batch_sha256") &&
            reference_link.at("metadata_sha256") == inputs.at("metadata_sha256") &&
            reference_link.at("compiler_sha256") == generation.at("compiler_sha256") &&
            reference_link.at("target") == generation.at("target") &&
            reference_link.at("library_sha256") == generation.at("library_sha256"),
            "reference link receipt differs");

        // Keep the existing planner as the sole generator of dispatch
        // ownership/order, runtime support source list and compiler flags.
        auto plan = plan_data_link(meta_path, generation_root / "batch",
            json_text(generation.at("batch_sha256")), source, driver, output);
        require(plan.at("metadata_sha256") == inputs.at("metadata_sha256") &&
            plan.at("compiler_sha256") == reference_link.at("compiler_sha256") &&
            plan.at("source_sha256") == reference_link.at("source_sha256"),
            "reference runtime support inputs differ");

        std::map<std::string, const t_json*> by_symbol;
        for (const auto& row : modules)
        {
            require(by_symbol.emplace(json_text(row.at("layout").at("symbol")), &row).second,
                "duplicate training link symbol");
        }

        t_json objects = t_json::array();
        t_json layouts = t_json::array();
        std::string response;
        std::set<std::string> seen;
        std::set<std::string> profile_names;
        std::uint64_t counters = 0;
        for (const auto& fn : functions)
        {
            const auto& symbol = json_text(fn.at("host_symbol"));
            const auto& name = json_text(fn.at("ir_path"));
            const auto& row = *by_symbol.at(symbol);
            require(seen.insert(symbol).second && source_hashes.contains(name) &&
                row.at("layout").at("ir_sha256") == source_hashes.at(name), "training link canonical IR differs");
            const auto& folder = json_text(row.at("directory"));
            // Batch directories are generated in sorted order, not metadata order.
            require(folder.starts_with("module-") && folder.size() > 7u &&
                folder.size() <= 13u && folder.find_first_not_of("0123456789", 7u) == folder.npos,
                "invalid training batch directory");
            const auto module = training_root / folder;
            const auto receipt = read_bound(module / "training-object.json",
                json_text(row.at("receipt_sha256")), files);
            require(receipt.at("schema") == "ps2-ee-ir-aot-object-v1" &&
                json_boolean(receipt.at("complete")) && !json_boolean(receipt.at("runtime_launch_allowed")) &&
                receipt.at("layout") == row.at("layout") &&
                receipt.at("object_sha256") == row.at("object_sha256") &&
                receipt.at("object_size") == row.at("object_size") &&
                receipt.at("compiler_sha256") == batch.at("compiler_sha256") &&
                receipt.at("compiler_environment") == batch.at("compiler_environment") &&
                receipt.at("pipeline") == pipeline &&
                receipt.at("pipeline_sha256") == backend_detail::sha256_text(canonical_json(pipeline)),
                "training object receipt differs");
            const auto& layout = row.at("layout");
            const auto& ir_hash = json_text(layout.at("ir_sha256"));
            bind_file(module / "canonical.ll", ir_hash, files);
            const auto lowered = backend_detail::read_authenticated_input(module / "lowered.ll",
                "training lowered IR changed");
            require(derive_ee_aot_ir_layout(lowered.text(), json_text(layout.at("instrumented_ir_sha256")),
                ir_hash, symbol) == layout, "training layout rederivation differs");
            files.push_back({module / "lowered.ll", lowered.sha256});
            const auto object = module / "module.o";
            const auto& object_hash = json_text(row.at("object_sha256"));
            bind_file(object, object_hash, files);
            require(digest_regular_file(object).size == json_unsigned(row.at("object_size")) &&
                inspect_ee_aot_training_object(object, object_hash, layout, triple) ==
                    receipt.at("object_observation"), "training native object observation differs");
            for (const auto& function : json_array(layout.at("functions")))
            {
                const auto count = json_unsigned(function.at("counter_count"));
                require(profile_names.insert(json_text(function.at("name"))).second &&
                    count > 0 && count <= 64u * 1024u * 1024u - counters,
                    "duplicate training profile name or counter budget exceeded");
                counters += count;
            }
            objects.push_back({{"symbol", symbol}, {"path", generic_path_utf8(object)},
                {"sha256", object_hash}, {"size", row.at("object_size")}});
            layouts.push_back(layout);
            response += response_arg(object);
        }
        require(counters == json_unsigned(batch.at("counter_count")), "training batch counter count differs");

        const auto runtime = std::filesystem::canonical(profile_runtime);
        require(runtime.extension() == (target.isOSBinFormatCOFF() ? ".lib" : ".a"),
            "expected explicit compiler-rt profile archive");
        bind_file(runtime, profile_runtime_sha256, files);
        // Do not use an implicit driver-selected profiling runtime. The
        // archive and runtime retention argument are explicit plan inputs.
        // Execution/SDK runtime selection still require separate validation.
        auto link = plan.at("link_command").get<std::vector<std::string>>();
        require(link.size() >= 3u && link[link.size() - 2u] == "-o", "unexpected native link command");
        link.insert(link.end() - 2, {target.isOSBinFormatCOFF()
            ? "-Wl,/include:__llvm_profile_runtime" : "-Wl,-u,__llvm_profile_runtime",
            generic_path_utf8(runtime)});
        for (const auto& file : files)
        {
            require(digest_regular_file(file.path).sha256 == file.sha256, "training link evidence changed");
        }
        return {{"schema", "ps2-ee-ir-aot-link-plan-v1"}, {"generation_sha256", std::string(generation_sha256)},
            {"training_batch_sha256", std::string(batch_sha256)}, {"input_inventory_sha256", batch.at("input_inventory_sha256")},
            {"compiler_sha256", plan.at("compiler_sha256")}, {"training_compiler_sha256", batch.at("compiler_sha256")},
            {"profile_runtime", generic_path_utf8(runtime)}, {"profile_runtime_sha256", std::string(profile_runtime_sha256)},
            {"pipeline", pipeline}, {"metadata_sha256", plan.at("metadata_sha256")},
            {"source_sha256", plan.at("source_sha256")}, {"objects", objects}, {"layouts", layouts},
            {"dispatch_source", plan.at("dispatch_source")}, {"dispatch_source_path", plan.at("dispatch_source_path")},
            {"compile_commands", plan.at("compile_commands")}, {"response_file", response},
            {"response_path", plan.at("response_path")}, {"link_command", link}, {"runtime_launch_allowed", false}};
    }
}
