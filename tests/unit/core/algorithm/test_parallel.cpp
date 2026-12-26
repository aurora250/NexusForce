#include <NeForce/core/algorithm/parallel.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/container/list.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreParallelAlgorithmTest, EmptyRangesPreserveInitialResultAndSkipCallables) {
    int data[] = {2};
    int calls = 0;
    auto combine = [&calls](int a, int b) {
        ++calls;
        return a + b;
    };
    auto transform = [&calls](int value) {
        ++calls;
        return value * 2;
    };
    int result = 19;
    reduce(data, data, combine, result);
    transform_reduce(data, data, transform, combine, result);
    EXPECT_EQ(result, 19);
    EXPECT_EQ(calls, 0);
}

TEST(CoreParallelAlgorithmTest, ReduceHandlesThresholdAndOddSplitWithIdentity) {
    const int data[] = {-7, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    const auto combine = [](int a, int b) { return a + b; };
    int serial = 22;
    reduce(data, data + 10, combine, serial);
    EXPECT_EQ(serial, 69);
    int parallel = 0;
    reduce(data, data + 11, combine, parallel);
    EXPECT_EQ(parallel, 58);
}

TEST(CoreParallelAlgorithmTest, TransformReduceVisitsEveryListElementExactlyOnce) {
    list<int> values = {-6, -5, -4, -3, -2, -1, 0, 1, 2, 3, 4, 5, 6};
    atomic<int> visits(0);
    int result = 31;
    transform_reduce(
            values.cbegin(), values.cend(),
            [&visits](int value) {
                visits.fetch_add(1, memory_order_relaxed);
                return value * value;
            },
            [](int a, int b) { return a + b; }, result);
    EXPECT_EQ(visits.load(memory_order_relaxed), 13);
    EXPECT_EQ(result, 213);
}

TEST(CoreParallelAlgorithmTest, TransformReduceAtThresholdPreservesSerialFoldOrder) {
    int data[10];
    for (int i = 0; i < 10; ++i) {
        data[i] = i + 1;
    }
    int expected = 0;
    for (int i = 0; i < 10; ++i) {
        expected = expected * 2 + (data[i] + 1);
    }
    int actual = 0;
    transform_reduce(
            data, data + 10, [](int value) { return value + 1; }, [](int left, int right) { return left * 2 + right; },
            actual);
    EXPECT_EQ(actual, expected);
}
