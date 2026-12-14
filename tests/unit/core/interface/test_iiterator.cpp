#include <NeForce/core/interface/iiterator.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct cursor : iiterator<cursor> {
        int* current_;
        constexpr explicit cursor(int* ptr) noexcept :
        current_(ptr) {}
        constexpr int& dereference() const noexcept { return *current_; }
        constexpr void increment() noexcept { ++current_; }
        constexpr void decrement() noexcept { --current_; }
        constexpr void advance(ptrdiff_t count) noexcept { current_ += count; }
        constexpr ptrdiff_t distance_to(cursor other) const noexcept { return current_ - other.current_; }
        constexpr bool equal_to(cursor other) const noexcept { return current_ == other.current_; }
        constexpr bool less_than(cursor other) const noexcept { return current_ < other.current_; }
    };
} // namespace

TEST(IIteratorTest, PostOperationsReturnOldPositionAndDereferenceAliasesSource) {
    int data[]{1, 2, 3};
    cursor position(data);
    EXPECT_EQ(position.operator->(), data);
    *position++ = 10;
    EXPECT_EQ(data[0], 10);
    EXPECT_EQ(*position--, 2);
    EXPECT_EQ(*position, 10);
    EXPECT_EQ(&++position, &position);
    EXPECT_EQ(&--position, &position);
}

TEST(IIteratorTest, SignedDistanceAndAdvanceRespectBothDirections) {
    int data[]{1, 2, 3};
    cursor first(data);
    cursor end(data + 3);
    EXPECT_EQ(end - first, 3);
    EXPECT_EQ(first - end, -3);
    EXPECT_EQ(end - end, 0);
    EXPECT_EQ(3 + first, end);
    EXPECT_EQ(end + (-3), first);
    EXPECT_EQ(end - 3, first);
    EXPECT_EQ(&(first += 3), &first);
    EXPECT_EQ(first, end);
    EXPECT_EQ(&(first -= 3), &first);
    EXPECT_EQ(*first, 1);
}
