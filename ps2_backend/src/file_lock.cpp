#include "ps2_backend/file_lock.h"

#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ps2_backend
{
    struct c_file_lock::s_impl
    {
#ifdef _WIN32
        HANDLE m_handle = INVALID_HANDLE_VALUE;
        ~s_impl()
        {
            if (m_handle != INVALID_HANDLE_VALUE)
            {
                CloseHandle(m_handle);
            }
        }
#else
        int m_fd = -1;
        ~s_impl()
        {
            if (m_fd >= 0)
            {
                close(m_fd);
            }
        }
#endif
    };

    c_file_lock::c_file_lock(const std::filesystem::path& raw)
        : m_impl(std::make_unique<s_impl>())
    {
        const auto path = std::filesystem::absolute(raw).lexically_normal();
        if (std::filesystem::canonical(path.parent_path()) != path.parent_path())
        {
            throw std::runtime_error("redirected lock parent");
        }
#ifdef _WIN32
        m_impl->m_handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        OVERLAPPED offset{};
        if (m_impl->m_handle == INVALID_HANDLE_VALUE ||
            !GetFileInformationByHandle(m_impl->m_handle, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0 ||
            GetFileType(m_impl->m_handle) != FILE_TYPE_DISK ||
            !LockFileEx(m_impl->m_handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                0, 1, 0, &offset))
        {
            throw std::runtime_error("shared cache lock unavailable or in use");
        }
        if (info.nFileSizeHigh == 0 && info.nFileSizeLow == 0)
        {
            const char zero = '\0';
            DWORD written{};
            if (!WriteFile(m_impl->m_handle, &zero, 1, &written, nullptr) || written != 1)
            {
                throw std::runtime_error("cannot initialize lock byte");
            }
        }
#else
        m_impl->m_fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
        struct stat info{};
        if (m_impl->m_fd < 0 || fstat(m_impl->m_fd, &info) != 0 ||
            !S_ISREG(info.st_mode) || flock(m_impl->m_fd, LOCK_EX | LOCK_NB) != 0)
        {
            throw std::runtime_error("shared cache lock unavailable or in use");
        }
        if (info.st_size == 0 && write(m_impl->m_fd, "\0", 1) != 1)
        {
            throw std::runtime_error("cannot initialize lock byte");
        }
#endif
    }

    c_file_lock::~c_file_lock() = default;

    std::filesystem::path shared_ir_lock_path(const std::filesystem::path& metadata)
    {
        const auto path = std::filesystem::absolute(metadata).lexically_normal();
        const auto ir = path.parent_path();
        const auto root = ir.parent_path();
        if (ir.filename() != "ir" || path.filename() != "ee_functions.json" ||
            std::filesystem::canonical(ir) != ir || root.filename().empty())
        {
            throw std::runtime_error("native locking requires actual canonical shared IR directory");
        }
        auto name = root.filename();
        name += ".ee-ir.lock";
        return root.parent_path() / name;
    }
}
