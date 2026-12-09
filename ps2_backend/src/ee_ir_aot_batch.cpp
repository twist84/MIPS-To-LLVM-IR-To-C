#include "ps2_backend/ee_ir_aot_training.h"
#include "ps2_backend/inventory.h"
#include "backend_detail.h"
#include "backend_input_detail.h"
#include "backend_filesystem_detail.h"
#include "backend_path_detail.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ps2_backend
{
    t_json emit_ee_aot_training_batch(const std::filesystem::path& inventory,
        std::string_view inventory_sha256, const std::filesystem::path& compiler,
        std::string_view compiler_sha256, const std::filesystem::path& destination)
    {
        using backend_detail::require;
        const auto source = backend_detail::read_authenticated_input(inventory, "training inventory changed");
        require(source.sha256 == inventory_sha256 && valid_sha256(compiler_sha256),
            "training batch input identity differs");
        const auto manifest = parse_json(source.text());
        require(manifest.at("schema") == "ps2-ee-ir-pgo-inputs-v1" &&
            !json_boolean(manifest.at("runtime_launch_allowed")), "invalid training input inventory");
        for (const auto* name : {"session_sha256", "elf_sha256", "generation_sha256",
            "library_sha256", "runner_sha256", "orc_bridge_sha256", "compiler_sha256"})
        {
            require(valid_sha256(json_text(manifest.at(name))), "invalid reference identity digest");
        }
        const auto aot_count = json_unsigned(manifest.at("aot_count"));
        const auto orc_count = json_unsigned(manifest.at("orc_count"));
        const auto& rows = json_array(manifest.at("modules"));
        require(aot_count > 0 && aot_count <= 100000u && orc_count <= 4096u &&
            rows.size() == aot_count + orc_count, "incomplete training input inventory");

        std::map<std::string, t_json> aot;
        std::set<std::string> symbols;
        std::size_t orc = 0;
        for (const auto& row : rows)
        {
            const auto& symbol = json_text(row.at("symbol"));
            require(!symbol.empty() && symbol.size() <= 128u &&
                std::ranges::all_of(symbol, [](char ch)
                {
                    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') || ch == '_';
                }) && symbols.insert(symbol).second && valid_sha256(json_text(row.at("ir_sha256"))),
                "invalid or duplicate training module");
            const auto& kind = json_text(row.at("kind"));
            if (kind == "aot")
            {
                aot.emplace(symbol, row);
            }
            else
            {
                require(kind == "orc", "unknown training module domain");
                ++orc;
            }
        }
        require(aot.size() == aot_count && orc == orc_count, "training input domain count differs");
        const auto root = std::filesystem::absolute(destination).lexically_normal();
        require(std::filesystem::is_directory(root.parent_path()) &&
            std::filesystem::canonical(root.parent_path()) == root.parent_path() &&
            !backend_detail::path_exists_or_symlink(root), "training batch directory must be fresh");
        const auto clang = std::filesystem::canonical(compiler);
        c_authenticated_file compiler_guard(clang, compiler_sha256);
        require(std::filesystem::create_directory(root), "training batch directory appeared");

        t_json modules = t_json::array();
        t_json pipeline;
        t_json environment;
        std::set<std::string> profile_names;
        std::uint64_t counters = 0;
        std::vector<s_expected_file> evidence;
        for (const auto& [symbol, row] : aot)
        {
            const auto& ir_name = json_text(row.at("ir"));
            require(!ir_name.empty() && ir_name.find('\0') == ir_name.npos, "invalid training IR path");
            const auto path = backend_detail::path_from_utf8(ir_name);
            require(path.is_absolute(), "training IR path must be absolute");
            const auto& hash = json_text(row.at("ir_sha256"));
            const auto folder = "module-" + std::to_string(modules.size());
            const auto output = root / folder;
            const auto receipt = emit_ee_aot_training_object(path, hash, symbol, clang, compiler_sha256, output);
            const auto& layout = receipt.at("layout");
            for (const auto& function : layout.at("functions"))
            {
                require(profile_names.insert(json_text(function.at("name"))).second,
                    "duplicate training profile name across AOT modules");
                const auto count = json_unsigned(function.at("counter_count"));
                require(count <= 64u * 1024u * 1024u - counters, "training batch counter budget exceeded");
                counters += count;
            }
            if (modules.empty())
            {
                pipeline = receipt.at("pipeline");
                environment = receipt.at("compiler_environment");
            }
            require(receipt.at("pipeline") == pipeline && receipt.at("compiler_environment") == environment &&
                json_text(receipt.at("compiler_sha256")) == compiler_sha256, "training module compiler or pipeline differs");
            const auto receipt_hash = digest_regular_file(output / "training-object.json").sha256;
            modules.push_back({{"directory", folder}, {"receipt_sha256", receipt_hash},
                {"layout", layout}, {"object_sha256", receipt.at("object_sha256")},
                {"object_size", receipt.at("object_size")}});
            evidence.push_back({path, hash});
            evidence.push_back({output / "training-object.json", receipt_hash});
            evidence.push_back({output / "canonical.ll", hash});
            evidence.push_back({output / "lowered.ll", json_text(layout.at("instrumented_ir_sha256"))});
            evidence.push_back({output / "module.o", json_text(receipt.at("object_sha256"))});
        }
        for (const auto& file : evidence)
        {
            require(digest_regular_file(file.path).sha256 == file.sha256, "training batch artifact changed");
        }
        compiler_guard.verify();
        require(digest_regular_file(inventory).sha256 == inventory_sha256, "training inventory changed");
        const t_json result{{"schema", "ps2-ee-ir-aot-batch-v1"}, {"complete", true},
            {"input_inventory_sha256", std::string(inventory_sha256)},
            {"reference_session_sha256", manifest.at("session_sha256")},
            {"elf_sha256", manifest.at("elf_sha256")}, {"generation_sha256", manifest.at("generation_sha256")},
            {"compiler_sha256", std::string(compiler_sha256)}, {"pipeline", pipeline},
            {"compiler_environment", environment}, {"object_count", modules.size()},
            {"counter_count", counters}, {"modules", modules}, {"runtime_launch_allowed", false}};
        std::ofstream stream(root / "training-batch.json", std::ios::binary);
        stream << result.dump(2) << '\n';
        stream.close();
        require(static_cast<bool>(stream), "training batch receipt write failed");
        return result;
    }
}
