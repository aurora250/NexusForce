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

    struct counting_iterator {
        using iterator_category = forward_iterator_tag;
        using value_type = int;
        using difference_type = ptrdiff_t;
        using pointer = int*;
        using reference = int&;

        int* position_;
        int* dereferences_;

        counting_iterator(int* position, int* dereferences) :
        position_(position),
        dereferences_(dereferences) {}

        reference operator*() const {
            ++*dereferences_;
            return *position_;
        }

        counting_iterator& operator++() {
            ++position_;
            return *this;
        }

        counting_iterator operator++(int) {
            counting_iterator copy(*this);
            ++position_;
            return copy;
        }

        bool operator==(const counting_iterator& other) const { return position_ == other.position_; }

        bool operator!=(const counting_iterator& other) const { return position_ != other.position_; }
    };

    struct throwing_iterator {
        using iterator_category = forward_iterator_tag;
        using value_type = int;
        using difference_type = ptrdiff_t;
        using pointer = int*;
        using reference = int&;

        int* position_;
        bool throw_on_increment_;

        throwing_iterator(int* position, bool throw_on_increment) :
        position_(position),
        throw_on_increment_(throw_on_increment) {}

        reference operator*() const { return *position_; }

        throwing_iterator& operator++() {
            if (throw_on_increment_) {
                throw value_exception("iterator increment failed");
            }
            ++position_;
            return *this;
        }

        throwing_iterator operator++(int) {
            throwing_iterator copy(*this);
            ++(*this);
            return copy;
        }

        bool operator==(const throwing_iterator& other) const { return position_ == other.position_; }

        bool operator!=(const throwing_iterator& other) const { return position_ != other.position_; }
    };

#if !defined(NEFORCE_COMPILER_MSVC) || defined(NEFORCE_COMPILER_CLANG_CL)
    struct oversized_element {
        char data_[static_cast<unsigned long long>(1) << 32];
    };

    struct oversized_iterator {
        using iterator_category = random_access_iterator_tag;
        using value_type = oversized_element;
        using difference_type = ptrdiff_t;
        using pointer = oversized_element*;
        using reference = oversized_element&;

        difference_type position_;

        explicit oversized_iterator(difference_type position) :
        position_(position) {}

        reference operator*() const { throw value_exception("unexpected dereference"); }

        oversized_iterator& operator++() {
            ++position_;
            return *this;
        }

        oversized_iterator operator++(int) {
            oversized_iterator copy(*this);
            ++position_;
            return copy;
        }

        difference_type operator-(const oversized_iterator& other) const { return position_ - other.position_; }

        bool operator==(const oversized_iterator& other) const { return position_ == other.position_; }

        bool operator!=(const oversized_iterator& other) const { return position_ != other.position_; }
    };
#endif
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

TEST(CoreTemporaryBufferTest, EmptyRangeDoesNotDereferenceBeginIterator) {
    int value = 7;
    int dereferences = 0;
    counting_iterator first(&value, &dereferences);
    temporary_buffer<counting_iterator> buffer(first, first);
    EXPECT_TRUE(buffer.empty());
    EXPECT_EQ(buffer.size(), 0u);
    EXPECT_EQ(buffer.requested_size(), 0u);
    EXPECT_EQ(dereferences, 0);
}

TEST(CoreTemporaryBufferTest, NonEmptyRangeDereferencesFirstElementOnce) {
    int values[] = {1, 2, 3};
    int dereferences = 0;
    counting_iterator first(values, &dereferences);
    counting_iterator last(values + 3, &dereferences);
    temporary_buffer<counting_iterator> buffer(first, last);
    ASSERT_EQ(buffer.size(), 3u);
    EXPECT_EQ(buffer.requested_size(), 3u);
    EXPECT_EQ(dereferences, 1);
}

TEST(CoreTemporaryBufferTest, MoveAssignmentIntoEmptyBufferTransfersOwnership) {
    int values[] = {7, 8, 9};
    temporary_buffer<int*> source(values, values + 2);
    auto* address = source.begin();
    temporary_buffer<int*> target;
    target = move(source);
    EXPECT_EQ(target.begin(), address);
    EXPECT_EQ(target.size(), 2u);
    EXPECT_EQ(target.requested_size(), 2u);
    EXPECT_TRUE(source.empty());
    EXPECT_EQ(source.begin(), nullptr);
    EXPECT_EQ(source.requested_size(), 0u);
}

TEST(CoreTemporaryBufferTest, IteratorFailureDuringDistancePropagatesWithoutAllocation) {
    int values[] = {1, 2};
    throwing_iterator first(values, true);
    throwing_iterator last(values + 2, true);
    EXPECT_THROW({ temporary_buffer<throwing_iterator> failing(first, last); }, value_exception);
}

TEST(CoreTemporaryBufferTest, RequestAboveClampedMaximumAllocatesNothing) {
#if defined(NEFORCE_COMPILER_MSVC) && !defined(NEFORCE_COMPILER_CLANG_CL)
    GTEST_SKIP() << "MSVC rejects object types larger than 2 GiB";
#else
    oversized_iterator first(0);
    oversized_iterator last(3);
    temporary_buffer<oversized_iterator> buffer(first, last);
    EXPECT_TRUE(buffer.empty());
    EXPECT_EQ(buffer.size(), 0u);
    EXPECT_EQ(buffer.requested_size(), 3u);
    EXPECT_EQ(buffer.begin(), nullptr);
#endif
}

TEST(CoreTemporaryBufferTest, EmptyNonTrivialRangeDoesNotInitializeElements) {
    int alive = 0;
    buffer_item values[] = {{alive, 1}};
    temporary_buffer<buffer_item*> buffer(values, values);
    EXPECT_TRUE(buffer.empty());
    EXPECT_EQ(buffer.size(), 0u);
    EXPECT_EQ(buffer.requested_size(), 0u);
    EXPECT_EQ(buffer.begin(), nullptr);
    EXPECT_EQ(alive, 1);
}
