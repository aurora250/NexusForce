#include <NeForce/core/algorithm/numeric.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/container/array.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ArrayTest, DefaultConstructor) {
    array<int, 5> arr;
    EXPECT_EQ(arr.size(), 5);
    EXPECT_FALSE(arr.empty());
    EXPECT_EQ(arr.max_size(), 5);
}

TEST(ArrayTest, InitializerListConstructor) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    EXPECT_EQ(arr[0], 1);
    EXPECT_EQ(arr[1], 2);
    EXPECT_EQ(arr[2], 3);
    EXPECT_EQ(arr[3], 4);
    EXPECT_EQ(arr[4], 5);
}

TEST(ArrayTest, InitializerListConstructorPartial) {
    array<int, 5> arr = {1, 2, 3};
    EXPECT_EQ(arr[0], 1);
    EXPECT_EQ(arr[1], 2);
    EXPECT_EQ(arr[2], 3);
}

TEST(ArrayTest, CopyConstructor) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2(arr1);
    EXPECT_EQ(arr2[0], 1);
    EXPECT_EQ(arr2[1], 2);
    EXPECT_EQ(arr2[2], 3);
}

TEST(ArrayTest, CopyAssignment) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2 = {4, 5, 6};
    arr2 = arr1;
    EXPECT_EQ(arr2[0], 1);
    EXPECT_EQ(arr2[1], 2);
    EXPECT_EQ(arr2[2], 3);
}

TEST(ArrayTest, MoveConstructor) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2(move(arr1));
    EXPECT_EQ(arr2[0], 1);
    EXPECT_EQ(arr2[1], 2);
    EXPECT_EQ(arr2[2], 3);
}

TEST(ArrayTest, MoveAssignment) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2 = {4, 5, 6};
    arr2 = move(arr1);
    EXPECT_EQ(arr2[0], 1);
    EXPECT_EQ(arr2[1], 2);
    EXPECT_EQ(arr2[2], 3);
}

TEST(ArrayTest, BeginEnd) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    auto it = arr.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    auto end_it = arr.end();
    EXPECT_EQ(end_it - arr.begin(), 5);
}

TEST(ArrayTest, ConstBeginEnd) {
    const array<int, 5> arr = {1, 2, 3, 4, 5};
    auto it = arr.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    auto end_it = arr.end();
    EXPECT_EQ(end_it - arr.begin(), 5);
}

TEST(ArrayTest, ReverseBeginEnd) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    auto rit = arr.rbegin();
    EXPECT_EQ(*rit, 5);
    ++rit;
    EXPECT_EQ(*rit, 4);
    auto rend_it = arr.rend();
    EXPECT_EQ(rend_it - arr.rbegin(), 5);
}

TEST(ArrayTest, ConstReverseBeginEnd) {
    const array<int, 5> arr = {1, 2, 3, 4, 5};
    auto rit = arr.rbegin();
    EXPECT_EQ(*rit, 5);
    ++rit;
    EXPECT_EQ(*rit, 4);
    auto rend_it = arr.rend();
    EXPECT_EQ(rend_it - arr.rbegin(), 5);
}

TEST(ArrayTest, CbeginCend) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    auto it = arr.cbegin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    auto end_it = arr.cend();
    EXPECT_EQ(end_it - arr.cbegin(), 5);
}

TEST(ArrayTest, CrbeginCrend) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    auto rit = arr.crbegin();
    EXPECT_EQ(*rit, 5);
    ++rit;
    EXPECT_EQ(*rit, 4);
    auto rend_it = arr.crend();
    EXPECT_EQ(rend_it - arr.crbegin(), 5);
}

TEST(ArrayTest, Size) {
    array<int, 5> arr;
    EXPECT_EQ(arr.size(), 5);
}

TEST(ArrayTest, MaxSize) {
    array<int, 5> arr;
    EXPECT_EQ(arr.max_size(), 5);
}

TEST(ArrayTest, Empty) {
    array<int, 5> arr;
    EXPECT_FALSE(arr.empty());
}

TEST(ArrayTest, At) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    EXPECT_EQ(arr.at(0), 1);
    EXPECT_EQ(arr.at(4), 5);
    arr.at(2) = 10;
    EXPECT_EQ(arr.at(2), 10);
}

TEST(ArrayTest, ConstAt) {
    const array<int, 5> arr = {1, 2, 3, 4, 5};
    EXPECT_EQ(arr.at(0), 1);
    EXPECT_EQ(arr.at(4), 5);
}

TEST(ArrayTest, SubscriptOperator) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    EXPECT_EQ(arr[0], 1);
    EXPECT_EQ(arr[4], 5);
    arr[2] = 10;
    EXPECT_EQ(arr[2], 10);
}

TEST(ArrayTest, ConstSubscriptOperator) {
    const array<int, 5> arr = {1, 2, 3, 4, 5};
    EXPECT_EQ(arr[0], 1);
    EXPECT_EQ(arr[4], 5);
}

TEST(ArrayTest, Front) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    EXPECT_EQ(arr.front(), 1);
    arr.front() = 10;
    EXPECT_EQ(arr.front(), 10);
}

TEST(ArrayTest, ConstFront) {
    const array<int, 5> arr = {1, 2, 3, 4, 5};
    EXPECT_EQ(arr.front(), 1);
}

TEST(ArrayTest, Back) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    EXPECT_EQ(arr.back(), 5);
    arr.back() = 10;
    EXPECT_EQ(arr.back(), 10);
}

TEST(ArrayTest, ConstBack) {
    const array<int, 5> arr = {1, 2, 3, 4, 5};
    EXPECT_EQ(arr.back(), 5);
}

TEST(ArrayTest, Data) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    int* ptr = arr.data();
    EXPECT_EQ(*ptr, 1);
    EXPECT_EQ(*(ptr + 4), 5);
    ptr[0] = 10;
    EXPECT_EQ(arr[0], 10);
}

TEST(ArrayTest, ConstData) {
    const array<int, 5> arr = {1, 2, 3, 4, 5};
    const int* ptr = arr.data();
    EXPECT_EQ(*ptr, 1);
    EXPECT_EQ(*(ptr + 4), 5);
}

TEST(ArrayTest, Fill) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    arr.fill(42);
    for (size_t i = 0; i < arr.size(); ++i) {
        EXPECT_EQ(arr[i], 42);
    }
}

TEST(ArrayTest, Swap) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2 = {4, 5, 6};
    arr1.swap(arr2);
    EXPECT_EQ(arr1[0], 4);
    EXPECT_EQ(arr1[1], 5);
    EXPECT_EQ(arr1[2], 6);
    EXPECT_EQ(arr2[0], 1);
    EXPECT_EQ(arr2[1], 2);
    EXPECT_EQ(arr2[2], 3);
}

TEST(ArrayTest, EqualTo) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2 = {1, 2, 3};
    array<int, 3> arr3 = {4, 5, 6};
    EXPECT_TRUE(arr1.equal_to(arr2));
    EXPECT_FALSE(arr1.equal_to(arr3));
}

TEST(ArrayTest, LessThan) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2 = {1, 2, 4};
    array<int, 3> arr3 = {1, 2, 2};
    EXPECT_TRUE(arr1.less_than(arr2));
    EXPECT_FALSE(arr1.less_than(arr3));
    EXPECT_FALSE(arr2.less_than(arr1));
}

TEST(ArrayTest, EqualityOperator) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2 = {1, 2, 3};
    array<int, 3> arr3 = {4, 5, 6};
    EXPECT_TRUE(arr1 == arr2);
    EXPECT_FALSE(arr1 == arr3);
}

TEST(ArrayTest, InequalityOperator) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2 = {4, 5, 6};
    EXPECT_TRUE(arr1 != arr2);
}

TEST(ArrayTest, LessThanOperator) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2 = {1, 2, 4};
    EXPECT_TRUE(arr1 < arr2);
}

TEST(ArrayTest, GreaterThanOperator) {
    array<int, 3> arr1 = {1, 2, 4};
    array<int, 3> arr2 = {1, 2, 3};
    EXPECT_TRUE(arr1 > arr2);
}

TEST(ArrayTest, LessThanOrEqualOperator) {
    array<int, 3> arr1 = {1, 2, 3};
    array<int, 3> arr2 = {1, 2, 4};
    array<int, 3> arr3 = {1, 2, 3};
    EXPECT_TRUE(arr1 <= arr2);
    EXPECT_TRUE(arr1 <= arr3);
}

TEST(ArrayTest, GreaterThanOrEqualOperator) {
    array<int, 3> arr1 = {1, 2, 4};
    array<int, 3> arr2 = {1, 2, 3};
    array<int, 3> arr3 = {1, 2, 4};
    EXPECT_TRUE(arr1 >= arr2);
    EXPECT_TRUE(arr1 >= arr3);
}

TEST(ArrayTest, IteratorDereference) {
    array<int, 3> arr = {10, 20, 30};
    auto it = arr.begin();
    EXPECT_EQ(*it, 10);
}

TEST(ArrayTest, IteratorIncrement) {
    array<int, 3> arr = {10, 20, 30};
    auto it = arr.begin();
    ++it;
    EXPECT_EQ(*it, 20);
}

TEST(ArrayTest, IteratorDecrement) {
    array<int, 3> arr = {10, 20, 30};
    auto it = arr.end();
    --it;
    EXPECT_EQ(*it, 30);
}

TEST(ArrayTest, IteratorAdvance) {
    array<int, 5> arr = {10, 20, 30, 40, 50};
    auto it = arr.begin();
    it += 3;
    EXPECT_EQ(*it, 40);
}

TEST(ArrayTest, IteratorDistance) {
    array<int, 5> arr = {10, 20, 30, 40, 50};
    auto it1 = arr.begin();
    auto it2 = arr.end();
    EXPECT_EQ(it2 - it1, 5);
}

TEST(ArrayTest, IteratorSubscript) {
    array<int, 5> arr = {10, 20, 30, 40, 50};
    auto it = arr.begin();
    EXPECT_EQ(it[2], 30);
    EXPECT_EQ(it[4], 50);
}

TEST(ArrayTest, IteratorEquality) {
    array<int, 3> arr = {10, 20, 30};
    auto it1 = arr.begin();
    auto it2 = arr.begin();
    auto it3 = arr.end();
    EXPECT_TRUE(it1 == it2);
    EXPECT_FALSE(it1 == it3);
}

TEST(ArrayTest, IteratorInequality) {
    array<int, 3> arr = {10, 20, 30};
    auto it1 = arr.begin();
    auto it2 = arr.end();
    EXPECT_TRUE(it1 != it2);
}

TEST(ArrayTest, IteratorLessThan) {
    array<int, 3> arr = {10, 20, 30};
    auto it1 = arr.begin();
    auto it2 = arr.end();
    EXPECT_TRUE(it1 < it2);
}

TEST(ArrayTest, IteratorGreaterThan) {
    array<int, 3> arr = {10, 20, 30};
    auto it1 = arr.end();
    auto it2 = arr.begin();
    EXPECT_TRUE(it1 > it2);
}

TEST(ArrayTest, IteratorBase) {
    array<int, 3> arr = {10, 20, 30};
    auto it = arr.begin();
    EXPECT_EQ(*(it.base()), 10);
}

TEST(ArrayTest, IteratorContainer) {
    array<int, 3> arr = {10, 20, 30};
    auto it = arr.begin();
    EXPECT_EQ(it.container(), &arr);
}

TEST(ArrayTest, ConstIteratorDereference) {
    const array<int, 3> arr = {10, 20, 30};
    auto it = arr.begin();
    EXPECT_EQ(*it, 10);
}

TEST(ArrayTest, ConstIteratorIncrement) {
    const array<int, 3> arr = {10, 20, 30};
    auto it = arr.begin();
    ++it;
    EXPECT_EQ(*it, 20);
}

TEST(ArrayTest, ConstIteratorDecrement) {
    const array<int, 3> arr = {10, 20, 30};
    auto it = arr.end();
    --it;
    EXPECT_EQ(*it, 30);
}

TEST(ArrayTest, ConstIteratorAdvance) {
    const array<int, 5> arr = {10, 20, 30, 40, 50};
    auto it = arr.begin();
    it += 3;
    EXPECT_EQ(*it, 40);
}

TEST(ArrayTest, ConstIteratorDistance) {
    const array<int, 5> arr = {10, 20, 30, 40, 50};
    auto it1 = arr.begin();
    auto it2 = arr.end();
    EXPECT_EQ(it2 - it1, 5);
}

TEST(ArrayTest, ConstIteratorSubscript) {
    const array<int, 5> arr = {10, 20, 30, 40, 50};
    auto it = arr.begin();
    EXPECT_EQ(it[2], 30);
    EXPECT_EQ(it[4], 50);
}

TEST(ArrayTest, RangeBasedForLoop) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    int sum = 0;
    for (auto& val: arr) {
        sum += val;
    }
    EXPECT_EQ(sum, 15);
}

TEST(ArrayTest, ConstRangeBasedForLoop) {
    const array<int, 5> arr = {1, 2, 3, 4, 5};
    int sum = 0;
    for (const auto& val: arr) {
        sum += val;
    }
    EXPECT_EQ(sum, 15);
}

TEST(ArrayTest, GetLvalue) {
    array<int, 3> arr = {10, 20, 30};
    EXPECT_EQ(get<0>(arr), 10);
    EXPECT_EQ(get<1>(arr), 20);
    EXPECT_EQ(get<2>(arr), 30);
    get<0>(arr) = 100;
    EXPECT_EQ(arr[0], 100);
}

TEST(ArrayTest, GetConstLvalue) {
    const array<int, 3> arr = {10, 20, 30};
    EXPECT_EQ(get<0>(arr), 10);
    EXPECT_EQ(get<1>(arr), 20);
    EXPECT_EQ(get<2>(arr), 30);
}

TEST(ArrayTest, GetRvalue) {
    int val = get<0>(array<int, 3>{10, 20, 30});
    EXPECT_EQ(val, 10);
}

TEST(ArrayTest, GetConstRvalue) {
    auto arr = []() -> const array<int, 3> { return {10, 20, 30}; };
    const array<int, 3>&& held = arr();
    const int&& val = get<0>(move(held));
    EXPECT_EQ(val, 10);
}

TEST(ArrayTest, TupleSize) {
    using arr_type = array<int, 5>;
    EXPECT_EQ(tuple_size<arr_type>::value, 5);
    EXPECT_EQ(tuple_size_v<arr_type>, 5);
}

TEST(ArrayTest, TupleSizeConst) {
    using arr_type = const array<int, 5>;
    EXPECT_EQ(tuple_size<arr_type>::value, 5);
    EXPECT_EQ(tuple_size_v<arr_type>, 5);
}

TEST(ArrayTest, TupleElement) {
    using arr_type = array<int, 5>;
    EXPECT_TRUE((is_same_v<tuple_element_t<0, arr_type>, int>) );
    EXPECT_TRUE((is_same_v<tuple_element_t<4, arr_type>, int>) );
}

TEST(ArrayTest, StructuredBinding) {
    array<int, 3> arr = {1, 2, 3};
    auto& [a, b, c] = arr;
    EXPECT_EQ(a, 1);
    EXPECT_EQ(b, 2);
    EXPECT_EQ(c, 3);
    a = 10;
    EXPECT_EQ(arr[0], 10);
}

TEST(ArrayTest, ConstStructuredBinding) {
    const array<int, 3> arr = {1, 2, 3};
    const auto& [a, b, c] = arr;
    EXPECT_EQ(a, 1);
    EXPECT_EQ(b, 2);
    EXPECT_EQ(c, 3);
}

TEST(ArrayZeroTest, DefaultConstructor) {
    array<int, 0> arr;
    EXPECT_EQ(arr.size(), 0);
    EXPECT_TRUE(arr.empty());
    EXPECT_EQ(arr.max_size(), 0);
}

TEST(ArrayZeroTest, IteratorDefaultConstructed) {
    using iterator = array<int, 0>::iterator;
    iterator it;
    EXPECT_EQ(it, iterator{});
}

TEST(ArrayZeroTest, ConstIteratorDefaultConstructed) {
    using const_iterator = array<int, 0>::const_iterator;
    const_iterator it;
    EXPECT_EQ(it, const_iterator{});
}

TEST(ArrayZeroTest, BeginEnd) {
    array<int, 0> arr;
    EXPECT_EQ(arr.begin(), arr.end());
}

TEST(ArrayZeroTest, ConstBeginEnd) {
    const array<int, 0> arr;
    EXPECT_EQ(arr.begin(), arr.end());
}

TEST(ArrayZeroTest, ReverseBeginEnd) {
    array<int, 0> arr;
    EXPECT_EQ(arr.rbegin(), arr.rend());
}

TEST(ArrayZeroTest, ConstReverseBeginEnd) {
    const array<int, 0> arr;
    EXPECT_EQ(arr.rbegin(), arr.rend());
}

TEST(ArrayZeroTest, CbeginCend) {
    array<int, 0> arr;
    EXPECT_EQ(arr.cbegin(), arr.cend());
}

TEST(ArrayZeroTest, CrbeginCrend) {
    array<int, 0> arr;
    EXPECT_EQ(arr.crbegin(), arr.crend());
}

TEST(ArrayZeroTest, Data) {
    array<int, 0> arr;
    EXPECT_EQ(arr.data(), nullptr);
}

TEST(ArrayZeroTest, ConstData) {
    const array<int, 0> arr;
    EXPECT_EQ(arr.data(), nullptr);
}

TEST(ArrayZeroTest, Fill) {
    array<int, 0> arr;
    arr.fill(42);
    SUCCEED();
}

TEST(ArrayZeroTest, Swap) {
    array<int, 0> arr1;
    array<int, 0> arr2;
    arr1.swap(arr2);
    SUCCEED();
}

TEST(ArrayZeroTest, EqualTo) {
    array<int, 0> arr1;
    array<int, 0> arr2;
    EXPECT_TRUE(arr1.equal_to(arr2));
}

TEST(ArrayZeroTest, LessThan) {
    array<int, 0> arr1;
    array<int, 0> arr2;
    EXPECT_FALSE(arr1.less_than(arr2));
}

TEST(ArrayZeroTest, EqualityOperator) {
    array<int, 0> arr1;
    array<int, 0> arr2;
    EXPECT_TRUE(arr1 == arr2);
}

TEST(ArrayZeroTest, NonDefaultConstructibleType) {
    struct NonDefault {
        NonDefault() = delete;
        explicit NonDefault(int) {}
    };
    array<NonDefault, 0> arr;
    EXPECT_EQ(arr.size(), 0);
}

TEST(ArrayTest, StringType) {
    array<string, 3> arr = {"hello", "world", "test"};
    EXPECT_EQ(arr[0], "hello");
    EXPECT_EQ(arr[1], "world");
    EXPECT_EQ(arr[2], "test");
    arr[0] = "modified";
    EXPECT_EQ(arr[0], "modified");
}

TEST(ArrayTest, StringCopy) {
    array<string, 2> arr1 = {"abc", "def"};
    array<string, 2> arr2 = arr1;
    EXPECT_EQ(arr2[0], "abc");
    EXPECT_EQ(arr2[1], "def");
}

TEST(ArrayTest, StringMove) {
    array<string, 2> arr1 = {"abc", "def"};
    array<string, 2> arr2 = move(arr1);
    EXPECT_EQ(arr2[0], "abc");
    EXPECT_EQ(arr2[1], "def");
}

TEST(ArrayTest, StringSwap) {
    array<string, 2> arr1 = {"abc", "def"};
    array<string, 2> arr2 = {"ghi", "jkl"};
    arr1.swap(arr2);
    EXPECT_EQ(arr1[0], "ghi");
    EXPECT_EQ(arr1[1], "jkl");
    EXPECT_EQ(arr2[0], "abc");
    EXPECT_EQ(arr2[1], "def");
}

TEST(ArrayTest, LargeArray) {
    constexpr size_t large_size = 1000;
    array<int, large_size> arr;
    arr.fill(7);
    for (size_t i = 0; i < large_size; ++i) {
        EXPECT_EQ(arr[i], 7);
    }
    EXPECT_EQ(arr.size(), large_size);
}

TEST(ArrayTest, IteratorPostIncrement) {
    array<int, 3> arr = {10, 20, 30};
    auto it = arr.begin();
    auto old = it++;
    EXPECT_EQ(*old, 10);
    EXPECT_EQ(*it, 20);
}

TEST(ArrayTest, IteratorPostDecrement) {
    array<int, 3> arr = {10, 20, 30};
    auto it = arr.end();
    auto old = it--;
    EXPECT_EQ(old, arr.end());
    EXPECT_EQ(*it, 30);
}

TEST(ArrayTest, IteratorPlusEqual) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    auto it = arr.begin();
    it += 2;
    EXPECT_EQ(*it, 3);
}

TEST(ArrayTest, IteratorMinusEqual) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    auto it = arr.end();
    it -= 2;
    EXPECT_EQ(*it, 4);
}

TEST(ArrayTest, IteratorPlus) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    auto it = arr.begin() + 3;
    EXPECT_EQ(*it, 4);
}

TEST(ArrayTest, IteratorMinus) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    auto it = arr.end() - 2;
    EXPECT_EQ(*it, 4);
}

TEST(ArrayTest, StdAlgorithmsCompatibility) {
    array<int, 5> arr = {5, 3, 4, 1, 2};
    sort(arr.begin(), arr.end());
    for (size_t i = 0; i < arr.size(); ++i) {
        EXPECT_EQ(arr[i], static_cast<int>(i + 1));
    }
}

TEST(ArrayTest, StdFindCompatibility) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    auto it = find(arr.begin(), arr.end(), 3);
    EXPECT_NE(it, arr.end());
    EXPECT_EQ(*it, 3);
}

TEST(ArrayTest, StdAccumulateCompatibility) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    int sum = accumulate(arr.begin(), arr.end(), 0);
    EXPECT_EQ(sum, 15);
}

TEST(ArrayTest, SingleElement) {
    array<int, 1> arr = {42};
    EXPECT_EQ(arr.size(), 1);
    EXPECT_EQ(arr[0], 42);
    EXPECT_EQ(arr.front(), 42);
    EXPECT_EQ(arr.back(), 42);
    EXPECT_EQ(*arr.begin(), 42);
}

#ifdef NEFORCE_STATE_DEBUG

TEST(ArrayDeathTest, OutOfBoundsAt) {
    array<int, 3> arr = {1, 2, 3};
    EXPECT_DEBUG_DEATH(ignore = arr.at(3), "");
}

TEST(ArrayDeathTest, OutOfBoundsSubscript) {
    array<int, 3> arr = {1, 2, 3};
    EXPECT_DEBUG_DEATH(ignore = arr[3], "");
}

TEST(ArrayDeathTest, IteratorOutOfBoundsDereference) {
    array<int, 3> arr = {1, 2, 3};
    auto it = arr.end();
    EXPECT_DEBUG_DEATH(ignore = *it, "");
}

TEST(ArrayDeathTest, IteratorOutOfBoundsIncrement) {
    array<int, 3> arr = {1, 2, 3};
    auto it = arr.end();
    EXPECT_DEBUG_DEATH(ignore = ++it, "");
}

TEST(ArrayDeathTest, IteratorOutOfBoundsDecrement) {
    array<int, 3> arr = {1, 2, 3};
    auto it = arr.begin();
    EXPECT_DEBUG_DEATH(ignore = --it, "");
}

TEST(ArrayDeathTest, IteratorOutOfBoundsAdvance) {
    array<int, 3> arr = {1, 2, 3};
    auto it = arr.begin();
    EXPECT_DEBUG_DEATH(it += 4, "");
}

#endif
