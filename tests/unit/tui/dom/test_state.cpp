#include <NeForce/tui/component/component.hpp>
#include <NeForce/tui/dom/state.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

namespace {
    struct test_component : component<> {
        int renderCount = 0;

        element render() override {
            ++renderCount;
            return element::text("hello");
        }

        template <typename T>
        state<T>& createPublicState(serial_executor& s, reactor& c, T initial) {
            strand_ = &s;
            ctx_ = &c;
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };
} // namespace


TEST(TuiStateTest, InitialValue) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& state = comp.createPublicState<int>(s, ctx, 7);
    EXPECT_EQ(state.value(), 7);
    EXPECT_EQ(*state, 7);
}

TEST(TuiStateTest, OperatorEqualsChangesValue) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& state = comp.createPublicState<int>(s, ctx, 1);

    state = 42;
    EXPECT_EQ(state.value(), 42);
}

TEST(TuiStateTest, ModifyChangesValue) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& state = comp.createPublicState<_NEFORCE string>(s, ctx, "hello");

    state.modify([](_NEFORCE string& v) { v += " world"; });
    EXPECT_EQ(state.value(), "hello world");
}

TEST(TuiStateTest, SetQuietAndNotify) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& state = comp.createPublicState<int>(s, ctx, 0);

    state.set_quiet(100);
    EXPECT_EQ(state.value(), 100);
}

TEST(TuiStateTest, OnChangeSignal) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& state = comp.createPublicState<int>(s, ctx, 0);

    int received = -1;
    state.on_change([&](const int& v) { received = v; });

    state = 99;
    EXPECT_EQ(received, 99);
}

TEST(TuiStateTest, BoolState) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& checked = comp.createPublicState<bool>(s, ctx, false);

    EXPECT_FALSE(checked.value());
    checked = true;
    EXPECT_TRUE(checked.value());
}
