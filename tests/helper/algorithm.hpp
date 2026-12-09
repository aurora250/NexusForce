#ifndef NEFORCE_TESTS_ALGORITHM_HELPER_HPP__
#define NEFORCE_TESTS_ALGORITHM_HELPER_HPP__
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/numeric/random/mt.hpp>
namespace test {
    using namespace neforce;

    inline vector<int> random_vector(size_t n, uint32_t seed = 42) {
        random_mt mt(seed);
        vector<int> v(n);
        for (auto& x: v) {
            x = mt.next_int(-1000, 1000);
        }
        return v;
    }

    struct stable_element {
        int value{0};
        int id{0};
        bool operator==(const stable_element& other) const { return value == other.value; }
        bool operator<(const stable_element& other) const { return value < other.value; }
    };

    struct compare_stable {
        bool operator()(const stable_element& a, const stable_element& b) const { return a.value < b.value; }
    };

    struct move_only {
        int value;
        explicit move_only(int v = 0) :
        value(v) {}
        move_only(const move_only&) = delete;
        move_only& operator=(const move_only&) = delete;
        move_only(move_only&& other) noexcept :
        value(other.value) {
            other.value = -1;
        }
        move_only& operator=(move_only&& other) noexcept {
            value = other.value;
            other.value = -1;
            return *this;
        }
        bool operator==(const move_only& other) const { return value == other.value; }
        bool operator!=(const move_only& other) const { return value != other.value; }
    };
} // namespace test
#endif // NEFORCE_TESTS_ALGORITHM_HELPER_HPP__
