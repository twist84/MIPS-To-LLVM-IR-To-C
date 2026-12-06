#include "ps2_backend/iop_catalogue.h"
#include "ps2_backend/disc.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <vector>

namespace ps2_backend
{
    namespace
    {
        using t_bytes = std::span<const std::uint8_t>;
        constexpr std::size_t max_irx_bytes = 2u * 1024u * 1024u;

        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        std::uint32_t word(t_bytes bytes, std::size_t pos)
        {
            return static_cast<std::uint32_t>(bytes[pos]) |
                (static_cast<std::uint32_t>(bytes[pos + 1]) << 8) |
                (static_cast<std::uint32_t>(bytes[pos + 2]) << 16) |
                (static_cast<std::uint32_t>(bytes[pos + 3]) << 24);
        }

        std::uint32_t half(t_bytes bytes, std::size_t pos)
        {
            return static_cast<std::uint32_t>(bytes[pos]) |
                (static_cast<std::uint32_t>(bytes[pos + 1]) << 8);
        }

        bool mips_header(t_bytes bytes)
        {
            return bytes.size() >= 52 && bytes[0] == 0x7f &&
                bytes[1] == 'E' && bytes[2] == 'L' && bytes[3] == 'F' &&
                bytes[4] == 1 && bytes[5] == 1 && half(bytes, 18) == 8;
        }

        std::string hash_bytes(t_bytes bytes)
        {
            c_sha256 hash;
            hash.update(bytes);
            return hash.finish();
        }

        std::vector<std::uint8_t> read_checked(const std::filesystem::path& path,
                                               std::size_t limit)
        {
            const auto digest = digest_regular_file(path);
            require(digest.size <= limit, "IOP diagnostic input too large");
            auto bytes = read_elf_bytes(path);
            require(bytes.size() == digest.size && hash_bytes(bytes) == digest.sha256,
                "IOP diagnostic input changed while reading");
            return bytes;
        }

        std::string path_text(std::filesystem::path path)
        {
            const auto text = path.make_preferred().u8string();
            return std::string(reinterpret_cast<const char*>(text.data()), text.size());
        }

        std::string lower(std::string_view text)
        {
            std::string result(text);
            for (auto& ch : result)
            {
                if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch + ('a' - 'A'));
                }
            }
            return result;
        }

        bool irx_suffix(std::string_view text)
        {
            const auto name = lower(text);
            const auto semicolon = name.rfind(';');
            if (semicolon == name.npos)
            {
                return name.ends_with(".irx");
            }
            return name.substr(0, semicolon).ends_with(".irx") &&
                semicolon + 1 < name.size() &&
                std::all_of(name.begin() + static_cast<std::ptrdiff_t>(semicolon + 1),
                    name.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
        }

        struct s_segment
        {
            std::size_t offset, size;
            std::uint32_t address, flags;
        };

        std::vector<s_segment> segments(t_bytes bytes, bool irx)
        {
            require(mips_header(bytes) && (!irx || bytes.size() <= max_irx_bytes),
                irx ? "invalid ELF32 little-endian MIPS IRX" : "invalid ELF32 little-endian MIPS ELF");
            const auto offset = word(bytes, 28);
            const auto entry_size = half(bytes, 42);
            const auto count = half(bytes, 44);
            require(count <= (irx ? 64u : 128u) &&
                (irx ? (count == 0 || entry_size >= 32) : (count != 0 && entry_size >= 32)),
                irx ? "invalid IRX program-header table" : "invalid ELF program-header table");
            require(count == 0 || (offset <= bytes.size() &&
                static_cast<std::uint64_t>(entry_size) * count <= bytes.size() - offset),
                irx ? "truncated IRX program-header table" : "truncated ELF program-header table");
            std::vector<s_segment> result;
            for (std::uint32_t i = 0; i < count; ++i)
            {
                const auto pos = static_cast<std::size_t>(offset) +
                    static_cast<std::size_t>(i) * entry_size;
                if (word(bytes, pos) != 1)
                {
                    continue;
                }
                const auto file_offset = word(bytes, pos + 4);
                const auto address = word(bytes, pos + 8);
                const auto size = word(bytes, pos + 16);
                const auto memory_size = word(bytes, pos + 20);
                if (irx && size == 0)
                {
                    continue;
                }
                require(file_offset <= bytes.size() && size <= bytes.size() - file_offset &&
                    (irx || (size <= memory_size &&
                        static_cast<std::uint64_t>(address) + size <= 0x100000000ull)),
                    irx ? "PT_LOAD segment exceeds IRX file bounds" : "invalid ELF PT_LOAD segment");
                if (size != 0)
                {
                    result.push_back({file_offset, size, address, word(bytes, pos + 24)});
                }
            }
            require(irx || !result.empty(), "no file-backed PT_LOAD segments");
            return result;
        }

        t_json imports(t_bytes bytes)
        {
            std::set<std::pair<std::string, std::uint32_t>> found;
            for (const auto& segment : segments(bytes, true))
            {
                const auto end = segment.offset + segment.size;
                for (auto pos = (segment.offset + 3u) & ~std::size_t{3};
                     pos <= end && end - pos >= 20; pos += 4)
                {
                    if (word(bytes, pos) != 0x41e00000u)
                    {
                        continue;
                    }
                    std::string name;
                    for (std::size_t i = 0; i < 8 && bytes[pos + 12 + i] != 0; ++i)
                    {
                        const auto ch = bytes[pos + 12 + i];
                        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                            (ch >= '0' && ch <= '9') || ch == '_'))
                        {
                            name.clear();
                            break;
                        }
                        name.push_back(static_cast<char>(ch));
                    }
                    if (name.empty())
                    {
                        continue;
                    }
                    for (auto stub = pos + 20; end - stub >= 8; stub += 8)
                    {
                        const auto code = word(bytes, stub + 4);
                        if (word(bytes, stub) != 0x03e00008u || (code >> 16) != 0x2400u)
                        {
                            break;
                        }
                        found.emplace(name, code & 0xffffu);
                        require(found.size() <= 4096, "IRX import count exceeded safety limit");
                    }
                }
            }
            auto result = t_json::array();
            for (const auto& [name, ordinal] : found)
            {
                result.push_back({{"library", name}, {"ordinal", ordinal}});
            }
            return result;
        }

        bool aliases(std::uint32_t a, std::uint32_t b)
        {
            const auto kseg = [](std::uint32_t value)
            {
                return (value & 0xe0000000u) == 0x80000000u ||
                    (value & 0xe0000000u) == 0xa0000000u;
            };
            return a == b || (kseg(a) && (a & 0x1fffffffu) == b) ||
                (kseg(b) && (b & 0x1fffffffu) == a);
        }

        bool writes_a0(std::uint32_t instruction)
        {
            const auto op = instruction >> 26;
            const auto rt = (instruction >> 16) & 31u;
            if (op == 0)
            {
                switch (instruction & 63u)
                {
                    case 8: case 12: case 13: case 17: case 19:
                    case 24: case 25: case 26: case 27:
                        return false;
                    default:
                        return ((instruction >> 11) & 31u) == 4;
                }
            }
            return rt == 4 && ((op >= 8 && op <= 15) ||
                (op >= 32 && op <= 39) || op == 1 || op == 16 || op == 17 || op == 18);
        }

        std::map<std::uint32_t, std::size_t> call_counts(t_bytes bytes,
            const std::vector<s_segment>& loads, const std::set<std::uint32_t>& addresses)
        {
            std::map<std::uint32_t, std::size_t> counts;
            for (const auto& segment : loads)
            {
                if (!(segment.flags & 1u))
                {
                    continue;
                }
                const auto aligned = (4u - (segment.address & 3u)) & 3u;
                if (segment.size < aligned)
                {
                    continue;
                }
                const auto count = (segment.size - aligned) / 4;
                const auto get = [&](std::size_t i)
                {
                    return word(bytes, segment.offset + aligned + i * 4);
                };
                for (std::size_t i = 0; i < count; ++i)
                {
                    if ((get(i) >> 26) != 3)
                    {
                        continue;
                    }
                    for (auto j = i; j > 0 && i - j < 16;)
                    {
                        const auto low = get(--j);
                        const auto op = low >> 26;
                        if (op == 3 || (op == 0 && (low & 63u) == 9))
                        {
                            break;
                        }
                        if (((low >> 16) & 31u) != 4)
                        {
                            continue;
                        }
                        if ((op != 9 && op != 13) || ((low >> 21) & 31u) != 4)
                        {
                            if (writes_a0(low))
                            {
                                break;
                            }
                            continue;
                        }
                        for (auto k = j; k > 0 && j - k < 24;)
                        {
                            const auto high = get(--k);
                            if ((high >> 26) != 15 || ((high >> 21) & 31u) != 0 ||
                                ((high >> 16) & 31u) != 4)
                            {
                                continue;
                            }
                            const auto base = (high & 0xffffu) << 16;
                            const auto imm = low & 0xffffu;
                            const auto value = op == 13 ? base | imm :
                                base + imm - (imm >= 0x8000u ? 0x10000u : 0u);
                            for (const auto address : addresses)
                            {
                                if (aliases(value, address))
                                {
                                    ++counts[address];
                                }
                            }
                            break;
                        }
                        break;
                    }
                }
            }
            return counts;
        }
    }

    t_json inspect_irx_imports(const std::filesystem::path& irx)
    {
        return imports(read_checked(irx, max_irx_bytes));
    }

    t_json inspect_iop_catalogue(const std::filesystem::path& elf,
                                 const std::filesystem::path& disc)
    {
        const auto bytes = read_checked(elf, 256u * 1024u * 1024u);
        const auto loads = segments(bytes, false);
        const auto root = std::filesystem::canonical(disc);
        require(std::filesystem::is_directory(root), "disc root is not a directory");
        std::set<std::pair<std::uint32_t, std::string>> seen;
        std::vector<std::pair<std::uint32_t, std::string>> paths;
        std::set<std::uint32_t> addresses;
        for (const auto& segment : loads)
        {
            std::size_t run = 0;
            for (std::size_t i = 0; i < segment.size; ++i)
            {
                const auto ch = bytes[segment.offset + i];
                if (ch >= 32 && ch <= 126)
                {
                    ++run;
                    continue;
                }
                if (ch == 0 && run >= 4)
                {
                    const auto length = std::min(run, std::size_t{255});
                    const auto start = i - length;
                    const std::string name(
                        reinterpret_cast<const char*>(bytes.data() + segment.offset + start), length);
                    const auto address = segment.address + static_cast<std::uint32_t>(start);
                    if (irx_suffix(name) && seen.emplace(address, name).second)
                    {
                        paths.emplace_back(address, name);
                        addresses.insert(address);
                        require(paths.size() <= 256, "unreasonably large ELF module candidate list");
                    }
                }
                run = 0;
            }
        }
        std::stable_sort(paths.begin(), paths.end(), [](const auto& a, const auto& b)
            { return a.first < b.first; });
        const auto counts = call_counts(bytes, loads, addresses);
        auto candidates = t_json::array();
        std::size_t resolved_count = 0, static_count = 0, module_count = 0;
        for (const auto& [address, guest] : paths)
        {
            const bool supported = parse_disc_irx(guest).has_value();
            const auto host = supported ? resolve_disc_irx(root, guest) : std::nullopt;
            auto entries = t_json::array();
            std::string status = "not-resolved";
            if (host)
            {
                const auto irx = read_checked(*host, max_irx_bytes);
                require(mips_header(irx), "not a little-endian MIPS IRX");
                ++resolved_count;
                try
                {
                    entries = imports(irx);
                    status = "static-pt-load";
                    ++module_count;
                }
                catch (const std::runtime_error& error)
                {
                    status = std::string("scan-failed: ") + error.what();
                }
                static_count += entries.size();
            }
            candidates.push_back({
                {"guest_path", guest}, {"guest_address", address}, {"source", "elf-static-candidate"},
                {"status", host ? "resolved" : supported ? "missing" : "unsupported-device"},
                {"host_path", host ? t_json(path_text(*host)) : t_json(nullptr)},
                {"static_call_candidates", counts.contains(address) ? counts.at(address) : 0},
                {"static_import_status", status}, {"static_import_count", entries.size()},
                {"static_imports", std::move(entries)}});
        }
        return {{"schema", "iop-disc-catalog-v1"}, {"elf_sha256", hash_bytes(bytes)},
            {"disc_root", path_text(root)}, {"candidates", std::move(candidates)},
            {"resolved_count", resolved_count}, {"static_import_count", static_count},
            {"static_import_module_count", module_count}, {"runtime_load_count", 0},
            {"runtime_load_attempt_count", 0}, {"runtime_rpc_commit_count", 0},
            {"runtime_load_events", t_json::array()}, {"runtime_evidence_source", "static-only"},
            {"limitations", {"Only ELF-embedded cdrom0: IRX paths are discovered.",
                "Static candidates do not establish runtime load order.",
                "No IOP firmware, module imports or IRX entrypoints are executed.",
                "Static IRX imports are file-backed PT_LOAD signatures only; they are not runtime load evidence.",
                "Runtime LOADFILE RPC handling is not yet attached to the catalog."}}};
    }

    t_json reconcile_iop_loadfile(const t_json& catalogue,
                                  const std::filesystem::path& final_log,
                                  std::string_view expected_sha256)
    {
        require(catalogue.at("schema") == "iop-disc-catalog-v1" &&
            valid_sha256(expected_sha256), "invalid IOP evidence input");
        const auto digest = digest_regular_file(final_log);
        require(digest.sha256 == expected_sha256 && digest.size <= 1024ull * 1024u * 1024u,
            "final IOP log identity or size differs");
        std::ifstream input(final_log, std::ios::binary);
        require(static_cast<bool>(input), "cannot open final IOP log");
        constexpr std::string_view prefix = "IOP HLE RPC committed: ";
        constexpr std::string_view source = "final-replay-committed-sifrpc";
        std::uint64_t sequence = 0;
        std::size_t successes = 0;
        auto events = t_json::array();
        const auto decimal = [](std::string_view field)
        {
            std::uint64_t value{};
            const auto parsed = std::from_chars(field.data(), field.data() + field.size(), value);
            require(!field.empty() && parsed.ec == std::errc{} &&
                parsed.ptr == field.data() + field.size(), "unparseable committed SIFRPC decimal");
            return value;
        };
        const auto hexadecimal = [](std::string_view field, bool prefixed)
        {
            require(field.size() == (prefixed ? 10u : 8u) &&
                (!prefixed || field.starts_with("0x")), "unparseable committed SIFRPC hex");
            if (prefixed)
            {
                field.remove_prefix(2);
            }
            std::uint32_t value{};
            const auto parsed = std::from_chars(field.data(), field.data() + field.size(), value, 16);
            require(parsed.ec == std::errc{} && parsed.ptr == field.data() + field.size(),
                "unparseable committed SIFRPC hex");
            return value;
        };
        for (std::string line; std::getline(input, line);)
        {
            if (!line.starts_with(prefix))
            {
                continue;
            }
            require(line.size() <= 65536u && line.find('\0') == line.npos,
                "unparseable committed SIFRPC diagnostic");
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            std::string_view remaining(line);
            remaining.remove_prefix(prefix.size());
            const auto field = [&](std::string_view key, std::string_view next = " ")
            {
                require(remaining.starts_with(key), "unparseable committed SIFRPC field");
                remaining.remove_prefix(key.size());
                const auto end = remaining.find(next);
                require(end != remaining.npos, "unparseable committed SIFRPC delimiter");
                const auto value = remaining.substr(0, end);
                remaining.remove_prefix(end + 1);
                return value;
            };
            const auto current = decimal(field("seq="));
            require(sequence != std::numeric_limits<std::uint64_t>::max() &&
                current == sequence + 1, "non-monotonic or gapped committed SIFRPC sequence");
            sequence = current;
            const auto cid = hexadecimal(field("cid="), true);
            const auto server = hexadecimal(field("server="), true);
            const auto method = hexadecimal(field("method="), true);
            (void)hexadecimal(field("client="), true);
            (void)decimal(field("send="));
            (void)decimal(field("recv="));
            (void)hexadecimal(field("result="), true);
            const auto path = field("path=", " load_status=");
            const auto load = decimal(field("load_status="));
            const auto link = decimal(field("link_status="));
            const auto module = decimal(field("module="));
            const auto thread = decimal(field("thread="));
            const auto started_raw = field("started=");
            require(started_raw == "0" || started_raw == "1", "unparseable committed SIFRPC started flag");
            const bool started = started_raw == "1";
            (void)hexadecimal(field("irx_entry="), false);
            (void)hexadecimal(field("irx_gp="), false);
            (void)hexadecimal(field("irx_image="), false);
            require(remaining.starts_with("unresolved="), "unparseable committed SIFRPC diagnostic suffix");
            if (cid != 0x8000000au || server != 0x80000006u || method != 0)
            {
                continue;
            }
            require(events.size() < 65536u, "IOP LOADFILE event limit exceeded");
            const bool success = load == 0 && link == 0 && module != 0 && thread != 0 && started;
            successes += success ? 1u : 0u;
            events.push_back({{"sequence", current}, {"guest_path", path}, {"load_status", load},
                {"link_status", link}, {"module_id", module}, {"thread_id", thread},
                {"module_started", started}, {"success", success}, {"source", source}});
        }
        require(input.eof() && !input.bad() && digest_regular_file(final_log).sha256 == digest.sha256,
            "final IOP log changed or could not be read");
        auto result = catalogue;
        result["runtime_rpc_commit_count"] = sequence;
        result["runtime_load_attempt_count"] = events.size();
        result["runtime_load_count"] = successes;
        result["runtime_load_events"] = std::move(events);
        result["runtime_evidence_source"] = source;
        auto limitations = t_json::array();
        for (const auto& item : json_array(catalogue.at("limitations")))
        {
            if (item != "Runtime LOADFILE RPC handling is not yet attached to the catalog.")
            {
                limitations.push_back(item);
            }
        }
        limitations.push_back("Only the final replay's committed SIFRPC LOADFILE method-0 "
            "diagnostics are counted; no inference from static ELF paths, "
            "expansion replays, or uncommitted packets.");
        result["limitations"] = std::move(limitations);
        return result;
    }

    t_json select_iop_bootstrap(const t_json& catalogue,
                                std::span<const std::string> names)
    {
        require(names.size() <= 32, "too many explicit IOP bootstrap names");
        auto result = t_json::array();
        for (const auto& name : names)
        {
            const auto wanted = lower(name);
            const t_json* match = nullptr;
            for (const auto& row : catalogue.at("candidates"))
            {
                const auto guest = lower(json_text(row.at("guest_path")));
                const auto slash = guest.find_last_of("/\\:");
                auto leaf = guest.substr(slash == guest.npos ? 0 : slash + 1);
                leaf = leaf.substr(0, leaf.find(';'));
                if (wanted == guest || wanted == leaf)
                {
                    require(match == nullptr, "ambiguous IOP bootstrap name");
                    match = &row;
                }
            }
            require(match && match->at("status") == "resolved", "unresolved IOP bootstrap name");
            result.push_back(match->at("host_path"));
        }
        return result;
    }

    t_json select_iop_bootstrap(const std::filesystem::path& elf,
                                const std::filesystem::path& disc,
                                std::span<const std::string> names)
    {
        return select_iop_bootstrap(inspect_iop_catalogue(elf, disc), names);
    }
}
