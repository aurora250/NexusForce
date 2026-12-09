#include <NeForce/tui/input_parser.hpp>
#include <NeForce/tui/events.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

namespace {
    struct parser_runner {
        input_parser parser;
        vector<parsed_input> events;

        void feed_bytes(const char* bytes, const size_t len) {
            for (size_t i = 0; i < len; ++i) {
                parsed_input in;
                if (parser.feed(static_cast<byte_t>(bytes[i]), in)) {
                    events.push_back(in);
                }
            }
            parsed_input pending;
            if (parser.flush(pending)) {
                events.push_back(pending);
            }
        }

        void feed_string(const string_view text) { feed_bytes(text.data(), text.size()); }

        NEFORCE_NODISCARD size_t size() const noexcept { return events.size(); }

        NEFORCE_NODISCARD const parsed_input& at(const size_t i) const { return events[i]; }

        NEFORCE_NODISCARD bool only_key(const key_event::type t) const {
            return events.size() == 1 && events[0].type == parsed_input::kind::key && events[0].key.key == t;
        }
    };
} // namespace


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
