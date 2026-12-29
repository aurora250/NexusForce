#include <NeForce/core/container/flat_unordered_map.hpp>
#include <NeForce/core/exception/terminate.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/time/clocks.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/config/windef.hpp>
#    include <NeForce/core/exception/error_code.hpp>
#    include <NeForce/core/string/utf.hpp>
#    include <memoryapi.h>
#    include <windef.h>
#    include <WinBase.h>
#    include <WinUser.h>
#    include <Psapi.h>
#    include <shellapi.h>
#    include <securitybaseapi.h>
#    include <processthreadsapi.h>
#    include <TlHelp32.h>
#    include <winternl.h>
#    ifdef max
#        undef max
#    endif
#    ifdef min
#        undef min
#    endif
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <NeForce/core/file/file.hpp>
#    include <NeForce/core/system/console.hpp>
#    include <cerrno>
#    include <csignal>
#    include <pthread.h>
#    include <poll.h>
#    include <ctime>
#    include <pwd.h>
#    include <sched.h>
#    include <sys/resource.h>
#    include <sys/select.h>
#    include <sys/syscall.h>
#    include <sys/types.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif
#ifdef NEFORCE_PLATFORM_FREEBSD
#    include <sys/cpuset.h>
#    include <sys/sysctl.h>
#    include <sys/user.h>
#endif
#ifdef NEFORCE_PLATFORM_MACOS
#    include <libproc.h>
#    include <sys/proc.h>
#    include <sys/sysctl.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    flat_unordered_map<const pipe*, bool>& chain_output_links() {
        static flat_unordered_map<const pipe*, bool> links;
        return links;
    }

    mutex& chain_output_links_mutex() {
        static mutex mtx;
        return mtx;
    }

    void register_chain_output_link(const pipe* link) {
        lock<mutex> guard{chain_output_links_mutex()};
        chain_output_links()[link] = true;
    }

    bool take_chain_output_link(const pipe* link) {
        if (link == nullptr) {
            return false;
        }
        lock<mutex> guard{chain_output_links_mutex()};
        auto& links = chain_output_links();
        const auto found = links.find(link);
        if (found == links.end()) {
            return false;
        }
        links.erase(found);
        return true;
    }

    void discard_chain_output_link(const pipe* link) {
        if (link == nullptr) {
            return;
        }
        lock<mutex> guard{chain_output_links_mutex()};
        chain_output_links().erase(link);
    }

#ifdef NEFORCE_PLATFORM_WINDOWS

    string escape_arg_runas(const string& arg) {
        if (arg.find_first_of(" \t\"") == string::npos) {
            return arg;
        }
        string escaped = "\"";
        for (const char c: arg) {
            if (c == '\"') {
                escaped += "\\\"";
            } else if (c == '\\') {
                escaped += "\\\\";
            } else {
                escaped += c;
            }
        }
        escaped += "\"";
        return escaped;
    }

    string build_params_string(const vector<string>& args) {
        string params;
        for (size_t i = 0; i < args.size(); ++i) {
            if (i > 0) {
                params += ' ';
            }
            params += escape_arg_runas(args[i]);
        }
        return params;
    }

    constexpr uint64_t filetime_epoch_difference = 116444736000000000ULL;

    uint64_t filetime_ticks(const ::FILETIME& value) noexcept {
        ::ULARGE_INTEGER ticks{};
        ticks.LowPart = value.dwLowDateTime;
        ticks.HighPart = value.dwHighDateTime;
        return ticks.QuadPart;
    }

    uint64_t filetime_to_unix_ms(const ::FILETIME& value) noexcept {
        const uint64_t ticks = filetime_ticks(value);
        return ticks < filetime_epoch_difference ? 0 : (ticks - filetime_epoch_difference) / 10000;
    }

    uint64_t filetime_span_ms(const ::FILETIME& value) noexcept { return filetime_ticks(value) / 10000; }

    milliseconds unix_time() noexcept {
        ::FILETIME now{};
        ::GetSystemTimeAsFileTime(&now);
        return filetime_to_unix_ms(now);
    }

    string query_process_command_line(const ::HANDLE process_handle) {
        if (process_handle == nullptr) {
            return {};
        }

        struct nt_unicode_string {
            uint16_t length;
            uint16_t maximum_length;
            wchar_t* buffer;
        };
        using nt_query_information_process_fn =
                LONG(WINAPI*)(void*, unsigned long, void*, unsigned long, unsigned long*);

        const ::HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
        if (ntdll == nullptr) {
            return {};
        }
        const auto query =
                reinterpret_cast<nt_query_information_process_fn>(::GetProcAddress(ntdll, "NtQueryInformationProcess"));
        if (query == nullptr) {
            return {};
        }

        constexpr unsigned long process_command_line_information = 60;
        constexpr LONG status_info_length_mismatch = static_cast<LONG>(0xC0000004);

        // The first query reports the required buffer size in ReturnLength; the string is copied
        // inline after the UNICODE_STRING header, so the returned buffer must be that large.
        nt_unicode_string command_line{};
        unsigned long needed = 0;
        LONG status = query(process_handle, process_command_line_information, &command_line,
                            static_cast<unsigned long>(sizeof(command_line)), &needed);
        if (status >= 0 && command_line.buffer != nullptr && command_line.length != 0) {
            return wcharacter::to_string(
                    basic_string_view<wchar_t>(command_line.buffer, command_line.length / sizeof(wchar_t)));
        }
        if (status != status_info_length_mismatch || needed <= sizeof(command_line)) {
            return {};
        }

        vector<::BYTE> buffer(needed);
        unsigned long returned = 0;
        status = query(process_handle, process_command_line_information, buffer.data(),
                       static_cast<unsigned long>(buffer.size()), &returned);
        if (status < 0) {
            return {};
        }
        const auto* info = reinterpret_cast<const nt_unicode_string*>(buffer.data());
        if (info->buffer == nullptr || info->length == 0) {
            return {};
        }
        return wcharacter::to_string(basic_string_view<wchar_t>(info->buffer, info->length / sizeof(wchar_t)));
    }

    string user_name_of_handle(const ::HANDLE process_handle) {
        if (process_handle == nullptr) {
            return {};
        }
        ::HANDLE token = nullptr;
        if (::OpenProcessToken(process_handle, TOKEN_QUERY, &token) == FALSE) {
            return {};
        }
        ::DWORD size = 0;
        ::GetTokenInformation(token, ::TokenUser, nullptr, 0, &size);
        if (size == 0) {
            ::CloseHandle(token);
            return {};
        }
        vector<::BYTE> buffer(size);
        if (::GetTokenInformation(token, ::TokenUser, buffer.data(), size, &size) == FALSE) {
            ::CloseHandle(token);
            return {};
        }
        ::CloseHandle(token);

        const auto* user = reinterpret_cast<const ::TOKEN_USER*>(buffer.data());
        wchar_t account[256] = {};
        wchar_t domain[256] = {};
        auto account_length = static_cast<::DWORD>(sizeof(account) / sizeof(wchar_t));
        auto domain_length = static_cast<::DWORD>(sizeof(domain) / sizeof(wchar_t));
        ::SID_NAME_USE use = ::SidTypeUnknown;
        if (::LookupAccountSidW(nullptr, user->User.Sid, account, &account_length, domain, &domain_length, &use) ==
            FALSE) {
            return {};
        }
        const string account_text = wcharacter::to_string(account);
        const string domain_text = wcharacter::to_string(domain);
        return domain_text.empty() ? account_text : domain_text + "\\" + account_text;
    }

    struct system_process_basic_info {
        ::ULONG next_entry_offset;
        ::ULONG number_of_threads;
        ::LARGE_INTEGER working_set_private_size;
        ::ULONG hard_fault_count;
        ::ULONG number_of_threads_high_watermark;
        ::ULONGLONG cycle_time;
        ::LARGE_INTEGER create_time;
        ::LARGE_INTEGER user_time;
        ::LARGE_INTEGER kernel_time;
        ::UNICODE_STRING image_name;
        ::LONG base_priority;
        ::HANDLE unique_process_id;
        ::HANDLE inherited_from_unique_process_id;
        ::ULONG handle_count;
        ::ULONG session_id;
        ::ULONG_PTR unique_process_key;
        ::SIZE_T peak_virtual_size;
        ::SIZE_T virtual_size;
    };

    struct system_process_facts {
        byte_size virtual_size{0};
        uint32_t threads{0};
        milliseconds create_time{0};
    };

    map<uint32_t, system_process_facts> system_process_facts_of_processes() {
        // SystemProcessInformation == 5, resolved dynamically to avoid linking ntdll.
        constexpr ::ULONG system_process_information = 5;
        constexpr auto status_info_length_mismatch = static_cast<::LONG>(0xC0000004);
        map<uint32_t, system_process_facts> facts;
        const ::HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
        if (ntdll == nullptr) {
            return facts;
        }
        using nt_query_system_information_fn = ::LONG(WINAPI*)(::ULONG, void*, ::ULONG, ::PULONG);
        const auto query =
                reinterpret_cast<nt_query_system_information_fn>(::GetProcAddress(ntdll, "NtQuerySystemInformation"));
        if (query == nullptr) {
            return facts;
        }
        ::ULONG size = 0;
        ::LONG status = query(system_process_information, nullptr, 0, &size);
        for (int attempt = 0; attempt < 4 && size > 0; ++attempt) {
            vector<::BYTE> buffer(size + 65536);
            ::ULONG returned = 0;
            status = query(system_process_information, buffer.data(), static_cast<::ULONG>(buffer.size()), &returned);
            if (status == status_info_length_mismatch) {
                size = returned;
                continue;
            }
            if (status < 0) {
                break;
            }
            const ::BYTE* cursor = buffer.data();
            const ::BYTE* end = buffer.data() + (returned != 0 ? returned : buffer.size());
            while (cursor + sizeof(system_process_basic_info) <= end) {
                const auto* entry = reinterpret_cast<const system_process_basic_info*>(cursor);
                const auto process_id = static_cast<uint32_t>(reinterpret_cast<::ULONG_PTR>(entry->unique_process_id));
                if (process_id != 0) {
                    system_process_facts fact;
                    fact.virtual_size = byte_size(entry->virtual_size);
                    fact.threads = static_cast<uint32_t>(entry->number_of_threads);
                    const auto ticks = static_cast<uint64_t>(entry->create_time.QuadPart);
                    if (ticks != 0) {
                        ::FILETIME create_filetime{};
                        create_filetime.dwLowDateTime = static_cast<::DWORD>(ticks & 0xFFFFFFFFU);
                        create_filetime.dwHighDateTime = static_cast<::DWORD>((ticks >> 32) & 0xFFFFFFFFU);
                        fact.create_time = filetime_to_unix_ms(create_filetime);
                    }
                    facts[process_id] = fact;
                }
                if (entry->next_entry_offset == 0) {
                    break;
                }
                if (cursor + entry->next_entry_offset > end) {
                    break;
                }
                cursor += entry->next_entry_offset;
            }
            break;
        }
        return facts;
    }

    process::io_info io_info_of_handle(const ::HANDLE process_handle) {
        process::io_info info;
        if (process_handle == nullptr) {
            return info;
        }
        ::IO_COUNTERS counters{};
        if (::GetProcessIoCounters(process_handle, &counters) == FALSE) {
            return info;
        }
        info.read_bytes = byte_size{static_cast<uint64_t>(counters.ReadTransferCount)};
        info.write_bytes = byte_size{static_cast<uint64_t>(counters.WriteTransferCount)};
        info.read_operations = byte_size{static_cast<uint64_t>(counters.ReadOperationCount)};
        info.write_operations = byte_size{static_cast<uint64_t>(counters.WriteOperationCount)};
        info.other_bytes = byte_size{static_cast<uint64_t>(counters.OtherTransferCount)};
        return info;
    }

    bool priority_from_class(const ::DWORD priority_class, process::priority& level) noexcept {
        switch (priority_class) {
            case IDLE_PRIORITY_CLASS:
                level = process::priority::idle;
                return true;
            case BELOW_NORMAL_PRIORITY_CLASS:
                level = process::priority::below_normal;
                return true;
            case NORMAL_PRIORITY_CLASS:
                level = process::priority::normal;
                return true;
            case ABOVE_NORMAL_PRIORITY_CLASS:
                level = process::priority::normal_above;
                return true;
            case HIGH_PRIORITY_CLASS:
                level = process::priority::high;
                return true;
            case REALTIME_PRIORITY_CLASS:
                level = process::priority::realtime;
                return true;
            default:
                return false;
        }
    }

    ::DWORD class_for_priority(const process::priority level) noexcept {
        switch (level) {
            case process::priority::idle:
                return IDLE_PRIORITY_CLASS;
            case process::priority::below_normal:
                return BELOW_NORMAL_PRIORITY_CLASS;
            case process::priority::normal:
                return NORMAL_PRIORITY_CLASS;
            case process::priority::normal_above:
                return ABOVE_NORMAL_PRIORITY_CLASS;
            case process::priority::high:
                return HIGH_PRIORITY_CLASS;
            case process::priority::realtime:
                return REALTIME_PRIORITY_CLASS;
            default:
                return 0;
        }
    }

    string thread_name_of_handle(const ::HANDLE thread_handle) {
        using get_thread_description_fn = ::HRESULT(WINAPI*)(::HANDLE, ::PWSTR*);
        const ::HMODULE kernel32 = ::GetModuleHandleW(L"kernel32.dll");
        if (kernel32 == nullptr) {
            return {};
        }
        const auto get_description =
                reinterpret_cast<get_thread_description_fn>(::GetProcAddress(kernel32, "GetThreadDescription"));
        if (get_description == nullptr) {
            return {};
        }
        ::PWSTR description = nullptr;
        if (get_description(thread_handle, &description) < 0 || description == nullptr) {
            return {};
        }
        string result = wcharacter::to_string(description);
        ::LocalFree(description);
        return result;
    }

    size_t virtual_size_of(const ::HANDLE process_handle) noexcept {
        size_t total = 0;
        const byte_t* address = nullptr;
        ::MEMORY_BASIC_INFORMATION info{};
        while (::VirtualQueryEx(process_handle, address, &info, sizeof(info)) == sizeof(info)) {
            if (info.State != MEM_FREE) {
                total += static_cast<size_t>(info.RegionSize);
            }
            const auto* next = static_cast<const byte_t*>(info.BaseAddress) + info.RegionSize;
            if (next <= address) {
                break;
            }
            address = next;
        }
        return total;
    }

#endif

#ifdef NEFORCE_PLATFORM_POSIX
    char** build_argv(const string& executable, const vector<string>& args) {
        const size_t argc = args.size() + 2;
        auto* const argv = new char*[argc];

        argv[0] = new char[executable.length() + 1];
        string_copy(argv[0], executable.data());

        for (size_t i = 0; i < args.size(); ++i) {
            argv[i + 1] = new char[args[i].length() + 1];
            string_copy(argv[i + 1], args[i].data());
        }

        argv[argc - 1] = nullptr;
        return argv;
    }

    void free_argv(char** argv) noexcept {
        if (argv != nullptr) {
            for (int i = 0; argv[i] != nullptr; ++i) {
                delete[] argv[i];
            }
            delete[] argv;
        }
    }

    char** build_envp(const flat_unordered_map<string, string>& env_map) {
        auto** const new_env = new char*[env_map.size() + 1];
        int idx = 0;
        for (const auto& entry: env_map) {
            const string full = entry.first + "=" + entry.second;
            auto* str = new char[full.length() + 1];
            string_copy(str, full.data());
            new_env[idx++] = str;
        }
        new_env[idx] = nullptr;
        return new_env;
    }

    void free_envp(char** envp) noexcept {
        if (envp != nullptr) {
            for (int i = 0; envp[i] != nullptr; ++i) {
                delete[] envp[i];
            }
            delete[] envp;
        }
    }

    uint32_t process_page_size() noexcept {
        static const uint32_t cached = []() -> uint32_t {
            const long ps = ::sysconf(_SC_PAGESIZE);
            return ps > 0 ? static_cast<uint32_t>(ps) : 4096;
        }();
        return cached;
    }

    bool has_pkexec() noexcept { return ::access("/usr/bin/pkexec", X_OK) == 0; }

    struct linux_proc_stat {
        string name;
        char state{'?'};
        uint32_t parent_pid{0};
        uint32_t threads{0};
        int32_t nice{0};
        uint64_t flags{0};
        microseconds user_ticks{0};
        microseconds system_ticks{0};
        microseconds start_ticks{0};
        byte_size virtual_bytes{0};
        byte_size resident_pages{0};
    };

    string read_text_file(const path& file_path) {
        file handle(file_path, false, file_access::read);
        if (!handle.is_opened()) {
            return {};
        }
        string content;
        for (;;) {
            const string chunk = handle.read(65536);
            if (chunk.empty()) {
                break;
            }
            content.append(chunk);
            if (chunk.size() < 65536) {
                break;
            }
        }
        return content;
    }

    uint64_t clock_ticks_per_second() noexcept {
        static const uint64_t cached = []() noexcept -> uint64_t {
            const long ticks = ::sysconf(_SC_CLK_TCK);
            return ticks > 0 ? static_cast<uint64_t>(ticks) : 100;
        }();
        return cached;
    }

    milliseconds boot_time() {
        static const milliseconds cached = []() -> milliseconds {
            const string text = read_text_file(path{"/proc/stat"});
            size_t position = 0;
            string line;
            while (getline(text.view(), position, line)) {
                if (line.starts_with("btime ")) {
                    try {
                        return to_uint64(line.view(6)) * 1000;
                    } catch (const exception&) {
                        return 0;
                    }
                }
            }
            return 0;
        }();
        return cached;
    }

    milliseconds unix_time() noexcept {
        ::timespec now{};
        if (::clock_gettime(CLOCK_REALTIME, &now) != 0) {
            return 0;
        }
        return static_cast<uint64_t>(now.tv_sec) * 1000 + static_cast<uint64_t>(now.tv_nsec) / 1000000;
    }

    milliseconds start_time(const microseconds start_ticks) {
        return boot_time() + time_cast<milliseconds>(start_ticks) / clock_ticks_per_second();
    }

    process::state state_from_char(const char value) noexcept {
        switch (value) {
            case 'T':
                return process::state::suspended;
            case 't':
                return process::state::stopped;
            case 'Z':
            case 'X':
            case 'x':
                return process::state::exited;
            case 'R':
            case 'S':
            case 'D':
            case 'I':
            case 'W':
            case 'P':
                return process::state::running;
            default:
                return process::state::unknown;
        }
    }

    bool parse_proc_stat_text(const string& text, linux_proc_stat& out) {
        if (text.empty()) {
            return false;
        }
        const size_t open = text.find('(');
        const size_t close = text.rfind(')');
        if (open == string::npos || close == string::npos || close <= open || close + 2 >= text.size()) {
            return false;
        }
        const auto fields = text.substr(close + 2).split(" \t");
        if (fields.size() < 22) {
            return false;
        }
        try {
            out.name = text.substr(open + 1, close - open - 1);
            out.state = fields[0].empty() ? '?' : fields[0][0];
            out.parent_pid = static_cast<uint32_t>(to_uint64(fields[1].view()));
            out.flags = to_uint64(fields[6].view());
            out.user_ticks = to_uint64(fields[11].view());
            out.system_ticks = to_uint64(fields[12].view());
            out.nice = static_cast<int32_t>(to_int64(fields[16].view()));
            out.threads = static_cast<uint32_t>(to_uint64(fields[17].view()));
            out.start_ticks = to_uint64(fields[19].view());
            out.virtual_bytes = byte_size{to_uint64(fields[20].view())};
            out.resident_pages = byte_size{to_uint64(fields[21].view())};
        } catch (const exception&) {
            return false;
        }
        return true;
    }

    bool parse_proc_stat(const uint32_t process_id, linux_proc_stat& out) {
        const bool is_self = compare_equal(process_id, ::getpid());
        if (parse_proc_stat_text(read_text_file(path("/proc") / to_string(process_id).view() / "stat"), out)) {
            if (!is_self || out.threads != 0) {
                return true;
            }
        } else if (!is_self) {
            return false;
        }
        // User-mode emulators such as qemu-user synthesize /proc/<self>/stat with zeroed counters.
        // A real process always owns at least one thread, so fall back to the kernel-provided thread entry.
        return parse_proc_stat_text(read_text_file(path("/proc/thread-self/stat")), out);
    }

    bool owner_uid_of(const uint32_t process_id, uint32_t& uid) {
        const string text = read_text_file(path("/proc") / to_string(process_id).view() / "status");
        size_t position = 0;
        string line;
        while (getline(text.view(), position, line)) {
            if (!line.starts_with("Uid:")) {
                continue;
            }
            const auto parts = line.substr(4).split(" \t");
            if (parts.empty()) {
                return false;
            }
            try {
                uid = static_cast<uint32_t>(to_uint64(parts[0].view()));
            } catch (const exception&) {
                return false;
            }
            return true;
        }
        return false;
    }

    byte_size kilobytes_value(const string_view line) {
        const size_t colon = line.find(':');
        if (colon == string::npos) {
            return byte_size{};
        }
        string_view value = line.substr(colon + 1);
        value = value.trim_left();
        size_t end = 0;
        while (end < value.size() && value[end] >= '0' && value[end] <= '9') {
            ++end;
        }
        if (end == 0) {
            return byte_size{};
        }
        try {
            return byte_size{to_uint64(value.substr(0, end))};
        } catch (const exception&) {
            return byte_size{};
        }
    }

    string user_name_of_uid(const uint32_t uid) {
        char buffer[16384] = {};
        ::passwd entry{};
        ::passwd* result = nullptr;
        if (::getpwuid_r(static_cast<::uid_t>(uid), &entry, buffer, sizeof(buffer), &result) != 0 ||
            result == nullptr) {
            return {};
        }
        return result->pw_name;
    }

    process::priority priority_from_nice(const int32_t nice) noexcept {
        if (nice >= 15) {
            return process::priority::idle;
        }
        if (nice >= 1) {
            return process::priority::below_normal;
        }
        if (nice == 0) {
            return process::priority::normal;
        }
        if (nice >= -5) {
            return process::priority::normal_above;
        }
        if (nice >= -14) {
            return process::priority::high;
        }
        return process::priority::realtime;
    }

    int nice_for_priority(const process::priority level) noexcept {
        switch (level) {
            case process::priority::idle:
                return 19;
            case process::priority::below_normal:
                return 10;
            case process::priority::normal:
                return 0;
            case process::priority::normal_above:
                return -5;
            case process::priority::high:
                return -10;
            case process::priority::realtime:
                return -19;
            default:
                return 0;
        }
    }

    process::io_info io_info_from_proc(const uint32_t process_id) {
        process::io_info info;
        const string text = read_text_file(path("/proc") / to_string(process_id).view() / "io");
        size_t position = 0;
        string line;
        while (getline(text.view(), position, line)) {
            if (line.starts_with("read_bytes:")) {
                info.read_bytes = kilobytes_value(line.view());
            } else if (line.starts_with("write_bytes:")) {
                info.write_bytes = kilobytes_value(line.view());
            } else if (line.starts_with("syscr:")) {
                info.read_operations = kilobytes_value(line.view());
            } else if (line.starts_with("syscw:")) {
                info.write_operations = kilobytes_value(line.view());
            }
        }
        return info;
    }

    void write_stdin_data_safely(pipe& target, const string& data) noexcept {
        const int descriptor = target.native_write_handle();
        if (descriptor < 0) {
            target.close();
            return;
        }

        const int flags = ::fcntl(descriptor, F_GETFL, 0);
        if (flags >= 0) {
            (void) ::fcntl(descriptor, F_SETFL, flags | O_NONBLOCK);
        }

        sigset_t pipe_set{};
        sigset_t old_set{};
        sigemptyset(&pipe_set);
        sigaddset(&pipe_set, SIGPIPE);
        const bool masked = ::pthread_sigmask(SIG_BLOCK, &pipe_set, &old_set) == 0;

        constexpr int64_t stall_timeout_ms = 1000;
        size_t offset = 0;
        int64_t last_progress = steady_clock::now().since_epoch().to_milli().count();
        while (offset < data.size()) {
            const ssize_t written = ::write(descriptor, data.data() + offset, data.size() - offset);
            if (written > 0) {
                offset += static_cast<size_t>(written);
                last_progress = steady_clock::now().since_epoch().to_milli().count();
                continue;
            }
            if (written < 0 && errno == EINTR) {
                continue;
            }
            if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                const int64_t now = steady_clock::now().since_epoch().to_milli().count();
                if (now - last_progress >= stall_timeout_ms) {
                    break;
                }
                struct pollfd entry{};
                entry.fd = descriptor;
                entry.events = POLLOUT;
                const int ready = ::poll(&entry, 1, 50);
                if (ready < 0 && errno != EINTR) {
                    break;
                }
                continue;
            }
            break;
        }

        if (flags >= 0) {
            (void) ::fcntl(descriptor, F_SETFL, flags);
        }
        if (masked) {
            sigset_t pending{};
            sigemptyset(&pending);
            if (::sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 1) {
                int received = 0;
                (void) ::sigwait(&pipe_set, &received);
            }
            (void) ::pthread_sigmask(SIG_SETMASK, &old_set, nullptr);
        }
        target.close();
    }

#    ifdef NEFORCE_PLATFORM_FREEBSD
    bool freebsd_kinfo(const native_id_type process_id, ::kinfo_proc& out) noexcept {
        const int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(process_id)};
        ::size_t length = sizeof(out);
        if (::sysctl(mib, 4, &out, &length, nullptr, 0) != 0 || length < sizeof(out)) {
            return false;
        }
        return out.ki_pid == static_cast<int>(process_id);
    }

    vector<::kinfo_proc> freebsd_all_procs() {
        int mib[3] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL};
        ::size_t length = 0;
        if (::sysctl(mib, 3, nullptr, &length, nullptr, 0) != 0 || length == 0) {
            return {};
        }
        length += sizeof(::kinfo_proc) * 8;
        vector<::kinfo_proc> result(length / sizeof(::kinfo_proc));
        if (::sysctl(mib, 3, result.data(), &length, nullptr, 0) != 0) {
            return {};
        }
        result.resize(static_cast<size_t>(length) / sizeof(::kinfo_proc));
        return result;
    }

    vector<string> freebsd_argv(const native_id_type process_id) {
        const int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_ARGS, static_cast<int>(process_id)};
        ::size_t length = 0;
        if (::sysctl(mib, 4, nullptr, &length, nullptr, 0) != 0 || length == 0) {
            return {};
        }
        string buffer;
        buffer.resize(static_cast<size_t>(length));
        if (::sysctl(mib, 4, buffer.data(), &length, nullptr, 0) != 0) {
            return {};
        }
        vector<string> arguments;
        size_t position = 0;
        while (position < length) {
            const char* text = buffer.data() + position;
            const size_t size = string_length(text);
            if (size != 0) {
                arguments.emplace_back(text, size);
            }
            position += size + 1;
        }
        return arguments;
    }

    string freebsd_command_line(const native_id_type process_id) {
        string command;
        for (const auto& argument: freebsd_argv(process_id)) {
            if (!command.empty()) {
                command.push_back(' ');
            }
            command += argument;
        }
        return command;
    }

    string freebsd_executable(const native_id_type process_id) {
        const int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, static_cast<int>(process_id)};
        char buffer[4096] = {};
        ::size_t length = sizeof(buffer) - 1;
        if (::sysctl(mib, 4, buffer, &length, nullptr, 0) != 0) {
            return {};
        }
        return buffer;
    }

    process::state freebsd_state_of(const int status) noexcept {
        switch (status) {
            case 4: // SSTOP
                return process::state::suspended;
            case 5: // SZOMB
                return process::state::exited;
            case 1: // SIDL
            case 2: // SRUN
            case 3: // SSLEEP
            case 6: // SWAIT
            case 7: // SLOCK
                return process::state::running;
            default:
                return process::state::unknown;
        }
    }

    uint64_t freebsd_timeval_ms(const ::timeval& value) noexcept {
        return static_cast<uint64_t>(value.tv_sec) * 1000 + static_cast<uint64_t>(value.tv_usec) / 1000;
    }

    process::io_info freebsd_io_info(const ::kinfo_proc& info) {
        process::io_info result;
        const auto read_blocks = static_cast<uint64_t>(info.ki_rusage.ru_inblock);
        const auto write_blocks = static_cast<uint64_t>(info.ki_rusage.ru_oublock);
        result.read_bytes = byte_size{read_blocks} * 512;
        result.write_bytes = byte_size{write_blocks} * 512;
        result.read_operations = byte_size{read_blocks};
        result.write_operations = byte_size{write_blocks};
        return result;
    }
#    endif

#    ifdef NEFORCE_PLATFORM_MACOS
    bool darwin_bsd_info(const native_id_type process_id, ::proc_bsdinfo& out) noexcept {
        const int size = ::proc_pidinfo(static_cast<int>(process_id), PROC_PIDTBSDINFO, 0, &out, sizeof(out));
        return size == static_cast<int>(sizeof(out)) && out.pbi_pid == static_cast<uint32_t>(process_id);
    }

    bool darwin_short_bsd_info(const native_id_type process_id, ::proc_bsdshortinfo& out) noexcept {
        const int size = ::proc_pidinfo(static_cast<int>(process_id), PROC_PIDT_SHORTBSDINFO, 0, &out, sizeof(out));
        return size == static_cast<int>(sizeof(out)) && out.pbsi_pid == static_cast<uint32_t>(process_id);
    }

    bool darwin_kinfo(const native_id_type process_id, ::kinfo_proc& out) noexcept {
        int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(process_id)};
        ::size_t length = sizeof(out);
        if (::sysctl(mib, 4, &out, &length, nullptr, 0) != 0 || length < sizeof(out)) {
            return false;
        }
        return out.kp_proc.p_pid == static_cast<::pid_t>(process_id);
    }

    bool darwin_task_info(const native_id_type process_id, ::proc_taskinfo& out) noexcept {
        const int size = ::proc_pidinfo(static_cast<int>(process_id), PROC_PIDTASKINFO, 0, &out, sizeof(out));
        return size == static_cast<int>(sizeof(out));
    }

    process::state darwin_state_of(const uint32_t status) noexcept {
        switch (status) {
            case SIDL:
            case SRUN:
            case SSLEEP:
                return process::state::running;
            case SSTOP:
                return process::state::suspended;
            case SZOMB:
                return process::state::exited;
            default:
                return process::state::unknown;
        }
    }

    string darwin_name(const native_id_type process_id) {
        ::proc_bsdinfo info{};
        if (!darwin_bsd_info(process_id, info)) {
            return {};
        }
        if (info.pbi_name[0] != '\0') {
            return info.pbi_name;
        }
        return info.pbi_comm;
    }

    vector<string> darwin_argv(const native_id_type process_id) {
        int mib[3] = {CTL_KERN, KERN_PROCARGS2, static_cast<int>(process_id)};
        ::size_t length = 0;
        if (::sysctl(mib, 3, nullptr, &length, nullptr, 0) != 0 || length <= sizeof(int)) {
            return {};
        }
        vector<char> buffer(length + 1, 0);
        if (::sysctl(mib, 3, buffer.data(), &length, nullptr, 0) != 0) {
            return {};
        }

        int argc = 0;
        memory_copy(&argc, buffer.data(), sizeof(argc));
        if (argc <= 0) {
            return {};
        }

        size_t position = sizeof(argc);
        while (position < length && buffer[position] != '\0') {
            ++position;
        }
        while (position < length && buffer[position] == '\0') {
            ++position;
        }

        vector<string> arguments;
        for (int index = 0; index < argc && position < length; ++index) {
            const char* text = buffer.data() + position;
            const size_t size = string_length(text);
            if (size != 0) {
                arguments.emplace_back(text, size);
            }
            position += size + 1;
        }
        return arguments;
    }

    string darwin_command_line(const native_id_type process_id) {
        string command;
        for (const auto& argument: darwin_argv(process_id)) {
            if (!command.empty()) {
                command.push_back(' ');
            }
            command += argument;
        }
        return command;
    }

    string darwin_executable(const native_id_type process_id) {
        char buffer[PROC_PIDPATHINFO_MAXSIZE] = {};
        const int size = ::proc_pidpath(static_cast<int>(process_id), buffer, sizeof(buffer));
        if (size <= 0) {
            return {};
        }
        return {buffer, static_cast<size_t>(size)};
    }
#    endif
#endif
} // namespace


process::process() = default;

process::~process() {
    if (started_ && !finished_ && !detached_) {
        try {
            terminate();
        } catch (...) {
            _NEFORCE terminate();
        }
    }
    close();
}

process::process(process&& other) noexcept :
process_id_(other.process_id_),
exit_code_(other.exit_code_),
started_(other.started_),
finished_(other.finished_),
work_dir_(move(other.work_dir_)),
env_vars_(move(other.env_vars_)),
capture_stdout_(other.capture_stdout_),
capture_stderr_(other.capture_stderr_),
stdin_data_(move(other.stdin_data_)),
stdout_file_(move(other.stdout_file_)),
stderr_file_(move(other.stderr_file_)),
external_stdin_pipe_(other.external_stdin_pipe_),
external_stdout_pipe_(other.external_stdout_pipe_),
external_stderr_pipe_(other.external_stderr_pipe_),
detached_(other.detached_),
stdout_pipe_(move(other.stdout_pipe_)),
stderr_pipe_(move(other.stderr_pipe_)),
stdin_pipe_(move(other.stdin_pipe_)),
stdout_buf_(move(other.stdout_buf_)),
stderr_buf_(move(other.stderr_buf_)),
reader_thread_(move(other.reader_thread_)),
reader_running_(other.reader_running_.load())
#ifdef NEFORCE_PLATFORM_WINDOWS
,
process_handle_(other.process_handle_),
thread_handle_(other.thread_handle_)
#endif
{
    other.process_id_ = 0;
    other.exit_code_ = -1;
    other.started_ = false;
    other.finished_ = false;
    other.capture_stdout_ = false;
    other.capture_stderr_ = false;
    other.detached_ = false;
    other.external_stdin_pipe_ = nullptr;
    other.external_stdout_pipe_ = nullptr;
    other.external_stderr_pipe_ = nullptr;
    other.reader_running_ = false;
#ifdef NEFORCE_PLATFORM_WINDOWS
    other.process_handle_ = nullptr;
    other.thread_handle_ = nullptr;
#endif
}

process& process::operator=(process&& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }
    close();

    process_id_ = other.process_id_;
    exit_code_ = other.exit_code_;
    started_ = other.started_;
    finished_ = other.finished_;
    work_dir_ = move(other.work_dir_);
    env_vars_ = move(other.env_vars_);
    capture_stdout_ = other.capture_stdout_;
    capture_stderr_ = other.capture_stderr_;
    stdin_data_ = move(other.stdin_data_);
    stdout_file_ = move(other.stdout_file_);
    stderr_file_ = move(other.stderr_file_);
    external_stdin_pipe_ = other.external_stdin_pipe_;
    external_stdout_pipe_ = other.external_stdout_pipe_;
    external_stderr_pipe_ = other.external_stderr_pipe_;
    detached_ = other.detached_;
    stdout_pipe_ = move(other.stdout_pipe_);
    stderr_pipe_ = move(other.stderr_pipe_);
    stdin_pipe_ = move(other.stdin_pipe_);
    stdout_buf_ = move(other.stdout_buf_);
    stderr_buf_ = move(other.stderr_buf_);
    reader_thread_ = move(other.reader_thread_);
    reader_running_.store(other.reader_running_.load());

#ifdef NEFORCE_PLATFORM_WINDOWS
    process_handle_ = other.process_handle_;
    thread_handle_ = other.thread_handle_;
    other.process_handle_ = nullptr;
    other.thread_handle_ = nullptr;
#endif

    other.process_id_ = 0;
    other.exit_code_ = -1;
    other.started_ = false;
    other.finished_ = false;
    other.capture_stdout_ = false;
    other.capture_stderr_ = false;
    other.detached_ = false;
    other.external_stdin_pipe_ = nullptr;
    other.external_stdout_pipe_ = nullptr;
    other.external_stderr_pipe_ = nullptr;
    other.reader_running_ = false;

    return *this;
}

void process::close() noexcept {
    discard_chain_output_link(external_stdout_pipe_);
    if (external_stdin_pipe_ != nullptr && external_stdin_pipe_ == &stdin_pipe_) {
        discard_chain_output_link(&stdin_pipe_);
    }
    reader_running_ = false;

    if (reader_thread_.joinable()) {
        reader_thread_.join();
    }

    if (!detached_) {
        close_handles();
    }

    // Only close pipes this own (not externally provided ones)
    if (external_stdout_pipe_ == nullptr) {
        stdout_pipe_.close();
    }
    if (external_stderr_pipe_ == nullptr) {
        stderr_pipe_.close();
    }
    if (external_stdin_pipe_ == nullptr) {
        stdin_pipe_.close();
    }

    external_stdin_pipe_ = nullptr;
    external_stdout_pipe_ = nullptr;
    external_stderr_pipe_ = nullptr;

    process_id_ = 0;
    exit_code_ = -1;
    started_ = false;
    finished_ = false;
}

void process::detach_handles() noexcept {
    if (!detached_) {
        detached_ = true;
        close_handles();
    }
}

void process::close_handles() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (thread_handle_ != nullptr) {
        ::CloseHandle(thread_handle_);
        thread_handle_ = nullptr;
    }
    if (process_handle_ != nullptr) {
        ::CloseHandle(process_handle_);
        process_handle_ = nullptr;
    }
#endif
}

process& process::set_work_dir(string dir) { return set_work_dir(path{(move(dir))}); }

process& process::set_work_dir(const path& dir) {
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Cannot configure after process has been started"));
    }
    work_dir_ = dir;
    return *this;
}

process& process::set_env(const string& key, const string& value) {
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Cannot configure after process has been started"));
    }
    env_vars_.emplace_back(key, value);
    return *this;
}

process& process::set_capture_stdout(const bool v) {
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Cannot configure after process has been started"));
    }
    capture_stdout_ = v;
    return *this;
}

process& process::set_capture_stderr(const bool v) {
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Cannot configure after process has been started"));
    }
    capture_stderr_ = v;
    return *this;
}

process& process::set_stdin_data(const string& data) {
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Cannot configure after process has been started"));
    }
    stdin_data_ = data;
    return *this;
}

process& process::set_stdout_file(const path& file_path) {
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Cannot configure after process has been started"));
    }
    stdout_file_ = file_path;
    return *this;
}

process& process::set_stderr_file(const path& file_path) {
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Cannot configure after process has been started"));
    }
    stderr_file_ = file_path;
    return *this;
}

process& process::set_external_stdin(pipe& external_pipe) {
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Cannot configure after process has been started"));
    }
    external_stdin_pipe_ = &external_pipe;
    return *this;
}

process& process::set_external_stdout(pipe& external_pipe) {
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Cannot configure after process has been started"));
    }
    discard_chain_output_link(external_stdout_pipe_);
    external_stdout_pipe_ = &external_pipe;
    return *this;
}

process& process::set_external_stderr(pipe& external_pipe) {
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Cannot configure after process has been started"));
    }
    external_stderr_pipe_ = &external_pipe;
    return *this;
}

void process::reader_loop() {
#ifdef NEFORCE_PLATFORM_WINDOWS
    constexpr ::DWORD buf_size = memory_big_alloc_threshhold;
    char buffer[buf_size];

    while (reader_running_) {
        bool any_data = false;

        if (capture_stdout_) {
            ::DWORD available = 0;
            if (::PeekNamedPipe(stdout_pipe_.native_read_handle(), nullptr, 0, nullptr, &available, nullptr) == TRUE &&
                available > 0) {
                ::DWORD bytes_read = 0;
                if (::ReadFile(stdout_pipe_.native_read_handle(), buffer, buf_size - 1, &bytes_read, nullptr) == TRUE &&
                    bytes_read > 0) {
                    buffer[bytes_read] = '\0';
                    stdout_buf_.append(buffer, bytes_read);
                    any_data = true;
                }
            }
        }

        if (capture_stderr_) {
            ::DWORD available = 0;
            if (::PeekNamedPipe(stderr_pipe_.native_read_handle(), nullptr, 0, nullptr, &available, nullptr) == TRUE &&
                available > 0) {
                ::DWORD bytes_read = 0;
                if (::ReadFile(stderr_pipe_.native_read_handle(), buffer, buf_size - 1, &bytes_read, nullptr) == TRUE &&
                    bytes_read > 0) {
                    buffer[bytes_read] = '\0';
                    stderr_buf_.append(buffer, bytes_read);
                    any_data = true;
                }
            }
        }

        const bool stdout_alive = capture_stdout_ && stdout_pipe_.is_valid();
        const bool stderr_alive = capture_stderr_ && stderr_pipe_.is_valid();

        if (!stdout_alive && !stderr_alive) {
            break;
        }

        if (!any_data) {
            ::Sleep(10);
        }
    }
#else
    char buffer[memory_big_alloc_threshhold];

    while (reader_running_) {
        fd_set read_fds;
        FD_ZERO(&read_fds);
        int max_fd = -1;

        int stdout_fd = capture_stdout_ ? stdout_pipe_.native_read_handle() : -1;
        int stderr_fd = capture_stderr_ ? stderr_pipe_.native_read_handle() : -1;

        if (stdout_fd >= 0) {
            FD_SET(stdout_fd, &read_fds);
            max_fd = max(stdout_fd, max_fd);
        }
        if (stderr_fd >= 0) {
            FD_SET(stderr_fd, &read_fds);
            max_fd = max(stderr_fd, max_fd);
        }
        if (max_fd < 0) {
            break;
        }

        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 100000;

        const int ret = ::select(max_fd + 1, &read_fds, nullptr, nullptr, &tv);
        if (ret < 0) {
            break;
        }

        if (stdout_fd >= 0 && FD_ISSET(stdout_fd, &read_fds)) {
            const ssize_t n = ::read(stdout_fd, buffer, sizeof(buffer) - 1);
            if (n > 0) {
                stdout_buf_.append(buffer, static_cast<size_t>(n));
            } else {
                stdout_pipe_.close_read();
            }
        }

        if (stderr_fd >= 0 && FD_ISSET(stderr_fd, &read_fds)) {
            const ssize_t n = ::read(stderr_fd, buffer, sizeof(buffer) - 1);
            if (n > 0) {
                stderr_buf_.append(buffer, static_cast<size_t>(n));
            } else {
                stderr_pipe_.close_read();
            }
        }
    }
#endif
}

void process::start(const string& executable, const vector<string>& args) {
    if (executable.empty()) {
        NEFORCE_THROW_EXCEPTION(process_exception("Executable path is empty"));
    }
    if (started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Process already started"));
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    const bool use_stdout_ext = external_stdout_pipe_ != nullptr;
    const bool use_stderr_ext = external_stderr_pipe_ != nullptr;
    const bool use_stdin_ext = external_stdin_pipe_ != nullptr;

    auto* stdout_write_handle = ::GetStdHandle(STD_OUTPUT_HANDLE);
    auto* stderr_write_handle = ::GetStdHandle(STD_ERROR_HANDLE);
    auto* stdin_read_handle = ::GetStdHandle(STD_INPUT_HANDLE);

    if (use_stdout_ext) {
        stdout_write_handle = external_stdout_pipe_->native_write_handle();
    } else if (capture_stdout_) {
        stdout_pipe_ = pipe(true);
        ::SetHandleInformation(stdout_pipe_.native_read_handle(), HANDLE_FLAG_INHERIT, 0);
        stdout_write_handle = stdout_pipe_.native_write_handle();
    } else if (!stdout_file_.empty()) {
        ::SECURITY_ATTRIBUTES sa{sizeof(::SECURITY_ATTRIBUTES), nullptr, TRUE};
        stdout_write_handle = ::CreateFileA(stdout_file_.data(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS,
                                            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (stdout_write_handle == INVALID_HANDLE_VALUE) {
            const auto error = last_error();
            NEFORCE_THROW_EXCEPTION(process_exception(error));
        }
    }

    if (use_stderr_ext) {
        stderr_write_handle = external_stderr_pipe_->native_write_handle();
    } else if (capture_stderr_) {
        stderr_pipe_ = pipe(true);
        ::SetHandleInformation(stderr_pipe_.native_read_handle(), HANDLE_FLAG_INHERIT, 0);
        stderr_write_handle = stderr_pipe_.native_write_handle();
    } else if (!stderr_file_.empty()) {
        ::SECURITY_ATTRIBUTES sa{sizeof(::SECURITY_ATTRIBUTES), nullptr, TRUE};
        const wstring stderr_file = character::to_wstring(stderr_file_.view());
        stderr_write_handle = ::CreateFileW(stderr_file.data(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS,
                                            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (stderr_write_handle == INVALID_HANDLE_VALUE) {
            const auto error = last_error();
            NEFORCE_THROW_EXCEPTION(process_exception(error));
        }
    } else if (capture_stdout_ && !capture_stderr_) {
        stderr_write_handle = stdout_write_handle;
    }

    if (use_stdin_ext) {
        stdin_read_handle = external_stdin_pipe_->native_read_handle();
    } else if (!stdin_data_.empty()) {
        stdin_pipe_ = pipe(true);
        ::SetHandleInformation(stdin_pipe_.native_write_handle(), HANDLE_FLAG_INHERIT, 0);
        stdin_read_handle = stdin_pipe_.native_read_handle();
    }

    ::STARTUPINFOW si{};
    si.cb = sizeof(::STARTUPINFOW);
    const bool has_custom_io = capture_stdout_ || capture_stderr_ || !stdin_data_.empty() || use_stdout_ext ||
                               use_stderr_ext || use_stdin_ext || !stdout_file_.empty() || !stderr_file_.empty();

    if (has_custom_io) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdInput = stdin_read_handle;
        si.hStdOutput = stdout_write_handle;
        si.hStdError = stderr_write_handle;
    }

    const string cmd_line = process::build_command_line(executable, args);

    void* env_block = nullptr;
    string env_block_str;
    if (!env_vars_.empty()) {
        auto env_map = environment::all_envs();
        for (const auto& ov: env_vars_) {
            env_map[ov.first] = ov.second;
        }
        for (const auto& entry: env_map) {
            env_block_str += entry.first + "=" + entry.second;
            env_block_str.push_back('\0');
        }
        env_block_str.push_back('\0');
        env_block = env_block_str.data();
    }

    ::PROCESS_INFORMATION pi;
    wstring wcmd_line = character::to_wstring(cmd_line.view());
    wstring wwork_dir = character::to_wstring(work_dir_.view());
    const ::BOOL success =
            ::CreateProcessW(nullptr, wcmd_line.data(), nullptr, nullptr, has_custom_io ? TRUE : FALSE,
                             CREATE_NO_WINDOW, env_block, wwork_dir.empty() ? nullptr : wwork_dir.data(), &si, &pi);

    if (success == FALSE) {
        const auto error = last_error();
        NEFORCE_THROW_EXCEPTION(process_exception(error));
    }

    process_handle_ = pi.hProcess;
    thread_handle_ = pi.hThread;
    process_id_ = pi.dwProcessId;

    if (capture_stdout_ && !use_stdout_ext) {
        stdout_pipe_.close_write();
    }
    if (capture_stderr_ && !use_stderr_ext) {
        stderr_pipe_.close_write();
    }
    if (!stdin_data_.empty() && !use_stdin_ext) {
        stdin_pipe_.close_read();
    }

    if (!stdout_file_.empty() && stdout_write_handle != INVALID_HANDLE_VALUE) {
        ::CloseHandle(stdout_write_handle);
    }
    if (!stderr_file_.empty() && stderr_write_handle != INVALID_HANDLE_VALUE) {
        ::CloseHandle(stderr_write_handle);
    }
#else
    const bool use_stdout_ext = external_stdout_pipe_ != nullptr;
    const bool use_stderr_ext = external_stderr_pipe_ != nullptr;
    const bool use_stdin_ext = external_stdin_pipe_ != nullptr;

    if (!use_stdout_ext && capture_stdout_) {
        stdout_pipe_ = pipe(false);
    }
    if (!use_stderr_ext && capture_stderr_) {
        stderr_pipe_ = pipe(false);
    }
    if (!use_stdin_ext && !stdin_data_.empty()) {
        stdin_pipe_ = pipe(false);
    }

    int notify_fds[2] = {-1, -1};
#    ifdef NEFORCE_PLATFORM_MACOS
    if (::pipe(notify_fds) == -1) {
        const auto error = last_error();
        NEFORCE_THROW_EXCEPTION(process_exception(error));
    }
    ::fcntl(notify_fds[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(notify_fds[1], F_SETFD, FD_CLOEXEC);
#    else
    if (::pipe2(notify_fds, O_CLOEXEC) == -1) {
        const auto error = last_error();
        NEFORCE_THROW_EXCEPTION(process_exception(error));
    }
#    endif

    const ::pid_t pid = ::fork();
    if (pid < 0) {
        ::close(notify_fds[0]);
        ::close(notify_fds[1]);
        const auto error = last_error();
        NEFORCE_THROW_EXCEPTION(process_exception(error));
    }

    if (pid == 0) {
        ::close(notify_fds[0]);

        // Setup stdin
        int stdin_fd = -1;
        if (use_stdin_ext && external_stdin_pipe_->native_read_handle() >= 0) {
            if (external_stdin_pipe_ != external_stdout_pipe_ && external_stdin_pipe_ != external_stderr_pipe_ &&
                external_stdin_pipe_->native_write_handle() >= 0) {
                external_stdin_pipe_->close_write();
            }
            stdin_fd = external_stdin_pipe_->native_read_handle();
        } else if (!stdin_data_.empty() && stdin_pipe_.native_read_handle() >= 0) {
            if (stdin_pipe_.native_write_handle() > STDERR_FILENO) {
                stdin_pipe_.close_write();
            }
            stdin_fd = stdin_pipe_.native_read_handle();
        }

        if (stdin_fd >= 0) {
            if (::dup2(stdin_fd, STDIN_FILENO) == -1) {
                const auto error = last_error();
                const int saved_errno = error.value();
                ::write(notify_fds[1], &saved_errno, sizeof(saved_errno));
                ::_exit(1);
            }
            ::fcntl(STDIN_FILENO, F_SETFD, 0);
            if (stdin_fd > STDERR_FILENO) {
                if (use_stdin_ext) {
                    external_stdin_pipe_->close_read();
                } else {
                    stdin_pipe_.close_read();
                }
            }
        }

        // Setup stdout
        int stdout_fd = -1;
        if (!stdout_file_.empty()) {
            stdout_fd = ::open(stdout_file_.data(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0644);
            if (stdout_fd < 0) {
                const auto error = last_error();
                const int saved_errno = error.value();
                ::write(notify_fds[1], &saved_errno, sizeof(saved_errno));
                ::_exit(1);
            }
        } else if (use_stdout_ext && external_stdout_pipe_->native_write_handle() >= 0) {
            if (external_stdout_pipe_->native_read_handle() > STDERR_FILENO) {
                external_stdout_pipe_->close_read();
            }
            stdout_fd = external_stdout_pipe_->native_write_handle();
        } else if (capture_stdout_ && stdout_pipe_.native_write_handle() >= 0) {
            if (stdout_pipe_.native_read_handle() > STDERR_FILENO) {
                stdout_pipe_.close_read();
            }
            stdout_fd = stdout_pipe_.native_write_handle();
        }

        if (stdout_fd >= 0) {
            if (::dup2(stdout_fd, STDOUT_FILENO) == -1) {
                const auto error = last_error();
                const int saved_errno = error.value();
                ::write(notify_fds[1], &saved_errno, sizeof(saved_errno));
                ::_exit(1);
            }
            ::fcntl(STDOUT_FILENO, F_SETFD, 0);
        }

        // Setup stderr
        int stderr_fd = -1;
        if (!stderr_file_.empty()) {
            stderr_fd = ::open(stderr_file_.data(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0644);
            if (stderr_fd < 0) {
                const auto error = last_error();
                const int saved_errno = error.value();
                ::write(notify_fds[1], &saved_errno, sizeof(saved_errno));
                ::_exit(1);
            }
        } else if (use_stderr_ext && external_stderr_pipe_->native_write_handle() >= 0) {
            if (external_stderr_pipe_->native_read_handle() > STDERR_FILENO) {
                external_stderr_pipe_->close_read();
            }
            stderr_fd = external_stderr_pipe_->native_write_handle();
        } else if (capture_stderr_ && stderr_pipe_.native_write_handle() >= 0) {
            if (stderr_pipe_.native_read_handle() > STDERR_FILENO) {
                stderr_pipe_.close_read();
            }
            stderr_fd = stderr_pipe_.native_write_handle();
        } else if (capture_stdout_ && stdout_fd >= 0) {
            // Merge stderr into stdout
            if (::dup2(stdout_fd, STDERR_FILENO) == -1) {
                // Non-fatal: stderr merging failed
            } else {
                ::fcntl(STDERR_FILENO, F_SETFD, 0);
            }
        }

        if (stderr_fd >= 0) {
            if (::dup2(stderr_fd, STDERR_FILENO) == -1) {
                const auto error = last_error();
                const int saved_errno = error.value();
                ::write(notify_fds[1], &saved_errno, sizeof(saved_errno));
                ::_exit(1);
            }
            ::fcntl(STDERR_FILENO, F_SETFD, 0);
        }

        if (stderr_fd > STDERR_FILENO) {
            if (!stderr_file_.empty()) {
                ::close(stderr_fd);
            } else if (use_stderr_ext) {
                external_stderr_pipe_->close_write();
            } else {
                stderr_pipe_.close_write();
            }
        }

        if (stdout_fd > STDERR_FILENO) {
            if (!stdout_file_.empty()) {
                ::close(stdout_fd);
            } else if (use_stdout_ext) {
                external_stdout_pipe_->close_write();
            } else {
                stdout_pipe_.close_write();
            }
        }

        const auto close_standard_alias = [&](const int source) {
            if (source < 0 || source > STDERR_FILENO) {
                return;
            }
            if (source == STDIN_FILENO && stdin_fd >= 0) {
                return;
            }
            if (source == STDOUT_FILENO && stdout_fd >= 0) {
                return;
            }
            if (source == STDERR_FILENO && (stderr_fd >= 0 || (capture_stdout_ && stdout_fd >= 0))) {
                return;
            }
            ::close(source);
        };
        close_standard_alias(stdin_fd);
        close_standard_alias(stdout_fd);
        close_standard_alias(stderr_fd);
        if (use_stdin_ext && external_stdin_pipe_ != nullptr) {
            close_standard_alias(external_stdin_pipe_->native_read_handle());
        }
        if (use_stdout_ext && external_stdout_pipe_ != nullptr) {
            close_standard_alias(external_stdout_pipe_->native_read_handle());
        } else if (capture_stdout_) {
            close_standard_alias(stdout_pipe_.native_read_handle());
        }
        if (use_stderr_ext && external_stderr_pipe_ != nullptr) {
            close_standard_alias(external_stderr_pipe_->native_read_handle());
        } else if (capture_stderr_) {
            close_standard_alias(stderr_pipe_.native_read_handle());
        }

        if (!work_dir_.empty()) {
            if (::chdir(work_dir_.data()) == -1) {
                const auto error = last_error();
                const int saved_errno = error.value();
                ::write(notify_fds[1], &saved_errno, sizeof(saved_errno));
                ::_exit(1);
            }
        }

        char** argv = build_argv(executable, args);

        if (env_vars_.empty()) {
            ::execvp(executable.data(), argv);
        } else {
            auto env_map = environment::all_envs();
            for (const auto& ov: env_vars_) {
                env_map[ov.first] = ov.second;
            }
            char** envp = build_envp(env_map);
            ::execve(executable.data(), argv, envp);
            free_envp(envp);
        }

        const auto error = last_error();
        const int saved_errno = error.value();
        ::write(notify_fds[1], &saved_errno, sizeof(saved_errno));
        ::close(notify_fds[1]);
        free_argv(argv);
        ::_exit(1);
    }

    ::close(notify_fds[1]);

    if (capture_stdout_ && !use_stdout_ext) {
        stdout_pipe_.close_write();
    }
    if (capture_stderr_ && !use_stderr_ext) {
        stderr_pipe_.close_write();
    }
    if (!stdin_data_.empty() && !use_stdin_ext) {
        stdin_pipe_.close_read();
    }

    int child_errno = 0;
    const ssize_t n = ::read(notify_fds[0], &child_errno, sizeof(child_errno));
    ::close(notify_fds[0]);

    if (n > 0) {
        int status = 0;
        ::waitpid(pid, &status, 0);
        const error_code error{child_errno, system_category()};
        NEFORCE_THROW_EXCEPTION(process_exception(error));
    }

    process_id_ = pid;
#endif

    if (take_chain_output_link(external_stdout_pipe_)) {
        external_stdout_pipe_->close_write();
    }

    started_ = true;

    if (capture_stdout_ || capture_stderr_) {
        reader_running_ = true;
        reader_thread_ = thread(&process::reader_loop, this);
    }

    if (!stdin_data_.empty()) {
        if (!use_stdin_ext) {
#ifdef NEFORCE_PLATFORM_WINDOWS
            ::DWORD written = 0;
            ::WriteFile(stdin_pipe_.native_write_handle(), stdin_data_.data(), static_cast<::DWORD>(stdin_data_.size()),
                        &written, nullptr);
            close_stdin();
#else
            write_stdin_data_safely(stdin_pipe_, stdin_data_);
#endif
        } else {
            stdin_pipe_.close();
        }
        stdin_data_.clear();
    }
}

void process::start_elevated(const string& executable, const vector<string>& args, elevation_tool tool) {
    if (capture_stdout_ || capture_stderr_ || !stdin_data_.empty()) {
        NEFORCE_THROW_EXCEPTION(process_exception("Pipe capture is not supported for elevated processes"));
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    const string params = build_params_string(args);
    wstring wexecutable = character::to_wstring(executable.view());
    wstring wparams = character::to_wstring(params.view());
    wstring wwork_dir = character::to_wstring(work_dir_.view());

    ::SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"runas";
    sei.lpFile = wexecutable.data();
    sei.lpParameters = wparams.empty() ? nullptr : wparams.data();
    sei.lpDirectory = wwork_dir.empty() ? nullptr : wwork_dir.data();
    sei.nShow = SW_HIDE;

    if (::ShellExecuteExW(&sei) == FALSE) {
        const ::DWORD err = ::GetLastError();
        if (err == ERROR_CANCELLED) {
            NEFORCE_THROW_EXCEPTION(process_exception("User cancelled elevation prompt"));
        }
        const auto error = last_error();
        NEFORCE_THROW_EXCEPTION(process_exception(error));
    }

    process_handle_ = sei.hProcess;
    process_id_ = ::GetProcessId(sei.hProcess);
    started_ = true;
#else
    string elevation_tool;
    switch (tool) {
        case elevation_tool::sudo:
            elevation_tool = "/usr/bin/sudo";
            break;
        case elevation_tool::pkexec:
            elevation_tool = "/usr/bin/pkexec";
            break;
        case elevation_tool::auto_:
        default:
            elevation_tool = has_pkexec() ? "/usr/bin/pkexec" : "/usr/bin/sudo";
            break;
    }

    vector<string> elevated_args;
    if (elevation_tool == "/usr/bin/sudo") {
        elevated_args.push_back("--");
    }
    elevated_args.push_back(executable);
    for (const auto& a: args) {
        elevated_args.push_back(a);
    }

    start(elevation_tool, elevated_args);
#endif
}

int process::wait(const milliseconds timeout) {
    if (!started_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Process not started"));
    }
    if (finished_) {
        return exit_code_;
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::DWORD timeout_count =
            (timeout.count() < 0) ? numeric_traits<::DWORD>::max() : static_cast<::DWORD>(timeout.count());
    const ::DWORD result = ::WaitForSingleObject(process_handle_, timeout_count);

    if (result == WAIT_TIMEOUT) {
        return -1;
    }
    if (result == WAIT_FAILED) {
        NEFORCE_THROW_EXCEPTION(process_exception("WaitForSingleObject failed"));
    }

    ::DWORD exit = 0;
    if (::GetExitCodeProcess(process_handle_, &exit) == FALSE) {
        NEFORCE_THROW_EXCEPTION(process_exception("GetExitCodeProcess failed"));
    }
    exit_code_ = static_cast<int>(exit);
#else
    int status = 0;

    if (timeout.count() < 0) {
        if (::waitpid(process_id_, &status, 0) == -1) {
            const auto error = last_error();
            NEFORCE_THROW_EXCEPTION(process_exception(error));
        }
    } else {
        milliseconds elapsed = 0;

        while (elapsed < timeout) {
            constexpr milliseconds interval = 50;
            const ::pid_t result = ::waitpid(process_id_, &status, WNOHANG);
            if (result == -1) {
                const auto error = last_error();
                if (error.error() == errc::no_child_process) {
                    exit_code_ = 0;
                    finished_ = true;
                    reader_running_ = false;
                    if (reader_thread_.joinable()) {
                        reader_thread_.join();
                    }
                    return exit_code_;
                }
                NEFORCE_THROW_EXCEPTION(process_exception(error));
            }
            if (result > 0) {
                break;
            }

            this_thread::sleep_for(interval);
            elapsed += interval;
        }

        if (elapsed >= timeout) {
            return -1;
        }
    }

    if (WIFEXITED(status)) {
        exit_code_ = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        exit_code_ = -static_cast<int>(WTERMSIG(status));
    } else {
        exit_code_ = -1;
    }
#endif

    finished_ = true;

    reader_running_ = false;
    if (reader_thread_.joinable()) {
        reader_thread_.join();
    }

    if (capture_stdout_ && stdout_pipe_.is_valid()) {
        stdout_buf_ += stdout_pipe_.read_available();
    }
    if (capture_stderr_ && stderr_pipe_.is_valid()) {
        stderr_buf_ += stderr_pipe_.read_available();
    }

    return exit_code_;
}

void process::terminate() {
    if (!started_ || finished_) {
        return;
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    ::TerminateProcess(process_handle_, 1);
    ::WaitForSingleObject(process_handle_, 5000);
#else
    ::kill(process_id_, SIGTERM);
    ::usleep(100000);

    if (::kill(process_id_, 0) == 0) {
        ::kill(process_id_, SIGKILL);
    }

    int status = 0;
    while (::waitpid(process_id_, &status, 0) == -1 && errno == EINTR) {
        this_thread::yield();
    }
#endif

    finished_ = true;

    reader_running_ = false;
    if (reader_thread_.joinable()) {
        reader_thread_.join();
    }

    if (capture_stdout_ && stdout_pipe_.is_valid()) {
        stdout_buf_ += stdout_pipe_.read_available();
    }
    if (capture_stderr_ && stderr_pipe_.is_valid()) {
        stderr_buf_ += stderr_pipe_.read_available();
    }
}

void process::suspend() {
    if (!started_ || finished_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Process not in a suspendable state"));
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE hSnapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE) {
        NEFORCE_THROW_EXCEPTION(process_exception("CreateToolhelp32Snapshot failed"));
    }

    ::THREADENTRY32 te{};
    te.dwSize = sizeof(te);

    if (::Thread32First(hSnapshot, &te) == TRUE) {
        do {
            if (te.th32OwnerProcessID == process_id_) {
                const ::HANDLE hThread = ::OpenThread(
                        THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
                if (hThread != nullptr) {
                    ::SuspendThread(hThread);
                    ::CloseHandle(hThread);
                }
            }
        } while (::Thread32Next(hSnapshot, &te) == TRUE);
    }

    ::CloseHandle(hSnapshot);
#else
    if (::kill(process_id_, SIGSTOP) != 0) {
        const auto error = last_error();
        NEFORCE_THROW_EXCEPTION(process_exception(error));
    }
#endif
}

void process::resume() {
    if (!started_ || finished_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Process not in a resumable state"));
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE hSnapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE) {
        NEFORCE_THROW_EXCEPTION(process_exception("CreateToolhelp32Snapshot failed"));
    }

    ::THREADENTRY32 te{};
    te.dwSize = sizeof(te);

    if (::Thread32First(hSnapshot, &te) == TRUE) {
        do {
            if (te.th32OwnerProcessID == process_id_) {
                const ::HANDLE hThread = ::OpenThread(
                        THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
                if (hThread != nullptr) {
                    ::ResumeThread(hThread);
                    ::CloseHandle(hThread);
                }
            }
        } while (::Thread32Next(hSnapshot, &te) == TRUE);
    }

    ::CloseHandle(hSnapshot);
#else
    if (::kill(process_id_, SIGCONT) != 0) {
        const auto error = last_error();
        NEFORCE_THROW_EXCEPTION(process_exception(error));
    }
#endif
}

bool process::is_running() const {
    if (!started_ || finished_) {
        return false;
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    ::DWORD exit = 0;
    if (::GetExitCodeProcess(process_handle_, &exit) == TRUE) {
        return exit == STILL_ACTIVE;
    }
    return false;
#else
    const state s = get_state(process_id_);
    if (s == state::exited) {
        return false;
    }
    if (s != state::unknown) {
        return true;
    }
    return ::kill(process_id_, 0) == 0;
#endif
}

process::state process::get_state() const {
    if (!started_) {
        return state::unknown;
    }
    if (finished_) {
        return state::exited;
    }

    return get_state(process_id_);
}

process::memory_info process::get_memory_info() const {
    if (!started_) {
        return {};
    }
    return get_memory_info(process_id_);
}

process::time_info process::get_time_info() const {
    if (!started_) {
        return {};
    }
    return get_time_info(process_id_);
}

void process::write_stdin(const string& data) {
    if (!started_ || finished_) {
        NEFORCE_THROW_EXCEPTION(process_exception("Process not running, cannot write to stdin"));
    }

    pipe& target = external_stdin_pipe_ != nullptr ? *external_stdin_pipe_ : stdin_pipe_;
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (target.native_write_handle() == nullptr) {
        NEFORCE_THROW_EXCEPTION(process_exception("stdin pipe not open"));
    }
    ::DWORD written = 0;
    ::WriteFile(target.native_write_handle(), data.data(), static_cast<::DWORD>(data.size()), &written, nullptr);
#else
    if (target.native_write_handle() < 0) {
        NEFORCE_THROW_EXCEPTION(process_exception("stdin pipe not open"));
    }
    target.write(data.data(), data.size());
#endif
}

void process::close_stdin() {
#ifdef NEFORCE_PLATFORM_WINDOWS
    stdin_pipe_.close_write();
#else
    stdin_pipe_.close_write();
#endif
}

process::shell_result process::execute_shell(const string& command, const milliseconds timeout) {
    if (command.empty()) {
        NEFORCE_THROW_EXCEPTION(process_exception("Empty shell command"));
    }

    process p;
    p.set_capture_stdout(true);
    p.set_capture_stderr(true);

#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", command});
#else
    p.start("/bin/sh", {"-c", command});
#endif

    const int exit_code = p.wait(timeout);

    if (exit_code == -1 && timeout.count() >= 0) {
        p.terminate();
        NEFORCE_THROW_EXCEPTION(process_exception("Command execution timeout"));
    }

    return {exit_code, p.stdout_buf_, p.stderr_buf_};
}

process::shell_result process::execute_elevated_shell(const string& command, const milliseconds timeout,
                                                      const elevation_tool tool) {
    if (command.empty()) {
        NEFORCE_THROW_EXCEPTION(process_exception("Empty shell command"));
    }

    process p;

#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start_elevated("cmd.exe", {"/c", command}, tool);
#else
    p.start_elevated("/bin/sh", {"-c", command}, tool);
#endif

    const int exit_code = p.wait(timeout);

    if (exit_code == -1 && timeout.count() >= 0) {
        p.terminate();
        NEFORCE_THROW_EXCEPTION(process_exception("Command execution timeout"));
    }

    return {exit_code, "", ""};
}

process::native_id_type process::current_id() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    return ::GetCurrentProcessId();
#else
    return ::getpid();
#endif
}

process::privilege_level process::current_privilege_level() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    ::BOOL is_admin = FALSE;
    ::SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    ::PSID admin_sid = nullptr;
    if (::AllocateAndInitializeSid(&nt_auth, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0,
                                   &admin_sid) == TRUE) {
        ::CheckTokenMembership(nullptr, admin_sid, &is_admin);
        ::FreeSid(admin_sid);
        return is_admin == TRUE ? privilege_level::privileged : privilege_level::not_privileged;
    }
    return privilege_level::unknown;
#else
    return (::geteuid() == 0) ? privilege_level::privileged : privilege_level::not_privileged;
#endif
}

vector<process::snapshot_entry> process::snapshot() {
    vector<snapshot_entry> out;
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE tool_snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (tool_snapshot == INVALID_HANDLE_VALUE) {
        return out;
    }
    const auto system_facts = system_process_facts_of_processes();
    ::PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (::Process32FirstW(tool_snapshot, &entry) == TRUE) {
        do {
            if (entry.th32ProcessID == 0) {
                continue;
            }
            snapshot_entry item;
            item.pid = static_cast<uint32_t>(entry.th32ProcessID);
            item.parent_pid = static_cast<uint32_t>(entry.th32ParentProcessID);
            item.threads = static_cast<uint32_t>(entry.cntThreads);
            item.name = wcharacter::to_string(entry.szExeFile);
            const auto facts = system_facts.find(item.pid);
            if (facts != system_facts.end()) {
                item.virtual_bytes = facts->second.virtual_size;
                if (facts->second.threads != 0) {
                    item.threads = facts->second.threads;
                }
                if (facts->second.create_time.count() != 0) {
                    item.start_time = facts->second.create_time;
                }
            }
            const ::HANDLE handle =
                    ::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, entry.th32ProcessID);
            if (handle != nullptr) {
                ::DWORD state_code = 0;
                if (::GetExitCodeProcess(handle, &state_code) == TRUE) {
                    item.status = state_code == STILL_ACTIVE ? state::running : state::exited;
                }
                ::PROCESS_MEMORY_COUNTERS counters{};
                if (::GetProcessMemoryInfo(handle, &counters, sizeof(counters)) == TRUE) {
                    item.rss_bytes = byte_size{static_cast<uint64_t>(counters.WorkingSetSize)};
                }
                ::FILETIME creation{};
                ::FILETIME exit_time{};
                ::FILETIME kernel_time{};
                ::FILETIME user_time{};
                if (::GetProcessTimes(handle, &creation, &exit_time, &kernel_time, &user_time) == TRUE) {
                    item.start_time = filetime_to_unix_ms(creation);
                    item.user_time = filetime_span_ms(user_time);
                    item.system_time = filetime_span_ms(kernel_time);
                }
                item.command = query_process_command_line(handle);
                item.io = io_info_of_handle(handle);
                item.user = user_name_of_handle(handle);
                ::CloseHandle(handle);
            }
            out.push_back(move(item));
        } while (::Process32NextW(tool_snapshot, &entry) == TRUE);
    }
    ::CloseHandle(tool_snapshot);
#elif defined(NEFORCE_PLATFORM_LINUX)
    const auto page_size = static_cast<uint64_t>(process_page_size());
    const uint64_t ticks = clock_ticks_per_second();
    const path proc("/proc");
    for (const auto& directory: proc.children()) {
        const auto name_view = directory.filename();
        if (name_view.empty() || name_view[0] < '0' || name_view[0] > '9') {
            continue;
        }
        uint32_t process_id = 0;
        try {
            process_id = static_cast<uint32_t>(to_uint64(name_view));
        } catch (const exception&) {
            continue;
        }
        linux_proc_stat stat_data;
        if (!parse_proc_stat(process_id, stat_data)) {
            continue;
        }
        snapshot_entry item;
        item.pid = process_id;
        item.parent_pid = stat_data.parent_pid;
        item.name = move(stat_data.name);
        item.status = state_from_char(stat_data.state);
        item.state_code = stat_data.state;
        item.threads = stat_data.threads;
        item.rss_bytes = stat_data.resident_pages * page_size;
        item.virtual_bytes = stat_data.virtual_bytes;
        item.user_time = time_cast<milliseconds>(stat_data.user_ticks) / ticks;
        item.system_time = time_cast<milliseconds>(stat_data.system_ticks) / ticks;
        item.start_time = start_time(stat_data.start_ticks);
        item.nice = stat_data.nice;
        item.kernel_thread = (stat_data.flags & 0x00200000ULL) != 0;
        item.io = io_info_from_proc(process_id);
        uint32_t uid = 0;
        if (owner_uid_of(process_id, uid)) {
            item.uid = uid;
            item.user = user_name_of_uid(uid);
        }
        string command = read_text_file(proc / to_string(process_id).view() / "cmdline");
        if (!command.empty()) {
            for (auto& value: command) {
                if (value == '\0') {
                    value = ' ';
                }
            }
            item.command = command.trim();
        }
        out.push_back(move(item));
    }
#elif defined(NEFORCE_PLATFORM_MACOS)
    int mib[3] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL};
    ::size_t length = 0;
    if (::sysctl(mib, 3, nullptr, &length, nullptr, 0) != 0 || length == 0) {
        return out;
    }
    length += sizeof(::kinfo_proc) * 16;
    vector<::kinfo_proc> entries(length / sizeof(::kinfo_proc));
    if (::sysctl(mib, 3, entries.data(), &length, nullptr, 0) != 0) {
        return out;
    }
    entries.resize(length / sizeof(::kinfo_proc));

    for (const auto& entry: entries) {
        const auto process_id = static_cast<native_id_type>(entry.kp_proc.p_pid);
        if (process_id == 0) {
            continue;
        }
        snapshot_entry item;
        item.pid = static_cast<uint32_t>(process_id);
        item.parent_pid = static_cast<uint32_t>(entry.kp_eproc.e_ppid);
        item.name = entry.kp_proc.p_comm;
        item.status = darwin_state_of(static_cast<uint32_t>(entry.kp_proc.p_stat));
        item.nice = entry.kp_proc.p_nice;
        item.kernel_thread = (entry.kp_proc.p_flag & P_SYSTEM) != 0;

        ::proc_taskinfo task{};
        if (darwin_task_info(process_id, task)) {
            item.threads = static_cast<uint32_t>(task.pti_threadnum);
            item.rss_bytes = byte_size{static_cast<uint64_t>(task.pti_resident_size)};
            item.virtual_bytes = byte_size{static_cast<uint64_t>(task.pti_virtual_size)};
            item.user_time = task.pti_total_user / 1'000'000ULL;
            item.system_time = task.pti_total_system / 1'000'000ULL;
        }

        ::proc_bsdinfo bsd{};
        if (darwin_bsd_info(process_id, bsd)) {
            item.uid = static_cast<uint32_t>(bsd.pbi_uid);
            item.user = user_name_of_uid(item.uid);
            item.start_time = bsd.pbi_start_tvsec * 1000ULL + bsd.pbi_start_tvusec / 1000ULL;
        }
        item.command = darwin_command_line(process_id);
        out.push_back(move(item));
    }
#elif defined(NEFORCE_PLATFORM_FREEBSD)
    const auto page_size = static_cast<uint64_t>(process_page_size());
    for (const auto& info: freebsd_all_procs()) {
        if (info.ki_pid == 0) {
            continue;
        }
        snapshot_entry item;
        item.pid = static_cast<uint32_t>(info.ki_pid);
        item.parent_pid = static_cast<uint32_t>(info.ki_ppid);
        item.name = info.ki_comm;
        item.status = freebsd_state_of(info.ki_stat);
        item.threads = static_cast<uint32_t>(info.ki_numthreads);
        item.rss_bytes = byte_size{static_cast<uint64_t>(info.ki_rssize)} * page_size;
        item.virtual_bytes = byte_size{static_cast<uint64_t>(info.ki_size)};
        item.user_time = freebsd_timeval_ms(info.ki_rusage.ru_utime);
        item.system_time = freebsd_timeval_ms(info.ki_rusage.ru_stime);
        item.start_time = freebsd_timeval_ms(info.ki_start);
        item.nice = static_cast<int32_t>(static_cast<byte_t>(info.ki_nice));
        item.kernel_thread = (info.ki_flag & 0x00000200) != 0;
        item.io = freebsd_io_info(info);
        item.uid = static_cast<uint32_t>(info.ki_uid);
        item.user = user_name_of_uid(item.uid);
        item.command = freebsd_command_line(static_cast<native_id_type>(item.pid));
        out.push_back(move(item));
    }
#endif
    return out;
}

string process::get_name(const native_id_type process_id) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, process_id);
    if (handle == nullptr) {
        return {};
    }
    wchar_t process_name[MAX_PATH] = {};
    ::HMODULE module = nullptr;
    ::DWORD needed = 0;
    string name;
    if (::EnumProcessModules(handle, &module, sizeof(::HMODULE), &needed) == TRUE) {
        if (::GetModuleBaseNameW(handle, module, process_name, MAX_PATH) != 0) {
            name = wcharacter::to_string(process_name);
        }
    }
    ::CloseHandle(handle);
    return name;
#elif defined(NEFORCE_PLATFORM_LINUX)
    linux_proc_stat stat_data;
    if (parse_proc_stat(static_cast<uint32_t>(process_id), stat_data)) {
        return move(stat_data.name);
    }
    return {};
#elif defined(NEFORCE_PLATFORM_MACOS)
    return darwin_name(process_id);
#else
    ::kinfo_proc info{};
    if (freebsd_kinfo(process_id, info)) {
        return info.ki_comm;
    }
    return {};
#endif
}

string process::current_name() { return get_name(current_id()); }

process::state process::current_state() { return get_state(current_id()); }

string process::current_command_line() { return get_command_line(current_id()); }

string process::get_command_line(native_id_type process_id) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, process_id);
    if (handle == nullptr) {
        return {};
    }
    string command = query_process_command_line(handle);
    ::CloseHandle(handle);
    return command;
#elif defined(NEFORCE_PLATFORM_LINUX)
    string command = read_text_file(path("/proc") / to_string(process_id).view() / "cmdline");
    if (command.empty()) {
        return {};
    }
    for (auto& value: command) {
        if (value == '\0') {
            value = ' ';
        }
    }
    return command.trim();
#elif defined(NEFORCE_PLATFORM_MACOS)
    return darwin_command_line(process_id);
#else
    return freebsd_command_line(process_id);
#endif
}

string process::get_executable_path(native_id_type process_id) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, process_id);
    if (handle == nullptr) {
        return {};
    }
    wchar_t buffer[MAX_PATH] = {};
    string result;
    if (::GetModuleFileNameExW(handle, nullptr, buffer, MAX_PATH) != 0) {
        result = wcharacter::to_string(buffer);
    }
    ::CloseHandle(handle);
    return result;
#elif defined(NEFORCE_PLATFORM_LINUX)
    char buffer[4096] = {};
    const string link = string("/proc/") + to_string(process_id) + "/exe";
    const ssize_t length = ::readlink(link.data(), buffer, sizeof(buffer) - 1);
    if (length <= 0) {
        return {};
    }
    return {buffer, static_cast<size_t>(length)};
#elif defined(NEFORCE_PLATFORM_MACOS)
    return darwin_executable(process_id);
#else
    return freebsd_executable(process_id);
#endif
}

process::time_info process::get_time_info(const native_id_type process_id) {
    time_info info;
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, process_id);
    if (handle == nullptr) {
        return info;
    }
    ::FILETIME creation{};
    ::FILETIME exit_time{};
    ::FILETIME kernel_time{};
    ::FILETIME user_time{};
    if (::GetProcessTimes(handle, &creation, &exit_time, &kernel_time, &user_time) == TRUE) {
        const milliseconds started_at{filetime_to_unix_ms(creation)};
        const milliseconds now = unix_time();
        info.user_time = filetime_span_ms(user_time);
        info.kernel_time = filetime_span_ms(kernel_time);
        info.wall_time = now > started_at ? now - started_at : 0;
    }
    ::CloseHandle(handle);
#elif defined(NEFORCE_PLATFORM_LINUX)
    linux_proc_stat stat_data;
    if (!parse_proc_stat(static_cast<uint32_t>(process_id), stat_data)) {
        return info;
    }
    const uint64_t ticks = clock_ticks_per_second();
    info.user_time = time_cast<milliseconds>(stat_data.user_ticks) / ticks;
    info.kernel_time = time_cast<milliseconds>(stat_data.system_ticks) / ticks;
    const milliseconds started_at = start_time(stat_data.start_ticks);
    const milliseconds now = unix_time();
    info.wall_time = now > started_at ? now - started_at : 0;
#elif defined(NEFORCE_PLATFORM_MACOS)
    ::proc_bsdinfo bsd{};
    if (!darwin_bsd_info(process_id, bsd)) {
        return info;
    }
    ::proc_taskinfo task{};
    if (darwin_task_info(process_id, task)) {
        info.user_time = task.pti_total_user / 1'000'000ULL;
        info.kernel_time = task.pti_total_system / 1'000'000ULL;
    }
    const milliseconds started_at{bsd.pbi_start_tvsec * 1000ULL + bsd.pbi_start_tvusec / 1000ULL};
    const milliseconds now = unix_time();
    info.wall_time = now > started_at ? now - started_at : 0;
#else
    ::kinfo_proc process_info{};
    if (!freebsd_kinfo(process_id, process_info)) {
        return info;
    }
    info.user_time = freebsd_timeval_ms(process_info.ki_rusage.ru_utime);
    info.kernel_time = freebsd_timeval_ms(process_info.ki_rusage.ru_stime);
    const milliseconds started_at{freebsd_timeval_ms(process_info.ki_start)};
    const milliseconds now = unix_time();
    info.wall_time = now > started_at ? now - started_at : 0;
#endif
    return info;
}

process::time_info process::current_time_info() { return get_time_info(current_id()); }

process::memory_info process::get_memory_info(native_id_type process_id) {
    memory_info mem_info;

#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, process_id);
    if (handle == nullptr) {
        return mem_info;
    }

    ::PROCESS_MEMORY_COUNTERS counters{};
    if (::GetProcessMemoryInfo(handle, &counters, sizeof(counters)) == TRUE) {
        mem_info.working_set_size = byte_size{static_cast<uint64_t>(counters.WorkingSetSize)};
        mem_info.peak_working_set_size = byte_size{static_cast<uint64_t>(counters.PeakWorkingSetSize)};
        mem_info.pagefile_usage = byte_size{static_cast<uint64_t>(counters.PagefileUsage)};
        mem_info.peak_pagefile_usage = byte_size{static_cast<uint64_t>(counters.PeakPagefileUsage)};
    }
    mem_info.virtual_size = byte_size{static_cast<uint64_t>(virtual_size_of(handle))};
    ::CloseHandle(handle);
#elif defined(NEFORCE_PLATFORM_LINUX)
    linux_proc_stat stat_data;
    if (parse_proc_stat(static_cast<uint32_t>(process_id), stat_data)) {
        mem_info.virtual_size = stat_data.virtual_bytes;
        mem_info.working_set_size = stat_data.resident_pages * process_page_size();
    }

    const string status = read_text_file(path("/proc") / to_string(process_id).view() / "status");
    size_t position = 0;
    string line;
    while (getline(status.view(), position, line)) {
        if (line.starts_with("VmHWM:")) {
            mem_info.peak_working_set_size = kilobytes_value(line.view()) * 1024;
        } else if (line.starts_with("VmSwap:")) {
            mem_info.pagefile_usage = kilobytes_value(line.view()) * 1024;
        }
    }
    mem_info.peak_pagefile_usage = byte_size{};
#elif defined(NEFORCE_PLATFORM_MACOS)
    ::proc_taskinfo task{};
    if (darwin_task_info(process_id, task)) {
        mem_info.virtual_size = byte_size{static_cast<uint64_t>(task.pti_virtual_size)};
        mem_info.working_set_size = byte_size{static_cast<uint64_t>(task.pti_resident_size)};
        mem_info.peak_working_set_size = mem_info.working_set_size;
    }
#else
    ::kinfo_proc process_info{};
    if (freebsd_kinfo(process_id, process_info)) {
        mem_info.virtual_size = byte_size{static_cast<uint64_t>(process_info.ki_size)};
        mem_info.working_set_size =
                byte_size{static_cast<uint64_t>(process_info.ki_rssize)} * static_cast<uint64_t>(process_page_size());
    }
#endif
    return mem_info;
}

process::memory_info process::current_memory_info() { return get_memory_info(current_id()); }

process::state process::get_state(native_id_type process_id) {
    if (process_id == 0) {
        return state::unknown;
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, process_id);
    if (handle == nullptr) {
        return state::unknown;
    }

    ::DWORD exit_code = 0;
    auto result = state::unknown;
    if (::GetExitCodeProcess(handle, &exit_code) == TRUE) {
        if (exit_code != STILL_ACTIVE) {
            result = state::exited;
        } else {
            result = state::running;
            const ::HANDLE tool_snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (tool_snapshot != INVALID_HANDLE_VALUE) {
                ::THREADENTRY32 entry{};
                entry.dwSize = sizeof(entry);
                if (::Thread32First(tool_snapshot, &entry) == TRUE) {
                    do {
                        if (entry.th32OwnerProcessID != process_id) {
                            continue;
                        }
                        const ::HANDLE thread_handle =
                                ::OpenThread(THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
                        if (thread_handle != nullptr) {
                            const ::DWORD suspend_count = ::SuspendThread(thread_handle);
                            ::ResumeThread(thread_handle);
                            ::CloseHandle(thread_handle);
                            if (suspend_count != static_cast<::DWORD>(-1) && suspend_count > 0) {
                                result = state::suspended;
                            }
                        }
                        break;
                    } while (::Thread32Next(tool_snapshot, &entry) == TRUE);
                }
                ::CloseHandle(tool_snapshot);
            }
        }
    }
    ::CloseHandle(handle);
    return result;
#elif defined(NEFORCE_PLATFORM_LINUX)
    linux_proc_stat stat_data;
    if (parse_proc_stat(static_cast<uint32_t>(process_id), stat_data)) {
        return state_from_char(stat_data.state);
    }
    if (::kill(process_id, 0) != 0) {
        return state::exited;
    }
    return state::unknown;
#elif defined(NEFORCE_PLATFORM_MACOS)
    ::proc_bsdinfo bsd{};
    if (darwin_bsd_info(process_id, bsd)) {
        return darwin_state_of(bsd.pbi_status);
    }
    ::proc_bsdshortinfo short_bsd{};
    if (darwin_short_bsd_info(process_id, short_bsd)) {
        return darwin_state_of(short_bsd.pbsi_status);
    }
    ::kinfo_proc kinfo{};
    if (darwin_kinfo(process_id, kinfo)) {
        return darwin_state_of(static_cast<uint32_t>(static_cast<unsigned char>(kinfo.kp_proc.p_stat)));
    }
    if (::kill(process_id, 0) != 0) {
        return state::exited;
    }
    return state::unknown;
#else
    ::kinfo_proc process_info{};
    if (freebsd_kinfo(process_id, process_info)) {
        return freebsd_state_of(process_info.ki_stat);
    }
    if (::kill(process_id, 0) != 0) {
        return state::exited;
    }
    return state::unknown;
#endif
}

process::privilege_level process::get_privilege_level(native_id_type process_id) {
    try {
#ifdef NEFORCE_PLATFORM_WINDOWS
        if (process_id == ::GetCurrentProcessId()) {
            ::BOOL is_admin = FALSE;
            ::SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
            ::PSID admin_sid = nullptr;
            if (::AllocateAndInitializeSid(&nt_auth, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0,
                                           0, 0, 0, &admin_sid) == TRUE) {
                if (::CheckTokenMembership(nullptr, admin_sid, &is_admin) == FALSE) {
                    is_admin = FALSE;
                }
                ::FreeSid(admin_sid);
                return is_admin == TRUE ? privilege_level::privileged : privilege_level::not_privileged;
            }
            return privilege_level::unknown;
        }

        const ::HANDLE hProcess = ::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, process_id);
        if (hProcess == nullptr) {
            return privilege_level::unknown;
        }

        ::HANDLE hToken = nullptr;
        if (::OpenProcessToken(hProcess, TOKEN_QUERY, &hToken) == FALSE) {
            ::CloseHandle(hProcess);
            return privilege_level::unknown;
        }

        ::SID_IDENTIFIER_AUTHORITY NtAuthority = SECURITY_NT_AUTHORITY;
        ::PSID pAdminSid = nullptr;
        if (::AllocateAndInitializeSid(&NtAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0,
                                       0, 0, 0, &pAdminSid) == FALSE) {
            ::CloseHandle(hToken);
            ::CloseHandle(hProcess);
            return privilege_level::unknown;
        }

        ::BOOL bIsAdmin = FALSE;
        const ::BOOL checkResult = ::CheckTokenMembership(hToken, pAdminSid, &bIsAdmin);
        ::FreeSid(pAdminSid);
        ::CloseHandle(hToken);
        ::CloseHandle(hProcess);

        if (checkResult == FALSE) {
            return privilege_level::unknown;
        }
        return (bIsAdmin == TRUE) ? privilege_level::privileged : privilege_level::not_privileged;
#elif defined(NEFORCE_PLATFORM_LINUX)
        const string status = read_text_file(path("/proc") / to_string(process_id).view() / "status");
        size_t position = 0;
        string line;
        while (getline(status.view(), position, line)) {
            if (!line.starts_with("Uid:")) {
                continue;
            }
            const auto parts = line.substr(4).split(" \t");
            if (parts.size() < 2) {
                return privilege_level::unknown;
            }
            try {
                return to_uint64(parts[1].view()) == 0 ? privilege_level::privileged : privilege_level::not_privileged;
            } catch (const exception&) {
                return privilege_level::unknown;
            }
        }
        return privilege_level::unknown;
#elif defined(NEFORCE_PLATFORM_MACOS)
        ::proc_bsdinfo bsd{};
        if (!darwin_bsd_info(process_id, bsd)) {
            return privilege_level::unknown;
        }
        return bsd.pbi_uid == 0 ? privilege_level::privileged : privilege_level::not_privileged;
#else
        ::kinfo_proc process_info{};
        if (!freebsd_kinfo(process_id, process_info)) {
            return privilege_level::unknown;
        }
        return process_info.ki_uid == 0 ? privilege_level::privileged : privilege_level::not_privileged;
#endif
    } catch (...) {
        return privilege_level::unknown;
    }
}

bool process::check_permission(native_id_type process_id, permission perm) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    ::DWORD desired_access = 0;
    const int value = static_cast<int>(perm);
    if ((value & static_cast<int>(permission::read)) != 0) {
        desired_access |= PROCESS_VM_READ;
    }
    if ((value & static_cast<int>(permission::write)) != 0) {
        desired_access |= PROCESS_VM_WRITE;
    }
    if ((value & static_cast<int>(permission::terminate)) != 0) {
        desired_access |= PROCESS_TERMINATE;
    }
    if ((value & static_cast<int>(permission::query_info)) != 0) {
        desired_access |= PROCESS_QUERY_INFORMATION;
    }
    if (desired_access == 0) {
        desired_access = PROCESS_QUERY_LIMITED_INFORMATION;
    }

    const ::HANDLE handle = ::OpenProcess(desired_access, FALSE, process_id);
    if (handle == nullptr) {
        return false;
    }
    ::CloseHandle(handle);
    return true;
#elif defined(NEFORCE_PLATFORM_LINUX)
    const string proc_path = string("/proc/") + to_string(process_id);
    if (::access(proc_path.data(), F_OK) != 0) {
        return false;
    }

    const int value = static_cast<int>(perm);
    if (value == 0) {
        return true;
    }
    if ((value & static_cast<int>(permission::execute)) != 0) {
        return false;
    }

    constexpr int owner_only = static_cast<int>(permission::read) | static_cast<int>(permission::write) |
                               static_cast<int>(permission::terminate);
    if ((value & owner_only) == 0) {
        return true;
    }
    if (::geteuid() == 0) {
        return true;
    }
    uint32_t uid = 0;
    if (!owner_uid_of(static_cast<uint32_t>(process_id), uid)) {
        return false;
    }
    return uid == static_cast<uint32_t>(::geteuid());
#elif defined(NEFORCE_PLATFORM_MACOS)
    ::proc_bsdinfo bsd{};
    if (!darwin_bsd_info(process_id, bsd)) {
        return false;
    }

    const int value = static_cast<int>(perm);
    if (value == 0) {
        return true;
    }
    if ((value & static_cast<int>(permission::execute)) != 0) {
        return false;
    }

    constexpr int owner_only = static_cast<int>(permission::read) | static_cast<int>(permission::write) |
                               static_cast<int>(permission::terminate);
    if ((value & owner_only) == 0) {
        return true;
    }
    if (::geteuid() == 0) {
        return true;
    }
    return bsd.pbi_uid == static_cast<uid_t>(::geteuid());
#else
    ::kinfo_proc process_info{};
    if (!freebsd_kinfo(process_id, process_info)) {
        return false;
    }

    const int value = static_cast<int>(perm);
    if (value == 0) {
        return true;
    }
    if ((value & static_cast<int>(permission::execute)) != 0) {
        return false;
    }

    constexpr int owner_only = static_cast<int>(permission::read) | static_cast<int>(permission::write) |
                               static_cast<int>(permission::terminate);
    if ((value & owner_only) == 0) {
        return true;
    }
    if (::geteuid() == 0) {
        return true;
    }
    return process_info.ki_uid == static_cast<uid_t>(::geteuid());
#endif
}

process::native_id_type process::spawn(const string& executable, const vector<string>& args) {
    process p;
    p.start(executable, args);
    const native_id_type id = p.id();
    p.detach_handles();
    return id;
}

int process::run(const string& executable, const vector<string>& args, const milliseconds timeout) {
    process p;
    p.start(executable, args);
    const int rc = p.wait(timeout);
    if (rc == -1 && timeout.count() >= 0) {
        p.terminate();
        NEFORCE_THROW_EXCEPTION(process_exception("Process execution timeout"));
    }
    return rc;
}

process::shell_result process::run_capture(const string& executable, const vector<string>& args,
                                           const milliseconds timeout) {
    process p;
    p.set_capture_stdout(true);
    p.set_capture_stderr(true);
    p.start(executable, args);
    const int rc = p.wait(timeout);
    if (rc == -1 && timeout.count() >= 0) {
        p.terminate();
        NEFORCE_THROW_EXCEPTION(process_exception("Process execution timeout"));
    }
    return {rc, p.stdout_output(), p.stderr_output()};
}

void process::chain(process& first, process& second) {
    second.stdin_pipe_ = pipe(false);
    first.set_external_stdout(second.stdin_pipe_);
    second.set_external_stdin(second.stdin_pipe_);
    register_chain_output_link(&second.stdin_pipe_);
}

void process::chain(const vector<process*>& processes) {
    if (processes.size() < 2) {
        return;
    }
    for (size_t i = 0; i < processes.size() - 1; ++i) {
        chain(*processes[i], *processes[i + 1]);
    }
}

string process::build_command_line(const string& executable, const vector<string>& args) {
    const auto needs_quoting = [](const string& value) -> bool {
        if (value.empty()) {
            return true;
        }

        constexpr uint64_t lo = (1ULL << 0x09) | (1ULL << 0x20) | (1ULL << 0x22) | (1ULL << 0x25) | (1ULL << 0x26) |
                                (1ULL << 0x3C) | (1ULL << 0x3E);
        constexpr uint64_t hi = (1ULL << (0x5E - 64)) | (1ULL << (0x7C - 64));

        for (const byte_t u: value) {
            if (u < 128) {
                const uint64_t word = (u < 64) ? lo : hi;
                if ((word >> (u & 63)) & 1) {
                    return true;
                }
            }
        }
        return false;
    };

    string command_line = needs_quoting(executable) ? ('"' + executable + '"') : executable;
    for (const auto& arg: args) {
        command_line += ' ';
        command_line += needs_quoting(arg) ? ('"' + arg + '"') : arg;
    }
    return command_line;
}

string process::search_path(const string& executable) {
    if (executable.empty()) {
        return "";
    }

    if (executable.contains('/') || executable.contains('\\')) {
        return executable;
    }

    const auto paths = environment::path_list();

#ifdef NEFORCE_PLATFORM_WINDOWS
    const vector<const char*> extensions = {".exe", ".bat", ".cmd", ""};
    for (const auto& dir: paths) {
        for (const char* ext: extensions) {
            const string full_path = dir + "\\" + executable + ext;
            wstring wfull_path = character::to_wstring(full_path.view());
            const ::DWORD attrs = ::GetFileAttributesW(wfull_path.data());
            if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                return full_path;
            }
        }
    }
#else
    for (const auto& dir: paths) {
        const string full_path = dir + "/" + executable;
        if (::access(full_path.data(), X_OK) == 0) {
            return full_path;
        }
    }
#endif

    return "";
}

bool process::relaunch_current() {
#ifdef NEFORCE_PLATFORM_WINDOWS
    wchar_t executable[MAX_PATH];
    const ::DWORD length = ::GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return false;
    }
    wchar_t* mutable_command = ::GetCommandLineW();
    ::STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    ::PROCESS_INFORMATION child{};
    const ::BOOL created = ::CreateProcessW(executable, mutable_command, nullptr, nullptr, FALSE,
                                            CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &startup, &child);
    if (created == FALSE) {
        return false;
    }
    ::CloseHandle(child.hThread);
    ::CloseHandle(child.hProcess);
    return true;
#elif defined(NEFORCE_PLATFORM_LINUX)
    vector<string> arguments;
    file cmdline{path{"/proc/self/cmdline"}, false, file_access::read};
    if (cmdline.is_opened()) {
        const string bytes = cmdline.read();
        size_t start = 0;
        while (start < bytes.size()) {
            size_t end = start;
            while (end < bytes.size() && bytes[end] != '\0') {
                ++end;
            }
            if (end > start) {
                arguments.push_back(bytes.substr(start, end - start));
            }
            start = end + 1;
        }
    }
    if (arguments.empty()) {
        return false;
    }
    const ::pid_t child = ::fork();
    if (child < 0) {
        return false;
    }
    if (child == 0) {
        ::setsid();
        vector<char*> argv;
        argv.reserve(arguments.size() + 1);
        for (auto& argument: arguments) {
            argv.push_back(argument.data());
        }
        argv.push_back(nullptr);
        ::execv(arguments.front().data(), argv.data());
        ::_exit(127);
    }
    return true;
#elif defined(NEFORCE_PLATFORM_MACOS)
    vector<string> arguments = darwin_argv(current_id());
    if (arguments.empty()) {
        return false;
    }
    const ::pid_t child = ::fork();
    if (child < 0) {
        return false;
    }
    if (child == 0) {
        ::setsid();
        vector<char*> argv;
        argv.reserve(arguments.size() + 1);
        for (auto& argument: arguments) {
            argv.push_back(argument.data());
        }
        argv.push_back(nullptr);
        ::execv(arguments.front().data(), argv.data());
        ::_exit(127);
    }
    return true;
#elif defined(NEFORCE_PLATFORM_FREEBSD)
    vector<string> arguments = freebsd_argv(current_id());
    if (arguments.empty()) {
        return false;
    }
    const ::pid_t child = ::fork();
    if (child < 0) {
        return false;
    }
    if (child == 0) {
        ::setsid();
        vector<char*> argv;
        argv.reserve(arguments.size() + 1);
        for (auto& argument: arguments) {
            argv.push_back(argument.data());
        }
        argv.push_back(nullptr);
        ::execv(arguments.front().data(), argv.data());
        ::_exit(127);
    }
    return true;
#endif
}

process::io_info process::get_io_info(const native_id_type process_id) {
    io_info info;
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, process_id);
    if (handle == nullptr) {
        return info;
    }
    info = io_info_of_handle(handle);
    ::CloseHandle(handle);
#elif defined(NEFORCE_PLATFORM_LINUX)
    info = io_info_from_proc(static_cast<uint32_t>(process_id));
#elif defined(NEFORCE_PLATFORM_MACOS)
    static_cast<void>(process_id);
#else
    ::kinfo_proc process_info{};
    if (freebsd_kinfo(process_id, process_info)) {
        info = freebsd_io_info(process_info);
    }
#endif
    return info;
}

process::io_info process::current_io_info() { return get_io_info(current_id()); }

process::io_priority_info process::get_io_priority(const native_id_type process_id) {
    io_priority_info info;
#ifdef NEFORCE_PLATFORM_LINUX
    const long value = ::syscall(SYS_ioprio_get, 1, process_id);
    if (value < 0) {
        return info;
    }
    info.available = true;
    const int priority_class = static_cast<int>((value >> 13) & 0x7);
    info.data = static_cast<uint16_t>(value & 0x1FFF);
    switch (priority_class) {
        case 1:
            info.priority_class = io_priority_class::realtime;
            break;
        case 2:
            info.priority_class = io_priority_class::best_effort;
            break;
        case 3:
            info.priority_class = io_priority_class::idle;
            break;
        default:
            info.priority_class = io_priority_class::none;
            break;
    }
#else
    static_cast<void>(process_id);
#endif
    return info;
}

process::io_info process::get_io_info() const {
    if (!started_) {
        return {};
    }
    return get_io_info(process_id_);
}

string process::get_user(const native_id_type process_id) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, process_id);
    if (handle == nullptr) {
        return {};
    }
    string name = user_name_of_handle(handle);
    ::CloseHandle(handle);
    return name;
#elif defined(NEFORCE_PLATFORM_LINUX)
    uint32_t uid = 0;
    if (!owner_uid_of(static_cast<uint32_t>(process_id), uid)) {
        return {};
    }
    return user_name_of_uid(uid);
#elif defined(NEFORCE_PLATFORM_MACOS)
    ::proc_bsdinfo bsd{};
    if (!darwin_bsd_info(process_id, bsd)) {
        return {};
    }
    return user_name_of_uid(static_cast<uint32_t>(bsd.pbi_uid));
#else
    ::kinfo_proc process_info{};
    if (!freebsd_kinfo(process_id, process_info)) {
        return {};
    }
    return user_name_of_uid(static_cast<uint32_t>(process_info.ki_uid));
#endif
}

vector<process::thread_info> process::threads(const native_id_type process_id) {
    vector<thread_info> out;
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return out;
    }
    ::THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    if (::Thread32First(snapshot, &entry) == TRUE) {
        do {
            if (entry.th32OwnerProcessID != process_id) {
                continue;
            }
            thread_info item;
            item.tid = entry.th32ThreadID;
            const ::HANDLE handle = ::OpenThread(THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
            if (handle != nullptr) {
                ::FILETIME creation{};
                ::FILETIME exit_time{};
                ::FILETIME kernel_time{};
                ::FILETIME user_time{};
                if (::GetThreadTimes(handle, &creation, &exit_time, &kernel_time, &user_time) == TRUE) {
                    item.start_time = filetime_to_unix_ms(creation);
                    item.user_time = filetime_span_ms(user_time);
                    item.system_time = filetime_span_ms(kernel_time);
                }
                item.name = thread_name_of_handle(handle);
                ::CloseHandle(handle);
            }
            out.push_back(move(item));
        } while (::Thread32Next(snapshot, &entry) == TRUE);
    }
    ::CloseHandle(snapshot);
#elif defined(NEFORCE_PLATFORM_LINUX)
    const path task_directory = path("/proc") / to_string(static_cast<uint32_t>(process_id)).view() / "task";
    for (const auto& directory: task_directory.children()) {
        const auto name_view = directory.filename();
        if (name_view.empty()) {
            continue;
        }
        uint32_t tid = 0;
        try {
            tid = static_cast<uint32_t>(to_uint64(name_view));
        } catch (const exception&) {
            continue;
        }
        linux_proc_stat stat_data;
        if (!parse_proc_stat_text(read_text_file(path(directory.str() + "/stat")), stat_data)) {
            continue;
        }
        thread_info item;
        item.tid = tid;
        item.name = move(stat_data.name);
        item.status = state_from_char(stat_data.state);
        const uint64_t ticks = clock_ticks_per_second();
        item.user_time = time_cast<milliseconds>(stat_data.user_ticks) / ticks;
        item.system_time = time_cast<milliseconds>(stat_data.system_ticks) / ticks;
        item.start_time = start_time(stat_data.start_ticks);
        out.push_back(move(item));
    }
#elif defined(NEFORCE_PLATFORM_MACOS)
    vector<uint64_t> thread_ids(1024, 0);
    const int bytes = ::proc_pidinfo(static_cast<int>(process_id), PROC_PIDLISTTHREADS, 0, thread_ids.data(),
                                     static_cast<int>(thread_ids.size() * sizeof(uint64_t)));
    if (bytes <= 0) {
        return out;
    }
    const size_t count = static_cast<size_t>(bytes) / sizeof(uint64_t);
    for (size_t index = 0; index < count; ++index) {
        const uint64_t thread_id = thread_ids[index];
        if (thread_id == 0) {
            continue;
        }
        ::proc_threadinfo thread_data{};
        const int size = ::proc_pidinfo(static_cast<int>(process_id), PROC_PIDTHREADINFO, thread_id, &thread_data,
                                        sizeof(thread_data));
        if (size != static_cast<int>(sizeof(thread_data))) {
            continue;
        }
        thread_info item;
        item.tid = static_cast<uint32_t>(thread_id);
        item.name = thread_data.pth_name;
        item.status = state::running;
        item.user_time = thread_data.pth_user_time / 1'000'000ULL;
        item.system_time = thread_data.pth_system_time / 1'000'000ULL;
        out.push_back(move(item));
    }
#else
    const int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID | KERN_PROC_INC_THREAD, static_cast<int>(process_id)};
    ::size_t length = 0;
    if (::sysctl(mib, 4, nullptr, &length, nullptr, 0) != 0 || length == 0) {
        return out;
    }
    length += sizeof(::kinfo_proc) * 8;
    vector<::kinfo_proc> entries(length / sizeof(::kinfo_proc));
    if (::sysctl(mib, 4, entries.data(), &length, nullptr, 0) != 0) {
        return out;
    }
    entries.resize(static_cast<size_t>(length) / sizeof(::kinfo_proc));
    for (const auto& entry: entries) {
        if (entry.ki_pid != static_cast<int>(process_id)) {
            continue;
        }
        thread_info item;
        item.tid = static_cast<uint32_t>(entry.ki_tid);
        item.name = entry.ki_comm;
        item.status = freebsd_state_of(entry.ki_stat);
        item.user_time = freebsd_timeval_ms(entry.ki_rusage.ru_utime);
        item.system_time = freebsd_timeval_ms(entry.ki_rusage.ru_stime);
        item.start_time = freebsd_timeval_ms(entry.ki_start);
        out.push_back(move(item));
    }
#endif
    return out;
}

map<uint32_t, vector<process::native_id_type>> process::socket_owners() { return scan_socket_owners().owners; }

process::socket_owner_scan process::scan_socket_owners(const milliseconds timeout) {
    socket_owner_scan result;
#ifdef NEFORCE_PLATFORM_LINUX
    const milliseconds deadline = timeout.count() >= 0 ? steady_clock::now_milliseconds() + timeout : -1;

    try {
        for (const auto& directory: path("/proc").children()) {
            if (deadline.count() >= 0 && steady_clock::now_milliseconds() >= deadline) {
                result.complete = false;
                break;
            }

            const auto name_view = directory.filename();
            if (name_view.empty() || name_view[0] < '0' || name_view[0] > '9') {
                continue;
            }
            native_id_type process_id = 0;
            try {
                process_id = static_cast<native_id_type>(to_uint64(name_view));
            } catch (const exception&) {
                continue;
            }

            vector<path> descriptors;
            try {
                descriptors = path(directory.str() + "/fd").children();
            } catch (const exception&) {
                ++result.unreadable_processes;
                continue;
            }

            for (const auto& descriptor: descriptors) {
                if (deadline.count() >= 0 && steady_clock::now_milliseconds() >= deadline) {
                    result.complete = false;
                    break;
                }

                char target[512] = {};
                const ssize_t length = ::readlink(descriptor.str().data(), target, sizeof(target) - 1);
                if (length <= 0) {
                    continue;
                }
                const string_view text(target, static_cast<size_t>(length));
                if (!text.starts_with("socket:[")) {
                    continue;
                }
                const auto close = text.find(']');
                if (close == string_view::npos) {
                    continue;
                }
                uint32_t inode = 0;
                try {
                    inode = static_cast<uint32_t>(to_uint64(text.substr(8, close - 8)));
                } catch (const exception&) {
                    continue;
                }
                auto& pids = result.owners[inode];
                if (pids.empty() || pids.back() != process_id) {
                    pids.push_back(process_id);
                }
            }
            if (!result.complete) {
                break;
            }
        }
    } catch (const exception&) {
        result.complete = false;
    }
#else
    result.supported = false;
#endif
    return result;
}

optional<process::priority> process::get_priority(const native_id_type process_id) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, process_id);
    if (handle == nullptr) {
        return none;
    }
    const ::DWORD priority_class = ::GetPriorityClass(handle);
    ::CloseHandle(handle);
    if (priority_class == 0) {
        return none;
    }
    auto level = priority::normal;
    if (!priority_from_class(priority_class, level)) {
        return none;
    }
    return level;
#elif defined(NEFORCE_PLATFORM_LINUX)
    linux_proc_stat stat_data;
    if (!parse_proc_stat(static_cast<uint32_t>(process_id), stat_data)) {
        return none;
    }
    return priority_from_nice(stat_data.nice);
#else
    errno = 0;
    const int value = ::getpriority(PRIO_PROCESS, process_id);
    if (value == -1 && errno != 0) {
        return none;
    }
    return priority_from_nice(value);
#endif
}

bool process::set_priority(const native_id_type process_id, const priority level) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::DWORD priority_class = class_for_priority(level);
    if (priority_class == 0) {
        return false;
    }
    const ::HANDLE handle = ::OpenProcess(PROCESS_SET_INFORMATION, FALSE, process_id);
    if (handle == nullptr) {
        return false;
    }
    const bool changed = ::SetPriorityClass(handle, priority_class) != 0;
    ::CloseHandle(handle);
    return changed;
#else
    return ::setpriority(PRIO_PROCESS, process_id, nice_for_priority(level)) == 0;
#endif
}

bool process::set_nice(const native_id_type process_id, const int32_t nice) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const int32_t value = nice < -20 ? -20 : (nice > 19 ? 19 : nice);
    auto level = priority::normal;
    if (value >= 15) {
        level = priority::idle;
    } else if (value >= 1) {
        level = priority::below_normal;
    } else if (value == 0) {
        level = priority::normal;
    } else if (value >= -5) {
        level = priority::normal_above;
    } else if (value >= -14) {
        level = priority::high;
    } else {
        level = priority::realtime;
    }
    return set_priority(process_id, level);
#else
    const int32_t value = nice < -20 ? -20 : (nice > 19 ? 19 : nice);
    return ::setpriority(PRIO_PROCESS, process_id, static_cast<int>(value)) == 0;
#endif
}

optional<uint64_t> process::get_affinity(const native_id_type process_id) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, process_id);
    if (handle == nullptr) {
        return none;
    }
    ::DWORD_PTR process_mask = 0;
    ::DWORD_PTR system_mask = 0;
    const bool ok = ::GetProcessAffinityMask(handle, &process_mask, &system_mask) != 0;
    ::CloseHandle(handle);
    if (!ok) {
        return none;
    }
    return static_cast<uint64_t>(process_mask);
#elif defined(NEFORCE_PLATFORM_LINUX)
    ::cpu_set_t set;
    CPU_ZERO(&set);
    if (::sched_getaffinity(static_cast<::pid_t>(process_id), sizeof(set), &set) != 0) {
        return none;
    }
    uint64_t mask = 0;
    for (int index = 0; index < 64 && index < CPU_SETSIZE; ++index) {
        if (CPU_ISSET(index, &set)) {
            mask |= (static_cast<uint64_t>(1) << index);
        }
    }
    return mask;
#elif defined(NEFORCE_PLATFORM_MACOS)
    static_cast<void>(process_id);
    return none;
#else
    ::cpuset_t set;
    CPU_ZERO(&set);
    if (::cpuset_getaffinity(CPU_LEVEL_WHICH, CPU_WHICH_PID, static_cast<::id_t>(process_id), sizeof(set), &set) != 0) {
        return none;
    }
    uint64_t mask = 0;
    for (int index = 0; index < 64 && index < CPU_SETSIZE; ++index) {
        if (CPU_ISSET(index, &set)) {
            mask |= (static_cast<uint64_t>(1) << index);
        }
    }
    return mask;
#endif
}

bool process::set_affinity(const native_id_type process_id, const uint64_t mask) noexcept {
    if (mask == 0) {
        return false;
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::HANDLE handle = ::OpenProcess(PROCESS_SET_INFORMATION, FALSE, process_id);
    if (handle == nullptr) {
        return false;
    }
    const bool changed = ::SetProcessAffinityMask(handle, static_cast<::DWORD_PTR>(mask)) != 0;
    ::CloseHandle(handle);
    return changed;
#elif defined(NEFORCE_PLATFORM_LINUX)
    ::cpu_set_t set;
    CPU_ZERO(&set);
    for (int index = 0; index < 64 && index < CPU_SETSIZE; ++index) {
        if ((mask & (static_cast<uint64_t>(1) << index)) != 0) {
            CPU_SET(index, &set);
        }
    }
    return ::sched_setaffinity(static_cast<::pid_t>(process_id), sizeof(set), &set) == 0;
#elif defined(NEFORCE_PLATFORM_MACOS)
    static_cast<void>(process_id);
    return false;
#else
    ::cpuset_t set;
    CPU_ZERO(&set);
    for (int index = 0; index < 64 && index < CPU_SETSIZE; ++index) {
        if ((mask & (static_cast<uint64_t>(1) << index)) != 0) {
            CPU_SET(index, &set);
        }
    }
    return ::cpuset_setaffinity(CPU_LEVEL_WHICH, CPU_WHICH_PID, static_cast<::id_t>(process_id), sizeof(set), &set) ==
           0;
#endif
}

NEFORCE_END_NAMESPACE__
