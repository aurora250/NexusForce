#include <NeForce/core/iterator/ranges/scan_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(ScanViewTest, NonCommutativeOperationIncludesSeedAndEveryStep) {
    vector<int> source{1, 2, 3};
    const ranges::scan_view view{ranges::all(source), 10, [](int acc, int value) { return acc - value; }};
    for (int pass = 0; pass < 2; ++pass) {
        vector<int> actual;
        for (const auto value: view) {
            actual.push_back(value);
        }
        EXPECT_EQ(actual, (vector<int>{10, 9, 7, 4}));
    }
}

TEST(ScanViewTest, SingletonDoesNotInvokeOperationUntilIncrement) {
    vector<int> source{6};
    int calls = 0;
    ranges::scan_view view{ranges::all(source), 2, [&calls](int acc, int value) {
                               ++calls;
                               return acc * value;
                           }};
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it, 2);
    EXPECT_EQ(calls, 0);
    ASSERT_NE(++it, view.end());
    EXPECT_EQ(*it, 12);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(++it, view.end());
    EXPECT_EQ(calls, 1);
}

#endif
