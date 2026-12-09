#ifndef NEFORCE_TESTS_COMMON_HELPER_HPP__
#define NEFORCE_TESTS_COMMON_HELPER_HPP__
#include <NeForce/core/string/string.hpp>
namespace test {
    using namespace neforce;

    inline string shell_short_echo_command() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "echo life";
#else
        return "printf 'life\\n'";
#endif
    }

    inline string shell_long_running_command() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "ping -n 6 127.0.0.1 >nul";
#else
        return "sleep 5";
#endif
    }

    inline string shell_two_echoes_exit_command() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "echo alpha&echo beta&exit 7";
#else
        return "printf 'alpha'; printf 'beta'; exit 7";
#endif
    }

    inline string shell_tool_output_command() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "echo tool-output";
#else
        return "printf 'tool-output\\n'; exit 0";
#endif
    }
} // namespace test
#endif // NEFORCE_TESTS_COMMON_HELPER_HPP__
