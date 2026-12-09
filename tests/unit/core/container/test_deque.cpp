#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/container/deque.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class DequeTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(DequeTest, DefaultConstructor) {
    deque<int> dq;
    EXPECT_TRUE(dq.empty());
    EXPECT_EQ(dq.size(), 0);
}

TEST_F(DequeTest, ConstructorWithSize) {
    deque<int> dq(5);
    EXPECT_EQ(dq.size(), 5);
    EXPECT_FALSE(dq.empty());
    for (size_t i = 0; i < dq.size(); ++i) {
        EXPECT_EQ(dq[i], 0);
    }
}

TEST_F(DequeTest, ConstructorWithSizeAndValue) {
    deque<int> dq(5, 42);
    EXPECT_EQ(dq.size(), 5);
    for (size_t i = 0; i < dq.size(); ++i) {
        EXPECT_EQ(dq[i], 42);
    }
}

TEST_F(DequeTest, ConstructorWithZeroSize) {
    deque<int> dq(0);
    EXPECT_TRUE(dq.empty());
    EXPECT_EQ(dq.size(), 0);
}

TEST_F(DequeTest, InitializerListConstructor) {
    deque<int> dq = {1, 2, 3, 4, 5};
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[0], 1);
    EXPECT_EQ(dq[1], 2);
    EXPECT_EQ(dq[2], 3);
    EXPECT_EQ(dq[3], 4);
    EXPECT_EQ(dq[4], 5);
}

TEST_F(DequeTest, InitializerListAssignment) {
    deque<int> dq = {1, 2, 3};
    dq = {4, 5, 6, 7};
    EXPECT_EQ(dq.size(), 4);
    EXPECT_EQ(dq[0], 4);
    EXPECT_EQ(dq[1], 5);
    EXPECT_EQ(dq[2], 6);
    EXPECT_EQ(dq[3], 7);
}

TEST_F(DequeTest, RangeConstructor) {
    vector<int> vec = {10, 20, 30, 40, 50};
    deque<int> dq(vec.begin(), vec.end());
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[0], 10);
    EXPECT_EQ(dq[4], 50);
}

TEST_F(DequeTest, RangeConstructorWithList) {
    list<int> lst = {1, 2, 3};
    deque<int> dq(lst.begin(), lst.end());
    EXPECT_EQ(dq.size(), 3);
    EXPECT_EQ(dq[0], 1);
    EXPECT_EQ(dq[2], 3);
}

TEST_F(DequeTest, RangeConstructorEmpty) {
    vector<int> vec;
    deque<int> dq(vec.begin(), vec.end());
    EXPECT_TRUE(dq.empty());
}

TEST_F(DequeTest, CopyConstructor) {
    deque<int> dq1 = {1, 2, 3, 4, 5};
    deque<int> dq2(dq1);
    EXPECT_EQ(dq2.size(), 5);
    EXPECT_EQ(dq2[0], 1);
    EXPECT_EQ(dq2[4], 5);
}

TEST_F(DequeTest, CopyAssignment) {
    deque<int> dq1 = {1, 2, 3};
    deque<int> dq2 = {4, 5, 6, 7, 8};
    dq2 = dq1;
    EXPECT_EQ(dq2.size(), 3);
    EXPECT_EQ(dq2[0], 1);
    EXPECT_EQ(dq2[2], 3);
}

TEST_F(DequeTest, CopyAssignmentSelf) {
    deque<int> dq = {1, 2, 3};
    dq = dq;
    EXPECT_EQ(dq.size(), 3);
    EXPECT_EQ(dq[0], 1);
}

TEST_F(DequeTest, MoveConstructor) {
    deque<int> dq1 = {1, 2, 3, 4, 5};
    deque<int> dq2(move(dq1));
    EXPECT_EQ(dq2.size(), 5);
    EXPECT_EQ(dq2[0], 1);
    EXPECT_EQ(dq2[4], 5);
}

TEST_F(DequeTest, MoveAssignment) {
    deque<int> dq1 = {1, 2, 3};
    deque<int> dq2 = {4, 5, 6, 7};
    dq2 = move(dq1);
    EXPECT_EQ(dq2.size(), 3);
    EXPECT_EQ(dq2[0], 1);
    EXPECT_EQ(dq2[2], 3);
}

TEST_F(DequeTest, MoveAssignmentSelf) {
    deque<int> dq = {1, 2, 3};
    dq = move(dq);
    EXPECT_EQ(dq.size(), 3);
}

TEST_F(DequeTest, BeginEnd) {
    deque<int> dq = {1, 2, 3, 4, 5};
    auto it = dq.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    auto end_it = dq.end();
    EXPECT_EQ(end_it - dq.begin(), 5);
}

TEST_F(DequeTest, ConstBeginEnd) {
    const deque<int> dq = {1, 2, 3, 4, 5};
    auto it = dq.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
}

TEST_F(DequeTest, CbeginCend) {
    deque<int> dq = {1, 2, 3};
    auto it = dq.cbegin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
}

TEST_F(DequeTest, ReverseBeginEnd) {
    deque<int> dq = {1, 2, 3};
    auto rit = dq.rbegin();
    EXPECT_EQ(*rit, 3);
    ++rit;
    EXPECT_EQ(*rit, 2);
}

TEST_F(DequeTest, ConstReverseBeginEnd) {
    const deque<int> dq = {1, 2, 3};
    auto rit = dq.rbegin();
    EXPECT_EQ(*rit, 3);
}

TEST_F(DequeTest, CrbeginCrend) {
    deque<int> dq = {1, 2, 3};
    auto rit = dq.crbegin();
    EXPECT_EQ(*rit, 3);
    ++rit;
    EXPECT_EQ(*rit, 2);
}

TEST_F(DequeTest, Size) {
    deque<int> dq;
    EXPECT_EQ(dq.size(), 0);
    dq.push_back(1);
    EXPECT_EQ(dq.size(), 1);
    dq.push_back(2);
    EXPECT_EQ(dq.size(), 2);
}

TEST_F(DequeTest, MaxSize) {
    deque<int> dq;
    EXPECT_GT(dq.max_size(), 0);
}

TEST_F(DequeTest, Empty) {
    deque<int> dq;
    EXPECT_TRUE(dq.empty());
    dq.push_back(1);
    EXPECT_FALSE(dq.empty());
}

TEST_F(DequeTest, Front) {
    deque<int> dq = {10, 20, 30};
    EXPECT_EQ(dq.front(), 10);
    dq.front() = 100;
    EXPECT_EQ(dq.front(), 100);
}

TEST_F(DequeTest, ConstFront) {
    const deque<int> dq = {10, 20, 30};
    EXPECT_EQ(dq.front(), 10);
}

TEST_F(DequeTest, Back) {
    deque<int> dq = {10, 20, 30};
    EXPECT_EQ(dq.back(), 30);
    dq.back() = 300;
    EXPECT_EQ(dq.back(), 300);
}

TEST_F(DequeTest, ConstBack) {
    const deque<int> dq = {10, 20, 30};
    EXPECT_EQ(dq.back(), 30);
}

TEST_F(DequeTest, At) {
    deque<int> dq = {1, 2, 3, 4, 5};
    EXPECT_EQ(dq.at(0), 1);
    EXPECT_EQ(dq.at(4), 5);
    dq.at(2) = 10;
    EXPECT_EQ(dq.at(2), 10);
}

TEST_F(DequeTest, ConstAt) {
    const deque<int> dq = {1, 2, 3, 4, 5};
    EXPECT_EQ(dq.at(0), 1);
    EXPECT_EQ(dq.at(4), 5);
}

TEST_F(DequeTest, SubscriptOperator) {
    deque<int> dq = {1, 2, 3, 4, 5};
    EXPECT_EQ(dq[0], 1);
    dq[2] = 10;
    EXPECT_EQ(dq[2], 10);
}

TEST_F(DequeTest, ConstSubscriptOperator) {
    const deque<int> dq = {1, 2, 3};
    EXPECT_EQ(dq[1], 2);
}

TEST_F(DequeTest, PushBack) {
    deque<int> dq;
    dq.push_back(1);
    dq.push_back(2);
    dq.push_back(3);
    EXPECT_EQ(dq.size(), 3);
    EXPECT_EQ(dq[0], 1);
    EXPECT_EQ(dq[1], 2);
    EXPECT_EQ(dq[2], 3);
}

TEST_F(DequeTest, PushFront) {
    deque<int> dq;
    dq.push_front(1);
    dq.push_front(2);
    dq.push_front(3);
    EXPECT_EQ(dq.size(), 3);
    EXPECT_EQ(dq[0], 3);
    EXPECT_EQ(dq[1], 2);
    EXPECT_EQ(dq[2], 1);
}

TEST_F(DequeTest, PushBackRvalue) {
    deque<string> dq;
    string s = "hello";
    dq.push_back(move(s));
    EXPECT_EQ(dq.size(), 1);
    EXPECT_EQ(dq[0], "hello");
}

TEST_F(DequeTest, PushFrontRvalue) {
    deque<string> dq;
    string s = "world";
    dq.push_front(move(s));
    EXPECT_EQ(dq.size(), 1);
    EXPECT_EQ(dq[0], "world");
}

TEST_F(DequeTest, PopBack) {
    deque<int> dq = {1, 2, 3};
    dq.pop_back();
    EXPECT_EQ(dq.size(), 2);
    EXPECT_EQ(dq.back(), 2);
    dq.pop_back();
    EXPECT_EQ(dq.size(), 1);
    EXPECT_EQ(dq.back(), 1);
}

TEST_F(DequeTest, PopFront) {
    deque<int> dq = {1, 2, 3};
    dq.pop_front();
    EXPECT_EQ(dq.size(), 2);
    EXPECT_EQ(dq.front(), 2);
    dq.pop_front();
    EXPECT_EQ(dq.size(), 1);
    EXPECT_EQ(dq.front(), 3);
}

TEST_F(DequeTest, EmplaceBack) {
    deque<string> dq;
    dq.emplace_back("hello");
    dq.emplace_back("world");
    EXPECT_EQ(dq.size(), 2);
    EXPECT_EQ(dq[0], "hello");
    EXPECT_EQ(dq[1], "world");
}

TEST_F(DequeTest, EmplaceFront) {
    deque<string> dq;
    dq.emplace_front("hello");
    dq.emplace_front("world");
    EXPECT_EQ(dq.size(), 2);
    EXPECT_EQ(dq[0], "world");
    EXPECT_EQ(dq[1], "hello");
}

TEST_F(DequeTest, Emplace) {
    deque<int> dq = {1, 2, 4, 5};
    auto it = dq.emplace(dq.begin() + 2, 3);
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[2], 3);
    EXPECT_EQ(*it, 3);
}

TEST_F(DequeTest, EmplaceAtBegin) {
    deque<int> dq = {2, 3, 4};
    auto it = dq.emplace(dq.begin(), 1);
    EXPECT_EQ(dq.size(), 4);
    EXPECT_EQ(dq[0], 1);
    EXPECT_EQ(it, dq.begin());
}

TEST_F(DequeTest, EmplaceAtEnd) {
    deque<int> dq = {1, 2, 3};
    auto it = dq.emplace(dq.end(), 4);
    EXPECT_EQ(dq.size(), 4);
    EXPECT_EQ(dq[3], 4);
    EXPECT_EQ(*it, 4);
}

TEST_F(DequeTest, InsertSingleElement) {
    deque<int> dq = {1, 2, 4, 5};
    auto it = dq.insert(dq.begin() + 2, 3);
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[2], 3);
    EXPECT_EQ(*it, 3);
}

TEST_F(DequeTest, InsertSingleElementAtBegin) {
    deque<int> dq = {2, 3, 4};
    auto it = dq.insert(dq.begin(), 1);
    EXPECT_EQ(dq.size(), 4);
    EXPECT_EQ(dq[0], 1);
}

TEST_F(DequeTest, InsertSingleElementAtEnd) {
    deque<int> dq = {1, 2, 3};
    auto it = dq.insert(dq.end(), 4);
    EXPECT_EQ(dq.size(), 4);
    EXPECT_EQ(dq[3], 4);
}

TEST_F(DequeTest, InsertRvalue) {
    deque<string> dq = {"hello", "world"};
    string s = "beautiful";
    dq.insert(dq.begin() + 1, move(s));
    EXPECT_EQ(dq.size(), 3);
    EXPECT_EQ(dq[1], "beautiful");
}

TEST_F(DequeTest, InsertNValues) {
    deque<int> dq = {1, 5};
    dq.insert(dq.begin() + 1, 3, 9);
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[0], 1);
    EXPECT_EQ(dq[1], 9);
    EXPECT_EQ(dq[2], 9);
    EXPECT_EQ(dq[3], 9);
    EXPECT_EQ(dq[4], 5);
}

TEST_F(DequeTest, InsertNValuesAtBegin) {
    deque<int> dq = {4, 5};
    dq.insert(dq.begin(), 2, 9);
    EXPECT_EQ(dq.size(), 4);
    EXPECT_EQ(dq[0], 9);
    EXPECT_EQ(dq[1], 9);
    EXPECT_EQ(dq[2], 4);
}

TEST_F(DequeTest, InsertNValuesAtEnd) {
    deque<int> dq = {1, 2};
    dq.insert(dq.end(), 3, 9);
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[2], 9);
    EXPECT_EQ(dq[3], 9);
    EXPECT_EQ(dq[4], 9);
}

TEST_F(DequeTest, InsertRange) {
    deque<int> dq = {1, 5};
    vector<int> vals = {2, 3, 4};
    dq.insert(dq.begin() + 1, vals.begin(), vals.end());
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[0], 1);
    EXPECT_EQ(dq[1], 2);
    EXPECT_EQ(dq[2], 3);
    EXPECT_EQ(dq[3], 4);
    EXPECT_EQ(dq[4], 5);
}

TEST_F(DequeTest, InsertRangeAtBegin) {
    deque<int> dq = {3, 4, 5};
    vector<int> vals = {1, 2};
    dq.insert(dq.begin(), vals.begin(), vals.end());
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[0], 1);
    EXPECT_EQ(dq[1], 2);
}

TEST_F(DequeTest, InsertRangeAtEnd) {
    deque<int> dq = {1, 2, 3};
    vector<int> vals = {4, 5};
    dq.insert(dq.end(), vals.begin(), vals.end());
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[3], 4);
    EXPECT_EQ(dq[4], 5);
}

TEST_F(DequeTest, InsertListRange) {
    deque<int> dq = {1, 5};
    list<int> lst = {2, 3, 4};
    dq.insert(dq.begin() + 1, lst.begin(), lst.end());
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[1], 2);
    EXPECT_EQ(dq[3], 4);
}

TEST_F(DequeTest, EraseSingleElement) {
    deque<int> dq = {1, 2, 3, 4, 5};
    auto it = dq.erase(dq.begin() + 2);
    EXPECT_EQ(dq.size(), 4);
    EXPECT_EQ(dq[2], 4);
    EXPECT_EQ(*it, 4);
}

TEST_F(DequeTest, EraseSingleElementAtBegin) {
    deque<int> dq = {1, 2, 3};
    auto it = dq.erase(dq.begin());
    EXPECT_EQ(dq.size(), 2);
    EXPECT_EQ(dq[0], 2);
    EXPECT_EQ(it, dq.begin());
}

TEST_F(DequeTest, EraseSingleElementAtEnd) {
    deque<int> dq = {1, 2, 3};
    auto it = dq.erase(dq.end() - 1);
    EXPECT_EQ(dq.size(), 2);
    EXPECT_EQ(dq[1], 2);
    EXPECT_EQ(it, dq.end());
}

TEST_F(DequeTest, EraseRange) {
    deque<int> dq = {1, 2, 3, 4, 5};
    auto it = dq.erase(dq.begin() + 1, dq.begin() + 4);
    EXPECT_EQ(dq.size(), 2);
    EXPECT_EQ(dq[0], 1);
    EXPECT_EQ(dq[1], 5);
    EXPECT_EQ(it, dq.begin() + 1);
}

TEST_F(DequeTest, EraseAll) {
    deque<int> dq = {1, 2, 3};
    auto it = dq.erase(dq.begin(), dq.end());
    EXPECT_TRUE(dq.empty());
    EXPECT_EQ(it, dq.end());
}

TEST_F(DequeTest, ResizeSmaller) {
    deque<int> dq = {1, 2, 3, 4, 5};
    dq.resize(3);
    EXPECT_EQ(dq.size(), 3);
    EXPECT_EQ(dq[2], 3);
}

TEST_F(DequeTest, ResizeLarger) {
    deque<int> dq = {1, 2, 3};
    dq.resize(5, 42);
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[3], 42);
    EXPECT_EQ(dq[4], 42);
}

TEST_F(DequeTest, ResizeLargerDefault) {
    deque<int> dq = {1, 2, 3};
    dq.resize(5);
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[3], 0);
    EXPECT_EQ(dq[4], 0);
}

TEST_F(DequeTest, AssignNValues) {
    deque<int> dq = {1, 2, 3, 4, 5};
    dq.assign(3, 42);
    EXPECT_EQ(dq.size(), 3);
    EXPECT_EQ(dq[0], 42);
    EXPECT_EQ(dq[1], 42);
    EXPECT_EQ(dq[2], 42);
}

TEST_F(DequeTest, AssignRange) {
    deque<int> dq = {1, 2, 3};
    vector<int> vals = {10, 20, 30, 40};
    dq.assign(vals.begin(), vals.end());
    EXPECT_EQ(dq.size(), 4);
    EXPECT_EQ(dq[0], 10);
    EXPECT_EQ(dq[3], 40);
}

TEST_F(DequeTest, AssignInitializerList) {
    deque<int> dq = {1, 2, 3};
    dq.assign({10, 20, 30, 40, 50});
    EXPECT_EQ(dq.size(), 5);
    EXPECT_EQ(dq[0], 10);
    EXPECT_EQ(dq[4], 50);
}

TEST_F(DequeTest, Clear) {
    deque<int> dq = {1, 2, 3, 4, 5};
    dq.clear();
    EXPECT_TRUE(dq.empty());
    EXPECT_EQ(dq.size(), 0);
}

TEST_F(DequeTest, ShrinkToFit) {
    deque<int> dq;
    for (int i = 0; i < 1000; ++i) {
        dq.push_back(i);
    }
    for (int i = 0; i < 500; ++i) {
        dq.pop_front();
    }
    dq.shrink_to_fit();
    EXPECT_EQ(dq.size(), 500);
}

TEST_F(DequeTest, Swap) {
    deque<int> dq1 = {1, 2, 3};
    deque<int> dq2 = {4, 5, 6, 7};
    dq1.swap(dq2);
    EXPECT_EQ(dq1.size(), 4);
    EXPECT_EQ(dq1[0], 4);
    EXPECT_EQ(dq2.size(), 3);
    EXPECT_EQ(dq2[0], 1);
}

TEST_F(DequeTest, SwapSelf) {
    deque<int> dq = {1, 2, 3};
    dq.swap(dq);
    EXPECT_EQ(dq.size(), 3);
    EXPECT_EQ(dq[0], 1);
}

TEST_F(DequeTest, EqualTo) {
    deque<int> dq1 = {1, 2, 3};
    deque<int> dq2 = {1, 2, 3};
    deque<int> dq3 = {1, 2, 4};
    EXPECT_TRUE(dq1.equal_to(dq2));
    EXPECT_FALSE(dq1.equal_to(dq3));
}

TEST_F(DequeTest, LessThan) {
    deque<int> dq1 = {1, 2, 3};
    deque<int> dq2 = {1, 2, 4};
    EXPECT_TRUE(dq1.less_than(dq2));
    EXPECT_FALSE(dq2.less_than(dq1));
}

TEST_F(DequeTest, EqualityOperator) {
    deque<int> dq1 = {1, 2, 3};
    deque<int> dq2 = {1, 2, 3};
    deque<int> dq3 = {1, 2, 4};
    EXPECT_TRUE(dq1 == dq2);
    EXPECT_FALSE(dq1 == dq3);
}

TEST_F(DequeTest, InequalityOperator) {
    deque<int> dq1 = {1, 2, 3};
    deque<int> dq2 = {4, 5, 6};
    EXPECT_TRUE(dq1 != dq2);
}

TEST_F(DequeTest, LessThanOperator) {
    deque<int> dq1 = {1, 2, 3};
    deque<int> dq2 = {1, 2, 4};
    EXPECT_TRUE(dq1 < dq2);
}

TEST_F(DequeTest, GreaterThanOperator) {
    deque<int> dq1 = {1, 2, 4};
    deque<int> dq2 = {1, 2, 3};
    EXPECT_TRUE(dq1 > dq2);
}

TEST_F(DequeTest, LargeNumberOfElements) {
    deque<int> dq;
    const size_t count = 10000;
    for (size_t i = 0; i < count; ++i) {
        dq.push_back(static_cast<int>(i));
    }
    EXPECT_EQ(dq.size(), count);
    EXPECT_EQ(dq.front(), 0);
    EXPECT_EQ(dq.back(), static_cast<int>(count - 1));
    for (size_t i = 0; i < count; ++i) {
        EXPECT_EQ(dq[i], static_cast<int>(i));
    }
}

TEST_F(DequeTest, PushFrontBackAlternating) {
    deque<int> dq;
    for (int i = 0; i < 100; ++i) {
        if (i % 2 == 0) {
            dq.push_back(i);
        } else {
            dq.push_front(i);
        }
    }
    EXPECT_EQ(dq.size(), 100);
}

TEST_F(DequeTest, CrossBufferBoundary) {
    deque<int> dq;
    for (int i = 0; i < 1000; ++i) {
        dq.push_back(i);
    }
    for (int i = 0; i < 1000; ++i) {
        EXPECT_EQ(dq[static_cast<size_t>(i)], i);
    }
}

TEST_F(DequeTest, CrossBufferErase) {
    deque<int> dq;
    for (int i = 0; i < 500; ++i) {
        dq.push_back(i);
    }
    dq.erase(dq.begin() + 100, dq.begin() + 400);
    EXPECT_EQ(dq.size(), 200);
    EXPECT_EQ(dq[0], 0);
    EXPECT_EQ(dq[99], 99);
    EXPECT_EQ(dq[100], 400);
}

TEST_F(DequeTest, StringType) {
    deque<string> dq;
    dq.push_back("hello");
    dq.push_front("world");
    dq.emplace_back("foo");
    EXPECT_EQ(dq.size(), 3);
    EXPECT_EQ(dq[0], "world");
    EXPECT_EQ(dq[1], "hello");
    EXPECT_EQ(dq[2], "foo");
}

TEST_F(DequeTest, StringCopy) {
    deque<string> dq1 = {"abc", "def"};
    deque<string> dq2 = dq1;
    EXPECT_EQ(dq2.size(), 2);
    EXPECT_EQ(dq2[0], "abc");
    EXPECT_EQ(dq2[1], "def");
}

TEST_F(DequeTest, StringMove) {
    deque<string> dq1 = {"abc", "def"};
    deque<string> dq2 = move(dq1);
    EXPECT_EQ(dq2.size(), 2);
    EXPECT_EQ(dq2[0], "abc");
}

TEST_F(DequeTest, RangeBasedForLoop) {
    deque<int> dq = {1, 2, 3, 4, 5};
    int sum = 0;
    for (auto val: dq) {
        sum += val;
    }
    EXPECT_EQ(sum, 15);
}

TEST_F(DequeTest, StdSortCompatibility) {
    deque<int> dq = {5, 3, 1, 4, 2};
    sort(dq.begin(), dq.end());
    for (size_t i = 0; i < dq.size(); ++i) {
        EXPECT_EQ(dq[i], static_cast<int>(i + 1));
    }
}

TEST_F(DequeTest, StdFindCompatibility) {
    deque<int> dq = {1, 2, 3, 4, 5};
    auto it = find(dq.begin(), dq.end(), 3);
    EXPECT_NE(it, dq.end());
    EXPECT_EQ(*it, 3);
}

TEST_F(DequeTest, IteratorIncrement) {
    deque<int> dq = {1, 2, 3};
    auto it = dq.begin();
    ++it;
    EXPECT_EQ(*it, 2);
}

TEST_F(DequeTest, IteratorDecrement) {
    deque<int> dq = {1, 2, 3};
    auto it = dq.end();
    --it;
    EXPECT_EQ(*it, 3);
}

TEST_F(DequeTest, IteratorAdvance) {
    deque<int> dq;
    for (int i = 0; i < 1000; ++i) {
        dq.push_back(i);
    }
    auto it = dq.begin();
    it += 500;
    EXPECT_EQ(*it, 500);
    it -= 300;
    EXPECT_EQ(*it, 200);
}

TEST_F(DequeTest, IteratorDistance) {
    deque<int> dq;
    for (int i = 0; i < 100; ++i) {
        dq.push_back(i);
    }
    EXPECT_EQ(dq.end() - dq.begin(), 100);
}

TEST_F(DequeTest, IteratorSubscript) {
    deque<int> dq;
    for (int i = 0; i < 1000; ++i) {
        dq.push_back(i);
    }
    auto it = dq.begin();
    EXPECT_EQ(it[500], 500);
    EXPECT_EQ(it[999], 999);
}

#ifdef NEFORCE_STATE_DEBUG

TEST_F(DequeTest, PopBackOnEmpty) {
    deque<int> dq;
    EXPECT_DEBUG_DEATH(dq.pop_back(), "");
}

TEST_F(DequeTest, PopFrontOnEmpty) {
    deque<int> dq;
    EXPECT_DEBUG_DEATH(dq.pop_front(), "");
}

TEST_F(DequeTest, FrontOnEmpty) {
    deque<int> dq;
    EXPECT_DEBUG_DEATH(ignore = dq.front(), "");
}

TEST_F(DequeTest, BackOnEmpty) {
    deque<int> dq;
    EXPECT_DEBUG_DEATH(ignore = dq.back(), "");
}

#endif
