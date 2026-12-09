#include <NeForce/core/numeric/random/pcg.hpp>
#include <NeForce/core/numeric/random/xoroshiro.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    template <typename Generator>
    int count_random_bits(Generator& rng, const int draws, const int bits_per_draw) {
        int ones = 0;

        for (int i = 0; i < draws; ++i) {
            const uint64_t value = rng.next_uint64();
            for (int j = 0; j < bits_per_draw; ++j) {
                ones += static_cast<int>((value >> j) & 1u);
            }
        }
        return ones;
    }
} // namespace


TEST(RandomSeedTest, DistinctCalls) {
    const uint64_t first = random_seed();
    const uint64_t second = random_seed();
    const uint64_t third = random_seed();
    EXPECT_NE(first, second);
    EXPECT_NE(second, third);
    EXPECT_NE(first, third);
}

TEST(RandomSeedTest, SplitMix64Sequence) {
    uint64_t state = 0x123456789abcdef0ULL;
    EXPECT_EQ(splitmix64(state), 0x161922c645ce50e8ULL);
    EXPECT_EQ(state, 0xb06bd0321a075b05ULL);
    EXPECT_EQ(splitmix64(state), 0xad760cafa1697b60ULL);
    EXPECT_EQ(state, 0x4ea349eb9951d71aULL);
    EXPECT_EQ(splitmix64(state), 0x3501ff44902ca50dULL);
    EXPECT_EQ(state, 0xecdac3a5189c532fULL);
    EXPECT_EQ(splitmix64(state), 0x417cb9a826d831dfULL);
    EXPECT_EQ(state, 0x8b123d5e97e6cf44ULL);
}

TEST(RandomSeedTest, DefaultConstructedGeneratorsDiffer) {
    random_pcg32 first_pcg;
    random_pcg32 second_pcg;
    random_pcg64 third_pcg;
    random_pcg64 fourth_pcg;
    random_xoroshiro128<> first_xoro;
    random_xoroshiro128<> second_xoro;
    random_xoroshiro256<> first_xoshi;
    random_xoroshiro256<> second_xoshi;

    EXPECT_NE(first_pcg.next_uint64(), second_pcg.next_uint64());
    EXPECT_NE(third_pcg.next_uint64(), fourth_pcg.next_uint64());
    EXPECT_NE(first_xoro.next_uint64(), second_xoro.next_uint64());
    EXPECT_NE(first_xoshi.next_uint64(), second_xoshi.next_uint64());
}


class RandomXoroshiro128Test : public ::testing::Test {
protected:
    random_xoroshiro128<> default_rng;
};

TEST_F(RandomXoroshiro128Test, PlusReferenceVector) {
    random_xoroshiro128<xoroshiro_scramble::PLUS> rng(0xdeadbeefULL);
    const uint64_t expected[5] = {0x29382340aa6af4bdULL, 0x447b6251deeffa2eULL, 0xbb7cf71d35611eeaULL,
                                  0x7fc337571a417722ULL, 0x9228cb236dc1636bULL};
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(rng.next_uint64(), expected[i]) << "index " << i;
    }
}

TEST_F(RandomXoroshiro128Test, StarStarReferenceVector) {
    random_xoroshiro128<xoroshiro_scramble::STAR_STAR> rng(0xdeadbeefULL);
    const uint64_t expected[5] = {0xa9c3dab5bf352193ULL, 0x630c2395a4dc81e6ULL, 0x9a9c191dca4d2206ULL,
                                  0x64d3e446c5b84eecULL, 0x979b54a456ba80d3ULL};
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(rng.next_uint64(), expected[i]) << "index " << i;
    }
}

TEST_F(RandomXoroshiro128Test, PlusPlusReferenceVector) {
    random_xoroshiro128<> rng(0xdeadbeefULL);
    const uint64_t expected[5] = {0x91610de552443e0bULL, 0x1805b6da6d10413fULL, 0xfd56497c8b255620ULL,
                                  0xc39c76e2d0a177ccULL, 0xc30846953dd92d8bULL};
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(rng.next_uint64(), expected[i]) << "index " << i;
    }
}

TEST_F(RandomXoroshiro128Test, DefaultTemplateArgumentIsPlusPlus) {
    random_xoroshiro128<> first(0xabcdefULL);
    random_xoroshiro128<xoroshiro_scramble::PLUS_PLUS> second(0xabcdefULL);
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(first.next_uint64(), second.next_uint64());
    }
}

TEST_F(RandomXoroshiro128Test, VariantsDiverge) {
    random_xoroshiro128<xoroshiro_scramble::PLUS> plus(999);
    random_xoroshiro128<xoroshiro_scramble::STAR_STAR> star_star(999);
    random_xoroshiro128<xoroshiro_scramble::PLUS_PLUS> plus_plus(999);

    EXPECT_NE(plus.next_uint64(), star_star.next_uint64());
    EXPECT_NE(star_star.next_uint64(), plus_plus.next_uint64());
    EXPECT_NE(plus.next_uint64(), plus_plus.next_uint64());
}

TEST_F(RandomXoroshiro128Test, SeedZeroAvoidsZeroState) {
    for (uint64_t seed = 0; seed < 32; ++seed) {
        random_xoroshiro128<> rng(seed);
        uint64_t accumulated = 0;
        for (int i = 0; i < 8; ++i) {
            accumulated |= rng.next_uint64();
        }
        EXPECT_NE(accumulated, 0u) << "seed " << seed;
    }
}

TEST_F(RandomXoroshiro128Test, SetSeedMatchesConstructor) {
    random_xoroshiro128<> rng;
    rng.set_seed(0x5a5a5a5aULL);

    random_xoroshiro128<> other(0x5a5a5a5aULL);
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(rng.next_uint64(), other.next_uint64());
    }
}

TEST_F(RandomXoroshiro128Test, Reproducibility) {
    random_xoroshiro128<> rng1(0x1122334455667788ULL);
    random_xoroshiro128<> rng2(0x1122334455667788ULL);
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rng1.next_uint64(), rng2.next_uint64());
        EXPECT_DOUBLE_EQ(rng1.next_float<double>(), rng2.next_float<double>());
    }
}

TEST_F(RandomXoroshiro128Test, NextIntAndFloatRanges) {
    for (int i = 0; i < 100; ++i) {
        const int val = default_rng.next_int(10, 20);
        EXPECT_GE(val, 10);
        EXPECT_LT(val, 20);
    }
    for (int i = 0; i < 100; ++i) {
        const float val = default_rng.next_float<float>();
        EXPECT_GE(val, 0.0f);
        EXPECT_LE(val, 1.0f);
    }
    EXPECT_EQ(default_rng.next_int(3, 3), 3);
    EXPECT_EQ(default_rng.next_float(6.0, 6.0), 6.0);
    EXPECT_LT(default_rng.next_uint64(64), 64u);
}

TEST_F(RandomXoroshiro128Test, BitBalance) {
    const int ones = count_random_bits(default_rng, 1024, 64);
    EXPECT_GT(ones, 32768 - 1024);
    EXPECT_LT(ones, 32768 + 1024);
}

TEST_F(RandomXoroshiro128Test, Uniformity) {
    random_xoroshiro128<> rng(0x77777777ULL);
    int buckets[12] = {0};
    for (int i = 0; i < 120000; ++i) {
        ++buckets[rng.next_int(12)];
    }
    for (int i = 0; i < 12; ++i) {
        EXPECT_GT(buckets[i], 9000);
        EXPECT_LT(buckets[i], 11000);
    }
}

class RandomXoroshiro256Test : public ::testing::Test {
protected:
    random_xoroshiro256<> default_rng;
};

TEST_F(RandomXoroshiro256Test, PlusReferenceVector) {
    random_xoroshiro256<xoroshiro_scramble::PLUS> rng(0xdeadbeefULL);
    const uint64_t expected[5] = {0xbf468782e4ab532bULL, 0xeeb772952711cc71ULL, 0x06ecba84e8c0ab44ULL,
                                  0xe297cc89b43e9775ULL, 0x486889fde24c7308ULL};
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(rng.next_uint64(), expected[i]) << "index " << i;
    }
}

TEST_F(RandomXoroshiro256Test, StarStarReferenceVector) {
    random_xoroshiro256<xoroshiro_scramble::STAR_STAR> rng(0xdeadbeefULL);
    const uint64_t expected[5] = {0xc5555444a74d7e83ULL, 0x65c30d37b4b16e38ULL, 0x54f773200a4efa23ULL,
                                  0x429aed75fb958af7ULL, 0xfb0e1dd69c255b2eULL};
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(rng.next_uint64(), expected[i]) << "index " << i;
    }
}

TEST_F(RandomXoroshiro256Test, PlusPlusReferenceVector) {
    random_xoroshiro256<> rng(0xdeadbeefULL);
    const uint64_t expected[5] = {0x0c520eb8fea98edeULL, 0x2b74a6338b80e0e2ULL, 0xbe238770c3795322ULL,
                                  0x5f235f98a244ea97ULL, 0xe004f0cc1514d858ULL};
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(rng.next_uint64(), expected[i]) << "index " << i;
    }
}

TEST_F(RandomXoroshiro256Test, VariantsDiverge) {
    random_xoroshiro256<xoroshiro_scramble::PLUS> plus(0x2468ULL);
    random_xoroshiro256<xoroshiro_scramble::STAR_STAR> star_star(0x2468ULL);
    random_xoroshiro256<xoroshiro_scramble::PLUS_PLUS> plus_plus(0x2468ULL);

    EXPECT_NE(plus.next_uint64(), star_star.next_uint64());
    EXPECT_NE(star_star.next_uint64(), plus_plus.next_uint64());
    EXPECT_NE(plus.next_uint64(), plus_plus.next_uint64());
}

TEST_F(RandomXoroshiro256Test, SeedZeroAvoidsZeroState) {
    for (uint64_t seed = 0; seed < 32; ++seed) {
        random_xoroshiro256<> rng(seed);
        uint64_t accumulated = 0;
        for (int i = 0; i < 8; ++i) {
            accumulated |= rng.next_uint64();
        }
        EXPECT_NE(accumulated, 0u) << "seed " << seed;
    }
}

TEST_F(RandomXoroshiro256Test, Reproducibility) {
    random_xoroshiro256<> rng1(0x99887766ULL);
    random_xoroshiro256<> rng2(0x99887766ULL);
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rng1.next_uint64(), rng2.next_uint64());
    }
}

TEST_F(RandomXoroshiro256Test, NextIntAndFloatRanges) {
    for (int i = 0; i < 100; ++i) {
        const int val = default_rng.next_int(-10, 10);
        EXPECT_GE(val, -10);
        EXPECT_LT(val, 10);
    }
    for (int i = 0; i < 100; ++i) {
        const double val = default_rng.next_float(0.0, 5.0);
        EXPECT_GE(val, 0.0);
        EXPECT_LE(val, 5.0);
    }
    EXPECT_EQ(default_rng.next_int(4, 4), 4);
}

TEST_F(RandomXoroshiro256Test, BitBalance) {
    const int ones = count_random_bits(default_rng, 2048, 64);
    EXPECT_GT(ones, 65536 - 2048);
    EXPECT_LT(ones, 65536 + 2048);
}

TEST_F(RandomXoroshiro256Test, Uniformity) {
    random_xoroshiro256<> rng(0x13572468ULL);
    int buckets[10] = {0};
    for (int i = 0; i < 100000; ++i) {
        ++buckets[rng.next_int(10)];
    }
    for (int i = 0; i < 10; ++i) {
        EXPECT_GT(buckets[i], 9000);
        EXPECT_LT(buckets[i], 11000);
    }
}
