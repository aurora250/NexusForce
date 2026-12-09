#include <NeForce/core/async/coroutine/fiber/context.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(FiberContext, RunsEntryOnce) {
    int calls = 0;
    fiber::context ctx = fiber::context::make([&] { ++calls; });

    ASSERT_TRUE(ctx.valid());
    EXPECT_FALSE(ctx.started());
    EXPECT_EQ(ctx.stack_size(), fiber::default_stack_size);

    ctx.resume();
    EXPECT_TRUE(ctx.started());
    EXPECT_TRUE(ctx.finished());
    EXPECT_EQ(calls, 1);

    ctx.resume();
    EXPECT_EQ(calls, 1);
}

TEST(FiberContext, SuspendAndResume) {
    int steps = 0;
    fiber::context ctx = fiber::context::make([&] {
        ++steps;
        fiber::context::suspend();
        ++steps;
    });

    ctx.resume();
    EXPECT_EQ(steps, 1);
    EXPECT_FALSE(ctx.finished());

    ctx.resume();
    EXPECT_EQ(steps, 2);
    EXPECT_TRUE(ctx.finished());
}

TEST(FiberContext, CapturesEntryException) {
    fiber::context ctx = fiber::context::make([] { throw system_exception(make_error_code(errc::invalid_argument)); });

    ctx.resume();
    EXPECT_TRUE(ctx.finished());
    ASSERT_TRUE(static_cast<bool>(ctx.exception()));
    EXPECT_THROW(rethrow_exception(ctx.exception()), exception);
}

TEST(FiberContext, UnwindsOnRequest) {
    bool unwound = false;
    fiber::context ctx = fiber::context::make([&] {
        try {
            fiber::context::suspend();
        } catch (const fiber::forced_unwind&) {
            unwound = true;
        }
    });

    ctx.resume();
    EXPECT_FALSE(ctx.finished());

    ctx.request_unwind();
    ctx.resume();
    EXPECT_TRUE(unwound);
    EXPECT_TRUE(ctx.finished());
}

TEST(FiberContext, MoveTransfersOwnership) {
    int calls = 0;
    fiber::context first = fiber::context::make([&] { ++calls; });
    fiber::context second = move(first);

    EXPECT_FALSE(first.valid());
    ASSERT_TRUE(second.valid());

    second.resume();
    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(second.finished());
}
