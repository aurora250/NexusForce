#include <NeForce/core/iterator/ranges/subrange_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(SubrangeViewTest, InteriorSubrangeAliasesSourceAndExcludesEnd) {
    int source[]{1, 2, 3, 4};
    const ranges::subrange_view view(source + 1, source + 3);
    ASSERT_EQ(view.size(), 2);
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    *it++ = 9;
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(it, view.end());
    EXPECT_EQ(source[0], 1);
    EXPECT_EQ(source[1], 9);
    EXPECT_EQ(source[3], 4);
}

TEST(SubrangeViewTest, EmptyAtNonNullPositionPreservesBothIterators) {
    int value = 1;
    const ranges::subrange_view view(&value, &value);
    EXPECT_EQ(view.size(), 0);
    EXPECT_EQ(view.begin(), &value);
    EXPECT_EQ(view.end(), &value);
}

#endif
