#include <NeForce/core/async/coroutine/fiber/frame.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreFiberFrameTest, TerminalClassificationIncludesFailureAndCancellation) {
    for (const auto state:
         {fiber::frame_status::completed, fiber::frame_status::cancelled, fiber::frame_status::failed}) {
        EXPECT_TRUE(fiber::is_terminal(state));
    }
    for (const auto state: {fiber::frame_status::created, fiber::frame_status::running, fiber::frame_status::suspending,
                            fiber::frame_status::suspended, fiber::frame_status::ready}) {
        EXPECT_FALSE(fiber::is_terminal(state));
    }
}

TEST(CoreFiberFrameTest, DefaultHandleAndNewStateHaveNoContinuation) {
    fiber::handle empty;
    EXPECT_FALSE(empty);
    EXPECT_EQ(empty.frame_ptr(), nullptr);
    EXPECT_FALSE(fiber::handle::from_address(nullptr));
    fiber::frame_state state;
    EXPECT_EQ(state.status.load(), static_cast<uint32_t>(fiber::frame_status::created));
    EXPECT_FALSE(state.continuation);
    EXPECT_FALSE(state.has_waiter);
    EXPECT_FALSE(state.exception);
}
