#include <NeForce/core/async/coroutine/coroutine.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreCoroutineTest, BuiltInSuspendersChooseOppositeReadyStates) {
    EXPECT_TRUE(suspend_never{}.await_ready());
    EXPECT_FALSE(suspend_always{}.await_ready());
    EXPECT_NO_THROW(suspend_never{}.await_resume());
    EXPECT_NO_THROW(suspend_always{}.await_resume());
}

TEST(CoreCoroutineTest, ErasedHandleRoundTripsAddressAndHash) {
    const auto idle = neforce::noop_coroutine();
    const coroutine_handle<> original = idle;
    ASSERT_TRUE(original);
    const auto restored = coroutine_handle<>::from_address(original.address());
    EXPECT_EQ(restored.address(), original.address());
    EXPECT_EQ(hash<coroutine_handle<>>{}(restored), hash<coroutine_handle<>>{}(original));
    EXPECT_FALSE(original.done());
    original.resume();
    EXPECT_FALSE(original.done());
    EXPECT_FALSE(coroutine_handle<>{});
}
