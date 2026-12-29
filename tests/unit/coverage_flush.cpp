#if defined(__linux__)

#    include <cstdio>
#    include <dlfcn.h>
#    include <sys/syscall.h>
#    include <unistd.h>

extern "C" void __gcov_dump(void) __attribute__((weak));

namespace {
    const pid_t root_process_id = ::getpid();
    thread_local bool flushing = false;

    void flush_coverage() noexcept {
        if (__gcov_dump != nullptr) {
            __gcov_dump();
        }
    }

    void flush_child_once() noexcept {
        if (::getpid() != root_process_id && !flushing) {
            flushing = true;
            flush_coverage();
            flushing = false;
        }
    }
} // namespace


extern "C" int fflush(FILE* stream) {
    static int (*real_fflush)(FILE*) = nullptr;
    if (real_fflush == nullptr) {
        real_fflush = reinterpret_cast<int (*)(FILE*)>(::dlsym(RTLD_NEXT, "fflush"));
    }
    if (stream == nullptr) {
        flush_child_once();
    }
    return real_fflush != nullptr ? real_fflush(stream) : 0;
}

extern "C" [[noreturn]] void _exit(int status) {
    flush_child_once();
    ::syscall(SYS_exit_group, status);
    __builtin_unreachable();
}

extern "C" [[noreturn]] void __assert_fail(const char* assertion, const char* file, unsigned int line,
                                           const char* function) {
    flush_child_once();
    using assert_fail_type = void (*)(const char*, const char*, unsigned int, const char*);
    static assert_fail_type real_assert_fail = nullptr;
    if (real_assert_fail == nullptr) {
        real_assert_fail = reinterpret_cast<assert_fail_type>(::dlsym(RTLD_NEXT, "__assert_fail"));
    }
    if (real_assert_fail != nullptr) {
        real_assert_fail(assertion, file, line, function);
    }
    ::syscall(SYS_exit_group, 134);
    __builtin_unreachable();
}

#endif
