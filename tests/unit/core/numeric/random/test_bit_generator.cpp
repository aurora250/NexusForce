#include <NeForce/core/numeric/random/bit_generator.hpp>
#include <NeForce/core/numeric/random/lcg.hpp>
#include <NeForce/core/numeric/random/mt.hpp>
#include <NeForce/core/numeric/random/pcg.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/numeric/random/xoroshiro.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(BitGenTest, WordSizeConstant) {
    EXPECT_EQ(static_cast<size_t>(bit_generator<random_mt, 1>::word_size), 1u);
    EXPECT_EQ(static_cast<size_t>(bit_generator<random_mt, 7>::word_size), 7u);
    EXPECT_EQ(static_cast<size_t>(bit_generator<random_mt, 64>::word_size), 64u);
}

TEST(BitGenTest, SingleBitDistribution) {
    bit_generator<random_mt, 1> gen(0x1234u);
    int ones = 0;
    bool seen_zero = false;
    bool seen_one = false;

    for (int i = 0; i < 4000; ++i) {
        const uint64_t value = gen();
        EXPECT_LE(value, 1u);
        ones += static_cast<int>(value);
        seen_zero = seen_zero || value == 0;
        seen_one = seen_one || value == 1;
    }
    EXPECT_TRUE(seen_zero);
    EXPECT_TRUE(seen_one);
    EXPECT_GT(ones, 1800);
    EXPECT_LT(ones, 2200);
}

TEST(BitGenTest, SevenBitCoverage) {
    bit_generator<random_mt, 7, uint32_t> gen(0x2468u);
    int counts[128] = {0};
    for (int i = 0; i < 128 * 32; ++i) {
        const uint32_t value = gen();
        ASSERT_LT(value, 128u);
        ++counts[value];
    }
    for (int i = 0; i < 128; ++i) {
        EXPECT_GT(counts[i], 0) << "value " << i;
    }
}

TEST(BitGenTest, WideWidthUsesHighBits) {
    bit_generator<random_mt, 32, uint32_t> gen(0x3333u);
    bool high_seen = false;
    for (int i = 0; i < 128; ++i) {
        high_seen = high_seen || gen() > 0x7fffffffu;
    }
    EXPECT_TRUE(high_seen);
}

TEST(BitGenTest, MatchesEngineWhenWidthEqualsWordBits) {
    bit_generator<random_pcg32, 64> gen(0xabcdu);
    random_pcg32 engine(0xabcdu);
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(gen.next_uint64(), engine.next_uint64());
    }
}

TEST(BitGenTest, SixtyFourBitDirectPath) {
    bit_generator<random_xoroshiro128<xoroshiro_scramble::PLUS_PLUS>, 64> gen(0x5555ULL);
    random_xoroshiro128<> engine(0x5555ULL);
    for (int i = 0; i < 32; ++i) {
        EXPECT_EQ(gen(), engine.next_uint64());
    }
}

TEST(BitGenTest, LinearCongruentialSourceRespectsWordBits) {
    bit_generator<random_lcd, 8> gen(0x7777u);
    bool low_seen = false;
    bool high_seen = false;

    for (int i = 0; i < 512; ++i) {
        const uint64_t value = gen();
        ASSERT_LT(value, 256u);
        low_seen = low_seen || value < 128u;
        high_seen = high_seen || value >= 128u;
    }
    EXPECT_TRUE(low_seen);
    EXPECT_TRUE(high_seen);
}

TEST(BitGenTest, HighWidthSource) {
    bit_generator<random_pcg64, 48> gen(0x8888ULL);
    bool high_seen = false;
    for (int i = 0; i < 128; ++i) {
        const uint64_t value = gen();
        ASSERT_LT(value, static_cast<uint64_t>(1) << 48);
        high_seen = high_seen || value >= static_cast<uint64_t>(1) << 47;
    }
    EXPECT_TRUE(high_seen);
}

TEST(BitGenTest, SameSeedSameSequence) {
    bit_generator<random_mt, 7, uint32_t> first(0x1357u);
    bit_generator<random_mt, 7, uint32_t> second(0x1357u);
    for (int i = 0; i < 128; ++i) {
        EXPECT_EQ(first(), second());
    }
}

TEST(BitGenTest, DifferentSeedsDiverge) {
    bit_generator<random_mt, 16, uint32_t> first(0x1111u);
    bit_generator<random_mt, 16, uint32_t> second(0x2222u);
    int matches = 0;
    for (int i = 0; i < 64; ++i) {
        if (first() == second()) {
            ++matches;
        }
    }
    EXPECT_LT(matches, 4);
}

TEST(BitGenTest, SetSeedClearsBuffer) {
    bit_generator<random_mt, 5> gen(0x1111u);
    for (int i = 0; i < 7; ++i) {
        static_cast<void>(gen());
    }
    gen.set_seed(0x1111u);

    bit_generator<random_mt, 5> fresh(0x1111u);
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(gen(), fresh());
    }
}

TEST(BitGenTest, BaseAccessIsShared) {
    bit_generator<random_mt, 8> gen(0x2222u);
    gen.base().set_seed(0x9999u);

    bit_generator<random_mt, 8> fresh(0x9999u);
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(gen(), fresh());
    }
}

TEST(BitGenTest, BoundedIntegerCoverage) {
    bit_generator<random_mt, 8> gen(0x4444u);
    int counts[100] = {0};
    for (int i = 0; i < 2000; ++i) {
        const int value = gen.next_int(100);
        ASSERT_GE(value, 0);
        ASSERT_LT(value, 100);
        ++counts[value];
    }
    for (int i = 0; i < 100; ++i) {
        EXPECT_GT(counts[i], 0) << "value " << i;
    }
}

TEST(BitGenTest, FullRangeIntegerAndFloat) {
    bit_generator<random_xoroshiro256<xoroshiro_scramble::PLUS_PLUS>, 12, uint32_t> gen(0x6666ULL);
    for (int i = 0; i < 64; ++i) {
        EXPECT_LE(gen.next_int<uint32_t>(), numeric_traits<uint32_t>::max());
        const double val = gen.next_float<double>();
        EXPECT_GE(val, 0.0);
        EXPECT_LE(val, 1.0);
    }
    EXPECT_EQ(gen.next_float(3.0, 3.0), 3.0);
    EXPECT_EQ(gen.next_int(2, 2), 2);
}

TEST(BitGenTest, SecretSourceIsSupported) {
    bit_generator<secret, 7, uint32_t> gen;
    int counts[128] = {0};

    for (int i = 0; i < 128 * 40; ++i) {
        const uint32_t value = gen();
        ASSERT_LT(value, 128u);
        ++counts[value];
    }
    for (int i = 0; i < 128; ++i) {
        EXPECT_GT(counts[i], 0) << "value " << i;
    }
}
