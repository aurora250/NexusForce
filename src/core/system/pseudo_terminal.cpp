#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/system/pseudo_terminal.hpp>
#ifndef NEFORCE_PLATFORM_WINDOWS
#    include <cerrno>
#    include <csignal>
#    include <cstdlib>
#    include <fcntl.h>
#    include <sys/ioctl.h>
#    include <sys/wait.h>
#    include <unistd.h>
#else
#    include <NeForce/core/string/utf.hpp>
#    include <windef.h>
#    include <WinBase.h>
#    include <WinUser.h>
#    include <handleapi.h>
#    include <heapapi.h>
#    include <libloaderapi.h>
#    include <namedpipeapi.h>
#    include <processthreadsapi.h>
#    include <synchapi.h>

// Older SDKs predate the ConPTY attribute; the value is fixed by the ABI (ProcThreadAttributeValue(22)).
#    ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#        define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE ProcThreadAttributeValue(22, FALSE, TRUE, FALSE)
#    endif
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
#ifdef NEFORCE_PLATFORM_WINDOWS
    // ConPTY lives in kernel32 and only exists on Windows 10 1809+. Resolving it at runtime
    // keeps the library loadable on older systems, where pty::is_supported() reports false.
    struct conpty_api {
        using create_fn = ::HRESULT(WINAPI*)(::COORD, ::HANDLE, ::HANDLE, ::DWORD, ::HANDLE*);
        using resize_fn = ::HRESULT(WINAPI*)(::HANDLE, ::COORD);
        using close_fn = void(WINAPI*)(::HANDLE);

        create_fn create{nullptr};
        resize_fn resize{nullptr};
        close_fn close{nullptr};

        NEFORCE_NODISCARD bool valid() const noexcept {
            return create != nullptr && resize != nullptr && close != nullptr;
        }
    };

    const conpty_api& conpty() {
        static const conpty_api api = [] {
            conpty_api loaded{};
            const ::HMODULE kernel = ::GetModuleHandleW(L"kernel32.dll");
            if (kernel == nullptr) {
                return loaded;
            }
            loaded.create = reinterpret_cast<conpty_api::create_fn>(::GetProcAddress(kernel, "CreatePseudoConsole"));
            loaded.resize = reinterpret_cast<conpty_api::resize_fn>(::GetProcAddress(kernel, "ResizePseudoConsole"));
            loaded.close = reinterpret_cast<conpty_api::close_fn>(::GetProcAddress(kernel, "ClosePseudoConsole"));
            return loaded;
        }();
        return api;
    }

    thread_local bool g_probing_conpty = false;

    struct conpty_probe_scope {
        bool previous = false;

        conpty_probe_scope() noexcept :
        previous(g_probing_conpty) {
            g_probing_conpty = true;
        }

        ~conpty_probe_scope() { g_probing_conpty = previous; }
    };

    ::COORD console_coord(const int columns, const int rows) noexcept {
        ::COORD size{};
        size.X = static_cast<::SHORT>(max(1, columns));
        size.Y = static_cast<::SHORT>(max(1, rows));
        return size;
    }

    bool create_inheritable_pipe(::HANDLE& read_end, ::HANDLE& write_end) {
        ::SECURITY_ATTRIBUTES attributes{};
        attributes.nLength = sizeof(attributes);
        attributes.bInheritHandle = TRUE;
        return ::CreatePipe(&read_end, &write_end, &attributes, 0) != FALSE;
    }

    wstring windows_environment_block(const vector<string>& env) {
        wstring block;
        if (env.empty()) {
            return block;
        }

        flat_unordered_map<string, string> env_map = environment::all_envs();
        for (const auto& item: env) {
            const auto separator = item.find('=');
            if (separator != string::npos && separator > 0) {
                env_map[string(item.view().head(separator))] = string(item.view().tail(separator + 1));
            }
        }

        for (const auto& entry: env_map) {
            block += character::to_wstring((entry.first + "=" + entry.second).view());
            block.push_back(L'\0');
        }
        block.push_back(L'\0');
        return block;
    }
#else
    int set_nonblocking(const int fd) {
        const int flags = ::fcntl(fd, F_GETFL, 0);
        if (flags < 0) {
            return -1;
        }
        return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    void apply_window_size(const int fd, const int columns, const int rows) {
        ::winsize size{};
        size.ws_col = static_cast<unsigned short>(max(1, columns));
        size.ws_row = static_cast<unsigned short>(max(1, rows));
#    ifdef NEFORCE_PLATFORM_MACOS
        char slave_name[128] = {};
        if (::ptsname_r(fd, slave_name, sizeof(slave_name)) == 0 && slave_name[0] != '\0') {
            const int slave = ::open(slave_name, O_RDWR | O_NOCTTY);
            if (slave >= 0) {
                (void) ::ioctl(slave, TIOCSWINSZ, &size);
                ::close(slave);
                return;
            }
        }
#    endif
        (void) ::ioctl(fd, TIOCSWINSZ, &size);
    }

    int decode_status(const int status) noexcept {
        if (WIFEXITED(status)) {
            return WEXITSTATUS(status);
        }
        if (WIFSIGNALED(status)) {
            // Same convention as process::wait(): a signalled child reports a negative code.
            return -static_cast<int>(WTERMSIG(status));
        }
        return -1;
    }

    void notify_parent(const int fd, const int code) noexcept { (void) ::write(fd, &code, sizeof(code)); }

    string resolve_program(const string& executable) {
        const string program = process::search_path(executable);
        if (program.empty()) {
            const error_code error{ENOENT, system_category()};
            NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("executable not found: " + executable, error));
        }
        return program;
    }
#endif

    constexpr native_handle_type invalid_handle =
#ifdef NEFORCE_PLATFORM_WINDOWS
            nullptr;
#else
            -1;
#endif
} // namespace


struct pseudo_terminal::impl {
    native_handle_type handle_ = invalid_handle;
    int child_id_ = 0;
    int exit_code_ = -1;
    bool finished_ = false;
    int columns_ = 80;
    int rows_ = 24;

#ifdef NEFORCE_PLATFORM_WINDOWS
    native_handle_type read_handle_ = invalid_handle;
    native_handle_type write_handle_ = invalid_handle;
    native_handle_type process_handle_ = invalid_handle;
#endif
};

pseudo_terminal::pseudo_terminal() :
impl_(make_unique<impl>()) {}

pseudo_terminal::~pseudo_terminal() {
    close();
    if (!impl_) {
        return;
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (impl_->process_handle_ != invalid_handle) {
        reap(true, -1);
        ::CloseHandle(impl_->process_handle_);
        impl_->process_handle_ = invalid_handle;
    }
#else
    for (int attempt = 0; attempt < 2 && impl_->child_id_ > 0 && !impl_->finished_; ++attempt) {
        reap(true, 1000);
    }
#endif
    impl_->child_id_ = 0;
}

pseudo_terminal::pseudo_terminal(pseudo_terminal&& other) noexcept = default;

pseudo_terminal& pseudo_terminal::operator=(pseudo_terminal&& other) noexcept {
    if (this != &other) {
        close();
        if (impl_) {
#ifdef NEFORCE_PLATFORM_WINDOWS
            if (impl_->process_handle_ != invalid_handle) {
                reap(true, -1);
                ::CloseHandle(impl_->process_handle_);
                impl_->process_handle_ = invalid_handle;
            }
#else
            for (int attempt = 0; attempt < 2 && impl_->child_id_ > 0 && !impl_->finished_; ++attempt) {
                reap(true, 1000);
            }
#endif
            impl_->child_id_ = 0;
        }
        impl_ = move(other.impl_);
    }
    return *this;
}

bool pseudo_terminal::is_supported() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    return conpty().valid();
#else
    return true;
#endif
}

bool pseudo_terminal::is_available() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (!conpty().valid()) {
        return false;
    }
    // CreatePseudoConsole() exists on every Windows 10 1809+ build,
    // but the console host behind it can still be absent or broken: the child may start and
    // exit normally while its output never reaches the pseudoconsole pipe, which would leave
    // callers with an empty tool result. Probe the full data path once and cache the answer.
    static const bool usable = [] {
        const conpty_probe_scope scope;
        try {
            pseudo_terminal probe;
            probe.open(console_size{80, 24});
            probe.start("cmd.exe", {"/c", "echo neforce-pty-probe"});
            string seen;
            int empty_after_exit = 0;
            for (int attempt = 0; attempt < 400; ++attempt) {
                const string chunk = probe.read_available();
                seen += chunk;
                if (seen.contains("neforce-pty-probe")) {
                    return true;
                }
                if (probe.poll_exit() && chunk.empty()) {
                    if (++empty_after_exit >= 100) {
                        break;
                    }
                } else {
                    empty_after_exit = 0;
                }
                ::Sleep(5);
            }
            return false;
        } catch (...) {
            return false;
        }
    }();
    return usable;
#else
    static const bool available = [] {
        const int fd = ::posix_openpt(O_RDWR | O_NOCTTY);
        if (fd < 0) {
            return false;
        }
        ::close(fd);
        return true;
    }();
    return available;
#endif
}

void pseudo_terminal::open(const console_size size) {
    close();

#ifdef NEFORCE_PLATFORM_WINDOWS
    if (!conpty().valid()) {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("ConPTY requires Windows 10 1809 or newer"));
    }
    if (!g_probing_conpty && !is_available()) {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("pseudo terminal is not available in this environment"));
    }

    impl_->columns_ = max(1, size.width);
    impl_->rows_ = max(1, size.height);

    ::HANDLE input_read = nullptr;
    ::HANDLE input_write = nullptr;
    ::HANDLE output_read = nullptr;
    ::HANDLE output_write = nullptr;

    if (!create_inheritable_pipe(input_read, input_write) || !create_inheritable_pipe(output_read, output_write)) {
        if (input_read != nullptr) {
            ::CloseHandle(input_read);
        }
        if (input_write != nullptr) {
            ::CloseHandle(input_write);
        }
        if (output_read != nullptr) {
            ::CloseHandle(output_read);
        }
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception(last_error()));
    }

    // The pseudo console owns the child side of both pipes;
    // the parent keeps the write side of the input pipe and the read side of the output pipe.
    ::HANDLE pseudo = nullptr;
    const ::HRESULT result =
            conpty().create(console_coord(impl_->columns_, impl_->rows_), input_read, output_write, 0, &pseudo);
    if (result != S_OK || pseudo == nullptr) {
        ::CloseHandle(input_read);
        ::CloseHandle(input_write);
        ::CloseHandle(output_read);
        ::CloseHandle(output_write);
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("CreatePseudoConsole failed", last_error()));
    }

    (void) ::SetHandleInformation(input_write, HANDLE_FLAG_INHERIT, 0);
    (void) ::SetHandleInformation(output_read, HANDLE_FLAG_INHERIT, 0);
    ::CloseHandle(input_read);
    ::CloseHandle(output_write);

    impl_->handle_ = pseudo;
    impl_->write_handle_ = input_write;
    impl_->read_handle_ = output_read;
#else
    impl_->columns_ = max(1, size.width);
    impl_->rows_ = max(1, size.height);

    impl_->handle_ = ::posix_openpt(O_RDWR | O_NOCTTY);
    if (impl_->handle_ < 0) {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("posix_openpt failed"));
    }
    if (::grantpt(impl_->handle_) != 0 || ::unlockpt(impl_->handle_) != 0) {
        ::close(impl_->handle_);
        impl_->handle_ = -1;
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("grantpt/unlockpt failed"));
    }
    (void) set_nonblocking(impl_->handle_);
    apply_window_size(impl_->handle_, impl_->columns_, impl_->rows_);
#endif
}

void pseudo_terminal::start(const string& executable, const vector<string>& args, const path& work_dir,
                            const vector<string>& env, const bool merged_stderr) {
    if (impl_->handle_ == invalid_handle) {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("pseudo terminal is not open"));
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    if (!impl_->finished_ && impl_->process_handle_ != nullptr) {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("a child process is already running on this terminal"));
    }
    // A finished child keeps its handle so the exit code stays readable; drop it before the
    // next start() overwrites the field, otherwise every restart leaks one process handle.
    if (impl_->process_handle_ != invalid_handle) {
        ::CloseHandle(impl_->process_handle_);
        impl_->process_handle_ = invalid_handle;
    }
    // A terminal exposes a single data stream, so stderr is always merged.
    ignore = merged_stderr;

    const string command_line = process::build_command_line(executable, args);
    const wstring wide_command = character::to_wstring(command_line.view());
    const wstring wide_directory = character::to_wstring(work_dir.view());
    const wstring env_block = windows_environment_block(env);

    ::SIZE_T attribute_bytes = 0;
    (void) ::InitializeProcThreadAttributeList(nullptr, 1, 0, &attribute_bytes);
    auto* const attributes =
            static_cast<::LPPROC_THREAD_ATTRIBUTE_LIST>(::HeapAlloc(::GetProcessHeap(), 0, attribute_bytes));
    if (attributes == nullptr) {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("failed to allocate the process attribute list"));
    }

    struct attribute_guard {
        ::LPPROC_THREAD_ATTRIBUTE_LIST list;

        ~attribute_guard() {
            ::DeleteProcThreadAttributeList(list);
            (void) ::HeapFree(::GetProcessHeap(), 0, list);
        }
    };

    if (::InitializeProcThreadAttributeList(attributes, 1, 0, &attribute_bytes) == FALSE) {
        (void) ::HeapFree(::GetProcessHeap(), 0, attributes);
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception(last_error()));
    }

    const attribute_guard guard{attributes};
    // UpdateProcThreadAttribute copies cbSize bytes from lpValue; PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
    // expects the HPCON handle value itself, not the address of the variable holding it.
    ::HANDLE pseudo = impl_->handle_;
    if (::UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, static_cast<::PVOID>(pseudo),
                                    sizeof(pseudo), nullptr, nullptr) == FALSE) {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception(last_error()));
    }

    ::STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes;

    ::PROCESS_INFORMATION info{};
    ::DWORD flags = EXTENDED_STARTUPINFO_PRESENT;
    wchar_t* environment = nullptr;
    if (!env_block.empty()) {
        // The block is a sequence of UTF-16 "key=value" entries ending with two terminators.
        environment = const_cast<wchar_t*>(env_block.data());
        flags |= CREATE_UNICODE_ENVIRONMENT;
    }

    if (::CreateProcessW(nullptr, const_cast<wchar_t*>(wide_command.view().data()), nullptr, nullptr, FALSE, flags,
                         environment, work_dir.empty() ? nullptr : wide_directory.view().data(), &startup.StartupInfo,
                         &info) == FALSE) {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception(last_error()));
    }

    ::CloseHandle(info.hThread);
    impl_->process_handle_ = info.hProcess;
    impl_->child_id_ = static_cast<int>(info.dwProcessId);

#else
    if (!impl_->finished_ && impl_->child_id_ > 0) {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("a child process is already running on this terminal"));
    }
    // A terminal exposes a single data stream, so stderr is always merged;
    // the flag only keeps the signature in sync with the pipe based process_watcher mode.
    ignore = merged_stderr;

    // Resolve through PATH with the shared helper:
    // the program is looked up here instead of in the child,
    // so a missing executable is reported by start() and not as a silent 127.
    const string program = resolve_program(executable);

    char slave_buffer[128];
    slave_buffer[0] = '\0';
    if (::ptsname_r(impl_->handle_, slave_buffer, sizeof(slave_buffer)) != 0 || slave_buffer[0] == '\0') {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("ptsname failed"));
    }

    const string slave_path(slave_buffer);
    const int slave = ::open(slave_path.view().data(), O_RDWR | O_NOCTTY);
    if (slave < 0) {
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception("failed to open the pseudo terminal slave"));
    }

    vector<string> argv_storage;
    argv_storage.reserve(args.size() + 2);
    argv_storage.push_back(executable);
    for (const auto& arg: args) {
        argv_storage.push_back(arg);
    }
    vector<char*> argv;
    argv.reserve(argv_storage.size() + 1);
    for (auto& item: argv_storage) {
        argv.push_back(const_cast<char*>(item.view().data()));
    }
    argv.push_back(nullptr);

    // Merge the caller's variables over the current environment and exec with the complete
    // block, mirroring process::start(): no putenv() mutation inside the child.
    vector<string> env_storage;
    vector<char*> envp;
    if (!env.empty()) {
        flat_unordered_map<string, string> env_map = environment::all_envs();
        for (const auto& item: env) {
            const string::size_type separator = item.find('=');
            if (separator != string::npos && separator > 0) {
                env_map[item.head(separator)] = item.tail(separator + 1);
            }
        }
        env_storage.reserve(env_map.size());
        for (const auto& entry: env_map) {
            env_storage.push_back(entry.first + "=" + entry.second);
        }
        envp.reserve(env_storage.size() + 1);
        for (auto& item: env_storage) {
            envp.push_back(item.data());
        }
        envp.push_back(nullptr);
    }

    int notify[2] = {-1, -1};
#    ifdef NEFORCE_PLATFORM_MACOS
    if (::pipe(notify) == -1) {
        ::close(slave);
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception(last_error()));
    }
    ::fcntl(notify[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(notify[1], F_SETFD, FD_CLOEXEC);
#    else
    if (::pipe2(notify, O_CLOEXEC) == -1) {
        ::close(slave);
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception(last_error()));
    }
#    endif

    const ::pid_t pid = ::fork();
    if (pid < 0) {
        ::close(notify[0]);
        ::close(notify[1]);
        ::close(slave);
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception(last_error()));
    }

    if (pid == 0) {
        ::close(notify[0]);
        // Become the session leader and take the slave as the controlling terminal so that isatty(),
        // job control and ^C behave exactly like on a real terminal.
        if (::setsid() < 0) {
            notify_parent(notify[1], errno);
            ::_exit(127);
        }
        if (::ioctl(slave, TIOCSCTTY, 0) != 0) {
            notify_parent(notify[1], errno);
            ::_exit(127);
        }
        if (::dup2(slave, STDIN_FILENO) < 0 || ::dup2(slave, STDOUT_FILENO) < 0 || ::dup2(slave, STDERR_FILENO) < 0) {
            notify_parent(notify[1], errno);
            ::_exit(127);
        }
        if (slave > STDERR_FILENO) {
            ::close(slave);
        }
        ::close(impl_->handle_);

        if (!work_dir.empty() && ::chdir(work_dir.view().data()) != 0) {
            notify_parent(notify[1], errno);
            ::_exit(127);
        }

        if (!envp.empty()) {
            ::execve(program.view().data(), argv.data(), envp.data());
        } else {
            ::execv(program.view().data(), argv.data());
        }
        notify_parent(notify[1], errno);
        ::_exit(127);
    }

    ::close(slave);
    ::close(notify[1]);

    int child_errno = 0;
    const ssize_t notified = ::read(notify[0], &child_errno, sizeof(child_errno));
    ::close(notify[0]);
    if (notified > 0) {
        int status = 0;
        (void) ::waitpid(pid, &status, 0);
        const error_code error{child_errno, system_category()};
        NEFORCE_THROW_EXCEPTION(pseudo_terminal_exception(error));
    }

    impl_->child_id_ = pid;

#endif

    impl_->exit_code_ = -1;
    impl_->finished_ = false;
}

bool pseudo_terminal::is_running() const noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (impl_->process_handle_ == nullptr || impl_->finished_) {
        return false;
    }
    if (::WaitForSingleObject(impl_->process_handle_, 0) == WAIT_TIMEOUT) {
        return true;
    }
    const_cast<pseudo_terminal*>(this)->reap(false, 0);
    return false;
#else
    if (impl_->child_id_ <= 0 || impl_->finished_) {
        return false;
    }
    const_cast<pseudo_terminal*>(this)->reap(false, 0);
    return impl_->child_id_ > 0 && !impl_->finished_;
#endif
}

native_handle_type pseudo_terminal::master_handle() const noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    return impl_->read_handle_;
#else
    return impl_->handle_;
#endif
}

bool pseudo_terminal::is_master_handle_valid() const noexcept { return master_handle() != invalid_handle; }

native_id_type pseudo_terminal::process_id() const noexcept { return static_cast<native_id_type>(impl_->child_id_); }

string pseudo_terminal::read_available() {
    string result;

#ifdef NEFORCE_PLATFORM_WINDOWS
    if (impl_->read_handle_ == nullptr) {
        return result;
    }

    char buffer[4096];
    while (true) {
        ::DWORD available = 0;
        if (::PeekNamedPipe(impl_->read_handle_, nullptr, 0, nullptr, &available, nullptr) == FALSE || available == 0) {
            break;
        }
        ::DWORD read = 0;
        if (::ReadFile(impl_->read_handle_, buffer, sizeof(buffer), &read, nullptr) == FALSE || read == 0) {
            break;
        }
        result.append(buffer, static_cast<size_t>(read));
    }

#else
    if (impl_->handle_ < 0) {
        return result;
    }

    char buffer[4096];
    while (true) {
        const auto n = ::read(impl_->handle_, buffer, sizeof(buffer));
        if (n > 0) {
            result.append(buffer, static_cast<size_t>(n));
            continue;
        }
        break;
    }

#endif

    return result;
}

int pseudo_terminal::read(void* buffer, const size_t size) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (impl_->read_handle_ == nullptr || buffer == nullptr || size == 0) {
        return -1;
    }

    // A raw ReadFile on a pipe blocks, while the POSIX master is non-blocking. Peek first so
    // both platforms report "nothing available" the same way.
    ::DWORD available = 0;
    if (::PeekNamedPipe(impl_->read_handle_, nullptr, 0, nullptr, &available, nullptr) == FALSE || available == 0) {
        return -1;
    }

    ::DWORD read = 0;
    const auto wanted = static_cast<::DWORD>(min(static_cast<size_t>(available), size));
    if (::ReadFile(impl_->read_handle_, buffer, wanted, &read, nullptr) == FALSE) {
        return -1;
    }
    return static_cast<int>(read);
#else
    if (impl_->handle_ < 0) {
        return -1;
    }
    return static_cast<int>(::read(impl_->handle_, buffer, size));
#endif
}

int pseudo_terminal::write(const string_view data) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (impl_->write_handle_ == nullptr || data.empty()) {
        return 0;
    }
    ::DWORD written = 0;
    if (::WriteFile(impl_->write_handle_, data.data(), static_cast<::DWORD>(data.size()), &written, nullptr) == FALSE) {
        return -1;
    }
    return static_cast<int>(written);
#else
    if (impl_->handle_ < 0 || data.empty()) {
        return 0;
    }
    return static_cast<int>(::write(impl_->handle_, data.data(), data.size()));
#endif
}

void pseudo_terminal::resize(const int columns, const int rows) {
    impl_->columns_ = max(1, columns);
    impl_->rows_ = max(1, rows);

    if (impl_->handle_ == invalid_handle) {
        return;
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    (void) conpty().resize(impl_->handle_, console_coord(impl_->columns_, impl_->rows_));
#else
    apply_window_size(impl_->handle_, impl_->columns_, impl_->rows_);
    if (impl_->child_id_ > 0 && !impl_->finished_) {
        (void) ::kill(-impl_->child_id_, SIGWINCH);
    }
#endif
}

void pseudo_terminal::send_control(const char byte) { (void) write(string_view(&byte, 1)); }

void pseudo_terminal::terminate(const system_signal::signal signal) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    ignore = signal;
    // A Windows console application has no signal of its own: terminating the process is the
    // only way to interrupt it, and the pseudo console takes the whole process tree with it.
    if (impl_->process_handle_ != nullptr && !impl_->finished_) {
        (void) ::TerminateProcess(impl_->process_handle_, 1);
    }
#else
    if (impl_->child_id_ > 0 && !impl_->finished_) {
        const int native_signal = system_signal::signal_number(signal);
        (void) ::kill(-impl_->child_id_, native_signal);
        (void) ::kill(impl_->child_id_, native_signal);
    }
#endif
}

void pseudo_terminal::kill() { terminate(system_signal::signal::kill); }

void pseudo_terminal::reap(const bool blocking, const milliseconds timeout) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (impl_->process_handle_ == nullptr || impl_->finished_) {
        return;
    }

    const milliseconds wait = blocking ? (timeout.count() < 0 ? numeric_traits<::DWORD>::max() : timeout) : 0;
    if (::WaitForSingleObject(impl_->process_handle_, static_cast<::DWORD>(wait.count())) != WAIT_OBJECT_0) {
        return;
    }

    ::DWORD code = 0;
    if (::GetExitCodeProcess(impl_->process_handle_, &code) == FALSE) {
        return;
    }
    impl_->exit_code_ = static_cast<int>(code);
    impl_->finished_ = true;

#else
    if (impl_->child_id_ <= 0) {
        return;
    }

    if (!blocking) {
        int status = 0;
        const ::pid_t pid = ::waitpid(impl_->child_id_, &status, WNOHANG);
        if (pid == impl_->child_id_) {
            impl_->exit_code_ = decode_status(status);
            impl_->finished_ = true;
        } else if (pid < 0 && errno == ECHILD) {
            impl_->finished_ = true;
        }
        return;
    }

    if (timeout.count() < 0) {
        int status = 0;
        const ::pid_t pid = ::waitpid(impl_->child_id_, &status, 0);
        if (pid == impl_->child_id_) {
            impl_->exit_code_ = decode_status(status);
            impl_->finished_ = true;
        } else if (pid < 0 && errno == ECHILD) {
            impl_->finished_ = true;
        }
        return;
    }

    constexpr milliseconds step = 5;
    milliseconds waited = 0;
    while (waited <= timeout) {
        int status = 0;
        const ::pid_t pid = ::waitpid(impl_->child_id_, &status, WNOHANG);
        if (pid == impl_->child_id_) {
            impl_->exit_code_ = decode_status(status);
            impl_->finished_ = true;
            return;
        }
        if (pid < 0 && errno == ECHILD) {
            impl_->finished_ = true;
            return;
        }
        waited += step;
        this_thread::sleep_for(step);
    }
#endif
}

int pseudo_terminal::wait(const milliseconds timeout) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (impl_->process_handle_ == nullptr) {
        return impl_->exit_code_;
    }
#else
    if (impl_->child_id_ <= 0) {
        return impl_->exit_code_;
    }
#endif
    if (!impl_->finished_) {
        reap(true, timeout);
    }
    return impl_->finished_ ? impl_->exit_code_ : -1;
}

int pseudo_terminal::exit_code() const noexcept { return impl_->exit_code_; }

bool pseudo_terminal::poll_exit() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (impl_->process_handle_ == nullptr) {
        return true;
    }
#else
    if (impl_->child_id_ <= 0 || impl_->finished_) {
        return true;
    }
#endif
    if (!impl_->finished_) {
        reap(false, 0);
    }
    return impl_->finished_;
}

void pseudo_terminal::close() noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->handle_ != invalid_handle) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        conpty().close(impl_->handle_);
#else
        ::close(impl_->handle_);
#endif
        impl_->handle_ = invalid_handle;
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    if (impl_->process_handle_ != invalid_handle) {
        if (!impl_->finished_) {
            reap(true, 200);
            if (!impl_->finished_) {
                (void) ::TerminateProcess(impl_->process_handle_, 1);
                reap(true, 200);
            }
        }
        if (impl_->finished_) {
            ::CloseHandle(impl_->process_handle_);
            impl_->process_handle_ = invalid_handle;
        }
    }

    if (impl_->read_handle_ != invalid_handle) {
        ::CloseHandle(impl_->read_handle_);
        impl_->read_handle_ = invalid_handle;
    }
    if (impl_->write_handle_ != invalid_handle) {
        ::CloseHandle(impl_->write_handle_);
        impl_->write_handle_ = invalid_handle;
    }

    if (impl_->finished_ || impl_->process_handle_ == invalid_handle) {
        impl_->child_id_ = 0;
    }
#else
    if (impl_->child_id_ > 0 && !impl_->finished_) {
        (void) ::kill(-impl_->child_id_, SIGTERM);
        (void) ::kill(impl_->child_id_, SIGTERM);
        reap(true, 200);
        if (!impl_->finished_) {
            (void) ::kill(-impl_->child_id_, SIGKILL);
            (void) ::kill(impl_->child_id_, SIGKILL);
            reap(true, 200);
        }
    }

    if (impl_->finished_ || impl_->child_id_ <= 0) {
        impl_->child_id_ = 0;
    }
#endif
}

io_result<size_t> pseudo_terminal::read_some(const byte_view buffer, io_deadline /*deadline*/) {
    if (buffer.empty()) {
        return size_t{0};
    }
    const int result = read(buffer.data(), buffer.size());
    if (result < 0) {
        return unexpected<error_code>(make_error_code(io_errc::would_block));
    }
    return static_cast<size_t>(result);
}

io_result<size_t> pseudo_terminal::write_some(const const_byte_view buffer, io_deadline /*deadline*/) {
    if (buffer.empty()) {
        return size_t{0};
    }
    const int result = write(string_view(reinterpret_cast<const char*>(buffer.data()), buffer.size()));
    if (result < 0) {
        return unexpected<error_code>(make_error_code(io_errc::broken_pipe));
    }
    return static_cast<size_t>(result);
}

NEFORCE_END_NAMESPACE__
