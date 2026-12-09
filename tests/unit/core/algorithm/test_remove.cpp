#include <NeForce/core/algorithm/remove.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct move_only {
        int value;
        explicit move_only(int v = 0) :
        value(v) {}
        move_only(const move_only&) = delete;
        move_only& operator=(const move_only&) = delete;
        move_only(move_only&& other) noexcept :
        value(other.value) {
            other.value = -1;
        }
        move_only& operator=(move_only&& other) noexcept {
            value = other.value;
            other.value = -1;
            return *this;
        }
        bool operator==(const move_only& other) const { return value == other.value; }
        bool operator!=(const move_only& other) const { return value != other.value; }
    };

    struct counting_predicate {
        int* count;
        explicit counting_predicate(int* c) :
        count(c) {}
        bool operator()(int x) const {
            ++(*count);
            return x % 2 == 0;
        }
    };
} // namespace


TEST(RemoveCopyTest, Basic) {
    vector<int> src = {1, 2, 3, 2, 4};
    vector<int> dst(5, 0);
    auto end = remove_copy(src.begin(), src.end(), dst.begin(), 2);
    vector<int> expected = {1, 3, 4};
    vector<int> result(dst.begin(), end);
    EXPECT_EQ(result, expected);
    EXPECT_EQ(src, (vector<int>{1, 2, 3, 2, 4}));
}

TEST(RemoveCopyTest, EmptySource) {
    vector<int> src;
    vector<int> dst;
    auto end = remove_copy(src.begin(), src.end(), dst.begin(), 0);
    EXPECT_EQ(end, dst.begin());
}

TEST(RemoveCopyTest, NoMatch) {
    vector<int> src = {1, 3, 5};
    vector<int> dst(3, 0);
    auto end = remove_copy(src.begin(), src.end(), dst.begin(), 2);
    vector<int> result(dst.begin(), end);
    EXPECT_EQ(result, src);
}

TEST(RemoveCopyTest, AllMatch) {
    vector<int> src = {2, 2, 2};
    vector<int> dst(3, 0);
    auto end = remove_copy(src.begin(), src.end(), dst.begin(), 2);
    EXPECT_EQ(end, dst.begin());
}

TEST(RemoveCopyIfTest, Basic) {
    vector<int> src = {1, 2, 3, 4, 5};
    vector<int> dst(5, 0);
    auto end = remove_copy_if(src.begin(), src.end(), dst.begin(), [](int x) { return x % 2 == 0; });
    vector<int> result(dst.begin(), end);
    EXPECT_EQ(result, (vector<int>{1, 3, 5}));
}

TEST(RemoveCopyIfTest, EmptySource) {
    vector<int> src;
    vector<int> dst;
    auto end = remove_copy_if(src.begin(), src.end(), dst.begin(), [](int) { return true; });
    EXPECT_EQ(end, dst.begin());
}

TEST(RemoveCopyIfTest, PredicateAlwaysTrue) {
    vector<int> src = {1, 2, 3};
    vector<int> dst(3, 0);
    auto end = remove_copy_if(src.begin(), src.end(), dst.begin(), [](int) { return true; });
    EXPECT_EQ(end, dst.begin());
}

TEST(RemoveCopyIfTest, PredicateAlwaysFalse) {
    vector<int> src = {1, 2, 3};
    vector<int> dst(3, 0);
    auto end = remove_copy_if(src.begin(), src.end(), dst.begin(), [](int) { return false; });
    vector<int> result(dst.begin(), end);
    EXPECT_EQ(result, src);
}

TEST(RemoveTest, Basic) {
    vector<int> data = {1, 2, 3, 2, 4};
    auto new_end = remove(data.begin(), data.end(), 2);
    vector<int> remaining(data.begin(), new_end);
    EXPECT_EQ(remaining, (vector<int>{1, 3, 4}));
    EXPECT_EQ(data.size(), 5);
}

TEST(RemoveTest, EmptyRange) {
    vector<int> data;
    auto new_end = remove(data.begin(), data.end(), 0);
    EXPECT_EQ(new_end, data.begin());
}

TEST(RemoveTest, NoMatch) {
    vector<int> data = {1, 3, 5};
    auto new_end = remove(data.begin(), data.end(), 2);
    EXPECT_EQ(new_end, data.end());
    EXPECT_EQ(data, (vector<int>{1, 3, 5}));
}

TEST(RemoveTest, AllMatch) {
    vector<int> data = {2, 2, 2};
    auto new_end = remove(data.begin(), data.end(), 2);
    EXPECT_EQ(new_end, data.begin());
}

TEST(RemoveTest, MoveOnly) {
    vector<move_only> data;
    data.emplace_back(1);
    data.emplace_back(2);
    data.emplace_back(3);
    data.emplace_back(2);
    auto new_end = remove(data.begin(), data.end(), move_only(2));
    vector<int> remaining_values;
    for (auto it = data.begin(); it != new_end; ++it) {
        remaining_values.push_back(it->value);
    }
    EXPECT_EQ(remaining_values, (vector<int>{1, 3}));
    EXPECT_EQ(data.size(), 4);
}

TEST(RemoveTest, OrderPreserved) {
    vector<int> data = {1, 2, 3, 2, 4, 2, 5};
    auto new_end = remove(data.begin(), data.end(), 2);
    vector<int> result(data.begin(), new_end);
    EXPECT_EQ(result, (vector<int>{1, 3, 4, 5}));
}

TEST(RemoveIfTest, Basic) {
    vector<int> data = {1, 2, 3, 4, 5};
    auto new_end = remove_if(data.begin(), data.end(), [](int x) { return x % 2 == 0; });
    vector<int> remaining(data.begin(), new_end);
    EXPECT_EQ(remaining, (vector<int>{1, 3, 5}));
}

TEST(RemoveIfTest, PredicateCalledOncePerElement) {
    vector<int> data = {1, 2, 3, 4};
    int count = 0;
    remove_if(data.begin(), data.end(), counting_predicate(&count));
    EXPECT_EQ(count, 4);
}

TEST(RemoveIfTest, MoveOnlyWithPredicate) {
    vector<move_only> data;
    data.emplace_back(1);
    data.emplace_back(2);
    data.emplace_back(3);
    auto new_end = remove_if(data.begin(), data.end(), [](const move_only& m) { return m.value % 2 == 0; });
    vector<int> values;
    for (auto it = data.begin(); it != new_end; ++it) {
        values.push_back(it->value);
    }
    EXPECT_EQ(values, (vector<int>{1, 3}));
}

TEST(EraseTest, Basic) {
    vector<int> cont = {1, 2, 3, 2, 4};
    size_t removed = erase(cont, 2);
    EXPECT_EQ(removed, 2);
    EXPECT_EQ(cont, (vector<int>{1, 3, 4}));
}

TEST(EraseTest, EmptyContainer) {
    vector<int> cont;
    size_t removed = erase(cont, 0);
    EXPECT_EQ(removed, 0);
    EXPECT_TRUE(cont.empty());
}

TEST(EraseTest, NoMatch) {
    vector<int> cont = {1, 3, 5};
    size_t removed = erase(cont, 2);
    EXPECT_EQ(removed, 0);
    EXPECT_EQ(cont, (vector<int>{1, 3, 5}));
}

TEST(EraseTest, AllMatch) {
    vector<int> cont = {2, 2, 2};
    size_t removed = erase(cont, 2);
    EXPECT_EQ(removed, 3);
    EXPECT_TRUE(cont.empty());
}

TEST(EraseTest, StringElements) {
    vector<string> cont = {"hello", "world", "hello", "test"};
    size_t removed = erase(cont, string("hello"));
    EXPECT_EQ(removed, 2);
    EXPECT_EQ(cont, (vector<string>{"world", "test"}));
}

TEST(EraseTest, ContainerSizeAfterErase) {
    list<int> cont = {1, 2, 3, 2};
    size_t removed = erase(cont, 2);
    EXPECT_EQ(removed, 2);
    EXPECT_EQ(cont.size(), 2);
    vector<int> result(cont.begin(), cont.end());
    EXPECT_EQ(result, (vector<int>{1, 3}));
}

TEST(EraseIfTest, Basic) {
    vector<int> cont = {1, 2, 3, 4, 5};
    size_t removed = erase_if(cont, [](int x) { return x % 2 == 0; });
    EXPECT_EQ(removed, 2);
    EXPECT_EQ(cont, (vector<int>{1, 3, 5}));
}

TEST(EraseIfTest, PredicateWithState) {
    vector<int> cont = {1, 2, 3, 4};
    int count = 0;
    erase_if(cont, counting_predicate(&count));
    EXPECT_EQ(count, 4);
    EXPECT_EQ(cont, (vector<int>{1, 3}));
}

TEST(EraseIfTest, AllErased) {
    vector<int> cont = {2, 4, 6};
    size_t removed = erase_if(cont, [](int x) { return true; });
    EXPECT_EQ(removed, 3);
    EXPECT_TRUE(cont.empty());
}

TEST(EraseIfTest, NoneErased) {
    vector<int> cont = {1, 3, 5};
    size_t removed = erase_if(cont, [](int x) { return false; });
    EXPECT_EQ(removed, 0);
    EXPECT_EQ(cont, (vector<int>{1, 3, 5}));
}

TEST(EraseIfTest, EmptyContainer) {
    vector<int> cont;
    size_t removed = erase_if(cont, [](int) { return true; });
    EXPECT_EQ(removed, 0);
}
