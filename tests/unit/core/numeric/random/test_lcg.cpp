#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/numeric/random/lcg.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class RandomLcdTest : public ::testing::Test {
protected:
    random_lcd default_rng;
    random_lcd seeded_rng{12345u};
};

TEST_F(RandomLcdTest, NextIntMaxBoundary) {
    EXPECT_EQ(default_rng.next_int(0), 0);
    EXPECT_EQ(default_rng.next_int(1), 0);
    EXPECT_EQ(default_rng.next_int(-5), 0);
    for (int i = 0; i < 100; ++i) {
        int val = default_rng.next_int(5);
        EXPECT_GE(val, 0);
        EXPECT_LT(val, 5);
    }
}

TEST_F(RandomLcdTest, NextIntMinMax) {
    for (int i = 0; i < 100; ++i) {
        int val = default_rng.next_int(10, 20);
        EXPECT_GE(val, 10);
        EXPECT_LT(val, 20);
    }
    EXPECT_EQ(default_rng.next_int(20, 10), 20);
    EXPECT_EQ(default_rng.next_int(5, 5), 5);
}

TEST_F(RandomLcdTest, NextIntFullRange) {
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

TEST_F(RandomLcdTest, NextUint64Max) {
    EXPECT_EQ(default_rng.next_uint64(0), 0u);
    EXPECT_EQ(default_rng.next_uint64(1), 0u);
    for (int i = 0; i < 100; ++i) {
        uint64_t val = default_rng.next_uint64(1000);
        EXPECT_LT(val, 1000u);
    }
}

TEST_F(RandomLcdTest, NextUint64Full) {
    for (int i = 0; i < 100; ++i) {
        uint64_t val = default_rng.next_uint64();
        EXPECT_LE(val, numeric_traits<uint64_t>::max());
    }
}

TEST_F(RandomLcdTest, NextFloat) {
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

TEST_F(RandomLcdTest, NextFloatMinMax) {
    for (int i = 0; i < 100; ++i) {
        double val = default_rng.next_float(1.5, 3.5);
        EXPECT_GE(val, 1.5);
        EXPECT_LE(val, 3.5);
    }
    EXPECT_EQ(default_rng.next_float(3.0, 1.0), 3.0);
    EXPECT_EQ(default_rng.next_float(5.0, 5.0), 5.0);
}

TEST_F(RandomLcdTest, NextFloatMax) {
    for (int i = 0; i < 100; ++i) {
        double val = default_rng.next_float(10.0);
        EXPECT_GE(val, 0.0);
        EXPECT_LE(val, 10.0);
    }
}

TEST_F(RandomLcdTest, Reproducibility) {
    random_lcd rng1(9999);
    random_lcd rng2(9999);
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rng1.next_int<int>(), rng2.next_int<int>());
        EXPECT_EQ(rng1.next_uint64(), rng2.next_uint64());
        EXPECT_DOUBLE_EQ(rng1.next_float<double>(), rng2.next_float<double>());
    }
}

TEST_F(RandomLcdTest, DifferentSeedsDiverge) {
    random_lcd rng1(1111);
    random_lcd rng2(2222);
    vector<int> seq1;
    vector<int> seq2;
    for (int i = 0; i < 20; ++i) {
        seq1.push_back(rng1.next_int<int>());
        seq2.push_back(rng2.next_int<int>());
    }
    bool identical = true;
    for (size_t i = 0; i < seq1.size(); ++i) {
        if (seq1[i] != seq2[i]) {
            identical = false;
            break;
        }
    }
    EXPECT_FALSE(identical);
}
