#include "ps2_backend/object_audit.h"
#include "ps2_backend/binary_accounting.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/ir_overlap.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <limits>
#include <map>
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

        void add(std::uint64_t& total, std::uint64_t value)
        {
            require(value <= std::numeric_limits<std::uint64_t>::max() - total, "object byte total overflow");
            total += value;
        }

        std::string utf8(const std::filesystem::path& path)
        {
            const auto value = path.u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }

        bool portable_name(std::string_view name, std::string_view suffix)
        {
            return name.size() > suffix.size() && name.size() <= 240 && name.ends_with(suffix) &&
                std::all_of(name.begin(), name.end(), [](char ch)
                {
                    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
                        (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '-' || ch == '.';
                });
        }

        std::string lowercase(std::string name)
        {
            for (auto& ch : name)
            {
                if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch - 'A' + 'a');
                }
            }
            return name;
        }

        std::set<std::string> list_files(const std::filesystem::path& folder, std::string_view suffix)
        {
            require(std::filesystem::is_directory(folder) && std::filesystem::canonical(folder) == folder,
                "audit directory must be ordinary");
            require(!std::filesystem::exists(folder / "shared-modules.json") &&
                !std::filesystem::is_symlink(folder / "shared-modules.json"),
                "shared module index unsupported by flat object audit");
            std::set<std::string> names, folded;
            for (const auto& entry : std::filesystem::directory_iterator(folder))
            {
                const auto name = utf8(entry.path().filename());
                if (name.ends_with(suffix))
                {
                    require(portable_name(name, suffix) && folded.insert(lowercase(name)).second,
                        "invalid or case-colliding audit module name");
                    names.insert(name);
                }
            }
            return names;
        }

        struct s_check
        {
            std::filesystem::path path;
            std::string hash;
        };
    }

    t_json inspect_ir_objects(const std::filesystem::path& ir,
        const std::filesystem::path& manifest, const std::filesystem::path& elf,
        const std::filesystem::path& library, const s_discovery_inputs* discovery, std::size_t top)
    {
        const auto ir_root = std::filesystem::absolute(ir).lexically_normal();
        const auto manifest_path = std::filesystem::absolute(manifest).lexically_normal();
        const auto object_root = manifest_path.parent_path();
        require(manifest_path.filename() == "objects.json", "expected objects.json");
        const auto indexed = [](const std::filesystem::path& folder)
        {
            const auto index = folder / "shared-modules.json";
            return std::filesystem::exists(index) || std::filesystem::is_symlink(index);
        };
        const bool shared = indexed(ir_root) || indexed(object_root);
        require(!shared || (ir_root.parent_path() == object_root.parent_path() &&
            ir_root.filename() == "ir" && object_root.filename() == "objects"),
            "shared audit requires one matched generation arm");
        const auto ir_names = shared ? std::set<std::string>{} : list_files(ir_root, ".ll");
        const auto object_names = shared ? std::set<std::string>{} : list_files(object_root, ".o");
        const auto digest = digest_regular_file(manifest_path);
        const auto data = read_elf_bytes(manifest_path);
        c_sha256 sha;
        sha.update(data);
        require(digest.size == data.size() && digest.sha256 == sha.finish(), "object manifest changed during read");
        const auto receipt = parse_json(std::string_view(data.empty() ? "" :
            reinterpret_cast<const char*>(data.data()), data.size()));
        const auto& objects = json_array(receipt.at("objects"));
        require(json_boolean(receipt.at("complete")) && !objects.empty() && objects.size() <= 65536 &&
            json_unsigned(receipt.at("object_count")) == objects.size() &&
            json_unsigned(receipt.at("input_module_count")) == objects.size() &&
            (shared || (ir_names.size() == objects.size() && object_names.size() == objects.size())),
            "incomplete or mismatched object inventory");
        t_options expected_ir, expected_objects;
        std::map<std::string, std::uint64_t> sizes;
        std::set<std::string> folded;
        for (const auto& row : objects)
        {
            const auto& input = json_text(row.at("input"));
            const auto separator = input.find_last_of("/\\");
            const auto name = input.substr(separator == input.npos ? 0 : separator + 1);
            const auto& object = json_text(row.at("object"));
            const auto& ir_hash = json_text(row.at("ir_sha256"));
            const auto& object_hash = json_text(row.at("sha256"));
            const auto size = json_unsigned(row.at("size_bytes"));
            require(input.find('\0') == input.npos && portable_name(name, ".ll") &&
                object == name.substr(0, name.size() - 3) + ".o" &&
                valid_sha256(ir_hash) && valid_sha256(object_hash) && size != 0 &&
                folded.insert(lowercase(name)).second && expected_ir.emplace(name, ir_hash).second &&
                expected_objects.emplace(object, object_hash).second && sizes.emplace(object, size).second,
                "invalid or duplicate object receipt row");
        }
        t_module_paths ir_paths, object_paths;
        if (shared)
        {
            ir_paths = resolve_module_inventory(ir_root, expected_ir);
            object_paths = resolve_module_inventory(object_root, expected_objects, sizes);
        }
        else
        {
            for (const auto& name : ir_names)
            {
                ir_paths.emplace(name, ir_root / name);
            }
            for (const auto& name : object_names)
            {
                object_paths.emplace(name, object_root / name);
            }
        }
        auto overlap = inspect_ir_paths(ir_paths, discovery, top);
        const auto& ir_hashes = overlap.at("ir_hashes");
        require(ir_hashes == t_json(expected_ir), "IR inventory differs");
        std::map<std::string, t_json> by_input;
        std::set<std::string> seen_objects;
        std::vector<s_check> checks{{manifest_path, digest.sha256}};
        std::uint64_t total{}, executable{};
        for (const auto& row : objects)
        {
            const auto& input = json_text(row.at("input"));
            const auto separator = input.find_last_of("/\\");
            const auto name = input.substr(separator == input.npos ? 0 : separator + 1);
            const auto& object = json_text(row.at("object"));
            const auto& hash = json_text(row.at("sha256"));
            const auto size = json_unsigned(row.at("size_bytes"));
            require(input.find('\0') == input.npos && portable_name(name, ".ll") &&
                ir_paths.contains(name) && ir_hashes.at(name) == row.at("ir_sha256") &&
                object == name.substr(0, name.size() - 3) + ".o" &&
                object_paths.contains(object) && seen_objects.insert(object).second &&
                valid_sha256(hash) && size != 0 && !by_input.contains(name),
                "invalid or mismatched object receipt row");
            // The input path is historical metadata only. Open only the
            // enumerated local object basename, never a receipt-supplied path.
            const auto& path = object_paths.at(object);
            const auto report = inspect_binary_accounting(path, "native");
            require(report.at("sha256") == hash && json_unsigned(report.at("size")) == size,
                "object content or size differs from receipt");
            const auto code = json_unsigned(report.at("accounting").at("executable_bytes"));
            add(total, size);
            add(executable, code);
            checks.push_back({path, hash});
            by_input.emplace(name, t_json{{"object", object}, {"sha256", hash},
                {"object_file_bytes", size}, {"native_executable_bytes", code}});
        }
        require(total == json_unsigned(receipt.at("object_bytes")), "object receipt byte total differs");
        for (auto& row : overlap.at("module_details"))
        {
            const auto& object = by_input.at(json_text(row.at("module")));
            row["object_file_bytes"] = object.at("object_file_bytes");
            row["native_executable_bytes"] = object.at("native_executable_bytes");
        }
        if (top != 0)
        {
            rank_ir_modules(overlap, top);
        }
        overlap["object_manifest_sha256"] = digest.sha256;
        overlap["object_inventory"] = by_input;
        overlap["aggregate_native_object_bytes"] = total;
        overlap["native_object_executable_bytes"] = executable;
        overlap["native_bytes_per_unique_guest_instruction"] =
            static_cast<double>(executable) / static_cast<double>(json_unsigned(overlap.at("unique_guest_pcs")));
        if (!elf.empty())
        {
            const auto report = inspect_binary_accounting(elf, "guest");
            overlap["original_elf_bytes"] = report.at("size");
            overlap["original_elf_sha256"] = report.at("sha256");
            overlap["executable_elf_segment_bytes"] = report.at("accounting").at("executable_bytes");
            checks.push_back({elf, json_text(report.at("sha256"))});
        }
        if (!library.empty())
        {
            const auto report = inspect_binary_accounting(library, "native");
            overlap["linked_library_bytes"] = report.at("size");
            overlap["linked_library_sha256"] = report.at("sha256");
            overlap["linked_executable_section_bytes"] = report.at("accounting").at("executable_bytes");
            overlap["linked_executable_virtual_bytes"] = report.at("accounting").at("virtual_executable_bytes");
            checks.push_back({library, json_text(report.at("sha256"))});
        }
        for (const auto& [name, hash] : json_object(ir_hashes))
        {
            require(digest_regular_file(ir_paths.at(name)).sha256 == json_text(hash), "IR changed during object audit");
        }
        for (const auto& check : checks)
        {
            require(digest_regular_file(check.path).sha256 == check.hash, "object audit input changed");
        }
        if (shared)
        {
            require(resolve_module_inventory(ir_root, expected_ir) == ir_paths &&
                resolve_module_inventory(object_root, expected_objects, sizes) == object_paths,
                "shared audit inventory changed");
        }
        else
        {
            require(list_files(ir_root, ".ll") == ir_names && list_files(object_root, ".o") == object_names,
                "object audit directory inventory changed");
        }
        overlap["shared_inventory"] = shared;
        overlap["schema"] = "ps2-ee-ir-object-audit-v1";
        overlap["limitations"] = {"object section sizes are not attributable duplicate native bytes",
            "linked library includes host/dispatcher code and is not authenticated against the object inventory",
            "supplied ELF is descriptive, not source provenance",
            "receipt consistency is not compiler, target, generation or runtime admission"};
        return overlap;
    }
}
