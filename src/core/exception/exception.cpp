#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/exception/terminate.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/system/stacktrace.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    ifdef NEFORCE_COMPILER_MSVC
#        include <eh.h>
#    endif
#    ifdef NEFORCE_COMPILER_MINGW
NEFORCE_C_API int __cxa_uncaught_exception() __attribute__((weak));
#    endif
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <exception>
#endif
NEFORCE_BEGIN_NAMESPACE__

int uncaught_exceptions() noexcept {
#ifdef NEFORCE_PLATFORM_POSIX
#    ifdef NEFORCE_STANDARD_17
    return std::uncaught_exceptions();
#    else
    return static_cast<int>(std::uncaught_exception());
#    endif
#else
#    ifdef NEFORCE_COMPILER_MSVC
    return ::__uncaught_exceptions();
#    else
    return ::__cxa_uncaught_exception();
#    endif
#endif
}

void report_with_stack(const exception& err) noexcept {
    try {
        eprintln("\nException : (", err.type(), ") ", err.what());
        eprintln(stacktrace::current(1));
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
}

void throw_with_stack(const exception& err) {
    try {
        eprintln("\nException : (", err.type(), ") ", err.what());
        eprintln(stacktrace::current(1));
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
    throw err;
}

NEFORCE_END_NAMESPACE__
