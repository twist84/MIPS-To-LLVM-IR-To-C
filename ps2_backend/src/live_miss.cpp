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

    namespace
    {
        t_json read_known_manifest(const std::filesystem::path& path, std::string_view expected_hash,
            bool allow_legacy_order)
        {
            const auto digest = digest_regular_file(path);
            require(digest.sha256 == expected_hash && digest.size <= 256u * 1024u * 1024u,
                "known manifest digest or size differs");
            std::ifstream stream(path, std::ios::binary);
            require(static_cast<bool>(stream), "cannot open known manifest");
            std::string bytes(static_cast<std::size_t>(digest.size), '\0');
            stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            require(static_cast<bool>(stream) && stream.peek() == std::char_traits<char>::eof() &&
                !stream.bad() && hash_text(bytes) == expected_hash &&
                digest_regular_file(path).sha256 == expected_hash, "known manifest changed");
            auto data = parse_json(bytes);
            if (!data.contains("known_entries"))
            {
                // Strict parser already rejected duplicate keys and deep
                // input. Preserve original key order only in live legacy
                // translation-cache.json; sorted history lost this evidence.
                require(allow_legacy_order && data.at("schema") == "ee-translation-cache-v1" &&
                    path.filename() == "translation-cache.json", "ordered known entries required");
                const auto ordered = nlohmann::ordered_json::parse(bytes);
                const auto& raw = ordered.at("ir_hashes");
                require(raw.is_object(), "invalid legacy IR inventory");
                auto entries = t_json::array();
                for (auto it = raw.begin(); it != raw.end(); ++it)
                {
                    entries.push_back(it.key());
                }
                data["known_entries"] = entries;
            }
            return data;
        }

        struct s_known_entries
        {
            std::vector<std::uint32_t> entries;
            std::map<std::uint32_t, std::string> names;
        };

        s_known_entries validate_known_entries(const t_json& saved,
            const s_translation_sources& sources, const s_elf_mapping& mapping)
        {
            require((saved.at("schema") == "ee-translation-cache-v1" ||
                saved.at("schema") == "ps2-native-known-ir-v1") &&
                saved.at("inputs").at("ELF") == sources.guest.current.at("ELF") &&
                matching_sources(saved.at("ir_sources"), sources.guest),
                "known inventory ELF or lowering source differs");
            const auto& hashes = json_object(saved.at("ir_hashes"));
            const auto& order = json_array(saved.at("known_entries"));
            require(!hashes.empty() && order.size() == hashes.size(), "invalid ordered known inventory");
            s_known_entries result;
            auto& entries = result.entries;
            auto& names = result.names;
            std::set<std::string> unique_names;
            for (const auto& item : order)
            {
                const auto& name = json_text(item);
                const auto stem = std::string_view(name);
                require(stem.starts_with("sub_0x") && stem.ends_with(".ll") &&
                    unique_names.insert(name).second && hashes.contains(name) &&
                    valid_sha256(json_text(hashes.at(name))), "invalid known module name or digest");
                const auto split = stem.find("_0x", 6);
                require(split != stem.npos && split > 6 && split - 6 <= 8 &&
                    stem.size() > split + 6 && stem.size() - split - 6 <= 8, "invalid known module entry");
                const auto first = stem.substr(6, split - 6);
                const auto second = stem.substr(split + 3, stem.size() - split - 6);
                std::uint32_t pc{}, duplicate{};
                const auto a = std::from_chars(first.data(), first.data() + first.size(), pc, 16);
                const auto b = std::from_chars(second.data(), second.data() + second.size(), duplicate, 16);
                require(a.ec == std::errc{} && a.ptr == first.data() + first.size() &&
                    b.ec == std::errc{} && b.ptr == second.data() + second.size() &&
                    pc == duplicate && executable_pc(mapping, pc) && names.emplace(pc, name).second,
                    "invalid or duplicate known entry");
                entries.push_back(pc);
            }
            return result;
        }
    }

    s_known_ir_manifest select_known_ir_manifest(const std::filesystem::path& elf,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& canonical_manifest,
        const std::filesystem::path& history, const t_json* expected)
    {
        const auto sources = translation_sources(elf, recompiler, source, tools, false);
        const auto mapping = load_segments(read_elf_bytes(elf));
        s_known_ir_manifest selected;
        const auto inspect = [&](const std::filesystem::path& path, bool archived)
        {
            try
            {
                const auto hash = digest_regular_file(path).sha256;
                if (archived)
                {
                    require(utf8(path.filename()).ends_with("-" + hash.substr(0, 16) + ".json"),
                        "historical manifest content address differs");
                }
                const auto data = read_known_manifest(path, hash, !archived);
                if (data.at("schema") == "ee-translation-cache-v1")
                {
                    const auto profile = json_unsigned(data.at("emit_opt"));
                    require(profile <= 5u, "unknown historical profile");
                    const auto pipeline = data.value("ir_pipeline", t_json(nullptr));
                    require((profile == 4u && pipeline == "llvm-default-O2-v1") ||
                        (profile == 5u && (pipeline.is_null() || pipeline == "llvm-vu0-fmac-selective-O2-v1")) ||
                        (profile < 4u && pipeline.is_null()), "historical IR pipeline differs");
                }
                else
                {
                    require(archived && data.at("schema") == "ps2-native-known-ir-v1" &&
                        valid_sha256(json_text(data.at("map_sha256"))),
                        "invalid native inventory snapshot");
                }
                const auto known = validate_known_entries(data, sources, mapping);
                if (expected != nullptr)
                {
                    require(data.at("known_entries") == expected->at("known_entries") &&
                        data.at("ir_hashes") == expected->at("ir_hashes") &&
                        (data.at("schema") != "ps2-native-known-ir-v1" ||
                            data.at("map_sha256") == expected->at("map_sha256")),
                        "recovery candidate differs from prior map");
                }
                require(digest_regular_file(path).sha256 == hash, "known manifest changed");
                // Prefer canonical on ties, then deterministic lexical
                // history order. Do not trust filesystem timestamps.
                if (known.entries.size() > selected.entries)
                {
                    selected = {path, hash, known.entries.size()};
                }
            }
            catch (const std::exception&)
            {
                // An invalid candidate is never a reconstruction authority.
            }
        };
        if (std::filesystem::exists(canonical_manifest))
        {
            inspect(canonical_manifest, false);
        }
        const auto base = canonical_manifest.parent_path();
        const auto parent = base.parent_path();
        const auto base_name = utf8(base.filename());
        const auto inspect_root = [&](const std::filesystem::path& root)
        {
            if (std::filesystem::is_directory(root) && std::filesystem::canonical(root) == root &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(root)))
            {
                const auto path = root / "translation-cache.json";
                if (path != canonical_manifest && std::filesystem::exists(path))
                {
                    inspect(path, false);
                }
            }
        };
        constexpr std::string_view suffixes[]{"-O1", "-O2", "-O3", "-IR-O2", "-O2-native"};
        const auto inspect_profiles = [&](const std::filesystem::path& root)
        {
            inspect_root(root);
            for (const auto suffix : suffixes)
            {
                inspect_root(root / from_utf8(suffix.substr(1)));
                inspect_root(root.parent_path() / from_utf8(utf8(root.filename()) + std::string(suffix)));
            }
        };
        inspect_profiles(base);
        std::vector<std::filesystem::path> old_roots;
        for (const auto& item : std::filesystem::directory_iterator(parent))
        {
            if (utf8(item.path().filename()).starts_with(base_name + "-recovery-"))
            {
                old_roots.push_back(item.path());
            }
        }
        for (const auto& item : std::filesystem::directory_iterator(base))
        {
            if (utf8(item.path().filename()).starts_with("recovery-"))
            {
                old_roots.push_back(item.path());
            }
        }
        std::sort(old_roots.begin(), old_roots.end());
        for (const auto& root : old_roots)
        {
            inspect_profiles(root);
        }
        if (std::filesystem::exists(history) ||
            std::filesystem::is_symlink(std::filesystem::symlink_status(history)))
        {
            require(std::filesystem::is_directory(history) &&
                std::filesystem::canonical(history) == history, "redirected recovery history");
            std::vector<std::filesystem::path> candidates;
            for (const auto& item : std::filesystem::directory_iterator(history))
            {
                if (item.path().extension() == ".json")
                {
                    candidates.push_back(item.path());
                }
            }
            std::sort(candidates.begin(), candidates.end());
            for (const auto& path : candidates)
            {
                inspect(path, true);
            }
        }
        require(selected.entries != 0, "no matching ordered known-function recovery manifest");
        return selected;
    }

    t_json reconstruct_known_ir(const std::filesystem::path& elf,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& manifest,
        std::string_view manifest_sha256, const std::filesystem::path& output,
        std::uint32_t timeout_ms)
    {
        const auto executable = std::filesystem::canonical(elf);
        const auto recomp = std::filesystem::canonical(recompiler);
        const auto dest = std::filesystem::absolute(output).lexically_normal();
        require(timeout_ms > 0 && timeout_ms <= 86400000u &&
            valid_sha256(manifest_sha256) && digest_regular_file(manifest).sha256 == manifest_sha256,
            "invalid reconstruction limits or manifest digest");
        const auto saved = read_known_manifest(manifest, manifest_sha256,
            manifest.filename() == "translation-cache.json");
        const auto sources = translation_sources(executable, recomp, source, tools, false);
        const auto mapping = load_segments(read_elf_bytes(executable));
        const auto known = validate_known_entries(saved, sources, mapping);
        const auto& entries = known.entries;
        const auto& names = known.names;
        const auto& hashes = json_object(saved.at("ir_hashes"));
        const auto& order = json_array(saved.at("known_entries"));
        require(std::filesystem::is_directory(dest.parent_path()) &&
            std::filesystem::canonical(dest.parent_path()) == dest.parent_path() &&
            !std::filesystem::exists(dest) && !std::filesystem::is_symlink(std::filesystem::symlink_status(dest)),
            "known reconstruction directory must be fresh");
        require(std::filesystem::create_directory(dest), "known reconstruction destination appeared");
        const auto ir = dest / "ir";
        const auto metadata = ir / "ee_functions.json";
        const auto discovery = ir / "ee_discovery_cache.bin";
        const auto lift = [&](const std::filesystem::path& directory, std::string argument,
            const std::filesystem::path& log, bool seed)
        {
            s_process_request request;
            request.executable = recomp;
            request.working_directory = dest;
            request.log = log;
            request.arguments = {utf8(executable), utf8(directory), std::move(argument)};
            if (!seed && std::filesystem::exists(discovery))
            {
                (void)digest_regular_file(discovery);
                request.arguments.push_back("--discovery-cache=" + utf8(discovery));
            }
            request.timeout_ms = timeout_ms;
            const auto result = supervise_process(request);
            require(!result.timed_out && result.exit_code == 0, "known-entry lowering failed");
            return read_manifest(directory / "ee_functions.json");
        };
        auto merged = lift(ir, "--function=" + hex_address(entries.front()), dest / "seed.log", true);
        require(json_array(merged.at("functions")).size() == 1 &&
            address(merged.at("functions").front().at("vaddr")) == entries.front(),
            "known reconstruction seed differs");
        const auto validate_module = [&](t_json& fn, const std::filesystem::path& directory)
        {
            const auto pc = address(fn.at("vaddr"));
            const auto raw = from_utf8(json_text(fn.at("ir_path")));
            const auto path = (raw.is_absolute() ? raw : directory / raw).lexically_normal();
            const auto& name = names.at(pc);
            require(path.parent_path() == directory && utf8(path.filename()) == name &&
                digest_regular_file(path).sha256 == json_text(hashes.at(name)),
                "known IR module hash or name differs");
            fn["ir_path"] = name;
            return path;
        };
        std::set<std::uint32_t> owned, admitted;
        std::set<std::string> symbols;
        auto& seed = merged.at("functions").front();
        (void)validate_module(seed, ir);
        admitted.insert(entries.front());
        symbols.insert(json_text(seed.at("host_symbol")));
        for (const auto& block : json_array(seed.at("block_pcs")))
        {
            const auto pc = address(block);
            require(executable_pc(mapping, pc) && owned.insert(pc).second, "invalid seed block map");
        }
        require(owned.contains(entries.front()), "seed does not own requested entry");
        unsigned batch = 0;
        const auto append = [&](const std::vector<std::uint32_t>& targets,
            const std::set<std::uint32_t>& reserved)
        {
            if (targets.empty())
            {
                return;
            }
            std::string argument = "--functions=";
            for (const auto pc : targets)
            {
                if (argument.back() != '=')
                {
                    argument += ',';
                }
                argument += hex_address(pc);
            }
            const auto label = "batch-" + std::to_string(++batch);
            const auto directory = dest / label;
            const auto lowered = lift(directory, argument, dest / (label + ".log"), false);
            require(address(lowered.at("entry_point")) == address(merged.at("entry_point")),
                "known batch ELF entry differs");
            const std::set<std::uint32_t> requested(targets.begin(), targets.end());
            std::map<std::uint32_t, t_json> generated;
            for (const auto& fn : json_array(lowered.at("functions")))
            {
                const auto pc = address(fn.at("vaddr"));
                require(requested.contains(pc) && generated.emplace(pc, fn).second,
                    "unexpected or duplicate known batch entry");
            }
            for (const auto pc : targets)
            {
                const auto found = generated.find(pc);
                if (found == generated.end() || owned.contains(pc))
                {
                    require(pc != targets.front(), "first requested known entry unavailable");
                    continue;
                }
                auto fn = found->second;
                std::set<std::uint32_t> seen;
                auto blocks = t_json::array();
                for (const auto& block : json_array(fn.at("block_pcs")))
                {
                    const auto value = address(block);
                    require(executable_pc(mapping, value) && seen.insert(value).second,
                        "invalid known batch block map");
                    if (!owned.contains(value) && (!reserved.contains(value) || value == pc))
                    {
                        blocks.push_back(block);
                    }
                }
                require(seen.contains(pc) && !blocks.empty() && admitted.insert(pc).second &&
                    symbols.insert(json_text(fn.at("host_symbol"))).second, "invalid known entry ownership");
                const auto module = validate_module(fn, directory);
                const auto target = ir / module.filename();
                require(!std::filesystem::exists(target) &&
                    !std::filesystem::is_symlink(std::filesystem::symlink_status(target)),
                    "known reconstruction module collision");
                std::filesystem::rename(module, target);
                fn["block_pcs"] = blocks;
                for (const auto& block : blocks)
                {
                    owned.insert(address(block));
                }
                merged.at("functions").push_back(std::move(fn));
            }
        };
        for (std::size_t first = 1; first < entries.size(); first += 128)
        {
            std::vector<std::uint32_t> targets;
            for (std::size_t i = first; i < entries.size() && i - first < 128; ++i)
            {
                if (!owned.contains(entries[i]))
                {
                    targets.push_back(entries[i]);
                }
            }
            append(targets, {});
        }
        const auto prior = owned;
        std::set<std::uint32_t> missing;
        for (const auto pc : entries)
        {
            if (!admitted.contains(pc))
            {
                missing.insert(pc);
            }
        }
        if (!missing.empty())
        {
            for (auto& fn : merged.at("functions"))
            {
                auto blocks = t_json::array();
                for (const auto& block : json_array(fn.at("block_pcs")))
                {
                    if (!missing.contains(address(block)))
                    {
                        blocks.push_back(block);
                    }
                }
                fn["block_pcs"] = blocks;
            }
            for (const auto pc : missing)
            {
                owned.erase(pc);
            }
            for (const auto pc : entries)
            {
                if (missing.contains(pc))
                {
                    append({pc}, missing);
                }
            }
        }
        require(std::includes(owned.begin(), owned.end(), prior.begin(), prior.end()) &&
            admitted.size() == entries.size(), "known reconstruction lost coverage or entries");
        std::map<std::uint32_t, t_json> by_entry;
        for (const auto& fn : json_array(merged.at("functions")))
        {
            require(by_entry.emplace(address(fn.at("vaddr")), fn).second, "duplicate reconstructed entry");
        }
        auto ordered = t_json::array();
        for (const auto pc : entries)
        {
            ordered.push_back(by_entry.at(pc));
        }
        merged["functions"] = ordered;
        merged["function_count"] = ordered.size();
        const auto current = translation_sources(executable, recomp, source, tools, false);
        require(digest_regular_file(manifest).sha256 == manifest_sha256 &&
            current.guest.current == sources.guest.current && current.host.current == sources.host.current,
            "known reconstruction inputs changed");
        write_json(metadata, merged);
        const auto certified = certify_initial_shared_source(executable, metadata, sources);
        require(certified.at("ir_hashes") == saved.at("ir_hashes") &&
            (saved.at("schema") != "ps2-native-known-ir-v1" ||
                certified.at("map_sha256") == saved.at("map_sha256")),
            "reconstructed inventory or native map differs");
        const t_json receipt{{"schema", "ps2-native-known-ir-reconstruction-v1"},
            {"manifest_sha256", manifest_sha256}, {"known_entries", order},
            {"inputs", certified}, {"restored_explicit_entries", missing.size()},
            {"runtime_launch_allowed", false}};
        write_json(dest / "reconstruction.json", receipt);
        return receipt;
    }

    t_json reconstruct_ir_backup(const std::filesystem::path& elf,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& raw_backup,
        std::string_view inventory_sha256, std::string_view manifest_name,
        const std::filesystem::path& output, std::uint32_t timeout_ms)
    {
        const auto backup = std::filesystem::absolute(raw_backup).lexically_normal();
        const auto dest = std::filesystem::absolute(output).lexically_normal();
        const auto inventory_path = backup / "backup-inventory.json";
        require(valid_sha256(inventory_sha256) &&
            digest_regular_file(inventory_path).sha256 == inventory_sha256,
            "backup inventory identity differs");
        const auto inventory = verify_ir_backup(backup);
        const auto& files = json_object(inventory.at("files"));
        const std::string name(manifest_name);
        require(files.contains(name), "selected recovery manifest is not in backup");
        const auto relative = from_utf8(name);
        require(!relative.has_root_path() && relative == relative.lexically_normal() &&
            relative.filename() == "translation-cache.json" &&
            is_ir_backup_file(relative), "invalid backup recovery manifest path");
        const auto generic = relative.generic_u8string();
        require(std::string(generic.begin(), generic.end()) == name,
            "noncanonical backup recovery manifest path");
        const auto manifest = backup / relative;
        const auto& record = files.at(name);
        const auto& hash = json_text(record.at("sha256"));
        const auto saved = read_known_manifest(manifest, hash, true);
        require(saved.at("schema") == "ee-translation-cache-v1",
            "backup recovery requires a legacy translation receipt");
        // Do not accept stale or unsupported profile pipelines if present.
        // Older explicit known-entry receipts may omit an emission profile.
        if (saved.contains("emit_opt"))
        {
            const auto profile = json_unsigned(saved.at("emit_opt"));
            const auto pipeline = saved.value("ir_pipeline", t_json(nullptr));
            require((profile == 4u && pipeline == "llvm-default-O2-v1") ||
                (profile == 5u && (pipeline.is_null() || pipeline == "llvm-vu0-fmac-selective-O2-v1")) ||
                (profile < 4u && pipeline.is_null()), "historical IR pipeline differs");
        }
        else
        {
            require(!saved.contains("ir_pipeline") || saved.at("ir_pipeline").is_null(),
                "historical IR pipeline has no profile");
        }
        require_fresh_ir_backup_directory(dest);
        const auto outside = dest.parent_path().lexically_relative(backup);
        require(outside.empty() || *outside.begin() == "..",
            "reconstruction destination must be outside backup");
        require(digest_regular_file(inventory_path).sha256 == inventory_sha256,
            "backup inventory changed before reconstruction");
        // Re-lower from the current ELF. The backup is evidence, not a
        // replacement for the existing source or ownership admission gates.
        const auto reconstructed = reconstruct_known_ir(elf, recompiler, source, tools,
            manifest, hash, dest, timeout_ms);
        require(verify_ir_backup(backup) == inventory &&
            digest_regular_file(inventory_path).sha256 == inventory_sha256,
            "backup changed during reconstruction");
        const t_json receipt{{"schema", "ps2-native-backup-reconstruction-v1"},
            {"backup_inventory_sha256", inventory_sha256},
            {"selected_manifest", name}, {"manifest_sha256", hash},
            {"reconstruction_sha256", digest_regular_file(dest / "reconstruction.json").sha256},
            {"reconstruction", reconstructed}, {"runtime_launch_allowed", false}};
        write_json(dest / "backup-reconstruction.json", receipt);
        return receipt;
    }

    t_json stage_live_miss(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& output, std::uint32_t pc, const s_live_prefix* prefix,
        std::span<const std::uint32_t> siblings)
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
        require(siblings.size() < 128, "too many staged sibling candidates");
        std::vector<std::uint32_t> targets{pc};
        std::set<std::uint32_t> requested{pc};
        for (const auto sibling : siblings)
        {
            if (executable_pc(mapping, sibling) && !owned.contains(sibling) &&
                requested.insert(sibling).second)
            {
                targets.push_back(sibling);
            }
        }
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
        std::string entries = "--functions=";
        for (const auto target : targets)
        {
            if (target != pc)
            {
                entries += ',';
            }
            entries += hex_address(target);
        }
        request.arguments = {utf8(executable), utf8(lift), entries};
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
        require(functions.size() <= targets.size() &&
            json_unsigned(lifted.at("function_count")) == functions.size() &&
            address(lifted.at("entry_point")) == address(original.at("entry_point")),
            "cache miss function count or ELF entry differs");
        std::map<std::uint32_t, const t_json*> generated;
        std::set<std::filesystem::path> emitted_modules;
        for (const auto& fn : functions)
        {
            const auto entry = address(fn.at("vaddr"));
            require(requested.contains(entry) && generated.emplace(entry, &fn).second,
                "unexpected or duplicate lifted entry");
            const auto raw = from_utf8(json_text(fn.at("ir_path")));
            const auto module = (raw.is_absolute() ? raw : lift / raw).lexically_normal();
            const auto stem = utf8(module.stem());
            require(module.parent_path() == lift && module.extension() == ".ll" &&
                !stem.empty() && stem.size() <= 128 &&
                std::all_of(stem.begin(), stem.end(), [](char ch)
                {
                    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
                }) && emitted_modules.insert(module).second, "invalid lifted IR module name");
            (void)digest_regular_file(module);
        }
        for (const auto& item : std::filesystem::directory_iterator(lift))
        {
            if (item.path().extension() == ".ll")
            {
                require(emitted_modules.contains(item.path()), "unexpected staged IR module");
            }
        }
        auto hashes = before.at("ir_hashes");
        auto modules = t_json::array();
        auto skipped = t_json::array();
        std::size_t total_excluded = 0;
        for (const auto target : targets)
        {
            const auto found = generated.find(target);
            if (found == generated.end() || owned.contains(target))
            {
                require(target != pc, "mandatory cache miss did not produce a new entry");
                skipped.push_back(target);
                continue;
            }
            auto fn = *found->second;
            std::set<std::uint32_t> unique;
            auto blocks = t_json::array();
            std::size_t excluded = 0;
            bool valid = true;
            for (const auto& block : json_array(fn.at("block_pcs")))
            {
                const auto value = address(block);
                if (!unique.insert(value).second || !executable_pc(mapping, value))
                {
                    valid = false;
                }
                if (owned.contains(value))
                {
                    ++excluded;
                }
                else
                {
                    blocks.push_back(block);
                }
            }
            if (!valid || !unique.contains(target) || blocks.empty())
            {
                require(target != pc, "mandatory lift does not uniquely cover requested entry");
                skipped.push_back(target);
                continue;
            }
            const auto& symbol = json_text(fn.at("host_symbol"));
            require(!symbol.empty() && symbols.insert(symbol).second, "cache miss host symbol collides");
            const auto raw = from_utf8(json_text(fn.at("ir_path")));
            const auto module = (raw.is_absolute() ? raw : lift / raw).lexically_normal();
            const auto filename = utf8(module.filename());
            require(!hashes.contains(filename) &&
                !std::filesystem::exists(meta_path.parent_path() / module.filename()) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(
                    meta_path.parent_path() / module.filename())), "cache miss IR name collides");
            const auto digest = digest_regular_file(module);
            require(digest.size > 0, "empty cache miss IR");
            for (const auto& block : blocks)
            {
                owned.insert(address(block));
            }
            fn["block_pcs"] = blocks;
            fn["ir_path"] = filename;
            merged.at("functions").push_back(fn);
            hashes[filename] = digest.sha256;
            total_excluded += excluded;
            modules.push_back(t_json{{"pc", target}, {"module", "lift/" + filename},
                {"sha256", digest.sha256}, {"size", digest.size}, {"removed_overlapping_blocks", excluded}});
        }
        require(!modules.empty() && modules.front().at("pc") == pc, "missing mandatory staged entry");
        merged["function_count"] = merged.at("functions").size();
        require(identity() == before &&
            (!has_discovery || digest_regular_file(discovery).sha256 == json_text(discovery_hash)) &&
            (has_discovery || !std::filesystem::exists(discovery)), "cache miss inputs changed during lift");
        for (const auto& module : modules)
        {
            const auto digest = digest_regular_file(dest / from_utf8(json_text(module.at("module"))));
            require(digest.sha256 == json_text(module.at("sha256")) && digest.size == json_unsigned(module.at("size")),
                "staged IR changed during lift");
        }
        // The merged map references the eventual canonical IR directory,
        // not this staging directory. It is not yet a runnable metadata file.
        const auto merged_path = dest / "merged-metadata.json";
        write_json(merged_path, merged);
        const auto& first = modules.front();
        const t_json receipt{{"schema", "ps2-native-staged-miss-v1"}, {"complete", true},
            {"pc", pc}, {"base", before}, {"discovery_sha256", discovery_hash},
            {"new_module", first.at("module")}, {"new_module_sha256", first.at("sha256")},
            {"new_module_size", first.at("size")}, {"removed_overlapping_blocks", total_excluded},
            {"requested_entries", targets}, {"skipped_entries", skipped}, {"new_modules", modules},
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
