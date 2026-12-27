#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/sync/futex.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/config/windef.hpp>
#    include <handleapi.h>
#    include <profileapi.h>
#    include <synchapi.h>
#    include <sysinfoapi.h>
#    ifdef NEFORCE_COMPILER_MINGW
#        include <windef.h>
#        include <winbase.h>
#    endif
#    ifdef max
#        undef max
#    endif
#    ifdef min
#        undef min
#    endif
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <ctime>
#endif
NEFORCE_BEGIN_NAMESPACE__

NEFORCE_BEGIN_INNER__

void sleep_for_aux(const ssize_t s, const ssize_t ns) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    (void) s;

    ::LARGE_INTEGER li{};
    li.QuadPart = -(ns / 100);

    const ::HANDLE timer = ::CreateWaitableTimerW(nullptr, 1, nullptr);
    if (timer != nullptr) {
        ::SetWaitableTimer(timer, &li, 0, nullptr, nullptr, 0);
        ::WaitForSingleObject(timer, numeric_traits<::DWORD>::max());
        ::CloseHandle(timer);
    }
#elif defined(NEFORCE_PLATFORM_POSIX)
    ::timespec ts{s, ns};
    while (::nanosleep(&ts, &ts) == -1) {
    }
#endif
}

NEFORCE_END_INNER__

system_clock::time_point system_clock::now() noexcept {
    try {
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::FILETIME ft;
        ::GetSystemTimePreciseAsFileTime(&ft);
        const uint64_t file_time = static_cast<uint64_t>(ft.dwHighDateTime) << 32 | ft.dwLowDateTime;
        constexpr uint64_t unix_epoch_offset = 116444736000000000ULL;

        const uint64_t ticks_since_unix_epoch = file_time - unix_epoch_offset;
        const uint64_t nanos = ticks_since_unix_epoch * 100;
        const rep total_nanos = static_cast<rep>(nanos);
#elif defined(NEFORCE_PLATFORM_POSIX)
        ::timespec ts{};
        ::clock_gettime(CLOCK_REALTIME, &ts);

        using clock_rep = system_clock::rep;
        const clock_rep total_nanos =
                static_cast<clock_rep>(ts.tv_sec) * 1'000'000'000LL + static_cast<clock_rep>(ts.tv_nsec);
#endif
        return time_point(duration(total_nanos));
    } catch (...) {
        return {};
    }
}

seconds system_clock::now_seconds() noexcept { return time_cast<seconds>(system_clock::now().since_epoch()); }

milliseconds system_clock::now_milliseconds() noexcept {
    return time_cast<milliseconds>(system_clock::now().since_epoch());
}

nanoseconds system_clock::now_nanoseconds() noexcept { return system_clock::now().since_epoch(); }

steady_clock::time_point steady_clock::now() noexcept {
    try {
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::LARGE_INTEGER count;
        ::QueryPerformanceCounter(&count);

        static const ::LARGE_INTEGER freq = []() {
            ::LARGE_INTEGER f;
            ::QueryPerformanceFrequency(&f);
            return f;
        }();

        const rep ticks = static_cast<rep>(count.QuadPart);
        const rep nanos_per_tick = 1'000'000'000LL / static_cast<rep>(freq.QuadPart);
        const rep remainder = 1'000'000'000LL % static_cast<rep>(freq.QuadPart);
        const rep total_nanos = (ticks * nanos_per_tick) + ((ticks / static_cast<rep>(freq.QuadPart)) * remainder);
#elif defined(NEFORCE_PLATFORM_POSIX)
        ::timespec ts{};
        ::clock_gettime(CLOCK_MONOTONIC, &ts);

        const rep total_nanos = static_cast<rep>(ts.tv_sec) * 1'000'000'000LL + static_cast<rep>(ts.tv_nsec);
#endif
        return time_point(duration(total_nanos));
    } catch (...) {
        return {};
    }
}

seconds steady_clock::now_seconds() noexcept { return time_cast<seconds>(steady_clock::now().since_epoch()); }

milliseconds steady_clock::now_milliseconds() noexcept {
    return time_cast<milliseconds>(steady_clock::now().since_epoch());
}

nanoseconds steady_clock::now_nanoseconds() noexcept { return steady_clock::now().since_epoch(); }

milliseconds relative_time(const int64_t sec, const int64_t nsec, const bool is_monotonic) noexcept {
    const nanoseconds abs_ns = seconds(sec) + nanoseconds(nsec);
    nanoseconds diff_ns;

    if (is_monotonic) {
        const auto now_ns = steady_clock::now().since_epoch();
        diff_ns = abs_ns - now_ns;
    } else {
        const auto abs_time = system_clock::time_point(abs_ns);
        diff_ns = abs_time - system_clock::now();
    }

    if (diff_ns <= 0_ns) {
        return milliseconds(0);
    }

    const milliseconds diff = diff_ns.to_milli();
    if (diff.count() == 0) {
        return milliseconds(1);
    }

    constexpr int64_t max_timeout = numeric_traits<platform_wait_t>::max() - 1;
    if (diff.count() > max_timeout) {
        return milliseconds(max_timeout);
    }
    return diff;
}

NEFORCE_END_NAMESPACE__
