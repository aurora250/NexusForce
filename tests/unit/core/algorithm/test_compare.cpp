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
    for (int order = 0; order < 2; ++order) {
        int a = order == 0 ? 3 : 5;
        int b = order == 0 ? 5 : 3;
        const int expected = 3;
        EXPECT_EQ(min(a, b), expected);
        EXPECT_EQ(&min(a, b), order == 0 ? &a : &b);
    }
}

TEST(MinValue, Equal) {
    int a = 4, b = 4;
    EXPECT_EQ(&min(a, b), &a);
}

TEST(MinValue, CustomCompare) {
    auto abs_less = [](int x, int y) { return abs(x) < abs(y); };
    for (int order = 0; order < 2; ++order) {
        int a = order == 0 ? -10 : 5;
        int b = order == 0 ? 5 : -10;
        const int expected = 5;
        EXPECT_EQ(min(a, b, abs_less), expected);
        EXPECT_EQ(&min(a, b, abs_less), order == 0 ? &b : &a);
    }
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
    for (int order = 0; order < 2; ++order) {
        int a = order == 0 ? 3 : 5;
        int b = order == 0 ? 5 : 3;
        const int expected = 5;
        EXPECT_EQ(max(a, b), expected);
        EXPECT_EQ(&max(a, b), order == 0 ? &b : &a);
    }
}

TEST(MaxValue, Equal) {
    int a = 4, b = 4;
    EXPECT_EQ(&max(a, b), &a);
}

TEST(MaxValue, CustomCompare) {
    auto abs_less = [](int x, int y) { return abs(x) < abs(y); };
    for (int order = 0; order < 2; ++order) {
        int a = order == 0 ? -10 : 5;
        int b = order == 0 ? 5 : -10;
        const int expected = -10;
        EXPECT_EQ(max(a, b, abs_less), expected);
        EXPECT_EQ(&max(a, b, abs_less), order == 0 ? &a : &b);
    }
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

    for (int order = 0; order < 2; ++order) {
        const int a = order == 0 ? 3 : 5;
        const int b = order == 0 ? 5 : 3;
        EXPECT_EQ(max(a, b, greater<>{}), 3);
        EXPECT_EQ(min(a, b, greater<>{}), 5);
    }
}

TEST(MinMaxElement, PairOrderingsCoverEachBranch) {
    vector<vector<int>> cases = {
            {5, 4},    {4, 5},       {5, 4, 3},    {3, 4, 5},       {5, 3, 4},
            {4, 3, 5}, {5, 4, 3, 2}, {2, 3, 4, 5}, {5, 1, 4, 2, 3}, {1, 5, 2, 4, 3},
    };
    for (const auto& input: cases) {
        vector<int> v = input;
        auto result = minmax_element(v.begin(), v.end());
        auto smallest = min_element(v.begin(), v.end());
        auto largest = max_element(v.begin(), v.end());
        EXPECT_EQ(result.first, smallest);
        EXPECT_EQ(result.second, largest);
        EXPECT_EQ(*result.first, *min_element(input.begin(), input.end()));
        EXPECT_EQ(*result.second, *max_element(input.begin(), input.end()));
    }
}

TEST(LexicographicalCompare, PrefixAndBranchDirections) {
    vector<int> a{1, 2};
    vector<int> b{1, 2, 0};
    vector<int> c{1, 3};
    vector<int> d{1, 2};
    EXPECT_TRUE(lexicographical_compare(a.begin(), a.end(), b.begin(), b.end()));
    EXPECT_FALSE(lexicographical_compare(b.begin(), b.end(), a.begin(), a.end()));
    EXPECT_TRUE(lexicographical_compare(a.begin(), a.end(), c.begin(), c.end()));
    EXPECT_FALSE(lexicographical_compare(c.begin(), c.end(), a.begin(), a.end()));
    EXPECT_FALSE(lexicographical_compare(a.begin(), a.end(), d.begin(), d.end()));
    EXPECT_FALSE(lexicographical_compare(d.begin(), d.end(), a.begin(), a.end()));
    vector<int> empty;
    EXPECT_FALSE(lexicographical_compare(empty.begin(), empty.end(), empty.begin(), empty.end()));
    EXPECT_TRUE(lexicographical_compare(empty.begin(), empty.end(), a.begin(), a.end()));
    EXPECT_FALSE(lexicographical_compare(a.begin(), a.end(), empty.begin(), empty.end()));
    auto less_int = [](int left, int right) { return left < right; };
    EXPECT_TRUE(lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), less_int));
    EXPECT_FALSE(lexicographical_compare(b.begin(), b.end(), a.begin(), a.end(), less_int));
    EXPECT_TRUE(lexicographical_compare(a.begin(), a.end(), c.begin(), c.end(), less_int));
    EXPECT_FALSE(lexicographical_compare(c.begin(), c.end(), a.begin(), a.end(), less_int));
    EXPECT_FALSE(lexicographical_compare(a.begin(), a.end(), d.begin(), d.end(), less_int));
    EXPECT_FALSE(lexicographical_compare(d.begin(), d.end(), a.begin(), a.end(), less_int));
    EXPECT_FALSE(lexicographical_compare(empty.begin(), empty.end(), empty.begin(), empty.end(), less_int));
    EXPECT_TRUE(lexicographical_compare(empty.begin(), empty.end(), a.begin(), a.end(), less_int));
    EXPECT_FALSE(lexicographical_compare(a.begin(), a.end(), empty.begin(), empty.end(), less_int));
}

TEST(CompareExtra, MixedSignedIntegralComparisons) {
    const int signed_values[] = {-5, -1, 0, 1, 5};
    const unsigned unsigned_values[] = {0u, 1u, 2u, 5u, 0x7fffffffu, 0x80000000u, 0xffffffffu};
    for (int s: signed_values) {
        for (unsigned u: unsigned_values) {
            const bool less = s < 0 || static_cast<unsigned>(s) < u;
            const bool reverse_less = s >= 0 && u < static_cast<unsigned>(s);
            const bool equal = s >= 0 && static_cast<unsigned>(s) == u;
            EXPECT_EQ(compare_less(s, u), less);
            EXPECT_EQ(compare_less(u, s), reverse_less);
            EXPECT_EQ(compare_equal(s, u), equal);
            EXPECT_EQ(compare_equal(u, s), equal);
            EXPECT_EQ(compare_not_equal(s, u), !equal);
            EXPECT_EQ(compare_not_equal(u, s), !equal);
            EXPECT_EQ(compare_greater(s, u), reverse_less);
            EXPECT_EQ(compare_greater(u, s), less);
            EXPECT_EQ(compare_less_equal(s, u), !reverse_less);
            EXPECT_EQ(compare_less_equal(u, s), !less);
            EXPECT_EQ(compare_greater_equal(s, u), !less);
            EXPECT_EQ(compare_greater_equal(u, s), !reverse_less);
        }
    }
    const int same_values[] = {-5, 0, 5};
    for (int a: same_values) {
        for (int b: same_values) {
            EXPECT_EQ(compare_equal(a, b), a == b);
            EXPECT_EQ(compare_less(a, b), a < b);
            EXPECT_EQ(compare_greater(a, b), a > b);
            EXPECT_EQ(compare_less_equal(a, b), a <= b);
            EXPECT_EQ(compare_greater_equal(a, b), a >= b);
        }
    }
}
