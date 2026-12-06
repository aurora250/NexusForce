#include <NeForce/core/sync/shared_mutex.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/system/environment.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/string/utf.hpp>
#    include <processenv.h>
#    include <shlobj.h>
#    include <urlmon.h>
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <cstdlib>
#    include <unistd.h>
#endif
#ifdef NEFORCE_PLATFORM_FREEBSD
NEFORCE_C_API { extern char** environ; }
#endif
#ifdef NEFORCE_PLATFORM_MACOS
#    include <crt_externs.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    shared_mutex& get_mutex() {
        static shared_mutex mutex;
        return mutex;
    }

    string get_unsafe(const string& name) {
#ifdef NEFORCE_COMPILER_MSVC
        char* value = nullptr;
        size_t size = 0;

        if (::_dupenv_s(&value, &size, name.data()) == 0 && value != nullptr) {
            string result(value);
            // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,hicpp-no-malloc,cppcoreguidelines-owning-memory)
            ::free(value);
            return result;
        }
        return "";
#else
        // NOLINTNEXTLINE(concurrency-mt-unsafe)
        const char* value = ::getenv(name.data());
        return value != nullptr ? string(value) : "";
#endif
    }

    bool set_unsafe(const string& name, const string& value, const bool overwrite = true) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return ::_putenv_s(name.data(), value.data()) == 0;
#else
        // NOLINTNEXTLINE(concurrency-mt-unsafe)
        return ::setenv(name.data(), value.data(), overwrite ? 1 : 0) == 0;
#endif
    }
} // namespace


string environment::get(const string& name) {
    shared_lock<shared_mutex> lock(get_mutex());
    return get_unsafe(name);
}

bool environment::set(const string& name, const string& value, const bool overwrite) {
    lock<shared_mutex> lock(get_mutex());
    return set_unsafe(name, value, overwrite);
}

bool environment::unset(const string& name) {
    lock<shared_mutex> lock(get_mutex());
#ifdef NEFORCE_PLATFORM_WINDOWS
    return set_unsafe(name, "");
#else
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    return ::unsetenv(name.data()) == 0;
#endif
}

bool environment::exists(const string& name) {
    shared_lock<shared_mutex> lock(get_mutex());
    return !get_unsafe(name).empty();
}

flat_unordered_map<string, string> environment::all_envs() {
    shared_lock<shared_mutex> lock(get_mutex());

    flat_unordered_map<string, string> env_map;

#ifdef NEFORCE_PLATFORM_WINDOWS
    wchar_t* env_block = ::GetEnvironmentStringsW();
    if (env_block == nullptr) {
        return env_map;
    }

    const wchar_t* current = env_block;
    while (*current != L'\0') {
        wstring env_str(current);
        const size_t eq_pos = env_str.find(L'=');
        if (eq_pos != string::npos) {
            const wstring name = env_str.head(eq_pos);
            const wstring value = env_str.tail(eq_pos + 1);
            env_map[wcharacter::to_string(name.view())] = move(wcharacter::to_string(value.view()));
        }
        current += env_str.length() + 1;
    }
    ::FreeEnvironmentStringsW(env_block);
#else
#    ifdef NEFORCE_PLATFORM_MACOS
    for (char** env = *::_NSGetEnviron(); *env != nullptr; env++) {
#    else
    for (char** env = ::environ; *env != nullptr; env++) {
#    endif
        const string_view env_str(*env);
        const size_t eq_pos = env_str.find('=');
        if (eq_pos != string::npos) {
            const string name = env_str.head(eq_pos);
            const string value = (eq_pos + 1 < env_str.length()) ? env_str.tail(eq_pos + 1) : "";
            env_map[name] = move(value);
        }
    }
#endif

    return env_map;
}

vector<string> environment::path_list() {
    shared_lock<shared_mutex> lock(get_mutex());
    const string path_str = get_unsafe("PATH");
    vector<string> paths;

    if (path_str.empty()) {
        return paths;
    }

    size_t start = 0;
    size_t end = 0;

    while ((end = path_str.find(delimiter, start)) != string::npos) {
        if (end > start) {
            paths.push_back(path_str.substr(start, end - start));
        }
        start = end + 1;
    }

    if (start < path_str.length()) {
        paths.push_back(path_str.tail(start));
    }

    return paths;
}

bool environment::add_to_path(const string& path, const int position) {
    lock<shared_mutex> lock(get_mutex());

    if (path.empty()) {
        return false;
    }

    const string original_path = get_unsafe("PATH");

    if (original_path.empty()) {
        return set_unsafe("PATH", path);
    }

    string new_path;
    if (position == 0) {
        new_path = path + delimiter + original_path;
    } else {
        new_path = original_path + delimiter + path;
    }
    const bool success = set_unsafe("PATH", new_path);
    if (!success) {
        set_unsafe("PATH", original_path);
    }
    return success;
}

string environment::current_directory() {
    shared_lock<shared_mutex> lock(get_mutex());
#ifdef NEFORCE_PLATFORM_WINDOWS
    wchar_t buffer[MAX_PATH];
    const ::DWORD length = ::GetCurrentDirectoryW(MAX_PATH, buffer);
    if (length == 0) {
        NEFORCE_THROW_EXCEPTION(system_exception("Failed to get current directory"));
    }
    return wcharacter::to_string(buffer);
#else
    // NOLINTNEXTLINE(clang-analyzer-unix.StdCLibraryFunctions)
    char* buffer = ::getcwd(nullptr, 0);
    if (buffer == nullptr) {
        NEFORCE_THROW_EXCEPTION(system_exception("Failed to get current directory"));
    }
    string result(buffer);
    ::free(buffer);
    return result;
#endif
}

string environment::current_user() {
    shared_lock<shared_mutex> lock(get_mutex());
#ifdef NEFORCE_PLATFORM_WINDOWS
    wchar_t username[256];
    ::DWORD size = sizeof(username);
    if (::GetUserNameW(username, &size) == TRUE) {
        return wcharacter::to_string(username);
    }
    return "";
#else
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    const char* username = ::getenv("USER");
    if (username == nullptr) {
        // NOLINTNEXTLINE(concurrency-mt-unsafe)
        username = ::getenv("USERNAME");
    }
    return username != nullptr ? string(username) : "";
#endif
}

string environment::temp_directory() {
    shared_lock<shared_mutex> lock(get_mutex());
#ifdef NEFORCE_PLATFORM_WINDOWS
    wchar_t buffer[MAX_PATH];
    const ::DWORD length = ::GetTempPathW(MAX_PATH, buffer);
    if (length == 0) {
        return "C:\\Temp";
    }
    return wcharacter::to_string(buffer);
#else
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    const char* tmpdir = ::getenv("TMPDIR");
    if (tmpdir != nullptr) {
        return tmpdir;
    }

    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    tmpdir = ::getenv("TEMP");
    if (tmpdir != nullptr) {
        return tmpdir;
    }

    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    tmpdir = ::getenv("TMP");

    if (tmpdir != nullptr) {
        return tmpdir;
    }
    return "/tmp";
#endif
}

string environment::home_directory() {
    shared_lock<shared_mutex> lock(get_mutex());
#ifdef NEFORCE_COMPILER_MSVC
    char* value = nullptr;
    size_t size = 0;
    string result;

    if (::_dupenv_s(&value, &size, "USERPROFILE") == 0 && value != nullptr) {
        result = string(value);
        // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,hicpp-no-malloc,cppcoreguidelines-owning-memory)
        ::free(value);
        return result;
    }

    char* homedrive = nullptr;
    char* homepath = nullptr;
    size_t homedrive_size = 0, homepath_size = 0;

    const bool has_drive = (::_dupenv_s(&homedrive, &homedrive_size, "HOMEDRIVE") == 0 && homedrive != nullptr);
    const bool has_path = (::_dupenv_s(&homepath, &homepath_size, "HOMEPATH") == 0 && homepath != nullptr);

    if (has_drive && has_path) {
        result = string(homedrive) + string(homepath);
    }

    if (homedrive != nullptr) {
        // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,hicpp-no-malloc,cppcoreguidelines-owning-memory)
        ::free(homedrive);
    }
    if (homepath != nullptr) {
        // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,hicpp-no-malloc,cppcoreguidelines-owning-memory)
        ::free(homepath);
    }

    return result;
#else
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    const char* home = ::getenv("HOME");
    return home != nullptr ? string(home) : "";
#endif
}

string environment::app_data_directory() {
    shared_lock<shared_mutex> lock(get_mutex());
#ifdef NEFORCE_PLATFORM_WINDOWS
    wchar_t buffer[MAX_PATH];
    if (::SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buffer) == S_OK) {
        return wcharacter::to_string(buffer);
    }
    string appdata = get_unsafe("LOCALAPPDATA");
    if (!appdata.empty()) {
        return move(appdata);
    }
    return home_directory() + "\\AppData\\Local";
#else
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    const char* xdg = ::getenv("XDG_DATA_HOME");
    if (xdg != nullptr && xdg[0] != '\0') {
        return xdg;
    }
    const string home = get_unsafe("HOME");
    if (!home.empty()) {
        return home + "/.local/share";
    }
    return "";
#endif
}

string environment::config_directory() {
    shared_lock<shared_mutex> lock(get_mutex());
#ifdef NEFORCE_PLATFORM_WINDOWS
    wchar_t buffer[MAX_PATH];
    if (::SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, buffer) == S_OK) {
        return wcharacter::to_string(buffer);
    }
    string appdata = get_unsafe("APPDATA");
    if (!appdata.empty()) {
        return move(appdata);
    }
    return home_directory() + "\\AppData\\Roaming";
#else
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    const char* xdg = ::getenv("XDG_CONFIG_HOME");
    if (xdg != nullptr && xdg[0] != '\0') {
        return xdg;
    }
    const string home = get_unsafe("HOME");
    if (!home.empty()) {
        return home + "/.config";
    }
    return "";
#endif
}

NEFORCE_END_NAMESPACE__
