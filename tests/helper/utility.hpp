#ifndef NEFORCE_TESTS_UTILITY_HELPER_HPP__
#define NEFORCE_TESTS_UTILITY_HELPER_HPP__
namespace test {
    struct explicit_default {
        explicit explicit_default() = default;
    };

    struct implicit_from_int {
        int val;
        implicit_from_int(int x) :
        val(x) {}
    };

    struct explicit_from_int {
        int val;
        explicit explicit_from_int(int x) :
        val(x) {}
    };
} // namespace test
#endif // NEFORCE_TESTS_UTILITY_HELPER_HPP__
