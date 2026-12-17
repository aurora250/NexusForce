#include <NeForce/core/algorithm/numeric.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/container/deque.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/priority_queue.hpp>
#include <NeForce/core/container/queue.hpp>
#include <NeForce/core/container/set.hpp>
#include <NeForce/core/container/stack.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
#include <NeForce/core/container/vector.hpp>

using namespace neforce;

namespace {
    struct nested_vector_value {
        vector<string> items;
    };

    struct incomplete_graph_node;

    struct incomplete_graph_holder {
        vector<incomplete_graph_node> children;
        vector<incomplete_graph_node, std::allocator<incomplete_graph_node>> children_std_alloc;
        incomplete_graph_holder* parent = nullptr;
    };

    struct incomplete_graph_node {
        int value = 0;
        incomplete_graph_holder kids;
    };

    struct vector_throwing_value {
        static int copies_before_throw;
        static int moves_before_throw;
        static int defaults_before_throw;
        int value = 0;

        vector_throwing_value() {
            if (defaults_before_throw == 0) {
                throw value_exception("vector default failure");
            }
            if (defaults_before_throw > 0) {
                --defaults_before_throw;
            }
        }

        explicit vector_throwing_value(const int v) :
        value(v) {}

        vector_throwing_value(const vector_throwing_value& other) :
        value(other.value) {
            if (copies_before_throw == 0) {
                throw value_exception("vector copy failure");
            }
            if (copies_before_throw > 0) {
                --copies_before_throw;
            }
        }

        vector_throwing_value& operator=(const vector_throwing_value& other) {
            value = other.value;
            return *this;
        }

        vector_throwing_value(vector_throwing_value&& other) :
        value(other.value) {
            if (moves_before_throw == 0) {
                throw value_exception("vector move failure");
            }
            if (moves_before_throw > 0) {
                --moves_before_throw;
            }
        }

        vector_throwing_value& operator=(vector_throwing_value&& other) {
            value = other.value;
            return *this;
        }
    };

    int vector_throwing_value::copies_before_throw = -1;
    int vector_throwing_value::moves_before_throw = -1;
    int vector_throwing_value::defaults_before_throw = -1;
} // namespace


class VectorTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(VectorTest, DefaultConstructor) {
    vector<int> v;
    EXPECT_TRUE(v.empty());
    EXPECT_EQ(v.size(), 0);
    EXPECT_EQ(v.capacity(), 0);
    EXPECT_EQ(v.data(), nullptr);
}

TEST_F(VectorTest, ConstructorWithSize) {
    vector<int> v(5);
    EXPECT_EQ(v.size(), 5);
    EXPECT_FALSE(v.empty());
    for (size_t i = 0; i < v.size(); ++i) {
        EXPECT_EQ(v[i], 0);
    }
}

TEST_F(VectorTest, ConstructorWithSizeAndValue) {
    vector<int> v(5, 42);
    EXPECT_EQ(v.size(), 5);
    for (size_t i = 0; i < v.size(); ++i) {
        EXPECT_EQ(v[i], 42);
    }
}

TEST_F(VectorTest, ConstructorWithInt32Size) {
    vector<int> v(static_cast<int32_t>(3), 10);
    EXPECT_EQ(v.size(), 3);
    EXPECT_EQ(v[0], 10);
}

TEST_F(VectorTest, ConstructorWithInt64Size) {
    vector<int> v(static_cast<int64_t>(4), 20);
    EXPECT_EQ(v.size(), 4);
    EXPECT_EQ(v[0], 20);
}

TEST_F(VectorTest, ConstructorWithZeroSize) {
    vector<int> v(0);
    EXPECT_TRUE(v.empty());
    EXPECT_EQ(v.size(), 0);
}

TEST_F(VectorTest, InitializerListConstructor) {
    vector<int> v = {1, 2, 3, 4, 5};
    EXPECT_EQ(v.size(), 5);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(v[1], 2);
    EXPECT_EQ(v[2], 3);
    EXPECT_EQ(v[3], 4);
    EXPECT_EQ(v[4], 5);
}

TEST_F(VectorTest, InitializerListAssignment) {
    vector<int> v = {1, 2, 3};
    v = {4, 5, 6, 7};
    EXPECT_EQ(v.size(), 4);
    EXPECT_EQ(v[0], 4);
    EXPECT_EQ(v[1], 5);
    EXPECT_EQ(v[2], 6);
    EXPECT_EQ(v[3], 7);
}

TEST_F(VectorTest, InitializerListAssignmentSmaller) {
    vector<int> v = {1, 2, 3, 4, 5};
    v = {10, 20};
    EXPECT_EQ(v.size(), 2);
    EXPECT_EQ(v[0], 10);
    EXPECT_EQ(v[1], 20);
}

TEST_F(VectorTest, InitializerListAssignmentLarger) {
    vector<int> v = {1, 2};
    v = {10, 20, 30, 40};
    EXPECT_EQ(v.size(), 4);
}

TEST_F(VectorTest, RangeConstructor) {
    vector<int> vec = {10, 20, 30, 40, 50};
    vector<int> v(vec.begin(), vec.end());
    EXPECT_EQ(v.size(), 5);
    EXPECT_EQ(v[0], 10);
    EXPECT_EQ(v[4], 50);
}

TEST_F(VectorTest, RangeConstructorWithList) {
    list<int> lst = {1, 2, 3};
    vector<int> v(lst.begin(), lst.end());
    EXPECT_EQ(v.size(), 3);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(v[2], 3);
}

TEST_F(VectorTest, RangeConstructorWithIteratorAndSize) {
    vector<int> vec = {1, 2, 3, 4, 5};
    vector<int> v(vec.begin(), 3);
    EXPECT_EQ(v.size(), 3);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(v[2], 3);
}

TEST_F(VectorTest, RangeConstructorEmpty) {
    vector<int> vec;
    vector<int> v(vec.begin(), vec.end());
    EXPECT_TRUE(v.empty());
}

TEST_F(VectorTest, CopyConstructor) {
    vector<int> v1 = {1, 2, 3, 4, 5};
    vector<int> v2(v1);
    EXPECT_EQ(v2.size(), 5);
    EXPECT_EQ(v2[0], 1);
    EXPECT_EQ(v2[4], 5);
}

TEST_F(VectorTest, CopyAssignment) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {4, 5, 6, 7, 8};
    v2 = v1;
    EXPECT_EQ(v2.size(), 3);
    EXPECT_EQ(v2[0], 1);
    EXPECT_EQ(v2[2], 3);
}

TEST_F(VectorTest, CopyAssignmentSelf) {
    vector<int> v = {1, 2, 3};
    v = v;
    EXPECT_EQ(v.size(), 3);
    EXPECT_EQ(v[0], 1);
}

TEST_F(VectorTest, MoveConstructor) {
    vector<int> v1 = {1, 2, 3, 4, 5};
    vector<int> v2(move(v1));
    EXPECT_EQ(v2.size(), 5);
    EXPECT_EQ(v2[0], 1);
    EXPECT_EQ(v2[4], 5);
}

TEST_F(VectorTest, MoveAssignment) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {4, 5, 6, 7};
    v2 = move(v1);
    EXPECT_EQ(v2.size(), 3);
    EXPECT_EQ(v2[0], 1);
    EXPECT_EQ(v2[2], 3);
}

TEST_F(VectorTest, MoveAssignmentSelf) {
    vector<int> v = {1, 2, 3};
    v = move(v);
    EXPECT_EQ(v.size(), 3);
}

TEST_F(VectorTest, BeginEnd) {
    vector<int> v = {1, 2, 3, 4, 5};
    auto it = v.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    auto end_it = v.end();
    EXPECT_EQ(end_it - v.begin(), 5);
}

TEST_F(VectorTest, ConstBeginEnd) {
    const vector<int> v = {1, 2, 3, 4, 5};
    auto it = v.begin();
    EXPECT_EQ(*it, 1);
}

TEST_F(VectorTest, CbeginCend) {
    vector<int> v = {1, 2, 3};
    auto it = v.cbegin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
}

TEST_F(VectorTest, ReverseBeginEnd) {
    vector<int> v = {1, 2, 3};
    auto rit = v.rbegin();
    EXPECT_EQ(*rit, 3);
    ++rit;
    EXPECT_EQ(*rit, 2);
}

TEST_F(VectorTest, ConstReverseBeginEnd) {
    const vector<int> v = {1, 2, 3};
    auto rit = v.rbegin();
    EXPECT_EQ(*rit, 3);
}

TEST_F(VectorTest, Size) {
    vector<int> v;
    EXPECT_EQ(v.size(), 0);
    v.push_back(1);
    EXPECT_EQ(v.size(), 1);
    v.push_back(2);
    EXPECT_EQ(v.size(), 2);
}

TEST_F(VectorTest, MaxSize) {
    vector<int> v;
    EXPECT_GT(v.max_size(), 0);
}

TEST_F(VectorTest, Capacity) {
    vector<int> v;
    EXPECT_EQ(v.capacity(), 0);
    v.reserve(100);
    EXPECT_GE(v.capacity(), 100);
}

TEST_F(VectorTest, Empty) {
    vector<int> v;
    EXPECT_TRUE(v.empty());
    v.push_back(1);
    EXPECT_FALSE(v.empty());
    v.pop_back();
    EXPECT_TRUE(v.empty());
}

TEST_F(VectorTest, Data) {
    vector<int> v = {1, 2, 3, 4, 5};
    int* ptr = v.data();
    EXPECT_EQ(*ptr, 1);
    EXPECT_EQ(*(ptr + 4), 5);
}

TEST_F(VectorTest, ConstData) {
    const vector<int> v = {1, 2, 3};
    const int* ptr = v.data();
    EXPECT_EQ(*ptr, 1);
}

TEST_F(VectorTest, View) {
    vector<int> v = {1, 2, 3, 4, 5};
    auto view = v.view();
    EXPECT_EQ(view.size(), 5);
    EXPECT_EQ(view[0], 1);
}

TEST_F(VectorTest, ConstView) {
    const vector<int> v = {1, 2, 3};
    auto view = v.view();
    EXPECT_EQ(view.size(), 3);
}

TEST_F(VectorTest, ViewWithOffsetAndCount) {
    vector<int> v = {1, 2, 3, 4, 5};
    auto view = v.view(1, 3);
    EXPECT_EQ(view.size(), 3);
    EXPECT_EQ(view[0], 2);
    EXPECT_EQ(view[2], 4);
}

TEST_F(VectorTest, ConstViewWithOffsetAndCount) {
    const vector<int> v = {1, 2, 3, 4, 5};
    auto view = v.view(2, 2);
    EXPECT_EQ(view.size(), 2);
    EXPECT_EQ(view[0], 3);
}

TEST_F(VectorTest, ViewWithNpos) {
    vector<int> v = {1, 2, 3, 4, 5};
    auto view = v.view(2, vector<int>::npos);
    EXPECT_EQ(view.size(), 3);
}

TEST_F(VectorTest, Front) {
    vector<int> v = {10, 20, 30};
    EXPECT_EQ(v.front(), 10);
    v.front() = 100;
    EXPECT_EQ(v.front(), 100);
}

TEST_F(VectorTest, ConstFront) {
    const vector<int> v = {10, 20, 30};
    EXPECT_EQ(v.front(), 10);
}

TEST_F(VectorTest, Back) {
    vector<int> v = {10, 20, 30};
    EXPECT_EQ(v.back(), 30);
    v.back() = 300;
    EXPECT_EQ(v.back(), 300);
}

TEST_F(VectorTest, ConstBack) {
    const vector<int> v = {10, 20, 30};
    EXPECT_EQ(v.back(), 30);
}

TEST_F(VectorTest, At) {
    vector<int> v = {1, 2, 3, 4, 5};
    EXPECT_EQ(v.at(0), 1);
    EXPECT_EQ(v.at(4), 5);
    v.at(2) = 10;
    EXPECT_EQ(v.at(2), 10);
}

TEST_F(VectorTest, ConstAt) {
    const vector<int> v = {1, 2, 3, 4, 5};
    EXPECT_EQ(v.at(0), 1);
    EXPECT_EQ(v.at(4), 5);
}

TEST_F(VectorTest, SubscriptOperator) {
    vector<int> v = {1, 2, 3, 4, 5};
    EXPECT_EQ(v[0], 1);
    v[2] = 10;
    EXPECT_EQ(v[2], 10);
}

TEST_F(VectorTest, ConstSubscriptOperator) {
    const vector<int> v = {1, 2, 3};
    EXPECT_EQ(v[1], 2);
}

TEST_F(VectorTest, Reserve) {
    vector<int> v;
    v.reserve(100);
    EXPECT_GE(v.capacity(), 100);
    EXPECT_EQ(v.size(), 0);
}

TEST_F(VectorTest, ReserveSmallerThanCapacity) {
    vector<int> v(50);
    size_t cap = v.capacity();
    v.reserve(30);
    EXPECT_EQ(v.capacity(), cap);
}

TEST_F(VectorTest, ResizeSmaller) {
    vector<int> v = {1, 2, 3, 4, 5};
    v.resize(3);
    EXPECT_EQ(v.size(), 3);
    EXPECT_EQ(v[2], 3);
}

TEST_F(VectorTest, ResizeLarger) {
    vector<int> v = {1, 2, 3};
    v.resize(5, 42);
    EXPECT_EQ(v.size(), 5);
    EXPECT_EQ(v[3], 42);
    EXPECT_EQ(v[4], 42);
}

TEST_F(VectorTest, ResizeLargerDefault) {
    vector<int> v = {1, 2, 3};
    v.resize(5);
    EXPECT_EQ(v.size(), 5);
    EXPECT_EQ(v[3], 0);
    EXPECT_EQ(v[4], 0);
}

TEST_F(VectorTest, PushBack) {
    vector<int> v;
    v.push_back(1);
    v.push_back(2);
    v.push_back(3);
    EXPECT_EQ(v.size(), 3);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(v[1], 2);
    EXPECT_EQ(v[2], 3);
}

TEST_F(VectorTest, PushBackRvalue) {
    vector<string> v;
    string s = "hello";
    v.push_back(move(s));
    EXPECT_EQ(v[0], "hello");
}

TEST_F(VectorTest, PopBack) {
    vector<int> v = {1, 2, 3};
    v.pop_back();
    EXPECT_EQ(v.size(), 2);
    EXPECT_EQ(v.back(), 2);
}

TEST_F(VectorTest, PopBackValue) {
    vector<int> v = {1, 2, 3};
    int val = v.pop_back_v();
    EXPECT_EQ(val, 3);
    EXPECT_EQ(v.size(), 2);
}

TEST_F(VectorTest, EmplaceBack) {
    vector<string> v;
    v.emplace_back("hello");
    v.emplace_back("world");
    EXPECT_EQ(v.size(), 2);
    EXPECT_EQ(v[0], "hello");
    EXPECT_EQ(v[1], "world");
}

TEST_F(VectorTest, Emplace) {
    vector<int> v = {1, 2, 4, 5};
    v.emplace(v.begin() + 2, 3);
    EXPECT_EQ(v.size(), 5);
    EXPECT_EQ(v[2], 3);
}

TEST_F(VectorTest, EmplaceAtEnd) {
    vector<int> v = {1, 2, 3};
    v.emplace(v.end(), 4);
    EXPECT_EQ(v.size(), 4);
    EXPECT_EQ(v[3], 4);
}

TEST_F(VectorTest, InsertSingleElement) {
    vector<int> v = {1, 2, 4, 5};
    auto it = v.insert(v.begin() + 2, 3);
    EXPECT_EQ(v.size(), 5);
    EXPECT_EQ(v[2], 3);
    EXPECT_EQ(*it, 3);
}

TEST_F(VectorTest, InsertSingleElementAtBegin) {
    vector<int> v = {2, 3, 4};
    auto it = v.insert(v.begin(), 1);
    EXPECT_EQ(v.size(), 4);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(it, v.begin());
}

TEST_F(VectorTest, InsertSingleElementAtEnd) {
    vector<int> v = {1, 2, 3};
    auto it = v.insert(v.end(), 4);
    EXPECT_EQ(v.size(), 4);
    EXPECT_EQ(v[3], 4);
}

TEST_F(VectorTest, InsertRvalue) {
    vector<string> v = {"hello", "world"};
    string s = "beautiful";
    v.insert(v.begin() + 1, move(s));
    EXPECT_EQ(v.size(), 3);
    EXPECT_EQ(v[1], "beautiful");
}

TEST_F(VectorTest, InsertDefault) {
    vector<int> v = {1, 2, 3};
    auto it = v.insert(v.begin() + 1);
    EXPECT_EQ(v.size(), 4);
    EXPECT_EQ(v[1], 0);
}

TEST_F(VectorTest, InsertNValues) {
    vector<int> v = {1, 5};
    v.insert(v.begin() + 1, 3, 9);
    EXPECT_EQ(v.size(), 5);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(v[1], 9);
    EXPECT_EQ(v[2], 9);
    EXPECT_EQ(v[3], 9);
    EXPECT_EQ(v[4], 5);
}

TEST_F(VectorTest, InsertNZeroValues) {
    vector<int> v = {1, 2};
    v.insert(v.begin(), 0, 9);
    EXPECT_EQ(v.size(), 2);
}

TEST_F(VectorTest, InsertRange) {
    vector<int> v = {1, 5};
    vector<int> vals = {2, 3, 4};
    v.insert(v.begin() + 1, vals.begin(), vals.end());
    EXPECT_EQ(v.size(), 5);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(v[1], 2);
    EXPECT_EQ(v[2], 3);
    EXPECT_EQ(v[3], 4);
    EXPECT_EQ(v[4], 5);
}

TEST_F(VectorTest, InsertRangeWithList) {
    vector<int> v = {1, 5};
    list<int> lst = {2, 3, 4};
    v.insert(v.begin() + 1, lst.begin(), lst.end());
    EXPECT_EQ(v.size(), 5);
    EXPECT_EQ(v[1], 2);
}

TEST_F(VectorTest, InsertInitializerList) {
    vector<int> v = {1, 5};
    v.insert(v.begin() + 1, {2, 3, 4});
    EXPECT_EQ(v.size(), 5);
}

TEST_F(VectorTest, EraseSingleElement) {
    vector<int> v = {1, 2, 3, 4, 5};
    auto it = v.erase(v.begin() + 2);
    EXPECT_EQ(v.size(), 4);
    EXPECT_EQ(v[2], 4);
    EXPECT_EQ(*it, 4);
}

TEST_F(VectorTest, EraseSingleElementAtEnd) {
    vector<int> v = {1, 2, 3};
    auto it = v.erase(v.end() - 1);
    EXPECT_EQ(v.size(), 2);
    EXPECT_EQ(it, v.end());
}

TEST_F(VectorTest, EraseRange) {
    vector<int> v = {1, 2, 3, 4, 5};
    auto it = v.erase(v.begin() + 1, v.begin() + 4);
    EXPECT_EQ(v.size(), 2);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(v[1], 5);
    EXPECT_EQ(it, v.begin() + 1);
}

TEST_F(VectorTest, EraseAll) {
    vector<int> v = {1, 2, 3};
    auto it = v.erase(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
    EXPECT_EQ(it, v.end());
}

TEST_F(VectorTest, EraseAtBeginLargeVectorKeepsDataIntact) {
    constexpr size_t n = 100000;
    vector<int> v(n);
    for (size_t i = 0; i < n; ++i) {
        v[i] = static_cast<int>(i);
    }

    v.erase(v.begin());

    ASSERT_EQ(v.size(), n - 1);
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] != static_cast<int>(i + 1)) {
            ADD_FAILURE() << "mismatch at " << i;
            break;
        }
    }
}

TEST_F(VectorTest, EraseAllButLastLargeVectorKeepsDataIntact) {
    constexpr size_t n = 70000;
    vector<int> v(n);
    for (size_t i = 0; i < n; ++i) {
        v[i] = static_cast<int>(i * 3 + 1);
    }

    v.erase(v.begin(), v.end() - 1);

    ASSERT_EQ(v.size(), 1);
    EXPECT_EQ(v[0], static_cast<int>((n - 1) * 3 + 1));
}

TEST_F(VectorTest, InsertAtBeginLargeVectorKeepsDataIntact) {
    constexpr size_t n = 100000;
    vector<int> v;
    v.reserve(n + 1);
    for (size_t i = 0; i < n; ++i) {
        v.push_back(static_cast<int>(i));
    }

    v.insert(v.begin(), -1);

    ASSERT_EQ(v.size(), n + 1);
    EXPECT_EQ(v[0], -1);
    for (size_t i = 1; i < v.size(); ++i) {
        if (v[i] != static_cast<int>(i - 1)) {
            ADD_FAILURE() << "mismatch at " << i;
            break;
        }
    }
}

TEST_F(VectorTest, AppendSelfReferenceDuringGrowth) {
    constexpr size_t n = 1000;
    vector<int> v;
    v.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        v.push_back(static_cast<int>(i));
    }

    const int first = v.front();
    const int last = v[n - 1];
    v.push_back(v.front());
    v.push_back(v[n - 1]);

    ASSERT_EQ(v.size(), n + 2);
    EXPECT_EQ(v[n], first);
    EXPECT_EQ(v[n + 1], last);
    for (size_t i = 0; i < n; ++i) {
        ASSERT_EQ(v[i], static_cast<int>(i)) << "mismatch at " << i;
    }
}

TEST_F(VectorTest, ShrinkToFit) {
    vector<int> v;
    v.reserve(100);
    v.push_back(1);
    v.push_back(2);
    v.push_back(3);
    size_t old_cap = v.capacity();
    v.shrink_to_fit();
    EXPECT_EQ(v.capacity(), v.size());
}

TEST_F(VectorTest, ShrinkToFitEmpty) {
    vector<int> v;
    v.shrink_to_fit();
    EXPECT_TRUE(v.empty());
}

TEST_F(VectorTest, Clear) {
    vector<int> v = {1, 2, 3, 4, 5};
    size_t cap = v.capacity();
    v.clear();
    EXPECT_TRUE(v.empty());
    EXPECT_EQ(v.size(), 0);
    EXPECT_EQ(v.capacity(), cap);
}

TEST_F(VectorTest, Swap) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {4, 5, 6, 7};
    v1.swap(v2);
    EXPECT_EQ(v1.size(), 4);
    EXPECT_EQ(v2.size(), 3);
    EXPECT_EQ(v1[0], 4);
    EXPECT_EQ(v2[0], 1);
}

TEST_F(VectorTest, SwapSelf) {
    vector<int> v = {1, 2, 3};
    v.swap(v);
    EXPECT_EQ(v.size(), 3);
    EXPECT_EQ(v[0], 1);
}

TEST_F(VectorTest, AssignNValues) {
    vector<int> v = {1, 2, 3, 4, 5};
    v.assign(3, 42);
    EXPECT_EQ(v.size(), 3);
    EXPECT_EQ(v[0], 42);
    EXPECT_EQ(v[1], 42);
    EXPECT_EQ(v[2], 42);
}

TEST_F(VectorTest, AssignNValuesLarger) {
    vector<int> v = {1, 2, 3};
    v.assign(10, 42);
    EXPECT_EQ(v.size(), 10);
}

TEST_F(VectorTest, AssignRange) {
    vector<int> v = {1, 2, 3};
    vector<int> vals = {10, 20, 30, 40};
    v.assign(vals.begin(), vals.end());
    EXPECT_EQ(v.size(), 4);
    EXPECT_EQ(v[0], 10);
    EXPECT_EQ(v[3], 40);
}

TEST_F(VectorTest, AssignInitializerList) {
    vector<int> v = {1, 2, 3};
    v.assign({10, 20, 30, 40, 50});
    EXPECT_EQ(v.size(), 5);
    EXPECT_EQ(v[0], 10);
    EXPECT_EQ(v[4], 50);
}

TEST_F(VectorTest, EqualTo) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {1, 2, 3};
    vector<int> v3 = {1, 2, 4};
    EXPECT_TRUE(v1.equal_to(v2));
    EXPECT_FALSE(v1.equal_to(v3));
}

TEST_F(VectorTest, LessThan) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {1, 2, 4};
    EXPECT_TRUE(v1.less_than(v2));
    EXPECT_FALSE(v2.less_than(v1));
}

TEST_F(VectorTest, EqualityOperator) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {1, 2, 3};
    vector<int> v3 = {1, 2, 4};
    EXPECT_TRUE(v1 == v2);
    EXPECT_FALSE(v1 == v3);
}

TEST_F(VectorTest, InequalityOperator) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {4, 5, 6};
    EXPECT_TRUE(v1 != v2);
}

TEST_F(VectorTest, LessThanOperator) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {1, 2, 4};
    EXPECT_TRUE(v1 < v2);
}

TEST_F(VectorTest, GreaterThanOperator) {
    vector<int> v1 = {1, 2, 4};
    vector<int> v2 = {1, 2, 3};
    EXPECT_TRUE(v1 > v2);
}

TEST_F(VectorTest, LargeNumberOfElements) {
    vector<int> v;
    const size_t count = 10000;
    for (size_t i = 0; i < count; ++i) {
        v.push_back(static_cast<int>(i));
    }
    EXPECT_EQ(v.size(), count);
    EXPECT_EQ(v.front(), 0);
    EXPECT_EQ(v.back(), static_cast<int>(count - 1));
    for (size_t i = 0; i < count; ++i) {
        EXPECT_EQ(v[i], static_cast<int>(i));
    }
}

TEST_F(VectorTest, StringType) {
    vector<string> v;
    v.push_back("hello");
    v.emplace_back("world");
    v.push_back("foo");
    EXPECT_EQ(v.size(), 3);
    EXPECT_EQ(v[0], "hello");
    EXPECT_EQ(v[1], "world");
    EXPECT_EQ(v[2], "foo");
}

TEST_F(VectorTest, StringCopy) {
    vector<string> v1 = {"abc", "def"};
    vector<string> v2 = v1;
    EXPECT_EQ(v2.size(), 2);
    EXPECT_EQ(v2[0], "abc");
    EXPECT_EQ(v2[1], "def");
}

TEST_F(VectorTest, RangeBasedForLoop) {
    vector<int> v = {1, 2, 3, 4, 5};
    int sum = 0;
    for (auto val: v) {
        sum += val;
    }
    EXPECT_EQ(sum, 15);
}

TEST_F(VectorTest, StdSortCompatibility) {
    vector<int> v = {5, 3, 1, 4, 2};
    sort(v.begin(), v.end());
    for (size_t i = 0; i < v.size(); ++i) {
        EXPECT_EQ(v[i], static_cast<int>(i + 1));
    }
}

TEST_F(VectorTest, StdFindCompatibility) {
    vector<int> v = {1, 2, 3, 4, 5};
    auto it = find(v.begin(), v.end(), 3);
    EXPECT_NE(it, v.end());
    EXPECT_EQ(*it, 3);
}

TEST_F(VectorTest, IteratorIncrement) {
    vector<int> v = {1, 2, 3};
    auto it = v.begin();
    ++it;
    EXPECT_EQ(*it, 2);
}

TEST_F(VectorTest, IteratorDecrement) {
    vector<int> v = {1, 2, 3};
    auto it = v.end();
    --it;
    EXPECT_EQ(*it, 3);
}

TEST_F(VectorTest, IteratorAdvance) {
    vector<int> v;
    for (int i = 0; i < 1000; ++i) {
        v.push_back(i);
    }
    auto it = v.begin();
    it += 500;
    EXPECT_EQ(*it, 500);
    it -= 300;
    EXPECT_EQ(*it, 200);
}

TEST_F(VectorTest, IteratorDistance) {
    vector<int> v;
    for (int i = 0; i < 100; ++i) {
        v.push_back(i);
    }
    EXPECT_EQ(v.end() - v.begin(), 100);
}

TEST_F(VectorTest, IteratorSubscript) {
    vector<int> v;
    for (int i = 0; i < 100; ++i) {
        v.push_back(i);
    }
    auto it = v.begin();
    EXPECT_EQ(it[50], 50);
}

TEST_F(VectorTest, IteratorBase) {
    vector<int> v = {1, 2, 3};
    auto it = v.begin();
    EXPECT_EQ(*(it.base()), 1);
}

TEST_F(VectorTest, IteratorContainer) {
    vector<int> v;
    auto it = v.begin();
    EXPECT_EQ(it.container(), &v);
}

TEST_F(VectorTest, Npos) { EXPECT_EQ(vector<int>::npos, static_cast<size_t>(-1)); }

#ifdef NEFORCE_STATE_DEBUG
TEST_F(VectorTest, PopBackOnEmpty) {
    vector<int> v;
    EXPECT_DEBUG_DEATH(v.pop_back(), "");
}

TEST_F(VectorTest, FrontOnEmpty) {
    vector<int> v;
    EXPECT_DEBUG_DEATH(ignore = v.front(), "");
}

TEST_F(VectorTest, BackOnEmpty) {
    vector<int> v;
    EXPECT_DEBUG_DEATH(ignore = v.back(), "");
}

TEST_F(VectorTest, AtOutOfRange) {
    vector<int> v = {1, 2, 3};
    EXPECT_DEBUG_DEATH(ignore = v.at(3), "");
}

TEST_F(VectorTest, SubscriptOutOfRange) {
    vector<int> v = {1, 2, 3};
    EXPECT_DEBUG_DEATH(ignore = v[3], "");
}
#endif

TEST_F(VectorTest, ByteVector) {
    byte_vector bv;
    bv.push_back(byte_t{0x01});
    bv.push_back(byte_t{0xFF});
    EXPECT_EQ(bv.size(), 2);
}


TEST_F(VectorTest, CopyAssignmentKeepsNestedBuffersIndependent) {
    vector<nested_vector_value> first;
    nested_vector_value value;
    value.items.push_back(string{"a"});
    first.push_back(value);

    vector<nested_vector_value> second{first};
    second[0].items.push_back(string{"b"});

    vector<nested_vector_value> target;
    target = first;
    target = second;
    first.clear();
    second.clear();

    ASSERT_EQ(target.size(), 1U);
    ASSERT_EQ(target[0].items.size(), 2U);
    EXPECT_EQ(target[0].items[0], string{"a"});
    EXPECT_EQ(target[0].items[1], string{"b"});
}


TEST_F(VectorTest, AcceptsIncompleteElementType) {
    incomplete_graph_node parent;
    parent.value = 1;
    incomplete_graph_node child;
    child.value = 2;
    incomplete_graph_node other;
    other.value = 3;

    parent.kids.children.push_back(child);
    parent.kids.children.push_back(other);
    parent.kids.children.insert(parent.kids.children.begin(), child);
    parent.kids.children.erase(parent.kids.children.begin() + 1);

    ASSERT_EQ(parent.kids.children.size(), 2U);
    EXPECT_EQ(parent.kids.children[0].value, 2);
    EXPECT_EQ(parent.kids.children[1].value, 3);

    parent.kids.children_std_alloc.push_back(child);
    parent.kids.children_std_alloc.assign(2, other);
    ASSERT_EQ(parent.kids.children_std_alloc.size(), 2U);
    EXPECT_EQ(parent.kids.children_std_alloc[1].value, 3);
}

TEST_F(VectorTest, StdAllocatorAssignmentAndSwap) {
    vector<int, std::allocator<int>> source;
    source.push_back(1);
    source.push_back(2);

    vector<int, std::allocator<int>> moved;
    moved = static_cast<vector<int, std::allocator<int>>&&>(source);
    ASSERT_EQ(moved.size(), 2U);
    EXPECT_EQ(moved[0], 1);
    EXPECT_EQ(moved[1], 2);

    vector<int, std::allocator<int>> copied;
    copied = moved;
    ASSERT_EQ(copied.size(), 2U);
    EXPECT_EQ(copied[1], 2);

    vector<int, std::allocator<int>> swapped;
    swapped.push_back(9);
    swapped.swap(copied);
    ASSERT_EQ(swapped.size(), 2U);
    ASSERT_EQ(copied.size(), 1U);
    EXPECT_EQ(copied[0], 9);
}

TEST_F(VectorTest, InitializerListAssignWithinCapacity) {
    vector<int> v = {1, 2, 3, 4, 5};
    v.resize(2);
    v = {10, 20, 30, 40};
    ASSERT_EQ(v.size(), 4u);
    EXPECT_LE(v.capacity(), 5u);
    EXPECT_EQ(v[0], 10);
    EXPECT_EQ(v[3], 40);
}

TEST_F(VectorTest, InsertBranchesWithSpareCapacity) {
    vector<int> v;
    v.reserve(10);
    for (int i = 1; i <= 5; ++i) {
        v.push_back(i);
    }
    v.insert(v.begin() + 1, 2, 9);
    ASSERT_EQ(v.size(), 7u);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(v[1], 9);
    EXPECT_EQ(v[2], 9);
    EXPECT_EQ(v[3], 2);
    EXPECT_EQ(v[6], 5);

    const int copy_value = 4;
    v.insert(v.end(), copy_value);
    v.insert(v.end(), 8);
    ASSERT_EQ(v.size(), 9u);
    EXPECT_EQ(v[7], 4);
    EXPECT_EQ(v[8], 8);

    vector<string> words;
    words.reserve(4);
    words.push_back("a");
    words.push_back("c");
    words.insert(words.begin() + 1, string("b"));
    ASSERT_EQ(words.size(), 3u);
    EXPECT_EQ(words[0], string("a"));
    EXPECT_EQ(words[1], string("b"));
    EXPECT_EQ(words[2], string("c"));
}

TEST_F(VectorTest, ShrinkToFitClearedVectorReleasesStorage) {
    vector<int> v = {1, 2, 3};
    ASSERT_GT(v.capacity(), 0u);
    v.clear();
    v.shrink_to_fit();
    EXPECT_TRUE(v.empty());
    EXPECT_EQ(v.capacity(), 0u);
    EXPECT_EQ(v.data(), nullptr);
}

TEST_F(VectorTest, AssignWithSpareCapacityFillsWithoutAllocation) {
    vector<int> v;
    v.reserve(5);
    const size_t cap = v.capacity();
    v.assign(3, 7);
    ASSERT_EQ(v.size(), 3u);
    EXPECT_EQ(v.capacity(), cap);
    EXPECT_EQ(v[0], 7);
    EXPECT_EQ(v[2], 7);
}

TEST_F(VectorTest, ThrowingCopyPathsRollBack) {
    vector<vector_throwing_value> source;
    source.emplace_back(1);
    source.emplace_back(2);
    vector_throwing_value::copies_before_throw = 1;
    EXPECT_THROW((vector<vector_throwing_value>(source.begin(), source.end())), value_exception);
    vector<vector_throwing_value> target;
    target.emplace_back(9);
    vector_throwing_value::copies_before_throw = 1;
    EXPECT_THROW(target = source, value_exception);
    ASSERT_EQ(target.size(), 1u);
    EXPECT_EQ(target[0].value, 9);
    vector_throwing_value fill_value(5);
    vector_throwing_value::copies_before_throw = 1;
    vector<vector_throwing_value> empty;
    EXPECT_THROW(empty.assign(3, fill_value), value_exception);
    EXPECT_TRUE(empty.empty());
    vector_throwing_value::copies_before_throw = -1;
}

TEST_F(VectorTest, ThrowingMovePathsRollBack) {
    vector<vector_throwing_value> v;
    v.emplace_back(1);
    v.emplace_back(2);
    vector_throwing_value::moves_before_throw = 1;
    EXPECT_THROW(v.reserve(10), value_exception);
    ASSERT_EQ(v.size(), 2u);
    EXPECT_EQ(v[0].value, 1);
    vector_throwing_value::moves_before_throw = 1;
    EXPECT_THROW(v.emplace(v.begin(), 99), value_exception);
    ASSERT_EQ(v.size(), 2u);
    EXPECT_EQ(v[1].value, 2);
    vector_throwing_value::moves_before_throw = -1;
    v.reserve(4);
    vector_throwing_value::moves_before_throw = 1;
    EXPECT_THROW(v.shrink_to_fit(), value_exception);
    ASSERT_EQ(v.size(), 2u);
    vector_throwing_value::moves_before_throw = -1;
}

TEST_F(VectorTest, ThrowingDefaultConstructionRollsBack) {
    vector_throwing_value::defaults_before_throw = 1;
    EXPECT_THROW((vector<vector_throwing_value>(3)), value_exception);
    vector_throwing_value::defaults_before_throw = 1;
    EXPECT_THROW((vector<vector_throwing_value>(3, allocator<vector_throwing_value>())), value_exception);
    vector_throwing_value::defaults_before_throw = -1;
}
