#include <NeForce/core/iterator/ranges/join_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(JoinViewTest, SkipsEmptyEdgesAndPreservesInnerElementIdentity) {
    vector<vector<int>> source{{}, {1}, {}, {}, {2, 3}, {}};
    auto view = ranges::join_view{ranges::all(source)};
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    EXPECT_EQ(it.operator->(), &source[1][0]);
    *it++ = 9;
    ASSERT_NE(it, view.end());
    EXPECT_EQ(it.operator->(), &source[4][0]);
    EXPECT_EQ(*it++, 2);
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(it, view.end());
    EXPECT_EQ(source[1][0], 9);
}

#endif
