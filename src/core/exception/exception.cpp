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

exception::exception(const char* info) {
    string_copy(info_, info, info_size - 1);
    // NOLINTNEXTLINE(clang-analyzer-core.NullDereference)
    info_[info_size - 1] = '\0';
}

void exception::copy_trace_from(const exception& other) noexcept {
    delete trace_;
    trace_ = nullptr;
    if (other.trace_ != nullptr) {
        try {
            trace_ = new stacktrace(*other.trace_);
        } catch (...) {
            trace_ = nullptr;
        }
    }
}

exception::exception(const exception& other) noexcept {
    memory_copy(info_, other.info_, info_size);
    if (other.trace_ != nullptr) {
        try {
            trace_ = new stacktrace(*other.trace_);
        } catch (...) {
            trace_ = nullptr;
        }
    }
}

exception& exception::operator=(const exception& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }
    memory_copy(info_, other.info_, info_size);
    copy_trace_from(other);
    return *this;
}

exception::exception(exception&& other) noexcept :
trace_(other.trace_) {
    memory_copy(info_, other.info_, info_size);
    other.info_[0] = '\0';
    other.trace_ = nullptr;
}

exception& exception::operator=(exception&& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }
    memory_copy(info_, other.info_, info_size);
    delete trace_;
    trace_ = other.trace_;
    other.info_[0] = '\0';
    other.trace_ = nullptr;
    return *this;
}

exception::~exception() { delete trace_; }

void exception::set_trace(const stacktrace& trace) {
    auto* next = new stacktrace(trace);
    delete trace_;
    trace_ = next;
}

void exception::clear_trace() noexcept {
    delete trace_;
    trace_ = nullptr;
}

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
