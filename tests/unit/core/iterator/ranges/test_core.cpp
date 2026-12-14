#include <NeForce/core/iterator/ranges/core.hpp>
#include <NeForce/core/iterator/ranges/iota_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(RangeCoreTest, ConceptsDistinguishPlainRangesViewsAndNonCommonRanges) {
    static_assert(ranges::Range<vector<int>>);
    static_assert(ranges::Range<const vector<int>>);
    static_assert(ranges::common_range<vector<int>>);
    static_assert(!ranges::View<vector<int>>);
    static_assert(ranges::View<ranges::ref_view<vector<int>>>);
    static_assert(ranges::sized_view<ranges::ref_view<vector<int>>>);
    static_assert(ranges::View<ranges::iota_view<int>>);
    static_assert(!ranges::sized_view<ranges::iota_view<int>>);
    static_assert(!ranges::common_range<ranges::iota_view<int>>);
    static_assert(!ranges::Range<int>);
}

TEST(RangeCoreTest, ConstTraitsPreserveIteratorAndSentinelTypesSeparately) {
    using view = ranges::iota_view<int>;
    using traits = ranges::const_range_traits<view>;
    static_assert(is_same_v<traits::iterator, view::iterator>);
    static_assert(is_same_v<traits::sentinel, view::sentinel>);
    using unavailable = ranges::const_range_traits<int>;
    static_assert(is_same_v<unavailable::iterator, ranges::unavailable_iterator>);
    static_assert(is_same_v<unavailable::sentinel, ranges::unavailable_iterator>);
}

#endif
