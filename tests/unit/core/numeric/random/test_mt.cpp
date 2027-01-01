#include <NeForce/core/numeric/random/mt.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class RandomMtTest : public ::testing::Test {
protected:
    random_mt default_rng;
    random_mt seeded_rng{12345u};
};

TEST_F(RandomMtTest, SetSeedReproducibility) {
    random_mt rng1;
    rng1.set_seed(5555);
    random_mt rng2(5555);
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rng1.next_int<int>(), rng2.next_int<int>());
    }
}

TEST_F(RandomMtTest, NextIntMaxBoundary) {
    EXPECT_EQ(default_rng.next_int(0), 0);
    EXPECT_EQ(default_rng.next_int(1), 0);
    for (int i = 0; i < 100; ++i) {
        int val = default_rng.next_int(7);
        EXPECT_GE(val, 0);
        EXPECT_LT(val, 7);
    }
}

TEST_F(RandomMtTest, NextIntMinMax) {
    for (int i = 0; i < 100; ++i) {
        int val = default_rng.next_int(10, 30);
        EXPECT_GE(val, 10);
        EXPECT_LT(val, 30);
    }
    EXPECT_EQ(default_rng.next_int(30, 10), 30);
    EXPECT_EQ(default_rng.next_int(5, 5), 5);
}

TEST_F(RandomMtTest, NextIntFullRange) {
    for (int i = 0; i < 100; ++i) {
        int val = default_rng.next_int<int>();
        EXPECT_GE(val, numeric_traits<int>::min());
        EXPECT_LE(val, numeric_traits<int>::max());
    }
    for (int i = 0; i < 100; ++i) {
        unsigned int val = default_rng.next_int<unsigned int>();
        EXPECT_LE(val, numeric_traits<unsigned int>::max());
    }
    for (int i = 0; i < 100; ++i) {
        short val = default_rng.next_int<short>();
        EXPECT_GE(val, numeric_traits<short>::min());
        EXPECT_LE(val, numeric_traits<short>::max());
    }
    for (int i = 0; i < 100; ++i) {
        int64_t val = default_rng.next_int<int64_t>();
        EXPECT_GE(val, numeric_traits<int64_t>::min());
        EXPECT_LE(val, numeric_traits<int64_t>::max());
    }
    for (int i = 0; i < 100; ++i) {
        uint64_t val = default_rng.next_int<uint64_t>();
        EXPECT_LE(val, numeric_traits<uint64_t>::max());
    }
}

TEST_F(RandomMtTest, NextUint64Max) {
    EXPECT_EQ(default_rng.next_uint64(0), 0u);
    EXPECT_EQ(default_rng.next_uint64(1), 0u);
    for (int i = 0; i < 100; ++i) {
        uint64_t val = default_rng.next_uint64(5000);
        EXPECT_LT(val, 5000u);
    }
}

TEST_F(RandomMtTest, NextUint64Full) {
    for (int i = 0; i < 100; ++i) {
        uint64_t val = default_rng.next_uint64();
        EXPECT_LE(val, numeric_traits<uint64_t>::max());
    }
}

TEST_F(RandomMtTest, NextFloat) {
    for (int i = 0; i < 100; ++i) {
        float val = default_rng.next_float<float>();
        EXPECT_GE(val, 0.0f);
        EXPECT_LE(val, 1.0f);
    }
    for (int i = 0; i < 100; ++i) {
        double val = default_rng.next_float<double>();
        EXPECT_GE(val, 0.0);
        EXPECT_LE(val, 1.0);
    }
}

TEST_F(RandomMtTest, NextFloatMinMax) {
    for (int i = 0; i < 100; ++i) {
        double val = default_rng.next_float(2.0, 4.0);
        EXPECT_GE(val, 2.0);
        EXPECT_LE(val, 4.0);
    }
    EXPECT_EQ(default_rng.next_float(4.0, 2.0), 4.0);
    EXPECT_EQ(default_rng.next_float(6.0, 6.0), 6.0);
}

TEST_F(RandomMtTest, NextFloatMax) {
    for (int i = 0; i < 100; ++i) {
        double val = default_rng.next_float(100.0);
        EXPECT_GE(val, 0.0);
        EXPECT_LE(val, 100.0);
    }
}

TEST_F(RandomMtTest, ReproducibilitySameSeed) {
    random_mt rng1(7777);
    random_mt rng2(7777);
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rng1.next_int<int>(), rng2.next_int<int>());
        EXPECT_EQ(rng1.next_uint64(), rng2.next_uint64());
        EXPECT_DOUBLE_EQ(rng1.next_float<double>(), rng2.next_float<double>());
    }
}

TEST_F(RandomMtTest, StandardSeedReferenceVector) {
    random_mt rng(5489u);
    EXPECT_EQ(rng.next_int<uint32_t>(), 3499211612u);
    EXPECT_EQ(rng.next_int<uint32_t>(), 581869302u);
}
