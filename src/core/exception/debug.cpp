#include <NeForce/core/exception/debug.hpp>
#include <NeForce/core/exception/terminate.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/system/stacktrace.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <debugapi.h>
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <NeForce/core/file/file.hpp>
#endif
NEFORCE_BEGIN_NAMESPACE__

bool is_debugger_present() noexcept {
    try {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return ::IsDebuggerPresent() != 0;
#else
        file status_file(path{"/proc/self/status"}, false, file_access::read);
        if (!status_file.is_opened()) {
            return false;
        }

        string line;
        size_t pos = 0;
        const string read = status_file.read();
        while (getline(read, pos, line)) {
            if (line.starts_with("TracerPid:")) {
                const size_t f = line.find_first_of("0123456789");
                if (f != string::npos) {
                    return to_int32(line.view(f)) != 0;
                }
            }
        }
        return false;
#endif
    } catch (...) {
        return false;
    }
}

void debug_breakpoint(const bool condition, const char* message) noexcept {
    if (likely(condition)) {
    } else {
        try {
            eprintln("assertion failed: ", message);
            eprintln("stacktrace: \n", stacktrace::current());
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        breakpoint_if_debugging();
    }
}

void assert_stacktrace(const bool condition, const char* message) noexcept {
    if (likely(condition)) {
    } else {
        try {
            eprintln("assertion failed: ", message);
            eprintln("stacktrace: \n", stacktrace::current());
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        assert(false && message);
        _NEFORCE abort();
    }
}

void debug_stacktrace() noexcept {
    try {
        eprintln(stacktrace::current());
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
}

NEFORCE_END_NAMESPACE__
