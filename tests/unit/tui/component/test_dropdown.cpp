#include <NeForce/tui/component/dropdown.hpp>
#include <helper/tui.hpp>
#include <gtest/gtest.h>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiDropdownTest, InitiallyCollapsed) {
    dropdown_option opt;
    opt.entries = {"A", "B", "C"};
    bool open = false;
    opt.open = &open;
    auto dd = components::dropdown(opt);
    EXPECT_TRUE(dd->focusable());
    auto el = dd->render();
    EXPECT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 1U);
    EXPECT_EQ(el.children()[0].text(), "> A");
}

TEST(TuiDropdownTest, RendersPlaceholderWhenEmptyOrSelectedOutOfRange) {
    dropdown_option empty;
    auto dd = components::dropdown(empty);
    auto el = dd->render();
    ASSERT_EQ(el.children().size(), 1U);
    EXPECT_EQ(el.children()[0].text(), "> Select...");

    dropdown_option out;
    out.entries = {"A", "B"};
    int selected = 5;
    out.selected = &selected;
    bool open = true;
    out.open = &open;
    auto dd2 = components::dropdown(out);
    auto el2 = dd2->render();
    ASSERT_EQ(el2.children().size(), 2U);
    EXPECT_EQ(el2.children()[0].text(), "v Select...");
    ASSERT_EQ(el2.children()[1].children().size(), 2U);
}

TEST(TuiDropdownTest, RendersExpandedEntriesWithSelectionMarker) {
    dropdown_option opt;
    opt.entries = {"Alpha", "Beta", "Gamma"};
    int selected = 1;
    bool open = true;
    opt.selected = &selected;
    opt.open = &open;
    auto dd = components::dropdown(opt);
    auto el = dd->render();
    ASSERT_EQ(el.children().size(), 2U);
    EXPECT_EQ(el.children()[0].text(), "v Beta");
    const auto& list = el.children()[1];
    EXPECT_EQ(list.kind(), element::kind::vbox);
    ASSERT_EQ(list.children().size(), 3U);
    EXPECT_EQ(list.children()[0].text(), "   Alpha");
    EXPECT_EQ(list.children()[1].text(), " * Beta");
    EXPECT_EQ(list.children()[2].text(), "   Gamma");
}

TEST(TuiDropdownTest, OpenKeysExpandOnlyWhenEntriesExist) {
    dropdown_option opt;
    opt.entries = {"A", "B"};
    bool open = false;
    opt.open = &open;
    auto dd = components::dropdown(opt);

    EXPECT_TRUE(dd->on_key(make_key(key_event::type::enter)));
    EXPECT_TRUE(open);
    open = false;
    EXPECT_TRUE(dd->on_key(make_char(U' ')));
    EXPECT_TRUE(open);
    open = false;
    EXPECT_TRUE(dd->on_key(make_key(key_event::type::down)));
    EXPECT_TRUE(open);

    dropdown_option no_entries;
    bool no_open = false;
    no_entries.open = &no_open;
    auto empty = components::dropdown(no_entries);
    EXPECT_FALSE(empty->on_key(make_key(key_event::type::enter)));
    EXPECT_FALSE(empty->on_key(make_char(U' ')));
    EXPECT_FALSE(empty->on_key(make_key(key_event::type::down)));
    EXPECT_FALSE(no_open);
    EXPECT_FALSE(empty->on_key(make_key(key_event::type::up)));
    EXPECT_FALSE(empty->on_key(make_key(key_event::type::escape)));
    EXPECT_FALSE(empty->on_key(make_char(U'x')));
}

TEST(TuiDropdownTest, OwnedOpenStateExpandsAndCollapses) {
    dropdown_option opt;
    opt.entries = {"One", "Two"};
    auto dd = components::dropdown(opt);
    EXPECT_EQ(dd->render().children()[0].text(), "> One");
    EXPECT_TRUE(dd->on_key(make_key(key_event::type::enter)));
    auto el = dd->render();
    ASSERT_EQ(el.children().size(), 2U);
    EXPECT_EQ(el.children()[0].text(), "v One");
    EXPECT_TRUE(dd->on_key(make_key(key_event::type::escape)));
    EXPECT_EQ(dd->render().children().size(), 1U);
    EXPECT_EQ(dd->render().children()[0].text(), "> One");
}

TEST(TuiDropdownTest, OpenNavigationUpdatesSelectionAndCallback) {
    dropdown_option opt;
    opt.entries = {"A", "B", "C"};
    int selected = 0;
    bool open = true;
    opt.selected = &selected;
    opt.open = &open;
    int changes = 0;
    opt.on_change = [&] { ++changes; };
    auto dd = components::dropdown(opt);

    EXPECT_TRUE(dd->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(selected, 0);
    EXPECT_EQ(changes, 1);

    EXPECT_TRUE(dd->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(selected, 1);
    EXPECT_EQ(changes, 2);
    EXPECT_TRUE(dd->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(selected, 2);
    EXPECT_EQ(changes, 3);
    EXPECT_TRUE(dd->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(selected, 2);
    EXPECT_EQ(changes, 4);

    EXPECT_TRUE(dd->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(selected, 1);
    EXPECT_EQ(changes, 5);
    EXPECT_EQ(dd->render().children()[0].text(), "v B");
}

TEST(TuiDropdownTest, EnterConfirmsEscapeCancelsAndIgnoresOtherKeys) {
    dropdown_option opt;
    opt.entries = {"A", "B"};
    bool open = true;
    int changes = 0;
    opt.open = &open;
    opt.on_change = [&] { ++changes; };
    auto dd = components::dropdown(opt);

    EXPECT_FALSE(dd->on_key(make_char(U' ')));
    EXPECT_FALSE(dd->on_key(make_char(U'z')));
    EXPECT_TRUE(open);

    EXPECT_TRUE(dd->on_key(make_key(key_event::type::enter)));
    EXPECT_FALSE(open);
    EXPECT_EQ(changes, 1);

    open = true;
    EXPECT_TRUE(dd->on_key(make_key(key_event::type::escape)));
    EXPECT_FALSE(open);
    EXPECT_EQ(changes, 1);

    open = false;
    int saved_changes = changes;
    EXPECT_FALSE(dd->on_key(make_key(key_event::type::escape)));
    EXPECT_EQ(changes, saved_changes);
}

TEST(TuiDropdownTest, NavigationWithoutExternalPointersStillRenders) {
    dropdown_option opt;
    opt.entries = {"A", "B"};
    bool open = true;
    opt.open = &open;
    auto dd = components::dropdown(opt);
    EXPECT_TRUE(dd->on_key(make_key(key_event::type::down)));
    auto el = dd->render();
    ASSERT_EQ(el.children().size(), 2U);
    EXPECT_EQ(el.children()[0].text(), "v B");
    ASSERT_EQ(el.children()[1].children().size(), 2U);
    EXPECT_EQ(el.children()[1].children()[1].text(), " * B");
}
