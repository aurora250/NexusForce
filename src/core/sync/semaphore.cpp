#include <NeForce/core/sync/semaphore.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/algorithm/compare.hpp>
#    include <windef.h>
#    include <WinBase.h>
#    include <handleapi.h>
#    include <libloaderapi.h>
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <NeForce/core/algorithm/compare.hpp>
#    include <cerrno>
#    include <ctime>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
#ifdef NEFORCE_PLATFORM_WINDOWS
    struct semaphore_basic_information {
        ::LONG current_count;
        ::LONG maximum_count;
    };

    using nt_query_semaphore_fn = ::LONG(WINAPI*)(::HANDLE, unsigned long, void*, unsigned long, unsigned long*);

    nt_query_semaphore_fn resolve_nt_query_semaphore() noexcept {
        const ::HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
        if (ntdll == nullptr) {
            return nullptr;
        }
        return reinterpret_cast<nt_query_semaphore_fn>(::GetProcAddress(ntdll, "NtQuerySemaphore"));
    }
#else
    ::timespec relative_to_timespec(const nanoseconds relative) noexcept {
        ::timespec now{};
        ::clock_gettime(CLOCK_REALTIME, &now);

        int64_t total_ns = relative.count();
        total_ns = max(total_ns, static_cast<int64_t>(0));

        constexpr long kNsPerSec = 1'000'000'000L;
        now.tv_sec += static_cast<::time_t>(total_ns / kNsPerSec);
        now.tv_nsec += static_cast<long>(total_ns % kNsPerSec);

        if (now.tv_nsec >= kNsPerSec) {
            now.tv_sec += 1;
            now.tv_nsec -= kNsPerSec;
        }
        return now;
    }
#endif
} // namespace


bool semaphore::try_acquire_for_impl(const milliseconds ms, nanoseconds ns) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    (void) ns;
    const auto ms_count = max(ms.count(), 0LL);
    const ::DWORD result = ::WaitForSingleObjectEx(handle_, static_cast<::DWORD>(ms_count), FALSE);
    return result == WAIT_OBJECT_0;
#else
    (void) ms;
    const ::timespec deadline = relative_to_timespec(ns);

#    ifdef NEFORCE_PLATFORM_MACOS
    ::pthread_mutex_lock(&mutex_);
    while (count_ <= 0) {
        if (::pthread_cond_timedwait(&condition_, &mutex_, &deadline) == ETIMEDOUT) {
            ::pthread_mutex_unlock(&mutex_);
            return false;
        }
    }
    --count_;
    ::pthread_mutex_unlock(&mutex_);
    return true;
#    else
    int ret = 0;
    do {
        ret = ::sem_timedwait(&sem_, &deadline);
    } while (ret == -1 && errno == EINTR);
    return ret == 0;
#    endif
#endif
}

semaphore::semaphore(const long initial, const long maximum) {
    NEFORCE_CONSTEXPR_ASSERT(initial >= 0);
    NEFORCE_CONSTEXPR_ASSERT(maximum >= initial);

#ifdef NEFORCE_PLATFORM_WINDOWS
    handle_ = ::CreateSemaphoreW(nullptr, initial, maximum, nullptr);
    if (handle_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(system_exception("CreateSemaphoreW failed"));
    }
#else
    (void) maximum;
#    ifdef NEFORCE_PLATFORM_MACOS
    count_ = initial;
    if (::pthread_mutex_init(&mutex_, nullptr) != 0) {
        NEFORCE_THROW_EXCEPTION(system_exception("pthread_mutex_init failed"));
    }
    if (::pthread_cond_init(&condition_, nullptr) != 0) {
        ::pthread_mutex_destroy(&mutex_);
        NEFORCE_THROW_EXCEPTION(system_exception("pthread_cond_init failed"));
    }
#    else
    const int ret = ::sem_init(&sem_, 0, static_cast<uint32_t>(initial));
    if (ret != 0) {
        NEFORCE_THROW_EXCEPTION(system_exception("sem_init failed"));
    }
#    endif
#endif
}

semaphore::~semaphore() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (handle_ != nullptr) {
        ::CloseHandle(handle_);
        handle_ = nullptr;
    }
#else
#    ifdef NEFORCE_PLATFORM_MACOS
    ::pthread_cond_destroy(&condition_);
    ::pthread_mutex_destroy(&mutex_);
#    else
    ::sem_destroy(&sem_);
#    endif
#endif
}

void semaphore::acquire() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    ::WaitForSingleObjectEx(handle_, numeric_traits<::DWORD>::max(), FALSE);
#elif defined(NEFORCE_PLATFORM_MACOS)
    ::pthread_mutex_lock(&mutex_);
    while (count_ <= 0) {
        ::pthread_cond_wait(&condition_, &mutex_);
    }
    --count_;
    ::pthread_mutex_unlock(&mutex_);
#else
    int ret = 0;
    do {
        ret = ::sem_wait(&sem_);
    } while (ret == -1 && errno == EINTR);
#endif
}

bool semaphore::try_acquire() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::DWORD result = ::WaitForSingleObjectEx(handle_, 0, FALSE);
    return result == WAIT_OBJECT_0;
#elif defined(NEFORCE_PLATFORM_MACOS)
    ::pthread_mutex_lock(&mutex_);
    const bool acquired = count_ > 0;
    if (acquired) {
        --count_;
    }
    ::pthread_mutex_unlock(&mutex_);
    return acquired;
#else
    int ret = 0;
    do {
        ret = ::sem_trywait(&sem_);
    } while (ret == -1 && errno == EINTR);
    return ret == 0;
#endif
}

void semaphore::release(const long update) {
    if (update <= 0) {
        NEFORCE_THROW_EXCEPTION(system_exception("update failed"));
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    ::ReleaseSemaphore(handle_, update, nullptr);
#elif defined(NEFORCE_PLATFORM_MACOS)
    ::pthread_mutex_lock(&mutex_);
    count_ += update;
    ::pthread_cond_broadcast(&condition_);
    ::pthread_mutex_unlock(&mutex_);
#else
    for (long i = 0; i < update; ++i) {
        ::sem_post(&sem_);
    }
#endif
}

int semaphore::value() const noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    static const nt_query_semaphore_fn query = resolve_nt_query_semaphore();

    if (query != nullptr) {
        semaphore_basic_information info{};
        unsigned long returned = 0;
        const ::LONG status =
                query(const_cast<::HANDLE>(handle_), 0, &info, static_cast<unsigned long>(sizeof(info)), &returned);
        if (status >= 0) {
            return static_cast<int>(info.current_count);
        }
        return -1;
    }

    const ::DWORD result = ::WaitForSingleObjectEx(const_cast<::HANDLE>(handle_), 0, FALSE);
    if (result == WAIT_OBJECT_0) {
        ::ReleaseSemaphore(const_cast<::HANDLE>(handle_), 1, nullptr);
        return 1;
    }
    return 0;
#else
#    ifdef NEFORCE_PLATFORM_MACOS
    ::pthread_mutex_lock(&mutex_);
    const int result = static_cast<int>(count_);
    ::pthread_mutex_unlock(&mutex_);
    return result;
#    else
    int val = 0;
    ::sem_getvalue(const_cast<::sem_t*>(&sem_), &val);
    return val;
#    endif
#endif
}

NEFORCE_END_NAMESPACE__
