#include <NeForce/tui/dom/spinner.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiSpinnerTest, CharsetFrames) {
    auto s = spinner(0, 1);
    EXPECT_EQ(s.kind(), element::kind::text);
}
