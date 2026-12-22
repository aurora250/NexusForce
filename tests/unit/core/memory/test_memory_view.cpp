#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/memory/memory_view.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(MemoryViewTest, TypeDefinitions) {
    using view_t = memory_view<int>;
    EXPECT_TRUE((is_same_v<view_t::value_type, int>) );
    EXPECT_TRUE((is_same_v<view_t::size_type, size_t>) );
    EXPECT_TRUE((is_same_v<view_t::difference_type, ptrdiff_t>) );
    EXPECT_TRUE((is_same_v<view_t::pointer, int*>) );
    EXPECT_TRUE((is_same_v<view_t::const_pointer, const int*>) );
    EXPECT_TRUE((is_same_v<view_t::reference, int&>) );
    EXPECT_TRUE((is_same_v<view_t::const_reference, const int&>) );
}

TEST(MemoryViewTest, DefaultConstructor) {
    memory_view<int> dv;
    EXPECT_EQ(dv.size(), 0);
    EXPECT_TRUE(dv.empty());

    memory_view<int, 0> sv;
    EXPECT_EQ(sv.size(), 0);
    EXPECT_TRUE(sv.empty());
}

TEST(MemoryViewTest, ConstructFromPointerAndCountDynamic) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    memory_view<int> view(arr.data(), 3);
    EXPECT_EQ(view.size(), 3);
    EXPECT_EQ(view[0], 1);
    EXPECT_EQ(view[2], 3);
}

TEST(MemoryViewTest, ConstructFromPointerAndCountStatic) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    memory_view<int, 5> view(arr.data(), 5);
    EXPECT_EQ(view.size(), 5);
    EXPECT_EQ(view[4], 5);
}

TEST(MemoryViewTest, ConstructFromIteratorRange) {
    array<int, 5> arr = {10, 20, 30, 40, 50};
    memory_view<int> view(arr.data(), arr.data() + 5);
    EXPECT_EQ(view.size(), 5);
    EXPECT_EQ(view.front(), 10);
    EXPECT_EQ(view.back(), 50);
}

TEST(MemoryViewTest, ConstructFromEmptyIteratorRange) {
    int* p = nullptr;
    memory_view<int> view(p, p);
    EXPECT_EQ(view.size(), 0);
    EXPECT_TRUE(view.empty());
}

TEST(MemoryViewTest, ConstructFromCArray) {
    int arr[] = {5, 6, 7};
    memory_view<int> dyn_view(arr);
    EXPECT_EQ(dyn_view.size(), 3);
    memory_view<int, 3> stat_view(arr);
    EXPECT_EQ(stat_view.size(), 3);
}

TEST(MemoryViewTest, ConstructFromConstCArray) {
    const int arr[] = {8, 9, 10};
    memory_view<const int> dyn_view(arr);
    EXPECT_EQ(dyn_view.size(), 3);
    EXPECT_EQ(dyn_view[1], 9);
}

TEST(MemoryViewTest, ConstructFromArray) {
    array<int, 5> arr = {1, 2, 3, 4, 5};
    memory_view<int> dyn_view(arr);
    EXPECT_EQ(dyn_view.size(), 5);
    memory_view<int, 5> stat_view(arr);
    EXPECT_EQ(stat_view.size(), 5);
}

TEST(MemoryViewTest, ConstructFromConstArray) {
    const array<int, 5> arr = {11, 22, 33, 44, 55};
    memory_view<const int> dyn_view(arr);
    EXPECT_EQ(dyn_view.size(), 5);
    memory_view<const int, 5> stat_view(arr);
    EXPECT_EQ(stat_view.size(), 5);
}

TEST(MemoryViewTest, CopyConstructor) {
    array<int, 5> arr = {0, 1, 2, 3, 4};
    memory_view<int> view1(arr);
    memory_view<int> view2(view1);
    EXPECT_EQ(view2.data(), view1.data());
    EXPECT_EQ(view2.size(), view1.size());
}

TEST(MemoryViewTest, ConvertingConstructorIntToConstInt) {
    array<int, 5> arr = {7, 8, 9, 10, 11};
    memory_view<int> iv(arr);
    memory_view<const int> cv(iv);
    EXPECT_EQ(cv.data(), iv.data());
    EXPECT_EQ(cv.size(), 5);
}

TEST(MemoryViewTest, ConvertingConstructorStaticToDynamic) {
    int arr[] = {1, 2, 3};
    memory_view<int, 3> sv(arr);
    memory_view<int> dv(sv);
    EXPECT_EQ(dv.size(), 3);
    EXPECT_EQ(dv[1], 2);
}

TEST(MemoryViewTest, ConvertingConstructorDynamicToStatic) {
    int arr[] = {10, 20, 30, 40, 50};
    memory_view<int> dv(arr, 5);
    memory_view<int, 5> sv(dv);
    EXPECT_EQ(sv.size(), 5);
    EXPECT_EQ(sv[4], 50);
}

TEST(MemoryViewTest, CopyAssignment) {
    array<int, 5> arr1 = {1, 2, 3, 4, 5};
    array<int, 5> arr2 = {6, 7, 8, 9, 10};
    memory_view<int> v1(arr1);
    memory_view<int> v2(arr2);
    v2 = v1;
    EXPECT_EQ(v2.data(), arr1.data());
    EXPECT_EQ(v2.size(), v1.size());
}

TEST(MemoryViewTest, SizeAndEmpty) {
    int arr[] = {0, 1, 2};
    memory_view<int> view(arr, 3);
    EXPECT_EQ(view.size(), 3);
    EXPECT_FALSE(view.empty());

    memory_view<int> empty_view;
    EXPECT_EQ(empty_view.size(), 0);
    EXPECT_TRUE(empty_view.empty());
}

TEST(MemoryViewTest, SizeBytes) {
    int arr[4];
    memory_view<int> view(arr, 4);
    EXPECT_EQ(view.size_bytes(), 4 * sizeof(int));
}

TEST(MemoryViewTest, FrontAndBack) {
    int arr[] = {100, 200, 300};
    memory_view<int> view(arr);
    EXPECT_EQ(view.front(), 100);
    EXPECT_EQ(view.back(), 300);

    int& front_ref = view.front();
    front_ref = 111;
    EXPECT_EQ(arr[0], 111);

    view.back() = 333;
    EXPECT_EQ(arr[2], 333);
}

TEST(MemoryViewTest, SubscriptOperator) {
    int arr[] = {5, 10, 15, 20};
    memory_view<int> view(arr);
    EXPECT_EQ(view[0], 5);
    EXPECT_EQ(view[3], 20);
    view[1] = 99;
    EXPECT_EQ(arr[1], 99);
}

TEST(MemoryViewTest, Data) {
    int arr[] = {7, 8, 9};
    memory_view<int> view(arr);
    EXPECT_EQ(view.data(), arr);
    *view.data() = 77;
    EXPECT_EQ(arr[0], 77);
}

TEST(MemoryViewTest, IteratorsBeginEnd) {
    int arr[] = {1, 2, 3, 4, 5};
    memory_view<int> view(arr);
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it, 1);
    ++it;
    ++it;
    EXPECT_EQ(*it, 3);
    EXPECT_EQ(view.end() - view.begin(), 5);
}

TEST(MemoryViewTest, ReverseIterators) {
    int arr[] = {10, 20, 30};
    memory_view<int> view(arr);
    auto rit = view.rbegin();
    EXPECT_EQ(*rit, 30);
    ++rit;
    EXPECT_EQ(*rit, 20);
    EXPECT_EQ(rit.base(), view.end() - 1);
    auto rend_it = view.rend();
    EXPECT_TRUE(rend_it == view.rbegin() + 3);
}

TEST(MemoryViewTest, FirstStaticSize) {
    int arr[] = {1, 2, 3, 4, 5};
    memory_view<int> view(arr, 5);
    auto sub = view.first<3>();
    EXPECT_EQ(sub.size(), 3);
    EXPECT_EQ(sub[0], 1);
    EXPECT_EQ(sub[2], 3);
    EXPECT_TRUE((is_same_v<decltype(sub), memory_view<int, 3>>) );
}

TEST(MemoryViewTest, FirstDynamicCount) {
    int arr[] = {10, 20, 30, 40};
    memory_view<int> view(arr, 4);
    auto sub = view.first(2);
    EXPECT_EQ(sub.size(), 2);
    EXPECT_EQ(sub[1], 20);
}

TEST(MemoryViewTest, LastStaticSize) {
    int arr[] = {5, 6, 7, 8, 9};
    memory_view<int> view(arr, 5);
    auto sub = view.last<3>();
    EXPECT_EQ(sub.size(), 3);
    EXPECT_EQ(sub[0], 7);
    EXPECT_EQ(sub[2], 9);
}

TEST(MemoryViewTest, LastDynamicCount) {
    int arr[] = {100, 200, 300};
    memory_view<int> view(arr);
    auto sub = view.last(2);
    EXPECT_EQ(sub.size(), 2);
    EXPECT_EQ(sub[0], 200);
    EXPECT_EQ(sub[1], 300);
}

TEST(MemoryViewTest, ViewStaticOffsetAndCount) {
    int arr[] = {0, 1, 2, 3, 4, 5, 6};
    memory_view<int> view(arr, 7);
    auto sub = view.view<2, 3>();
    EXPECT_EQ(sub.size(), 3);
    EXPECT_EQ(sub[0], 2);
    EXPECT_EQ(sub[1], 3);
    EXPECT_EQ(sub[2], 4);
}

TEST(MemoryViewTest, ViewStaticOffsetDynamicCount) {
    int arr[] = {0, 1, 2, 3, 4};
    memory_view<int> view(arr, 5);
    auto sub = view.view<2>();
    EXPECT_EQ(sub.size(), 3);
    EXPECT_EQ(sub[0], 2);
    EXPECT_EQ(sub[2], 4);
}

TEST(MemoryViewTest, ViewDynamicOffsetAndCount) {
    int arr[] = {10, 20, 30, 40, 50};
    memory_view<int> view(arr);
    auto sub = view.view(1, 3);
    EXPECT_EQ(sub.size(), 3);
    EXPECT_EQ(sub[0], 20);
    EXPECT_EQ(sub[2], 40);
}

TEST(MemoryViewTest, ViewDynamicOffsetRest) {
    int arr[] = {1, 2, 3, 4};
    memory_view<int> view(arr);
    auto sub = view.view(2);
    EXPECT_EQ(sub.size(), 2);
    EXPECT_EQ(sub[0], 3);
    EXPECT_EQ(sub[1], 4);
}

TEST(MemoryViewTest, ConstViewReading) {
    const int arr[] = {55, 66, 77};
    memory_view<const int> view(arr);
    EXPECT_EQ(view.front(), 55);
    EXPECT_EQ(view[2], 77);
}

TEST(MemoryViewTest, ByteView) {
    int arr[] = {0x01020304};
    byte_view bv = memory_view<byte_t>(reinterpret_cast<byte_t*>(arr), sizeof(arr));
    EXPECT_EQ(bv.size(), sizeof(int));
    (void) bv[0];
}

TEST(MemoryViewTest, ConstByteView) {
    const int x = 42;
    const_byte_view cbv(reinterpret_cast<const byte_t*>(&x), sizeof(x));
    EXPECT_EQ(cbv.size(), sizeof(int));
    EXPECT_EQ(cbv.data(), reinterpret_cast<const byte_t*>(&x));
}

TEST(MemoryViewTest, UserDefinedIteration) {
    int arr[] = {3, 1, 4, 1, 5};
    memory_view<int> view(arr);
    int sum = 0;
    for (const int& x: view) {
        sum += x;
    }
    EXPECT_EQ(sum, 14);
}

TEST(MemoryViewTest, RangeForWithConstView) {
    const int arr[] = {2, 3, 4};
    memory_view<const int> view(arr);
    int prod = 1;
    for (const auto& x: view) {
        prod *= x;
    }
    EXPECT_EQ(prod, 24);
}

TEST(MemoryViewTest, ReverseRangeFor) {
    int arr[] = {10, 20, 30};
    memory_view<int> view(arr);
    vector<int> reversed;
    for (auto it = view.rbegin(); it != view.rend(); ++it) {
        reversed.push_back(*it);
    }
    EXPECT_EQ(reversed, (vector<int>{30, 20, 10}));
}

TEST(MemoryViewConstantTimeEqual, ComparesViews) {
    const byte_vector lhs = {1, 2, 3, 4};
    const byte_vector rhs = {1, 2, 3, 4};
    const byte_vector other = {1, 2, 3, 5};
    EXPECT_TRUE(constant_time_equal(lhs.view(), rhs.view()));
    EXPECT_FALSE(constant_time_equal(lhs.view(), other.view()));
    EXPECT_FALSE(constant_time_equal(lhs.view(), lhs.view().first(3)));
    EXPECT_TRUE(constant_time_equal(const_byte_view(), const_byte_view()));
}

TEST(MemoryViewConstantTimeEqual, DetectsEveryDifferingPosition) {
    byte_vector lhs(16, 0x11);
    byte_vector rhs(16, 0x11);
    EXPECT_TRUE(constant_time_equal(lhs.view(), rhs.view()));
    for (size_t index = 0; index < rhs.size(); ++index) {
        rhs[index] = 0x22;
        EXPECT_FALSE(constant_time_equal(lhs.view(), rhs.view())) << index;
        rhs[index] = 0x11;
    }
}

TEST(MemoryViewTest, FirstLastAndViewBoundaryCounts) {
    int arr[] = {1, 2, 3, 4};
    memory_view<int> view(arr);
    auto empty_first = view.first(0);
    EXPECT_EQ(empty_first.size(), 0);
    EXPECT_TRUE(empty_first.empty());
    auto full_first = view.first(4);
    EXPECT_EQ(full_first.size(), 4);
    EXPECT_EQ(full_first.data(), arr);
    auto empty_last = view.last(0);
    EXPECT_EQ(empty_last.size(), 0);
    auto full_last = view.last(4);
    EXPECT_EQ(full_last.size(), 4);
    EXPECT_EQ(full_last.data(), arr);
    auto end_view = view.view(4);
    EXPECT_EQ(end_view.size(), 0);
    EXPECT_EQ(end_view.data(), arr + 4);
    auto zero_view = view.view(2, 0);
    EXPECT_EQ(zero_view.size(), 0);
    EXPECT_EQ(zero_view.data(), arr + 2);
    auto full_view = view.view(0, 4);
    EXPECT_EQ(full_view.size(), 4);
    EXPECT_EQ(full_view.data(), arr);
}

TEST(MemoryViewTest, ReinterpretViewCast) {
    int value = 0x01020304;
    memory_view<byte_t> bytes(reinterpret_cast<byte_t*>(&value), sizeof(int));
    auto words = reinterpret_view_cast<int>(bytes);
    EXPECT_EQ(words.size(), 1);
    EXPECT_EQ(words.data(), reinterpret_cast<int*>(&value));
    EXPECT_EQ(words[0], value);
}
