#include <NeForce/core/algorithm/shift.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
#include <helper/algorithm.hpp>
using namespace test;
using namespace neforce;

namespace {
    string make_value_string(int value) {
        string result("value-");
        char digits[16];
        int count = 0;
        if (value == 0) {
            result.push_back('0');
            return result;
        }
        while (value > 0) {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        }
        while (count > 0) {
            result.push_back(digits[--count]);
        }
        return result;
    }
} // namespace


TEST(RotateTest, BidirectionalList) {
    list<int> l{1, 3, 5, 2, 4, 6};
    auto mid = next(l.begin(), 3);
    rotate(l.begin(), mid, l.end());
    EXPECT_EQ(l, (list<int>{2, 4, 6, 1, 3, 5}));
}

TEST(CopyTest, BasicCopy) {
    vector<int> src = {1, 2, 3, 4, 5};
    vector<int> dst(5);
    auto end = copy(src.begin(), src.end(), dst.begin());
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst, src);
}

TEST(CopyTest, EmptyRange) {
    vector<int> empty;
    vector<int> dst;
    auto end = copy(empty.begin(), empty.end(), dst.begin());
    EXPECT_EQ(end, dst.begin());
}

TEST(CopyTest, NonContiguousIterators) {
    list<int> src = {10, 20, 30};
    list<int> dst(3);
    auto end = copy(src.begin(), src.end(), dst.begin());
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst, src);
}

TEST(CopyTest, MoveOnlyElements) {
    vector<move_only> src;
    src.emplace_back(1);
    src.emplace_back(2);
    vector<move_only> dst(2);
    auto end = copy(src.begin(), src.end(), dst.begin());
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst[0].value, 1);
    EXPECT_EQ(dst[1].value, 2);
}

TEST(CopyNTest, BasicCopyN) {
    vector<int> src = {1, 2, 3, 4, 5};
    vector<int> dst(3);
    auto result = copy_n(src.begin(), 3, dst.begin());
    EXPECT_EQ(result, dst.end());
    EXPECT_EQ(dst[0], 1);
    EXPECT_EQ(dst[1], 2);
    EXPECT_EQ(dst[2], 3);
}

TEST(CopyNTest, ZeroCount) {
    vector<int> src = {1, 2, 3};
    vector<int> dst;
    auto result = copy_n(src.begin(), 0, dst.begin());
    EXPECT_EQ(result, dst.begin());
}

TEST(CopyNTest, NonRandomAccess) {
    list<int> src = {100, 200, 300};
    vector<int> dst(2);
    auto result = copy_n(src.begin(), 2, dst.begin());
    EXPECT_EQ(result, dst.end());
    EXPECT_EQ(dst[0], 100);
    EXPECT_EQ(dst[1], 200);
}

TEST(CopyIfTest, EvenNumbers) {
    vector<int> src = {1, 2, 3, 4, 5};
    vector<int> dst(5);
    auto end = copy_if(src.begin(), src.end(), dst.begin(), [](int x) { return x % 2 == 0; });
    vector<int> expected = {2, 4};
    EXPECT_EQ(vector<int>(dst.begin(), end), expected);
}

TEST(CopyIfTest, AllPass) {
    vector<int> src = {1, 2, 3};
    vector<int> dst(3);
    auto end = copy_if(src.begin(), src.end(), dst.begin(), [](int) { return true; });
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst, src);
}

TEST(CopyIfTest, NonePass) {
    vector<int> src = {1, 2, 3};
    vector<int> dst(3);
    auto end = copy_if(src.begin(), src.end(), dst.begin(), [](int) { return false; });
    EXPECT_EQ(end, dst.begin());
}

TEST(CopyBackwardTest, Basic) {
    vector<int> src = {1, 2, 3, 4, 5};
    vector<int> dst(5);
    auto last = copy_backward(src.begin(), src.end(), dst.end());
    EXPECT_EQ(last, dst.begin());
    EXPECT_EQ(dst, src);
}

TEST(CopyBackwardTest, OverlapSafe) {
    vector<int> v = {1, 2, 3, 4, 5};
    copy_backward(v.begin(), v.begin() + 3, v.end());
    EXPECT_EQ(v, (vector<int>{1, 2, 1, 2, 3}));
}

TEST(CopyBackwardTest, Empty) {
    vector<int> empty;
    auto result = copy_backward(empty.begin(), empty.end(), empty.end());
    EXPECT_EQ(result, empty.begin());
}

TEST(MoveTest, BasicMove) {
    vector<string> src = {"hello", "world"};
    vector<string> dst(2);
    auto end = move(src.begin(), src.end(), dst.begin());
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst[0], "hello");
    EXPECT_EQ(dst[1], "world");
    EXPECT_TRUE(src[0].empty());
    EXPECT_TRUE(src[1].empty());
}

TEST(MoveTest, MoveOnly) {
    vector<move_only> src;
    src.emplace_back(1);
    src.emplace_back(2);
    vector<move_only> dst(2);
    move(src.begin(), src.end(), dst.begin());
    EXPECT_EQ(dst[0].value, 1);
    EXPECT_EQ(dst[1].value, 2);
    EXPECT_EQ(src[0].value, -1);
}

TEST(MoveTest, EmptyRange) {
    vector<int> empty;
    auto result = move(empty.begin(), empty.end(), empty.begin());
    EXPECT_EQ(result, empty.begin());
}

TEST(MoveBackwardTest, Basic) {
    vector<string> src = {"a", "b", "c", "d"};
    vector<string> dst(4);
    move_backward(src.begin(), src.end(), dst.end());
    EXPECT_EQ(dst[0], "a");
    EXPECT_EQ(dst[3], "d");
    EXPECT_TRUE(src[0].empty());
}

TEST(MoveBackwardTest, Overlap) {
    vector<string> v = {"1", "2", "3", "4", "5"};
    move_backward(v.begin(), v.begin() + 3, v.end());
    EXPECT_EQ(v[0], "");
    EXPECT_EQ(v[1], "");
    EXPECT_EQ(v[2], "1");
    EXPECT_EQ(v[3], "2");
    EXPECT_EQ(v[4], "3");
}

TEST(FillTest, Basic) {
    vector<int> v(5);
    fill(v.begin(), v.end(), 10);
    EXPECT_EQ(v, vector<int>(5, 10));
}

TEST(FillTest, Empty) {
    vector<int> v;
    fill(v.begin(), v.end(), 42);
    EXPECT_TRUE(v.empty());
}

TEST(FillNTest, Basic) {
    vector<int> v(5);
    auto it = fill_n(v.begin(), 3, 7);
    EXPECT_EQ(it, v.begin() + 3);
    EXPECT_EQ(v[0], 7);
    EXPECT_EQ(v[1], 7);
    EXPECT_EQ(v[2], 7);
    EXPECT_EQ(v[3], 0);
}

TEST(FillNTest, ZeroCount) {
    vector<int> v = {1, 2, 3};
    auto it = fill_n(v.begin(), 0, 99);
    EXPECT_EQ(it, v.begin());
    EXPECT_EQ(v[0], 1);
}

TEST(IterSwapTest, Basic) {
    int a = 1, b = 2;
    iter_swap(&a, &b);
    EXPECT_EQ(a, 2);
    EXPECT_EQ(b, 1);
}

TEST(IterSwapTest, SameElement) {
    int x = 5;
    iter_swap(&x, &x);
    EXPECT_EQ(x, 5);
}

TEST(SwapRangesTest, Basic) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {4, 5, 6};
    auto it = swap_ranges(v1.begin(), v1.end(), v2.begin());
    EXPECT_EQ(it, v2.end());
    EXPECT_EQ(v1, (vector<int>{4, 5, 6}));
    EXPECT_EQ(v2, (vector<int>{1, 2, 3}));
}

TEST(SwapRangesTest, DifferentLengths) {
    vector<int> v1 = {1, 2, 3, 4};
    vector<int> v2 = {10, 20};
    auto it = swap_ranges(v1.begin(), v1.begin() + 2, v2.begin());
    EXPECT_EQ(it, v2.end());
    EXPECT_EQ(v1[0], 10);
    EXPECT_EQ(v1[1], 20);
    EXPECT_EQ(v1[2], 3);
    EXPECT_EQ(v2[0], 1);
    EXPECT_EQ(v2[1], 2);
}

TEST(ForEachTest, Basic) {
    vector<int> v = {1, 2, 3};
    int sum = 0;
    for_each(v.begin(), v.end(), [&](int x) { sum += x; });
    EXPECT_EQ(sum, 6);
}

TEST(ForEachNTest, Basic) {
    vector<int> v = {10, 20, 30};
    int count = 0;
    auto it = for_each_n(v.begin(), 2, [&](int x) {
        count *= 10;
        count += x;
    });
    EXPECT_EQ(it, v.begin() + 2);
    EXPECT_EQ(count, 120);
}

TEST(GenerateTest, Basic) {
    vector<int> v(4);
    int n = 1;
    generate(v.begin(), v.end(), [&]() { return n++; });
    EXPECT_EQ(v, (vector<int>{1, 2, 3, 4}));
}

TEST(GenerateNTest, Basic) {
    vector<int> v(5);
    int counter = 10;
    auto it = generate_n(v.begin(), 3, [&]() { return counter += 2; });
    EXPECT_EQ(it, v.begin() + 3);
    EXPECT_EQ(v[0], 12);
    EXPECT_EQ(v[1], 14);
    EXPECT_EQ(v[2], 16);
}

TEST(ReplaceTest, Basic) {
    vector<int> v = {1, 2, 3, 2, 4};
    replace(v.begin(), v.end(), 2, 99);
    EXPECT_EQ(v, (vector<int>{1, 99, 3, 99, 4}));
}

TEST(ReplaceIfTest, EvenToZero) {
    vector<int> v = {1, 2, 3, 4, 5};
    replace_if(v.begin(), v.end(), [](int x) { return x % 2 == 0; }, 0);
    EXPECT_EQ(v, (vector<int>{1, 0, 3, 0, 5}));
}

TEST(ReplaceCopyTest, Basic) {
    vector<int> src = {1, 2, 3, 2, 1};
    vector<int> dst(5);
    auto end = replace_copy(src.begin(), src.end(), dst.begin(), 2, 9);
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst, (vector<int>{1, 9, 3, 9, 1}));
}

TEST(ReplaceCopyIfTest, CopyOdd) {
    vector<int> src = {1, 2, 3, 4, 5};
    vector<int> dst(5);
    auto end = replace_copy_if(src.begin(), src.end(), dst.begin(), [](int x) { return x % 2 != 0; }, -1);
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst, (vector<int>{-1, 2, -1, 4, -1}));
}

TEST(ReverseTest, RandomAccess) {
    vector<int> v = {1, 2, 3, 4, 5};
    reverse(v.begin(), v.end());
    EXPECT_EQ(v, (vector<int>{5, 4, 3, 2, 1}));
}

TEST(ReverseTest, Bidirectional) {
    list<int> l = {10, 20, 30};
    reverse(l.begin(), l.end());
    EXPECT_EQ(l, (list<int>{30, 20, 10}));
}

TEST(ReverseTest, Empty) {
    vector<int> v;
    reverse(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(RotateTest, Basic) {
    vector<int> v = {1, 2, 3, 4, 5};
    auto it = rotate(v.begin(), v.begin() + 2, v.end());
    EXPECT_EQ(it, v.begin() + 3);
    EXPECT_EQ(v, (vector<int>{3, 4, 5, 1, 2}));
}

TEST(RotateTest, MiddleAtBegin) {
    vector<int> v = {1, 2, 3};
    auto it = rotate(v.begin(), v.begin(), v.end());
    EXPECT_EQ(it, v.end());
    EXPECT_EQ(v, (vector<int>{1, 2, 3}));
}

TEST(RotateTest, MiddleAtEnd) {
    vector<int> v = {1, 2, 3};
    auto it = rotate(v.begin(), v.end(), v.end());
    EXPECT_EQ(it, v.begin());
    EXPECT_EQ(v, (vector<int>{1, 2, 3}));
}

TEST(RotateCopyTest, Basic) {
    vector<int> src = {1, 2, 3, 4, 5};
    vector<int> dst(5);
    auto end = rotate_copy(src.begin(), src.begin() + 2, src.end(), dst.begin());
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst, (vector<int>{3, 4, 5, 1, 2}));
}

TEST(ShiftLeftTest, BasicShift) {
    vector<string> v = {"a", "b", "c", "d", "e"};
    auto new_end = shift_left(v.begin(), v.end(), 2);
    EXPECT_EQ(new_end, v.begin() + 3);
    EXPECT_EQ(v[0], "c");
    EXPECT_EQ(v[1], "d");
    EXPECT_EQ(v[2], "e");
}

TEST(ShiftLeftTest, ShiftZero) {
    vector<int> v = {1, 2, 3};
    auto new_end = shift_left(v.begin(), v.end(), 0);
    EXPECT_EQ(new_end, v.end());
    EXPECT_EQ(v[0], 1);
}

TEST(ShiftLeftTest, ShiftExceedsSize) {
    vector<int> v = {1, 2, 3};
    auto new_end = shift_left(v.begin(), v.end(), 10);
    EXPECT_EQ(new_end, v.begin());
}

TEST(ShiftRightTest, BasicShift) {
    vector<string> v = {"a", "b", "c", "d", "e"};
    auto new_first = shift_right(v.begin(), v.end(), 2);
    EXPECT_EQ(new_first, v.begin() + 2);
    EXPECT_EQ(v[2], "a");
    EXPECT_EQ(v[3], "b");
    EXPECT_EQ(v[4], "c");
}

TEST(ShiftRightTest, ShiftZero) {
    vector<int> v = {1, 2, 3};
    auto new_first = shift_right(v.begin(), v.end(), 0);
    EXPECT_EQ(new_first, v.begin());
    EXPECT_EQ(v[0], 1);
}

TEST(ShiftRightTest, ShiftExceedsSize) {
    vector<int> v = {1, 2, 3};
    auto new_first = shift_right(v.begin(), v.end(), 5);
    EXPECT_EQ(new_first, v.end());
}

TEST(TransformUnaryTest, Square) {
    vector<int> src = {1, 2, 3};
    vector<int> dst(3);
    auto end = transform(src.begin(), src.end(), dst.begin(), [](int x) { return x * x; });
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst, (vector<int>{1, 4, 9}));
}

TEST(TransformBinaryTest, Add) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {4, 5, 6};
    vector<int> dst(3);
    auto end = transform(v1.begin(), v1.end(), v2.begin(), dst.begin(), plus<>{});
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst, (vector<int>{5, 7, 9}));
}

TEST(UniqueCopyTest, Basic) {
    vector<int> src = {1, 1, 2, 2, 3, 3};
    vector<int> dst(10);
    auto end = unique_copy(src.begin(), src.end(), dst.begin());
    EXPECT_EQ(vector<int>(dst.begin(), end), (vector<int>{1, 2, 3}));
}

TEST(UniqueCopyTest, WithPredicate) {
    vector<int> src = {1, 2, 4, 6, 7};
    vector<int> dst(10);
    auto end = unique_copy(src.begin(), src.end(), dst.begin(), [](int a, int b) { return b - a <= 1; });
    EXPECT_EQ(vector<int>(dst.begin(), end), (vector<int>{1, 4, 6}));
}

TEST(UniqueTest, Basic) {
    vector<string> v = {"a", "a", "b", "b", "c"};
    auto new_end = unique(v.begin(), v.end());
    EXPECT_EQ(new_end, v.begin() + 3);
    EXPECT_EQ(v[0], "a");
    EXPECT_EQ(v[1], "b");
    EXPECT_EQ(v[2], "c");
}

TEST(UniqueTest, NoDuplicates) {
    vector<int> v = {1, 2, 3};
    auto new_end = unique(v.begin(), v.end());
    EXPECT_EQ(new_end, v.end());
    EXPECT_EQ(v, (vector<int>{1, 2, 3}));
}

TEST(UniqueTest, WithPredicate) {
    vector<int> v = {1, 1, 2, 3, 3, 4};
    auto new_end = unique(v.begin(), v.end(), equal_to<>{});
    EXPECT_EQ(new_end, v.begin() + 4);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(v[1], 2);
    EXPECT_EQ(v[2], 3);
    EXPECT_EQ(v[3], 4);
}

TEST(UniqueTest, MoveOnly) {
    vector<move_only> v;
    v.emplace_back(1);
    v.emplace_back(1);
    v.emplace_back(2);
    auto new_end = unique(v.begin(), v.end());
    EXPECT_EQ(new_end, v.begin() + 2);
    EXPECT_EQ(v[0].value, 1);
    EXPECT_EQ(v[1].value, 2);
    EXPECT_EQ(v[2].value, -1);
}

TEST(CopyBackwardTest, NonTrivialStrings) {
    vector<string> values;
    for (int i = 0; i < 32; ++i) {
        values.push_back(make_value_string(i));
    }
    const auto expected = values;
    copy_backward(values.begin(), values.begin() + 31, values.end());
    EXPECT_EQ(values[0], expected[0]);
    for (size_t i = 1; i < values.size(); ++i) {
        EXPECT_EQ(values[i], expected[i - 1]) << "i=" << i;
    }
}

TEST(CopyTest, NonTrivialStrings) {
    vector<string> source;
    vector<string> destination;
    for (int i = 0; i < 16; ++i) {
        source.push_back(make_value_string(i));
    }
    destination.resize(source.size());
    copy(source.begin(), source.end(), destination.begin());
    EXPECT_EQ(source, destination);
}

TEST(MoveTest, ContiguousTrivialElementsUseBulkMovePath) {
    vector<int> src{1, 2, 3, 4};
    vector<int> dst(4, -1);
    auto end = move(src.begin(), src.end(), dst.begin());
    EXPECT_EQ(end, dst.end());
    EXPECT_EQ(dst, (vector<int>{1, 2, 3, 4}));
}

TEST(RotateTest, BidirectionalBoundaryMidpoints) {
    list<int> at_begin{1, 2};
    rotate(at_begin.begin(), at_begin.begin(), at_begin.end());
    EXPECT_EQ(at_begin, (list<int>{1, 2}));

    list<int> at_end{1, 2};
    rotate(at_end.begin(), at_end.end(), at_end.end());
    EXPECT_EQ(at_end, (list<int>{1, 2}));

    list<int> empty;
    rotate(empty.begin(), empty.begin(), empty.end());
    EXPECT_TRUE(empty.empty());
}

TEST(UniqueCopyTest, EmptyRangeReturnsResult) {
    vector<int> empty;
    vector<int> dst{42};
    auto end = unique_copy(empty.begin(), empty.end(), dst.begin());
    EXPECT_EQ(end, dst.begin());
    EXPECT_EQ(dst.front(), 42);
    auto pred_end = unique_copy(empty.begin(), empty.end(), dst.begin(), equal_to<>{});
    EXPECT_EQ(pred_end, dst.begin());
}

TEST(ShiftTest, ZeroShiftLeavesMoveOnlyElementsUntouched) {
    vector<move_only> left;
    left.emplace_back(7);
    left.emplace_back(8);
    auto left_end = shift_left(left.begin(), left.end(), 0);
    EXPECT_EQ(left_end, left.end());
    EXPECT_EQ(left[0].value, 7);
    EXPECT_EQ(left[1].value, 8);

    vector<move_only> right;
    right.emplace_back(9);
    right.emplace_back(10);
    auto right_first = shift_right(right.begin(), right.end(), 0);
    EXPECT_EQ(right_first, right.begin());
    EXPECT_EQ(right[0].value, 9);
    EXPECT_EQ(right[1].value, 10);
}
