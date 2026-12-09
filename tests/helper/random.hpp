#ifndef NEFORCE_TESTS_RANDOM_HELPER_HPP__
#define NEFORCE_TESTS_RANDOM_HELPER_HPP__
#include <NeForce/core/memory/bit.hpp>
namespace test {
    using namespace neforce;

    template <typename Generator>
    int count_random_bits(Generator& rng, const int draws, const int bits_per_draw) {
        const uint64_t mask = bits_per_draw >= 64 ? ~uint64_t{0} : (uint64_t{1} << bits_per_draw) - 1;
        int ones = 0;
        for (int i = 0; i < draws; ++i) {
            ones += popcount64(rng.next_uint64() & mask);
        }
        return ones;
    }
} // namespace test
#endif // NEFORCE_TESTS_RANDOM_HELPER_HPP__
