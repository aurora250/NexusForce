#include <NeForce/core/algorithm/compare.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(Equal, Basic) {
    vector<int> a{1, 2, 3};
    vector<int> b{1, 2, 3};
    EXPECT_TRUE(equal(a.begin(), a.end(), b.begin()));
}

TEST(Equal, DifferentValues) {
    vector<int> a{1, 2, 3};
    vector<int> b{1, 2, 4};
    EXPECT_FALSE(equal(a.begin(), a.end(), b.begin()));
}

TEST(Equal, DifferentLengthFirstShorter) {
    vector<int> a{1, 2};
    vector<int> b{1, 2, 3};
    EXPECT_TRUE(equal(a.begin(), a.end(), b.begin()));
}

TEST(Equal, Empty) {
    vector<int> a;
    vector<int> b{1, 2, 3};
    EXPECT_TRUE(equal(a.begin(), a.end(), b.begin()));
}

TEST(Equal, CustomPredicate) {
    vector<string> a{"abc", "def"};
    vector<string> b{"ABC", "DEF"};
    auto iequal = [](const string& x, const string& y) {
        return equal(x.begin(), x.end(), y.begin(),
                     [](char cx, char cy) { return to_lowercase(cx) == to_lowercase(cy); });
    };
    EXPECT_TRUE(equal(a.begin(), a.end(), b.begin(), iequal));
}

TEST(EqualRange, Found) {
    vector<int> v{1, 2, 2, 3, 4};
    auto p = equal_range(v.begin(), v.end(), 2);
    EXPECT_EQ(p.first - v.begin(), 1);
    EXPECT_EQ(p.second - v.begin(), 3);
}

TEST(EqualRange, NotFound) {
    vector<int> v{1, 2, 2, 3, 4};
    auto p = equal_range(v.begin(), v.end(), 5);
    EXPECT_EQ(p.first, p.second);
    EXPECT_EQ(p.first - v.begin(), 5);
}

TEST(EqualRange, MultipleEqualElements) {
    vector<int> v{0, 0, 0, 1, 1, 2};
    auto p = equal_range(v.begin(), v.end(), 1);
    EXPECT_EQ(p.first - v.begin(), 3);
    EXPECT_EQ(p.second - v.begin(), 5);
}

TEST(EqualRange, EmptyRange) {
    vector<int> v;
    auto p = equal_range(v.begin(), v.end(), 10);
    EXPECT_EQ(p.first, v.begin());
    EXPECT_EQ(p.second, v.begin());
}

TEST(EqualRange, CustomCompare) {
    vector<int> v{5, 4, 4, 3, 2, 1};
    auto p = equal_range(v.begin(), v.end(), 4, greater<>{});
    EXPECT_EQ(p.first - v.begin(), 1);
    EXPECT_EQ(p.second - v.begin(), 3);
}

TEST(MinValue, Basic) {
    int a = 3, b = 5;
    EXPECT_EQ(&min(a, b), &a);
    EXPECT_EQ(min(7, 2), 2);
}

TEST(MinValue, Equal) {
    int a = 4, b = 4;
    EXPECT_EQ(&min(a, b), &a);
}

TEST(MinValue, CustomCompare) {
    auto abs_less = [](int x, int y) { return abs(x) < abs(y); };
    int a = -10, b = 5;
    EXPECT_EQ(&min(a, b, abs_less), &b);
}

TEST(Median, Basic) {
    EXPECT_EQ(median(1, 2, 3), 2);
    EXPECT_EQ(median(3, 2, 1), 2);
    EXPECT_EQ(median(1, 3, 2), 2);
}

TEST(Median, EqualValues) {
    EXPECT_EQ(median(2, 2, 2), 2);
    EXPECT_EQ(median(1, 2, 2), 2);
    EXPECT_EQ(median(2, 1, 2), 2);
    EXPECT_EQ(median(2, 2, 1), 2);
}

TEST(Median, CustomCompare) {
    auto abs_less = [](int x, int y) { return abs(x) < abs(y); };
    EXPECT_EQ(median(-5, 1, -10, abs_less), -5);
    EXPECT_EQ(median(10, -1, 5, abs_less), 5);
}

TEST(MaxElement, Basic) {
    vector<int> v{1, 3, 2, 5, 4};
    auto it = max_element(v.begin(), v.end());
    EXPECT_EQ(*it, 5);
    EXPECT_EQ(it - v.begin(), 3);
}

TEST(MaxElement, MultipleMax) {
    vector<int> v{1, 5, 2, 5, 4};
    auto it = max_element(v.begin(), v.end());
    EXPECT_EQ(*it, 5);
    EXPECT_EQ(it - v.begin(), 1);
}

TEST(MaxElement, Empty) {
    vector<int> v;
    auto it = max_element(v.begin(), v.end());
    EXPECT_EQ(it, v.end());
}

TEST(MaxElement, CustomCompare) {
    auto abs_less = [](int x, int y) { return abs(x) < abs(y); };
    vector<int> v{1, -3, 2, -4, 5};
    auto it = max_element(v.begin(), v.end(), abs_less);
    EXPECT_EQ(*it, 5);
}

TEST(MaxElement, NonContiguousIterator) {
    list<int> v{1, 3, 2};
    auto it = max_element(v.begin(), v.end());
    EXPECT_EQ(*it, 3);
}

TEST(MinElement, Basic) {
    vector<int> v{3, 1, 2, 5, 4};
    auto it = min_element(v.begin(), v.end());
    EXPECT_EQ(*it, 1);
    EXPECT_EQ(it - v.begin(), 1);
}

TEST(MinElement, MultipleMin) {
    vector<int> v{3, 1, 2, 1, 4};
    auto it = min_element(v.begin(), v.end());
    EXPECT_EQ(*it, 1);
    EXPECT_EQ(it - v.begin(), 1);
}

TEST(MinElement, Empty) {
    vector<int> v;
    auto it = min_element(v.begin(), v.end());
    EXPECT_EQ(it, v.end());
}

TEST(MinElement, CustomCompare) {
    auto abs_less = [](int x, int y) { return abs(x) < abs(y); };
    vector<int> v{5, -1, 3, -2, 4};
    auto it = min_element(v.begin(), v.end(), abs_less);
    EXPECT_EQ(*it, -1);
}

TEST(MinMaxElement, Basic) {
    vector<int> v{3, 1, 2, 5, 4};
    auto p = minmax_element(v.begin(), v.end());
    EXPECT_EQ(*p.first, 1);
    EXPECT_EQ(*p.second, 5);
    EXPECT_EQ(p.first - v.begin(), 1);
    EXPECT_EQ(p.second - v.begin(), 3);
}

TEST(MinMaxElement, SingleElement) {
    vector<int> v{7};
    auto p = minmax_element(v.begin(), v.end());
    EXPECT_EQ(p.first, v.begin());
    EXPECT_EQ(p.second, v.begin());
    EXPECT_EQ(*p.first, 7);
}

TEST(MinMaxElement, Empty) {
    vector<int> v;
    auto p = minmax_element(v.begin(), v.end());
    EXPECT_EQ(p.first, v.end());
    EXPECT_EQ(p.second, v.end());
}

TEST(MinMaxElement, EvenCount) {
    vector<int> v{4, 2, 6, 1};
    auto p = minmax_element(v.begin(), v.end());
    EXPECT_EQ(*p.first, 1);
    EXPECT_EQ(*p.second, 6);
}

TEST(MinMaxElement, OddCount) {
    vector<int> v{4, 2, 6, 1, 5};
    auto p = minmax_element(v.begin(), v.end());
    EXPECT_EQ(*p.first, 1);
    EXPECT_EQ(*p.second, 6);
}

TEST(MinMaxElement, CustomCompare) {
    auto abs_less = [](int x, int y) { return abs(x) < abs(y); };
    vector<int> v{-4, 2, -6, 1, 5};
    auto p = minmax_element(v.begin(), v.end(), abs_less);
    EXPECT_EQ(*p.first, 1);
    EXPECT_EQ(*p.second, -6);
}

TEST(Clamp, Inside) { EXPECT_EQ(clamp(5, 1, 10), 5); }

TEST(Clamp, Below) {
    int value = 0;
    const int& result = clamp(value, 1, 10);
    EXPECT_EQ(result, 1);
    int low = 1, high = 10;
    EXPECT_EQ(clamp(value, low, high), low);
}

TEST(Clamp, Above) {
    int value = 20;
    int low = 1, high = 10;
    const int result = clamp(value, low, high);
    EXPECT_EQ(result, 10);
    EXPECT_EQ(result, high);
}

TEST(Clamp, AtLowerBound) {
    int value = 1, low = 1, high = 10;
    const int& result = clamp(value, low, high);
    EXPECT_EQ(result, 1);
    EXPECT_EQ(result, value);
}

TEST(Clamp, AtUpperBound) {
    int value = 10, low = 1, high = 10;
    const int& result = clamp(value, low, high);
    EXPECT_EQ(result, 10);
    EXPECT_EQ(result, value);
}

TEST(Clamp, CustomCompare) {
    auto comp = less<int>{};
    int value = 15, low = 10, high = 20;
    const int& result = clamp(value, low, high, comp);
    EXPECT_EQ(result, 15);
    EXPECT_EQ(result, value);
}

TEST(LexicographicalCompare, FirstIsPrefix) {
    vector<int> a{1, 2};
    vector<int> b{1, 2, 3};
    EXPECT_TRUE(lexicographical_compare(a.begin(), a.end(), b.begin(), b.end()));
}

TEST(LexicographicalCompare, SecondIsPrefix) {
    vector<int> a{1, 2, 3};
    vector<int> b{1, 2};
    EXPECT_FALSE(lexicographical_compare(a.begin(), a.end(), b.begin(), b.end()));
}

TEST(LexicographicalCompare, FirstLessAtPosition) {
    vector<int> a{1, 2, 3};
    vector<int> b{1, 3, 0};
    EXPECT_TRUE(lexicographical_compare(a.begin(), a.end(), b.begin(), b.end()));
}

TEST(LexicographicalCompare, SecondLessAtPosition) {
    vector<int> a{1, 3, 0};
    vector<int> b{1, 2, 3};
    EXPECT_FALSE(lexicographical_compare(a.begin(), a.end(), b.begin(), b.end()));
}

TEST(LexicographicalCompare, Equal) {
    vector<int> a{1, 2, 3};
    vector<int> b{1, 2, 3};
    EXPECT_FALSE(lexicographical_compare(a.begin(), a.end(), b.begin(), b.end()));
}

TEST(LexicographicalCompare, CustomCompare) {
    auto comp = [](char a, char b) { return to_lowercase(a) < to_lowercase(b); };
    string a = "apple";
    string b = "Banana";
    EXPECT_TRUE(lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), comp));
}

TEST(Mismatch, AllMatch) {
    vector<int> a{1, 2, 3};
    vector<int> b{1, 2, 3, 4};
    auto p = mismatch(a.begin(), a.end(), b.begin());
    EXPECT_EQ(p.first, a.end());
    EXPECT_EQ(*p.second, 4);
    EXPECT_EQ(p.second - b.begin(), 3);
}

TEST(Mismatch, FirstMismatch) {
    vector<int> a{1, 2, 4};
    vector<int> b{1, 2, 3};
    auto p = mismatch(a.begin(), a.end(), b.begin());
    EXPECT_EQ(*p.first, 4);
    EXPECT_EQ(*p.second, 3);
}

TEST(Mismatch, Empty) {
    vector<int> a;
    vector<int> b{1, 2};
    auto p = mismatch(a.begin(), a.end(), b.begin());
    EXPECT_EQ(p.first, a.end());
    EXPECT_EQ(p.second, b.begin());
}

TEST(Mismatch, CustomPredicate) {
    auto iequal = [](const string& x, const string& y) {
        return x.size() == y.size() && equal(x.begin(), x.end(), y.begin(),
                                             [](char cx, char cy) { return to_lowercase(cx) == to_lowercase(cy); });
    };
    vector<string> a{"abc", "def", "Ghi"};
    vector<string> b{"ABC", "DEF", "ghi"};
    auto p = mismatch(a.begin(), a.end(), b.begin(), iequal);
    EXPECT_EQ(p.first, a.end());
    EXPECT_EQ(p.second, b.begin() + 3);
}

TEST(MaxValue, Basic) {
    int a = 3, b = 5;
    EXPECT_EQ(&max(a, b), &b);
    EXPECT_EQ(max(7, 2), 7);
}

TEST(MaxValue, Equal) {
    int a = 4, b = 4;
    EXPECT_EQ(&max(a, b), &a);
}

TEST(MaxValue, CustomCompare) {
    auto abs_less = [](int x, int y) { return abs(x) < abs(y); };
    int a = -10, b = 5;
    EXPECT_EQ(&max(a, b, abs_less), &a);
}

TEST(MaxInitializerList, Basic) {
    auto result = max({1, 3, 2, 5, 4});
    EXPECT_EQ(result, 5);
}

TEST(MaxInitializerList, SingleElement) {
    auto result = max({42});
    EXPECT_EQ(result, 42);
}

TEST(MinInitializerList, Basic) {
    auto result = min({3, 1, 2, 5, 4});
    EXPECT_EQ(result, 1);
}

TEST(MinInitializerList, SingleElement) {
    auto result = min({42});
    EXPECT_EQ(result, 42);
}

TEST(CompareExtra, MedianAndMinMaxBoundaries) {
    EXPECT_EQ(median(1, 2, 3), 2);
    EXPECT_EQ(median(3, 2, 1), 2);
    EXPECT_EQ(median(1, 3, 2), 2);
    EXPECT_EQ(median(3, 1, 2), 2);
    EXPECT_EQ(median(2, 3, 1), 2);
    EXPECT_EQ(median(2, 1, 3), 2);
    EXPECT_EQ(median(5, 5, 5), 5);
    EXPECT_EQ(median(5, 5, 1), 5);
    EXPECT_EQ(median(1, 5, 5), 5);
    EXPECT_EQ(median(5, 1, 5), 5);
    EXPECT_EQ(median(1, 2, 3, greater<>{}), 2);

    vector<int> two{2, 1};
    auto pair2 = minmax_element(two.begin(), two.end());
    EXPECT_EQ(*pair2.first, 1);
    EXPECT_EQ(*pair2.second, 2);
    vector<int> two_rev{1, 2};
    auto pair2_rev = minmax_element(two_rev.begin(), two_rev.end());
    EXPECT_EQ(*pair2_rev.first, 1);
    EXPECT_EQ(*pair2_rev.second, 2);
    vector<int> odd{4, 1, 3};
    auto odd_pair = minmax_element(odd.begin(), odd.end());
    EXPECT_EQ(*odd_pair.first, 1);
    EXPECT_EQ(*odd_pair.second, 4);
    vector<int> even{4, 1, 3, 2};
    auto even_pair = minmax_element(even.begin(), even.end(), greater<>{});
    EXPECT_EQ(*even_pair.first, 4);
    EXPECT_EQ(*even_pair.second, 1);

    EXPECT_EQ(max(3, 5, greater<>{}), 3);
    EXPECT_EQ(max(5, 3, greater<>{}), 3);
    EXPECT_EQ(min(3, 5, greater<>{}), 5);
    EXPECT_EQ(min(5, 3, greater<>{}), 5);
}

TEST(CompareExtra, MixedSignedIntegralComparisons) {
    EXPECT_TRUE(compare_equal(1, 1u));
    EXPECT_TRUE(compare_equal(-1, -1));
    EXPECT_FALSE(compare_equal(-1, 1u));
    EXPECT_FALSE(compare_equal(1, -1));
    EXPECT_TRUE(compare_equal(-1, static_cast<unsigned>(-1)) == false);

    EXPECT_TRUE(compare_not_equal(-1, 1u));
    EXPECT_FALSE(compare_not_equal(4, 4u));

    EXPECT_TRUE(compare_less(-1, 1u));
    EXPECT_TRUE(compare_less(1, 2u));
    EXPECT_TRUE(compare_less(-1, static_cast<unsigned>(-1)));
    EXPECT_FALSE(compare_less(2, 1u));
    EXPECT_TRUE(compare_less(-1, -2) == false);
    EXPECT_TRUE(compare_less(-2, -1));
    EXPECT_TRUE(compare_less(1u, -1) == false);
    EXPECT_TRUE(compare_less(1u, 2));
    EXPECT_TRUE(compare_less(3u, 2) == false);

    EXPECT_TRUE(compare_greater(1u, -1));
    EXPECT_TRUE(compare_greater(-1, -2));
    EXPECT_FALSE(compare_greater(-2, -1));
    EXPECT_TRUE(compare_greater(2u, 1));
    EXPECT_TRUE(compare_greater(1u, 2) == false);

    EXPECT_TRUE(compare_less_equal(-1, 1u));
    EXPECT_TRUE(compare_less_equal(2, 2u));
    EXPECT_FALSE(compare_less_equal(3, 2u));
    EXPECT_TRUE(compare_greater_equal(1u, 1));
    EXPECT_TRUE(compare_greater_equal(-1, -1));
    EXPECT_FALSE(compare_greater_equal(-2, -1));
}
