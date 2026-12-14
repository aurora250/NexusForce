#include <NeForce/core/async/io/registered_buffer.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(RegisteredBufferTest, AcquireRequiresPool) {
    reactor ctx;
    auto missing = registered_buffer::acquire(ctx);
    EXPECT_FALSE(missing.has_value());

    reactor::options opts;
    opts.buffer_pool_size = 2;
    reactor with_pool(opts);
    auto buffer = registered_buffer::acquire(with_pool);
    ASSERT_TRUE(buffer.has_value());
    EXPECT_EQ(buffer->owner(), &with_pool);
    EXPECT_EQ(buffer->bytes().size(), registered_buffer::block_size);
}

TEST(RegisteredBufferTest, ExhaustionAndDestructionReturnExactlyOneSlot) {
    reactor::options opts;
    opts.buffer_pool_size = 1;
    reactor ctx(opts);
    uint32_t index = 0;
    {
        auto result = registered_buffer::acquire(ctx);
        ASSERT_TRUE(result);
        index = result->index();
        ASSERT_FALSE(registered_buffer::acquire(ctx));
        registered_buffer moved(neforce::move(*result));
        EXPECT_EQ(result->owner(), nullptr);
        EXPECT_EQ(moved.owner(), &ctx);
        EXPECT_EQ(moved.index(), index);
        auto bytes = moved.bytes();
        bytes[0] = 'L';
        bytes[bytes.size() - 1] = 'R';
        const auto readonly = static_cast<const registered_buffer&>(moved).bytes();
        EXPECT_EQ(readonly[0], 'L');
        EXPECT_EQ(readonly[readonly.size() - 1], 'R');
        EXPECT_FALSE(registered_buffer::acquire(ctx));
    }
    auto reused = registered_buffer::acquire(ctx);
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused->index(), index);
    EXPECT_FALSE(registered_buffer::acquire(ctx));
}

TEST(RegisteredBufferTest, MoveAssignmentReleasesDestinationSlot) {
    reactor::options opts;
    opts.buffer_pool_size = 2;
    reactor ctx(opts);
    auto a = registered_buffer::acquire(ctx);
    auto b = registered_buffer::acquire(ctx);
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    const auto free_index = a->index();
    const auto held_index = b->index();
    ASSERT_NE(free_index, held_index);
    *a = neforce::move(*b);
    EXPECT_EQ(a->index(), held_index);
    EXPECT_EQ(b->owner(), nullptr);
    auto reused = registered_buffer::acquire(ctx);
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused->index(), free_index);
    EXPECT_FALSE(registered_buffer::acquire(ctx));
}
