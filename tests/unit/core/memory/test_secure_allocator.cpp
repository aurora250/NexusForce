#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/memory/construct.hpp>
#include <NeForce/core/memory/secure_allocator.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreSecureAllocatorTest, AllocatesOneOrManyAndSupportsVectorCopies) {
    using allocator = secure_allocator<unsigned>;
    auto* one = allocator::allocate();
    ASSERT_NE(one, nullptr);
    construct(one, 0xDEADBEEFu);
    allocator::deallocate(one, 1);

    vector<unsigned, allocator> values = {0, 0xDEADBEEFu, 7};
    values.reserve(32);
    const auto copy = values;
    values.clear();
    ASSERT_EQ(copy.size(), 3u);
    EXPECT_EQ(copy[0], 0u);
    EXPECT_EQ(copy[1], 0xDEADBEEFu);
    EXPECT_EQ(copy[2], 7u);
}

TEST(CoreSecureAllocatorTest, RebindAndOverflowFollowStandardAllocator) {
    using allocator = secure_allocator<unsigned>;
    using rebound = allocator::rebind<char>::other;
    static_assert(is_same_v<rebound, secure_allocator<char>>);
    allocator source;
    rebound target(source);
    EXPECT_TRUE(source == target);
    EXPECT_FALSE(source != target);
    EXPECT_EQ(allocator::max_size(), standard_allocator<unsigned>::max_size());
    EXPECT_THROW(
            {
                auto* unexpected = allocator::allocate(allocator::max_size() + 1);
                allocator::deallocate(unexpected, allocator::max_size() + 1);
            },
            allocate_exception);
}

TEST(CoreSecureAllocatorTest, DeallocateNullWithZeroElementsIsSafe) {
    using allocator = secure_allocator<unsigned>;
    allocator::deallocate(nullptr, 0);
    SUCCEED();
}
