#include "ps2_backend/append_publication.h"
#include "ps2_backend/provenance.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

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
            const auto value = path.generic_u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }

        std::filesystem::path module_name(std::string_view name)
        {
            require(name.size() > 3 && name.size() <= 131 && name.ends_with(".ll") &&
                std::all_of(name.begin(), name.end() - 3, [](char ch)
                {
                    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
                }), "invalid append module name");
            return std::filesystem::path(std::string(name));
        }

        std::string map_digest(const t_json& meta)
        {
            const auto data = canonical_json(meta);
            c_sha256 hash;
            hash.update(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(data.data()), data.size()));
            return hash.finish();
        }

        bool present(const std::filesystem::path& path)
        {
            return std::filesystem::exists(path) ||
                std::filesystem::is_symlink(std::filesystem::symlink_status(path));
        }

        void copy_verified(const std::filesystem::path& source, const std::filesystem::path& dest,
                           const std::string& hash)
        {
            require(digest_regular_file(source).sha256 == hash && !present(dest),
                "append copy source differs or destination exists");
            require(std::filesystem::copy_file(source, dest) &&
                digest_regular_file(dest).sha256 == hash, "append copy verification failed");
        }

        void write_json(const std::filesystem::path& path, const t_json& value)
        {
            require(!present(path), "append journal file exists");
            std::ofstream stream(path, std::ios::binary);
            stream << value.dump(2) << '\n';
            stream.close();
            require(static_cast<bool>(stream), "append journal write failed");
        }

        void replace(const std::filesystem::path& source, const std::filesystem::path& dest)
        {
#ifdef _WIN32
            require(MoveFileExW(source.c_str(), dest.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0, "append rename failed");
#else
            std::filesystem::rename(source, dest);
#endif
        }

        std::filesystem::path journal_path(const std::filesystem::path& meta)
        {
            require(meta.filename() == "ee_functions.json" && meta.parent_path().filename() == "ir" &&
                std::filesystem::canonical(meta.parent_path()) == meta.parent_path(),
                "append requires canonical shared metadata");
            return meta.parent_path().parent_path() / ".native-append";
        }

        void check_prefix(const t_json& before, const t_json& after,
                          const t_json& old_hashes, const t_json& new_hashes)
        {
            const auto& old = json_array(before.at("functions"));
            const auto& next = json_array(after.at("functions"));
            require(!old.empty() && next.size() > old.size() && next.size() - old.size() <= 128 &&
                old.size() == old_hashes.size() && next.size() == new_hashes.size() &&
                json_unsigned(before.at("function_count")) == old.size() &&
                json_unsigned(after.at("function_count")) == next.size() &&
                std::equal(old.begin(), old.end(), next.begin()), "append map prefix differs");
            auto prefix = after;
            prefix["functions"] = before.at("functions");
            prefix["function_count"] = before.at("function_count");
            require(prefix == before, "append changed metadata outside function suffix");
            std::set<std::string> names;
            for (const auto& fn : next)
            {
                const auto& name = json_text(fn.at("ir_path"));
                (void)module_name(name);
                require(names.insert(name).second && valid_sha256(json_text(new_hashes.at(name))),
                    "invalid appended inventory");
            }
            for (const auto& fn : old)
            {
                const auto& name = json_text(fn.at("ir_path"));
                require(old_hashes.at(name) == new_hashes.at(name), "append changed baseline IR hash");
            }
        }

        // The journal is complete before any authoritative file is touched.
        // On restart each live file must be either the exact old or exact
        // new version. Unknown bytes are never overwritten.
        void install_file(const std::filesystem::path& journal,
                          const std::filesystem::path& staged, const std::filesystem::path& target,
                          const std::string& hash)
        {
            if (present(target) && digest_regular_file(target).sha256 == hash)
            {
                return;
            }
            const auto temporary = journal / "install.tmp";
            if (present(temporary))
            {
                (void)digest_regular_file(temporary);
                std::filesystem::remove(temporary);
            }
            copy_verified(staged, temporary, hash);
            replace(temporary, target);
            require(digest_regular_file(target).sha256 == hash, "installed append digest differs");
        }
    }

    t_json recover_live_append(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        std::string_view journal_sha256)
    {
        const auto meta = std::filesystem::absolute(metadata).lexically_normal();
        const auto journal = journal_path(meta);
        const auto marker = journal / "journal.json";
        require(valid_sha256(journal_sha256) &&
            digest_regular_file(marker).sha256 == journal_sha256, "append journal digest differs");
        const auto plan = read_manifest(marker);
        require(plan.at("schema") == "ps2-native-append-journal-v1" &&
            json_boolean(plan.at("complete")) && plan.at("metadata") == utf8(meta),
            "invalid append journal identity");
        const auto sources = translation_sources(elf, recompiler, source, tools, false);
        require(plan.at("guest_sources") == t_json(sources.guest.current) &&
            plan.at("host_sources") == t_json(sources.host.current), "append sources changed");
        const auto provenance = meta.parent_path() / ".shared-ir-provenance.json";
        const auto old_meta = journal / "old-metadata.json";
        const auto new_meta = journal / "new-metadata.json";
        const auto old_prov = journal / "old-provenance.json";
        const auto new_prov = journal / "new-provenance.json";
        for (const auto& [file, key] : std::array<std::pair<std::filesystem::path, const char*>, 4>{{
            {old_meta, "old_metadata_sha256"}, {new_meta, "new_metadata_sha256"},
            {old_prov, "old_provenance_sha256"}, {new_prov, "new_provenance_sha256"}}})
        {
            require(plan.at(key) == digest_regular_file(file).sha256, "append journal snapshot differs");
        }
        const auto before = read_manifest(old_meta);
        const auto after = read_manifest(new_meta);
        const auto old_state = read_manifest(old_prov);
        const auto new_state = read_manifest(new_prov);
        const auto& old_hashes = old_state.at("ir_hashes");
        const auto& new_hashes = new_state.at("ir_hashes");
        check_prefix(before, after, old_hashes, new_hashes);
        require(old_state.at("schema") == "ee-shared-ir-v1" &&
            matching_sources(old_state.at("ir_sources"), sources.guest) &&
            old_state.at("metadata_sha256") == plan.at("old_metadata_sha256") &&
            old_state.at("history").at(json_text(plan.at("old_metadata_sha256"))) ==
                t_json{{"count", before.at("function_count")}, {"map", map_digest(before)}},
            "append old provenance differs");
        auto expected = old_state;
        if (expected.at("ir_sources") != t_json(sources.guest.current))
        {
            if (!expected.contains("source_fingerprint_migrations"))
            {
                expected["source_fingerprint_migrations"] = t_json::array();
            }
            expected.at("source_fingerprint_migrations").push_back(expected.at("ir_sources"));
        }
        expected["ir_sources"] = sources.guest.current;
        expected["metadata_sha256"] = plan.at("new_metadata_sha256");
        expected["ir_hashes"] = new_hashes;
        expected["history"][json_text(plan.at("new_metadata_sha256"))] =
            t_json{{"count", after.at("function_count")}, {"map", map_digest(after)}};
        require(expected == new_state, "append new provenance differs");
        const auto current_meta = digest_regular_file(meta).sha256;
        const auto current_prov = digest_regular_file(provenance).sha256;
        require((plan.at("old_metadata_sha256") == current_meta || plan.at("new_metadata_sha256") == current_meta) &&
            (plan.at("old_provenance_sha256") == current_prov || plan.at("new_provenance_sha256") == current_prov),
            "append current map or provenance is not a journal state");
        for (const auto& [name, hash] : json_object(new_hashes))
        {
            const auto leaf = module_name(name);
            const auto target = meta.parent_path() / leaf;
            if (old_hashes.contains(name))
            {
                require(hash == digest_regular_file(target).sha256, "baseline IR changed");
            }
            else
            {
                require(hash == digest_regular_file(journal / "modules" / leaf).sha256,
                    "journal module differs");
                require(!present(target) || hash == digest_regular_file(target).sha256,
                    "append destination has unexpected bytes");
            }
        }
        for (const auto& entry : std::filesystem::directory_iterator(meta.parent_path()))
        {
            if (entry.path().extension() == ".ll")
            {
                require(new_hashes.contains(utf8(entry.path().filename())), "unexpected IR in append directory");
            }
        }
        require(digest_regular_file(marker).sha256 == journal_sha256, "append journal changed");
        for (const auto& [name, hash] : json_object(new_hashes))
        {
            if (!old_hashes.contains(name))
            {
                const auto leaf = module_name(name);
                install_file(journal, journal / "modules" / leaf, meta.parent_path() / leaf, json_text(hash));
            }
        }
        install_file(journal, new_meta, meta, json_text(plan.at("new_metadata_sha256")));
        install_file(journal, new_prov, provenance, json_text(plan.at("new_provenance_sha256")));
        const auto current = verify_shared_source(elf, meta, translation_sources(elf, recompiler, source, tools, false));
        require(current.at("metadata_sha256") == plan.at("new_metadata_sha256") &&
            current.at("provenance_sha256") == plan.at("new_provenance_sha256") &&
            current.at("ir_hashes") == new_hashes, "published append verification failed");
        // Retire atomically before best-effort cleanup. A crash during
        // cleanup cannot make the completed transaction appear pending.
        const auto retired = journal.parent_path() /
            (".native-append-completed-" + std::string(journal_sha256.substr(0, 24)));
        require(!present(retired), "completed append journal already exists");
        std::filesystem::rename(journal, retired);
        std::error_code ignored;
        std::filesystem::remove_all(retired, ignored);
        return t_json{{"journal_sha256", journal_sha256}, {"inputs", current},
            {"appended_functions", new_hashes.size() - old_hashes.size()}};
    }

    t_json publish_live_append(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const s_live_prefix& prefix)
    {
        const auto meta = std::filesystem::absolute(metadata).lexically_normal();
        const auto sources = translation_sources(elf, recompiler, source, tools, false);
        const auto baseline = verify_shared_source(elf, meta, sources);
        (void)verify_live_prefix(prefix, baseline);
        const auto before = read_manifest(meta);
        const auto after = read_manifest(prefix.metadata);
        const auto provenance = meta.parent_path() / ".shared-ir-provenance.json";
        const auto old_state = read_manifest(provenance);
        const auto& old_hashes = baseline.at("ir_hashes");
        const auto& new_hashes = prefix.inputs.at("ir_hashes");
        check_prefix(before, after, old_hashes, new_hashes);
        const auto journal = journal_path(meta);
        require(std::filesystem::create_directory(journal), "pending append journal must be recovered first");
        try
        {
            copy_verified(meta, journal / "old-metadata.json", json_text(baseline.at("metadata_sha256")));
            copy_verified(provenance, journal / "old-provenance.json", json_text(baseline.at("provenance_sha256")));
            copy_verified(prefix.metadata, journal / "new-metadata.json", json_text(prefix.inputs.at("metadata_sha256")));
            auto state = old_state;
            if (state.at("ir_sources") != t_json(sources.guest.current))
            {
                if (!state.contains("source_fingerprint_migrations"))
                {
                    state["source_fingerprint_migrations"] = t_json::array();
                }
                state.at("source_fingerprint_migrations").push_back(state.at("ir_sources"));
            }
            state["ir_sources"] = sources.guest.current;
            state["metadata_sha256"] = prefix.inputs.at("metadata_sha256");
            state["ir_hashes"] = new_hashes;
            state["history"][json_text(prefix.inputs.at("metadata_sha256"))] =
                t_json{{"count", after.at("function_count")}, {"map", prefix.inputs.at("map_sha256")}};
            write_json(journal / "new-provenance.json", state);
            require(std::filesystem::create_directory(journal / "modules"), "cannot reserve append modules");
            for (const auto& [name, hash] : json_object(new_hashes))
            {
                if (!old_hashes.contains(name))
                {
                    const auto leaf = module_name(name);
                    require(!present(meta.parent_path() / leaf), "new IR already exists");
                    copy_verified(prefix.paths.at(name), journal / "modules" / leaf, json_text(hash));
                }
            }
            const t_json plan{{"schema", "ps2-native-append-journal-v1"}, {"complete", true},
                {"metadata", utf8(meta)}, {"guest_sources", sources.guest.current},
                {"host_sources", sources.host.current}, {"old_metadata_sha256", baseline.at("metadata_sha256")},
                {"old_provenance_sha256", baseline.at("provenance_sha256")},
                {"new_metadata_sha256", prefix.inputs.at("metadata_sha256")},
                {"new_provenance_sha256", digest_regular_file(journal / "new-provenance.json").sha256}};
            write_json(journal / "journal.json.tmp", plan);
            std::filesystem::rename(journal / "journal.json.tmp", journal / "journal.json");
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(journal, ignored);
            throw;
        }
        // From this point onward retain the complete journal on failure.
        return recover_live_append(elf, meta, recompiler, source, tools,
            digest_regular_file(journal / "journal.json").sha256);
    }
}
