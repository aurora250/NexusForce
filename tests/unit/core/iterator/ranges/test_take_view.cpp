#include <NeForce/core/iterator/ranges/take_view.hpp>
#include <NeForce/core/iterator/ranges/iota_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(TakeViewTest, StopsAtEarlierOfRequestedCountAndNonCommonEnd) {
    for (const int requested: {0, 1, 3, 4}) {
        const auto view = ranges::take_view{ranges::iota_view{-1, 2}, requested};
        vector<int> actual;
        for (const auto value: view) {
            actual.push_back(value);
        }
        const auto size = requested <= 3 ? requested : 3;
        ASSERT_EQ(actual.size(), static_cast<size_t>(size));
        for (int i = 0; i < size; ++i) {
            EXPECT_EQ(actual[i], i - 1);
        }
    }
}

#endif
