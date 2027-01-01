#include <NeForce/core/numeric/random/pcg.hpp>
#include <gtest/gtest.h>
#include <helper/random.hpp>
using namespace test;
using namespace neforce;

class RandomPcg32Test : public ::testing::Test {
protected:
    random_pcg32 default_rng;
    random_pcg32 seeded_rng{42, 54};
};

TEST_F(RandomPcg32Test, ReferenceVector) {
    const uint32_t expected[6] = {0xa15c02b7u, 0x7b47f409u, 0xba1d3330u, 0x83d2f293u, 0xbfa4784b, 0xcbed606e};
    for (size_t i = 0; i < 6; ++i) {
        EXPECT_EQ(seeded_rng.next_int<uint32_t>(), expected[i]) << "index " << i;
    }
}

TEST_F(RandomPcg32Test, ReferenceVectorUint64) {
    random_pcg32 rng(42, 54);
    EXPECT_EQ(rng.next_uint64(), (static_cast<uint64_t>(0xa15c02b7u) << 32) | 0x7b47f409ULL);
}

TEST_F(RandomPcg32Test, SetSeedMatchesConstructor) {
    random_pcg32 rng;
    rng.set_seed(20240909);

    random_pcg32 other(20240909);
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rng.next_uint64(), other.next_uint64());
    }
}

TEST_F(RandomPcg32Test, Reproducibility) {
    random_pcg32 rng1(987654321);
    random_pcg32 rng2(987654321);
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rng1.next_int<int>(), rng2.next_int<int>());
        EXPECT_EQ(rng1.next_uint64(), rng2.next_uint64());
        EXPECT_DOUBLE_EQ(rng1.next_float<double>(), rng2.next_float<double>());
    }
}

TEST_F(RandomPcg32Test, DifferentStreamsDiverge) {
    random_pcg32 rng1(4242, 1);
    random_pcg32 rng2(4242, 2);
    int matches = 0;
    for (int i = 0; i < 64; ++i) {
        if (rng1.next_uint64() == rng2.next_uint64()) {
            ++matches;
        }
    }
    EXPECT_EQ(matches, 0);
}

TEST_F(RandomPcg32Test, NextIntMaxBoundary) {
    EXPECT_EQ(default_rng.next_int(0), 0);
    EXPECT_EQ(default_rng.next_int(1), 0);
    EXPECT_EQ(default_rng.next_int(-5), 0);
    for (int i = 0; i < 100; ++i) {
        const int val = default_rng.next_int(5);
        EXPECT_GE(val, 0);
        EXPECT_LT(val, 5);
    }
}

TEST_F(RandomPcg32Test, NextIntMinMax) {
    for (int i = 0; i < 100; ++i) {
        const int val = default_rng.next_int(10, 20);
        EXPECT_GE(val, 10);
        EXPECT_LT(val, 20);
    }
    EXPECT_EQ(default_rng.next_int(20, 10), 20);
    EXPECT_EQ(default_rng.next_int(5, 5), 5);
}

TEST_F(RandomPcg32Test, NextIntFullRange) {
    for (int i = 0; i < 100; ++i) {
        const int val = default_rng.next_int<int>();
        EXPECT_GE(val, numeric_traits<int>::min());
        EXPECT_LE(val, numeric_traits<int>::max());
    }
    for (int i = 0; i < 100; ++i) {
        const short val = seeded_rng.next_int<short>();
        EXPECT_GE(val, numeric_traits<short>::min());
        EXPECT_LE(val, numeric_traits<short>::max());
    }
}

TEST_F(RandomPcg32Test, NextUint64Max) {
    EXPECT_EQ(default_rng.next_uint64(0), 0u);
    EXPECT_EQ(default_rng.next_uint64(1), 0u);
    for (int i = 0; i < 100; ++i) {
        EXPECT_LT(default_rng.next_uint64(1000), 1000u);
    }
}

TEST_F(RandomPcg32Test, NextFloat) {
    for (int i = 0; i < 100; ++i) {
        const double val = default_rng.next_float<double>();
        EXPECT_GE(val, 0.0);
        EXPECT_LE(val, 1.0);
    }
    for (int i = 0; i < 100; ++i) {
        const double val = default_rng.next_float(1.5, 3.5);
        EXPECT_GE(val, 1.5);
        EXPECT_LE(val, 3.5);
    }
    EXPECT_EQ(default_rng.next_float(3.0, 1.0), 3.0);
    EXPECT_EQ(default_rng.next_float(5.0, 5.0), 5.0);
}

TEST_F(RandomPcg32Test, Uniformity) {
    random_pcg32 rng(20240909);
    int buckets[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 80000; ++i) {
        ++buckets[rng.next_int(8)];
    }
    for (int i = 0; i < 8; ++i) {
        EXPECT_GT(buckets[i], 9000);
        EXPECT_LT(buckets[i], 11000);
    }
}

class RandomPcg64Test : public ::testing::Test {
protected:
    random_pcg64 default_rng;
    random_pcg64 seeded_rng{42, 54};
};

TEST_F(RandomPcg64Test, NumpyReferenceVector) {
    const uint64_t expected[6] = {0x2187b9d377f4554cULL, 0x468bb15f20d16f88ULL, 0x313b0b7e46dbfa71ULL,
                                  0xe5b9fe1f8c3897c9ULL, 0x6d122f1231395fc8ULL, 0x9523e6d76dfc73bfULL};
    for (size_t i = 0; i < 6; ++i) {
        EXPECT_EQ(seeded_rng.next_uint64(), expected[i]) << "index " << i;
    }
}

TEST_F(RandomPcg64Test, SetSeedMatchesConstructor) {
    random_pcg64 rng;
    rng.set_seed(24680, 1357);

    random_pcg64 other(24680, 1357);
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rng.next_uint64(), other.next_uint64());
    }
}

TEST_F(RandomPcg64Test, Reproducibility) {
    random_pcg64 rng1(13579);
    random_pcg64 rng2(13579);
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rng1.next_uint64(), rng2.next_uint64());
        EXPECT_EQ(rng1.next_int<int>(), rng2.next_int<int>());
    }
}

TEST_F(RandomPcg64Test, DifferentStreamsDiverge) {
    random_pcg64 rng1(2468, 1);
    random_pcg64 rng2(2468, 2);
    int matches = 0;
    for (int i = 0; i < 64; ++i) {
        if (rng1.next_uint64() == rng2.next_uint64()) {
            ++matches;
        }
    }
    EXPECT_EQ(matches, 0);
}

TEST_F(RandomPcg64Test, NextUint64Max) {
    EXPECT_EQ(default_rng.next_uint64(0), 0u);
    EXPECT_EQ(default_rng.next_uint64(1), 0u);
    for (int i = 0; i < 100; ++i) {
        EXPECT_LT(default_rng.next_uint64(4096), 4096u);
    }
}

TEST_F(RandomPcg64Test, NextIntAndFloatRanges) {
    for (int i = 0; i < 100; ++i) {
        const int val = default_rng.next_int(10, 20);
        EXPECT_GE(val, 10);
        EXPECT_LT(val, 20);
    }
    for (int i = 0; i < 100; ++i) {
        const double val = seeded_rng.next_float(2.0, 4.0);
        EXPECT_GE(val, 2.0);
        EXPECT_LE(val, 4.0);
    }
    EXPECT_EQ(default_rng.next_int(7, 7), 7);
    EXPECT_EQ(default_rng.next_float(1.0, 1.0), 1.0);
}

TEST_F(RandomPcg64Test, BitBalance) {
    const int ones = count_random_bits(seeded_rng, 512, 64);
    EXPECT_GT(ones, 16384 - 512);
    EXPECT_LT(ones, 16384 + 512);
}

TEST_F(RandomPcg64Test, Uniformity) {
    random_pcg64 rng(11223344);
    int buckets[16] = {0};
    for (int i = 0; i < 64000; ++i) {
        ++buckets[rng.next_int(16)];
    }
    for (int i = 0; i < 16; ++i) {
        EXPECT_GT(buckets[i], 3400);
        EXPECT_LT(buckets[i], 4600);
    }
}

TEST_F(RandomPcg64Test, StreamCarryReferenceVector) {
    random_pcg64 rng(0, 0x7FFFFFFFFFFFFFFFULL);
    EXPECT_EQ(rng.next_uint64(), 0xe7c9e775603247bdULL);
    EXPECT_EQ(rng.next_uint64(), 0xd1191941108e977eULL);
    EXPECT_EQ(rng.next_uint64(), 0x43b30ba2f470448eULL);
    EXPECT_EQ(rng.next_uint64(), 0x85f8a81f0444dd10ULL);
}

TEST_F(RandomPcg64Test, StateCarryReferenceVector) {
    random_pcg64 rng(numeric_traits<uint64_t>::max());
    EXPECT_EQ(rng.next_uint64(), 0x3b17d015242767f3ULL);
    EXPECT_EQ(rng.next_uint64(), 0x4180161fdb39123eULL);
    EXPECT_EQ(rng.next_uint64(), 0xd58a3e399c161fa3ULL);
    EXPECT_EQ(rng.next_uint64(), 0x4d591ceb3fb24dceULL);
}
