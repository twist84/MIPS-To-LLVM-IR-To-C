#include "inventory_detail.h"
#include "ps2_backend/inventory.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <fstream>
#include <limits>
#include <thread>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#include <dpapi.h>
#endif

namespace ps2_backend
{
    using inventory_detail::require;
#ifdef _WIN32
    using inventory_detail::present;
    using inventory_detail::ordinary_directory;
    using inventory_detail::ordinary_file;
#endif

    struct c_incremental_inventory::s_impl
    {
        std::filesystem::path store;
        std::string scope;
        std::map<std::string, s_ntfs_file_stamp> previous, verified;
        s_incremental_counts counts;
        bool failed = false;

        static constexpr std::size_t max_bytes = 64u * 1024u * 1024u;
        static constexpr std::size_t max_records = 262144u;

        static std::string path_key(const std::filesystem::path& path)
        {
            const auto value = std::filesystem::absolute(path).lexically_normal().generic_u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }

#ifdef _WIN32
        struct s_blob
        {
            DATA_BLOB data{};
            ~s_blob()
            {
                if (data.pbData)
                {
                    LocalFree(data.pbData);
                }
            }
        };

        static t_json encode(const s_ntfs_file_stamp& s)
        {
            return t_json{{"volume", s.checkpoint.volume}, {"journal", s.checkpoint.journal},
                {"first", s.checkpoint.first}, {"lowest", s.checkpoint.lowest}, {"next", s.checkpoint.next},
                {"file_id", s.file_id}, {"size", s.size}, {"last_write", s.last_write},
                {"change_time", s.change_time}, {"usn", s.usn}, {"sha256", s.authenticated_sha256}};
        }

        static s_ntfs_file_stamp decode(const t_json& row)
        {
            const auto positive = [&](const char* key)
            {
                const auto value = json_unsigned(row.at(key));
                require(value <= static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)()),
                    "invalid journal checkpoint");
                return static_cast<std::int64_t>(value);
            };
            require(json_object(row).size() == 11, "invalid checkpoint fields");
            s_ntfs_file_stamp s{{json_text(row.at("volume")), json_unsigned(row.at("journal")),
                positive("first"), positive("lowest"), positive("next")}, json_unsigned(row.at("file_id")),
                json_unsigned(row.at("size")), json_unsigned(row.at("last_write")),
                json_unsigned(row.at("change_time")), positive("usn"), json_text(row.at("sha256"))};
            require(valid_sha256(s.authenticated_sha256) && ntfs_stamp_reusable(s, s),
                "invalid persisted checkpoint");
            return s;
        }

        void load()
        {
            if (!present(store))
            {
                return;
            }
            ordinary_file(store);
            const auto size = std::filesystem::file_size(store);
            require(size > 0 && size <= max_bytes, "incremental proof size invalid");
            std::ifstream input(store, std::ios::binary);
            std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
            input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            require(static_cast<bool>(input) && input.peek() == std::char_traits<char>::eof() &&
                !input.bad(), "incremental proof read failed");
            DATA_BLOB sealed{static_cast<DWORD>(bytes.size()), bytes.data()};
            s_blob plain;
            require(CryptUnprotectData(&sealed, nullptr, nullptr, nullptr, nullptr,
                CRYPTPROTECT_UI_FORBIDDEN, &plain.data) != 0 &&
                plain.data.cbData > 0 && plain.data.cbData <= max_bytes, "incremental proof unseal failed");
            const auto document = parse_json(std::string_view(
                reinterpret_cast<const char*>(plain.data.pbData), plain.data.cbData));
            require(document.at("schema") == "ps2-ntfs-proof-v1" &&
                document.at("scope") == scope && document.at("store") == path_key(store),
                "incremental proof identity differs");
            const auto& rows = json_object(document.at("files"));
            require(rows.size() <= max_records, "incremental proof record limit exceeded");
            for (const auto& [key, row] : rows)
            {
                require(!key.empty() && key.find('\0') == key.npos, "invalid proof path");
                previous.emplace(key, decode(row));
            }
        }

        bool save()
        {
            if (verified.empty())
            {
                return false;
            }
            ordinary_directory(store.parent_path());
            if (present(store))
            {
                ordinary_file(store);
            }
            auto rows = t_json::object();
            for (const auto& [key, stamp] : verified)
            {
                rows[key] = encode(stamp);
            }
            const auto plain = canonical_json(t_json{{"schema", "ps2-ntfs-proof-v1"},
                {"scope", scope}, {"store", path_key(store)}, {"files", std::move(rows)}});
            if (plain.size() > max_bytes)
            {
                return false;
            }
            // DPAPI user scope, no interactive prompt. Integrity protects
            // against edited cache bytes, not malicious same-user code.
            DATA_BLOB data{static_cast<DWORD>(plain.size()),
                reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()))};
            s_blob sealed;
            if (!CryptProtectData(&data, L"PS2 NTFS verification inventory", nullptr, nullptr, nullptr,
                    CRYPTPROTECT_UI_FORBIDDEN, &sealed.data) ||
                sealed.data.cbData == 0 || sealed.data.cbData > max_bytes)
            {
                return false;
            }
            auto temporary = store;
            temporary += L".pending";
            const auto output = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (output == INVALID_HANDLE_VALUE)
            {
                return false;
            }
            DWORD written{};
            const bool ok = WriteFile(output, sealed.data.pbData, sealed.data.cbData, &written, nullptr) != 0 &&
                written == sealed.data.cbData && FlushFileBuffers(output) != 0;
            CloseHandle(output);
            const bool published = ok && MoveFileExW(temporary.c_str(), store.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
            if (!published)
            {
                DeleteFileW(temporary.c_str());
            }
            return published;
        }
#endif
    };

    c_incremental_inventory::c_incremental_inventory(const std::filesystem::path& store, std::string_view scope)
        : m_impl(std::make_unique<s_impl>())
    {
        require(valid_sha256(scope), "invalid incremental inventory scope");
        m_impl->scope = scope;
        if (store.empty())
        {
            // Explicit in-memory diagnostic inventory; no proof I/O.
            return;
        }
        m_impl->store = std::filesystem::absolute(store).lexically_normal();
#ifdef _WIN32
        try
        {
            m_impl->load();
        }
        catch (const std::exception&)
        {
            // Missing, corrupted, incompatible or inaccessible proof
            // never authorizes reuse. Content verification remains mandatory.
            m_impl->previous.clear();
        }
#endif
    }

    c_incremental_inventory::~c_incremental_inventory() = default;

    s_inventory_verification c_incremental_inventory::verify(const std::vector<s_expected_file>& files,
        std::uint64_t minimum_checkpoint_bytes)
    {
        require(!m_impl->failed, "incremental inventory verification already failed");
        try
        {
            require(files.size() <= s_impl::max_records, "incremental inventory count exceeds limit");
            std::vector<std::string> keys;
            std::vector<std::optional<s_ntfs_file_stamp>> prior;
            keys.reserve(files.size());
            prior.reserve(files.size());
            for (const auto& file : files)
            {
                keys.push_back(s_impl::path_key(file.path));
                const auto in_session = m_impl->verified.find(keys.back());
                const auto saved = m_impl->previous.find(keys.back());
                if (in_session != m_impl->verified.end())
                {
                    prior.emplace_back(in_session->second);
                }
                else if (saved != m_impl->previous.end())
                {
                    prior.emplace_back(saved->second);
                }
                else
                {
                    prior.emplace_back();
                }
            }
            std::vector<s_incremental_digest> results(files.size());
            std::vector<std::exception_ptr> failures(files.size());
            std::atomic_size_t next{0};
            const auto workers = files.size() < 16u ? 1u :
                std::clamp(std::thread::hardware_concurrency(), 1u, 4u);
            const auto work = [&]()
            {
                for (;;)
                {
                    const auto index = next.fetch_add(1, std::memory_order_relaxed);
                    if (index >= files.size())
                    {
                        break;
                    }
                    try
                    {
                        const auto& file = files[index];
                        if (minimum_checkpoint_bytes != 0 &&
                            std::filesystem::file_size(file.path) < minimum_checkpoint_bytes)
                        {
                            // Size is a performance hint only: authenticate
                            // every byte and invalidate any prior checkpoint.
                            auto digest = digest_regular_file(file.path);
                            require(digest.sha256 == file.sha256, "incremental artifact digest differs");
                            results[index] = {std::move(digest), {}, false};
                        }
                        else
                        {
                            results[index] = verify_incremental_file(file.path, file.sha256, prior[index]);
                        }
                    }
                    catch (...)
                    {
                        failures[index] = std::current_exception();
                    }
                }
            };
            if (workers == 1u)
            {
                work();
            }
            else
            {
                std::vector<std::jthread> threads;
                threads.reserve(workers);
                for (unsigned i = 0; i < workers; ++i)
                {
                    threads.emplace_back(work);
                }
            }
            s_inventory_verification summary;
            summary.digests.reserve(files.size());
            for (std::size_t i = 0; i < files.size(); ++i)
            {
                if (failures[i])
                {
                    std::rethrow_exception(failures[i]);
                }
                auto& item = results[i];
                summary.reused += item.reused ? 1u : 0u;
                summary.hashed += item.reused ? 0u : 1u;
                summary.checkpointed += item.stamp ? 1u : 0u;
                if (item.stamp)
                {
                    m_impl->verified.insert_or_assign(keys[i], std::move(*item.stamp));
                }
                else
                {
                    m_impl->verified.erase(keys[i]);
                }
                summary.digests.push_back(std::move(item.digest));
            }
            require(m_impl->verified.size() <= s_impl::max_records, "incremental inventory count exceeds limit");
            m_impl->counts.reused += summary.reused;
            m_impl->counts.hashed += summary.hashed;
            m_impl->counts.checkpointed += summary.checkpointed;
            return summary;
        }
        catch (...)
        {
            m_impl->failed = true;
            throw;
        }
    }

    s_incremental_counts c_incremental_inventory::counts() const
    {
        return m_impl->counts;
    }

    bool c_incremental_inventory::publish()
    {
        if (m_impl->failed || m_impl->store.empty())
        {
            return false;
        }
#ifdef _WIN32
        try
        {
            return m_impl->save();
        }
        catch (const std::exception&)
        {
            return false;
        }
#else
        return false;
#endif
    }
}
