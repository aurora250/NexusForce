#include <NeForce/core/algorithm/search.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    auto g_less_comp = [](int a, int b) { return a < b; };
    auto g_greater_comp = [](int a, int b) { return a > b; };
    auto g_equal_to = [](int a, int b) { return a == b; };
    auto g_is_even = [](int x) { return x % 2 == 0; };
    auto g_adjacent_equal = [](int a, int b) { return a == b; };
} // namespace


TEST(LowerBoundTest, DefaultComparison) {
    vector<int> v{1, 2, 3, 3, 4, 5};
    auto it = lower_bound(v.begin(), v.end(), 3);
    EXPECT_EQ(it, v.begin() + 2);
    EXPECT_EQ(*it, 3);

    it = lower_bound(v.begin(), v.end(), 0);
    EXPECT_EQ(it, v.begin());

    it = lower_bound(v.begin(), v.end(), 6);
    EXPECT_EQ(it, v.end());

    vector<int> empty;
    EXPECT_EQ(lower_bound(empty.begin(), empty.end(), 1), empty.end());
}

TEST(LowerBoundTest, CustomComparison) {
    vector<int> v{5, 4, 3, 3, 2, 1};
    auto it = lower_bound(v.begin(), v.end(), 3, g_greater_comp);
    EXPECT_EQ(it, v.begin() + 2);
    EXPECT_EQ(*it, 3);
}

TEST(UpperBoundTest, DefaultComparison) {
    vector<int> v{1, 2, 3, 3, 4, 5};
    auto it = upper_bound(v.begin(), v.end(), 3);
    EXPECT_EQ(it, v.begin() + 4);

    it = upper_bound(v.begin(), v.end(), 0);
    EXPECT_EQ(it, v.begin());

    it = upper_bound(v.begin(), v.end(), 6);
    EXPECT_EQ(it, v.end());

    vector<int> empty;
    EXPECT_EQ(upper_bound(empty.begin(), empty.end(), 1), empty.end());
}

TEST(UpperBoundTest, CustomComparison) {
    vector<int> v{5, 4, 3, 3, 2, 1};
    const auto it = upper_bound(v.begin(), v.end(), 3, g_greater_comp);
    EXPECT_EQ(it, v.begin() + 4);
}

TEST(UpperBoundTest, LessComparison) {
    vector<int> v{1, 2, 3, 3, 4, 5};
    auto it = upper_bound(v.begin(), v.end(), 3, g_less_comp);
    EXPECT_EQ(it, v.begin() + 4);
    EXPECT_EQ(*it, 4);
}

TEST(BinarySearchTest, Default) {
    vector<int> v{1, 2, 3, 4, 5};
    EXPECT_TRUE(binary_search(v.begin(), v.end(), 3));
    EXPECT_FALSE(binary_search(v.begin(), v.end(), 6));
    EXPECT_FALSE(binary_search(v.begin(), v.begin(), 0));
}

TEST(BinarySearchTest, CustomComparison) {
    vector<int> v{5, 4, 3, 2, 1};
    EXPECT_TRUE(binary_search(v.begin(), v.end(), 3, g_greater_comp));
    EXPECT_FALSE(binary_search(v.begin(), v.end(), 6, g_greater_comp));
}

TEST(IncludesTest, Default) {
    vector<int> v1{1, 2, 3, 4, 5, 6};
    vector<int> v2{2, 3, 5};
    EXPECT_TRUE(includes(v1.begin(), v1.end(), v2.begin(), v2.end()));

    vector<int> v3{2, 3, 7};
    EXPECT_FALSE(includes(v1.begin(), v1.end(), v3.begin(), v3.end()));

    EXPECT_TRUE(includes(v1.begin(), v1.end(), v2.begin(), v2.begin()));

    vector<int> empty;
    EXPECT_FALSE(includes(empty.begin(), empty.end(), v2.begin(), v2.end()));
    EXPECT_TRUE(includes(v1.begin(), v1.end(), empty.begin(), empty.end()));
}

TEST(IncludesTest, CustomComparison) {
    vector<int> v1{6, 5, 4, 3, 2, 1};
    vector<int> v2{5, 3, 1};
    EXPECT_TRUE(includes(v1.begin(), v1.end(), v2.begin(), v2.end(), g_greater_comp));

    vector<int> v3{5, 4};
    EXPECT_TRUE(includes(v1.begin(), v1.end(), v3.begin(), v3.end(), g_greater_comp));
}

TEST(AllOfTest, Basic) {
    vector<int> v{2, 4, 6, 8};
    EXPECT_TRUE(all_of(v.begin(), v.end(), g_is_even));
    v.push_back(9);
    EXPECT_FALSE(all_of(v.begin(), v.end(), g_is_even));
    vector<int> empty;
    EXPECT_TRUE(all_of(empty.begin(), empty.end(), g_is_even));
}

TEST(AnyOfTest, Basic) {
    vector<int> v{1, 3, 5, 8};
    EXPECT_TRUE(any_of(v.begin(), v.end(), g_is_even));
    v.assign({1, 3, 5});
    EXPECT_FALSE(any_of(v.begin(), v.end(), g_is_even));
    vector<int> empty;
    EXPECT_FALSE(any_of(empty.begin(), empty.end(), g_is_even));
}

TEST(NoneOfTest, Basic) {
    vector<int> v{1, 3, 5, 7};
    EXPECT_TRUE(none_of(v.begin(), v.end(), g_is_even));
    v.push_back(10);
    EXPECT_FALSE(none_of(v.begin(), v.end(), g_is_even));
    vector<int> empty;
    EXPECT_TRUE(none_of(empty.begin(), empty.end(), g_is_even));
}

TEST(AdjacentFindTest, Default) {
    vector<int> v{1, 2, 2, 3, 4};
    auto it = adjacent_find(v.begin(), v.end());
    EXPECT_EQ(it, v.begin() + 1);
    EXPECT_EQ(*it, 2);

    vector<int> v2{1, 2, 3};
    EXPECT_EQ(adjacent_find(v2.begin(), v2.end()), v2.end());

    vector<int> empty;
    EXPECT_EQ(adjacent_find(empty.begin(), empty.end()), empty.end());
}

TEST(AdjacentFindTest, CustomPredicate) {
    vector<int> v{5, 4, 4, 2, 1};
    auto it = adjacent_find(v.begin(), v.end(), g_adjacent_equal);
    EXPECT_EQ(it, v.begin() + 1);
    EXPECT_EQ(*it, 4);
}

TEST(CountIfTest, WithValueAndPredicate) {
    vector<int> v{1, 2, 3, 2, 2, 4};
    auto n = count_if(v.begin(), v.end(), 2, g_equal_to);
    EXPECT_EQ(n, 3);

    n = count_if(v.begin(), v.end(), 5, g_equal_to);
    EXPECT_EQ(n, 0);

    vector<int> empty;
    EXPECT_EQ(count_if(empty.begin(), empty.end(), 1, g_equal_to), 0);
}

TEST(CountIfTest, WithPredicateOnly) {
    vector<int> v{2, 4, 6, 8, 9};
    auto n = count_if(v.begin(), v.end(), g_is_even);
    EXPECT_EQ(n, 4);

    n = count_if(v.begin(), v.end(), [](int x) { return x > 10; });
    EXPECT_EQ(n, 0);
}

TEST(CountTest, Basic) {
    vector<int> v{1, 2, 3, 2, 2, 4};
    EXPECT_EQ(count(v.begin(), v.end(), 2), 3);
    EXPECT_EQ(count(v.begin(), v.end(), 5), 0);
    vector<int> empty;
    EXPECT_EQ(count(empty.begin(), empty.end(), 0), 0);
}

TEST(FindTest, Basic) {
    vector<int> v{1, 2, 3, 4, 5};
    auto it = find(v.begin(), v.end(), 3);
    EXPECT_EQ(it, v.begin() + 2);
    EXPECT_EQ(find(v.begin(), v.end(), 6), v.end());
    vector<int> empty;
    EXPECT_EQ(find(empty.begin(), empty.end(), 0), empty.end());
}

TEST(FindIfTest, Basic) {
    vector<int> v{1, 3, 5, 6, 7};
    auto it = find_if(v.begin(), v.end(), g_is_even);
    EXPECT_EQ(it, v.begin() + 3);
    EXPECT_EQ(find_if(v.begin(), v.end(), [](int x) { return x > 10; }), v.end());
}

TEST(FindIfNotTest, Basic) {
    vector<int> v{2, 4, 6, 7, 8};
    auto it = find_if_not(v.begin(), v.end(), g_is_even);
    EXPECT_EQ(it, v.begin() + 3);
    EXPECT_EQ(find_if_not(v.begin(), v.end(), [](int x) { return x < 10; }), v.end());
}

TEST(SearchTest, Default) {
    vector<int> v{1, 2, 3, 4, 5, 6};
    vector<int> sub{3, 4};
    auto it = search(v.begin(), v.end(), sub.begin(), sub.end());
    EXPECT_EQ(it, v.begin() + 2);

    sub = {3, 5};
    EXPECT_EQ(search(v.begin(), v.end(), sub.begin(), sub.end()), v.end());

    sub.clear();
    EXPECT_EQ(search(v.begin(), v.end(), sub.begin(), sub.end()), v.begin());

    vector<int> empty;
    EXPECT_EQ(search(empty.begin(), empty.end(), sub.begin(), sub.end()), empty.end());

    sub = {1, 2, 3, 4, 5, 6, 7};
    EXPECT_EQ(search(v.begin(), v.end(), sub.begin(), sub.end()), v.end());
}

TEST(SearchTest, CustomPredicate) {
    vector<int> v{1, 2, 3, 4, 5};
    vector<int> sub{3, 4};
    auto it = search(v.begin(), v.end(), sub.begin(), sub.end(), g_equal_to);
    EXPECT_EQ(it, v.begin() + 2);

    it = search(v.begin(), v.end(), sub.begin(), sub.end(), [](int a, int b) { return a == b; });
    EXPECT_EQ(it, v.begin() + 2);
}

TEST(SearchNTest, Default) {
    vector<int> v{1, 2, 2, 2, 3, 4};
    auto it = search_n(v.begin(), v.end(), 3, 2);
    EXPECT_EQ(it, v.begin() + 1);

    it = search_n(v.begin(), v.end(), 4, 2);
    EXPECT_EQ(it, v.end());

    it = search_n(v.begin(), v.end(), 1, 3);
    EXPECT_EQ(it, v.begin() + 4);

    vector<int> empty;
    EXPECT_EQ(search_n(empty.begin(), empty.end(), 1, 2), empty.end());
}

TEST(SearchNTest, CustomPredicate) {
    vector<int> v{5, 4, 4, 4, 3, 2};
    auto it = search_n(v.begin(), v.end(), 3, 4, g_equal_to);
    EXPECT_EQ(it, v.begin() + 1);

    it = search_n(v.begin(), v.end(), 2, 3, g_equal_to);
    EXPECT_EQ(it, v.end());
}

TEST(FindEndTest, VectorRandomAccess) {
    vector<int> v{1, 2, 3, 1, 2, 3};
    vector<int> sub{1, 2};
    auto it = find_end(v.begin(), v.end(), sub.begin(), sub.end());
    EXPECT_EQ(it, v.begin() + 3);

    sub = {3, 3};
    EXPECT_EQ(find_end(v.begin(), v.end(), sub.begin(), sub.end()), v.end());

    sub.clear();
    EXPECT_EQ(find_end(v.begin(), v.end(), sub.begin(), sub.end()), v.end());
}

TEST(FindEndTest, Empty) {
    vector<int> empty;
    vector<int> sub{1};
    EXPECT_EQ(find_end(empty.begin(), empty.end(), sub.begin(), sub.end()), empty.end());
}

TEST(FindFirstOfTest, Default) {
    vector<int> v{1, 2, 3, 4, 5};
    vector<int> pool{5, 3, 9};
    auto it = find_first_of(v.begin(), v.end(), pool.begin(), pool.end());
    EXPECT_EQ(it, v.begin() + 2);

    pool = {9, 10};
    EXPECT_EQ(find_first_of(v.begin(), v.end(), pool.begin(), pool.end()), v.end());

    pool.clear();
    EXPECT_EQ(find_first_of(v.begin(), v.end(), pool.begin(), pool.end()), v.end());
}

TEST(FindFirstOfTest, CustomPredicate) {
    vector<int> v{10, 20, 30, 40};
    vector<int> pool{30, 50};
    auto it = find_first_of(v.begin(), v.end(), pool.begin(), pool.end(), g_equal_to);
    EXPECT_EQ(it, v.begin() + 2);

    it = find_first_of(v.begin(), v.end(), pool.begin(), pool.end(), [](int a, int b) { return a % b == 0; });
    EXPECT_EQ(it, v.begin() + 2);
}

TEST(BinarySearchTest, MissingValuesOnBothSides) {
    vector<int> v{2, 4, 6, 8};
    EXPECT_FALSE(binary_search(v.begin(), v.end(), 1));
    EXPECT_FALSE(binary_search(v.begin(), v.end(), 9));
    EXPECT_FALSE(binary_search(v.begin(), v.end(), 5));
    EXPECT_TRUE(binary_search(v.begin(), v.end(), 2));
    EXPECT_TRUE(binary_search(v.begin(), v.end(), 8));
    EXPECT_FALSE(binary_search(v.begin(), v.end(), 1, greater<>{}));
    EXPECT_FALSE(binary_search(v.begin(), v.end(), 9, greater<>{}));
    vector<int> empty;
    EXPECT_FALSE(binary_search(empty.begin(), empty.end(), 1));
}

TEST(IncludesTest, SubsequenceElementSmallerThanCurrentMainReturnsFalse) {
    vector<int> main_values{2, 4, 6};
    vector<int> smaller{1, 3};
    EXPECT_FALSE(includes(main_values.begin(), main_values.end(), smaller.begin(), smaller.end()));
    vector<int> trailing{2, 4, 6, 8};
    EXPECT_TRUE(includes(main_values.begin(), main_values.end(), trailing.begin(), trailing.end() - 1));
    EXPECT_FALSE(includes(main_values.begin(), main_values.end(), trailing.begin(), trailing.end()));
}

TEST(SearchNTest, ZeroCountAndRestartAfterPartialRun) {
    vector<int> v{1, 2, 1, 1, 3, 1, 1, 1};
    EXPECT_EQ(search_n(v.begin(), v.end(), 0, 1), v.begin());
    EXPECT_EQ(search_n(v.begin(), v.end(), 0, 1, g_equal_to), v.begin());
    EXPECT_EQ(search_n(v.begin(), v.end(), 2, 1), v.begin() + 2);
    EXPECT_EQ(search_n(v.begin(), v.end(), 3, 1), v.begin() + 5);
    EXPECT_EQ(search_n(v.begin(), v.end(), 2, 1, g_equal_to), v.begin() + 2);
    EXPECT_EQ(search_n(v.begin(), v.end(), 4, 1, g_equal_to), v.end());
    EXPECT_EQ(search_n(v.begin(), v.end(), 2, 9, g_equal_to), v.end());
    vector<int> none{2, 3, 4};
    EXPECT_EQ(search_n(none.begin(), none.end(), 2, 1, g_equal_to), none.end());
}

TEST(AdjacentFindTest, PredicateFalseThroughWholeRangeThenMatchAtEnd) {
    vector<int> v{10, 20, 30, 40};
    auto adjacent = [](int left, int right) { return right - left == 10; };
    EXPECT_EQ(adjacent_find(v.begin(), v.end(), adjacent), v.begin());
    vector<int> no_match{1, 3, 6, 10};
    EXPECT_EQ(adjacent_find(no_match.begin(), no_match.end(), adjacent), no_match.end());
    vector<int> single{7};
    EXPECT_EQ(adjacent_find(single.begin(), single.end(), adjacent), single.end());
    vector<int> empty;
    EXPECT_EQ(adjacent_find(empty.begin(), empty.end(), adjacent), empty.end());
}

TEST(SearchTest, EqualLengthRangeMatchesFirstElement) {
    vector<int> haystack{4, 7, 9, 11};
    vector<int> same_length{7, 9, 11, 4};
    vector<int> matching_prefix{4, 7, 9, 11};
    EXPECT_EQ(search(haystack.begin(), haystack.end(), same_length.begin(), same_length.end()), haystack.end());
    EXPECT_EQ(search(haystack.begin(), haystack.end(), matching_prefix.begin(), matching_prefix.end()),
              haystack.begin());
    vector<int> empty;
    EXPECT_EQ(search(empty.begin(), empty.end(), empty.begin(), empty.end()), empty.begin());
}
