#include <NeForce/core/algorithm/merge.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/numeric/random/mt.hpp>
#include <gtest/gtest.h>
#include <helper/algorithm.hpp>
using namespace test;
using namespace neforce;

namespace {
    template <typename Iterator>
    class input_iterator_wrapper {
    public:
        using value_type = typename iterator_traits<Iterator>::value_type;
        using difference_type = typename iterator_traits<Iterator>::difference_type;
        using pointer = value_type*;
        using reference = value_type&;
        using iterator_category = input_iterator_tag;

        input_iterator_wrapper() :
        it_() {}
        explicit input_iterator_wrapper(Iterator it) :
        it_(it) {}

        value_type operator*() const { return *it_; }
        input_iterator_wrapper& operator++() {
            ++it_;
            return *this;
        }
        input_iterator_wrapper operator++(int) {
            auto tmp = *this;
            ++it_;
            return tmp;
        }
        bool operator==(const input_iterator_wrapper& other) const { return it_ == other.it_; }
        bool operator!=(const input_iterator_wrapper& other) const { return !(*this == other); }

    private:
        Iterator it_;
    };

    template <typename Iterator>
    input_iterator_wrapper<Iterator> make_input_wrapper(Iterator it) {
        return input_iterator_wrapper<Iterator>(it);
    }
} // namespace


TEST(MergeTest, BasicMergeInt) {
    vector<int> a{1, 3, 5, 7};
    vector<int> b{2, 4, 6, 8};
    vector<int> result(8);
    merge(a.begin(), a.end(), b.begin(), b.end(), result.begin());
    EXPECT_EQ(result, (vector<int>{1, 2, 3, 4, 5, 6, 7, 8}));
}

TEST(MergeTest, EmptyRanges) {
    vector<int> a;
    vector<int> b{1, 2, 3};
    vector<int> r1(3);
    merge(a.begin(), a.end(), b.begin(), b.end(), r1.begin());
    EXPECT_EQ(r1, b);

    vector<int> r2(3);
    merge(b.begin(), b.end(), a.begin(), a.end(), r2.begin());
    EXPECT_EQ(r2, b);

    vector<int> r3(0);
    merge(a.begin(), a.end(), a.begin(), a.end(), r3.begin());
    EXPECT_TRUE(r3.empty());
}

TEST(MergeTest, Stability) {
    vector<stable_element> first{{1, 10}, {2, 20}, {2, 21}, {3, 30}};
    vector<stable_element> second{{2, 40}, {2, 41}, {4, 50}};
    vector<stable_element> result(7);
    merge(first.begin(), first.end(), second.begin(), second.end(), result.begin(), compare_stable{});
    vector<int> expected_ids{10, 20, 21, 40, 41, 30, 50};
    vector<int> got_ids;
    for (const auto& e: result) {
        got_ids.push_back(e.id);
    }
    EXPECT_EQ(got_ids, expected_ids);
}

TEST(MergeTest, TransparentComparator) {
    vector<int> a{1, 3, 5};
    vector<long> b{2L, 4L, 6L};
    vector<long> result(6);
    merge(a.begin(), a.end(), b.begin(), b.end(), result.begin());
    EXPECT_EQ(result, (vector<long>{1, 2, 3, 4, 5, 6}));
}

TEST(MergeTest, InputIterator) {
    vector<int> a{10, 30, 50};
    vector<int> b{20, 40, 60};
    vector<int> result(6);
    auto ia = make_input_wrapper(a.begin());
    auto ea = make_input_wrapper(a.end());
    auto ib = make_input_wrapper(b.begin());
    auto eb = make_input_wrapper(b.end());
    merge(ia, ea, ib, eb, result.begin());
    EXPECT_EQ(result, (vector<int>{10, 20, 30, 40, 50, 60}));
}

TEST(MergeTest, CustomComparator) {
    vector<int> a{5, 4, 3, 2};
    vector<int> b{8, 6, 1};
    sort(a.begin(), a.end(), greater<int>());
    sort(b.begin(), b.end(), greater<int>());
    vector<int> result(7);
    merge(a.begin(), a.end(), b.begin(), b.end(), result.begin(), greater<int>());
    vector<int> expected{8, 6, 5, 4, 3, 2, 1};
    EXPECT_EQ(result, expected);
}

TEST(MergeTest, ReturnsFirstUnwrittenPositionAndLeavesGuardsUntouched) {
    const int first[] = {-4, 2, 2};
    const int second[] = {-5, 2, 9, 10};
    int destination[] = {71, 0, 0, 0, 0, 0, 0, 0, 79};
    const auto result = merge(first, first + 3, second, second + 4, destination + 1);
    EXPECT_EQ(result, destination + 8);
    EXPECT_EQ(destination[0], 71);
    EXPECT_EQ(destination[8], 79);
    const int expected[] = {-5, -4, 2, 2, 2, 9, 10};
    for (size_t i = 0; i < 7; ++i) {
        EXPECT_EQ(destination[i + 1], expected[i]) << i;
    }
    EXPECT_EQ(merge(first, first, second, second, destination + 1), destination + 1);
}

TEST(MergeTest, InplaceMergeSupportsOneElementHalfAndDescendingOrder) {
    int values[] = {99, 12, 15, 12, 12, -2, -99};
    inplace_merge(values + 1, values + 2, values + 6, greater<int>{});
    const int expected[] = {99, 15, 12, 12, 12, -2, -99};
    for (size_t i = 0; i < 7; ++i) {
        EXPECT_EQ(values[i], expected[i]) << i;
    }
}
