#include "ps2_backend/process.h"
#include "ps2_backend/file_lock.h"
#include "ps2_backend/inventory.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <array>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>
#include <type_traits>
#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <cstdio>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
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

        bool runtime_key(std::string_view key)
        {
            return key.starts_with("PS2_") || key.starts_with("EE_WEBGPU_") ||
                key == "LLVM_PROFILE_FILE";
        }

        void validate_request(const s_process_request& request)
        {
            require(request.timeout_ms <= 86400000u, "process timeout exceeds one day");
            require(request.arguments.size() <= 4096 && request.environment.size() <= 256,
                "process request exceeds argument limit");
            for (const auto& arg : request.arguments)
            {
                require(arg.size() <= 32768 && arg.find('\0') == arg.npos, "invalid process argument");
            }
            for (const auto& [key, value] : request.environment)
            {
                require(runtime_key(key) && key.size() <= 128 &&
                    std::all_of(key.begin(), key.end(), [](char ch)
                    {
                        return (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_';
                    }) && value.size() <= 32768 && value.find('\0') == value.npos,
                    "invalid runtime environment override");
            }
        }

#ifdef _WIN32
        class c_handle
        {
        public:
            explicit c_handle(HANDLE handle = nullptr) : m_handle(handle) {}
            ~c_handle()
            {
                if (valid())
                {
                    CloseHandle(m_handle);
                }
            }
            c_handle(const c_handle&) = delete;
            c_handle& operator=(const c_handle&) = delete;
            bool valid() const { return m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE; }
            HANDLE get() const { return m_handle; }
        private:
            HANDLE m_handle;
        };

        std::wstring widen(std::string_view text)
        {
            if (text.empty())
            {
                return {};
            }
            const auto size = static_cast<int>(text.size());
            const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
            require(count > 0, "invalid UTF-8 process argument");
            std::wstring result(static_cast<std::size_t>(count), L'\0');
            require(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size,
                result.data(), count) == count, "cannot decode process argument");
            return result;
        }

        std::wstring quote(std::wstring_view argument)
        {
            // Windows CRT quoting: double backslashes immediately before
            // quotes, and before the terminating quote.
            std::wstring result = L"\"";
            std::size_t slashes = 0;
            for (const wchar_t ch : argument)
            {
                if (ch == L'\\')
                {
                    ++slashes;
                    continue;
                }
                result.append(ch == L'"' ? 2 * slashes + 1 : slashes, L'\\');
                result.push_back(ch);
                slashes = 0;
            }
            result.append(2 * slashes, L'\\');
            result.push_back(L'"');
            return result;
        }

        struct s_env_less
        {
            bool operator()(const std::wstring& a, const std::wstring& b) const
            {
                return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
            }
        };

        bool inherited_runtime(std::wstring key)
        {
            for (auto& ch : key)
            {
                if (ch >= L'a' && ch <= L'z')
                {
                    ch = static_cast<wchar_t>(ch - L'a' + L'A');
                }
            }
            return key.starts_with(L"PS2_") || key.starts_with(L"EE_WEBGPU_") ||
                key == L"LLVM_PROFILE_FILE";
        }

        std::wstring environment_block(const t_options& overrides)
        {
            const auto free_block = [](wchar_t* data) { FreeEnvironmentStringsW(data); };
            const std::unique_ptr<wchar_t, decltype(free_block)> raw(GetEnvironmentStringsW(), free_block);
            require(raw != nullptr, "cannot read inherited environment");
            std::map<std::wstring, std::wstring, s_env_less> values;
            for (auto item = raw.get(); *item != L'\0';)
            {
                const std::wstring entry(item);
                item += entry.size() + 1;
                const auto split = entry.find(L'=', 1);
                if (split != entry.npos)
                {
                    auto key = entry.substr(0, split);
                    if (!inherited_runtime(key))
                    {
                        values.emplace(std::move(key), entry.substr(split + 1));
                    }
                }
            }
            for (const auto& [key, value] : overrides)
            {
                values[widen(key)] = widen(value);
            }
            std::wstring block;
            for (const auto& [key, value] : values)
            {
                block += key + L"=" + value;
                block.push_back(L'\0');
            }
            block.push_back(L'\0');
            if (block.size() == 1)
            {
                block.push_back(L'\0');
            }
            return block;
        }

        s_process_result run_owned(const s_process_request& request,
            const std::filesystem::path& executable, const std::filesystem::path& cwd,
            const std::filesystem::path& log)
        {
            std::wstring command = quote(executable.native());
            for (const auto& arg : request.arguments)
            {
                command += L" " + quote(widen(arg));
            }
            require(command.size() < 32767, "Windows process command too long");
            auto env = environment_block(request.environment);
            SECURITY_ATTRIBUTES security{};
            security.nLength = sizeof(security);
            security.bInheritHandle = TRUE;
            const c_handle output(CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                &security, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
            const c_handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            const c_handle job(CreateJobObjectW(nullptr, nullptr));
            require(output.valid() && input.valid() && job.valid(), "cannot open process log, input or job");
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            require(SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                &limits, sizeof(limits)) != 0, "cannot configure process job");

            SIZE_T bytes = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
            require(bytes != 0, "cannot size process attributes");
            std::vector<std::max_align_t> storage((bytes + sizeof(std::max_align_t) - 1) /
                sizeof(std::max_align_t));
            const auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
            require(InitializeProcThreadAttributeList(attributes, 1, 0, &bytes) != 0,
                "cannot initialize process attributes");
            const auto delete_attributes = [](LPPROC_THREAD_ATTRIBUTE_LIST value)
            {
                DeleteProcThreadAttributeList(value);
            };
            const std::unique_ptr<std::remove_pointer_t<LPPROC_THREAD_ATTRIBUTE_LIST>,
                decltype(delete_attributes)> owned_attributes(attributes, delete_attributes);
            HANDLE handles[]{input.get(), output.get()};
            require(UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                handles, sizeof(handles), nullptr, nullptr) != 0, "cannot restrict inherited handles");

            STARTUPINFOEXW startup{};
            startup.StartupInfo.cb = sizeof(startup);
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdInput = input.get();
            startup.StartupInfo.hStdOutput = output.get();
            startup.StartupInfo.hStdError = output.get();
            startup.lpAttributeList = attributes;
            PROCESS_INFORMATION process{};
            require(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT |
                EXTENDED_STARTUPINFO_PRESENT, env.data(), cwd.c_str(), &startup.StartupInfo,
                &process) != 0, "cannot create suspended child process");
            const c_handle child(process.hProcess), thread(process.hThread);
            if (!AssignProcessToJobObject(job.get(), child.get()) ||
                ResumeThread(thread.get()) == static_cast<DWORD>(-1))
            {
                TerminateProcess(child.get(), 1);
                WaitForSingleObject(child.get(), INFINITE);
                throw std::runtime_error("cannot assign or resume owned child");
            }
            DWORD status = WAIT_FAILED;
            DWORD code = 1;
            std::exception_ptr failure;
            try
            {
                const auto start = std::chrono::steady_clock::now();
                for (;;)
                {
                    status = WaitForSingleObject(child.get(), 5);
                    require(status == WAIT_OBJECT_0 || status == WAIT_TIMEOUT, "child wait failed");
                    if (status == WAIT_OBJECT_0)
                    {
                        require(GetExitCodeProcess(child.get(), &code) != 0, "cannot read child exit status");
                        break;
                    }
                    if (request.timeout_ms != 0 && std::chrono::steady_clock::now() - start >=
                        std::chrono::milliseconds(request.timeout_ms))
                    {
                        break;
                    }
                    if (request.on_poll)
                    {
                        request.on_poll();
                    }
                }
            }
            catch (...)
            {
                failure = std::current_exception();
            }
            // Kill any remaining descendants before releasing the session lock.
            require(TerminateJobObject(job.get(), 1) != 0, "cannot terminate owned process job");
            require(WaitForSingleObject(child.get(), INFINITE) == WAIT_OBJECT_0, "child termination wait failed");
            for (;;)
            {
                JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
                require(QueryInformationJobObject(job.get(), JobObjectBasicAccountingInformation,
                    &accounting, sizeof(accounting), nullptr) != 0, "cannot query owned job");
                if (accounting.ActiveProcesses == 0)
                {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            if (failure)
            {
                std::rethrow_exception(failure);
            }
            return {static_cast<std::uint32_t>(code), status == WAIT_TIMEOUT};
        }
#else
        class c_fd
        {
        public:
            explicit c_fd(int fd) : m_fd(fd) {}
            ~c_fd()
            {
                if (m_fd >= 0)
                {
                    close(m_fd);
                }
            }
            c_fd(const c_fd&) = delete;
            c_fd& operator=(const c_fd&) = delete;
            int get() const { return m_fd; }
        private:
            int m_fd;
        };

        s_process_result run_owned(const s_process_request& request,
            const std::filesystem::path& executable, const std::filesystem::path& cwd,
            const std::filesystem::path& log)
        {
            t_options values;
            for (char** item = environ; *item != nullptr; ++item)
            {
                const std::string entry(*item);
                const auto split = entry.find('=');
                if (split != entry.npos && !runtime_key(std::string_view(entry).substr(0, split)))
                {
                    values[entry.substr(0, split)] = entry.substr(split + 1);
                }
            }
            for (const auto& [key, value] : request.environment)
            {
                values[key] = value;
            }
            std::vector<std::string> env;
            for (const auto& [key, value] : values)
            {
                env.push_back(key + "=" + value);
            }
            std::vector<std::string> args{executable.string()};
            args.insert(args.end(), request.arguments.begin(), request.arguments.end());
            std::vector<char*> argv, envp;
            for (auto& arg : args)
            {
                argv.push_back(arg.data());
            }
            for (auto& entry : env)
            {
                envp.push_back(entry.data());
            }
            argv.push_back(nullptr);
            envp.push_back(nullptr);

            const c_fd output(open(log.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
            const c_fd input(open("/dev/null", O_RDONLY | O_CLOEXEC));
            require(output.get() >= 3 && input.get() >= 3, "cannot open process log or input");
            // All child operations before exec are async-signal-safe.
            const pid_t pid = fork();
            require(pid >= 0, "cannot fork child");
            if (pid == 0)
            {
                if (setpgid(0, 0) != 0 || chdir(cwd.c_str()) != 0 ||
                    dup2(input.get(), STDIN_FILENO) < 0 ||
                    dup2(output.get(), STDOUT_FILENO) < 0 ||
                    dup2(output.get(), STDERR_FILENO) < 0)
                {
                    _exit(126);
                }
                execve(executable.c_str(), argv.data(), envp.data());
                _exit(127);
            }
            // Also establish the group in the parent to close the startup race.
            if (setpgid(pid, pid) != 0 && errno != EACCES && errno != ESRCH)
            {
                kill(pid, SIGKILL);
                while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
                throw std::runtime_error("cannot establish child process group");
            }
            const auto start = std::chrono::steady_clock::now();
            bool timed_out = false;
            bool wait_failed = false;
            std::exception_ptr failure;
            for (;;)
            {
                siginfo_t info{};
                if (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOHANG | WNOWAIT) != 0)
                {
                    if (errno == EINTR)
                    {
                        continue;
                    }
                    wait_failed = true;
                    break;
                }
                if (info.si_pid == pid)
                {
                    break;
                }
                if (request.timeout_ms != 0 && std::chrono::steady_clock::now() - start >=
                    std::chrono::milliseconds(request.timeout_ms))
                {
                    timed_out = true;
                    break;
                }
                try
                {
                    if (request.on_poll)
                    {
                        request.on_poll();
                    }
                }
                catch (...)
                {
                    failure = std::current_exception();
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            // Keep the leader unreaped until the group has been signalled.
            const int killed = kill(-pid, SIGKILL);
            if (killed != 0 && errno != ESRCH)
            {
                wait_failed = true;
            }
            if (timed_out || wait_failed || failure)
            {
                kill(pid, SIGKILL);
            }
            int status{};
            pid_t waited;
            do
            {
                waited = waitpid(pid, &status, 0);
            }
            while (waited < 0 && errno == EINTR);
            require(!wait_failed && waited == pid, "child process wait or group termination failed");
            if (failure)
            {
                std::rethrow_exception(failure);
            }
            const auto code = WIFEXITED(status) ? WEXITSTATUS(status) :
                WIFSIGNALED(status) ? 128 + WTERMSIG(status) : 1;
            return {static_cast<std::uint32_t>(timed_out ? 1 : code), timed_out};
        }
#endif
    }

    s_process_result supervise_process(const s_process_request& request)
    {
        validate_request(request);
        require(request.executable.is_absolute() && request.working_directory.is_absolute() &&
            request.log.is_absolute(), "process executable, cwd and log must be absolute");
        const auto executable = request.executable.lexically_normal();
        const auto cwd = request.working_directory.lexically_normal();
        const auto log = request.log.lexically_normal();
        require(std::filesystem::is_directory(cwd) && std::filesystem::canonical(cwd) == cwd &&
            std::filesystem::is_directory(log.parent_path()) &&
            std::filesystem::canonical(log.parent_path()) == log.parent_path(), "invalid process directory");
        (void)digest_regular_file(executable);
        require(!std::filesystem::exists(log) && !std::filesystem::is_symlink(
            std::filesystem::symlink_status(log)), "process log must be fresh");
        std::unique_ptr<c_file_lock> lock;
        if (request.shared_metadata)
        {
            lock = std::make_unique<c_file_lock>(shared_ir_lock_path(*request.shared_metadata));
        }
        if (!request.relay_output)
        {
            return run_owned(request, executable, cwd, log);
        }
#ifdef _WIN32
        // Relay the actual log bytes; the CRT must not translate CRLF
        // into CRCRLF when stdout is redirected to the launcher.
        require(_setmode(_fileno(stdout), _O_BINARY) != -1, "cannot set binary relay output");
#endif
        std::streamoff offset{};
        const auto relay = [&](bool drain)
        {
            std::ifstream input(log, std::ios::binary);
            if (!input)
            {
                return;
            }
            input.seekg(0, std::ios::end);
            const std::streamoff end = input.tellg();
            require(end >= offset, "child log truncated during relay");
            input.seekg(offset);
            std::array<char, 16384> bytes{};
            // At most 256 KiB per poll; never starve the miss protocol.
            for (unsigned i = 0; offset < end && (drain || i < 16u); ++i)
            {
                const auto wanted = std::min<std::streamoff>(
                    static_cast<std::streamoff>(bytes.size()), end - offset);
                input.read(bytes.data(), static_cast<std::streamsize>(wanted));
                const auto count = input.gcount();
                require(count > 0, "child log read failed");
                std::cout.write(bytes.data(), count);
                require(static_cast<bool>(std::cout), "child output relay failed");
                offset += count;
            }
            std::cout.flush();
            require(static_cast<bool>(std::cout), "child output relay flush failed");
        };
        auto forwarded = request;
        forwarded.on_poll = [&]()
        {
            if (request.on_poll)
            {
                request.on_poll();
            }
            relay(false);
        };
        const auto result = run_owned(forwarded, executable, cwd, log);
        relay(true);
        return result;
    }
}
