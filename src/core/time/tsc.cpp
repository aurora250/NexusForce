#include <NeForce/core/time/tsc.hpp>
#ifdef NEFORCE_ARCH_X86
#    include "hardware_counter_engine.hpp"
#    include "tsc_detail.hpp"
#    ifdef NEFORCE_COMPILER_MSVC
#        include <intrin.h>
#    else
#        include <cpuid.h>
#    endif
#endif
NEFORCE_BEGIN_NAMESPACE__
#ifdef NEFORCE_ARCH_X86

namespace {
    inner::counter_engine& tsc_engine() noexcept {
        static inner::counter_engine engine;
        return engine;
    }

    bool detect_invariant_tsc() noexcept {
        inner::tsc_detail::cpuid_info info{};
#    ifdef NEFORCE_COMPILER_MSVC
        int registers[4] = {0, 0, 0, 0};
        ::__cpuid(registers, 1);
        info.leaf1_edx = static_cast<uint32_t>(registers[3]);
        ::__cpuid(registers, static_cast<int>(0x80000000U));
        info.max_extended_leaf = static_cast<uint32_t>(registers[0]);
        registers[0] = 0;
        registers[1] = 0;
        registers[2] = 0;
        registers[3] = 0;
        ::__cpuid(registers, static_cast<int>(0x80000007U));
        info.leaf7_edx = static_cast<uint32_t>(registers[3]);
#    else
        uint32_t eax = 0;
        uint32_t ebx = 0;
        uint32_t ecx = 0;
        uint32_t edx = 0;
        ::__get_cpuid(1, &eax, &ebx, &ecx, &edx);
        info.leaf1_edx = edx;
        info.max_extended_leaf = ::__get_cpuid_max(0x80000000U, nullptr);
        eax = 0;
        ebx = 0;
        ecx = 0;
        edx = 0;
        ::__get_cpuid(0x80000007U, &eax, &ebx, &ecx, &edx);
        info.leaf7_edx = edx;
#    endif
        return inner::tsc_detail::is_invariant_tsc_supported(info);
    }

    uint64_t read_serialized_ticks() noexcept { return tsc_counter::read_serialized(); }
} // namespace


bool tsc_counter::initialize() noexcept {
    return tsc_engine().initialize(&detect_invariant_tsc, &read_serialized_ticks);
}

bool tsc_counter::is_available() noexcept { return tsc_engine().is_available(); }

uint64_t tsc_counter::ticks_per_second() noexcept { return tsc_engine().ticks_per_second(); }

nanoseconds tsc_counter::to_nanoseconds(const uint64_t ticks) noexcept { return tsc_engine().to_nanoseconds(ticks); }

#else

bool tsc_counter::initialize() noexcept { return false; }
bool tsc_counter::is_available() noexcept { return false; }
uint64_t tsc_counter::ticks_per_second() noexcept { return 0; }
nanoseconds tsc_counter::to_nanoseconds(const uint64_t) noexcept { return nanoseconds(0); }

#endif
NEFORCE_END_NAMESPACE__
