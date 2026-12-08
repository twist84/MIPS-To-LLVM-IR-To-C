#include "inventory_detail.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <thread>
#include <array>
#include <fstream>
#include <limits>
#include <iterator>
#include <utility>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <winioctl.h>
#include <dpapi.h>
#include <cstring>
#endif

namespace ps2_backend::inventory_detail
{
    bool redirected(const std::filesystem::path& path)
    {
        if (std::filesystem::is_symlink(std::filesystem::symlink_status(path)))
        {
            return true;
        }
#ifdef _WIN32
        const DWORD attributes = GetFileAttributesW(path.c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
        return false;
#endif
    }

    void require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    bool present(const std::filesystem::path& path)
    {
        return std::filesystem::exists(path) || redirected(path);
    }

    void ordinary_directory(const std::filesystem::path& path)
    {
        require(std::filesystem::is_directory(path) && !redirected(path), "invalid cache directory");
        require(std::filesystem::canonical(path) == path, "redirected cache directory");
        for (auto parent = path.parent_path(); !parent.empty(); parent = parent.parent_path())
        {
            require(!redirected(parent), "redirected cache ancestor");
            if (parent == parent.parent_path())
            {
                break;
            }
        }
    }

    void ordinary_file(const std::filesystem::path& path)
    {
        ordinary_directory(path.parent_path());
        require(!redirected(path) && std::filesystem::is_regular_file(path), "invalid cache file");
    }
}

namespace ps2_backend
{
    namespace
    {
        using inventory_detail::redirected;
        using inventory_detail::require;
        using inventory_detail::present;
        using inventory_detail::ordinary_directory;
        using inventory_detail::ordinary_file;

#ifdef _WIN32
        // Keep the same SHA-256 byte identity and full-file verification,
        // but use the OS implementation for multi-gigabyte retail caches.
        class c_sha256_provider
        {
        public:
            c_sha256_provider()
            {
                require(BCryptOpenAlgorithmProvider(&m_handle, BCRYPT_SHA256_ALGORITHM,
                    nullptr, 0) >= 0, "cannot open Windows SHA-256 provider");
            }

            ~c_sha256_provider()
            {
                (void)BCryptCloseAlgorithmProvider(m_handle, 0);
            }

            c_sha256_provider(const c_sha256_provider&) = delete;
            c_sha256_provider& operator=(const c_sha256_provider&) = delete;

            BCRYPT_ALG_HANDLE handle() const
            {
                return m_handle;
            }

        private:
            BCRYPT_ALG_HANDLE m_handle{};
        };

        class c_file_sha256
        {
        public:
            c_file_sha256()
            {
                static const c_sha256_provider provider;
                require(BCryptCreateHash(provider.handle(), &m_handle, nullptr, 0,
                    nullptr, 0, 0) >= 0, "cannot create Windows SHA-256 hash");
            }

            ~c_file_sha256()
            {
                (void)BCryptDestroyHash(m_handle);
            }

            c_file_sha256(const c_file_sha256&) = delete;
            c_file_sha256& operator=(const c_file_sha256&) = delete;

            void update(std::span<std::uint8_t> bytes)
            {
                require(bytes.size() <= (std::numeric_limits<ULONG>::max)(),
                    "Windows SHA-256 chunk too large");
                if (!bytes.empty())
                {
                    require(BCryptHashData(m_handle, bytes.data(),
                        static_cast<ULONG>(bytes.size()), 0) >= 0, "Windows SHA-256 update failed");
                }
            }

            std::string finish()
            {
                std::array<std::uint8_t, 32> digest{};
                require(BCryptFinishHash(m_handle, digest.data(), static_cast<ULONG>(digest.size()),
                    0) >= 0, "Windows SHA-256 finalization failed");
                constexpr char hex[] = "0123456789abcdef";
                std::string result;
                result.reserve(64);
                for (const auto byte : digest)
                {
                    result.push_back(hex[byte >> 4]);
                    result.push_back(hex[byte & 15u]);
                }
                return result;
            }

        private:
            BCRYPT_HASH_HANDLE m_handle{};
        };
#else
        using c_file_sha256 = c_sha256;
#endif

    }

    t_json inspect_artifact_inventory(const std::filesystem::path& directory, bool ir_only)
    {
        constexpr std::size_t max_entries = 100000;
        constexpr std::uint64_t max_total_bytes = 64ull * 1024u * 1024u * 1024u;
        const auto root = std::filesystem::absolute(directory).lexically_normal();
        const auto enumerate = [&]()
        {
            ordinary_directory(root);
            std::map<std::string, std::filesystem::path> files;
            std::size_t entries{};
            for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
            {
                require(++entries <= max_entries, "artifact inventory entry limit exceeded");
                const auto& path = entry.path();
                const auto relative = path.lexically_relative(root);
                const auto utf8 = relative.generic_u8string();
                require(!utf8.empty() && utf8.size() <= 4096 &&
                    std::distance(relative.begin(), relative.end()) <= 32,
                    "artifact inventory path limit exceeded");
                require(!redirected(path), "redirected artifact inventory entry");
                if (entry.is_directory())
                {
                    ordinary_directory(path);
                    continue;
                }
                ordinary_file(path);
                if (ir_only && path.extension() != ".ll" && path.extension() != ".bc")
                {
                    continue;
                }
                const std::string name(reinterpret_cast<const char*>(utf8.data()), utf8.size());
                require(files.emplace(name, path).second, "duplicate artifact inventory path");
            }
            require(!files.empty(), "empty artifact inventory");
            return files;
        };
        const auto files = enumerate();
        std::vector<std::filesystem::path> paths;
        paths.reserve(files.size());
        std::uint64_t planned{};
        for (const auto& [name, path] : files)
        {
            (void)name;
            const auto size = std::filesystem::file_size(path);
            require(size <= max_total_bytes - planned, "artifact inventory byte limit exceeded");
            planned += size;
            paths.push_back(path);
        }
        const auto digests = digest_regular_files(paths);
        require(enumerate() == files, "artifact inventory changed");
        const auto closing = digest_regular_files(paths);
        t_json rows = t_json::object();
        std::uint64_t total{};
        std::size_t index{};
        for (const auto& [name, path] : files)
        {
            (void)path;
            const auto& digest = digests[index];
            require(digest.size == closing[index].size && digest.sha256 == closing[index].sha256,
                "artifact inventory bytes changed");
            require(digest.size <= max_total_bytes - total, "artifact inventory byte limit exceeded");
            total += digest.size;
            rows[name] = {{"sha256", digest.sha256}, {"size_bytes", digest.size}};
            ++index;
        }
        require(enumerate() == files, "artifact inventory changed");
        return {{"schema", "ps2-artifact-inventory-v1"}, {"mode", ir_only ? "ir" : "all"},
            {"file_count", files.size()}, {"total_bytes", total}, {"files", std::move(rows)},
            {"runtime_launch_allowed", false}};
    }

    t_json verify_artifact_inventory(const std::filesystem::path& directory,
        const std::filesystem::path& receipt, std::string_view expected_sha256)
    {
        const auto root = std::filesystem::absolute(directory).lexically_normal();
        const auto manifest = std::filesystem::absolute(receipt).lexically_normal();
        ordinary_directory(root);
        ordinary_file(manifest);
        // Check the canonical ancestor chain using ordinary-path checks above.
        // On Windows use equivalent() for case-insensitive directory identity.
        for (auto parent = manifest.parent_path(); !parent.empty(); parent = parent.parent_path())
        {
            require(!std::filesystem::equivalent(parent, root), "artifact receipt must be outside inventory");
            if (parent == parent.parent_path())
            {
                break;
            }
        }
        require(valid_sha256(expected_sha256), "invalid expected artifact receipt digest");
        const auto size = std::filesystem::file_size(manifest);
        require(size > 0 && size <= 256u * 1024u * 1024u, "artifact receipt size limit exceeded");
        std::ifstream stream(manifest, std::ios::binary);
        std::string bytes(static_cast<std::size_t>(size), '\0');
        stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        require(static_cast<bool>(stream) && stream.peek() == std::char_traits<char>::eof() &&
            !stream.bad(), "artifact receipt read failed");
        c_file_sha256 hash;
        hash.update({reinterpret_cast<std::uint8_t*>(bytes.data()), bytes.size()});
        require(hash.finish() == expected_sha256, "artifact receipt SHA-256 differs");
        const auto expected = parse_json(bytes);
        require(expected.is_object() && expected.contains("schema") &&
            expected.at("schema") == "ps2-artifact-inventory-v1" &&
            expected.contains("mode") && expected.at("mode").is_string(), "invalid artifact receipt schema");
        const auto& mode = json_text(expected.at("mode"));
        require(mode == "all" || mode == "ir", "invalid artifact receipt mode");
        auto actual = inspect_artifact_inventory(root, mode == "ir");
        require(canonical_json(actual) == canonical_json(expected), "artifact inventory differs");
        const auto closing = digest_regular_file(manifest);
        require(closing.size == size && closing.sha256 == expected_sha256, "artifact receipt changed");
        return actual;
    }

    bool valid_sha256(std::string_view value)
    {
        return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char ch)
        {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        });
    }

    s_file_digest digest_regular_file(const std::filesystem::path& raw)
    {
        const auto path = std::filesystem::absolute(raw).lexically_normal();
        ordinary_file(path);
        const auto size = std::filesystem::file_size(path);
        const auto stamp = std::filesystem::last_write_time(path);
        std::ifstream stream(path, std::ios::binary);
        require(static_cast<bool>(stream), "cannot open cache file");
        std::array<std::uint8_t, 65536> buffer{};
        c_file_sha256 hash;
        std::uint64_t total = 0;
        for (;;)
        {
            stream.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const auto count = static_cast<std::size_t>(stream.gcount());
            require(!stream.bad() && (!stream.fail() || stream.eof()) &&
                count <= size - total, "cache file changed or read failed");
            hash.update(std::span<std::uint8_t>(buffer.data(), count));
            total += count;
            if (stream.eof())
            {
                break;
            }
        }
        ordinary_file(path);
        require(total == size && std::filesystem::file_size(path) == size &&
            std::filesystem::last_write_time(path) == stamp, "cache file changed during digest");
        return {hash.finish(), total};
    }

    struct c_authenticated_file::s_guard
    {
#ifdef _WIN32
        HANDLE handle = INVALID_HANDLE_VALUE;
        BY_HANDLE_FILE_INFORMATION identity{};

        ~s_guard()
        {
            if (handle != INVALID_HANDLE_VALUE)
            {
                CloseHandle(handle);
            }
        }

        static HANDLE open_read(const std::filesystem::path& path)
        {
            return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        }

        static bool same_file(const BY_HANDLE_FILE_INFORMATION& a, const BY_HANDLE_FILE_INFORMATION& b)
        {
            return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
                a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow &&
                a.nFileSizeHigh == b.nFileSizeHigh && a.nFileSizeLow == b.nFileSizeLow &&
                CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime) == 0 &&
                (b.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0;
        }

        bool acquire(const std::filesystem::path& path)
        {
            // Restrict the optimization to local NTFS, where Windows file
            // sharing enforces denial of writes and deletion, including
            // aliases. No remote or unsupported filesystem assumptions.
            if (GetDriveTypeW(path.root_path().c_str()) != DRIVE_FIXED)
            {
                return false;
            }
            handle = open_read(path);
            if (handle == INVALID_HANDLE_VALUE)
            {
                return false;
            }
            wchar_t filesystem[32]{};
            return GetFileType(handle) == FILE_TYPE_DISK &&
                GetVolumeInformationByHandleW(handle, nullptr, 0, nullptr, nullptr, nullptr,
                    filesystem, static_cast<DWORD>(std::size(filesystem))) != 0 &&
                std::wstring_view(filesystem) == L"NTFS" &&
                GetFileInformationByHandle(handle, &identity) != 0 &&
                (identity.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0 &&
                (identity.nFileIndexHigh != 0 || identity.nFileIndexLow != 0);
        }

        void verify_path(const std::filesystem::path& path) const
        {
            ordinary_file(path);
            BY_HANDLE_FILE_INFORMATION held{}, current{};
            require(GetFileInformationByHandle(handle, &held) != 0 &&
                same_file(identity, held), "guarded artifact identity changed");
            // Reopen the path to catch ancestor/path substitution rather
            // than trusting the held handle to still name the same file.
            s_guard reopened;
            reopened.handle = open_read(path);
            require(reopened.handle != INVALID_HANDLE_VALUE &&
                GetFileInformationByHandle(reopened.handle, &current) != 0 &&
                same_file(identity, current), "guarded artifact path changed");
        }

        std::optional<s_ntfs_file_stamp> observe(const std::filesystem::path& path,
            s_ntfs_observation& diagnostic) const
        {
            const auto failure = [&](const char* stage, DWORD error = 0)
                -> std::optional<s_ntfs_file_stamp>
            {
                diagnostic.status = stage;
                diagnostic.win32_error = error;
                return {};
            };
            // Use the actual mounted volume, not a guessed drive letter.
            wchar_t mount[MAX_PATH + 1]{}, volume[MAX_PATH + 1]{};
            if (!GetVolumePathNameW(path.c_str(), mount, static_cast<DWORD>(std::size(mount))))
            {
                return failure("volume-path", GetLastError());
            }
            if (!GetVolumeNameForVolumeMountPointW(mount, volume, static_cast<DWORD>(std::size(volume))))
            {
                return failure("volume-guid", GetLastError());
            }
            std::wstring name(volume);
            if (name.empty() || name.back() != L'\\' || GetDriveTypeW(mount) != DRIVE_FIXED)
            {
                return failure("unsupported-volume");
            }
            const std::wstring volume_root = name;
            name.pop_back();
            // Resolve the mounted volume once, and do not use the process's
            // current drive. The documented DOS device spelling is usable
            // only when this actual mount point is a drive root.
            const std::wstring mount_root(mount);
            const bool drive_root = mount_root.size() == 3 && mount_root[1] == L':' &&
                mount_root[2] == L'\\';
            const std::wstring drive_device = drive_root ?
                std::wstring(L"\\\\.\\") + mount_root.substr(0, 2) : std::wstring{};
            const auto same_mount = [&]()
            {
                wchar_t current[MAX_PATH + 1]{};
                return GetVolumeNameForVolumeMountPointW(mount, current,
                    static_cast<DWORD>(std::size(current))) != 0 && volume_root == current;
            };
            s_guard volume_handle;
            const auto query = [&](USN_JOURNAL_DATA_V0& data)
            {
                // Request the current documented output size, but only
                // consume the common V0 prefix after validating its length.
                USN_JOURNAL_DATA_V2 journal{};
                DWORD bytes{};
                diagnostic.win32_error = 0;
                if (!DeviceIoControl(volume_handle.handle, FSCTL_QUERY_USN_JOURNAL, nullptr, 0,
                    &journal, static_cast<DWORD>(sizeof(journal)), &bytes, nullptr))
                {
                    diagnostic.win32_error = GetLastError();
                    return false;
                }
                if (bytes < sizeof(data) || bytes > sizeof(journal))
                {
                    return false;
                }
                std::memcpy(&data, &journal, sizeof(data));
                return data.UsnJournalID != 0 && data.FirstUsn >= 0 &&
                    data.LowestValidUsn >= 0 && data.NextUsn > 0 &&
                    data.FirstUsn <= data.NextUsn && data.LowestValidUsn <= data.NextUsn;
            };
            USN_JOURNAL_DATA_V0 before{}, after{};
            struct s_volume_candidate
            {
                const std::wstring& path;
                DWORD access, flags;
                const char* label;
                bool root_directory;
            };
            const std::array candidates{
                // Retail NTFS qualification established that this least
                // privileged root-directory handle reaches the journal.
                s_volume_candidate{volume_root, FILE_READ_ATTRIBUTES, FILE_FLAG_BACKUP_SEMANTICS,
                    "guid-root-attributes", true},
                s_volume_candidate{name, FILE_READ_ATTRIBUTES, 0, "guid-attributes", false},
                s_volume_candidate{drive_device, FILE_READ_ATTRIBUTES, 0, "drive-attributes", false},
                s_volume_candidate{name, 0, 0, "guid-zero", false},
                s_volume_candidate{drive_device, 0, 0, "drive-zero", false},
                s_volume_candidate{name, GENERIC_READ, 0, "guid-read", false},
                s_volume_candidate{drive_device, GENERIC_READ, 0, "drive-read", false}};
            const char* failed_stage = "volume-open";
            bool acquired = false;
            for (const auto& candidate : candidates)
            {
                if (candidate.path.empty())
                {
                    continue;
                }
                diagnostic.volume_method = candidate.label;
                volume_handle.handle = CreateFileW(candidate.path.c_str(), candidate.access,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                    OPEN_EXISTING, candidate.flags, nullptr);
                if (volume_handle.handle == INVALID_HANDLE_VALUE)
                {
                    failed_stage = "volume-open";
                    diagnostic.win32_error = GetLastError();
                }
                else
                {
                    BY_HANDLE_FILE_INFORMATION root_info{};
                    if (!same_mount() || (candidate.root_directory &&
                        (!GetFileInformationByHandle(volume_handle.handle, &root_info) ||
                         root_info.dwVolumeSerialNumber != identity.dwVolumeSerialNumber)))
                    {
                        failed_stage = "volume-identity";
                        diagnostic.win32_error = 0;
                    }
                    else if (query(before))
                    {
                        acquired = true;
                        break;
                    }
                    else
                    {
                        failed_stage = "journal-query-before";
                    }
                    CloseHandle(volume_handle.handle);
                    volume_handle.handle = INVALID_HANDLE_VALUE;
                }
                diagnostic.volume_attempts += std::string(candidate.label) + ":" +
                    failed_stage + ":" + std::to_string(diagnostic.win32_error) + ";";
            }
            if (!acquired)
            {
                return failure(failed_stage, diagnostic.win32_error);
            }
            // Accept both documented file USN record formats. Never accept
            // V4 extent records or silently truncate a wider file identity.
            READ_FILE_USN_DATA request{};
            request.MinMajorVersion = 2;
            request.MaxMajorVersion = 3;
            std::array<std::uint8_t, 4096> buffer{};
            DWORD bytes{};
            if (!DeviceIoControl(handle, FSCTL_READ_FILE_USN_DATA, &request,
                    static_cast<DWORD>(sizeof(request)), buffer.data(),
                    static_cast<DWORD>(buffer.size()), &bytes, nullptr))
            {
                return failure("file-usn-query", GetLastError());
            }
            if (bytes < 8 || bytes > buffer.size())
            {
                return failure("file-usn-header");
            }
            DWORD record_length{};
            WORD major{};
            std::memcpy(&record_length, buffer.data(), sizeof(record_length));
            std::memcpy(&major, buffer.data() + sizeof(record_length), sizeof(major));
            diagnostic.record_version = major;
            const auto file_id = (static_cast<std::uint64_t>(identity.nFileIndexHigh) << 32) |
                identity.nFileIndexLow;
            USN file_usn{};
            if (record_length > bytes)
            {
                return failure("file-usn-length");
            }
            if (major == 2 && record_length >= offsetof(USN_RECORD_V2, FileName))
            {
                USN_RECORD_V2 record{};
                std::memcpy(&record, buffer.data(), offsetof(USN_RECORD_V2, FileName));
                if (record.FileReferenceNumber != file_id)
                {
                    return failure("file-id-v2");
                }
                file_usn = record.Usn;
            }
            else if (major == 3 && record_length >= offsetof(USN_RECORD_V3, FileName))
            {
                USN_RECORD_V3 record{};
                std::memcpy(&record, buffer.data(), offsetof(USN_RECORD_V3, FileName));
                FILE_ID_INFO id{};
                if (!GetFileInformationByHandleEx(handle, FileIdInfo, &id, sizeof(id)))
                {
                    return failure("file-id-query", GetLastError());
                }
                std::array<std::uint8_t, 16> recorded{}, held{};
                std::memcpy(recorded.data(), record.FileReferenceNumber.Identifier, recorded.size());
                std::memcpy(held.data(), id.FileId.Identifier, held.size());
                if (!ntfs_v3_file_id_matches(recorded, held, file_id))
                {
                    return failure("file-id-v3");
                }
                file_usn = record.Usn;
            }
            else
            {
                return failure("file-usn-version-or-length");
            }
            FILE_BASIC_INFO basic{};
            BY_HANDLE_FILE_INFORMATION file{};
            if (!GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic)))
            {
                return failure("file-basic-info", GetLastError());
            }
            if (!GetFileInformationByHandle(handle, &file))
            {
                return failure("file-handle-info", GetLastError());
            }
            if (!same_file(identity, file))
            {
                return failure("file-identity-changed");
            }
            if (!same_mount())
            {
                return failure("volume-identity-changed");
            }
            if (!query(after))
            {
                return failure("journal-query-after", diagnostic.win32_error);
            }
            if (file_usn <= 0 || before.UsnJournalID != after.UsnJournalID ||
                after.NextUsn < before.NextUsn || file_usn >= after.NextUsn ||
                file_usn < after.LowestValidUsn)
            {
                return failure("journal-continuity");
            }
            // Journal identifier is scoped to the actual volume GUID.
            // Volume names consist of ASCII characters.
            std::string volume_id;
            volume_id.reserve(name.size());
            for (const auto ch : name)
            {
                if (static_cast<std::uint32_t>(ch) > 127u)
                {
                    return failure("volume-guid-encoding");
                }
                volume_id.push_back(static_cast<char>(ch));
            }
            const auto size = (static_cast<std::uint64_t>(file.nFileSizeHigh) << 32) | file.nFileSizeLow;
            const auto written = (static_cast<std::uint64_t>(file.ftLastWriteTime.dwHighDateTime) << 32) |
                file.ftLastWriteTime.dwLowDateTime;
            diagnostic.status = "available";
            diagnostic.win32_error = 0;
            return s_ntfs_file_stamp{{volume_id, after.UsnJournalID, after.FirstUsn,
                after.LowestValidUsn, after.NextUsn}, file_id, size, written,
                static_cast<std::uint64_t>(basic.ChangeTime.QuadPart), file_usn, {}};
        }

        std::string hash_contents() const
        {
            c_file_sha256 hash;
            std::array<std::uint8_t, 65536> buffer{};
            const auto size = (static_cast<std::uint64_t>(identity.nFileSizeHigh) << 32) |
                identity.nFileSizeLow;
            std::uint64_t total = 0;
            for (;;)
            {
                DWORD count{};
                require(ReadFile(handle, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) != 0 &&
                    count <= size - total, "guarded artifact read failed");
                if (count == 0)
                {
                    break;
                }
                hash.update(std::span<std::uint8_t>(buffer.data(), count));
                total += count;
            }
            require(total == size, "guarded artifact size changed");
            return hash.finish();
        }
#endif
    };

    c_authenticated_file::c_authenticated_file(const std::filesystem::path& path,
        std::string_view expected_sha256)
        : m_path(std::filesystem::absolute(path).lexically_normal()), m_expected(expected_sha256)
    {
        require(valid_sha256(m_expected), "invalid expected artifact digest");
        ordinary_file(m_path);
#ifdef _WIN32
        auto guard = std::make_unique<s_guard>();
        if (guard->acquire(m_path))
        {
            guard->verify_path(m_path);
            require(guard->hash_contents() == m_expected, "guarded artifact digest differs");
            guard->verify_path(m_path);
            m_guard = std::move(guard);
        }
        else
        {
            guard.reset();
        }
#endif
        verify();
    }

    c_authenticated_file::~c_authenticated_file() = default;

    bool c_authenticated_file::guarded() const
    {
        return static_cast<bool>(m_guard);
    }

    void c_authenticated_file::verify() const
    {
#ifdef _WIN32
        if (m_guard)
        {
            m_guard->verify_path(m_path);
            return;
        }
#endif
        require(digest_regular_file(m_path).sha256 == m_expected, "artifact digest differs");
    }

    bool ntfs_v3_file_id_matches(const std::array<std::uint8_t, 16>& record,
        const std::array<std::uint8_t, 16>& held, std::uint64_t legacy)
    {
        std::array<std::uint8_t, 16> expected{};
        for (std::size_t index = 0; index < sizeof(legacy); ++index)
        {
            expected[index] = static_cast<std::uint8_t>(legacy >> (index * 8u));
        }
        return legacy != 0 && record == held && held == expected;
    }

    bool ntfs_stamp_reusable(const s_ntfs_file_stamp& previous, const s_ntfs_file_stamp& current)
    {
        const auto& a = previous.checkpoint;
        const auto& b = current.checkpoint;
        const auto valid = [](const s_ntfs_file_stamp& stamp)
        {
            const auto& journal = stamp.checkpoint;
            return !journal.volume.empty() && journal.journal != 0 &&
                journal.first >= 0 && journal.lowest >= 0 && journal.next > 0 &&
                journal.first <= journal.next && journal.lowest <= journal.next &&
                stamp.file_id != 0 && stamp.usn > 0 &&
                stamp.usn >= journal.lowest && stamp.usn < journal.next;
        };
        return valid(previous) && valid(current) && a.volume == b.volume &&
            a.journal == b.journal && b.next >= a.next &&
            b.first <= a.next && b.lowest <= a.next &&
            previous.file_id == current.file_id && previous.size == current.size &&
            previous.last_write == current.last_write && previous.change_time == current.change_time &&
            previous.usn == current.usn;
    }

    s_incremental_digest verify_incremental_file(const std::filesystem::path& raw,
        std::string_view expected_sha256, const std::optional<s_ntfs_file_stamp>& previous)
    {
        require(valid_sha256(expected_sha256), "invalid incremental expected digest");
        const auto path = std::filesystem::absolute(raw).lexically_normal();
        ordinary_file(path);
#ifdef _WIN32
        c_authenticated_file::s_guard guard;
        s_ntfs_observation before_diagnostic{}, after_diagnostic{};
        if (guard.acquire(path))
        {
            guard.verify_path(path);
            const auto before = guard.observe(path, before_diagnostic);
            if (previous && previous->authenticated_sha256 == expected_sha256 &&
                before && ntfs_stamp_reusable(*previous, *before))
            {
                guard.verify_path(path);
                auto after = guard.observe(path, after_diagnostic);
                if (after && ntfs_stamp_reusable(*before, *after))
                {
                    after->authenticated_sha256 = std::string(expected_sha256);
                    return {{std::string(expected_sha256), after->size}, after, true, before_diagnostic, after_diagnostic};
                }
            }
            // Authenticate the exact protected handle before issuing a new
            // checkpoint. If journal continuity is lost, return no stamp.
            const auto hash = guard.hash_contents();
            require(hash == expected_sha256, "incremental artifact digest differs");
            guard.verify_path(path);
            auto after = guard.observe(path, after_diagnostic);
            if (!before || !after || !ntfs_stamp_reusable(*before, *after))
            {
                after.reset();
            }
            else
            {
                after->authenticated_sha256 = hash;
            }
            const auto size = (static_cast<std::uint64_t>(guard.identity.nFileSizeHigh) << 32) |
                guard.identity.nFileSizeLow;
            return {{hash, size}, after, false, before_diagnostic, after_diagnostic};
        }
#else
        (void)previous;
#endif
        const auto digest = digest_regular_file(path);
        require(digest.sha256 == expected_sha256, "incremental artifact digest differs");
#ifdef _WIN32
        return {digest, {}, false, {"protected-handle-unavailable"}, {}};
#else
        return {digest, {}, false, {"unsupported-platform"}, {}};
#endif
    }

    std::vector<s_file_digest> digest_regular_files(const std::vector<std::filesystem::path>& paths)
    {
        std::vector<s_file_digest> digests(paths.size());
        const auto workers = paths.size() < 16u ? 1u :
            std::clamp(std::thread::hardware_concurrency(), 1u, 4u);
        if (workers == 1u)
        {
            for (std::size_t i = 0; i < paths.size(); ++i)
            {
                digests[i] = digest_regular_file(paths[i]);
            }
        }
        else
        {
            std::atomic_size_t next{0};
            std::vector<std::exception_ptr> failures(paths.size());
            {
                std::vector<std::jthread> threads;
                threads.reserve(workers);
                for (unsigned i = 0; i < workers; ++i)
                {
                    threads.emplace_back([&]()
                    {
                        for (;;)
                        {
                            const auto index = next.fetch_add(1, std::memory_order_relaxed);
                            if (index >= paths.size())
                            {
                                break;
                            }
                            try
                            {
                                digests[index] = digest_regular_file(paths[index]);
                            }
                            catch (...)
                            {
                                failures[index] = std::current_exception();
                            }
                        }
                    });
                }
            }
            for (const auto& failure : failures)
            {
                if (failure)
                {
                    std::rethrow_exception(failure);
                }
            }
        }
        return digests;
    }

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

    t_json read_manifest(const std::filesystem::path& raw)
    {
        const auto path = std::filesystem::absolute(raw).lexically_normal();
        ordinary_file(path);
        const auto size = std::filesystem::file_size(path);
        const auto stamp = std::filesystem::last_write_time(path);
        require(size <= 256u * 1024u * 1024u, "manifest exceeds 256 MiB limit");
        std::ifstream stream(path, std::ios::binary);
        require(static_cast<bool>(stream), "cannot open manifest");
        std::string bytes(static_cast<std::size_t>(size), '\0');
        stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        require(static_cast<bool>(stream) && stream.peek() == std::char_traits<char>::eof() &&
            !stream.bad(), "manifest read failed or changed");
        ordinary_file(path);
        require(std::filesystem::file_size(path) == size &&
            std::filesystem::last_write_time(path) == stamp, "manifest changed during read");
        return parse_json(bytes);
    }
}
