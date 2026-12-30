#ifndef NEFORCE_TESTS_HELPER_VALGRIND_HPP__
#define NEFORCE_TESTS_HELPER_VALGRIND_HPP__
#include <NeForce/core/time/duration.hpp>
#include <helper/emulation.hpp>
#if defined(NEFORCE_PLATFORM_LINUX) && defined(__has_include)
#    if __has_include(<valgrind/valgrind.h>)
#        include <valgrind/valgrind.h>
#        define NEFORCE_TEST_VALGRIND_HEADER 1
#    endif
#endif
namespace neforce::test {
    inline bool running_on_valgrind() noexcept {
#ifdef NEFORCE_TEST_VALGRIND_HEADER
        return RUNNING_ON_VALGRIND != 0;
#else
        return false;
#endif
    }

    inline milliseconds slow_timeout(const milliseconds normal) noexcept {
        return (running_on_valgrind() || emulation::running_under_emulation()) ? normal * 10 : normal;
    }
} // namespace neforce::test
#endif
