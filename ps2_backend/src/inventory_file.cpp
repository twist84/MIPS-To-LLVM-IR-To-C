#include "inventory_detail.h"
#include "ps2_backend/inventory.h"
#include "inventory_hash.h"

#include <array>
#include <fstream>
#include <limits>
#include <iterator>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#include <cstring>
#endif

namespace ps2_backend
{
    namespace
    {
        using inventory_detail::require;
        using inventory_detail::ordinary_file;

        using inventory_detail::c_file_sha256;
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
}
