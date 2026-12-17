#include <NeForce/tui/keymap.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;

TEST(TuiKeymapTest, GlobalLayerWinsOverFocusLayer) {
    keymap map;
    int global_calls = 0;
    int focus_calls = 0;

    map.bind(shortcut_layer::global,
             key_binding{key_event::type::printable, key_modifier::ctrl, key_modifier::none, U'c',
                         [&global_calls](const key_event&) {
                             ++global_calls;
                             return true;
                         },
                         "ctrl+c quit"});
    map.bind(shortcut_layer::focus,
             key_binding{key_event::type::printable, key_modifier::ctrl, key_modifier::none, U'c',
                         [&focus_calls](const key_event&) {
                             ++focus_calls;
                             return true;
                         },
                         "focus ctrl+c"});

    EXPECT_TRUE(map.dispatch(make_char(U'c', key_modifier::ctrl)));
    EXPECT_EQ(global_calls, 1);
    EXPECT_EQ(focus_calls, 0);
}

TEST(TuiKeymapTest, UnmatchedKeysFallThrough) {
    keymap map;
    bool called = false;
    map.bind(key_binding{key_event::type::enter, key_modifier::none, key_modifier::none, 0,
                         [&called](const key_event&) {
                             called = true;
                             return true;
                         },
                         "enter"});

    EXPECT_FALSE(map.dispatch(make_key(key_event::type::escape)));
    EXPECT_FALSE(called);
    EXPECT_TRUE(map.dispatch(make_key(key_event::type::enter)));
    EXPECT_TRUE(called);
}

TEST(TuiKeymapTest, ModifiersAreRequiredAndForbidden) {
    keymap map;
    int calls = 0;
    map.bind(key_binding{key_event::type::printable, key_modifier::shift, key_modifier::ctrl, U't',
                         [&calls](const key_event&) {
                             ++calls;
                             return true;
                         },
                         "shift+t"});

    EXPECT_FALSE(map.dispatch(make_char(U't')));
    EXPECT_FALSE(map.dispatch(make_char(U't', key_modifier::ctrl)));
    EXPECT_TRUE(map.dispatch(make_char(U't', key_modifier::shift)));
    EXPECT_EQ(calls, 1);
}

TEST(TuiKeymapTest, HandlerCanDeclineToKeepLooking) {
    keymap map;
    int declining = 0;
    int accepting = 0;
    map.bind(key_binding{key_event::type::enter, key_modifier::none, key_modifier::none, 0,
                         [&accepting](const key_event&) {
                             ++accepting;
                             return true;
                         },
                         ""});
    // Later registrations are tried first, so this one runs before the accepting one.
    map.bind(key_binding{key_event::type::enter, key_modifier::none, key_modifier::none, 0,
                         [&declining](const key_event&) {
                             ++declining;
                             return false;
                         },
                         ""});

    EXPECT_TRUE(map.dispatch(make_key(key_event::type::enter)));
    EXPECT_EQ(declining, 1);
    EXPECT_EQ(accepting, 1);
}

TEST(TuiKeymapTest, HintsAndCountsTrackBindings) {
    keymap map;
    map.bind(shortcut_layer::global,
             key_binding{key_event::type::enter, key_modifier::none, key_modifier::none, 0, nullptr, "enter send"});
    map.bind(shortcut_layer::overlay,
             key_binding{key_event::type::escape, key_modifier::none, key_modifier::none, 0, nullptr, "esc close"});

    EXPECT_EQ(map.count(), 2U);
    EXPECT_EQ(map.count(shortcut_layer::global), 1U);
    ASSERT_EQ(map.hints(shortcut_layer::global).size(), 1U);
    EXPECT_EQ(map.hints(shortcut_layer::global)[0], "enter send");

    map.clear(shortcut_layer::global);
    EXPECT_EQ(map.count(), 1U);
}

TEST(TuiKeymapTest, ConstantLayersAndHintsSkipEmptyDescriptions) {
    keymap map;
    map.bind(shortcut_layer::global,
             key_binding{key_event::type::enter, key_modifier::none, key_modifier::none, 0, nullptr, "enter"});
    map.bind(shortcut_layer::global,
             key_binding{key_event::type::escape, key_modifier::none, key_modifier::none, 0, nullptr, ""});
    map.bind(shortcut_layer::overlay,
             key_binding{key_event::type::tab, key_modifier::none, key_modifier::none, 0, nullptr, "tab"});
    map.bind(shortcut_layer::focus,
             key_binding{key_event::type::up, key_modifier::none, key_modifier::none, 0, nullptr, "up"});
    const keymap& cmap = map;
    EXPECT_EQ(cmap.count(shortcut_layer::global), 2U);
    EXPECT_EQ(cmap.count(shortcut_layer::overlay), 1U);
    EXPECT_EQ(cmap.count(shortcut_layer::focus), 1U);
    const auto global_hints = cmap.hints(shortcut_layer::global);
    ASSERT_EQ(global_hints.size(), 1U);
    EXPECT_EQ(global_hints[0], "enter");
    EXPECT_EQ(cmap.hints(shortcut_layer::overlay)[0], "tab");
    EXPECT_EQ(cmap.hints(shortcut_layer::focus)[0], "up");

    map.clear();
    EXPECT_EQ(map.count(), 0U);
    EXPECT_EQ(map.count(shortcut_layer::overlay), 0U);
    EXPECT_EQ(map.count(shortcut_layer::focus), 0U);
}

TEST(TuiKeymapTest, MatchesCharacterOnlyKeysAndForbiddenModifiers) {
    keymap map;
    int char_calls = 0;
    map.bind(key_binding{key_event::type::unknown, key_modifier::none, key_modifier::none, U'a',
                         [&char_calls](const key_event&) {
                             ++char_calls;
                             return true;
                         },
                         "char a"});
    EXPECT_TRUE(map.dispatch(make_char(U'a')));
    EXPECT_EQ(char_calls, 1);
    EXPECT_FALSE(map.dispatch(make_char(U'b')));
    EXPECT_FALSE(map.dispatch(make_key(key_event::type::enter)));
    EXPECT_EQ(char_calls, 1);

    keymap forbidden;
    int enter_calls = 0;
    forbidden.bind(key_binding{key_event::type::enter, key_modifier::none, key_modifier::ctrl, 0,
                               [&enter_calls](const key_event&) {
                                   ++enter_calls;
                                   return true;
                               },
                               "plain enter"});
    EXPECT_FALSE(forbidden.dispatch(make_key(key_event::type::enter, key_modifier::ctrl)));
    EXPECT_TRUE(forbidden.dispatch(make_key(key_event::type::enter)));
    EXPECT_EQ(enter_calls, 1);

    keymap null_handler;
    bool fallback = false;
    null_handler.bind(key_binding{key_event::type::enter, key_modifier::none, key_modifier::none, 0,
                                  [&fallback](const key_event&) {
                                      fallback = true;
                                      return true;
                                  },
                                  "real"});
    null_handler.bind(key_binding{key_event::type::enter, key_modifier::none, key_modifier::none, 0, nullptr, "null"});
    EXPECT_TRUE(null_handler.dispatch(make_key(key_event::type::enter)));
    EXPECT_TRUE(fallback);
}
