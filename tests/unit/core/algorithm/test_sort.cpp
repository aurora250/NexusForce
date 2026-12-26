#include <NeForce/core/algorithm/numeric.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/algorithm/shuffle.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
#include <helper/algorithm.hpp>
using namespace test;
using namespace neforce;

namespace {
    void append_label_number(string& output, int value) {
        char digits[16];
        int count = 0;
        if (value == 0) {
            output.push_back('0');
            return;
        }
        while (value > 0) {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        }
        while (count > 0) {
            output.push_back(digits[--count]);
        }
    }

    string make_label_string(int group, int value) {
        string result;
        append_label_number(result, group);
        result.push_back('-');
        append_label_number(result, value);
        return result;
    }

    template <typename Compare>
    void verify_sort_pattern_matrix(Compare comp) {
        for (int n = 0; n <= 130; ++n) {
            if (n > 8 && n % 7 != 0 && n != 31 && n != 32 && n != 33 && n != 63 && n != 64 && n != 65 && n != 127 &&
                n != 128 && n != 129) {
                continue;
            }
            vector<int> ascending(static_cast<size_t>(n));
            vector<int> descending(static_cast<size_t>(n));
            vector<int> equal(static_cast<size_t>(n), 5);
            vector<int> sawtooth(static_cast<size_t>(n));
            vector<int> scattered(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) {
                ascending[i] = i * 3 - n;
                descending[i] = n - i;
                sawtooth[i] = i % 7;
                const unsigned mixed = static_cast<unsigned>(i + 11) * 2654435761u;
                scattered[i] = static_cast<int>(mixed >> 8) - 8000000;
            }
            vector<vector<int>> cases;
            cases.push_back(ascending);
            cases.push_back(descending);
            cases.push_back(equal);
            cases.push_back(sawtooth);
            cases.push_back(scattered);
            if (n >= 3) {
                vector<int> almost = ascending;
                almost[static_cast<size_t>(n / 2)] = -100000;
                almost[static_cast<size_t>(n - 1)] = 100000;
                cases.push_back(almost);
                vector<int> swapped = ascending;
                swap(*swapped.begin(), *(swapped.end() - 1));
                cases.push_back(swapped);
            }
            for (vector<int>& values: cases) {
                auto tim_input = values;
                tim_sort(tim_input.begin(), tim_input.end(), comp);
                EXPECT_TRUE(is_sorted(tim_input.begin(), tim_input.end(), comp)) << "n=" << n;

                auto sort_input = values;
                sort(sort_input.begin(), sort_input.end(), comp);
                EXPECT_TRUE(is_sorted(sort_input.begin(), sort_input.end(), comp)) << "n=" << n;
            }
        }
        vector<int> gallop;
        for (int block = 0; block < 40; ++block) {
            const int base = (block % 3 == 0) ? 0 : (block % 3 == 1 ? 5000 : -5000);
            for (int i = 0; i < 125; ++i) {
                gallop.push_back(base + block * 125 + i);
            }
        }
        auto tim_values = gallop;
        tim_sort(tim_values.begin(), tim_values.end(), comp);
        EXPECT_TRUE(is_sorted(tim_values.begin(), tim_values.end(), comp));
        auto sort_values = gallop;
        sort(sort_values.begin(), sort_values.end(), comp);
        EXPECT_TRUE(is_sorted(sort_values.begin(), sort_values.end(), comp));
    }
} // namespace


TEST(InplaceMergeTest, Basic) {
    vector<int> v{1, 3, 5, 2, 4, 6};
    inplace_merge(v.begin(), v.begin() + 3, v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{1, 2, 3, 4, 5, 6}));
}

TEST(InplaceMergeTest, EmptySections) {
    vector<int> v{1, 2, 3};
    inplace_merge(v.begin(), v.begin(), v.end());
    EXPECT_EQ(v, (vector<int>{1, 2, 3}));
    inplace_merge(v.begin(), v.end(), v.end());
    EXPECT_EQ(v, (vector<int>{1, 2, 3}));
}

TEST(InplaceMergeTest, AlreadyMerged) {
    vector<int> v{1, 2, 3, 4, 5, 6};
    auto mid = v.begin() + 3;
    inplace_merge(v.begin(), mid, v.end());
    EXPECT_EQ(v, (vector<int>{1, 2, 3, 4, 5, 6}));
}

TEST(InplaceMergeTest, Stability) {
    vector<stable_element> v{{1, 11}, {3, 33}, {5, 55}, {1, 12}, {2, 22}, {3, 34}};
    inplace_merge(v.begin(), v.begin() + 3, v.end(), compare_stable{});
    vector<int> ids;
    for (const auto& e: v) {
        ids.push_back(e.id);
    }
    vector<int> expected_ids{11, 12, 22, 33, 34, 55};
    EXPECT_EQ(ids, expected_ids);
}

TEST(InplaceMergeTest, BidirectionalIterator) {
    list<int> l{1, 3, 5, 2, 4, 6};
    auto mid = next(l.begin(), 3);
    inplace_merge(l.begin(), mid, l.end());
    EXPECT_TRUE(is_sorted(l.begin(), l.end()));
    EXPECT_EQ(l, (list<int>{1, 2, 3, 4, 5, 6}));
}

TEST(InplaceMergeTest, LargeRandomSequence) {
    constexpr int N = 1000;
    vector<int> v;
    for (int i = 0; i < N; ++i) {
        v.push_back(i);
    }
    shuffle(v.begin(), v.end());
    auto mid = v.begin() + N / 2;
    sort(v.begin(), mid);
    sort(mid, v.end());
    inplace_merge(v.begin(), mid, v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(IsSortedTest, EmptyRange) {
    vector<int> v;
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
    EXPECT_TRUE(is_sorted(v.begin(), v.end(), less<>()));
}

TEST(IsSortedTest, SingleElement) {
    vector<int> v{5};
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(IsSortedTest, SortedRange) {
    vector<int> v{1, 2, 3, 4, 5};
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(IsSortedTest, UnsortedRange) {
    vector<int> v{1, 3, 2, 4, 5};
    EXPECT_FALSE(is_sorted(v.begin(), v.end()));
}

TEST(IsSortedTest, Duplicates) {
    vector<int> v{1, 1, 2, 2, 3};
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(IsSortedTest, ReverseSortedFails) {
    vector<int> v{5, 4, 3, 2, 1};
    EXPECT_FALSE(is_sorted(v.begin(), v.end()));
    EXPECT_TRUE(is_sorted(v.begin(), v.end(), greater<>()));
}

TEST(IsSortedUntilTest, Empty) {
    vector<int> v;
    EXPECT_EQ(is_sorted_until(v.begin(), v.end()), v.end());
}

TEST(IsSortedUntilTest, Single) {
    vector<int> v{42};
    EXPECT_EQ(is_sorted_until(v.begin(), v.end()), v.end());
}

TEST(IsSortedUntilTest, Sorted) {
    vector<int> v{1, 2, 3, 4, 5};
    EXPECT_EQ(is_sorted_until(v.begin(), v.end()), v.end());
}

TEST(IsSortedUntilTest, BreakAtPosition) {
    vector<int> v{1, 2, 3, 1, 4};
    auto it = is_sorted_until(v.begin(), v.end());
    EXPECT_EQ(distance(v.begin(), it), 3);
    EXPECT_EQ(*it, 1);
}

TEST(IsSortedUntilTest, BreakAtStart) {
    vector<int> v{2, 1, 3};
    EXPECT_EQ(is_sorted_until(v.begin(), v.end()), v.begin() + 1);
}

TEST(MergeSortTest, Empty) {
    vector<int> v;
    merge_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(MergeSortTest, Single) {
    vector<int> v{7};
    merge_sort(v.begin(), v.end());
    EXPECT_EQ(v[0], 7);
}

TEST(MergeSortTest, BasicSort) {
    auto v = random_vector(100, 123);
    auto expected = v;
    sort(expected.begin(), expected.end());
    merge_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(MergeSortTest, AlreadySorted) {
    vector<int> v{1, 2, 3, 4, 5};
    auto copy = v;
    merge_sort(v.begin(), v.end());
    EXPECT_EQ(v, copy);
}

TEST(MergeSortTest, ReverseSorted) {
    vector<int> v{5, 4, 3, 2, 1};
    merge_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(MergeSortTest, Duplicates) {
    vector<int> v{3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5};
    auto expected = v;
    sort(expected.begin(), expected.end());
    merge_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(MergeSortTest, CustomComparator) {
    vector<int> v{5, 4, 3, 2, 1};
    merge_sort(v.begin(), v.end(), greater<>());
    EXPECT_TRUE(is_sorted(v.begin(), v.end(), greater<>()));
}

TEST(MergeSortTest, Stability) {
    vector<stable_element> v{{3, 0}, {1, 0}, {3, 1}, {2, 0}, {1, 1}};
    vector<stable_element> expected{{1, 0}, {1, 1}, {2, 0}, {3, 0}, {3, 1}};
    merge_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.value < b.value; });
    EXPECT_EQ(v, expected);
}

TEST(PartialSortTest, Empty) {
    vector<int> v;
    partial_sort(v.begin(), v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(PartialSortTest, FullSort) {
    auto v = random_vector(50, 777);
    auto copy = v;
    sort(copy.begin(), copy.end());
    partial_sort(v.begin(), v.end(), v.end());
    EXPECT_EQ(v, copy);
}

TEST(PartialSortTest, PartialMiddle) {
    auto v = random_vector(30, 555);
    auto copy = v;
    const size_t k = 10;
    nth_element(copy.begin(), copy.begin() + k, copy.end());
    sort(copy.begin(), copy.begin() + k);
    partial_sort(v.begin(), v.begin() + k, v.end());
    for (size_t i = 0; i < k; ++i) {
        EXPECT_EQ(v[i], copy[i]);
    }
    if (k < v.size()) {
        int max_k = *max_element(v.begin(), v.begin() + k);
        for (size_t i = k; i < v.size(); ++i) {
            EXPECT_GE(v[i], max_k);
        }
    }
}

TEST(PartialSortTest, CustomComparator) {
    vector<int> v{5, 3, 1, 4, 2};
    partial_sort(v.begin(), v.begin() + 3, v.end(), greater<>());
    EXPECT_EQ(v[0], 5);
    EXPECT_EQ(v[1], 4);
    EXPECT_EQ(v[2], 3);
}

TEST(PartialSortCopyTest, Empty) {
    vector<int> src;
    vector<int> dest(5);
    auto end = partial_sort_copy(src.begin(), src.end(), dest.begin(), dest.end());
    EXPECT_EQ(end, dest.begin());
}

TEST(PartialSortCopyTest, LessThanDestCapacity) {
    vector<int> src{5, 2, 8, 1};
    vector<int> dest(10);
    auto end = partial_sort_copy(src.begin(), src.end(), dest.begin(), dest.end());
    EXPECT_EQ(distance(dest.begin(), end), 4);
    EXPECT_TRUE(is_sorted(dest.begin(), end));
}

TEST(PartialSortCopyTest, MoreThanDestCapacity) {
    vector<int> src{9, 3, 6, 1, 7, 2, 8};
    vector<int> dest(3);
    auto end = partial_sort_copy(src.begin(), src.end(), dest.begin(), dest.end());
    EXPECT_EQ(end, dest.end());
    EXPECT_TRUE(is_sorted(dest.begin(), dest.end()));
    vector<int> expected{1, 2, 3};
    EXPECT_EQ(dest, expected);
}

TEST(PartialSortCopyTest, DestExactSize) {
    vector<int> src = random_vector(50, 111);
    vector<int> dest(src.size());
    auto end = partial_sort_copy(src.begin(), src.end(), dest.begin(), dest.end());
    EXPECT_EQ(end, dest.end());
    auto sorted_src = src;
    sort(sorted_src.begin(), sorted_src.end());
    EXPECT_EQ(dest, sorted_src);
}

TEST(InsertionSortTest, Empty) {
    vector<int> v;
    insertion_sort(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(InsertionSortTest, Basic) {
    auto v = random_vector(30, 42);
    auto expected = v;
    sort(expected.begin(), expected.end());
    insertion_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(InsertionSortTest, Sorted) {
    vector<int> v{1, 2, 3, 4, 5};
    insertion_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(InsertionSortTest, Reverse) {
    vector<int> v{5, 4, 3, 2, 1};
    insertion_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(InsertionSortTest, Stability) {
    vector<stable_element> v{{2, 0}, {1, 0}, {2, 1}, {1, 1}, {3, 0}};
    insertion_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.value < b.value; });
    vector<stable_element> expected{{1, 0}, {1, 1}, {2, 0}, {2, 1}, {3, 0}};
    EXPECT_EQ(v, expected);
}

TEST(IntroSortTest, Basic) {
    auto v = random_vector(200, 999);
    auto expected = v;
    sort(expected.begin(), expected.end());
    int depth = 2 * static_cast<int>(logarithm_2(static_cast<double>(v.size()))) + 1;
    introspective_sort(v.begin(), v.end(), depth);
    EXPECT_EQ(v, expected);
}

TEST(IntroSortTest, DepthLimit) {
    vector<int> v(1000);
    sequence_fill(v.begin(), v.end(), 0);
    int depth = 0;
    introspective_sort(v.begin(), v.end(), depth);
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(IntroSortTest, Reverse) {
    vector<int> v(100);
    sequence_fill(v.rbegin(), v.rend(), 0);
    auto expected = v;
    sort(expected.begin(), expected.end());
    introspective_sort(v.begin(), v.end(), 10);
    EXPECT_EQ(v, expected);
}

TEST(QuickSortTest, Basic) {
    auto v = random_vector(50, 101);
    auto expected = v;
    sort(expected.begin(), expected.end());
    quick_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(QuickSortTest, AlreadySorted) {
    vector<int> v{1, 2, 3, 4, 5};
    quick_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(QuickSortTest, ReverseSorted) {
    vector<int> v{5, 4, 3, 2, 1};
    quick_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(QuickSortTest, AllEqual) {
    vector<int> v(20, 7);
    quick_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(SortTest, Basic) {
    auto v = random_vector(500, 7777);
    auto expected = v;
    sort(expected.begin(), expected.end());
    sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(SortTest, Empty) {
    vector<int> v;
    sort(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(SortTest, Single) {
    vector<int> v{42};
    sort(v.begin(), v.end());
    EXPECT_EQ(v[0], 42);
}

TEST(SortTest, Sorted) {
    vector<int> v(100);
    sequence_fill(v.begin(), v.end(), 0);
    sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(SortTest, Reverse) {
    vector<int> v(100);
    sequence_fill(v.rbegin(), v.rend(), 0);
    sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(SortTest, LargeRandom) {
    auto v = random_vector(10000, 12345);
    auto expected = v;
    sort(expected.begin(), expected.end());
    sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(SortTest, CustomComparator) {
    vector<int> v = random_vector(50, 555);
    sort(v.begin(), v.end(), greater<>());
    EXPECT_TRUE(is_sorted(v.begin(), v.end(), greater<>()));
}

TEST(NthElementTest, Basic) {
    vector<int> v{5, 2, 9, 1, 5, 6};
    const size_t n = 3;
    nth_element(v.begin(), v.begin() + n, v.end());
    EXPECT_EQ(v[n], 5);
    for (size_t i = 0; i < n; ++i) {
        EXPECT_LE(v[i], v[n]);
    }
    for (size_t i = n + 1; i < v.size(); ++i) {
        EXPECT_GE(v[i], v[n]);
    }
}

TEST(NthElementTest, FirstElement) {
    vector<int> v{3, 1, 2};
    nth_element(v.begin(), v.begin(), v.end());
    EXPECT_EQ(v[0], 1);
}

TEST(NthElementTest, LastElement) {
    vector<int> v{3, 1, 2};
    nth_element(v.begin(), v.end() - 1, v.end());
    EXPECT_EQ(v.back(), 3);
}

TEST(NthElementTest, Random) {
    for (int run = 0; run < 10; ++run) {
        auto v = random_vector(50, 100 + run);
        auto sorted = v;
        sort(sorted.begin(), sorted.end());
        const size_t n = 17;
        nth_element(v.begin(), v.begin() + n, v.end());
        EXPECT_EQ(v[n], sorted[n]);
        for (size_t i = 0; i < n; ++i) {
            EXPECT_LE(v[i], v[n]);
        }
        for (size_t i = n + 1; i < v.size(); ++i) {
            EXPECT_GE(v[i], v[n]);
        }
    }
}

TEST(NthElementTest, CustomComparator) {
    vector<int> v{1, 5, 2, 8, 3};
    nth_element(v.begin(), v.begin() + 2, v.end(), greater<>());
    EXPECT_EQ(v[2], 3);
    EXPECT_GE(v[0], v[2]);
    EXPECT_GE(v[1], v[2]);
    EXPECT_LE(v[3], v[2]);
    EXPECT_LE(v[4], v[2]);
}

TEST(BubbleSortTest, Empty) {
    vector<int> v;
    bubble_sort(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(BubbleSortTest, SingleElement) {
    vector<int> v{42};
    bubble_sort(v.begin(), v.end());
    EXPECT_EQ(v[0], 42);
}

TEST(BubbleSortTest, BasicSort) {
    auto v = random_vector(50, 111);
    auto expected = v;
    sort(expected.begin(), expected.end());
    bubble_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(BubbleSortTest, AlreadySorted) {
    vector<int> v{1, 2, 3, 4, 5};
    auto copy = v;
    bubble_sort(v.begin(), v.end());
    EXPECT_EQ(v, copy);
}

TEST(BubbleSortTest, ReverseSorted) {
    vector<int> v{5, 4, 3, 2, 1};
    bubble_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(BubbleSortTest, Duplicates) {
    vector<int> v{3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5};
    auto expected = v;
    sort(expected.begin(), expected.end());
    bubble_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(BubbleSortTest, CustomComparator) {
    vector<int> v{5, 4, 3, 2, 1};
    bubble_sort(v.begin(), v.end(), greater<>());
    EXPECT_TRUE(is_sorted(v.begin(), v.end(), greater<>()));
}

TEST(BubbleSortTest, Stability) {
    vector<stable_element> v{{3, 0}, {1, 0}, {3, 1}, {2, 0}, {1, 1}};
    bubble_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.value < b.value; });
    vector<stable_element> expected{{1, 0}, {1, 1}, {2, 0}, {3, 0}, {3, 1}};
    EXPECT_EQ(v, expected);
}

TEST(CocktailSortTest, Empty) {
    vector<int> v;
    cocktail_sort(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(CocktailSortTest, Single) {
    vector<int> v{7};
    cocktail_sort(v.begin(), v.end());
    EXPECT_EQ(v[0], 7);
}

TEST(CocktailSortTest, Basic) {
    auto v = random_vector(30, 222);
    auto expected = v;
    sort(expected.begin(), expected.end());
    cocktail_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(CocktailSortTest, Sorted) {
    vector<int> v{1, 2, 3, 4, 5};
    cocktail_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(CocktailSortTest, Reverse) {
    vector<int> v{5, 4, 3, 2, 1};
    cocktail_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(CocktailSortTest, CustomComparator) {
    vector<int> v{5, 4, 3, 2, 1};
    cocktail_sort(v.begin(), v.end(), greater<>());
    EXPECT_TRUE(is_sorted(v.begin(), v.end(), greater<>()));
}

TEST(CocktailSortTest, Stability) {
    vector<stable_element> v{{2, 0}, {1, 0}, {2, 1}, {1, 1}, {3, 0}};
    cocktail_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.value < b.value; });
    vector<stable_element> expected{{1, 0}, {1, 1}, {2, 0}, {2, 1}, {3, 0}};
    EXPECT_EQ(v, expected);
}

TEST(SelectSortTest, Empty) {
    vector<int> v;
    select_sort(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(SelectSortTest, Single) {
    vector<int> v{99};
    select_sort(v.begin(), v.end());
    EXPECT_EQ(v[0], 99);
}

TEST(SelectSortTest, Basic) {
    auto v = random_vector(40, 333);
    auto expected = v;
    sort(expected.begin(), expected.end());
    select_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(SelectSortTest, AlreadySorted) {
    vector<int> v{1, 2, 3, 4, 5};
    select_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(SelectSortTest, Reverse) {
    vector<int> v{5, 4, 3, 2, 1};
    select_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(SelectSortTest, CustomComparator) {
    vector<int> v{5, 4, 3, 2, 1};
    select_sort(v.begin(), v.end(), greater<>());
    EXPECT_TRUE(is_sorted(v.begin(), v.end(), greater<>()));
}

TEST(SelectSortTest, Duplicates) {
    vector<int> v{3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5};
    auto expected = v;
    sort(expected.begin(), expected.end());
    select_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(ShellSortTest, Empty) {
    vector<int> v;
    shell_sort(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(ShellSortTest, Single) {
    vector<int> v{13};
    shell_sort(v.begin(), v.end());
    EXPECT_EQ(v[0], 13);
}

TEST(ShellSortTest, Basic) {
    auto v = random_vector(50, 444);
    auto expected = v;
    sort(expected.begin(), expected.end());
    shell_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(ShellSortTest, Sorted) {
    vector<int> v{1, 2, 3, 4, 5};
    shell_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(ShellSortTest, Reverse) {
    vector<int> v{5, 4, 3, 2, 1};
    shell_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(ShellSortTest, CustomComparator) {
    vector<int> v{5, 4, 3, 2, 1};
    shell_sort(v.begin(), v.end(), greater<>());
    EXPECT_TRUE(is_sorted(v.begin(), v.end(), greater<>()));
}

TEST(ShellSortTest, LargeRandom) {
    auto v = random_vector(200, 7777);
    auto expected = v;
    sort(expected.begin(), expected.end());
    shell_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(ShellSortTest, Duplicates) {
    vector<int> v(50, 5);
    shell_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(TimSortTest, Empty) {
    vector<int> v;
    tim_sort(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(TimSortTest, Basic) {
    auto v = random_vector(100, 666);
    auto expected = v;
    sort(expected.begin(), expected.end());
    tim_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(TimSortTest, AlreadySorted) {
    vector<int> v{1, 2, 3, 4, 5};
    auto copy = v;
    tim_sort(v.begin(), v.end());
    EXPECT_EQ(v, copy);
}

TEST(TimSortTest, ReverseSorted) {
    vector<int> v{5, 4, 3, 2, 1};
    tim_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(TimSortTest, Duplicates) {
    vector<int> v(100, 7);
    tim_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(TimSortTest, CustomComparator) {
    vector<int> v{5, 4, 3, 2, 1};
    tim_sort(v.begin(), v.end(), greater<>());
    EXPECT_TRUE(is_sorted(v.begin(), v.end(), greater<>()));
}

TEST(TimSortTest, Stability) {
    vector<stable_element> v{{3, 0}, {1, 0}, {3, 1}, {2, 0}, {1, 1}};
    auto stable_less = [](const stable_element& a, const stable_element& b) { return a.value < b.value; };
    tim_sort(v.begin(), v.end(), stable_less);
    vector<stable_element> expected{{1, 0}, {1, 1}, {2, 0}, {3, 0}, {3, 1}};
    EXPECT_EQ(v, expected);
    for (int n = 0; n <= 130; ++n) {
        if (n > 8 && n % 11 != 0 && n != 31 && n != 32 && n != 33 && n != 63 && n != 64 && n != 65 && n != 127 &&
            n != 128 && n != 129) {
            continue;
        }
        vector<stable_element> ascending(static_cast<size_t>(n));
        vector<stable_element> descending(static_cast<size_t>(n));
        vector<stable_element> equal(static_cast<size_t>(n));
        vector<stable_element> scattered(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            ascending[static_cast<size_t>(i)] = {i, i};
            descending[static_cast<size_t>(i)] = {n - i, i};
            equal[static_cast<size_t>(i)] = {5, i};
            const unsigned mixed = static_cast<unsigned>(i + 3) * 2654435761u;
            scattered[static_cast<size_t>(i)] = {static_cast<int>(mixed >> 9) % 100, i};
        }
        for (vector<stable_element>* values: {&ascending, &descending, &equal, &scattered}) {
            tim_sort(values->begin(), values->end(), stable_less);
            EXPECT_TRUE(is_sorted(values->begin(), values->end(), stable_less)) << "n=" << n;
        }
    }
    vector<stable_element> gallop;
    for (int block = 0; block < 30; ++block) {
        const int base = (block % 3 == 0) ? 0 : (block % 3 == 1 ? 5000 : -5000);
        for (int i = 0; i < 125; ++i) {
            gallop.push_back({base + block * 125 + i, block * 125 + i});
        }
    }
    tim_sort(gallop.begin(), gallop.end(), stable_less);
    EXPECT_TRUE(is_sorted(gallop.begin(), gallop.end(), stable_less));
}

TEST(TimSortTest, LargeRandom) {
    auto v = random_vector(1000, 9999);
    auto expected = v;
    sort(expected.begin(), expected.end());
    tim_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(TimSortTest, ExactlyMultiplesOfMinRun) {
    vector<int> v(64);
    sequence_fill(v.rbegin(), v.rend(), 0);
    auto expected = v;
    sort(expected.begin(), expected.end());
    tim_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(TimSortTest, NonTrivialStrings) {
    auto string_less = [](const string& left, const string& right) { return left < right; };
    for (int n = 0; n <= 200; ++n) {
        vector<string> values;
        values.reserve(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            values.push_back(make_label_string((i * 37) % 17, i));
        }
        tim_sort(values.begin(), values.end(), string_less);
        for (int i = 1; i < n; ++i) {
            ASSERT_LE(values[i - 1], values[i]) << "n=" << n << " i=" << i;
        }
    }
    for (int n = 2; n <= 130; ++n) {
        if (n > 8 && n % 13 != 0 && n != 31 && n != 32 && n != 33 && n != 63 && n != 64 && n != 65 && n != 127 &&
            n != 128 && n != 129) {
            continue;
        }
        vector<string> ascending;
        vector<string> descending;
        vector<string> equal;
        vector<string> scattered;
        for (int i = 0; i < n; ++i) {
            ascending.push_back(make_label_string(i, i));
            descending.push_back(make_label_string(n - i, i));
            equal.push_back(make_label_string(3, i));
            const unsigned mixed = static_cast<unsigned>(i + 7) * 2654435761u;
            scattered.push_back(make_label_string(static_cast<int>(mixed >> 10) % 100, i));
        }
        for (vector<string>* values: {&ascending, &descending, &equal, &scattered}) {
            tim_sort(values->begin(), values->end(), string_less);
            EXPECT_TRUE(is_sorted(values->begin(), values->end(), string_less)) << "n=" << n;
        }
    }
    vector<string> gallop;
    for (int block = 0; block < 30; ++block) {
        const int base = (block % 3 == 0) ? 0 : (block % 3 == 1 ? 5000 : -5000);
        for (int i = 0; i < 125; ++i) {
            gallop.push_back(make_label_string(base + block * 125 + i, i));
        }
    }
    tim_sort(gallop.begin(), gallop.end(), string_less);
    EXPECT_TRUE(is_sorted(gallop.begin(), gallop.end(), string_less));
}

TEST(InplaceMergeTest, NonTrivialStrings) {
    vector<string> values;
    for (int i = 0; i < 32; ++i) {
        values.push_back(make_label_string((i * 37) % 17, i));
    }
    for (int i = 0; i < 3; ++i) {
        values.push_back(make_label_string((i * 11 + 3) % 17, 32 + i));
    }
    insertion_sort(values.begin(), values.begin() + 32,
                   [](const string& left, const string& right) { return left < right; });
    insertion_sort(values.begin() + 32, values.end(),
                   [](const string& left, const string& right) { return left < right; });
    inplace_merge(values.begin(), values.begin() + 32, values.end(),
                  [](const string& left, const string& right) { return left < right; });
    for (size_t i = 1; i < values.size(); ++i) {
        ASSERT_LE(values[i - 1], values[i]) << "i=" << i;
    }
}

TEST(TimSortTest, GallopingBlocks) {
    vector<int> values;
    for (int block = 0; block < 80; ++block) {
        const int base = (block % 2 == 0) ? 0 : 10000;
        for (int i = 0; i < 125; ++i) {
            values.push_back(base + block * 125 + i);
        }
    }
    auto expected = values;
    sort(expected.begin(), expected.end());
    tim_sort(values.begin(), values.end());
    EXPECT_EQ(values, expected);
}

TEST(TimSortTest, BoundaryMatrixAcrossOrderedPatterns) {
    verify_sort_pattern_matrix(less<>{});
    verify_sort_pattern_matrix(greater<>{});
}

TEST(PartialSortTest, DoesNotReadOrWritePastLast) {
    int values[] = {5, 1, 4, 2, 3, -999};
    partial_sort(values, values + 2, values + 5);
    EXPECT_EQ(values[0], 1);
    EXPECT_EQ(values[1], 2);
    EXPECT_EQ(values[5], -999);
}
