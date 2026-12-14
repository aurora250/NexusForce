#include <NeForce/core/functional/call_wrapper.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/utility/reference_wrapper.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreCallWrapperTest, CapturedValuesAreDecayedAndInvokedOnlyWhenRequested) {
    int input = 5;
    int calls = 0;
    auto add = [&calls](int a, int b) {
        ++calls;
        return a + b;
    };
    call_wrapper<decltype(add), int, int> operation(add, input, 9);
    input = -1;
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(operation(), 14);
    EXPECT_EQ(calls, 1);
}

TEST(CoreCallWrapperTest, ExplicitReferenceObservesLatestValueAndReturnsAlias) {
    int value = 2;
    auto alias = [](int& input) -> int& { return input; };
    call_wrapper<decltype(alias), reference_wrapper<int>> operation(alias, ref(value));
    value = 17;
    EXPECT_EQ(&operation(), &value);
    operation() = 31;
    EXPECT_EQ(value, 31);
}

TEST(CoreCallWrapperTest, MoveOnlyPayloadIsTransferredToCallable) {
    auto operation = [](unique_ptr<int> payload) { return *payload; };
    auto payload = make_unique<int>(-7);
    call_wrapper<decltype(operation), unique_ptr<int>> delayed(operation, move(payload));
    EXPECT_FALSE(payload);
    EXPECT_EQ(delayed(), -7);
}

TEST(CoreCallWrapperTest, SupportsZeroArgumentVoidAndMemberPointerInvocation) {
    struct item {
        int value_;
        int add(int offset) const { return value_ + offset; }
    };
    item object{5};
    call_wrapper<decltype(&item::add), item*, int> member(&item::add, &object, -2);
    EXPECT_EQ(member(), 3);
    bool called = false;
    auto mark = [&called] { called = true; };
    call_wrapper<decltype(mark)> zero_args(mark);
    zero_args();
    EXPECT_TRUE(called);
}
