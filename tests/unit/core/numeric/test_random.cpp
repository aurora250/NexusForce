#include <NeForce/core/numeric/random.hpp>
#include <gtest/gtest.h>
#include <random>
using namespace neforce;

template <typename Engine>
class RandomUrbgConformanceTest : public ::testing::Test {};

using RandomUrbgEngines =
        ::testing::Types<random_lcd, random_mt, random_pcg32, random_pcg64,
                         random_xoroshiro128<xoroshiro_scramble::PLUS_PLUS>,
                         random_xoroshiro256<xoroshiro_scramble::PLUS_PLUS>, bit_generator<random_mt, 1>,
                         bit_generator<random_mt, 7, uint32_t>, bit_generator<random_pcg64, 12, uint16_t>>;

TYPED_TEST_SUITE(RandomUrbgConformanceTest, RandomUrbgEngines);

TYPED_TEST(RandomUrbgConformanceTest, ResultTypeIsUnsignedIntegral) {
    EXPECT_TRUE(is_integral_v<typename TypeParam::result_type>);
    EXPECT_TRUE(is_unsigned_v<typename TypeParam::result_type>);
}

TYPED_TEST(RandomUrbgConformanceTest, MinIsZeroAndRangeIsPowerOfTwo) {
    EXPECT_EQ(static_cast<uint64_t>(TypeParam::min()), 0u);

    const uint64_t range = static_cast<uint64_t>(TypeParam::max()) + 1;
    EXPECT_TRUE(range == 0 || (range & (range - 1)) == 0);
}

TYPED_TEST(RandomUrbgConformanceTest, WordBitsMatchRange) {
    const size_t bits = engine_word_bits<TypeParam>();
    EXPECT_GE(bits, 1u);
    EXPECT_LE(bits, 64u);

    const uint64_t range = static_cast<uint64_t>(TypeParam::max()) + 1;
    const uint64_t expected = (numeric_traits<uint64_t>::max() >> (64u - bits)) + 1u;
    EXPECT_EQ(range, expected);
}

TYPED_TEST(RandomUrbgConformanceTest, OperatorStaysInRange) {
    TypeParam engine(4242);
    for (int i = 0; i < 1000; ++i) {
        const auto value = engine();
        EXPECT_GE(value, TypeParam::min());
        EXPECT_LE(value, TypeParam::max());
    }
}

TYPED_TEST(RandomUrbgConformanceTest, OperatorCoversHighBits) {
    if (TypeParam::max() <= TypeParam::min()) {
        GTEST_SKIP();
    }

    TypeParam engine(1234);
    const auto half = static_cast<typename TypeParam::result_type>(TypeParam::max() / 2 + 1);
    bool high_seen = false;
    for (int i = 0; i < 256 && !high_seen; ++i) {
        high_seen = engine() >= half;
    }
    EXPECT_TRUE(high_seen);
}

TYPED_TEST(RandomUrbgConformanceTest, DiscardMatchesManualDraws) {
    TypeParam skipped(9999);
    TypeParam manual(9999);

    skipped.discard(37);
    for (int i = 0; i < 37; ++i) {
        static_cast<void>(manual());
    }

    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(skipped(), manual());
    }
}

TYPED_TEST(RandomUrbgConformanceTest, SharedInterfaceWorksForEveryEngine) {
    TypeParam engine(777);
    for (int i = 0; i < 64; ++i) {
        EXPECT_LT(engine.next_uint64(1000), 1000u);
    }
    EXPECT_EQ(engine.next_int(4, 4), 4);
    EXPECT_EQ(engine.next_float(2.0, 2.0), 2.0);

    TypeParam uniform(777);
    for (int i = 0; i < 64; ++i) {
        const double value = uniform.template next_float<double>();
        EXPECT_GE(value, 0.0);
        EXPECT_LE(value, 1.0);
    }
}

TYPED_TEST(RandomUrbgConformanceTest, EmptyAndSingleValueIntervalsDoNotAdvanceTheEngine) {
    TypeParam engine(820);
    TypeParam control(820);
    EXPECT_EQ(engine.next_uint64(0), 0u);
    EXPECT_EQ(engine.next_uint64(1), 0u);
    EXPECT_EQ(engine.next_int(-12), 0);
    EXPECT_EQ(engine.next_int(-10, -9), -10);
    EXPECT_EQ(engine.next_int(3, -3), 3);
    EXPECT_EQ(engine.next_float(2.0, 2.0), 2.0);
    EXPECT_EQ(engine.next_float(2.0, -2.0), 2.0);
    engine.discard(0);
    for (int draw = 0; draw < 12; ++draw) {
        EXPECT_EQ(engine(), control());
    }
}

TYPED_TEST(RandomUrbgConformanceTest, NarrowSignedIntervalsCanTouchBothRepresentationLimits) {
    TypeParam engine(0xede2);
    constexpr auto minimum = numeric_traits<int64_t>::lowest();
    constexpr auto maximum = numeric_traits<int64_t>::max();
    bool saw_below_zero = false;
    bool saw_above_zero = false;
    for (int draw = 0; draw < 96; ++draw) {
        const auto low = engine.next_int(minimum, minimum + 5);
        const auto high = engine.next_int(maximum - 5, maximum);
        const auto around_zero = engine.next_int(-4, 5);
        EXPECT_GE(low, minimum);
        EXPECT_LT(low, minimum + 5);
        EXPECT_GE(high, maximum - 5);
        EXPECT_LT(high, maximum);
        EXPECT_GE(around_zero, -4);
        EXPECT_LT(around_zero, 5);
        saw_below_zero |= around_zero < 0;
        saw_above_zero |= around_zero > 0;
    }
    EXPECT_TRUE(saw_below_zero);
    EXPECT_TRUE(saw_above_zero);
}

TEST(RandomUrbgInteropTest, WorksWithStandardLibraryDistributions) {
    random_pcg64 engine(20240909);
    std::uniform_int_distribution<int> dice(1, 6);
    std::normal_distribution<double> gauss(0.0, 1.0);
    std::bernoulli_distribution coin(0.5);

    int counts[7] = {0};
    double sum = 0.0;
    int heads = 0;
    for (int i = 0; i < 60000; ++i) {
        ++counts[dice(engine)];
        sum += gauss(engine);
        heads += coin(engine) ? 1 : 0;
    }

    for (int face = 1; face <= 6; ++face) {
        EXPECT_GT(counts[face], 9000);
        EXPECT_LT(counts[face], 11000);
    }
    EXPECT_NEAR(sum / 60000.0, 0.0, 0.05);
    EXPECT_GT(heads, 29000);
    EXPECT_LT(heads, 31000);
}

TEST(RandomUrbgInteropTest, BitGenWorksWithStandardLibraryDistributions) {
    bit_generator<random_xoroshiro256<xoroshiro_scramble::PLUS_PLUS>, 24, uint32_t> engine(0x5a5aULL);
    std::uniform_int_distribution<uint32_t> distribution(0, 99999);

    uint32_t maximum = 0;
    for (int i = 0; i < 1000; ++i) {
        const uint32_t value = distribution(engine);
        EXPECT_LE(value, 99999u);
        if (value > maximum) {
            maximum = value;
        }
    }
    EXPECT_GT(maximum, 98000u);
}

TEST(RandomUrbgInteropTest, SecretSatisfiesUrbgConcept) {
    secret entropy;
    std::uniform_int_distribution<int> dice(1, 6);

    int counts[7] = {0};
    for (int i = 0; i < 600; ++i) {
        const int face = dice(entropy);
        ASSERT_GE(face, 1);
        ASSERT_LE(face, 6);
        ++counts[face];
    }
    for (int face = 1; face <= 6; ++face) {
        EXPECT_GT(counts[face], 0) << "face " << face;
    }
}
