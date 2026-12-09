#include <NeForce/tui/input_parser.hpp>
#include <NeForce/tui/events.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;

TEST(TuiModifyOtherKeysTest, DecodesModifiedKey) {
    parser_runner runner;
    runner.feed_bytes("\x1b[27;5;13~", 10);
    ASSERT_EQ(runner.events.size(), 1U);
    EXPECT_EQ(runner.events[0].key.key, key_event::type::enter);
    EXPECT_EQ(runner.events[0].key.mods, key_modifier::ctrl);
}

TEST(TuiEventTest, KeyEventPrintable) {
    tui::key_event e;
    e.key = tui::key_event::type::printable;
    e.cp = U'A';
    EXPECT_TRUE(e.is_printable());
    EXPECT_EQ(e.cp, U'A');
}

TEST(TuiEventTest, KeyEventSpecial) {
    tui::key_event e;
    e.key = tui::key_event::type::escape;
    EXPECT_FALSE(e.is_printable());
}

TEST(TuiEventTest, KeyEventWithModifier) {
    tui::key_event e;
    e.key = tui::key_event::type::printable;
    e.cp = U'c';
    e.mods = tui::key_modifier::ctrl;
    EXPECT_TRUE(e.is_printable());
    EXPECT_EQ(e.mods, tui::key_modifier::ctrl);
}

TEST(TuiEventTest, MouseEventDefaults) {
    tui::mouse_event e;
    EXPECT_EQ(e.button, tui::mouse_button::none);
    EXPECT_EQ(e.action, tui::mouse_action::move);
    EXPECT_EQ(e.x, 0);
    EXPECT_EQ(e.y, 0);
}
