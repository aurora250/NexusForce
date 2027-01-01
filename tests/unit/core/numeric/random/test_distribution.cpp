#include <NeForce/core/numeric/random/distribution.hpp>
#include <NeForce/core/numeric/random/pcg.hpp>
#include <gtest/gtest.h>
#include <random>
using namespace neforce;

namespace {
    struct constant_engine {
        using result_type = uint64_t;

        static constexpr result_type min() noexcept { return 0; }
        static constexpr result_type max() noexcept { return ~result_type(0); }

        constexpr explicit constant_engine(const uint64_t initial) noexcept :
        value(initial) {}

        result_type operator()() noexcept {
            ++calls;
            return value;
        }

        uint64_t value;
        uint64_t calls = 0;
    };

    struct sequence_engine {
        using result_type = uint64_t;

        static constexpr result_type min() noexcept { return 0; }
        static constexpr result_type max() noexcept { return ~result_type(0); }

        constexpr sequence_engine(const uint64_t* source, const size_t length) noexcept :
        values(source),
        count(length) {}

        result_type operator()() noexcept {
            const uint64_t result = index < count ? values[index] : 0;
            ++index;
            return result;
        }

        const uint64_t* values;
        size_t count;
        size_t index = 0;
    };
} // namespace


TEST(RandomDistributionTest, UniformIntRanges) {
    random_pcg64 engine(13579);

    int counts[10] = {0};
    for (int i = 0; i < 20000; ++i) {
        const int value = uniform_int(engine, 10, 20);
        ASSERT_GE(value, 10);
        ASSERT_LT(value, 20);
        ++counts[value - 10];
    }
    for (int i = 0; i < 10; ++i) {
        EXPECT_GT(counts[i], 1400);
        EXPECT_LT(counts[i], 2600);
    }

    for (int i = 0; i < 1000; ++i) {
        const int value = uniform_int(engine, -50, -40);
        EXPECT_GE(value, -50);
        EXPECT_LT(value, -40);
    }
    EXPECT_EQ(uniform_int(engine, 7, 7), 7);
    EXPECT_EQ(uniform_int(engine, 9, 3), 9);
}

TEST(RandomDistributionTest, UniformRealRanges) {
    random_pcg64 engine(24680);
    double sum = 0.0;

    for (int i = 0; i < 100000; ++i) {
        const double value = uniform_real(engine);
        ASSERT_GE(value, 0.0);
        ASSERT_LT(value, 1.0);
        sum += value;
    }
    EXPECT_NEAR(sum / 100000.0, 0.5, 0.02);

    for (int i = 0; i < 1000; ++i) {
        const double value = uniform_real(engine, 2.5, 7.5);
        EXPECT_GE(value, 2.5);
        EXPECT_LT(value, 7.5);
    }
    EXPECT_DOUBLE_EQ(uniform_real(engine, 3.0, 3.0), 3.0);
}

TEST(RandomDistributionTest, BernoulliProbabilities) {
    random_pcg64 engine(112233);

    for (int i = 0; i < 1000; ++i) {
        EXPECT_FALSE(bernoulli(engine, 0.0));
        EXPECT_TRUE(bernoulli(engine, 1.0));
    }

    int hits = 0;
    for (int i = 0; i < 100000; ++i) {
        if (bernoulli(engine, 0.25)) {
            ++hits;
        }
    }
    EXPECT_GT(hits, 24000);
    EXPECT_LT(hits, 26000);
}

TEST(RandomDistributionTest, NormalMatchesEmpiricalRule) {
    random_pcg64 engine(334455);
    int within_one = 0;
    int within_two = 0;
    int within_three = 0;
    double sum = 0.0;
    double square_sum = 0.0;
    const int draws = 100000;

    for (int i = 0; i < draws; ++i) {
        const double value = normal(engine, 2.0, 3.0);
        const double offset = value - 2.0;
        const double deviation = (offset < 0.0 ? -offset : offset) / 3.0;
        within_one += deviation < 1.0 ? 1 : 0;
        within_two += deviation < 2.0 ? 1 : 0;
        within_three += deviation < 3.0 ? 1 : 0;
        sum += value;
        square_sum += value * value;
    }

    EXPECT_NEAR(sum / draws, 2.0, 0.08);
    EXPECT_NEAR(square_sum / draws - (sum / draws) * (sum / draws), 9.0, 0.3);
    EXPECT_GT(within_one, 66770);
    EXPECT_LT(within_one, 69770);
    EXPECT_GT(within_two, 93950);
    EXPECT_LT(within_two, 96950);
    EXPECT_GT(within_three, 99230);
}

TEST(RandomDistributionTest, ExponentialMoments) {
    random_pcg64 engine(556677);
    double sum = 0.0;
    const int draws = 50000;

    for (int i = 0; i < draws; ++i) {
        const double value = exponential(engine, 2.5);
        ASSERT_GT(value, 0.0);
        sum += value;
    }
    EXPECT_NEAR(sum / draws, 0.4, 0.015);
}

TEST(RandomDistributionTest, LogUniformIsUniformOnLogScale) {
    random_pcg64 engine(667788);
    int buckets[10] = {0};
    const int draws = 100000;

    for (int i = 0; i < draws; ++i) {
        const double value = log_uniform(engine, 1.0, 1000.0);
        ASSERT_GE(value, 1.0);
        ASSERT_LT(value, 1000.0);

        const double position = static_cast<double>(logarithm_e(static_cast<decimal_t>(value)) / logarithm_e(1000.0));
        const int bucket = static_cast<int>(position * 10.0);
        ASSERT_GE(bucket, 0);
        ASSERT_LT(bucket, 10);
        ++buckets[bucket];
    }
    for (int i = 0; i < 10; ++i) {
        EXPECT_GT(buckets[i], 9400);
        EXPECT_LT(buckets[i], 10600);
    }
}

TEST(RandomDistributionTest, PoissonMatchesSmallMeanProbabilities) {
    random_pcg64 engine(778899);
    const double expected[9] = {0.018316, 0.073263, 0.146525, 0.195367, 0.195367,
                                0.156293, 0.104196, 0.059540, 0.051134};
    int counts[9] = {0};
    const int draws = 100000;

    for (int i = 0; i < draws; ++i) {
        const uint64_t value = poisson(engine, 4.0);
        ++counts[value > 8 ? 8 : static_cast<size_t>(value)];
    }
    for (size_t i = 0; i < 9; ++i) {
        const double expected_count = expected[i] * draws;
        EXPECT_GT(counts[i], expected_count * 0.85) << "bucket " << i;
        EXPECT_LT(counts[i], expected_count * 1.15) << "bucket " << i;
    }
}

TEST(RandomDistributionTest, PoissonMatchesLargeMeanMoments) {
    random_pcg64 engine(889900);
    double sum = 0.0;
    double square_sum = 0.0;
    const int draws = 50000;

    for (int i = 0; i < draws; ++i) {
        const auto value = static_cast<double>(poisson(engine, 250.0));
        sum += value;
        square_sum += value * value;
    }

    const double mean = sum / draws;
    EXPECT_NEAR(mean, 250.0, 5.0);
    EXPECT_NEAR(square_sum / draws - mean * mean, 250.0, 20.0);
    EXPECT_EQ(poisson(engine, 0.0), 0u);
}

TEST(RandomDistributionTest, ReproducibleAndStateless) {
    random_pcg64 first(20240909);
    random_pcg64 second(20240909);

    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(uniform_int(first, 0, 1000), uniform_int(second, 0, 1000));
        EXPECT_DOUBLE_EQ(uniform_real(first), uniform_real(second));
        EXPECT_DOUBLE_EQ(normal(first, 1.0, 2.0), normal(second, 1.0, 2.0));
        EXPECT_DOUBLE_EQ(exponential(first, 1.5), exponential(second, 1.5));
        EXPECT_DOUBLE_EQ(log_uniform(first, 2.0, 8.0), log_uniform(second, 2.0, 8.0));
        EXPECT_EQ(poisson(first, 30.0), poisson(second, 30.0));
    }
}

TEST(RandomDistributionTest, WorksWithStandardLibraryEngine) {
    std::mt19937_64 engine(20240909);
    int counts[10] = {0};

    for (int i = 0; i < 10000; ++i) {
        ++counts[uniform_int(engine, 0, 10)];
    }
    for (int i = 0; i < 10; ++i) {
        EXPECT_GT(counts[i], 800);
        EXPECT_LT(counts[i], 1200);
    }

    const double value = normal(engine, 5.0, 2.0);
    EXPECT_GT(value, -25.0);
    EXPECT_LT(value, 35.0);
}

TEST(RandomDistributionTest, UniformBitsFullWidth) {
    constant_engine engine(~uint64_t(0));
    EXPECT_EQ(uniform_bits(engine, 64), ~uint64_t(0));
}

TEST(RandomDistributionTest, UniformRealEqualBoundsDoNotDraw) {
    constant_engine engine(1ULL << 52);
    EXPECT_DOUBLE_EQ(uniform_real(engine, 3.0, 3.0), 3.0);
    EXPECT_EQ(engine.calls, 0u);
}

TEST(RandomDistributionTest, UniformIntEqualBoundsDoNotDraw) {
    constant_engine engine(0);
    EXPECT_EQ(uniform_int(engine, 7, 7), 7);
    EXPECT_EQ(engine.calls, 0u);
}

TEST(RandomDistributionTest, BernoulliBoundsDoNotDraw) {
    constant_engine engine(0);
    EXPECT_FALSE(bernoulli(engine, 0.0));
    EXPECT_EQ(engine.calls, 0u);
    EXPECT_TRUE(bernoulli(engine, 1.0));
    EXPECT_EQ(engine.calls, 0u);
}

TEST(RandomDistributionTest, BernoulliHalfProbabilityBoundary) {
    constant_engine engine(1ULL << 52);
    EXPECT_FALSE(bernoulli(engine, 0.5));
}

TEST(RandomDistributionTest, NormalRejectsUnitRadius) {
    const uint64_t draws[4] = {0, 1ULL << 52, 6755399441055744ULL, 1ULL << 52};
    sequence_engine engine(draws, 4);
    EXPECT_NE(normal(engine, 0.0, 1.0), 0.0);
}

TEST(RandomDistributionTest, PoissonZeroDoesNotDraw) {
    constant_engine engine(1ULL << 52);
    EXPECT_EQ(poisson(engine, 0.0), 0u);
    EXPECT_EQ(engine.calls, 0u);
}

TEST(RandomDistributionTest, PoissonMeanTenBoundary) {
    constant_engine engine(1ULL << 52);
    EXPECT_EQ(poisson(engine, 10.0), 10u);
}

TEST(RandomDistributionTest, PoissonSmallMeanProductBoundary) {
    constant_engine engine(8993705778855137ULL);
    EXPECT_EQ(poisson(engine, 0.0014992), 0u);
}

TEST(RandomDistributionTest, PoissonLargeMeanKZeroBoundary) {
    const uint64_t draws[4] = {225107825917952ULL, 70368744177664ULL, 1ULL << 52, 1ULL << 52};
    sequence_engine engine(draws, 4);
    EXPECT_EQ(poisson(engine, 10.0), 0u);
}
