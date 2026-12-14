#include <NeForce/core/iterator/ranges/repeat_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(RepeatViewTest, OneElementOwnsItsValueAndCopiesPreservePosition) {
    int seed = 8;
    const auto repeat = ranges::repeat_view{seed, 1};
    seed = 20;
    auto it = repeat.begin();
    ASSERT_NE(it, repeat.end());
    auto previous = it++;
    EXPECT_EQ(*previous, 8);
    EXPECT_EQ(it, repeat.end());
    EXPECT_NE(previous, repeat.end());
}

TEST(RepeatViewTest, ExplicitZeroCountIsImmediatelyExhausted) {
    const auto repeat = ranges::repeat_view{4, 0};
    EXPECT_EQ(repeat.begin(), repeat.end());
}

#endif
