#ifndef NEFORCE_TESTS_HELPER_IO_INTERPOSITION_HPP__
#define NEFORCE_TESTS_HELPER_IO_INTERPOSITION_HPP__
#include <NeForce/core/config/c++config.hpp>
#if defined(NEFORCE_PLATFORM_LINUX)
#    include <cstddef>
#    include <sys/types.h>

namespace test {
    struct io_interposition {
        ssize_t (*getrandom_hook)(void*, size_t, unsigned int, int&) = nullptr;
        int (*open_hook)(const char*, int, unsigned int, bool, int&) = nullptr;
        ssize_t (*read_hook)(int, void*, size_t, int&) = nullptr;
    };

    inline io_interposition& io_hooks() noexcept {
        static io_interposition hooks;
        return hooks;
    }
} // namespace test
#endif

#endif // NEFORCE_TESTS_HELPER_IO_INTERPOSITION_HPP__
