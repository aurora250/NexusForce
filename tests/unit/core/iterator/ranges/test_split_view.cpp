#include <NeForce/core/iterator/ranges/split_view.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(SplitViewTest, AdjacentDelimitersPreserveInteriorEmptyGroups) {
    string source("a,,b,,");
    const auto view = ranges::split_view{ranges::all(source), ','};
    vector<string> actual;
    for (const auto token: view) {
        actual.emplace_back(token.begin(), token.end());
    }
    EXPECT_EQ(actual, (vector<string>{"a", "", "b", "", ""}));
}

TEST(SplitViewTest, EmptyInputAndSingleDelimiterHaveDistinctResults) {
    string source;
    auto empty = ranges::split_view{ranges::all(source), ','};
    EXPECT_EQ(empty.begin(), empty.end());
    source = ",";
    const auto view = ranges::split_view{ranges::all(source), ','};
    auto it = view.begin();
    for (int group = 0; group < 2; ++group) {
        ASSERT_NE(it, view.end());
        EXPECT_EQ((*it++).size(), 0u);
    }
    EXPECT_EQ(it, view.end());
}

#endif
