#include "ps2_backend/native_emit.h"
#include "ps2_backend/provenance.h"

#include <fstream>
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

        void write_json(const std::filesystem::path& path, const t_json& value)
        {
            std::ofstream stream(path, std::ios::binary);
            stream << value.dump(2) << '\n';
            stream.close();
            require(static_cast<bool>(stream), "generation receipt write failed");
        }

        std::string utf8(const std::filesystem::path& path)
        {
            const auto value = path.u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }

        std::filesystem::path from_utf8(std::string_view text)
        {
            return std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(text.data()), text.size()));
        }
    }

    t_json prepare_native_generation(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& output, unsigned profile, unsigned workers)
    {
        require(profile <= 5 && workers >= 1 && workers <= 64, "invalid generation profile or workers");
        const auto meta = std::filesystem::absolute(metadata).lexically_normal();
        const auto dest = std::filesystem::absolute(output).lexically_normal();
        const auto identity = [&]()
        {
            const auto sources = translation_sources(elf, recompiler, source, tools, false);
            return verify_shared_source(elf, meta, sources);
        };
        const auto inputs = identity();
        const auto emitter_hash = digest_regular_file(emitter).sha256;
        const auto compiler_hash = digest_regular_file(std::filesystem::canonical(compiler)).sha256;
        const auto target = native_target_identity();
        require(std::filesystem::is_directory(dest.parent_path()) &&
            std::filesystem::canonical(dest.parent_path()) == dest.parent_path() &&
            !std::filesystem::exists(dest) && !std::filesystem::is_symlink(
                std::filesystem::symlink_status(dest)), "generation directory must be fresh");
        require(std::filesystem::create_directory(dest), "generation directory appeared");
        try
        {
            t_json modules = t_json::array();
            const auto metadata_json = read_manifest(meta);
            for (const auto& fn : json_array(metadata_json.at("functions")))
            {
                const auto& name = json_text(fn.at("ir_path"));
                require(inputs.at("ir_hashes").contains(name), "unexpected module in metadata");
                modules.push_back(utf8(meta.parent_path() / from_utf8(name)));
            }
            const auto manifest = dest / "inputs.json";
            write_json(manifest, modules);
            const auto batch_dir = dest / "batch";
            const auto batch = emit_native_batch(manifest, batch_dir, emitter, profile, workers);
            const auto batch_hash = digest_regular_file(batch_dir / "native-batch.json").sha256;
            require(batch == read_manifest(batch_dir / "native-batch.json") &&
                batch.at("identity").at("emitter_sha256") == emitter_hash &&
                batch.at("identity").at("target") == target, "batch identity differs");
            const auto link_dir = dest / "link";
            const auto linked = execute_data_link(meta, batch_dir, batch_hash, source, compiler, link_dir);
            const auto link_hash = digest_regular_file(link_dir / "native-link.json").sha256;
            require(linked == read_manifest(link_dir / "native-link.json") &&
                linked.at("batch_sha256") == batch_hash &&
                linked.at("metadata_sha256") == inputs.at("metadata_sha256") &&
                linked.at("compiler_sha256") == compiler_hash &&
                linked.at("target") == target, "linked identity differs");
            require(identity() == inputs && digest_regular_file(emitter).sha256 == emitter_hash &&
                digest_regular_file(std::filesystem::canonical(compiler)).sha256 == compiler_hash &&
                digest_regular_file(batch_dir / "native-batch.json").sha256 == batch_hash &&
                digest_regular_file(link_dir / "native-link.json").sha256 == link_hash,
                "generation inputs changed before completion");
            const auto library = link_dir / from_utf8(json_text(linked.at("library")));
            const auto digest = digest_regular_file(library);
            require(linked.at("library_sha256") == digest.sha256 &&
                json_unsigned(linked.at("library_size")) == digest.size, "linked library changed");
            const t_json receipt{{"schema", "ps2-native-source-generation-v1"},
                {"complete", true}, {"inputs", inputs}, {"target", target},
                {"emitter_sha256", emitter_hash}, {"compiler_sha256", compiler_hash},
                {"profile", profile}, {"batch_sha256", batch_hash}, {"link_sha256", link_hash},
                {"library", "link/" + json_text(linked.at("library"))},
                {"library_sha256", digest.sha256}, {"library_size", digest.size},
                {"runtime_launch_allowed", false}};
            const auto temporary = dest / "generation.json.tmp";
            write_json(temporary, receipt);
            std::filesystem::rename(temporary, dest / "generation.json");
            return receipt;
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(dest, ignored);
            throw;
        }
    }
}
