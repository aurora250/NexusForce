#include <NeForce/core/algorithm/heap.hpp>
#include <NeForce/core/algorithm/permutation.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/container/deque.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/numeric/random/lcg.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(HeapTest, IsHeapUntilEmpty) {
    vector<int> v;
    EXPECT_EQ(is_heap_until(v.begin(), v.end()), v.end());
    EXPECT_EQ(is_heap_until(v.begin(), v.end(), less<>{}), v.end());
    EXPECT_EQ(is_heap_until(v.begin(), v.end(), greater<>{}), v.end());
}

TEST(HeapTest, IsHeapUntilSingle) {
    vector<int> v{5};
    EXPECT_EQ(is_heap_until(v.begin(), v.end()), v.end());
    EXPECT_EQ(is_heap_until(v.begin(), v.end(), less<>{}), v.end());
    EXPECT_EQ(is_heap_until(v.begin(), v.end(), greater<>{}), v.end());
}

TEST(HeapTest, IsHeapUntilValidMaxHeap) {
    vector<int> v{10, 8, 9, 3, 7, 2, 1};
    EXPECT_EQ(is_heap_until(v.begin(), v.end()), v.end());
    EXPECT_EQ(is_heap_until(v.begin(), v.end(), less<>{}), v.end());
}

TEST(HeapTest, IsHeapUntilValidMinHeap_Corrected) {
    vector<int> v{1, 2, 3, 4, 5, 6, 7};
    EXPECT_EQ(is_heap_until(v.begin(), v.end(), greater<>{}), v.end());

    vector<int> v2{2, 1, 3};
    auto it = is_heap_until(v2.begin(), v2.end(), greater<>{});
    EXPECT_EQ(it, v2.begin() + 1);
}

TEST(HeapTest, IsHeapUntilInvalid) {
    vector<int> v{1, 2, 3};
    auto it = is_heap_until(v.begin(), v.end());
    EXPECT_EQ(it, v.begin() + 1);
    it = is_heap_until(v.begin(), v.end(), less<>{});
    EXPECT_EQ(it, v.begin() + 1);
}

TEST(HeapTest, IsHeapEmpty) {
    vector<int> v;
    EXPECT_TRUE(is_heap(v.begin(), v.end()));
    EXPECT_TRUE(is_heap(v.begin(), v.end(), less<>{}));
    EXPECT_TRUE(is_heap(v.begin(), v.end(), greater<>{}));
}

TEST(HeapTest, IsHeapSingle) {
    vector<int> v{7};
    EXPECT_TRUE(is_heap(v.begin(), v.end()));
    EXPECT_TRUE(is_heap(v.begin(), v.end(), less<>{}));
    EXPECT_TRUE(is_heap(v.begin(), v.end(), greater<>{}));
}

TEST(HeapTest, IsHeapValid) {
    vector<int> v{12, 10, 8, 3, 7, 5};
    EXPECT_TRUE(is_heap(v.begin(), v.end(), less<>{}));
    EXPECT_FALSE(is_heap(v.begin(), v.end(), greater<>{}));
}

TEST(HeapTest, PushHeapToEmpty) {
    vector<int> v{5};
    push_heap(v.begin(), v.end());
    EXPECT_EQ(v, vector<int>({5}));
    EXPECT_TRUE(is_heap(v.begin(), v.end()));

    vector<int> v2{3};
    push_heap(v2.begin(), v2.end(), greater<>{});
    EXPECT_EQ(v2, vector<int>({3}));
    EXPECT_TRUE(is_heap(v2.begin(), v2.end(), greater<>{}));
}

TEST(HeapTest, PushHeapSingleToHeap) {
    vector<int> v{10};
    v.push_back(20);
    push_heap(v.begin(), v.end());
    EXPECT_EQ(v, (vector<int>{20, 10}));
    EXPECT_TRUE(is_heap(v.begin(), v.end()));

    v.push_back(5);
    push_heap(v.begin(), v.end());
    EXPECT_EQ(v, (vector<int>{20, 10, 5}));
    EXPECT_TRUE(is_heap(v.begin(), v.end()));
}

TEST(HeapTest, PushHeapMaintainsHeap) {
    vector<int> v{16, 14, 10, 8, 7, 9, 3, 2, 4, 1};
    v.push_back(12);
    push_heap(v.begin(), v.end());
    EXPECT_TRUE(is_heap(v.begin(), v.end()));
}

TEST(HeapTest, PushHeapWithGreater) {
    vector<int> v1 = {1, 3, 5, 7, 9, 11};
    make_heap(v1.begin(), v1.end(), greater<>{});
    v1.push_back(4);
    push_heap(v1.begin(), v1.end(), greater<>{});

    vector<int> v2 = {1, 3, 5, 7, 9, 11};
    make_heap(v2.begin(), v2.end(), greater<>{});
    v2.push_back(4);
    push_heap(v2.begin(), v2.end(), greater<>{});

    EXPECT_TRUE(is_heap(v1.begin(), v1.end(), greater<>{}));
    EXPECT_TRUE(is_heap(v2.begin(), v2.end(), greater<>{}));

    EXPECT_EQ(v1.size(), v2.size());
}

TEST(HeapTest, PopHeapEmpty) {
    vector<int> v;
    pop_heap(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(HeapTest, PopHeapSingle) {
    vector<int> v{5};
    pop_heap(v.begin(), v.end());
    EXPECT_EQ(v, vector<int>({5}));
    EXPECT_TRUE(is_heap(v.begin(), v.end()));
}

TEST(HeapTest, PopHeapRemovesTop) {
    vector<int> v{20, 16, 18, 8, 14, 9, 3, 2, 4, 1};
    auto std_v = v;
    pop_heap(std_v.begin(), std_v.end());
    pop_heap(v.begin(), v.end());
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_heap(v.begin(), v.end() - 1));
    EXPECT_EQ(v.back(), 20);
}

TEST(HeapTest, PopHeapWithGreater) {
    vector<int> v{1, 2, 3, 5, 4, 7, 9, 8, 6};
    make_heap(v.begin(), v.end(), greater<>{});
    auto std_v = v;
    pop_heap(std_v.begin(), std_v.end(), greater<>{});
    pop_heap(v.begin(), v.end(), greater<>{});
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_heap(v.begin(), v.end() - 1, greater<>{}));
    EXPECT_EQ(v.back(), 1);
}

TEST(HeapTest, SortHeapEmpty) {
    vector<int> v;
    sort_heap(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(HeapTest, SortHeapSingle) {
    vector<int> v{42};
    sort_heap(v.begin(), v.end());
    EXPECT_EQ(v, vector<int>({42}));
}

TEST(HeapTest, SortHeapMaxHeap) {
    vector<int> v{20, 16, 18, 8, 14, 9, 3, 2, 4, 1};
    auto std_v = v;
    sort_heap(std_v.begin(), std_v.end());
    sort_heap(v.begin(), v.end());
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(HeapTest, SortHeapMinHeap) {
    vector<int> v{1, 2, 3, 5, 4, 7, 9, 8, 6};
    make_heap(v.begin(), v.end(), greater<>{});
    auto std_v = v;
    sort_heap(std_v.begin(), std_v.end(), greater<>{});
    sort_heap(v.begin(), v.end(), greater<>{});
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_sorted(v.begin(), v.end(), greater<>{}));
}

TEST(HeapTest, MakeHeapFromRandom) {
    vector<int> v{3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5};
    auto std_v = v;
    make_heap(std_v.begin(), std_v.end());
    make_heap(v.begin(), v.end());
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_heap(v.begin(), v.end()));
}

TEST(HeapTest, MakeHeapWithGreater) {
    vector<int> v{3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5};
    auto std_v = v;
    make_heap(std_v.begin(), std_v.end(), greater<>{});
    make_heap(v.begin(), v.end(), greater<>{});
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_heap(v.begin(), v.end(), greater<>{}));
}

TEST(HeapTest, MakeHeapEmpty) {
    vector<int> v;
    make_heap(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
    make_heap(v.begin(), v.end(), greater<>{});
    EXPECT_TRUE(v.empty());
}

TEST(HeapTest, MakeHeapSingle) {
    vector<int> v{1};
    make_heap(v.begin(), v.end());
    EXPECT_EQ(v, vector<int>({1}));
    make_heap(v.begin(), v.end(), greater<>{});
    EXPECT_EQ(v, vector<int>({1}));
}

TEST(HeapTest, FullOperationSequence) {
    vector<int> v{4, 8, 1, 6, 3, 9, 2, 7, 5};
    auto std_v = v;

    make_heap(v.begin(), v.end());
    make_heap(std_v.begin(), std_v.end());
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_heap(v.begin(), v.end()));

    v.push_back(10);
    std_v.push_back(10);
    push_heap(v.begin(), v.end());
    push_heap(std_v.begin(), std_v.end());
    EXPECT_EQ(v, std_v);

    v.push_back(0);
    std_v.push_back(0);
    push_heap(v.begin(), v.end());
    push_heap(std_v.begin(), std_v.end());
    EXPECT_EQ(v, std_v);

    pop_heap(v.begin(), v.end());
    pop_heap(std_v.begin(), std_v.end());
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_heap(v.begin(), v.end() - 1));

    sort_heap(v.begin(), v.end() - 1);
    sort_heap(std_v.begin(), std_v.end() - 1);
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_sorted(v.begin(), v.end() - 1));
}

TEST(HeapTest, DuplicateElements) {
    vector<int> v{5, 5, 5, 5, 5};
    auto std_v = v;

    make_heap(v.begin(), v.end());
    make_heap(std_v.begin(), std_v.end());
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_heap(v.begin(), v.end()));

    v.push_back(5);
    std_v.push_back(5);
    push_heap(v.begin(), v.end());
    push_heap(std_v.begin(), std_v.end());
    EXPECT_EQ(v, std_v);

    pop_heap(v.begin(), v.end());
    pop_heap(std_v.begin(), std_v.end());
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_heap(v.begin(), v.end() - 1));

    sort_heap(v.begin(), v.end());
    sort_heap(std_v.begin(), std_v.end());
    EXPECT_EQ(v, std_v);
}

TEST(HeapTest, CustomComparator) {
    vector<int> v = {1, 2, 3};
    EXPECT_TRUE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{1, 3, 2}));
    EXPECT_TRUE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{2, 1, 3}));
    EXPECT_TRUE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{2, 3, 1}));
    EXPECT_TRUE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{3, 1, 2}));
    EXPECT_TRUE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{3, 2, 1}));
    EXPECT_FALSE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{1, 2, 3}));
}

TEST(HeapTest, DifferentContainer) {
    deque<int> d{8, 3, 1, 5, 9, 2, 6, 4, 7};
    auto std_d = d;

    make_heap(d.begin(), d.end());
    make_heap(std_d.begin(), std_d.end());
    EXPECT_EQ(d, std_d);
    EXPECT_TRUE(is_heap(d.begin(), d.end()));

    d.push_back(10);
    std_d.push_back(10);
    push_heap(d.begin(), d.end());
    push_heap(std_d.begin(), std_d.end());
    EXPECT_EQ(d, std_d);

    pop_heap(d.begin(), d.end());
    pop_heap(std_d.begin(), std_d.end());
    EXPECT_EQ(d, std_d);

    sort_heap(d.begin(), d.end());
    sort_heap(std_d.begin(), std_d.end());
    EXPECT_EQ(d, std_d);
}

TEST(HeapTest, NegativeValues) {
    vector<int> v{-5, -1, -10, 0, 3, -7, 2, -3, 8};
    make_heap(v.begin(), v.end());
    EXPECT_TRUE(is_heap(v.begin(), v.end()));

    v.push_back(-6);
    push_heap(v.begin(), v.end());
    EXPECT_TRUE(is_heap(v.begin(), v.end()));

    pop_heap(v.begin(), v.end());
    EXPECT_TRUE(is_heap(v.begin(), prev(v.end())));
    v.pop_back();

    sort_heap(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(HeapTest, LargeRandomSequence) {
    random_lcd rng(20240607u);
    vector<int> v(1000);
    generate(v.begin(), v.end(), [&rng]() { return rng.next_int(10000); });
    auto std_v = v;

    make_heap(v.begin(), v.end());
    make_heap(std_v.begin(), std_v.end());
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_heap(v.begin(), v.end()));

    for (int i = 0; i < 100; ++i) {
        int val = rng.next_int(10000);
        v.push_back(val);
        std_v.push_back(val);
        push_heap(v.begin(), v.end());
        push_heap(std_v.begin(), std_v.end());
    }
    EXPECT_EQ(v, std_v);

    for (int i = 0; i < 50; ++i) {
        pop_heap(v.begin(), v.end());
        pop_heap(std_v.begin(), std_v.end());
        EXPECT_EQ(v.back(), std_v.back());
        v.pop_back();
        std_v.pop_back();
        EXPECT_EQ(v, std_v);
    }

    sort_heap(v.begin(), v.end());
    sort_heap(std_v.begin(), std_v.end());
    EXPECT_EQ(v, std_v);
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(HeapTest, PushHeapBubblesAcrossMultipleLevelsAndStopsAtParent) {
    auto to_std = [](const vector<int>& input) {
        vector<int> result;
        for (int value: input) {
            result.push_back(value);
        }
        return result;
    };
    for (int value: {100, 0, 15, 12}) {
        vector<int> v{20, 16, 18, 8, 14, 9, 3, 2, 4, 1};
        auto expected = to_std(v);
        v.push_back(value);
        expected.push_back(value);
        push_heap(expected.begin(), expected.end());
        push_heap(v.begin(), v.end());
        for (size_t i = 0; i < v.size(); ++i) {
            EXPECT_EQ(v[i], expected[i]);
        }
        EXPECT_TRUE(is_heap(v.begin(), v.end()));
    }
    for (int value: {-100, 100, 3, 8}) {
        vector<int> v{1, 5, 3, 9, 7, 11};
        auto expected = to_std(v);
        v.push_back(value);
        expected.push_back(value);
        push_heap(expected.begin(), expected.end(), greater<>());
        push_heap(v.begin(), v.end(), greater<>());
        for (size_t i = 0; i < v.size(); ++i) {
            EXPECT_EQ(v[i], expected[i]);
        }
        EXPECT_TRUE(is_heap(v.begin(), v.end(), greater<>()));
    }
}

TEST(HeapTest, MakeAndPopCoverBothChildrenAndEarlyStop) {
    auto to_std = [](const vector<int>& input) {
        vector<int> result;
        for (int value: input) {
            result.push_back(value);
        }
        return result;
    };
    vector<vector<int>> inputs = {
            {2, 1},       {1, 2},          {3, 1, 2},
            {1, 2, 3},    {2, 3, 1},       {4, 1, 3, 2},
            {1, 3, 2, 4}, {5, 4, 3, 2, 1}, {10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0},
    };
    for (const auto& input: inputs) {
        for (int kind = 0; kind < 2; ++kind) {
            vector<int> v = input;
            vector<int> expected = to_std(input);
            if (kind == 0) {
                make_heap(v.begin(), v.end());
                make_heap(expected.begin(), expected.end());
                for (size_t i = 0; i < v.size(); ++i) {
                    EXPECT_EQ(v[i], expected[i]);
                }
                while (v.size() > 1) {
                    pop_heap(v.begin(), v.end());
                    pop_heap(expected.begin(), expected.end());
                    for (size_t i = 0; i < v.size(); ++i) {
                        EXPECT_EQ(v[i], expected[i]);
                    }
                    v.pop_back();
                    expected.pop_back();
                    EXPECT_TRUE(is_heap(v.begin(), v.end()));
                }
            } else {
                make_heap(v.begin(), v.end(), greater<>());
                make_heap(expected.begin(), expected.end(), greater<>());
                for (size_t i = 0; i < v.size(); ++i) {
                    EXPECT_EQ(v[i], expected[i]);
                }
                while (v.size() > 1) {
                    pop_heap(v.begin(), v.end(), greater<>());
                    pop_heap(expected.begin(), expected.end(), greater<>());
                    for (size_t i = 0; i < v.size(); ++i) {
                        EXPECT_EQ(v[i], expected[i]);
                    }
                    v.pop_back();
                    expected.pop_back();
                    EXPECT_TRUE(is_heap(v.begin(), v.end(), greater<>()));
                }
            }
        }
    }
}

TEST(HeapTest, DequePushAndPopBubblesBothWays) {
    deque<int> d{10, 8, 9, 4, 5, 6, 7};
    make_heap(d.begin(), d.end());
    for (int value: {1, 11, 7, 20}) {
        d.push_back(value);
        push_heap(d.begin(), d.end());
        EXPECT_TRUE(is_heap(d.begin(), d.end()));
    }
    while (d.size() > 1) {
        pop_heap(d.begin(), d.end());
        d.pop_back();
        EXPECT_TRUE(is_heap(d.begin(), d.end()));
    }

    deque<int> m{1, 3, 2, 7, 6, 5, 4};
    make_heap(m.begin(), m.end(), greater<>());
    for (int value: {10, 0, 4, -5}) {
        m.push_back(value);
        push_heap(m.begin(), m.end(), greater<>());
        EXPECT_TRUE(is_heap(m.begin(), m.end(), greater<>()));
    }
    while (m.size() > 1) {
        pop_heap(m.begin(), m.end(), greater<>());
        m.pop_back();
        EXPECT_TRUE(is_heap(m.begin(), m.end(), greater<>()));
    }
}

TEST(HeapTest, MakeHeapOfTwoOrdersAndDetectsUnsortedPair) {
    vector<int> ascending{1, 2};
    make_heap(ascending.begin(), ascending.end());
    EXPECT_EQ(ascending, (vector<int>{2, 1}));
    EXPECT_TRUE(is_heap(ascending.begin(), ascending.end()));
    vector<int> descending{2, 1};
    make_heap(descending.begin(), descending.end());
    EXPECT_EQ(descending, (vector<int>{2, 1}));
    vector<int> greater_pair{1, 2};
    make_heap(greater_pair.begin(), greater_pair.end(), greater<>{});
    EXPECT_EQ(greater_pair, (vector<int>{1, 2}));
    EXPECT_TRUE(is_heap(greater_pair.begin(), greater_pair.end(), greater<>{}));
}
