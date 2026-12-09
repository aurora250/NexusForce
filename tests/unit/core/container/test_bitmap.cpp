#include <NeForce/core/container/bitmap.hpp>
#include <NeForce/core/container/list.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(BitReferenceTest, DefaultConstructor) {
    bit_reference ref;
    EXPECT_EQ(ref.to_string(), "0"_s);
}

TEST(BitReferenceTest, ConstructorWithPtrAndMask) {
    uint32_t word = 0;
    bit_reference ref(&word, 1U << 2);
    EXPECT_FALSE(static_cast<bool>(ref));
}

TEST(BitReferenceTest, CopyConstructor) {
    uint32_t word = 0b00000100;
    bit_reference ref1(&word, 1U << 2);
    bit_reference ref2(ref1);
    EXPECT_TRUE(static_cast<bool>(ref2));
}

TEST(BitReferenceTest, CopyAssignment) {
    uint32_t word1 = 0b00000100;
    uint32_t word2 = 0;
    bit_reference ref1(&word1, 1U << 2);
    bit_reference ref2(&word2, 1U << 3);
    ref2 = ref1;
    EXPECT_TRUE(static_cast<bool>(ref2));
}

TEST(BitReferenceTest, MoveConstructor) {
    uint32_t word = 0b00000100;
    bit_reference ref1(&word, 1U << 2);
    bit_reference ref2(move(ref1));
    EXPECT_TRUE(static_cast<bool>(ref2));
}

TEST(BitReferenceTest, MoveAssignment) {
    uint32_t word1 = 0b00000100;
    uint32_t word2 = 0;
    bit_reference ref1(&word1, 1U << 2);
    bit_reference ref2(&word2, 1U << 3);
    ref2 = move(ref1);
    EXPECT_TRUE(static_cast<bool>(ref2));
}

TEST(BitReferenceTest, AssignBoolTrue) {
    uint32_t word = 0;
    bit_reference ref(&word, 1U << 5);
    ref = true;
    EXPECT_TRUE(static_cast<bool>(ref));
    EXPECT_EQ(word, 1U << 5);
}

TEST(BitReferenceTest, AssignBoolFalse) {
    uint32_t word = 0b11111111;
    bit_reference ref(&word, 1U << 3);
    ref = false;
    EXPECT_FALSE(static_cast<bool>(ref));
    EXPECT_EQ(word & (1U << 3), 0U);
}

TEST(BitReferenceTest, ExplicitBoolConversionTrue) {
    uint32_t word = 0b00001000;
    bit_reference ref(&word, 1U << 3);
    EXPECT_TRUE(static_cast<bool>(ref));
}

TEST(BitReferenceTest, ExplicitBoolConversionFalse) {
    uint32_t word = 0;
    bit_reference ref(&word, 1U << 3);
    EXPECT_FALSE(static_cast<bool>(ref));
}

TEST(BitReferenceTest, Flip) {
    uint32_t word = 0;
    bit_reference ref(&word, 1U << 1);
    EXPECT_FALSE(static_cast<bool>(ref));
    ref.flip();
    EXPECT_TRUE(static_cast<bool>(ref));
    ref.flip();
    EXPECT_FALSE(static_cast<bool>(ref));
}

TEST(BitReferenceTest, Swap) {
    uint32_t word1 = 0b00000001;
    uint32_t word2 = 0b00000000;
    bit_reference ref1(&word1, 1U << 0);
    bit_reference ref2(&word2, 1U << 1);
    ref1.swap(ref2);
    EXPECT_FALSE(static_cast<bool>(ref1));
    EXPECT_TRUE(static_cast<bool>(ref2));
}

TEST(BitReferenceTest, SwapSelf) {
    uint32_t word = 0b00000001;
    bit_reference ref(&word, 1U << 0);
    ref.swap(ref);
    EXPECT_TRUE(static_cast<bool>(ref));
}

TEST(BitReferenceTest, EqualTo) {
    uint32_t word1 = 0b00000100;
    uint32_t word2 = 0b00000100;
    bit_reference ref1(&word1, 1U << 2);
    bit_reference ref2(&word2, 1U << 2);
    EXPECT_TRUE(ref1.equal_to(ref2));
}

TEST(BitReferenceTest, NotEqualTo) {
    uint32_t word1 = 0b00000100;
    uint32_t word2 = 0;
    bit_reference ref1(&word1, 1U << 2);
    bit_reference ref2(&word2, 1U << 2);
    EXPECT_FALSE(ref1.equal_to(ref2));
}

TEST(BitReferenceTest, LessThan) {
    uint32_t word1 = 0;
    uint32_t word2 = 0b00000001;
    bit_reference ref1(&word1, 1U << 0);
    bit_reference ref2(&word2, 1U << 0);
    EXPECT_TRUE(ref1.less_than(ref2));
    EXPECT_FALSE(ref2.less_than(ref1));
}

TEST(BitReferenceTest, ToHash) {
    uint32_t word = 0b00000001;
    bit_reference ref(&word, 1U << 0);
    size_t h = ref.to_hash();
    EXPECT_NE(h, 0);
}

TEST(BitReferenceTest, ToStringTrue) {
    uint32_t word = 0b00000010;
    bit_reference ref(&word, 1U << 1);
    EXPECT_EQ(ref.to_string(), "1"_s);
}

TEST(BitReferenceTest, ToStringFalse) {
    uint32_t word = 0;
    bit_reference ref(&word, 1U << 1);
    EXPECT_EQ(ref.to_string(), "0"_s);
}

TEST(BitReferenceTest, EqualityOperator) {
    uint32_t word1 = 0b00000100;
    uint32_t word2 = 0b00000100;
    bit_reference ref1(&word1, 1U << 2);
    bit_reference ref2(&word2, 1U << 2);
    EXPECT_TRUE(ref1 == ref2);
}

TEST(BitReferenceTest, InequalityOperator) {
    uint32_t word1 = 0b00000100;
    uint32_t word2 = 0;
    bit_reference ref1(&word1, 1U << 2);
    bit_reference ref2(&word2, 1U << 2);
    EXPECT_TRUE(ref1 != ref2);
}

TEST(BitmapTest, DefaultConstructor) {
    bitmap bm;
    EXPECT_TRUE(bm.empty());
    EXPECT_EQ(bm.size(), 0);
}

TEST(BitmapTest, ConstructorWithSize) {
    bitmap bm(100);
    EXPECT_EQ(bm.size(), 100);
    EXPECT_FALSE(bm.empty());
}

TEST(BitmapTest, ConstructorWithSizeAndValueTrue) {
    bitmap bm(50, true);
    EXPECT_EQ(bm.size(), 50);
    for (size_t i = 0; i < bm.size(); ++i) {
        EXPECT_TRUE(bm[i]);
    }
}

TEST(BitmapTest, ConstructorWithSizeAndValueFalse) {
    bitmap bm(50, false);
    EXPECT_EQ(bm.size(), 50);
    for (size_t i = 0; i < bm.size(); ++i) {
        EXPECT_FALSE(bm[i]);
    }
}

TEST(BitmapTest, ConstructorWithInt32) {
    bitmap bm(static_cast<int32_t>(10), true);
    EXPECT_EQ(bm.size(), 10);
    EXPECT_TRUE(bm[0]);
}

TEST(BitmapTest, ConstructorWithInt64) {
    bitmap bm(static_cast<int64_t>(20), false);
    EXPECT_EQ(bm.size(), 20);
    EXPECT_FALSE(bm[0]);
}

TEST(BitmapTest, ConstructorWithZeroSize) {
    bitmap bm(0);
    EXPECT_TRUE(bm.empty());
    EXPECT_EQ(bm.size(), 0);
}

TEST(BitmapTest, CopyConstructor) {
    bitmap bm1(10, true);
    bm1[3] = false;
    bitmap bm2(bm1);
    EXPECT_EQ(bm2.size(), 10);
    EXPECT_TRUE(bm2[0]);
    EXPECT_FALSE(bm2[3]);
}

TEST(BitmapTest, CopyAssignment) {
    bitmap bm1(10, true);
    bm1[5] = false;
    bitmap bm2;
    bm2 = bm1;
    EXPECT_EQ(bm2.size(), 10);
    EXPECT_TRUE(bm2[0]);
    EXPECT_FALSE(bm2[5]);
}

TEST(BitmapTest, CopyAssignmentSelf) {
    bitmap bm(10, true);
    bm = bm;
    EXPECT_EQ(bm.size(), 10);
    EXPECT_TRUE(bm[0]);
}

TEST(BitmapTest, MoveConstructor) {
    bitmap bm1(10, true);
    bitmap bm2(move(bm1));
    EXPECT_EQ(bm2.size(), 10);
    EXPECT_TRUE(bm2[0]);
}

TEST(BitmapTest, MoveAssignment) {
    bitmap bm1(10, true);
    bitmap bm2;
    bm2 = move(bm1);
    EXPECT_EQ(bm2.size(), 10);
    EXPECT_TRUE(bm2[0]);
}

TEST(BitmapTest, MoveAssignmentSelf) {
    bitmap bm(10, true);
    bm = move(bm);
    EXPECT_EQ(bm.size(), 10);
}

TEST(BitmapTest, RangeConstructorWithVector) {
    vector<bool> vec = {true, false, true, true, false};
    bitmap bm(vec.begin(), vec.end());
    EXPECT_EQ(bm.size(), 5);
    EXPECT_TRUE(bm[0]);
    EXPECT_FALSE(bm[1]);
    EXPECT_TRUE(bm[2]);
    EXPECT_TRUE(bm[3]);
    EXPECT_FALSE(bm[4]);
}

TEST(BitmapTest, RangeConstructorWithList) {
    list<bool> lst = {false, false, true, false};
    bitmap bm(lst.begin(), lst.end());
    EXPECT_EQ(bm.size(), 4);
    EXPECT_FALSE(bm[0]);
    EXPECT_FALSE(bm[1]);
    EXPECT_TRUE(bm[2]);
    EXPECT_FALSE(bm[3]);
}

TEST(BitmapTest, RangeConstructorEmpty) {
    vector<bool> vec;
    bitmap bm(vec.begin(), vec.end());
    EXPECT_TRUE(bm.empty());
    EXPECT_EQ(bm.size(), 0);
}

TEST(BitmapTest, BeginEnd) {
    bitmap bm(5);
    auto it = bm.begin();
    auto end_it = bm.end();
    EXPECT_EQ(end_it - it, 5);
}

TEST(BitmapTest, ConstBeginEnd) {
    const bitmap bm(5, true);
    auto it = bm.begin();
    auto end_it = bm.end();
    EXPECT_EQ(end_it - it, 5);
}

TEST(BitmapTest, CbeginCend) {
    bitmap bm(5);
    auto it = bm.cbegin();
    auto end_it = bm.cend();
    EXPECT_EQ(end_it - it, 5);
}

TEST(BitmapTest, ReverseBeginEnd) {
    bitmap bm(3);
    bm[0] = true;
    bm[1] = false;
    bm[2] = true;
    auto rit = bm.rbegin();
    EXPECT_TRUE(*rit);
    ++rit;
    EXPECT_FALSE(*rit);
    ++rit;
    EXPECT_TRUE(*rit);
}

TEST(BitmapTest, ConstReverseBeginEnd) {
    const bitmap bm(3, true);
    auto rit = bm.rbegin();
    EXPECT_TRUE(*rit);
}

TEST(BitmapTest, CrbeginCrend) {
    bitmap bm(3);
    bm[0] = true;
    auto rit = bm.crbegin();
    EXPECT_FALSE(*rit);
    ++rit;
    EXPECT_FALSE(*rit);
    ++rit;
    EXPECT_TRUE(*rit);
}

TEST(BitmapTest, Size) {
    bitmap bm(42);
    EXPECT_EQ(bm.size(), 42);
}

TEST(BitmapTest, MaxSize) {
    bitmap bm;
    EXPECT_GT(bm.max_size(), 0);
}

TEST(BitmapTest, Empty) {
    bitmap bm;
    EXPECT_TRUE(bm.empty());
    bm.push_back(true);
    EXPECT_FALSE(bm.empty());
}

TEST(BitmapTest, Capacity) {
    bitmap bm;
    EXPECT_EQ(bm.capacity(), 0);
    bm.reserve(100);
    EXPECT_GE(bm.capacity(), 100);
}

TEST(BitmapTest, SubscriptOperator) {
    bitmap bm(10);
    bm[3] = true;
    EXPECT_TRUE(bm[3]);
    EXPECT_FALSE(bm[4]);
    bm[3] = false;
    EXPECT_FALSE(bm[3]);
}

TEST(BitmapTest, ConstSubscriptOperator) {
    const bitmap bm(10, true);
    EXPECT_TRUE(bm[0]);
    EXPECT_TRUE(bm[9]);
}

TEST(BitmapTest, Front) {
    bitmap bm(5);
    bm[0] = true;
    EXPECT_TRUE(bm.front());
    bm.front() = false;
    EXPECT_FALSE(bm.front());
}

TEST(BitmapTest, ConstFront) {
    const bitmap bm(5, true);
    EXPECT_TRUE(bm.front());
}

TEST(BitmapTest, Back) {
    bitmap bm(5);
    bm[4] = true;
    EXPECT_TRUE(bm.back());
    bm.back() = false;
    EXPECT_FALSE(bm.back());
}

TEST(BitmapTest, ConstBack) {
    const bitmap bm(5, true);
    EXPECT_TRUE(bm.back());
}

TEST(BitmapTest, Reserve) {
    bitmap bm;
    bm.reserve(200);
    EXPECT_GE(bm.capacity(), 200);
    EXPECT_EQ(bm.size(), 0);
}

TEST(BitmapTest, ReserveSmallerThanCapacity) {
    bitmap bm(100);
    size_t cap = bm.capacity();
    bm.reserve(50);
    EXPECT_EQ(bm.capacity(), cap);
}

TEST(BitmapTest, PushBack) {
    bitmap bm;
    bm.push_back(true);
    bm.push_back(false);
    bm.push_back(true);
    EXPECT_EQ(bm.size(), 3);
    EXPECT_TRUE(bm[0]);
    EXPECT_FALSE(bm[1]);
    EXPECT_TRUE(bm[2]);
}

TEST(BitmapTest, PushBackMany) {
    bitmap bm;
    for (int i = 0; i < 1000; ++i) {
        bm.push_back(i % 2 == 0);
    }
    EXPECT_EQ(bm.size(), 1000);
    EXPECT_TRUE(bm[0]);
    EXPECT_FALSE(bm[1]);
}

TEST(BitmapTest, InsertSingleElementAtBegin) {
    bitmap bm(3, false);
    auto it = bm.insert(bm.begin(), true);
    EXPECT_EQ(bm.size(), 4);
    EXPECT_TRUE(bm[0]);
    EXPECT_FALSE(bm[1]);
    EXPECT_EQ(it, bm.begin());
}

TEST(BitmapTest, InsertSingleElementAtEnd) {
    bitmap bm(3, false);
    auto it = bm.insert(bm.end(), true);
    EXPECT_EQ(bm.size(), 4);
    EXPECT_FALSE(bm[2]);
    EXPECT_TRUE(bm[3]);
    EXPECT_EQ(static_cast<bool>(*it), true);
}

TEST(BitmapTest, InsertSingleElementAtMiddle) {
    bitmap bm(5, false);
    auto it = bm.insert(bm.begin() + 2, true);
    EXPECT_EQ(bm.size(), 6);
    EXPECT_TRUE(bm[2]);
    EXPECT_EQ(static_cast<bool>(*it), true);
}

TEST(BitmapTest, InsertRange) {
    bitmap bm(3, false);
    vector<bool> vals = {true, true, false};
    bm.insert(bm.begin() + 1, vals.begin(), vals.end());
    EXPECT_EQ(bm.size(), 6);
    EXPECT_FALSE(bm[0]);
    EXPECT_TRUE(bm[1]);
    EXPECT_TRUE(bm[2]);
    EXPECT_FALSE(bm[3]);
    EXPECT_FALSE(bm[4]);
    EXPECT_FALSE(bm[5]);
}

TEST(BitmapTest, InsertBoolArray) {
    bitmap bm(2, false);
    bool arr[] = {true, false, true};
    bm.insert(bm.begin() + 1, arr, arr + 3);
    EXPECT_EQ(bm.size(), 5);
    EXPECT_FALSE(bm[0]);
    EXPECT_TRUE(bm[1]);
    EXPECT_FALSE(bm[2]);
    EXPECT_TRUE(bm[3]);
    EXPECT_FALSE(bm[4]);
}

TEST(BitmapTest, InsertNBools) {
    bitmap bm(2, false);
    bm.insert(bm.begin(), 3, true);
    EXPECT_EQ(bm.size(), 5);
    EXPECT_TRUE(bm[0]);
    EXPECT_TRUE(bm[1]);
    EXPECT_TRUE(bm[2]);
    EXPECT_FALSE(bm[3]);
    EXPECT_FALSE(bm[4]);
}

TEST(BitmapTest, InsertNInt32) {
    bitmap bm(2, false);
    bm.insert(bm.begin(), static_cast<int32_t>(2), true);
    EXPECT_EQ(bm.size(), 4);
    EXPECT_TRUE(bm[0]);
    EXPECT_TRUE(bm[1]);
}

TEST(BitmapTest, InsertNInt64) {
    bitmap bm(2, false);
    bm.insert(bm.begin(), static_cast<int64_t>(2), true);
    EXPECT_EQ(bm.size(), 4);
    EXPECT_TRUE(bm[0]);
    EXPECT_TRUE(bm[1]);
}

TEST(BitmapTest, InsertZeroElements) {
    bitmap bm(3, false);
    bm.insert(bm.begin(), 0, true);
    EXPECT_EQ(bm.size(), 3);
}

TEST(BitmapTest, PopBack) {
    bitmap bm(5, true);
    bm.pop_back();
    EXPECT_EQ(bm.size(), 4);
}

TEST(BitmapTest, EraseSingleElement) {
    bitmap bm(5);
    bm[0] = true;
    bm[1] = false;
    bm[2] = true;
    bm[3] = false;
    bm[4] = true;
    auto it = bm.erase(bm.begin() + 2);
    EXPECT_EQ(bm.size(), 4);
    EXPECT_TRUE(bm[0]);
    EXPECT_FALSE(bm[1]);
    EXPECT_FALSE(bm[2]);
    EXPECT_TRUE(bm[3]);
    EXPECT_EQ(it, bm.begin() + 2);
}

TEST(BitmapTest, EraseRange) {
    bitmap bm(5);
    bm[0] = true;
    bm[1] = false;
    bm[2] = true;
    bm[3] = false;
    bm[4] = true;
    auto it = bm.erase(bm.begin() + 1, bm.begin() + 4);
    EXPECT_EQ(bm.size(), 2);
    EXPECT_TRUE(bm[0]);
    EXPECT_TRUE(bm[1]);
    EXPECT_EQ(it, bm.begin() + 1);
}

TEST(BitmapTest, ResizeSmaller) {
    bitmap bm(10, true);
    bm.resize(5);
    EXPECT_EQ(bm.size(), 5);
}

TEST(BitmapTest, ResizeLargerWithDefault) {
    bitmap bm(5, true);
    bm.resize(10);
    EXPECT_EQ(bm.size(), 10);
    EXPECT_TRUE(bm[0]);
    EXPECT_FALSE(bm[9]);
}

TEST(BitmapTest, ResizeLargerWithTrue) {
    bitmap bm(5, false);
    bm.resize(10, true);
    EXPECT_EQ(bm.size(), 10);
    EXPECT_FALSE(bm[0]);
    EXPECT_TRUE(bm[9]);
}

TEST(BitmapTest, Clear) {
    bitmap bm(10, true);
    bm.clear();
    EXPECT_TRUE(bm.empty());
    EXPECT_EQ(bm.size(), 0);
}

TEST(BitmapTest, Swap) {
    bitmap bm1(5, true);
    bitmap bm2(3, false);
    bm1.swap(bm2);
    EXPECT_EQ(bm1.size(), 3);
    EXPECT_FALSE(bm1[0]);
    EXPECT_EQ(bm2.size(), 5);
    EXPECT_TRUE(bm2[0]);
}

TEST(BitmapTest, SwapSelf) {
    bitmap bm(5, true);
    bm.swap(bm);
    EXPECT_EQ(bm.size(), 5);
    EXPECT_TRUE(bm[0]);
}

TEST(BitmapTest, EqualTo) {
    bitmap bm1(5, true);
    bitmap bm2(5, true);
    bm1[2] = false;
    bm2[2] = false;
    EXPECT_TRUE(bm1.equal_to(bm2));
}

TEST(BitmapTest, NotEqualToDifferentSize) {
    bitmap bm1(5, true);
    bitmap bm2(6, true);
    EXPECT_FALSE(bm1.equal_to(bm2));
}

TEST(BitmapTest, NotEqualToDifferentValues) {
    bitmap bm1(5, true);
    bitmap bm2(5, true);
    bm2[3] = false;
    EXPECT_FALSE(bm1.equal_to(bm2));
}

TEST(BitmapTest, LessThan) {
    bitmap bm1(3);
    bm1[0] = false;
    bm1[1] = true;
    bm1[2] = false;
    bitmap bm2(3);
    bm2[0] = false;
    bm2[1] = true;
    bm2[2] = true;
    EXPECT_TRUE(bm1.less_than(bm2));
    EXPECT_FALSE(bm2.less_than(bm1));
}

TEST(BitmapTest, LessThanDifferentSize) {
    bitmap bm1(3, true);
    bitmap bm2(4, true);
    EXPECT_TRUE(bm1.less_than(bm2));
}

TEST(BitmapTest, EqualityOperator) {
    bitmap bm1(3, true);
    bitmap bm2(3, true);
    EXPECT_TRUE(bm1 == bm2);
}

TEST(BitmapTest, InequalityOperator) {
    bitmap bm1(3, true);
    bitmap bm2(3, false);
    EXPECT_TRUE(bm1 != bm2);
}

TEST(BitmapTest, LessThanOperator) {
    bitmap bm1(2, false);
    bitmap bm2(2, true);
    EXPECT_TRUE(bm1 < bm2);
}

TEST(BitmapTest, GreaterThanOperator) {
    bitmap bm1(2, true);
    bitmap bm2(2, false);
    EXPECT_TRUE(bm1 > bm2);
}

TEST(BitmapTest, LessThanOrEqualOperator) {
    bitmap bm1(2, false);
    bitmap bm2(2, false);
    bitmap bm3(2, true);
    EXPECT_TRUE(bm1 <= bm2);
    EXPECT_TRUE(bm1 <= bm3);
}

TEST(BitmapTest, GreaterThanOrEqualOperator) {
    bitmap bm1(2, true);
    bitmap bm2(2, true);
    bitmap bm3(2, false);
    EXPECT_TRUE(bm1 >= bm2);
    EXPECT_TRUE(bm1 >= bm3);
}

TEST(BitmapIteratorTest, DefaultConstructor) {
    bitmap::iterator it;
    bitmap::iterator it2;
    EXPECT_TRUE(it == it2);
}

TEST(BitmapIteratorTest, Dereference) {
    bitmap bm(5);
    bm[2] = true;
    auto it = bm.begin();
    EXPECT_FALSE(*it);
    ++it;
    ++it;
    EXPECT_TRUE(*it);
}

TEST(BitmapIteratorTest, Increment) {
    bitmap bm(3);
    bm[0] = false;
    bm[1] = true;
    bm[2] = false;
    auto it = bm.begin();
    ++it;
    EXPECT_TRUE(*it);
}

TEST(BitmapIteratorTest, Decrement) {
    bitmap bm(3);
    bm[2] = true;
    auto it = bm.end();
    --it;
    EXPECT_TRUE(*it);
}

TEST(BitmapIteratorTest, AdvancePositive) {
    bitmap bm(100);
    bm[50] = true;
    auto it = bm.begin();
    it += 50;
    EXPECT_TRUE(*it);
}

TEST(BitmapIteratorTest, AdvanceNegative) {
    bitmap bm(100);
    bm[50] = true;
    auto it = bm.end();
    it -= 50;
    EXPECT_TRUE(static_cast<bool>(*it));
}

TEST(BitmapIteratorTest, DistanceTo) {
    bitmap bm(100);
    auto it1 = bm.begin();
    auto it2 = bm.end();
    EXPECT_EQ(it2 - it1, 100);
}

TEST(BitmapIteratorTest, Subscript) {
    bitmap bm(50);
    bm[30] = true;
    auto it = bm.begin();
    EXPECT_TRUE(it[30]);
}

TEST(BitmapIteratorTest, Equality) {
    bitmap bm(10);
    auto it1 = bm.begin();
    auto it2 = bm.begin();
    auto it3 = bm.end();
    EXPECT_TRUE(it1 == it2);
    EXPECT_FALSE(it1 == it3);
}

TEST(BitmapIteratorTest, Inequality) {
    bitmap bm(10);
    auto it1 = bm.begin();
    auto it2 = bm.end();
    EXPECT_TRUE(it1 != it2);
}

TEST(BitmapIteratorTest, LessThan) {
    bitmap bm(10);
    auto it1 = bm.begin();
    auto it2 = bm.end();
    EXPECT_TRUE(it1 < it2);
}

TEST(BitmapIteratorTest, GreaterThan) {
    bitmap bm(10);
    auto it1 = bm.end();
    auto it2 = bm.begin();
    EXPECT_TRUE(it1 > it2);
}

TEST(BitmapIteratorTest, PostIncrement) {
    bitmap bm(3);
    bm[1] = true;
    auto it = bm.begin();
    auto old = it++;
    EXPECT_FALSE(*old);
    EXPECT_TRUE(*it);
}

TEST(BitmapIteratorTest, PostDecrement) {
    bitmap bm(3);
    bm[2] = true;
    auto it = bm.end();
    auto old = it--;
    EXPECT_EQ(old, bm.end());
    EXPECT_TRUE(*it);
}

TEST(BitmapIteratorTest, Base) {
    bitmap bm(50);
    auto it = bm.begin();
    EXPECT_NE(it.base(), nullptr);
}

TEST(BitmapIteratorTest, Container) {
    bitmap bm;
    auto it = bm.begin();
    EXPECT_EQ(it.container(), &bm);
}

TEST(BitmapIteratorTest, RangeBasedForLoop) {
    bitmap bm(10);
    bm[2] = true;
    bm[5] = true;
    bm[8] = true;
    int count = 0;
    for (auto val: bm) {
        if (val) {
            ++count;
        }
    }
    EXPECT_EQ(count, 3);
}

TEST(BitmapTest, LargeBitmap) {
    const size_t large_size = 10000;
    bitmap bm(large_size, true);
    EXPECT_EQ(bm.size(), large_size);
    bm[5000] = false;
    EXPECT_FALSE(bm[5000]);
    EXPECT_TRUE(bm[0]);
    EXPECT_TRUE(bm[large_size - 1]);
}

TEST(BitmapTest, WordBoundary) {
    bitmap bm(128);
    bm[31] = true;
    bm[32] = true;
    bm[63] = true;
    bm[64] = true;
    EXPECT_TRUE(bm[31]);
    EXPECT_TRUE(bm[32]);
    EXPECT_TRUE(bm[63]);
    EXPECT_TRUE(bm[64]);
    EXPECT_FALSE(bm[30]);
    EXPECT_FALSE(bm[33]);
    EXPECT_FALSE(bm[62]);
    EXPECT_FALSE(bm[65]);
}

TEST(BitmapTest, ConstIteratorDereference) {
    const bitmap bm(5, true);
    auto it = bm.cbegin();
    EXPECT_TRUE(*it);
}

TEST(BitmapTest, ConstIteratorTraversal) {
    const bitmap bm(5);
    int count = 0;
    for (auto it = bm.cbegin(); it != bm.cend(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 5);
}

TEST(BitmapTest, ConstReverseIteratorTraversal) {
    const bitmap bm(5, true);
    int count = 0;
    for (auto it = bm.crbegin(); it != bm.crend(); ++it) {
        EXPECT_TRUE(*it);
        ++count;
    }
    EXPECT_EQ(count, 5);
}

TEST(BitmapTest, InsertReallocation) {
    bitmap bm;
    for (int i = 0; i < 100; ++i) {
        bm.push_back(i % 2 == 0);
    }
    bm.insert(bm.begin() + 33, 50, true);
    EXPECT_EQ(bm.size(), 150);
}

TEST(BitmapTest, RangeInsertReallocation) {
    bitmap bm(10, false);
    vector<bool> vals(100, true);
    bm.insert(bm.begin() + 5, vals.begin(), vals.end());
    EXPECT_EQ(bm.size(), 110);
    EXPECT_FALSE(bm[4]);
    EXPECT_TRUE(bm[5]);
    EXPECT_TRUE(bm[104]);
    EXPECT_FALSE(bm[105]);
}

TEST(BitmapTest, CopyEmptyBitmap) {
    bitmap bm1;
    bitmap bm2(bm1);
    EXPECT_TRUE(bm2.empty());
}

TEST(BitmapTest, AssignEmptyBitmap) {
    bitmap bm1(10, true);
    bitmap bm2;
    bm1 = bm2;
    EXPECT_TRUE(bm1.empty());
}

TEST(BitmapTest, MoveEmptyBitmap) {
    bitmap bm1;
    bitmap bm2(move(bm1));
    EXPECT_TRUE(bm2.empty());
}
