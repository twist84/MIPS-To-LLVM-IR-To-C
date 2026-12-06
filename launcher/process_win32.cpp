#include "process_win32.h"
#include "protocol.h"

#include <windows.h>
#include <shobjidl.h>

#include <limits>
#include <cmath>
#include <string>

namespace launcher
{
    namespace
    {
        std::wstring widen(const std::string& text)
        {
            if (text.empty() || text.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
            {
                return {};
            }
            const int size = static_cast<int>(text.size());
            const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
            if (count <= 0)
            {
                return {};
            }
            std::wstring result(static_cast<std::size_t>(count), L'\0');
            if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, result.data(), count) != count)
            {
                return {};
            }
            return result;
        }
    }

    bool replace_file(const std::filesystem::path& temporary,
                      const std::filesystem::path& destination)
    {
        return MoveFileExW(temporary.c_str(), destination.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    }

    std::optional<std::string> browse_path(void* parent_handle, bool directory,
                                           const std::string& initial, bool output)
    {
        const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (FAILED(init))
        {
            return std::nullopt;
        }
        std::optional<std::string> result;
        IFileDialog* dialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(output ? CLSID_FileSaveDialog : CLSID_FileOpenDialog,
                                        nullptr, CLSCTX_INPROC_SERVER, IID_IFileDialog,
                                        reinterpret_cast<void**>(&dialog))))
        {
            FILEOPENDIALOGOPTIONS options{};
            if (SUCCEEDED(dialog->GetOptions(&options)) &&
                SUCCEEDED(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                             (directory ? FOS_PICKFOLDERS : output ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST))))
            {
                const auto wide = widen(initial);
                if (!wide.empty())
                {
                    std::error_code error;
                    auto folder = std::filesystem::absolute(std::filesystem::path(wide), error);
                    if (!error && !directory)
                    {
                        folder = folder.parent_path();
                    }
                    IShellItem* item = nullptr;
                    if (!error && SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr,
                                                                         IID_IShellItem, reinterpret_cast<void**>(&item))))
                    {
                        dialog->SetFolder(item);
                        item->Release();
                    }
                }
                if (SUCCEEDED(dialog->Show(static_cast<HWND>(parent_handle))))
                {
                    IShellItem* item = nullptr;
                    if (SUCCEEDED(dialog->GetResult(&item)))
                    {
                        PWSTR value = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &value)))
                        {
                            const auto utf8 = std::filesystem::path(value).u8string();
                            result = std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
                            CoTaskMemFree(value);
                        }
                        item->Release();
                    }
                }
            }
            dialog->Release();
        }
        CoUninitialize();
        return result;
    }

    std::filesystem::path windows_fonts_directory()
    {
        wchar_t directory[32768]{};
        const UINT length = GetWindowsDirectoryW(directory, 32768u);
        if (length == 0u || length >= 32768u)
        {
            return {};
        }
        return std::filesystem::path(directory) / L"Fonts";
    }

    void size_default_window(void* window_handle, float dpi_scale)
    {
        if (!std::isfinite(dpi_scale) || dpi_scale <= 1.0f)
        {
            return;
        }
        const auto handle = static_cast<HWND>(window_handle);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        RECT outer{}, client{};
        if (!GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor) ||
            !GetWindowRect(handle, &outer) || !GetClientRect(handle, &client))
        {
            return;
        }
        const int border_width = static_cast<int>(outer.right - outer.left - client.right);
        const int border_height = static_cast<int>(outer.bottom - outer.top - client.bottom);
        const int work_width = static_cast<int>(monitor.rcWork.right - monitor.rcWork.left);
        const int work_height = static_cast<int>(monitor.rcWork.bottom - monitor.rcWork.top);
        const float scale = std::clamp(dpi_scale, 1.0f, 3.0f);
        const int width = std::min(work_width, static_cast<int>(std::lround(1440.0f * scale)) + border_width);
        const int height = std::min(work_height, static_cast<int>(std::lround(900.0f * scale)) + border_height);
        const int x = static_cast<int>(monitor.rcWork.left) + (work_width - width) / 2;
        const int y = static_cast<int>(monitor.rcWork.top) + (work_height - height) / 2;
        SetWindowPos(handle, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    std::optional<s_window_placement> get_window_placement(void* window_handle)
    {
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (!GetWindowPlacement(static_cast<HWND>(window_handle), &placement))
        {
            return std::nullopt;
        }
        const auto& rect = placement.rcNormalPosition;
        return s_window_placement{static_cast<int>(rect.left), static_cast<int>(rect.top),
            static_cast<int>(rect.right - rect.left), static_cast<int>(rect.bottom - rect.top),
            placement.showCmd == SW_SHOWMAXIMIZED || (placement.flags & WPF_RESTORETOMAXIMIZED) != 0};
    }

    bool restore_window_placement(void* window_handle, const s_window_placement& saved)
    {
        const auto handle = static_cast<HWND>(window_handle);
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (!GetWindowPlacement(handle, &placement))
        {
            return false;
        }
        // WINDOWPLACEMENT uses workspace coordinates. Windows adjusts an
        // off-screen normal rectangle when the display configuration changes.
        placement.flags = 0;
        placement.showCmd = saved.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        placement.rcNormalPosition = {saved.x, saved.y, saved.x + saved.width, saved.y + saved.height};
        return SetWindowPlacement(handle, &placement) != FALSE;
    }

    unsigned long process_id()
    {
        return GetCurrentProcessId();
    }

    c_process::~c_process()
    {
        reset();
    }

    bool c_process::active() const
    {
        return m_process_handle != nullptr;
    }

    bool c_process::owns_window(void* window_handle) const
    {
        DWORD pid = 0;
        if (!m_job_handle || !GetWindowThreadProcessId(static_cast<HWND>(window_handle), &pid))
        {
            return false;
        }
        const HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
        if (!process)
        {
            return false;
        }
        BOOL member = FALSE;
        const bool result = IsProcessInJob(process, m_job_handle, &member) != FALSE && member != FALSE;
        CloseHandle(process);
        return result;
    }

    void c_process::reset()
    {
        if (m_job_handle)
        {
            CloseHandle(m_job_handle);
            m_job_handle = nullptr;
        }
        if (m_process_handle)
        {
            CloseHandle(m_process_handle);
            m_process_handle = nullptr;
        }
    }

    void c_process::terminate()
    {
        if (m_job_handle)
        {
            TerminateJobObject(m_job_handle, 1);
        }
    }

    std::optional<unsigned long> c_process::poll()
    {
        if (!active() || WaitForSingleObject(m_process_handle, 0) != WAIT_OBJECT_0)
        {
            return std::nullopt;
        }
        DWORD code = 1;
        GetExitCodeProcess(m_process_handle, &code);
        reset();
        return code;
    }

    bool c_process::start(const std::vector<std::string>& args, const std::filesystem::path& log,
                          std::string& error)
    {
        if (active() || args.empty())
        {
            error = "A process is already active or no command was supplied.";
            return false;
        }
        std::wstring command;
        for (const auto& arg : args)
        {
            const auto wide = widen(arg);
            if ((!arg.empty() && wide.empty()) || arg.find('\0') != std::string::npos)
            {
                error = "Invalid UTF-8 process argument.";
                return false;
            }
            if (!command.empty())
            {
                command.push_back(L' ');
            }
            command += quote_argument(wide);
        }
        SECURITY_ATTRIBUTES security{};
        security.nLength = sizeof(security);
        security.bInheritHandle = TRUE;
        const HANDLE output = CreateFileW(log.c_str(), GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, &security, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const HANDLE input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
            &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        bool success = false;
        PROCESS_INFORMATION process{};
        if (output != INVALID_HANDLE_VALUE && input != INVALID_HANDLE_VALUE && job &&
            SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        {
            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            startup.dwFlags = STARTF_USESTDHANDLES;
            startup.hStdInput = input;
            startup.hStdOutput = output;
            startup.hStdError = output;
            if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                               CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &process))
            {
                if (AssignProcessToJobObject(job, process.hProcess) &&
                    ResumeThread(process.hThread) != static_cast<DWORD>(-1))
                {
                    m_process_handle = process.hProcess;
                    m_job_handle = job;
                    job = nullptr;
                    success = true;
                }
                else
                {
                    TerminateProcess(process.hProcess, 1);
                    CloseHandle(process.hProcess);
                }
                CloseHandle(process.hThread);
            }
        }
        const DWORD failure = GetLastError();
        if (output != INVALID_HANDLE_VALUE)
        {
            CloseHandle(output);
        }
        if (input != INVALID_HANDLE_VALUE)
        {
            CloseHandle(input);
        }
        if (job)
        {
            CloseHandle(job);
        }
        if (!success)
        {
            error = "Process launch failed (Win32 " + std::to_string(failure) + ").";
        }
        return success;
    }
}
