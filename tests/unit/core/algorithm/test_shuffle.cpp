#include <NeForce/core/algorithm/shuffle.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreShuffleTest, EmptyAndSingletonNeverAskForRandomness) {
    int values[] = {42};
    int calls = 0;
    auto pick = [&calls](ptrdiff_t) {
        ++calls;
        return 0;
    };
    shuffle(values, values, pick);
    shuffle(values, values + 1, pick);
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(values[0], 42);
}

TEST(CoreShuffleTest, LowestChoiceRotatesOnlySelectedSubrange) {
    int values[] = {90, 1, 2, 3, 4, 99};
    ptrdiff_t expected_bound = 2;
    auto pick = [&expected_bound](ptrdiff_t upper) {
        EXPECT_EQ(upper, expected_bound++);
        return 0;
    };
    shuffle(values + 1, values + 5, pick);
    EXPECT_EQ(expected_bound, 5);
    const int expected[] = {90, 4, 1, 2, 3, 99};
    for (size_t i = 0; i < 6; ++i) {
        EXPECT_EQ(values[i], expected[i]) << i;
    }
}

TEST(CoreShuffleTest, HighestChoicePreservesOrder) {
    int values[] = {0, -1, -1, 3};
    auto pick = [](ptrdiff_t exclusive_upper) { return exclusive_upper - 1; };
    shuffle(values, values + 4, pick);
    EXPECT_EQ(values[0], 0);
    EXPECT_EQ(values[1], -1);
    EXPECT_EQ(values[2], -1);
    EXPECT_EQ(values[3], 3);
}

TEST(CoreShuffleTest, DefaultGeneratorPreservesMultiplicityAndGuards) {
    int values[] = {100, 3, -1, 3, 0, -1, 200};
    shuffle(values + 1, values + 6);
    EXPECT_EQ(values[0], 100);
    EXPECT_EQ(values[6], 200);
    sort(values + 1, values + 6);
    const int expected[] = {-1, -1, 0, 3, 3};
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(values[i + 1], expected[i]) << i;
    }
}

TEST(CoreShuffleTest, DefaultShuffleEmptyAndSingletonAreNoops) {
    int values[] = {7};
    shuffle(values, values);
    shuffle(values, values + 1);
    EXPECT_EQ(values[0], 7);
    int single = 9;
    auto pick = [](ptrdiff_t) { return 0; };
    shuffle(&single, &single + 1, pick);
    EXPECT_EQ(single, 9);
}
