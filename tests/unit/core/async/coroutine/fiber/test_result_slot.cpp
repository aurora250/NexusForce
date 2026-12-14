#include <NeForce/core/async/coroutine/fiber/result_slot.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreFiberResultSlotTest, MovesUniqueOwnershipToReceiver) {
    fiber::inner::result_slot<unique_ptr<int>> slot;
    slot.set_value(make_unique<int>(-7));
    ASSERT_FALSE(slot.failed());
    unique_ptr<int> output;
    slot.take(&output);
    ASSERT_TRUE(output);
    EXPECT_EQ(*output, -7);
}

TEST(CoreFiberResultSlotTest, ErrorLeavesDestinationUnchanged) {
    fiber::inner::result_slot<int> slot;
    slot.set_value(5);
    slot.set_exception(make_exception_ptr(value_exception("slot failure")));
    ASSERT_TRUE(slot.failed());
    int output = -1;
    slot.take(&output);
    EXPECT_EQ(output, -1);
    EXPECT_THROW(rethrow_exception(slot.exception), value_exception);

    fiber::inner::result_slot<void> no_value;
    no_value.set_value();
    EXPECT_FALSE(no_value.failed());
    no_value.take(nullptr);
    no_value.set_exception(make_exception_ptr(value_exception("void failure")));
    EXPECT_TRUE(no_value.failed());
}
