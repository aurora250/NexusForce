#include <NeForce/core/container/bloom_filter.hpp>
#include <NeForce/core/container/set.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class BloomFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(BloomFilterTest, ConstructorWithExpectedInsertionsAndFpp) {
    bloom_filter<int> bf(1000, 0.01);
    EXPECT_GT(bf.bit_size(), 0);
    EXPECT_GT(bf.hash_count(), 0);
    EXPECT_TRUE(bf.empty());
}

TEST_F(BloomFilterTest, ConstructorWithDirectParameters) {
    bloom_filter<int> bf(static_cast<size_t>(10000), static_cast<size_t>(7));
    EXPECT_EQ(bf.bit_size(), 10000);
    EXPECT_EQ(bf.hash_count(), 7);
    EXPECT_TRUE(bf.empty());
}

TEST_F(BloomFilterTest, ConstructorWithZeroExpectedInsertions) {
    EXPECT_THROW(bloom_filter<int>(0, 0.01), value_exception);
}

TEST_F(BloomFilterTest, ConstructorWithInvalidFppZero) { EXPECT_THROW(bloom_filter<int>(1000, 0.0), exception); }

TEST_F(BloomFilterTest, ConstructorWithInvalidFppOne) { EXPECT_THROW(bloom_filter<int>(1000, 1.0), value_exception); }

TEST_F(BloomFilterTest, ConstructorWithInvalidFppNegative) { EXPECT_THROW(bloom_filter<int>(1000, -0.1), exception); }

TEST_F(BloomFilterTest, ConstructorWithInvalidFppGreaterThanOne) {
    EXPECT_THROW(bloom_filter<int>(1000, 1.5), exception);
}

TEST_F(BloomFilterTest, ConstructorWithZeroM) {
    EXPECT_THROW(bloom_filter<int>(static_cast<size_t>(0), static_cast<size_t>(3)), value_exception);
}

TEST_F(BloomFilterTest, ConstructorWithZeroK) {
    EXPECT_THROW(bloom_filter<int>(static_cast<size_t>(1000), static_cast<size_t>(0)), value_exception);
}

TEST_F(BloomFilterTest, InsertAndContains) {
    bloom_filter<int> bf(1000, 0.01);
    bf.insert(42);
    EXPECT_TRUE(bf.contains(42));
}

TEST_F(BloomFilterTest, ContainsNonInsertedElement) {
    bloom_filter<int> bf(1000, 0.01);
    bf.insert(42);
    EXPECT_FALSE(bf.contains(100));
}

TEST_F(BloomFilterTest, MultipleInsertions) {
    bloom_filter<int> bf(10000, 0.001);
    for (int i = 0; i < 100; ++i) {
        bf.insert(i);
    }
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(bf.contains(i));
    }
}

TEST_F(BloomFilterTest, NoFalseNegatives) {
    bloom_filter<int> bf(10000, 0.001);
    for (int i = 0; i < 500; ++i) {
        bf.insert(i);
    }
    for (int i = 0; i < 500; ++i) {
        EXPECT_TRUE(bf.contains(i)) << "False negative for " << i;
    }
}

TEST_F(BloomFilterTest, FalsePositiveRateWithinBounds) {
    const size_t n = 1000;
    bloom_filter<int> bf(n, 0.01);
    for (size_t i = 0; i < n; ++i) {
        bf.insert(static_cast<int>(i));
    }
    const size_t test_count = 10000;
    size_t false_positives = 0;
    for (size_t i = n; i < n + test_count; ++i) {
        if (bf.contains(static_cast<int>(i))) {
            ++false_positives;
        }
    }
    double actual_fpr = static_cast<double>(false_positives) / test_count;
    EXPECT_LT(actual_fpr, 0.05);
}

TEST_F(BloomFilterTest, Empty) {
    bloom_filter<int> bf(1000, 0.01);
    EXPECT_TRUE(bf.empty());
    bf.insert(1);
    EXPECT_FALSE(bf.empty());
}

TEST_F(BloomFilterTest, Clear) {
    bloom_filter<int> bf(1000, 0.01);
    bf.insert(1);
    bf.insert(2);
    bf.insert(3);
    EXPECT_FALSE(bf.empty());
    bf.clear();
    EXPECT_TRUE(bf.empty());
    EXPECT_FALSE(bf.contains(1));
    EXPECT_FALSE(bf.contains(2));
    EXPECT_FALSE(bf.contains(3));
}

TEST_F(BloomFilterTest, BitSize) {
    bloom_filter<int> bf(1000, 0.01);
    EXPECT_GT(bf.bit_size(), 0);
}

TEST_F(BloomFilterTest, HashCount) {
    bloom_filter<int> bf(1000, 0.01);
    EXPECT_GE(bf.hash_count(), 1);
}

TEST_F(BloomFilterTest, Capacity) {
    bloom_filter<int> bf(1000, 0.01);
    size_t cap = bf.capacity();
    EXPECT_GT(cap, 0);
}

TEST_F(BloomFilterTest, ApproximateCount) {
    bloom_filter<int> bf(10000, 0.001);
    for (int i = 0; i < 500; ++i) {
        bf.insert(i);
    }
    size_t approx = bf.approximate_count();
    EXPECT_GT(approx, 0);
    EXPECT_LT(static_cast<double>(abs(static_cast<long>(approx) - 500)) / 500, 0.5);
}

TEST_F(BloomFilterTest, FalsePositiveRateEstimation) {
    bloom_filter<int> bf(10000, 0.001);
    for (int i = 0; i < 500; ++i) {
        bf.insert(i);
    }
    double fpr = bf.false_positive_rate();
    EXPECT_GE(fpr, 0.0);
    EXPECT_LE(fpr, 1.0);
}

TEST_F(BloomFilterTest, Merge) {
    bloom_filter<int> bf1(static_cast<size_t>(1000), static_cast<size_t>(3));
    bloom_filter<int> bf2(static_cast<size_t>(1000), static_cast<size_t>(3));
    bf1.insert(1);
    bf1.insert(2);
    bf2.insert(2);
    bf2.insert(3);
    bf1.merge(bf2);
    EXPECT_TRUE(bf1.contains(1));
    EXPECT_TRUE(bf1.contains(2));
    EXPECT_TRUE(bf1.contains(3));
}

TEST_F(BloomFilterTest, MergeDifferentParameters) {
    bloom_filter<int> bf1(static_cast<size_t>(1000), static_cast<size_t>(3));
    bloom_filter<int> bf2(static_cast<size_t>(2000), static_cast<size_t>(5));
    EXPECT_THROW(bf1.merge(bf2), value_exception);
}

TEST_F(BloomFilterTest, Intersect) {
    bloom_filter<int> bf1(static_cast<size_t>(1000), static_cast<size_t>(3));
    bloom_filter<int> bf2(static_cast<size_t>(1000), static_cast<size_t>(3));
    bf1.insert(1);
    bf1.insert(2);
    bf2.insert(2);
    bf2.insert(3);
    auto bf3 = bf1.intersect(bf2);
    EXPECT_FALSE(bf3.contains(1));
    EXPECT_TRUE(bf3.contains(2));
    EXPECT_FALSE(bf3.contains(3));
}

TEST_F(BloomFilterTest, IntersectDifferentParameters) {
    bloom_filter<int> bf1(static_cast<size_t>(1000), static_cast<size_t>(3));
    bloom_filter<int> bf2(static_cast<size_t>(2000), static_cast<size_t>(5));
    EXPECT_THROW(bf1.intersect(bf2), value_exception);
}

TEST_F(BloomFilterTest, Unite) {
    bloom_filter<int> bf1(static_cast<size_t>(1000), static_cast<size_t>(3));
    bloom_filter<int> bf2(static_cast<size_t>(1000), static_cast<size_t>(3));
    bf1.insert(1);
    bf1.insert(2);
    bf2.insert(2);
    bf2.insert(3);
    auto bf3 = bf1.unite(bf2);
    EXPECT_TRUE(bf3.contains(1));
    EXPECT_TRUE(bf3.contains(2));
    EXPECT_TRUE(bf3.contains(3));
}

TEST_F(BloomFilterTest, UniteDoesNotModifyOriginal) {
    bloom_filter<int> bf1(static_cast<size_t>(1000), static_cast<size_t>(3));
    bloom_filter<int> bf2(static_cast<size_t>(1000), static_cast<size_t>(3));
    bf1.insert(1);
    bf2.insert(2);
    auto bf3 = bf1.unite(bf2);
    EXPECT_TRUE(bf1.contains(1));
    EXPECT_FALSE(bf1.contains(2));
    EXPECT_TRUE(bf2.contains(2));
    EXPECT_FALSE(bf2.contains(1));
    EXPECT_TRUE(bf3.contains(1));
    EXPECT_TRUE(bf3.contains(2));
}

TEST_F(BloomFilterTest, ToBytesAndFromBytes) {
    bloom_filter<int> bf1(static_cast<size_t>(1000), static_cast<size_t>(3));
    bf1.insert(1);
    bf1.insert(2);
    bf1.insert(3);
    auto bytes = bf1.to_bytes();
    bloom_filter<int> bf2(static_cast<size_t>(1000), static_cast<size_t>(3));
    bf2.from_bytes(bytes);
    EXPECT_TRUE(bf2.contains(1));
    EXPECT_TRUE(bf2.contains(2));
    EXPECT_TRUE(bf2.contains(3));
}

TEST_F(BloomFilterTest, FromBytesInsufficientData) {
    bloom_filter<int> bf(static_cast<size_t>(1000000), static_cast<size_t>(3));
    byte_vector bytes(1);
    EXPECT_THROW(bf.from_bytes(bytes), value_exception);
}

TEST_F(BloomFilterTest, CopyConstructor) {
    bloom_filter<int> bf1(1000, 0.01);
    bf1.insert(42);
    bloom_filter<int> bf2(bf1);
    EXPECT_EQ(bf1.bit_size(), bf2.bit_size());
    EXPECT_EQ(bf1.hash_count(), bf2.hash_count());
    EXPECT_TRUE(bf2.contains(42));
}

TEST_F(BloomFilterTest, CopyAssignment) {
    bloom_filter<int> bf1(1000, 0.01);
    bf1.insert(42);
    bloom_filter<int> bf2(2000, 0.1);
    bf2 = bf1;
    EXPECT_EQ(bf2.bit_size(), bf1.bit_size());
    EXPECT_EQ(bf2.hash_count(), bf1.hash_count());
    EXPECT_TRUE(bf2.contains(42));
}

TEST_F(BloomFilterTest, MoveConstructor) {
    bloom_filter<int> bf1(1000, 0.01);
    bf1.insert(42);
    size_t m = bf1.bit_size();
    size_t k = bf1.hash_count();
    bloom_filter<int> bf2(move(bf1));
    EXPECT_EQ(bf2.bit_size(), m);
    EXPECT_EQ(bf2.hash_count(), k);
    EXPECT_TRUE(bf2.contains(42));
}

TEST_F(BloomFilterTest, MoveAssignment) {
    bloom_filter<int> bf1(1000, 0.01);
    bf1.insert(42);
    size_t m = bf1.bit_size();
    size_t k = bf1.hash_count();
    bloom_filter<int> bf2(2000, 0.1);
    bf2 = move(bf1);
    EXPECT_EQ(bf2.bit_size(), m);
    EXPECT_EQ(bf2.hash_count(), k);
    EXPECT_TRUE(bf2.contains(42));
}

TEST_F(BloomFilterTest, StringType) {
    bloom_filter<string> bf(10000, 0.001);
    bf.insert("hello");
    bf.insert("world");
    EXPECT_TRUE(bf.contains("hello"));
    EXPECT_TRUE(bf.contains("world"));
    EXPECT_FALSE(bf.contains("foo"));
}

TEST_F(BloomFilterTest, StringTypeMultipleInsertions) {
    bloom_filter<string> bf(100000, 0.0001);
    set<string> inserted;
    for (int i = 0; i < 1000; ++i) {
        string s = "key_" + to_string(i);
        bf.insert(s);
        inserted.insert(s);
    }
    for (const auto& s: inserted) {
        EXPECT_TRUE(bf.contains(s)) << "False negative for " << s.data();
    }
}

TEST_F(BloomFilterTest, LargeScaleTest) {
    bloom_filter<int> bf(1000000, 0.001);
    const int n = 100000;
    for (int i = 0; i < n; ++i) {
        bf.insert(i);
    }
    for (int i = 0; i < n; ++i) {
        EXPECT_TRUE(bf.contains(i));
    }
}

TEST_F(BloomFilterTest, ClearAndReinsert) {
    bloom_filter<int> bf(1000, 0.01);
    bf.insert(42);
    EXPECT_TRUE(bf.contains(42));
    bf.clear();
    EXPECT_FALSE(bf.contains(42));
    bf.insert(42);
    EXPECT_TRUE(bf.contains(42));
}

TEST_F(BloomFilterTest, VeryLowFpp) {
    bloom_filter<int> bf(1000, 0.0001);
    for (int i = 0; i < 1000; ++i) {
        bf.insert(i);
    }
    const size_t test_count = 10000;
    size_t false_positives = 0;
    for (size_t i = 1000; i < 1000 + test_count; ++i) {
        if (bf.contains(static_cast<int>(i))) {
            ++false_positives;
        }
    }
    double actual_fpr = static_cast<double>(false_positives) / test_count;
    EXPECT_LT(actual_fpr, 0.02);
}

TEST_F(BloomFilterTest, ToBytesRoundTripEmpty) {
    bloom_filter<int> bf1(static_cast<size_t>(1000), static_cast<size_t>(3));
    auto bytes = bf1.to_bytes();
    bloom_filter<int> bf2(static_cast<size_t>(1000), static_cast<size_t>(3));
    bf2.from_bytes(bytes);
    EXPECT_TRUE(bf2.empty());
}

TEST_F(BloomFilterTest, ToBytesRoundTripFull) {
    bloom_filter<int> bf1(static_cast<size_t>(1000), static_cast<size_t>(3));
    for (int i = 0; i < 100; ++i) {
        bf1.insert(i);
    }
    auto bytes = bf1.to_bytes();
    bloom_filter<int> bf2(static_cast<size_t>(1000), static_cast<size_t>(3));
    bf2.from_bytes(bytes);
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(bf2.contains(i));
    }
}

TEST_F(BloomFilterTest, EmptyApproximateCount) {
    bloom_filter<int> bf(10000, 0.01);
    size_t approx = bf.approximate_count();
    EXPECT_EQ(approx, 0);
}

TEST_F(BloomFilterTest, EmptyFalsePositiveRate) {
    bloom_filter<int> bf(10000, 0.01);
    double fpr = bf.false_positive_rate();
    EXPECT_EQ(fpr, 0.0);
}

TEST_F(BloomFilterTest, OptimalParametersCalculation) {
    bloom_filter<int> bf(1000000, 0.01);
    EXPECT_GT(bf.bit_size(), 0);
    EXPECT_GE(bf.hash_count(), 1);
    double fpr = bf.false_positive_rate();
    EXPECT_LT(fpr, 0.01);
}

TEST_F(BloomFilterTest, MergeWithSelf) {
    bloom_filter<int> bf(static_cast<size_t>(1000), static_cast<size_t>(3));
    bf.insert(1);
    auto& result = bf.merge(bf);
    EXPECT_EQ(&result, &bf);
    EXPECT_TRUE(bf.contains(1));
}
