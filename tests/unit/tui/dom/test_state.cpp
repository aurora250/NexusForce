#include <NeForce/tui/component/component.hpp>
#include <NeForce/tui/dom/state.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;

TEST(TuiStateTest, InitialValue) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& state = comp.create_public_state<int>(s, ctx, 7);
    EXPECT_EQ(state.value(), 7);
    EXPECT_EQ(*state, 7);
}

TEST(TuiStateTest, OperatorEqualsChangesValue) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& state = comp.create_public_state<int>(s, ctx, 1);

    state = 42;
    EXPECT_EQ(state.value(), 42);
}

TEST(TuiStateTest, ModifyChangesValue) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& state = comp.create_public_state<_NEFORCE string>(s, ctx, "hello");

    state.modify([](_NEFORCE string& v) { v += " world"; });
    EXPECT_EQ(state.value(), "hello world");
}

TEST(TuiStateTest, SetQuietAndNotify) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& state = comp.create_public_state<int>(s, ctx, 0);

    state.set_quiet(100);
    EXPECT_EQ(state.value(), 100);
}

TEST(TuiStateTest, OnChangeSignal) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& state = comp.create_public_state<int>(s, ctx, 0);

    int received = -1;
    state.on_change([&](const int& v) { received = v; });

    state = 99;
    EXPECT_EQ(received, 99);
}

TEST(TuiStateTest, BoolState) {
    reactor ctx;
    serial_executor s{ctx};
    test_component comp;
    auto& checked = comp.create_public_state<bool>(s, ctx, false);

    EXPECT_FALSE(checked.value());
    checked = true;
    EXPECT_TRUE(checked.value());
}
