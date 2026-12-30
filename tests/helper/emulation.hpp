#ifndef NEFORCE_TESTS_HELPER_EMULATION_HPP__
#define NEFORCE_TESTS_HELPER_EMULATION_HPP__
#include <NeForce/core/file/file.hpp>
#include <cstdlib>

namespace neforce::emulation {
    inline bool running_under_emulation() noexcept {
        if (const char* const forced = ::getenv("NEFORCE_TEST_EMULATED");
            forced != nullptr && forced[0] == '1' && forced[1] == '\0') {
            return true;
        }
#if defined(NEFORCE_PLATFORM_LINUX) && \
        (defined(NEFORCE_ARCH_AARCH64) || defined(NEFORCE_ARCH_RISCV64) || defined(NEFORCE_ARCH_LOONGARCH64))
        file cpuinfo(path("/proc/cpuinfo"), false, file_access::read, file_shared::share_read_write);
        if (!cpuinfo.is_opened()) {
            return false;
        }
        const string contents = cpuinfo.read();
#    if defined(NEFORCE_ARCH_AARCH64)
        return !contents.contains("CPU architecture");
#    elif defined(NEFORCE_ARCH_RISCV64)
        return !contents.contains("hart");
#    elif defined(NEFORCE_ARCH_LOONGARCH64)
        return !contents.contains("CPU Family");
#    endif
#else
        return false;
#endif
    }
} // namespace neforce::emulation
#endif
