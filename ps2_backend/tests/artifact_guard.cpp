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
        const auto path = root / "artifact.bin";
        write(path, "original");
        const auto expected = ps2_backend::digest_regular_file(path).sha256;
        refused([&]() { ps2_backend::c_authenticated_file invalid(path, std::string(64, '0')); });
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
