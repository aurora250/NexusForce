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
