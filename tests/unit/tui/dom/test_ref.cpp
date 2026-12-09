#include <NeForce/tui/dom/ref.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiRefTest, OwnsValueByDefault) {
    tui::ref<int> r(42);
    EXPECT_EQ(*r, 42);
}

TEST(TuiRefTest, BorrowsPointer) {
    int x = 99;
    tui::ref<int> r(&x);
    EXPECT_EQ(*r, 99);
    *r = 100;
    EXPECT_EQ(x, 100);
}

TEST(TuiRefTest, AssignThroughRef) {
    int x = 5;
    tui::ref<int> r(&x);
    r = 10;
    EXPECT_EQ(x, 10);
}

TEST(TuiRefTest, HoldsPointerFlag) {
    int x = 0;
    tui::ref<int> owned(1);
    tui::ref<int> borrowed(&x);
    EXPECT_FALSE(owned.holds_pointer());
    EXPECT_TRUE(borrowed.holds_pointer());
}

TEST(TuiRefTest, StringRefFromCStr) {
    string_ref sr("hello");
    EXPECT_EQ(*sr, "hello");
}

TEST(TuiRefTest, ConstRefReadOnly) {
    int x = 7;
    const_ref<int> cr(&x);
    EXPECT_EQ(*cr, 7);
    EXPECT_TRUE(cr.holds_pointer());
}
