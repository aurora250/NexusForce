#include <NeForce/core/memory/temporary_buffer.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct buffer_item {
        int& alive_;
        int value_;

        buffer_item(int& alive, int value) :
        alive_(alive),
        value_(value) {
            ++alive_;
        }
        buffer_item(const buffer_item& other) :
        alive_(other.alive_),
        value_(other.value_) {
            ++alive_;
        }
        ~buffer_item() { --alive_; }
    };
} // namespace


TEST(CoreTemporaryBufferTest, EmptyAndMovedFromBuffersReportNoStorage) {
    int array[] = {1, 2, 3};
    temporary_buffer<int*> empty(array, array);
    EXPECT_TRUE(empty.empty());
    EXPECT_EQ(empty.requested_size(), 0u);
    EXPECT_EQ(empty.begin(), empty.end());
    temporary_buffer<int*> source(array, array + 3);
    ASSERT_EQ(source.size(), 3u);
    EXPECT_EQ(source.requested_size(), 3u);
    auto* address = source.begin();
    address[2] = 99;
    auto target = move(source);
    EXPECT_TRUE(source.empty());
    EXPECT_EQ(source.begin(), nullptr);
    EXPECT_EQ(source.requested_size(), 0u);
    EXPECT_EQ(target.begin(), address);
    EXPECT_EQ(target.cend() - target.cbegin(), 3);
    EXPECT_EQ(target.begin()[2], 99);
}

TEST(CoreTemporaryBufferTest, CopiesFirstValueAndDestroysEveryConstructedItem) {
    int alive = 0;
    buffer_item values[] = {{alive, 1}, {alive, 2}, {alive, 3}};
    ASSERT_EQ(alive, 3);
    {
        temporary_buffer<buffer_item*> buffer(values, values + 3);
        ASSERT_EQ(buffer.size(), 3u);
        EXPECT_EQ(alive, 6);
        for (auto* it = buffer.cbegin(); it != buffer.cend(); ++it) {
            EXPECT_EQ(it->value_, 1);
        }
    }
    EXPECT_EQ(alive, 3);
}

TEST(CoreTemporaryBufferTest, MoveAssignmentDestroysTheReplacedBuffer) {
    int alive = 0;
    buffer_item values[] = {{alive, 1}, {alive, 2}, {alive, 3}};
    {
        temporary_buffer<buffer_item*> target(values, values + 2);
        temporary_buffer<buffer_item*> source(values + 2, values + 3);
        ASSERT_EQ(alive, 6);
        const auto* address = source.cbegin();
        target = move(source);
        EXPECT_EQ(alive, 4);
        EXPECT_TRUE(source.empty());
        EXPECT_EQ(target.cbegin(), address);
        ASSERT_EQ(target.size(), 1u);
        EXPECT_EQ(target.cbegin()->value_, 3);
    }
    EXPECT_EQ(alive, 3);
}

TEST(CoreTemporaryBufferTest, DefaultSelfMoveAndExceptionCleanup) {
    temporary_buffer<int*> empty;
    EXPECT_TRUE(empty.empty());
    EXPECT_EQ(empty.size(), 0u);
    EXPECT_EQ(empty.requested_size(), 0u);

    int values[] = {4, 5, 6};
    temporary_buffer<int*> buffer(values, values + 3);
    auto* address = buffer.begin();
    temporary_buffer<int*>& alias = buffer;
    buffer = move(alias);
    EXPECT_EQ(buffer.begin(), address);
    EXPECT_EQ(buffer.size(), 3u);
    EXPECT_FALSE(buffer.empty());
    EXPECT_EQ(buffer.end() - buffer.begin(), 3);

    struct throwing_item {
        bool throw_on_copy;
        explicit throwing_item(bool should_throw) :
        throw_on_copy(should_throw) {}
        throwing_item(const throwing_item& other) :
        throw_on_copy(other.throw_on_copy) {
            if (throw_on_copy) {
                throw value_exception("copy failure");
            }
        }
        ~throwing_item() = default;
    };
    throwing_item items[2] = {throwing_item(true), throwing_item(false)};
    EXPECT_THROW({ temporary_buffer<throwing_item*> failing(items, items + 2); }, value_exception);
}
