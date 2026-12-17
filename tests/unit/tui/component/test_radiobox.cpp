#include <NeForce/tui/component/radiobox.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiRadioboxTest, RendersEntries) {
    radiobox_option opt;
    opt.entries = {"One", "Two", "Three"};
    auto rb = components::radiobox(opt);
    auto el = rb->render();
    EXPECT_EQ(el.children().size(), 3u);
}

TEST(TuiRadioboxTest, RendersSelectedMarkerFromOption) {
    radiobox_option opt;
    opt.entries = {"One", "Two", "Three"};
    int sel = 2;
    opt.selected = &sel;
    auto rb = components::radiobox(opt);
    EXPECT_TRUE(rb->focusable());
    auto el = rb->render();
    EXPECT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 3U);
    EXPECT_EQ(el.children()[0].text(), "( ) One");
    EXPECT_EQ(el.children()[1].text(), "( ) Two");
    EXPECT_EQ(el.children()[2].text(), "(*) Three");
}

TEST(TuiRadioboxTest, DownMovesForwardAndWraps) {
    radiobox_option opt;
    opt.entries = {"A", "B", "C"};
    int sel = 2;
    opt.selected = &sel;
    int changes = 0;
    opt.on_change = [&] { ++changes; };
    auto rb = components::radiobox(opt);

    EXPECT_TRUE(rb->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(sel, 0);
    EXPECT_TRUE(rb->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(sel, 1);
    EXPECT_EQ(changes, 2);
    EXPECT_EQ(rb->render().children()[1].text(), "(*) B");
}

TEST(TuiRadioboxTest, UpMovesBackwardAndWraps) {
    radiobox_option opt;
    opt.entries = {"A", "B", "C"};
    int sel = 0;
    opt.selected = &sel;
    int changes = 0;
    opt.on_change = [&] { ++changes; };
    auto rb = components::radiobox(opt);

    EXPECT_TRUE(rb->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(sel, 2);
    EXPECT_TRUE(rb->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(sel, 1);
    EXPECT_EQ(changes, 2);
}

TEST(TuiRadioboxTest, EmptyEntriesAndOtherKeysAreNotConsumed) {
    radiobox_option opt;
    int sel = 4;
    opt.selected = &sel;
    int changes = 0;
    opt.on_change = [&] { ++changes; };
    auto rb = components::radiobox(opt);
    EXPECT_FALSE(rb->on_key(make_key(key_event::type::up)));
    EXPECT_FALSE(rb->on_key(make_key(key_event::type::down)));
    EXPECT_FALSE(rb->on_key(make_key(key_event::type::enter)));
    EXPECT_FALSE(rb->on_key(make_char(U'x')));
    EXPECT_EQ(sel, 4);
    EXPECT_EQ(changes, 0);
    EXPECT_EQ(rb->render().children().size(), 0U);
}

TEST(TuiRadioboxTest, WithoutExternalSelectedPointerStillCycles) {
    radiobox_option opt;
    opt.entries = {"A", "B"};
    auto rb = components::radiobox(opt);
    EXPECT_TRUE(rb->on_key(make_key(key_event::type::down)));
    auto el = rb->render();
    ASSERT_EQ(el.children().size(), 2U);
    EXPECT_EQ(el.children()[0].text(), "( ) A");
    EXPECT_EQ(el.children()[1].text(), "(*) B");
}
