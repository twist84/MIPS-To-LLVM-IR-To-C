#include "ps2_backend/live_miss.h"
#include "ps2_backend/process.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/provenance.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <charconv>
#include <fstream>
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

        std::string utf8(const std::filesystem::path& path)
        {
            const auto value = path.u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }

        std::filesystem::path from_utf8(std::string_view text)
        {
            require(!text.empty() && text.find('\0') == text.npos, "invalid staged path");
            return std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(text.data()), text.size()));
        }

        std::uint32_t address(const t_json& value)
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
                    parsed.ptr == text.data() + text.size(), "invalid guest address");
            }
            else
            {
                result = json_unsigned(value);
            }
            require(result <= std::numeric_limits<std::uint32_t>::max(), "guest address exceeds uint32");
            return static_cast<std::uint32_t>(result);
        }

        std::string hex_address(std::uint32_t pc)
        {
            constexpr char digits[] = "0123456789abcdef";
            std::string result = "0x";
            for (int shift = 28; shift >= 0; shift -= 4)
            {
                result.push_back(digits[(pc >> shift) & 15u]);
            }
            return result;
        }

        bool executable_pc(const s_elf_mapping& mapping, std::uint32_t pc)
        {
            // Require a complete aligned instruction backed by executable
            // ELF bytes; zero-fill and ambiguous overlapping mappings fail.
            std::size_t owners = 0;
            bool executable = false;
            for (const auto& segment : mapping.segments)
            {
                const auto end = static_cast<std::uint64_t>(pc) + 4;
                if (pc >= segment.address && end <=
                    static_cast<std::uint64_t>(segment.address) + segment.memsz)
                {
                    ++owners;
                    executable = (segment.flags & 1u) != 0 &&
                        end <= static_cast<std::uint64_t>(segment.address) + segment.filesz;
                }
            }
            return pc != 0 && (pc & 3u) == 0 && owners == 1 && executable;
        }

        std::string hash_text(std::string_view value)
        {
            c_sha256 hash;
            hash.update(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(value.data()), value.size()));
            return hash.finish();
        }

        void write_json(const std::filesystem::path& path, const t_json& value)
        {
            std::ofstream stream(path, std::ios::binary);
            stream << value.dump(2) << '\n';
            stream.close();
            require(static_cast<bool>(stream), "staged append write failed");
        }
    }

    t_json verify_live_prefix(const s_live_prefix& prefix, const t_json& baseline)
    {
        const auto meta_hash = digest_regular_file(prefix.metadata).sha256;
        const auto meta = read_manifest(prefix.metadata);
        const auto& functions = json_array(meta.at("functions"));
        require(prefix.inputs.at("metadata_sha256") == meta_hash &&
            prefix.inputs.at("map_sha256") == hash_text(canonical_json(meta)) &&
            functions.size() == prefix.paths.size() &&
            functions.size() == prefix.inputs.at("ir_hashes").size() &&
            json_unsigned(meta.at("function_count")) == functions.size(),
            "live prefix metadata differs");
        auto identity = baseline;
        identity["metadata_sha256"] = meta_hash;
        identity["map_sha256"] = prefix.inputs.at("map_sha256");
        identity["ir_hashes"] = prefix.inputs.at("ir_hashes");
        require(identity == prefix.inputs, "live prefix source identity differs");
        for (const auto& [name, hash] : json_object(baseline.at("ir_hashes")))
        {
            require(identity.at("ir_hashes").at(name) == hash, "live prefix lost baseline IR");
        }
        std::set<std::string> names;
        for (const auto& fn : functions)
        {
            const auto& name = json_text(fn.at("ir_path"));
            const auto leaf = from_utf8(name);
            require(leaf == leaf.filename() && leaf.extension() == ".ll" &&
                names.insert(name).second, "invalid live prefix module name");
            const auto& path = prefix.paths.at(name);
            require(path.is_absolute() && path.filename() == leaf &&
                identity.at("ir_hashes").at(name) == digest_regular_file(path).sha256,
                "live prefix IR differs");
        }
        require(digest_regular_file(prefix.metadata).sha256 == meta_hash, "live prefix map changed");
        return identity;
    }

    t_json stage_live_miss(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& output, std::uint32_t pc, const s_live_prefix* prefix)
    {
        const auto executable = std::filesystem::absolute(elf).lexically_normal();
        const auto meta_path = std::filesystem::absolute(metadata).lexically_normal();
        const auto recomp = std::filesystem::absolute(recompiler).lexically_normal();
        const auto dest = std::filesystem::absolute(output).lexically_normal();
        const auto identity = [&]()
        {
            const auto baseline = verify_shared_source(executable, meta_path,
                translation_sources(executable, recomp, source, tools, false));
            return prefix == nullptr ? baseline : verify_live_prefix(*prefix, baseline);
        };
        const auto before = identity();
        const auto mapping = load_segments(read_elf_bytes(executable));
        require(executable_pc(mapping, pc), "cache miss is not a file-backed executable PC");
        auto merged = read_manifest(prefix == nullptr ? meta_path : prefix->metadata);
        const auto original = merged;
        std::set<std::uint32_t> owned;
        std::set<std::string> symbols;
        for (const auto& fn : json_array(merged.at("functions")))
        {
            require(symbols.insert(json_text(fn.at("host_symbol"))).second, "duplicate baseline host symbol");
            for (const auto& block : json_array(fn.at("block_pcs")))
            {
                owned.insert(address(block));
            }
        }
        require(!owned.contains(pc), "cache miss PC already owned");
        const auto discovery = meta_path.parent_path() / "ee_discovery_cache.bin";
        const bool has_discovery = std::filesystem::exists(discovery) ||
            std::filesystem::is_symlink(std::filesystem::symlink_status(discovery));
        const auto discovery_hash = has_discovery ? t_json(digest_regular_file(discovery).sha256) :
            t_json(nullptr);
        require(std::filesystem::is_directory(dest.parent_path()) &&
            std::filesystem::canonical(dest.parent_path()) == dest.parent_path() &&
            !std::filesystem::exists(dest) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(dest)),
            "cache miss staging directory must be fresh");
        require(std::filesystem::create_directory(dest), "cache miss staging directory appeared");
        // Keep failed lift diagnostics, but never write a completion receipt
        // unless the entire append validates.
        const auto lift = dest / "lift";
        s_process_request request;
        request.executable = recomp;
        request.working_directory = dest;
        request.log = dest / "recompiler.log";
        request.arguments = {utf8(executable), utf8(lift), "--functions=" + hex_address(pc)};
        if (has_discovery)
        {
            request.arguments.push_back("--discovery-cache=" + utf8(discovery));
        }
        request.timeout_ms = 600000;
        const auto result = supervise_process(request);
        require(!result.timed_out && result.exit_code == 0, "cache miss recompiler failed");
        const auto lifted_path = lift / "ee_functions.json";
        const auto lifted = read_manifest(lifted_path);
        const auto& functions = json_array(lifted.at("functions"));
        require(functions.size() == 1 && json_unsigned(lifted.at("function_count")) == 1,
            "cache miss did not produce exactly one function");
        auto fn = functions.front();
        require(address(fn.at("vaddr")) == pc &&
            address(lifted.at("entry_point")) == address(original.at("entry_point")),
            "cache miss function or ELF entry differs");
        const auto& symbol = json_text(fn.at("host_symbol"));
        require(!symbol.empty() && !symbols.contains(symbol), "cache miss host symbol collides");
        const auto raw = from_utf8(json_text(fn.at("ir_path")));
        const auto module = (raw.is_absolute() ? raw : lift / raw).lexically_normal();
        const auto filename = utf8(module.filename());
        const auto stem = utf8(module.stem());
        require(module.parent_path() == lift && module.extension() == ".ll" &&
            !stem.empty() && stem.size() <= 128 &&
            std::all_of(stem.begin(), stem.end(), [](char ch)
            {
                return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                    (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
            }) && !before.at("ir_hashes").contains(filename) &&
            !std::filesystem::exists(meta_path.parent_path() / module.filename()),
            "cache miss IR path or name collides");
        const auto digest = digest_regular_file(module);
        require(digest.size > 0, "empty cache miss IR");
        for (const auto& item : std::filesystem::directory_iterator(lift))
        {
            if (item.path().extension() == ".ll")
            {
                require(item.path() == module, "unexpected staged IR module");
            }
        }
        std::set<std::uint32_t> unique;
        auto blocks = t_json::array();
        std::size_t excluded = 0;
        for (const auto& block : json_array(fn.at("block_pcs")))
        {
            const auto value = address(block);
            require(unique.insert(value).second && executable_pc(mapping, value),
                "invalid or duplicate lifted block PC");
            if (owned.contains(value))
            {
                ++excluded;
            }
            else
            {
                blocks.push_back(block);
            }
        }
        require(unique.contains(pc) && !blocks.empty(), "lift does not cover requested entry");
        fn["block_pcs"] = blocks;
        fn["ir_path"] = filename;
        merged.at("functions").push_back(fn);
        merged["function_count"] = merged.at("functions").size();
        auto hashes = before.at("ir_hashes");
        hashes[filename] = digest.sha256;
        require(identity() == before &&
            (!has_discovery || digest_regular_file(discovery).sha256 == json_text(discovery_hash)) &&
            (has_discovery || !std::filesystem::exists(discovery)) &&
            digest_regular_file(module).sha256 == digest.sha256, "cache miss inputs changed during lift");
        // The merged map references the eventual canonical IR directory,
        // not this staging directory. It is not yet a runnable metadata file.
        const auto merged_path = dest / "merged-metadata.json";
        write_json(merged_path, merged);
        const t_json receipt{{"schema", "ps2-native-staged-miss-v1"}, {"complete", true},
            {"pc", pc}, {"base", before}, {"discovery_sha256", discovery_hash},
            {"new_module", "lift/" + filename}, {"new_module_sha256", digest.sha256},
            {"new_module_size", digest.size}, {"removed_overlapping_blocks", excluded},
            {"merged_metadata_sha256", digest_regular_file(merged_path).sha256},
            {"merged_map_sha256", hash_text(canonical_json(merged))},
            {"ir_hashes", hashes}, {"function_count", merged.at("function_count")},
            {"runtime_launch_allowed", false}};
        const auto temporary = dest / "staged-miss.json.tmp";
        write_json(temporary, receipt);
        std::filesystem::rename(temporary, dest / "staged-miss.json");
        return receipt;
    }
}
