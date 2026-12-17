#include <NeForce/core/numeric/random/secret.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SecretTest, SystemSupported) { EXPECT_TRUE(secret::system_supported()); }

TEST(SecretTest, NextIntMaxBoundary) {
    EXPECT_EQ(secret::next_int(0), 0);
    EXPECT_EQ(secret::next_int(1), 0);
    for (int i = 0; i < 50; ++i) {
        int val = secret::next_int(10);
        EXPECT_GE(val, 0);
        EXPECT_LT(val, 10);
    }
}

TEST(SecretTest, NextIntMinMax) {
    for (int i = 0; i < 50; ++i) {
        int val = secret::next_int(5, 15);
        EXPECT_GE(val, 5);
        EXPECT_LT(val, 15);
    }
    EXPECT_EQ(secret::next_int(15, 5), 15);
    EXPECT_EQ(secret::next_int(3, 3), 3);
}

TEST(SecretTest, NextIntFullRange) {
    for (int i = 0; i < 50; ++i) {
        int val = secret::next_int<int>();
        EXPECT_GE(val, numeric_traits<int>::min());
        EXPECT_LE(val, numeric_traits<int>::max());
    }
    for (int i = 0; i < 50; ++i) {
        unsigned int val = secret::next_int<unsigned int>();
        EXPECT_LE(val, numeric_traits<unsigned int>::max());
    }
    for (int i = 0; i < 50; ++i) {
        short val = secret::next_int<short>();
        EXPECT_GE(val, numeric_traits<short>::min());
        EXPECT_LE(val, numeric_traits<short>::max());
    }
    for (int i = 0; i < 50; ++i) {
        int64_t val = secret::next_int<int64_t>();
        EXPECT_GE(val, numeric_traits<int64_t>::min());
        EXPECT_LE(val, numeric_traits<int64_t>::max());
    }
    for (int i = 0; i < 50; ++i) {
        uint64_t val = secret::next_int<uint64_t>();
        EXPECT_LE(val, numeric_traits<uint64_t>::max());
    }
}

TEST(SecretTest, NextUint64Max) {
    EXPECT_EQ(secret::next_uint64(0), 0u);
    EXPECT_EQ(secret::next_uint64(1), 0u);
    for (int i = 0; i < 50; ++i) {
        uint64_t val = secret::next_uint64(999);
        EXPECT_LT(val, 999u);
    }
}

TEST(SecretTest, NextUint64Full) {
    for (int i = 0; i < 50; ++i) {
        uint64_t val = secret::next_uint64();
        EXPECT_LE(val, numeric_traits<uint64_t>::max());
    }
}

TEST(SecretTest, NextFloat) {
    for (int i = 0; i < 50; ++i) {
        float val = secret::next_float<float>();
        EXPECT_GE(val, 0.0f);
        EXPECT_LE(val, 1.0f);
    }
    for (int i = 0; i < 50; ++i) {
        double val = secret::next_float<double>();
        EXPECT_GE(val, 0.0);
        EXPECT_LE(val, 1.0);
    }
}

TEST(SecretTest, NextFloatMinMax) {
    for (int i = 0; i < 50; ++i) {
        double val = secret::next_float(0.5, 2.5);
        EXPECT_GE(val, 0.5);
        EXPECT_LE(val, 2.5);
    }
    EXPECT_EQ(secret::next_float(2.5, 0.5), 2.5);
    EXPECT_EQ(secret::next_float(7.0, 7.0), 7.0);
}

TEST(SecretTest, NextFloatMax) {
    for (int i = 0; i < 50; ++i) {
        double val = secret::next_float(50.0);
        EXPECT_GE(val, 0.0);
        EXPECT_LE(val, 50.0);
    }
}

TEST(SecretTest, NegativeAndUnitBoundsReturnZero) {
    EXPECT_EQ(secret::next_int(-5), 0);
    const int bounded = secret::next_int(-5, 3);
    EXPECT_GE(bounded, -5);
    EXPECT_LT(bounded, 3);
    EXPECT_EQ(secret::next_int(3, -5), 3);
    EXPECT_EQ(secret::next_int<int64_t>(0), 0);
    for (int i = 0; i < 32; ++i) {
        const auto value = secret::next_int<int8_t>(-10, 10);
        EXPECT_GE(value, -10);
        EXPECT_LT(value, 10);
    }
}

TEST(SecretTest, Uint64MaxBoundNeverReachesBound) {
    for (int i = 0; i < 32; ++i) {
        const uint64_t value = secret::next_uint64(numeric_traits<uint64_t>::max());
        EXPECT_LT(value, numeric_traits<uint64_t>::max());
    }
}

TEST(SecretTest, FloatMinMaxVariantsStayWithinBounds) {
    for (int i = 0; i < 32; ++i) {
        const float value = secret::next_float(1.5f, 4.5f);
        EXPECT_GE(value, 1.5f);
        EXPECT_LE(value, 4.5f);
        const float upper = secret::next_float(2.5f);
        EXPECT_GE(upper, 0.0f);
        EXPECT_LE(upper, 2.5f);
        const double reversed = secret::next_float(8.0, 1.0);
        EXPECT_DOUBLE_EQ(reversed, 8.0);
    }
}
