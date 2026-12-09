#include "ps2_backend/ee_ir_indexed_profile.h"
#include "ps2_backend/ee_ir_aot_training.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/ee_ir_pgo_layout.h"
#include "../src/backend_digest_detail.h"

#include <llvm/Config/llvm-config.h>
#include <llvm/ProfileData/InstrProf.h>
#include <llvm/ProfileData/InstrProfWriter.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/MemoryBuffer.h>

#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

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
        require(rejected, "invalid indexed EE IR profile accepted");
    }

    t_json receipt()
    {
        const std::string hash(64, 'a');
        return {
            {"schema", "ps2-ee-ir-profile-v1"},
            {"identity", {
                {"kind", "aot-ir"}, {"llvm_version", LLVM_VERSION_STRING}, {"sdk_sha256", hash},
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


    struct s_record
    {
        const char* name;
        std::uint64_t hash;
        std::vector<std::uint64_t> counts;
    };

    std::string make_profile(std::initializer_list<s_record> records,
        llvm::InstrProfKind kind = llvm::InstrProfKind::IRInstrumentation)
    {
        llvm::InstrProfWriter writer;
        if (auto error = writer.mergeProfileKind(kind))
        {
            throw std::runtime_error(llvm::toString(std::move(error)));
        }
        std::string warning;
        for (const auto& record : records)
        {
            writer.addRecord(llvm::NamedInstrProfRecord(record.name, record.hash, record.counts),
                [&](llvm::Error error)
                {
                    warning += llvm::toString(std::move(error));
                });
        }
        require(warning.empty(), "profile fixture writer warning");
        const auto buffer = writer.writeBuffer();
        require(buffer != nullptr, "profile fixture missing");
        return buffer->getBuffer().str();
    }

    t_json inspect(t_json candidate, const std::string& bytes)
    {
        candidate["indexed_profile_sha256"] = ps2_backend::backend_detail::sha256_text(bytes);
        return ps2_backend::inspect_ee_ir_indexed_profile(candidate, bytes);
    }

    void test_generated_layout()
    {
        constexpr auto ir = R"IR(source_filename = "layout.ll"
declare i32 @hot(ptr, ptr)
declare i32 @cold(ptr, ptr)
define i32 @ee_fn_00000004(ptr %cpu, ptr %rt) {
entry:
  %x = load i32, ptr %cpu, align 4
  %test = icmp eq i32 %x, 0
  br i1 %test, label %a, label %b
a:
  %h = call i32 @hot(ptr %cpu, ptr %rt)
  ret i32 %h
b:
  %c = call i32 @cold(ptr %cpu, ptr %rt)
  ret i32 %c
}
)IR";
        constexpr auto triple = "x86_64-unknown-linux-gnu";
        constexpr auto layout = "e-p:64:64-i64:64-n8:16:32:64-S128";
        const auto hash = ps2_backend::backend_detail::sha256_text(ir);
        const auto row = ps2_backend::derive_ee_orc_ir_layout(ir, hash, "ee_fn_00000004", triple, layout);
        require(row == ps2_backend::derive_ee_orc_ir_layout(ir, hash, "ee_fn_00000004", triple, layout),
            "generated counter layout is not deterministic");
        const auto& functions = row.at("functions");
        require(functions.size() == 1u && functions[0].at("name") == "ee_fn_00000004" &&
            ps2_backend::json_unsigned(functions[0].at("counter_count")) == 2u,
            "generated branch counter layout differs");
        auto orc = receipt();
        orc["identity"]["kind"] = "orc-ir";
        orc["identity"]["instrumentation_policy"] = "orc-ir-atomic-edge-v1";
        orc["identity"]["modules"] = t_json::array({row});
        orc["raw_profile_sha256s"] = t_json::array();
        for (auto& module : orc["identity"]["modules"])
        {
            module["instrumented_ir_sha256"] = nullptr;
        }
        const auto cfg = ps2_backend::json_unsigned(functions[0].at("cfg_hash"));
        require(ps2_backend::json_boolean(inspect(orc,
            make_profile({{"ee_fn_00000004", cfg, {90u, 10u}}})).at("coverage_eligible")),
            "independently generated layout does not match indexed record");
        refused([&] { inspect(orc, make_profile({{"ee_fn_00000004", cfg ^ 1u, {90u, 10u}}})); });
        refused([&] { ps2_backend::derive_ee_orc_ir_layout(ir, std::string(64, '0'),
            "ee_fn_00000004", triple, layout); });
        refused([&] { ps2_backend::derive_ee_orc_ir_layout(ir, hash, "missing", triple, layout); });
        refused([&] { ps2_backend::derive_ee_orc_ir_layout(ir, hash, "ee_fn_00000004", triple, "invalid"); });
    }

    void test_aot_layout(const char* path, const char* canonical_hash)
    {
        std::ifstream input(path, std::ios::binary);
        const std::string ir{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        require(input.good() || input.eof(), "cannot read Clang IR fixture");
        const auto hash = ps2_backend::backend_detail::sha256_text(ir);
        const auto row = ps2_backend::derive_ee_aot_ir_layout(ir, hash, canonical_hash, "ee_fn_00000004");
        const auto& functions = row.at("functions");
        require(functions.size() == 1u && functions[0].at("name") == "ee_fn_00000004" &&
            ps2_backend::json_unsigned(functions[0].at("counter_count")) == 2u,
            "Clang branch layout differs");
        auto candidate = receipt();
        candidate["identity"]["modules"] = t_json::array({row});
        const auto cfg = ps2_backend::json_unsigned(functions[0].at("cfg_hash"));
        require(ps2_backend::json_boolean(inspect(candidate,
            make_profile({{"ee_fn_00000004", cfg, {90u, 10u}}})).at("coverage_eligible")),
            "Clang descriptor does not match indexed record");
        refused([&] { ps2_backend::derive_ee_aot_ir_layout(ir, std::string(64, '0'), canonical_hash, "ee_fn_00000004"); });
        refused([&] { ps2_backend::derive_ee_aot_ir_layout(ir, hash, canonical_hash, "missing"); });
    }

    void test_training_object(const char* compiler, const char* source, const char* destination,
        const char* profile_runtime)
    {
        namespace fs = std::filesystem;
        const auto clang = fs::canonical(compiler);
        const auto input = fs::canonical(source);
        const auto compiler_hash = ps2_backend::digest_regular_file(clang).sha256;
        const auto input_hash = ps2_backend::digest_regular_file(input).sha256;
        const auto result = ps2_backend::emit_ee_aot_training_object(input, input_hash,
            "ee_fn_00000004", clang, compiler_hash, destination);
        const auto root = fs::path(destination);
        require(result.at("complete") == true && result.at("runtime_launch_allowed") == false &&
            result.at("layout").at("ir_sha256") == input_hash &&
            result.at("layout").at("instrumented_ir_sha256") ==
                ps2_backend::digest_regular_file(root / "lowered.ll").sha256 &&
            result.at("object_sha256") == ps2_backend::digest_regular_file(root / "module.o").sha256 &&
            ps2_backend::read_manifest(root / "training-object.json") == result,
            "training object receipt differs");
        require(ps2_backend::json_unsigned(result.at("object_observation").at("counter_bytes")) == 16u,
            "training object counter sections differ");
        auto layout = result.at("layout");
        layout["functions"][0]["counter_count"] = 3u;
        refused([&] { ps2_backend::inspect_ee_aot_training_object(root / "module.o",
            ps2_backend::json_text(result.at("object_sha256")), layout,
            ps2_backend::json_text(result.at("pipeline").at("target_triple"))); });
        refused([&] { ps2_backend::emit_ee_aot_training_object(input, input_hash,
            "ee_fn_00000004", clang, compiler_hash, destination); });
        refused([&] { ps2_backend::emit_ee_aot_training_object(input, std::string(64, '0'),
            "ee_fn_00000004", clang, compiler_hash, root / "bad-input"); });
        refused([&] { ps2_backend::emit_ee_aot_training_object(input, input_hash,
            "ee_fn_00000004", clang, std::string(64, '0'), root / "bad-compiler"); });
        const auto inventory_path = root / "inputs.json";
        const std::string identity(64, 'a');
        const auto u8 = input.u8string();
        t_json inventory{{"schema", "ps2-ee-ir-pgo-inputs-v1"}, {"session_sha256", identity},
            {"elf_sha256", identity}, {"generation_sha256", identity}, {"library_sha256", identity},
            {"runner_sha256", identity}, {"orc_bridge_sha256", identity}, {"compiler_sha256", identity},
            {"aot_count", 1u}, {"orc_count", 1u}, {"runtime_launch_allowed", false},
            {"modules", t_json::array({
                {{"kind", "aot"}, {"symbol", "ee_fn_00000004"}, {"ir_sha256", input_hash},
                    {"ir", std::string(reinterpret_cast<const char*>(u8.data()), u8.size())}},
                {{"kind", "orc"}, {"symbol", "ee_fn_00000008"}, {"ir_sha256", identity}}
            })}};
        {
            std::ofstream stream(inventory_path, std::ios::binary);
            stream << inventory.dump();
            stream.close();
            require(static_cast<bool>(stream), "training batch fixture write failed");
        }
        const auto inventory_hash = ps2_backend::digest_regular_file(inventory_path).sha256;
        const auto batch = ps2_backend::emit_ee_aot_training_batch(inventory_path, inventory_hash,
            clang, compiler_hash, root / "batch");
        require(batch.at("object_count") == 1u && batch.at("counter_count") == 2u &&
            batch.at("modules")[0].at("layout") == result.at("layout") &&
            batch.at("runtime_launch_allowed") == false, "training batch inventory differs");
        refused([&] { ps2_backend::emit_ee_aot_training_batch(inventory_path, inventory_hash,
            clang, compiler_hash, root / "batch"); });
        refused([&] { ps2_backend::emit_ee_aot_training_batch(inventory_path, std::string(64, '0'),
            clang, compiler_hash, root / "bad-inventory"); });
        // Build a small synthetic reference receipt chain for the read-only
        // planner. The actual training object is Clang-generated; the
        // reference object and runtime archive are planning-only fixtures.
        const auto write = [](const fs::path& path, const std::string& text)
        {
            fs::create_directories(path.parent_path());
            std::ofstream stream(path, std::ios::binary);
            stream << text;
            stream.close();
            require(static_cast<bool>(stream), "link plan fixture write failed");
        };
        const auto digest = [](const fs::path& path)
        {
            return ps2_backend::digest_regular_file(path).sha256;
        };
        const auto gen = root / "reference";
        const auto meta_path = input.parent_path() / "layout-metadata.json";
        const auto ir_name = input.filename().string();
        const auto ir_stem = input.stem().string();
        const t_json meta{{"functions", t_json::array({
            {{"host_symbol", "ee_fn_00000004"}, {"ir_path", ir_name}, {"vaddr", 4u},
                {"block_pcs", t_json::array({4u, 8u})}}
        })}, {"function_count", 1u}, {"entry_point", 4u}};
        write(meta_path, meta.dump());
        const auto reference_obj = gen / "batch" / ir_stem / (ir_stem + ".o");
        write(reference_obj, "reference object");
        const auto& triple = result.at("pipeline").at("target_triple");
        const t_json target{{"triple", triple}, {"llvm_version", LLVM_VERSION_STRING}};
        const t_json native_batch{{"schema", "ps2-native-batch-v1"}, {"complete", true},
            {"runtime_launch_allowed", false}, {"object_count", 1u},
            {"identity", {{"profile", 5u}, {"target", target}}},
            {"modules", t_json::array({{{"name", ir_stem}, {"receipt", {
                {"schema", "ps2-native-module-emission-v1"}, {"emitter", "llvm-cpp-sdk"},
                {"object", ir_stem + ".o"}, {"optimization_level", 5u}, {"target_triple", triple},
                {"llvm_version", LLVM_VERSION_STRING}, {"runtime_launch_allowed", false},
                {"defined_symbols", t_json::array({"ee_fn_00000004"})}, {"ir_sha256", input_hash},
                {"sha256", digest(reference_obj)}, {"size_bytes", fs::file_size(reference_obj)}
            }}}})}};
        const auto native_batch_path = gen / "batch" / "native-batch.json";
        write(native_batch_path, native_batch.dump());
        const auto support = root / "support";
        fs::create_directories(support / "include");
        t_json sources = t_json::object();
        for (const auto* relative : {"src/runtime/ee_memory.cpp", "src/runtime/ee_unaligned.cpp",
            "src/runtime/ee_exceptions.cpp", "src/runtime/ee_vu0.cpp", "src/ee/recompiled_functions.cpp",
            "src/ee/ee_dispatcher.cpp", "src/runtime/ee_dispatch_data_glue.cpp"})
        {
            write(support / relative, std::string_view(relative) == "src/runtime/ee_memory.cpp"
                ? "extern \"C\" int hot(void*, void*) { return 7; }\nextern \"C\" int cold(void*, void*) { return 9; }\n"
                : "// planning fixture");
            sources[relative] = digest(support / relative);
        }
        const auto driver = clang.parent_path() /
#ifdef _WIN32
            "clang++.exe";
#else
            "clang++";
#endif
        const auto driver_hash = digest(fs::canonical(driver));
        const t_json reference_link{{"schema", "ps2-experimental-data-link-v2"}, {"complete", true},
            {"metadata_sha256", digest(meta_path)}, {"batch_sha256", digest(native_batch_path)},
            {"target", target}, {"compiler_sha256", driver_hash}, {"source_sha256", sources},
            {"header_sha256", t_json::object()},
            {"library_sha256", identity}};
        const auto reference_link_path = gen / "link" / "native-link.json";
        write(reference_link_path, reference_link.dump());
        const t_json generation{{"schema", "ps2-native-source-generation-v1"}, {"complete", true},
            {"runtime_launch_allowed", false}, {"profile", 5u}, {"target", target},
            {"inputs", {{"metadata_sha256", digest(meta_path)}, {"ir_hashes", {{ir_name, input_hash}}}}},
            {"batch_sha256", digest(native_batch_path)}, {"link_sha256", digest(reference_link_path)},
            {"compiler_sha256", driver_hash}, {"library_sha256", identity}};
        const auto generation_path = gen / "generation.json";
        write(generation_path, generation.dump());
        auto linked_batch = batch;
        linked_batch["generation_sha256"] = digest(generation_path);
        const auto linked_batch_path = root / "batch" / "training-batch.json";
        write(linked_batch_path, linked_batch.dump());
        const auto runtime = root /
#ifdef _WIN32
            "profile.lib";
#else
            "profile.a";
#endif
        write(runtime, "!<arch>\n");
        const auto plan = ps2_backend::plan_ee_aot_training_link(meta_path, gen, digest(generation_path),
            root / "batch", digest(linked_batch_path), support, driver, runtime, digest(runtime), root / "training-library");
        require(plan.at("objects").size() == 1u && plan.at("compile_commands").size() == 8u &&
            plan.at("objects")[0].at("sha256") == batch.at("modules")[0].at("object_sha256") &&
            plan.at("dispatch_source").get<std::string>().find("ee_fn_00000004") != std::string::npos &&
            plan.at("profile_runtime_sha256") == digest(runtime) && plan.at("runtime_launch_allowed") == false,
            "training link plan differs");
        refused([&] { ps2_backend::plan_ee_aot_training_link(meta_path, gen, digest(generation_path),
            root / "batch", digest(linked_batch_path), support, driver, runtime, std::string(64, '0'),
            root / "training-library"); });
        if (profile_runtime != nullptr)
        {
            const auto archive = fs::canonical(profile_runtime);
            const auto linked = ps2_backend::execute_ee_aot_training_link(meta_path, gen, digest(generation_path),
                root / "batch", digest(linked_batch_path), support, driver, archive, digest(archive), root / "linked");
            require(linked.at("complete") == true && linked.at("profile_qualified") == false &&
                linked.at("support_objects").size() == 8u &&
                linked.at("library_sha256") == digest(root / "linked" /
                    ps2_backend::json_text(linked.at("library"))) &&
                ps2_backend::read_manifest(root / "linked" / "training-link.json") == linked,
                "training library receipt differs");
            refused([&] { ps2_backend::execute_ee_aot_training_link(meta_path, gen, digest(generation_path),
                root / "batch", digest(linked_batch_path), support, driver, archive, digest(archive), root / "linked"); });
        }

    }

    void test_profiles()
    {
        const auto aot = receipt();
        auto orc = aot;
        orc["identity"]["kind"] = "orc-ir";
        orc["identity"]["instrumentation_policy"] = "orc-ir-atomic-edge-v1";
        orc["raw_profile_sha256s"] = t_json::array();
        for (auto& module : orc["identity"]["modules"])
        {
            module["instrumented_ir_sha256"] = nullptr;
        }
        const s_record first{"ee_fn_00000004", 7u, {90u, 10u}};
        const s_record second{"ee_fn_00000008", 8u, {1u, 2u, 3u}};
        const s_record zero{"ee_fn_00000008", 8u, {0u, 0u, 0u}};
        const auto bytes = make_profile({first, second});
        const auto complete = inspect(orc, bytes);
        require(ps2_backend::json_boolean(complete.at("coverage_eligible")) &&
            !ps2_backend::json_boolean(complete.at("runtime_launch_allowed")) &&
            complete.at("missing_records").empty() && complete.at("unexercised_records").empty() &&
            ps2_backend::json_unsigned(complete.at("counter_count")) == 5u &&
            complete.at("records")[0].at("counts") == t_json::array({90u, 10u}),
            "complete indexed profile coverage differs");

        const auto partial = inspect(orc, make_profile({first}));
        require(!ps2_backend::json_boolean(partial.at("coverage_eligible")) &&
            partial.at("missing_records") == t_json::array({"ee_fn_00000008"}) &&
            partial.at("unexercised_records").empty(), "missing record classification differs");

        const auto cold_bytes = make_profile({first, zero});
        const auto cold = inspect(orc, cold_bytes);
        require(!ps2_backend::json_boolean(cold.at("coverage_eligible")) &&
            cold.at("missing_records").empty() &&
            cold.at("unexercised_records") == t_json::array({"ee_fn_00000008"}),
            "unexercised ORC module classification differs");
        require(ps2_backend::json_boolean(inspect(aot, cold_bytes).at("coverage_eligible")),
            "cold AOT record incorrectly refused");

        refused([&] { inspect(aot, make_profile({first, second}, llvm::InstrProfKind::FrontendInstrumentation)); });
        refused([&] { inspect(orc, make_profile({first, {"ee_fn_00000008", 9u, {1u, 2u, 3u}}})); });
        refused([&] { inspect(orc, make_profile({first, {"ee_fn_00000008", 8u, {1u, 2u}}})); });
        refused([&] { inspect(orc, make_profile({first, second, {"ee_fn_00000008", 9u, {1u, 2u, 3u}}})); });
        refused([&] { inspect(orc, make_profile({first, second, {"unowned", 1u, {1u}}})); });
        refused([&] { inspect(orc, "invalid indexed profile"); });
        refused([&] { inspect(orc, ""); });
        refused([&] { ps2_backend::inspect_ee_ir_indexed_profile(orc, bytes); });
        auto changed = orc;
        changed["identity"]["llvm_version"] = "22.0.0";
        refused([&] { inspect(changed, bytes); });
    }
}

int main(int argc, char** argv)
{
    try
    {
        if (argc == 4 || argc == 5)
        {
            test_training_object(argv[1], argv[2], argv[3], argc == 5 ? argv[4] : nullptr);
        }
        else if (argc == 3)
        {
            test_aot_layout(argv[1], argv[2]);
        }
        else
        {
            require(argc == 1, "unexpected test arguments");
        }
        test_generated_layout();
        test_profiles();
        std::cout << "EE IR indexed profile record checks passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
