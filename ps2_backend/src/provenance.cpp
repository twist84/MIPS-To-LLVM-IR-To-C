#include "backend_digest_detail.h"
#include "backend_path_detail.h"
#include "backend_detail.h"
#include "ps2_backend/provenance.h"
#include "ps2_backend/sha256.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/layout.h"
#include <charconv>
#include <limits>

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace ps2_backend
{
    namespace
    {
        using ps2_backend::backend_detail::require;

        std::string hash_text(std::string_view text)
        {
            return backend_detail::sha256_text(text);
        }

        std::string utf8(const std::filesystem::path& path)
        {
            return backend_detail::generic_path_utf8(path);
        }

        void fingerprint(s_fingerprints& result, const std::string& name,
                         const std::filesystem::path& path, bool binary = false)
        {
            const auto before = digest_regular_file(path);
            if (binary)
            {
                result.current[name] = before.sha256;
                return;
            }
            require(before.size <= 64u * 1024u * 1024u, "source exceeds 64 MiB limit");
            std::ifstream stream(path, std::ios::binary);
            require(static_cast<bool>(stream), "cannot open source input");
            std::string raw(static_cast<std::size_t>(before.size), '\0');
            stream.read(raw.data(), static_cast<std::streamsize>(raw.size()));
            require(static_cast<bool>(stream) && stream.peek() == std::char_traits<char>::eof() &&
                !stream.bad() && hash_text(raw) == before.sha256 &&
                digest_regular_file(path).sha256 == before.sha256, "source changed during fingerprint");
            std::string normalized;
            normalized.reserve(raw.size());
            bool ambiguous = false;
            for (std::size_t i = 0; i < raw.size(); ++i)
            {
                if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n')
                {
                    continue;
                }
                if (raw[i] == '\r' || raw[i] == '\0')
                {
                    ambiguous = true;
                }
                normalized.push_back(raw[i]);
            }
            if (ambiguous)
            {
                result.current[name] = before.sha256;
                return;
            }
            const auto canonical = hash_text(normalized);
            std::string crlf;
            crlf.reserve(normalized.size());
            for (char ch : normalized)
            {
                if (ch == '\n')
                {
                    crlf.push_back('\r');
                }
                crlf.push_back(ch);
            }
            result.current[name] = "text-lf-v1:" + canonical;
            result.legacy[name] = {before.sha256, canonical, hash_text(crlf)};
        }

        void fingerprint_tree(s_fingerprints& result, const std::filesystem::path& source,
                              std::string_view directory, bool guest)
        {
            const auto root = source / directory;
            if (!std::filesystem::exists(root))
            {
                return;
            }
            require(std::filesystem::is_directory(root), "invalid source directory");
            for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
            {
                require(!entry.is_symlink(), "redirected source tree entry");
                if (!entry.is_regular_file())
                {
                    continue;
                }
                const auto extension = entry.path().extension();
                if (extension != ".h" && extension != ".hpp" && extension != ".cpp")
                {
                    continue;
                }
                if (guest && directory == "src/ee" && extension == ".cpp")
                {
                    const auto name = entry.path().filename();
                    if (name != "decoder.cpp" && name != "opcode_tables.cpp" &&
                        name != "function_analyzer.cpp" && name != "ee_recomp.cpp")
                    {
                        continue;
                    }
                }
                fingerprint(result, utf8(entry.path().lexically_relative(source)), entry.path());
            }
        }

        t_options hash_ir(const std::filesystem::path& metadata, const t_json& meta,
            c_incremental_inventory* inventory = nullptr, const t_json* expected = nullptr)
        {
            const auto directory = std::filesystem::absolute(metadata).lexically_normal().parent_path();
            const auto& functions = json_array(meta.at("functions"));
            require(!functions.empty(), "translation has no function inventory");
            if (meta.contains("function_count"))
            {
                require(json_unsigned(meta.at("function_count")) == functions.size(),
                    "function inventory count mismatch");
            }
            t_options hashes;
            std::vector<std::filesystem::path> modules;
            modules.reserve(functions.size());
            for (const auto& function : functions)
            {
                const auto& name = json_text(function.at("ir_path"));
                const auto path = backend_detail::path_from_utf8(name);
                // Canonical cache metadata is manifest-relative. Accept legacy
                // absolute paths only when they are owned by this directory.
                const auto module = path.is_absolute() ? path.lexically_normal() :
                    (directory / path).lexically_normal();
                require(module.parent_path() == directory && module.extension() == ".ll" &&
                    !name.empty() && name.find('\0') == name.npos, "unexpected IR module path");
                const auto filename = utf8(module.filename());
                require(!hashes.contains(filename), "duplicate cached IR filename");
                hashes.emplace(filename, std::string{});
                modules.push_back(module);
            }
            std::vector<s_file_digest> digests;
            if (inventory)
            {
                require(expected && json_object(*expected).size() == modules.size(),
                    "incremental IR inventory differs");
                std::vector<s_expected_file> files;
                files.reserve(modules.size());
                for (const auto& module : modules)
                {
                    files.push_back({module, json_text(expected->at(utf8(module.filename())))});
                }
                digests = inventory->verify(files).digests;
            }
            else
            {
                digests = digest_regular_files(modules);
            }
            for (std::size_t i = 0; i < modules.size(); ++i)
            {
                hashes.at(utf8(modules[i].filename())) = digests[i].sha256;
            }
            for (const auto& entry : std::filesystem::directory_iterator(directory))
            {
                if (entry.path().extension() == ".ll")
                {
                    require(hashes.contains(utf8(entry.path().filename())), "unowned IR module");
                }
            }
            return hashes;
        }
    }

    s_translation_sources translation_sources(const std::filesystem::path& elf,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, bool certificates)
    {
        s_translation_sources result;
        fingerprint(result.host, "ELF", elf, true);
        result.guest.current.emplace("ELF", result.host.current.at("ELF"));
        fingerprint(result.host, "ee_recomp", recompiler, true);
        // A policy-enabled source tree can produce different guest IR
        // from the same checked-out sources. Until the executable policy
        // handshake is integrated, bind the exact translator binary.
        // Preserve legacy strict-only source identities before that pin.
        if (std::filesystem::exists(source / "include/ee/ee_fmac_policy.h"))
        {
            result.guest.current["arithmetic_translator_sha256"] =
                result.host.current.at("ee_recomp");
        }
        for (const char* name : {"run_game.py", "verify_ir.py", "shared_ee_ir.py",
                                "link_native_objects.py", "native_alu_certificate.py"})
        {
            fingerprint(result.host, "tools/" + std::string(name), tools / name);
        }
        for (const char* name : {"src/ee/ee_dispatcher.cpp", "src/ee/recompiled_functions.cpp"})
        {
            fingerprint(result.host, name, source / name);
        }
        for (const char* directory : {"include/ee", "src/runtime"})
        {
            fingerprint_tree(result.host, source, directory, false);
        }
        for (const char* directory : {"include/ee", "src/ee", "src/elf", "src/lift",
                                      "src/llvm", "src/architecture"})
        {
            fingerprint_tree(result.guest, source, directory, true);
        }
        for (const char* name : {"src/runtime/ee_vu_fmac4_ir.h", "src/tools/ee_recomp_main.cpp"})
        {
            fingerprint(result.guest, name, source / name);
        }
        result.host.current["native_alu_certificate_mode"] = hash_text(certificates ? "1" : "0");
        require(digest_regular_file(elf).sha256 == result.host.current.at("ELF"),
            "ELF changed during source scan");
        return result;
    }

    bool matching_sources(const t_json& saved, const s_fingerprints& current)
    {
        if (!saved.is_object() || saved.size() != current.current.size())
        {
            return false;
        }
        for (const auto& [name, hash] : current.current)
        {
            if (!saved.contains(name) || !saved.at(name).is_string())
            {
                return false;
            }
            const auto& recorded = json_text(saved.at(name));
            const auto legacy = current.legacy.find(name);
            if (recorded != hash && (legacy == current.legacy.end() || !legacy->second.contains(recorded)))
            {
                return false;
            }
        }
        return true;
    }

    t_json verify_shared_source(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const s_translation_sources& sources,
        c_incremental_inventory* inventory, const t_json* generation_inputs)
    {
        const auto executable = std::filesystem::canonical(elf);
        const auto path = std::filesystem::absolute(metadata).lexically_normal();
        const auto meta_hash = digest_regular_file(path).sha256;
        auto meta = read_manifest(path);
        require(meta.at("path_format") == "manifest-relative-v1", "canonical shared metadata required");
        const auto& elf_name = json_text(meta.at("elf"));
        require(!elf_name.empty() && elf_name.find('\0') == elf_name.npos, "invalid metadata ELF path");
        const auto relative = backend_detail::path_from_utf8(elf_name);
        require(std::filesystem::canonical(path.parent_path() / relative) == executable,
            "metadata refers to a different ELF");
        const auto identity = game_identity(executable);
        require(identity.sha256 == sources.guest.current.at("ELF") &&
            identity.sha256 == sources.host.current.at("ELF"), "ELF source identity differs");
        const auto bytes = read_elf_bytes(executable);
        (void)load_segments(bytes);
        const auto entry = static_cast<std::uint32_t>(bytes[24]) |
            (static_cast<std::uint32_t>(bytes[25]) << 8) |
            (static_cast<std::uint32_t>(bytes[26]) << 16) |
            (static_cast<std::uint32_t>(bytes[27]) << 24);
        const auto parse_pc = [](const t_json& value)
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
                    parsed.ptr == text.data() + text.size(), "invalid guest PC");
            }
            else
            {
                result = json_unsigned(value);
            }
            require(result <= std::numeric_limits<std::uint32_t>::max(), "guest PC out of range");
            return static_cast<std::uint32_t>(result);
        };
        require(parse_pc(meta.at("entry_point")) == entry, "metadata entry differs from ELF");
        const auto provenance = path.parent_path() / ".shared-ir-provenance.json";
        const auto provenance_hash = digest_regular_file(provenance).sha256;
        const auto state = read_manifest(provenance);
        // The sealed proof store is not an authority for expected hashes.
        // Bind current metadata and provenance to the independently read
        // generation receipt before passing its expected IR digest map.
        require(!inventory || (generation_inputs &&
            generation_inputs->at("metadata_sha256") == meta_hash &&
            generation_inputs->at("provenance_sha256") == provenance_hash &&
            generation_inputs->at("ir_hashes") == state.at("ir_hashes")),
            "incremental generation source identity differs");
        const auto hashes = hash_ir(path, meta, inventory,
            inventory ? &generation_inputs->at("ir_hashes") : nullptr);
        auto& functions = meta.at("functions");
        require(json_unsigned(meta.at("function_count")) == functions.size(), "function count differs");
        bool covered = false;
        for (auto& fn : functions)
        {
            // Canonical shared provenance uses local basenames only.
            const auto& name = json_text(fn.at("ir_path"));
            require(hashes.contains(name), "noncanonical shared IR path");
            for (const auto& pc : json_array(fn.at("block_pcs")))
            {
                covered = covered || parse_pc(pc) == entry;
            }
        }
        require(covered, "ELF entry has no dispatch owner");
        const auto map_hash = hash_text(canonical_json(meta));
        const auto& history = state.at("history").at(meta_hash);
        require(state.at("schema") == "ee-shared-ir-v1" &&
            matching_sources(state.at("ir_sources"), sources.guest) &&
            state.at("metadata_sha256") == meta_hash &&
            state.at("ir_hashes") == t_json(hashes) &&
            json_unsigned(history.at("count")) == functions.size() &&
            history.at("map") == map_hash, "shared EE IR provenance or history differs");
        require(digest_regular_file(path).sha256 == meta_hash &&
            digest_regular_file(provenance).sha256 == provenance_hash &&
            digest_regular_file(executable).sha256 == identity.sha256,
            "shared source changed during verification");
        t_json receipt{{"elf_key", identity.key}, {"elf_identity", parse_json(identity_json(identity))},
            {"metadata_sha256", meta_hash}, {"provenance_sha256", provenance_hash},
            {"map_sha256", map_hash}, {"ir_hashes", hashes},
            {"guest_sources", sources.guest.current}, {"host_sources", sources.host.current},
            {"entry_point", entry}};
        if (sources.guest.current.contains("arithmetic_translator_sha256"))
        {
            const auto& policy = json_text(meta.at("arithmetic_policy"));
            require(policy == "strict-booth-v1" ||
                policy == "full-significand-native-root-conversion-add-mac-v5",
                "unsupported EE arithmetic policy");
            receipt["arithmetic_policy"] = policy;
        }
        return receipt;
    }

    t_json certify_initial_shared_source(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const s_translation_sources& sources)
    {
        const auto directory = metadata.parent_path();
        require(std::filesystem::canonical(directory) == directory, "redirected initial IR directory");
        const auto provenance = directory / ".shared-ir-provenance.json";
        require(!std::filesystem::exists(provenance) &&
            !std::filesystem::is_symlink(std::filesystem::symlink_status(provenance)),
            "initial IR provenance already exists");
        auto meta = read_manifest(metadata);
        const auto hashes = hash_ir(metadata, meta);
        auto& functions = meta.at("functions");
        require(json_unsigned(meta.at("function_count")) == functions.size(),
            "initial IR function count differs");
        for (auto& fn : functions)
        {
            const auto& name = json_text(fn.at("ir_path"));
            const auto path = backend_detail::path_from_utf8(name);
            const auto filename = utf8(path.filename());
            require(hashes.contains(filename), "initial IR ownership differs");
            fn["ir_path"] = filename;
        }
        // The private directory and final ir directory are siblings, so
        // this relative ELF location survives atomic directory publication.
        const auto absolute_elf = std::filesystem::canonical(elf);
        const auto relative = absolute_elf.lexically_relative(directory);
        meta["elf"] = utf8(relative.empty() ? absolute_elf : relative);
        meta["path_format"] = "manifest-relative-v1";
        const auto write = [](const std::filesystem::path& path, const t_json& data)
        {
            auto temporary = path;
            temporary += ".native-initial.tmp";
            require(!std::filesystem::exists(temporary) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(temporary)),
                "initial IR receipt staging exists");
            std::ofstream stream(temporary, std::ios::binary);
            stream << data.dump(2) << '\n';
            stream.close();
            require(static_cast<bool>(stream), "initial IR receipt write failed");
            // Private output: remove only the recompiler's own metadata.
            if (std::filesystem::exists(path))
            {
                (void)digest_regular_file(path);
                require(std::filesystem::remove(path), "cannot normalize private metadata");
            }
            std::filesystem::rename(temporary, path);
        };
        write(metadata, meta);
        const auto hash = digest_regular_file(metadata).sha256;
        const t_json history{{hash, t_json{{"count", functions.size()}, {"map", hash_text(canonical_json(meta))}}}};
        const t_json state{{"schema", "ee-shared-ir-v1"}, {"ir_sources", sources.guest.current},
            {"metadata_sha256", hash}, {"ir_hashes", hashes}, {"history", history}};
        write(provenance, state);
        return verify_shared_source(elf, metadata, sources);
    }

    t_json verify_translation_cache(const std::filesystem::path& cache,
        const std::filesystem::path& metadata, const std::filesystem::path& library,
        const s_translation_sources& sources, unsigned profile)
    {
        require(profile <= 4, "profile 5 requires native CPU target detection");
        const auto snapshot_hash = digest_regular_file(cache).sha256;
        const auto snapshot = read_manifest(cache);
        const auto meta_hash = digest_regular_file(metadata).sha256;
        const auto lib_hash = digest_regular_file(library).sha256;
        const t_json pipeline = profile == 4 ? t_json("llvm-default-O2-v1") : t_json(nullptr);
        require(snapshot.at("schema") == "ee-translation-cache-v1" &&
            matching_sources(snapshot.at("inputs"), sources.host) &&
            json_unsigned(snapshot.at("emit_opt")) == profile &&
            snapshot.value("ir_pipeline", t_json(nullptr)) == pipeline &&
            snapshot.value("native_target", t_json(nullptr)).is_null() &&
            snapshot.at("metadata_sha256") == meta_hash &&
            snapshot.at("library_sha256") == lib_hash, "stale or incompatible native translation");
        const auto provenance = metadata.parent_path() / ".shared-ir-provenance.json";
        const bool shared = std::filesystem::exists(provenance) ||
            std::filesystem::is_symlink(std::filesystem::symlink_status(provenance));
        const auto hashes = hash_ir(metadata, read_manifest(metadata));
        require(snapshot.at("ir_hashes") == t_json(hashes), "translation IR hashes differ");
        if (shared)
        {
            const auto state_hash = digest_regular_file(provenance).sha256;
            const auto state = read_manifest(provenance);
            require(state.at("schema") == "ee-shared-ir-v1" &&
                matching_sources(snapshot.at("ir_sources"), sources.guest) &&
                matching_sources(state.at("ir_sources"), sources.guest) &&
                state.at("metadata_sha256") == meta_hash &&
                state.at("ir_hashes") == t_json(hashes), "shared EE IR provenance differs");
            require(digest_regular_file(provenance).sha256 == state_hash, "shared provenance changed");
        }
        else if (snapshot.contains("ir_sources") && !snapshot.at("ir_sources").is_null())
        {
            require(matching_sources(snapshot.at("ir_sources"), sources.guest), "guest source inputs differ");
        }
        require(digest_regular_file(cache).sha256 == snapshot_hash &&
            digest_regular_file(metadata).sha256 == meta_hash &&
            digest_regular_file(library).sha256 == lib_hash, "translation inputs changed during verification");
        return t_json{{"metadata_sha256", meta_hash}, {"library_sha256", lib_hash},
            {"ir_modules", hashes.size()}, {"shared_ir", shared}, {"emit_opt", profile},
            {"runtime_launch_allowed", false}};
    }
}
