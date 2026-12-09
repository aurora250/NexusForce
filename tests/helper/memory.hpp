#ifndef NEFORCE_TESTS_MEMORY_HELPER_HPP__
#define NEFORCE_TESTS_MEMORY_HELPER_HPP__
namespace test {
    struct base {
        int value;
        base(int v) :
        value(v) {}
        virtual ~base() = default;

        base& operator++() {
            ++value;
            return *this;
        }
        base operator++(int) {
            auto tmp = *this;
            ++value;
            return tmp;
        }
    };

    struct derived : base {
        int derived_val;
        derived(int b = 0, int d = 0) :
        base(b),
        derived_val(d) {}
    };
} // namespace test
#endif // NEFORCE_TESTS_MEMORY_HELPER_HPP__
