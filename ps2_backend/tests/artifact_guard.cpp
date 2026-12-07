#include "ps2_backend/inventory.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
    void require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    void write(const std::filesystem::path& path, const char* bytes)
    {
        std::ofstream stream(path, std::ios::binary);
        stream << bytes;
        stream.close();
        require(static_cast<bool>(stream), "fixture write failed");
    }

    template<class F>
    void refused(F action)
    {
        bool failed = false;
        try
        {
            action();
        }
        catch (const std::exception&)
        {
            failed = true;
        }
        require(failed, "expected refusal");
    }
}

int main(int argc, char** argv)
{
    try
    {
        require(argc == 2, "fixture directory required");
        const auto root = std::filesystem::absolute(argv[1]).lexically_normal();
        require(std::filesystem::create_directory(root), "fixture directory already exists");
        // Synthetic continuity checks run on every platform, including
        // hosts that cannot open an NTFS volume journal.
        using ps2_backend::ntfs_stamp_reusable;
        const ps2_backend::s_ntfs_file_stamp prior{{"volume", 42, 10, 5, 100}, 123, 8, 1, 2, 40, {}};
        auto now = prior;
        now.checkpoint.next = 120;
        require(ntfs_stamp_reusable(prior, now), "unchanged journal record refused");
        auto changed = now;
        changed.usn++;
        require(!ntfs_stamp_reusable(prior, changed), "changed USN reused");
        changed = now;
        changed.file_id++;
        require(!ntfs_stamp_reusable(prior, changed), "replaced file reused");
        changed = now;
        changed.checkpoint.journal++;
        require(!ntfs_stamp_reusable(prior, changed), "new journal reused");
        changed = now;
        changed.checkpoint.first = 101;
        require(!ntfs_stamp_reusable(prior, changed), "journal rollover reused");
        changed = now;
        changed.checkpoint.next = 99;
        require(!ntfs_stamp_reusable(prior, changed), "journal rollback reused");
        changed = now;
        changed.change_time++;
        require(!ntfs_stamp_reusable(prior, changed), "changed metadata reused");
        changed = now;
        changed.checkpoint.volume = "other";
        require(!ntfs_stamp_reusable(prior, changed), "foreign volume reused");
        changed = now;
        changed.checkpoint.lowest = 101;
        require(!ntfs_stamp_reusable(prior, changed), "invalidated checkpoint reused");
        changed = now;
        changed.size++;
        require(!ntfs_stamp_reusable(prior, changed), "changed size reused");
        changed = now;
        changed.usn = 0;
        require(!ntfs_stamp_reusable(prior, changed), "missing file USN reused");

        // Version 3 file identity observed on the retail NTFS volume.
        const std::array<std::uint8_t, 16> file_id_v3{
            0x33, 0xa3, 0x28, 0, 0, 0, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        constexpr std::uint64_t legacy_id = 0x001000000028a333ull;
        require(ps2_backend::ntfs_v3_file_id_matches(file_id_v3, file_id_v3, legacy_id),
            "valid V3 identity refused");
        auto changed_id = file_id_v3;
        changed_id[15] = 1;
        require(!ps2_backend::ntfs_v3_file_id_matches(changed_id, changed_id, legacy_id),
            "wider V3 identity truncated");
        require(!ps2_backend::ntfs_v3_file_id_matches(changed_id, file_id_v3, legacy_id),
            "foreign V3 identity accepted");
        require(!ps2_backend::ntfs_v3_file_id_matches(file_id_v3, file_id_v3, legacy_id + 1),
            "mismatched legacy identity accepted");

        const auto path = root / "artifact.bin";
        write(path, "original");
        const auto expected = ps2_backend::digest_regular_file(path).sha256;
        const auto cold = ps2_backend::verify_incremental_file(path, expected);
        require(!cold.reused && cold.digest.sha256 == expected, "cold incremental verification differs");
        refused([&]() { (void)ps2_backend::verify_incremental_file(path, std::string(64, '0'), cold.stamp); });
        const auto warm = ps2_backend::verify_incremental_file(path, expected, cold.stamp);
        require(warm.digest.sha256 == expected && (!cold.stamp || warm.reused),
            "unchanged incremental verification differs");
        std::cout << "NTFS journal available: " << (cold.stamp ? "yes" : "no (full hash fallback)") << '\n';
        std::cout << "NTFS observation: " << cold.before.status << " / " << cold.after.status
            << " error " << cold.before.win32_error << " / " << cold.after.win32_error
            << " record " << cold.before.record_version << " / " << cold.after.record_version
            << " method " << cold.before.volume_method << " / " << cold.after.volume_method
            << " attempts " << cold.before.volume_attempts << " / " << cold.after.volume_attempts << '\n';
        const auto original_time = std::filesystem::last_write_time(path);
        write(path, "modified");
        std::filesystem::last_write_time(path, original_time);
        refused([&]() { (void)ps2_backend::verify_incremental_file(path, expected, cold.stamp); });
        write(path, "original");
        const auto restored = ps2_backend::verify_incremental_file(path, expected, cold.stamp);
        require(!restored.reused, "changed file reused after restore");
        // Preserve old inode through replacement so a reused file ID
        // cannot make the replacement fixture ambiguous.
        const auto replacement_stamp = std::filesystem::last_write_time(path);
        std::filesystem::rename(path, root / "original.bin");
        write(path, "modified");
        std::filesystem::last_write_time(path, replacement_stamp);
        refused([&]() { (void)ps2_backend::verify_incremental_file(path, expected, restored.stamp); });
        std::filesystem::remove(path);
        std::filesystem::rename(root / "original.bin", path);
        refused([&]() { ps2_backend::c_authenticated_file invalid(path, std::string(64, '0')); });
        // The sealed store accepts only independently verified file
        // results. A modified or foreign-scope store cannot supply proof.
        const auto proof = root / "proof.bin";
        const std::string scope(64, 'a');
        const std::vector<ps2_backend::s_expected_file> files{{path, expected}};
        bool persisted = false;
        {
            ps2_backend::c_incremental_inventory inventory(proof, scope);
            const auto result = inventory.verify(files);
            require(result.hashed == 1 && result.reused == 0, "cold inventory unexpectedly reused");
            persisted = inventory.publish();
        }
        if (persisted)
        {
            {
                ps2_backend::c_incremental_inventory warm_inventory(proof, scope);
                const auto result = warm_inventory.verify(files);
                require(result.reused == 1 && result.hashed == 0, "sealed proof was not reused");
            }
            {
                ps2_backend::c_incremental_inventory foreign(proof, std::string(64, 'b'));
                require(foreign.verify(files).hashed == 1, "foreign proof scope reused");
            }
            // A new process/object must not accept edited proof bytes.
            write(proof, "invalid");
            ps2_backend::c_incremental_inventory corrupt(proof, scope);
            require(corrupt.verify(files).hashed == 1, "corrupt proof reused");
            require(corrupt.publish(), "cannot replace invalid proof");
        }
        {
            ps2_backend::c_incremental_inventory failed(proof, scope);
            write(path, "modified");
            refused([&]() { (void)failed.verify(files); });
            require(!failed.publish(), "failed inventory published");
            write(path, "original");
        }
        const auto alias = root / "alias.bin";
#ifdef _WIN32
        wchar_t filesystem[32]{};
        const bool local_ntfs = GetDriveTypeW(path.root_path().c_str()) == DRIVE_FIXED &&
            GetVolumeInformationW(path.root_path().c_str(), nullptr, 0, nullptr, nullptr, nullptr,
                filesystem, static_cast<DWORD>(std::size(filesystem))) != 0 &&
            std::wstring_view(filesystem) == L"NTFS";
        if (local_ntfs)
        {
            std::filesystem::create_hard_link(path, alias);
        }
#endif
        {
            ps2_backend::c_authenticated_file artifact(path, expected);
            artifact.verify();
#ifdef _WIN32
            require(!local_ntfs || artifact.guarded(), "local NTFS fixture should be protected");
#endif
            if (artifact.guarded())
            {
                require(std::filesystem::exists(alias), "guarded fixture alias missing");
                refused([&]() { write(path, "modified"); });
                refused([&]() { write(alias, "modified"); });
                std::error_code error;
                std::filesystem::rename(path, root / "moved.bin", error);
                require(static_cast<bool>(error), "guarded rename succeeded");
                error.clear();
                std::filesystem::remove(path, error);
                require(static_cast<bool>(error), "guarded deletion succeeded");
                artifact.verify();
            }
            else
            {
                const auto stamp = std::filesystem::last_write_time(path);
                write(path, "modified");
                std::filesystem::last_write_time(path, stamp);
                refused([&]() { artifact.verify(); });
                write(path, "original");
                artifact.verify();
            }
        }
        // Release must restore ordinary write and delete access.
        std::filesystem::remove(alias);
        write(path, "modified");
        refused([&]() { ps2_backend::c_authenticated_file invalid(path, expected); });
        write(path, "original");
#ifdef _WIN32
        // An existing writer precludes the protected sharing mode. Verify
        // the full-hash fallback rather than treating an open file as trusted.
        const auto writer = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        require(writer != INVALID_HANDLE_VALUE, "fixture writer open failed");
        try
        {
            ps2_backend::c_authenticated_file fallback(path, expected);
            require(!fallback.guarded(), "writer should preclude guard");
            DWORD count{};
            require(WriteFile(writer, "modified", 8, &count, nullptr) != 0 && count == 8 &&
                FlushFileBuffers(writer) != 0, "fixture writer failed");
            refused([&]() { fallback.verify(); });
        }
        catch (...)
        {
            CloseHandle(writer);
            throw;
        }
        CloseHandle(writer);
#endif
        std::filesystem::remove_all(root);
        std::cout << "session artifact authentication passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
