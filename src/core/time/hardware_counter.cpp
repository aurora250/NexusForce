#include <NeForce/core/time/hardware_counter.hpp>
#if (defined(NEFORCE_ARCH_AARCH64) && (!defined(NEFORCE_PLATFORM_WINDOWS) || defined(NEFORCE_COMPILER_MSVC))) || \
        (defined(NEFORCE_ARCH_RISCV) && defined(NEFORCE_ARCH_BITS_64) && defined(NEFORCE_PLATFORM_LINUX)) ||     \
        (defined(NEFORCE_ARCH_LOONGARCH) && defined(NEFORCE_ARCH_BITS_64) && defined(NEFORCE_PLATFORM_LINUX))
#    include "hardware_counter_engine.hpp"
#    define NEFORCE_SRC_HARDWARE_COUNTER_BACKEND 1
#endif
NEFORCE_BEGIN_NAMESPACE__

#if defined(NEFORCE_ARCH_X86)

bool hardware_counter::initialize() noexcept { return tsc_counter::initialize(); }

bool hardware_counter::is_available() noexcept { return tsc_counter::is_available(); }

uint64_t hardware_counter::ticks_per_second() noexcept { return tsc_counter::ticks_per_second(); }

nanoseconds hardware_counter::to_nanoseconds(const uint64_t ticks) noexcept {
    return tsc_counter::to_nanoseconds(ticks);
}

#elif defined(NEFORCE_SRC_HARDWARE_COUNTER_BACKEND)

namespace {

    inner::counter_engine& hardware_counter_engine() noexcept {
        static inner::counter_engine engine;
        return engine;
    }

    bool detect_platform_counter() noexcept { return true; }

    uint64_t read_serialized_ticks() noexcept { return hardware_counter::read_serialized(); }

} // namespace

bool hardware_counter::initialize() noexcept {
    return hardware_counter_engine().initialize(&detect_platform_counter, &read_serialized_ticks);
}

bool hardware_counter::is_available() noexcept { return hardware_counter_engine().is_available(); }

uint64_t hardware_counter::ticks_per_second() noexcept { return hardware_counter_engine().ticks_per_second(); }

nanoseconds hardware_counter::to_nanoseconds(const uint64_t ticks) noexcept {
    return hardware_counter_engine().to_nanoseconds(ticks);
}

#else

bool hardware_counter::initialize() noexcept { return false; }

bool hardware_counter::is_available() noexcept { return false; }

uint64_t hardware_counter::ticks_per_second() noexcept { return 0; }

nanoseconds hardware_counter::to_nanoseconds(const uint64_t) noexcept { return nanoseconds(0); }

#endif

NEFORCE_END_NAMESPACE__
