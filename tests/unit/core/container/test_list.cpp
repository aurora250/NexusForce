#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct list_throwing_value {
        static int copies_before_throw;
        int value = 0;

        list_throwing_value() = default;

        explicit list_throwing_value(const int v) :
        value(v) {}

        list_throwing_value(const list_throwing_value& other) :
        value(other.value) {
            if (copies_before_throw == 0) {
                throw value_exception("list copy failure");
            }
            if (copies_before_throw > 0) {
                --copies_before_throw;
            }
        }

        list_throwing_value& operator=(const list_throwing_value& other) {
            value = other.value;
            return *this;
        }

        list_throwing_value(list_throwing_value&& other) noexcept :
        value(other.value) {}

        list_throwing_value& operator=(list_throwing_value&& other) noexcept {
            value = other.value;
            return *this;
        }
    };

    int list_throwing_value::copies_before_throw = -1;
} // namespace


class ListTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(ListTest, DefaultConstructor) {
    list<int> l;
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0);
}

TEST_F(ListTest, ConstructorWithSize) {
    list<int> l(5);
    EXPECT_EQ(l.size(), 5);
    EXPECT_FALSE(l.empty());
}

TEST_F(ListTest, ConstructorWithSizeAndValue) {
    list<int> l(5, 42);
    EXPECT_EQ(l.size(), 5);
    for (auto it = l.begin(); it != l.end(); ++it) {
        EXPECT_EQ(*it, 42);
    }
}

TEST_F(ListTest, ConstructorWithZeroSize) {
    list<int> l(0);
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0);
}

TEST_F(ListTest, InitializerListConstructor) {
    list<int> l = {1, 2, 3, 4, 5};
    EXPECT_EQ(l.size(), 5);
    auto it = l.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(*it++, 5);
}

TEST_F(ListTest, InitializerListAssignment) {
    list<int> l = {1, 2, 3};
    l = {4, 5, 6, 7};
    EXPECT_EQ(l.size(), 4);
    auto it = l.begin();
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(*it++, 5);
    EXPECT_EQ(*it++, 6);
    EXPECT_EQ(*it++, 7);
}

TEST_F(ListTest, RangeConstructor) {
    vector<int> vec = {10, 20, 30, 40, 50};
    list<int> l(vec.begin(), vec.end());
    EXPECT_EQ(l.size(), 5);
    auto it = l.begin();
    EXPECT_EQ(*it++, 10);
    EXPECT_EQ(*it++, 20);
}

TEST_F(ListTest, RangeConstructorEmpty) {
    vector<int> vec;
    list<int> l(vec.begin(), vec.end());
    EXPECT_TRUE(l.empty());
}

TEST_F(ListTest, CopyConstructor) {
    list<int> l1 = {1, 2, 3, 4, 5};
    list<int> l2(l1);
    EXPECT_EQ(l2.size(), 5);
    auto it1 = l1.begin();
    auto it2 = l2.begin();
    while (it1 != l1.end()) {
        EXPECT_EQ(*it1, *it2);
        ++it1;
        ++it2;
    }
}

TEST_F(ListTest, CopyAssignment) {
    list<int> l1 = {1, 2, 3};
    list<int> l2 = {4, 5, 6, 7, 8};
    l2 = l1;
    EXPECT_EQ(l2.size(), 3);
    auto it = l2.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 3);
}

TEST_F(ListTest, CopyAssignmentSelf) {
    list<int> l = {1, 2, 3};
    l = l;
    EXPECT_EQ(l.size(), 3);
}

TEST_F(ListTest, MoveConstructor) {
    list<int> l1 = {1, 2, 3, 4, 5};
    list<int> l2(move(l1));
    EXPECT_EQ(l2.size(), 5);
    auto it = l2.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(*it++, 5);
}

TEST_F(ListTest, MoveAssignment) {
    list<int> l1 = {1, 2, 3};
    list<int> l2 = {4, 5, 6, 7};
    l2 = move(l1);
    EXPECT_EQ(l2.size(), 3);
}

TEST_F(ListTest, MoveAssignmentSelf) {
    list<int> l = {1, 2, 3};
    l = move(l);
    EXPECT_EQ(l.size(), 3);
}

TEST_F(ListTest, BeginEnd) {
    list<int> l = {1, 2, 3};
    auto it = l.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    ++it;
    EXPECT_EQ(*it, 3);
    ++it;
    EXPECT_EQ(it, l.end());
}

TEST_F(ListTest, ConstBeginEnd) {
    const list<int> l = {1, 2, 3};
    auto it = l.begin();
    EXPECT_EQ(*it, 1);
}

TEST_F(ListTest, CbeginCend) {
    list<int> l = {1, 2, 3};
    auto it = l.cbegin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
}

TEST_F(ListTest, ReverseBeginEnd) {
    list<int> l = {1, 2, 3};
    auto rit = l.rbegin();
    EXPECT_EQ(*rit, 3);
    ++rit;
    EXPECT_EQ(*rit, 2);
    ++rit;
    EXPECT_EQ(*rit, 1);
    ++rit;
    EXPECT_EQ(rit, l.rend());
}

TEST_F(ListTest, ConstReverseBeginEnd) {
    const list<int> l = {1, 2, 3};
    auto rit = l.rbegin();
    EXPECT_EQ(*rit, 3);
}

TEST_F(ListTest, Size) {
    list<int> l;
    EXPECT_EQ(l.size(), 0);
    l.push_back(1);
    EXPECT_EQ(l.size(), 1);
    l.push_back(2);
    EXPECT_EQ(l.size(), 2);
}

TEST_F(ListTest, MaxSize) {
    list<int> l;
    EXPECT_GT(l.max_size(), 0);
}

TEST_F(ListTest, Empty) {
    list<int> l;
    EXPECT_TRUE(l.empty());
    l.push_back(1);
    EXPECT_FALSE(l.empty());
    l.pop_front();
    EXPECT_TRUE(l.empty());
}

TEST_F(ListTest, Front) {
    list<int> l = {10, 20, 30};
    EXPECT_EQ(l.front(), 10);
    l.front() = 100;
    EXPECT_EQ(l.front(), 100);
}

TEST_F(ListTest, ConstFront) {
    const list<int> l = {10, 20, 30};
    EXPECT_EQ(l.front(), 10);
}

TEST_F(ListTest, Back) {
    list<int> l = {10, 20, 30};
    EXPECT_EQ(l.back(), 30);
    l.back() = 300;
    EXPECT_EQ(l.back(), 300);
}

TEST_F(ListTest, ConstBack) {
    const list<int> l = {10, 20, 30};
    EXPECT_EQ(l.back(), 30);
}

TEST_F(ListTest, At) {
    list<int> l = {1, 2, 3, 4, 5};
    EXPECT_EQ(l.at(0), 1);
    EXPECT_EQ(l.at(2), 3);
    EXPECT_EQ(l.at(4), 5);
    l.at(2) = 10;
    EXPECT_EQ(l.at(2), 10);
}

TEST_F(ListTest, ConstAt) {
    const list<int> l = {1, 2, 3, 4, 5};
    EXPECT_EQ(l.at(0), 1);
    EXPECT_EQ(l.at(4), 5);
}

TEST_F(ListTest, SubscriptOperator) {
    list<int> l = {1, 2, 3, 4, 5};
    EXPECT_EQ(l[0], 1);
    EXPECT_EQ(l[2], 3);
    l[2] = 10;
    EXPECT_EQ(l[2], 10);
}

TEST_F(ListTest, ConstSubscriptOperator) {
    const list<int> l = {1, 2, 3};
    EXPECT_EQ(l[1], 2);
}

TEST_F(ListTest, PushBack) {
    list<int> l;
    l.push_back(1);
    l.push_back(2);
    l.push_back(3);
    EXPECT_EQ(l.size(), 3);
    EXPECT_EQ(l.front(), 1);
    EXPECT_EQ(l.back(), 3);
}

TEST_F(ListTest, PushFront) {
    list<int> l;
    l.push_front(1);
    l.push_front(2);
    l.push_front(3);
    EXPECT_EQ(l.size(), 3);
    EXPECT_EQ(l.front(), 3);
    EXPECT_EQ(l.back(), 1);
}

TEST_F(ListTest, PushBackRvalue) {
    list<string> l;
    string s = "hello";
    l.push_back(move(s));
    EXPECT_EQ(l.front(), "hello");
}

TEST_F(ListTest, PushFrontRvalue) {
    list<string> l;
    string s = "world";
    l.push_front(move(s));
    EXPECT_EQ(l.front(), "world");
}

TEST_F(ListTest, PopBack) {
    list<int> l = {1, 2, 3};
    l.pop_back();
    EXPECT_EQ(l.size(), 2);
    EXPECT_EQ(l.back(), 2);
    l.pop_back();
    EXPECT_EQ(l.size(), 1);
    EXPECT_EQ(l.back(), 1);
}

TEST_F(ListTest, PopFront) {
    list<int> l = {1, 2, 3};
    l.pop_front();
    EXPECT_EQ(l.size(), 2);
    EXPECT_EQ(l.front(), 2);
    l.pop_front();
    EXPECT_EQ(l.size(), 1);
    EXPECT_EQ(l.front(), 3);
}

TEST_F(ListTest, EmplaceBack) {
    list<string> l;
    l.emplace_back("hello");
    l.emplace_back("world");
    EXPECT_EQ(l.size(), 2);
    EXPECT_EQ(l.front(), "hello");
    EXPECT_EQ(l.back(), "world");
}

TEST_F(ListTest, EmplaceFront) {
    list<string> l;
    l.emplace_front("hello");
    l.emplace_front("world");
    EXPECT_EQ(l.front(), "world");
    EXPECT_EQ(l.back(), "hello");
}

TEST_F(ListTest, Emplace) {
    list<int> l = {1, 2, 4, 5};
    auto it = l.emplace(++(++l.begin()), 3);
    EXPECT_EQ(l.size(), 5);
    EXPECT_EQ(*it, 3);
    auto check = l.begin();
    EXPECT_EQ(*check++, 1);
    EXPECT_EQ(*check++, 2);
    EXPECT_EQ(*check++, 3);
    EXPECT_EQ(*check++, 4);
    EXPECT_EQ(*check++, 5);
}

TEST_F(ListTest, EmplaceAtBegin) {
    list<int> l = {2, 3, 4};
    l.emplace(l.begin(), 1);
    EXPECT_EQ(l.front(), 1);
}

TEST_F(ListTest, EmplaceAtEnd) {
    list<int> l = {1, 2, 3};
    l.emplace(l.end(), 4);
    EXPECT_EQ(l.back(), 4);
}

TEST_F(ListTest, InsertSingleElement) {
    list<int> l = {1, 2, 4, 5};
    auto it = l.insert(++(++l.begin()), 3);
    EXPECT_EQ(l.size(), 5);
    EXPECT_EQ(*it, 3);
}

TEST_F(ListTest, InsertSingleElementAtBegin) {
    list<int> l = {2, 3, 4};
    l.insert(l.begin(), 1);
    EXPECT_EQ(l.front(), 1);
}

TEST_F(ListTest, InsertSingleElementAtEnd) {
    list<int> l = {1, 2, 3};
    l.insert(l.end(), 4);
    EXPECT_EQ(l.back(), 4);
}

TEST_F(ListTest, InsertRvalue) {
    list<string> l = {"hello", "world"};
    string s = "beautiful";
    l.insert(++l.begin(), move(s));
    EXPECT_EQ(l.size(), 3);
    auto it = l.begin();
    EXPECT_EQ(*it++, "hello");
    EXPECT_EQ(*it++, "beautiful");
    EXPECT_EQ(*it++, "world");
}

TEST_F(ListTest, InsertNValues) {
    list<int> l = {1, 5};
    l.insert(++l.begin(), 3, 9);
    EXPECT_EQ(l.size(), 5);
    auto it = l.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 9);
    EXPECT_EQ(*it++, 9);
    EXPECT_EQ(*it++, 9);
    EXPECT_EQ(*it++, 5);
}

TEST_F(ListTest, InsertNZeroValues) {
    list<int> l = {1, 2};
    l.insert(l.begin(), 0, 9);
    EXPECT_EQ(l.size(), 2);
}

TEST_F(ListTest, InsertRange) {
    list<int> l = {1, 5};
    vector<int> vals = {2, 3, 4};
    l.insert(++l.begin(), vals.begin(), vals.end());
    EXPECT_EQ(l.size(), 5);
    auto it = l.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(*it++, 5);
}

TEST_F(ListTest, InsertEmptyRange) {
    list<int> l = {1, 2, 3};
    vector<int> vals;
    l.insert(l.begin(), vals.begin(), vals.end());
    EXPECT_EQ(l.size(), 3);
}

TEST_F(ListTest, InsertInitializerList) {
    list<int> l = {1, 5};
    l.insert(++l.begin(), {2, 3, 4});
    EXPECT_EQ(l.size(), 5);
}

TEST_F(ListTest, EraseSingleElement) {
    list<int> l = {1, 2, 3, 4, 5};
    auto it = l.erase(++(++l.begin()));
    EXPECT_EQ(l.size(), 4);
    EXPECT_EQ(*it, 4);
}

TEST_F(ListTest, EraseSingleElementAtBegin) {
    list<int> l = {1, 2, 3};
    auto it = l.erase(l.begin());
    EXPECT_EQ(l.size(), 2);
    EXPECT_EQ(l.front(), 2);
    EXPECT_EQ(it, l.begin());
}

TEST_F(ListTest, EraseSingleElementAtEnd) {
    list<int> l = {1, 2, 3};
    auto it = l.erase(--l.end());
    EXPECT_EQ(l.size(), 2);
    EXPECT_EQ(l.back(), 2);
    EXPECT_EQ(it, l.end());
}

TEST_F(ListTest, EraseRange) {
    list<int> l = {1, 2, 3, 4, 5};
    auto it = l.erase(++l.begin(), --l.end());
    EXPECT_EQ(l.size(), 2);
    EXPECT_EQ(l.front(), 1);
    EXPECT_EQ(l.back(), 5);
    EXPECT_EQ(it, --l.end());
}

TEST_F(ListTest, EraseAll) {
    list<int> l = {1, 2, 3};
    auto it = l.erase(l.begin(), l.end());
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(it, l.end());
}

TEST_F(ListTest, AssignNValues) {
    list<int> l = {1, 2, 3, 4, 5};
    l.assign(3, 42);
    EXPECT_EQ(l.size(), 3);
    for (auto val: l) {
        EXPECT_EQ(val, 42);
    }
}

TEST_F(ListTest, AssignRange) {
    list<int> l = {1, 2, 3};
    vector<int> vals = {10, 20, 30, 40};
    l.assign(vals.begin(), vals.end());
    EXPECT_EQ(l.size(), 4);
}

TEST_F(ListTest, AssignInitializerList) {
    list<int> l = {1, 2, 3};
    l.assign({10, 20, 30, 40, 50});
    EXPECT_EQ(l.size(), 5);
}

TEST_F(ListTest, Clear) {
    list<int> l = {1, 2, 3, 4, 5};
    l.clear();
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0);
}

TEST_F(ListTest, Swap) {
    list<int> l1 = {1, 2, 3};
    list<int> l2 = {4, 5, 6, 7};
    l1.swap(l2);
    EXPECT_EQ(l1.size(), 4);
    EXPECT_EQ(l2.size(), 3);
    EXPECT_EQ(l1.front(), 4);
    EXPECT_EQ(l2.front(), 1);
}

TEST_F(ListTest, SwapSelf) {
    list<int> l = {1, 2, 3};
    l.swap(l);
    EXPECT_EQ(l.size(), 3);
}

TEST_F(ListTest, Transfer) {
    list<int> l1 = {1, 2, 3, 4, 5, 6};
    auto first = ++l1.begin();
    auto last = --(--l1.end());
    l1.transfer(l1.end(), first, last);

    auto it = l1.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 5);
    EXPECT_EQ(*it++, 6);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 4);
}

TEST_F(ListTest, TransferSelf) {
    list<int> l = {1, 2, 3, 4, 5};
    auto first = ++l.begin();
    auto last = --l.end();
    l.transfer(l.end(), first, last);
    EXPECT_EQ(l.size(), 5);
}

TEST_F(ListTest, RemoveIf) {
    list<int> l = {1, 2, 3, 4, 5, 6};
    l.remove_if([](int x) { return x % 2 == 0; });
    EXPECT_EQ(l.size(), 3);
    auto it = l.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 5);
}

TEST_F(ListTest, Remove) {
    list<int> l = {1, 2, 3, 2, 4, 2, 5};
    l.remove(2);
    EXPECT_EQ(l.size(), 4);
    auto it = l.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(*it++, 5);
}

TEST_F(ListTest, SpliceWhole) {
    list<int> l1 = {1, 2, 3};
    list<int> l2 = {4, 5, 6};
    l1.splice(l1.end(), l2);
    EXPECT_EQ(l1.size(), 6);
    EXPECT_TRUE(l2.empty());
    auto it = l1.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(*it++, 5);
    EXPECT_EQ(*it++, 6);
}

TEST_F(ListTest, SpliceSingle) {
    list<int> l1 = {1, 2, 5};
    list<int> l2 = {3, 4};
    auto it = l2.begin();
    l1.splice(++(++l1.begin()), l2, it);
    EXPECT_EQ(l1.size(), 4);
    EXPECT_EQ(l2.size(), 1);
}

TEST_F(ListTest, SpliceRange) {
    list<int> l1 = {1, 5};
    list<int> l2 = {2, 3, 4};
    l1.splice(++l1.begin(), l2, l2.begin(), l2.end());
    EXPECT_EQ(l1.size(), 5);
    EXPECT_TRUE(l2.empty());
}

TEST_F(ListTest, Merge) {
    list<int> l1 = {1, 3, 5, 7};
    list<int> l2 = {2, 4, 6, 8};
    l1.merge(l2);
    EXPECT_EQ(l1.size(), 8);
    EXPECT_TRUE(l2.empty());
    int expected = 1;
    for (auto val: l1) {
        EXPECT_EQ(val, expected++);
    }
}

TEST_F(ListTest, MergeIf) {
    list<int> l1 = {8, 6, 4, 2};
    list<int> l2 = {7, 5, 3, 1};
    l1.merge_if(l2, greater<int>());
    EXPECT_EQ(l1.size(), 8);
    EXPECT_TRUE(l2.empty());
    int expected = 8;
    for (auto val: l1) {
        EXPECT_EQ(val, expected--);
    }
}

TEST_F(ListTest, Reverse) {
    list<int> l = {1, 2, 3, 4, 5};
    l.reverse();
    auto it = l.begin();
    EXPECT_EQ(*it++, 5);
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 1);
}

TEST_F(ListTest, ReverseEmpty) {
    list<int> l;
    l.reverse();
    EXPECT_TRUE(l.empty());
}

TEST_F(ListTest, ReverseSingleElement) {
    list<int> l = {42};
    l.reverse();
    EXPECT_EQ(l.front(), 42);
}

TEST_F(ListTest, Unique) {
    list<int> l = {1, 1, 2, 2, 2, 3, 3, 3, 3, 4};
    l.unique();
    EXPECT_EQ(l.size(), 4);
    auto it = l.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 4);
}

TEST_F(ListTest, UniqueIf) {
    list<int> l = {1, 1, 2, 2, 3, 3};
    l.unique_if(equal_to<int>());
    EXPECT_EQ(l.size(), 3);
}

TEST_F(ListTest, Sort) {
    list<int> l = {5, 3, 1, 4, 2};
    l.sort();
    auto it = l.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(*it++, 5);
}

TEST_F(ListTest, SortIf) {
    list<int> l = {1, 2, 3, 4, 5};
    l.sort_if(greater<int>());
    auto it = l.begin();
    EXPECT_EQ(*it++, 5);
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(*it++, 3);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 1);
}

TEST_F(ListTest, SortEmpty) {
    list<int> l;
    l.sort();
    EXPECT_TRUE(l.empty());
}

TEST_F(ListTest, SortSingleElement) {
    list<int> l = {42};
    l.sort();
    EXPECT_EQ(l.front(), 42);
}

TEST_F(ListTest, EqualTo) {
    list<int> l1 = {1, 2, 3};
    list<int> l2 = {1, 2, 3};
    list<int> l3 = {1, 2, 4};
    EXPECT_TRUE(l1.equal_to(l2));
    EXPECT_FALSE(l1.equal_to(l3));
}

TEST_F(ListTest, LessThan) {
    list<int> l1 = {1, 2, 3};
    list<int> l2 = {1, 2, 4};
    EXPECT_TRUE(l1.less_than(l2));
    EXPECT_FALSE(l2.less_than(l1));
}

TEST_F(ListTest, EqualityOperator) {
    list<int> l1 = {1, 2, 3};
    list<int> l2 = {1, 2, 3};
    list<int> l3 = {1, 2, 4};
    EXPECT_TRUE(l1 == l2);
    EXPECT_FALSE(l1 == l3);
}

TEST_F(ListTest, InequalityOperator) {
    list<int> l1 = {1, 2, 3};
    list<int> l2 = {4, 5, 6};
    EXPECT_TRUE(l1 != l2);
}

TEST_F(ListTest, LessThanOperator) {
    list<int> l1 = {1, 2, 3};
    list<int> l2 = {1, 2, 4};
    EXPECT_TRUE(l1 < l2);
}

TEST_F(ListTest, GreaterThanOperator) {
    list<int> l1 = {1, 2, 4};
    list<int> l2 = {1, 2, 3};
    EXPECT_TRUE(l1 > l2);
}

TEST_F(ListTest, LargeNumberOfElements) {
    list<int> l;
    const size_t count = 10000;
    for (size_t i = 0; i < count; ++i) {
        l.push_back(static_cast<int>(i));
    }
    EXPECT_EQ(l.size(), count);
    EXPECT_EQ(l.front(), 0);
    EXPECT_EQ(l.back(), static_cast<int>(count - 1));
}

TEST_F(ListTest, StringType) {
    list<string> l;
    l.push_back("hello");
    l.push_front("world");
    l.emplace_back("foo");
    EXPECT_EQ(l.size(), 3);
    auto it = l.begin();
    EXPECT_EQ(*it++, "world");
    EXPECT_EQ(*it++, "hello");
    EXPECT_EQ(*it++, "foo");
}

TEST_F(ListTest, StringCopy) {
    list<string> l1 = {"abc", "def"};
    list<string> l2 = l1;
    EXPECT_EQ(l2.size(), 2);
    auto it = l2.begin();
    EXPECT_EQ(*it++, "abc");
    EXPECT_EQ(*it++, "def");
}

TEST_F(ListTest, RangeBasedForLoop) {
    list<int> l = {1, 2, 3, 4, 5};
    int sum = 0;
    for (auto val: l) {
        sum += val;
    }
    EXPECT_EQ(sum, 15);
}

TEST_F(ListTest, StdFindCompatibility) {
    list<int> l = {1, 2, 3, 4, 5};
    auto it = find(l.begin(), l.end(), 3);
    EXPECT_NE(it, l.end());
    EXPECT_EQ(*it, 3);
}

TEST_F(ListTest, IteratorIncrementDecrement) {
    list<int> l = {1, 2, 3};
    auto it = l.begin();
    ++it;
    EXPECT_EQ(*it, 2);
    --it;
    EXPECT_EQ(*it, 1);
}

TEST_F(ListTest, ClearOnEmpty) {
    list<int> l;
    l.clear();
    EXPECT_TRUE(l.empty());
}

TEST_F(ListTest, EraseOnEmpty) {
    list<int> l;
    auto it = l.erase(l.begin());
    EXPECT_EQ(it, l.end());
}

#ifdef NEFORCE_STATE_DEBUG

TEST_F(ListTest, FrontOnEmpty) {
    list<int> l;
    EXPECT_DEBUG_DEATH(ignore = l.front(), "");
}

TEST_F(ListTest, BackOnEmpty) {
    list<int> l;
    EXPECT_DEBUG_DEATH(ignore = l.back(), "");
}

#endif

TEST_F(ListTest, IteratorEquality) {
    list<int> l = {1, 2, 3};
    auto it1 = l.begin();
    auto it2 = l.begin();
    auto it3 = l.end();
    EXPECT_TRUE(it1 == it2);
    EXPECT_FALSE(it1 == it3);
}

TEST_F(ListTest, IteratorBase) {
    list<int> l = {1, 2, 3};
    auto it = l.begin();
    EXPECT_NE(it.base(), nullptr);
}

TEST_F(ListTest, IteratorContainer) {
    list<int> l;
    auto it = l.begin();
    EXPECT_EQ(it.container(), &l);
}

TEST_F(ListTest, ConstEndMatchesCend) {
    const list<int> l = {1, 2, 3};
    EXPECT_EQ(l.end(), l.cend());
    EXPECT_EQ(l.begin(), l.cbegin());
    EXPECT_EQ(*l.begin(), 1);
}

TEST_F(ListTest, TransferSamePositionIsNoOp) {
    list<int> l = {1, 2, 3};
    l.transfer(l.end(), l.begin(), l.end());
    ASSERT_EQ(l.size(), 3u);
    auto it = l.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it++, 3);
}

TEST_F(ListTest, SpliceNoOpsPreserveList) {
    list<int> l1 = {1, 2};
    list<int> l2 = {3, 4};
    l1.splice(l1.begin(), l2, l2.begin(), l2.begin());
    EXPECT_EQ(l1.size(), 2u);
    EXPECT_EQ(l2.size(), 2u);
    l1.splice(l1.begin(), l1, l1.begin());
    EXPECT_EQ(l1.size(), 2u);
    EXPECT_EQ(*l1.begin(), 1);
}

TEST_F(ListTest, ThrowingConstructorRollsBack) {
    list_throwing_value::copies_before_throw = 1;
    EXPECT_THROW((list<list_throwing_value>(3, list_throwing_value(4))), value_exception);
    list_throwing_value::copies_before_throw = 1;
    list<list_throwing_value> source;
    source.emplace_back(1);
    source.emplace_back(2);
    list_throwing_value::copies_before_throw = 1;
    EXPECT_THROW((list<list_throwing_value>(source.begin(), source.end())), value_exception);
    list_throwing_value::copies_before_throw = 1;
    EXPECT_THROW((list<list_throwing_value>(source, allocator<list_node<list_throwing_value>>())), value_exception);
    list_throwing_value::copies_before_throw = -1;
}

TEST_F(ListTest, ThrowingAssignmentAndInsertsRollBack) {
    list<list_throwing_value> source;
    source.emplace_back(1);
    source.emplace_back(2);
    source.emplace_back(3);
    list<list_throwing_value> target;
    target.emplace_back(99);
    list_throwing_value::copies_before_throw = 1;
    EXPECT_THROW(target = source, value_exception);
    EXPECT_TRUE(target.empty());

    target.emplace_back(10);
    list_throwing_value::copies_before_throw = 1;
    EXPECT_THROW(target.insert(target.end(), source.begin(), source.end()), value_exception);
    ASSERT_EQ(target.size(), 1u);
    EXPECT_EQ(target.front().value, 10);

    list_throwing_value value(7);
    list_throwing_value::copies_before_throw = 1;
    EXPECT_THROW(target.insert(target.end(), 3, value), value_exception);
    ASSERT_EQ(target.size(), 1u);
    EXPECT_EQ(target.front().value, 10);
    list_throwing_value::copies_before_throw = -1;
}
