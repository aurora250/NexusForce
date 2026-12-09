#include <NeForce/tui/input_parser.hpp>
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


TEST(TuiInputParserTest, ClipboardResponseBecomesClipboardEvent) {
    parser_runner runner;
    runner.feed_string("\033]52;c;aGVsbG8=\a"_sv);

    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).type, parsed_input::kind::clipboard);
    EXPECT_EQ(runner.at(0).paste_text, "hello"_sv);
}

TEST(TuiInputParserTest, ClipboardResponseSupportsStringTerminator) {
    parser_runner runner;
    runner.feed_string("\033]52;c;aGVsbG8=\033\\"_sv);

    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).type, parsed_input::kind::clipboard);
    EXPECT_EQ(runner.at(0).paste_text, "hello"_sv);
}

TEST(TuiInputParserTest, RefusedClipboardQueryProducesNoEvent) {
    parser_runner runner;
    runner.feed_string("\033]52;c;?\a"_sv);
    EXPECT_EQ(runner.size(), 0U);
}

TEST(TuiInputParserTest, UnrelatedOscSequenceIsDropped) {
    parser_runner runner;
    runner.feed_string("\033]0;title\a"_sv);
    EXPECT_EQ(runner.size(), 0U);

    runner.feed_string("x"_sv);
    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).type, parsed_input::kind::key);
}

TEST(TuiInputParserTest, IncompleteClipboardResponseIsDiscardedOnFlush) {
    parser_runner runner;
    runner.feed_string("\033]52;c;aGVs"_sv);
    EXPECT_EQ(runner.size(), 0U);

    runner.feed_string("x"_sv);
    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).type, parsed_input::kind::key);
    EXPECT_EQ(runner.at(0).key.key, key_event::type::printable);
}

TEST(TuiInputParserTest, PrintableAsciiBecomesPrintableKey) {
    parser_runner runner;
    runner.feed_string("ab");

    ASSERT_EQ(runner.size(), 2U);
    EXPECT_EQ(runner.at(0).type, parsed_input::kind::key);
    EXPECT_EQ(runner.at(0).key.key, key_event::type::printable);
    EXPECT_EQ(runner.at(0).key.cp.value(), static_cast<uint32_t>('a'));
    EXPECT_EQ(runner.at(1).key.cp.value(), static_cast<uint32_t>('b'));
}

TEST(TuiInputParserTest, Utf8CharactersAreDecoded) {
    parser_runner runner;
    runner.feed_string("中a");

    ASSERT_EQ(runner.size(), 2U);
    EXPECT_EQ(runner.at(0).key.cp.value(), static_cast<uint32_t>(0x4E2D));
    EXPECT_EQ(runner.at(1).key.cp.value(), static_cast<uint32_t>('a'));
}

TEST(TuiInputParserTest, ControlCharactersMapToKeys) {
    parser_runner enter_runner;
    enter_runner.feed_string("\r");
    EXPECT_TRUE(enter_runner.only_key(key_event::type::enter));

    parser_runner tab_runner;
    tab_runner.feed_string("\t");
    EXPECT_TRUE(tab_runner.only_key(key_event::type::tab));

    parser_runner backspace_runner;
    backspace_runner.feed_string("\x7f");
    EXPECT_TRUE(backspace_runner.only_key(key_event::type::backspace));
}

TEST(TuiInputParserTest, CtrlLettersCarryCtrlModifier) {
    parser_runner runner;
    runner.feed_string("\x03");

    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).key.key, key_event::type::printable);
    EXPECT_EQ(runner.at(0).key.cp.value(), static_cast<uint32_t>('c'));
    EXPECT_EQ(runner.at(0).key.mods & key_modifier::ctrl, key_modifier::ctrl);
}

TEST(TuiInputParserTest, CsiArrowsAndNavigationKeys) {
    parser_runner up;
    up.feed_string("\033[A");
    EXPECT_TRUE(up.only_key(key_event::type::up));

    parser_runner left;
    left.feed_string("\033[D");
    EXPECT_TRUE(left.only_key(key_event::type::left));

    parser_runner home;
    home.feed_string("\033[H");
    EXPECT_TRUE(home.only_key(key_event::type::home));

    parser_runner end;
    end.feed_string("\033[4~");
    EXPECT_TRUE(end.only_key(key_event::type::end));

    parser_runner del;
    del.feed_string("\033[3~");
    EXPECT_TRUE(del.only_key(key_event::type::delete_));

    parser_runner page_up;
    page_up.feed_string("\033[5~");
    EXPECT_TRUE(page_up.only_key(key_event::type::page_up));
}

TEST(TuiInputParserTest, Ss3SequencesAreDecoded) {
    parser_runner arrows;
    arrows.feed_string("\033OB");
    EXPECT_TRUE(arrows.only_key(key_event::type::down));

    parser_runner function;
    function.feed_string("\033OP");
    EXPECT_TRUE(function.only_key(key_event::type::F1));

    parser_runner f5;
    f5.feed_string("\033[15~");
    EXPECT_TRUE(f5.only_key(key_event::type::F5));
}

TEST(TuiInputParserTest, CsiModifiersAreDecoded) {
    parser_runner ctrl_right;
    ctrl_right.feed_string("\033[1;5C");
    ASSERT_EQ(ctrl_right.size(), 1U);
    EXPECT_EQ(ctrl_right.at(0).key.key, key_event::type::right);
    EXPECT_EQ(ctrl_right.at(0).key.mods & key_modifier::ctrl, key_modifier::ctrl);

    parser_runner shift_up;
    shift_up.feed_string("\033[1;2A");
    ASSERT_EQ(shift_up.size(), 1U);
    EXPECT_EQ(shift_up.at(0).key.key, key_event::type::up);
    EXPECT_EQ(shift_up.at(0).key.mods & key_modifier::shift, key_modifier::shift);

    parser_runner ctrl_delete;
    ctrl_delete.feed_string("\033[3;5~");
    ASSERT_EQ(ctrl_delete.size(), 1U);
    EXPECT_EQ(ctrl_delete.at(0).key.key, key_event::type::delete_);
    EXPECT_EQ(ctrl_delete.at(0).key.mods & key_modifier::ctrl, key_modifier::ctrl);
}

TEST(TuiInputParserTest, ShiftTabIsTabReverse) {
    parser_runner runner;
    runner.feed_string("\033[Z");
    EXPECT_TRUE(runner.only_key(key_event::type::tab_reverse));
}

TEST(TuiInputParserTest, AltPrefixedCharacterIsPrintableWithAlt) {
    parser_runner runner;
    runner.feed_string("\033x");

    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).key.key, key_event::type::printable);
    EXPECT_EQ(runner.at(0).key.cp.value(), static_cast<uint32_t>('x'));
    EXPECT_EQ(runner.at(0).key.mods & key_modifier::alt, key_modifier::alt);
}

TEST(TuiInputParserTest, AltPrefixedUtf8CharacterIsDecoded) {
    parser_runner runner;
    runner.feed_string("\033中");

    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).key.cp.value(), static_cast<uint32_t>(0x4E2D));
    EXPECT_EQ(runner.at(0).key.mods & key_modifier::alt, key_modifier::alt);
}

TEST(TuiInputParserTest, LoneEscapeIsFlushedAsEscapeKey) {
    parser_runner runner;
    runner.feed_string("\033");
    EXPECT_TRUE(runner.only_key(key_event::type::escape));
}

TEST(TuiInputParserTest, DoubleEscapeProducesTwoEscapeKeys) {
    parser_runner runner;
    runner.feed_string("\033\033");
    ASSERT_EQ(runner.size(), 2U);
    EXPECT_EQ(runner.at(0).key.key, key_event::type::escape);
    EXPECT_EQ(runner.at(1).key.key, key_event::type::escape);
}

TEST(TuiInputParserTest, UnknownCsiDoesNotWedgeTheParser) {
    parser_runner runner;
    runner.feed_string("\033[99~a");

    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).key.cp.value(), static_cast<uint32_t>('a'));
}

TEST(TuiInputParserTest, TruncatedSequenceIsDroppedAndInputRecovers) {
    parser_runner runner;
    runner.feed_string("\033[1;");
    runner.feed_string("a");

    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).key.cp.value(), static_cast<uint32_t>('a'));
}

TEST(TuiInputParserTest, SgrMousePressAndReleaseAreDecoded) {
    parser_runner press;
    press.feed_string("\033[<0;12;5M");
    ASSERT_EQ(press.size(), 1U);
    EXPECT_EQ(press.at(0).type, parsed_input::kind::mouse);
    EXPECT_EQ(press.at(0).mouse.action, mouse_action::press);
    EXPECT_EQ(press.at(0).mouse.button, mouse_button::left);
    EXPECT_EQ(press.at(0).mouse.x, 11);
    EXPECT_EQ(press.at(0).mouse.y, 4);

    parser_runner release;
    release.feed_string("\033[<0;12;5m");
    ASSERT_EQ(release.size(), 1U);
    EXPECT_EQ(release.at(0).mouse.action, mouse_action::release);
    EXPECT_EQ(release.at(0).mouse.button, mouse_button::left);
}

TEST(TuiInputParserTest, SgrMouseWheelAndModifiersAreDecoded) {
    parser_runner wheel;
    wheel.feed_string("\033[<64;3;3M");
    ASSERT_EQ(wheel.size(), 1U);
    EXPECT_EQ(wheel.at(0).mouse.action, mouse_action::wheel);
    EXPECT_EQ(wheel.at(0).mouse.button, mouse_button::wheelup);

    parser_runner ctrl_press;
    ctrl_press.feed_string("\033[<16;3;3M");
    ASSERT_EQ(ctrl_press.size(), 1U);
    EXPECT_EQ(ctrl_press.at(0).mouse.action, mouse_action::press);
    EXPECT_EQ(ctrl_press.at(0).mouse.mods & key_modifier::ctrl, key_modifier::ctrl);
}

TEST(TuiInputParserTest, MalformedMouseSequenceKeepsParserUsable) {
    parser_runner runner;
    runner.feed_string("\033[<0;1M");

    for (const auto& event: runner.events) {
        EXPECT_NE(event.type, parsed_input::kind::mouse);
    }

    runner.feed_string("z");
    ASSERT_GE(runner.size(), 1U);
    EXPECT_EQ(runner.at(runner.size() - 1).type, parsed_input::kind::key);
    EXPECT_EQ(runner.at(runner.size() - 1).key.cp.value(), static_cast<uint32_t>('z'));
}

TEST(TuiInputParserTest, BracketedPasteProducesSinglePasteEvent) {
    parser_runner runner;
    runner.feed_string("\033[200~hello\nworld\033[201~");

    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).type, parsed_input::kind::paste);
    EXPECT_EQ(runner.at(0).paste_text, "hello\nworld");
}

TEST(TuiInputParserTest, PasteNormalizesCarriageReturns) {
    parser_runner runner;
    runner.feed_string("\033[200~a\r\nb\rc\033[201~");

    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).paste_text, "a\nb\nc");
}

TEST(TuiInputParserTest, PasteIsNotSplitIntoKeystrokes) {
    parser_runner runner;
    runner.feed_string("\033[200~x");
    EXPECT_TRUE(runner.parser.in_paste());
    EXPECT_EQ(runner.size(), 0U);

    runner.feed_string("\033[201~");
    EXPECT_FALSE(runner.parser.in_paste());
    ASSERT_EQ(runner.size(), 1U);
    EXPECT_EQ(runner.at(0).paste_text, "x");
}

TEST(TuiKittyKeyboardTest, ShiftEnterIsDistinguishedFromEnter) {
    parser_runner plain;
    plain.feed_bytes("\r", 1);
    ASSERT_EQ(plain.events.size(), 1U);
    EXPECT_EQ(plain.events[0].key.key, key_event::type::enter);
    EXPECT_EQ(plain.events[0].key.mods, key_modifier::none);

    parser_runner modified;
    modified.feed_bytes("\x1b[13;2u", 7);
    ASSERT_EQ(modified.events.size(), 1U);
    EXPECT_EQ(modified.events[0].type, parsed_input::kind::key);
    EXPECT_EQ(modified.events[0].key.key, key_event::type::enter);
    EXPECT_EQ(modified.events[0].key.mods, key_modifier::shift);
}

TEST(TuiKittyKeyboardTest, CtrlEnterAndPrintableCodes) {
    parser_runner ctrl_enter;
    ctrl_enter.feed_bytes("\x1b[13;5u", 7);
    ASSERT_EQ(ctrl_enter.events.size(), 1U);
    EXPECT_EQ(ctrl_enter.events[0].key.mods, key_modifier::ctrl);
    EXPECT_EQ(ctrl_enter.events[0].key.key, key_event::type::enter);

    parser_runner ctrl_a;
    ctrl_a.feed_bytes("\x1b[97;5u", 7);
    ASSERT_EQ(ctrl_a.events.size(), 1U);
    EXPECT_EQ(ctrl_a.events[0].key.key, key_event::type::printable);
    EXPECT_EQ(ctrl_a.events[0].key.cp.value(), static_cast<char32_t>('a'));
    EXPECT_EQ(ctrl_a.events[0].key.mods, key_modifier::ctrl);
}

TEST(TuiKittyKeyboardTest, ReleaseAndRepeatActions) {
    parser_runner release;
    release.feed_bytes("\x1b[97;1:3u", 9);
    ASSERT_EQ(release.events.size(), 1U);
    EXPECT_EQ(release.events[0].key.action, key_action::release);

    parser_runner repeat;
    repeat.feed_bytes("\x1b[97;1:2u", 9);
    ASSERT_EQ(repeat.events.size(), 1U);
    EXPECT_EQ(repeat.events[0].key.action, key_action::repeat);
}

TEST(TuiKittyKeyboardTest, FunctionalKeyCodes) {
    parser_runner arrows;
    arrows.feed_bytes("\x1b[57352u", 8);
    ASSERT_EQ(arrows.events.size(), 1U);
    EXPECT_EQ(arrows.events[0].key.key, key_event::type::up);

    parser_runner f5;
    f5.feed_bytes("\x1b[57368u", 8);
    ASSERT_EQ(f5.events.size(), 1U);
    EXPECT_EQ(f5.events[0].key.key, key_event::type::F5);
}

TEST(TuiKittyKeyboardTest, ProtocolRepliesAreIgnored) {
    parser_runner reply;
    reply.feed_bytes("\x1b[?1u", 5);
    EXPECT_TRUE(reply.events.empty());
}

TEST(TuiFocusEventTest, ReportsFocusInAndOut) {
    parser_runner runner;
    runner.feed_bytes("\x1b[I", 3);
    runner.feed_bytes("\x1b[O", 3);
    ASSERT_EQ(runner.events.size(), 2U);
    EXPECT_EQ(runner.events[0].type, parsed_input::kind::focus);
    EXPECT_TRUE(runner.events[0].focused);
    EXPECT_EQ(runner.events[1].type, parsed_input::kind::focus);
    EXPECT_FALSE(runner.events[1].focused);
}
