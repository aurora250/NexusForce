#include <NeForce/tui/dom/graph.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiGraphTest, EmptyDataProducesBlankLine) {
    const element el = graph(vector<int>{}, 6, 3);

    EXPECT_EQ(el.kind(), element::kind::text);
    EXPECT_EQ(el.text(), string(6, ' '));
}

TEST(TuiGraphTest, RendersOneRowPerHeightUnit) {
    const element el = graph(vector<int>{1, 2, 3}, 6, 4);

    ASSERT_EQ(el.kind(), element::kind::vbox);
    EXPECT_EQ(el.children().size(), 4U);
}

TEST(TuiGraphTest, ConstantDataDoesNotDivideByZero) {
    const element el = graph(vector<int>{7, 7, 7, 7}, 4, 3);

    ASSERT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 3U);
    // With a clamped range every sample maps to row 0, so only the bottom row is filled.
    EXPECT_NE(el.children()[2].text().find("█"), string::npos);
}

TEST(TuiGraphTest, IntermediateValuesLandOnIntermediateRows) {
    const element el = graph(vector<int>{0, 5, 10}, 3, 5);

    ASSERT_EQ(el.children().size(), 5U);
    EXPECT_EQ(el.children()[2].text(), " ██");
}

TEST(TuiGraphTest, FunctionOverloadUsesProvidedSamples) {
    const element el = graph(
            [](const int width, const int height) {
                ignore = height;
                return vector<int>{0, 0, 0, 0};
            },
            4, 3);

    ASSERT_EQ(el.kind(), element::kind::vbox);
    EXPECT_EQ(el.children().size(), 3U);
    EXPECT_NE(el.children()[2].text().find("█"), string::npos);
}
