#include <NeForce/tui/input_parser.hpp>
#include <NeForce/tui/input.hpp>
#include <NeForce/tui/reconciler.hpp>
#include <NeForce/tui/component/component.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <csignal>
#    include <unistd.h>
#endif
using namespace test;
using namespace neforce;
using namespace neforce::tui;

namespace {
    struct input_recording_root : component_base {
        vector<key_event> keys;
        mouse_event last_mouse{};
        bool mouse_received = false;
        vector<string> pastes;
        int focus_calls = 0;
        bool last_focus = false;

        element render() override { return element::text("root"); }

        bool on_key(const key_event& e) override {
            keys.push_back(e);
            return true;
        }

        bool on_mouse(const mouse_event& e) override {
            last_mouse = e;
            mouse_received = true;
            return true;
        }

        bool on_paste(const paste_event& e) override {
            pastes.push_back(e.text);
            return true;
        }

        void on_focus(const bool focused) override {
            ++focus_calls;
            last_focus = focused;
        }

        NEFORCE_NODISCARD bool focusable() const override { return true; }
    };

#ifdef NEFORCE_PLATFORM_POSIX
    struct stdin_pipe_guard {
        int saved = -1;
        native_fd_type write_fd = invalid_fd;
        bool ok = false;

        stdin_pipe_guard() {
            int fds[2];
            if (::pipe(fds) != 0) {
                return;
            }
            saved = ::dup(STDIN_FILENO);
            if (saved >= 0) {
                ::dup2(fds[0], STDIN_FILENO);
                ok = true;
            }
            ::close(fds[0]);
            write_fd = fds[1];
        }

        ~stdin_pipe_guard() {
            if (write_fd >= 0) {
                ::close(write_fd);
            }
            if (saved >= 0) {
                ::dup2(saved, STDIN_FILENO);
                ::close(saved);
            }
        }

        void write_all(const char* data, size_t len) {
            while (len > 0) {
                const ssize_t written = ::write(write_fd, data, len);
                if (written <= 0) {
                    break;
                }
                data += written;
                len -= static_cast<size_t>(written);
            }
        }

        void close_write() {
            if (write_fd >= 0) {
                ::close(write_fd);
                write_fd = -1;
            }
        }
    };
#endif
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

TEST(TuiInputDriverTest, DriverDispatchesParsedEventsFromStdin) {
#ifdef NEFORCE_PLATFORM_POSIX
    stdin_pipe_guard pipe_guard;
    ASSERT_TRUE(pipe_guard.ok);
    reactor ctx;
    serial_executor strand{ctx};
    input_recording_root root;
    string output;
    reconciler rec(sys_console::instance(), strand, ctx);
    rec.set_term_size(40, 10);
    rec.set_output_sink([&](const string_view chunk) { output.append(chunk); });
    rec.mount(&root);

    input_driver driver(ctx, rec, strand);
    EXPECT_FALSE(input_driver::check_resize_flag());
    driver.start();
    driver.start();
    ::raise(SIGWINCH);
    EXPECT_TRUE(input_driver::check_resize_flag());
    EXPECT_FALSE(input_driver::check_resize_flag());

    const char sequence[] = "a\x1b[<0;1;1M\x1b[200~hi\x1b[201~\x1b]52;c;aGVsbG8=\a\x1b[I\x1b[122;1:3u\x1b";
    pipe_guard.write_all(sequence, sizeof(sequence) - 1);
    pipe_guard.close_write();
    EXPECT_GE(ctx.run_one(100), 1U);
    EXPECT_GE(ctx.run_one(100), 1U);

    ASSERT_EQ(root.keys.size(), 2U);
    EXPECT_EQ(root.keys[0].key, key_event::type::printable);
    EXPECT_EQ(root.keys[0].cp.value(), static_cast<uint32_t>('a'));
    EXPECT_EQ(root.keys[0].action, key_action::press);
    EXPECT_EQ(root.keys[1].key, key_event::type::escape);
    EXPECT_TRUE(root.mouse_received);
    EXPECT_EQ(root.last_mouse.action, mouse_action::press);
    EXPECT_EQ(root.last_mouse.button, mouse_button::left);
    EXPECT_EQ(root.last_mouse.x, 0);
    EXPECT_EQ(root.last_mouse.y, 0);
    ASSERT_EQ(root.pastes.size(), 2U);
    EXPECT_EQ(root.pastes[0], "hi");
    EXPECT_EQ(root.pastes[1], "hello");
    EXPECT_EQ(root.focus_calls, 1);
    EXPECT_TRUE(root.last_focus);
    EXPECT_FALSE(output.empty());

    driver.stop();
    driver.stop();
#else
    GTEST_SKIP() << "stdin pipe redirection requires POSIX";
#endif
}

TEST(TuiInputDriverTest, DriverFlushesBufferedEscapeOnStopAndRestart) {
#ifdef NEFORCE_PLATFORM_POSIX
    stdin_pipe_guard pipe_guard;
    ASSERT_TRUE(pipe_guard.ok);
    reactor ctx;
    serial_executor strand{ctx};
    input_recording_root root;
    reconciler rec(sys_console::instance(), strand, ctx);
    rec.set_term_size(20, 5);
    rec.set_output_sink([](const string_view) {});
    rec.mount(&root);
    {
        input_driver driver(ctx, rec, strand);
        driver.stop();
        driver.start();
        const char sequence[] = "x";
        pipe_guard.write_all(sequence, 1);
        pipe_guard.close_write();
        EXPECT_GE(ctx.run_one(100), 1U);
        EXPECT_GE(ctx.run_one(100), 1U);
        ASSERT_EQ(root.keys.size(), 1U);
        EXPECT_EQ(root.keys[0].cp.value(), static_cast<uint32_t>('x'));
        driver.stop();
    }
#else
    GTEST_SKIP() << "stdin pipe redirection requires POSIX";
#endif
}

TEST(TuiInputParserTest, AltControlAndNulBytesDecode) {
    parser_runner alt_ctrl;
    alt_ctrl.feed_bytes("\x1b\x01", 2);
    ASSERT_EQ(alt_ctrl.size(), 1U);
    EXPECT_EQ(alt_ctrl.at(0).key.key, key_event::type::printable);
    EXPECT_EQ(alt_ctrl.at(0).key.cp.value(), static_cast<uint32_t>('a'));
    EXPECT_EQ(alt_ctrl.at(0).key.mods, key_modifier::alt | key_modifier::ctrl);

    parser_runner alt_backspace;
    alt_backspace.feed_bytes("\x1b\x7f", 2);
    ASSERT_EQ(alt_backspace.size(), 1U);
    EXPECT_EQ(alt_backspace.at(0).key.key, key_event::type::backspace);
    EXPECT_EQ(alt_backspace.at(0).key.mods, key_modifier::alt);

    parser_runner nul;
    nul.feed_bytes("\x00", 1);
    ASSERT_EQ(nul.size(), 1U);
    EXPECT_EQ(nul.at(0).key.cp.value(), static_cast<uint32_t>('@'));
    EXPECT_EQ(nul.at(0).key.mods, key_modifier::ctrl);

    parser_runner ctrl_other;
    ctrl_other.feed_bytes("\x1c", 1);
    ASSERT_EQ(ctrl_other.size(), 1U);
    EXPECT_EQ(ctrl_other.at(0).key.cp.value(), static_cast<uint32_t>('\\'));
    EXPECT_EQ(ctrl_other.at(0).key.mods, key_modifier::ctrl);

    parser_runner backspace_byte;
    backspace_byte.feed_bytes("\x08", 1);
    EXPECT_TRUE(backspace_byte.only_key(key_event::type::backspace));
    parser_runner newline;
    newline.feed_bytes("\n", 1);
    EXPECT_TRUE(newline.only_key(key_event::type::enter));
    parser_runner alt_utf8;
    alt_utf8.feed_bytes("\x1b\xc3\xa9", 3);
    ASSERT_EQ(alt_utf8.size(), 1U);
    EXPECT_EQ(alt_utf8.at(0).key.cp.value(), static_cast<uint32_t>(0xE9));
    EXPECT_EQ(alt_utf8.at(0).key.mods, key_modifier::alt);
}

TEST(TuiInputParserTest, CsiAllArrowAndFunctionKeys) {
    parser_runner down;
    down.feed_string("\033[B");
    EXPECT_TRUE(down.only_key(key_event::type::down));
    parser_runner right;
    right.feed_string("\033[C");
    EXPECT_TRUE(right.only_key(key_event::type::right));
    parser_runner end_f;
    end_f.feed_string("\033[F");
    EXPECT_TRUE(end_f.only_key(key_event::type::end));
    parser_runner reverse;
    reverse.feed_string("\033[Z");
    ASSERT_EQ(reverse.size(), 1U);
    EXPECT_EQ(reverse.at(0).key.key, key_event::type::tab_reverse);
    EXPECT_EQ(reverse.at(0).key.mods, key_modifier::shift);

    parser_runner f1;
    f1.feed_string("\033[P");
    EXPECT_TRUE(f1.only_key(key_event::type::F1));
    parser_runner f2;
    f2.feed_string("\033[Q");
    EXPECT_TRUE(f2.only_key(key_event::type::F2));
    parser_runner f3;
    f3.feed_string("\033[R");
    EXPECT_TRUE(f3.only_key(key_event::type::F3));
    parser_runner f4;
    f4.feed_string("\033[S");
    EXPECT_TRUE(f4.only_key(key_event::type::F4));

    parser_runner home1;
    home1.feed_string("\033[1~");
    EXPECT_TRUE(home1.only_key(key_event::type::home));
    parser_runner home7;
    home7.feed_string("\033[7~");
    EXPECT_TRUE(home7.only_key(key_event::type::home));
    parser_runner insert;
    insert.feed_string("\033[2~");
    EXPECT_TRUE(insert.only_key(key_event::type::insert));
    parser_runner end8;
    end8.feed_string("\033[8~");
    EXPECT_TRUE(end8.only_key(key_event::type::end));
    parser_runner pgdn;
    pgdn.feed_string("\033[6~");
    EXPECT_TRUE(pgdn.only_key(key_event::type::page_down));

    for (int number = 1; number <= 12; ++number) {
        const int code = number == 1    ? 11
                         : number == 2  ? 12
                         : number == 3  ? 13
                         : number == 4  ? 14
                         : number == 5  ? 15
                         : number == 6  ? 17
                         : number == 7  ? 18
                         : number == 8  ? 19
                         : number == 9  ? 20
                         : number == 10 ? 21
                         : number == 11 ? 23
                                        : 24;
        const string sequence = "\033[" + to_string(code) + "~";
        parser_runner fn;
        fn.feed_string(sequence.view());
        const auto expected = static_cast<key_event::type>(static_cast<int>(key_event::type::F1) + number - 1);
        EXPECT_TRUE(fn.only_key(expected)) << number;
    }

    parser_runner unknown_tilde;
    unknown_tilde.feed_string("\033[99~");
    EXPECT_EQ(unknown_tilde.size(), 0U);
    parser_runner unknown_final;
    unknown_final.feed_string("\033[@");
    EXPECT_EQ(unknown_final.size(), 0U);
    parser_runner unknown_csi;
    unknown_csi.feed_string("\033[999x");
    EXPECT_EQ(unknown_csi.size(), 0U);
}

TEST(TuiInputParserTest, CsiModifiersAndEmptyParameters) {
    parser_runner all_mods;
    all_mods.feed_string("\033[1;8A");
    ASSERT_EQ(all_mods.size(), 1U);
    EXPECT_EQ(all_mods.at(0).key.key, key_event::type::up);
    EXPECT_EQ(all_mods.at(0).key.mods, key_modifier::shift | key_modifier::alt | key_modifier::ctrl);

    parser_runner zero_mod;
    zero_mod.feed_string("\033[1;0B");
    ASSERT_EQ(zero_mod.size(), 1U);
    EXPECT_EQ(zero_mod.at(0).key.key, key_event::type::down);
    EXPECT_EQ(zero_mod.at(0).key.mods, key_modifier::none);

    parser_runner empty_primary;
    empty_primary.feed_string("\033[;5C");
    ASSERT_EQ(empty_primary.size(), 1U);
    EXPECT_EQ(empty_primary.at(0).key.key, key_event::type::right);
    EXPECT_EQ(empty_primary.at(0).key.mods, key_modifier::ctrl);

    parser_runner modified_other;
    modified_other.feed_string("\033[27;5;97~");
    ASSERT_EQ(modified_other.size(), 1U);
    EXPECT_EQ(modified_other.at(0).key.key, key_event::type::printable);
    EXPECT_EQ(modified_other.at(0).key.cp.value(), static_cast<uint32_t>('a'));
    EXPECT_EQ(modified_other.at(0).key.mods, key_modifier::ctrl);

    parser_runner modified_unknown;
    modified_unknown.feed_string("\033[27;5;2000000~");
    EXPECT_EQ(modified_unknown.size(), 0U);
    parser_runner missing_params;
    missing_params.feed_string("\033[27;5~");
    EXPECT_EQ(missing_params.size(), 0U);
}

TEST(TuiInputParserTest, Ss3SequencesAndUnknownFallback) {
    const struct {
        const char* seq;
        key_event::type expected;
    } cases[] = {
            {"\033OA", key_event::type::up},   {"\033OB", key_event::type::down},   {"\033OC", key_event::type::right},
            {"\033OD", key_event::type::left}, {"\033OH", key_event::type::home},   {"\033OF", key_event::type::end},
            {"\033OP", key_event::type::F1},   {"\033OQ", key_event::type::F2},     {"\033OR", key_event::type::F3},
            {"\033OS", key_event::type::F4},   {"\033OX", key_event::type::escape},
    };
    for (const auto& item: cases) {
        parser_runner runner;
        runner.feed_string(item.seq);
        EXPECT_TRUE(runner.only_key(item.expected)) << item.seq;
    }
}

TEST(TuiInputParserTest, KittyFunctionalAndSpecialCodes) {
    const struct {
        const char* seq;
        key_event::type expected;
    } cases[] = {
            {"\033[57344u", key_event::type::escape},    {"\033[57345u", key_event::type::enter},
            {"\033[57346u", key_event::type::tab},       {"\033[57347u", key_event::type::backspace},
            {"\033[57348u", key_event::type::insert},    {"\033[57349u", key_event::type::delete_},
            {"\033[57350u", key_event::type::left},      {"\033[57351u", key_event::type::right},
            {"\033[57353u", key_event::type::down},      {"\033[57354u", key_event::type::page_up},
            {"\033[57355u", key_event::type::page_down}, {"\033[57356u", key_event::type::home},
            {"\033[57357u", key_event::type::end},       {"\033[57364u", key_event::type::F1},
            {"\033[57387u", key_event::type::F24},       {"\033[27u", key_event::type::escape},
            {"\033[13u", key_event::type::enter},        {"\033[9u", key_event::type::tab},
            {"\033[127u", key_event::type::backspace},
    };
    for (const auto& item: cases) {
        parser_runner runner;
        runner.feed_string(item.seq);
        EXPECT_TRUE(runner.only_key(item.expected)) << item.seq;
    }

    parser_runner invalid_code;
    invalid_code.feed_string("\033[;u");
    EXPECT_EQ(invalid_code.size(), 0U);
    parser_runner huge_code;
    huge_code.feed_string("\033[10000001u");
    EXPECT_EQ(huge_code.size(), 0U);
    parser_runner unsupported_code;
    unsupported_code.feed_string("\033[1114112u");
    EXPECT_EQ(unsupported_code.size(), 0U);
    parser_runner simple_code;
    simple_code.feed_string("\033[32u");
    ASSERT_EQ(simple_code.size(), 1U);
    EXPECT_EQ(simple_code.at(0).key.cp.value(), static_cast<uint32_t>(' '));

    parser_runner shifted_tab;
    shifted_tab.feed_string("\033[9;2u");
    ASSERT_EQ(shifted_tab.size(), 1U);
    EXPECT_EQ(shifted_tab.at(0).key.key, key_event::type::tab_reverse);
    EXPECT_EQ(shifted_tab.at(0).key.mods, key_modifier::shift);
}

TEST(TuiInputParserTest, KittyAlternateBaseCodepointAndModifierParsing) {
    parser_runner alternate;
    alternate.feed_string("\033[97:65;1:1u");
    ASSERT_EQ(alternate.size(), 1U);
    EXPECT_EQ(alternate.at(0).key.key, key_event::type::printable);
    EXPECT_EQ(alternate.at(0).key.cp.value(), static_cast<uint32_t>('a'));
    EXPECT_EQ(alternate.at(0).key.base_cp.value(), static_cast<uint32_t>('A'));

    parser_runner bad_alternate;
    bad_alternate.feed_string("\033[97:99.0;1u");
    ASSERT_EQ(bad_alternate.size(), 1U);
    EXPECT_EQ(bad_alternate.at(0).key.base_cp.value(), 0U);

    parser_runner repeated;
    repeated.feed_string("\033[97;1:2u");
    ASSERT_EQ(repeated.size(), 1U);
    EXPECT_EQ(repeated.at(0).key.action, key_action::repeat);

    parser_runner bad_mods;
    bad_mods.feed_string("\033[97;!:2u");
    ASSERT_EQ(bad_mods.size(), 1U);
    EXPECT_EQ(bad_mods.at(0).key.mods, key_modifier::none);
    EXPECT_EQ(bad_mods.at(0).key.action, key_action::repeat);
}

TEST(TuiInputParserTest, Utf8ReplacementAndMalformedContinuationRecovers) {
    parser_runner invalid_lead;
    invalid_lead.feed_bytes("\x80", 1);
    ASSERT_EQ(invalid_lead.size(), 1U);
    EXPECT_EQ(invalid_lead.at(0).key.key, key_event::type::printable);
    EXPECT_EQ(invalid_lead.at(0).key.cp.value(), static_cast<uint32_t>(0xFFFD));

    input_parser broken_parser;
    parsed_input broken_out;
    EXPECT_FALSE(broken_parser.feed(0xC3, broken_out));
    EXPECT_TRUE(broken_parser.feed(static_cast<byte_t>('a'), broken_out));
    EXPECT_EQ(broken_out.key.cp.value(), static_cast<uint32_t>('a'));

    parser_runner emoji;
    emoji.feed_bytes("\xf0\x9f\x98\x80", 4);
    ASSERT_EQ(emoji.size(), 1U);
    EXPECT_EQ(emoji.at(0).key.cp.value(), static_cast<uint32_t>(0x1F600));

    parser_runner two_byte;
    two_byte.feed_bytes("\xc3\xa9", 2);
    ASSERT_EQ(two_byte.size(), 1U);
    EXPECT_EQ(two_byte.at(0).key.cp.value(), static_cast<uint32_t>(0xE9));
}

TEST(TuiInputParserTest, SgrMouseButtonsModifiersAndMoveRelease) {
    parser_runner wheel_down;
    wheel_down.feed_string("\033[<65;3;4M");
    ASSERT_EQ(wheel_down.size(), 1U);
    EXPECT_EQ(wheel_down.at(0).mouse.action, mouse_action::wheel);
    EXPECT_EQ(wheel_down.at(0).mouse.button, mouse_button::wheeldown);
    EXPECT_EQ(wheel_down.at(0).mouse.x, 2);
    EXPECT_EQ(wheel_down.at(0).mouse.y, 3);

    parser_runner wheel_other;
    wheel_other.feed_string("\033[<66;3;4M");
    ASSERT_EQ(wheel_other.size(), 1U);
    EXPECT_EQ(wheel_other.at(0).mouse.button, mouse_button::none);

    parser_runner press_middle;
    press_middle.feed_string("\033[<1;2;2M");
    ASSERT_EQ(press_middle.size(), 1U);
    EXPECT_EQ(press_middle.at(0).mouse.action, mouse_action::press);
    EXPECT_EQ(press_middle.at(0).mouse.button, mouse_button::middle);

    parser_runner press_right;
    press_right.feed_string("\033[<2;2;2M");
    ASSERT_EQ(press_right.size(), 1U);
    EXPECT_EQ(press_right.at(0).mouse.button, mouse_button::right);

    parser_runner press_other;
    press_other.feed_string("\033[<3;2;2M");
    ASSERT_EQ(press_other.size(), 1U);
    EXPECT_EQ(press_other.at(0).mouse.button, mouse_button::none);

    parser_runner release_middle;
    release_middle.feed_string("\033[<1;2;2m");
    ASSERT_EQ(release_middle.size(), 1U);
    EXPECT_EQ(release_middle.at(0).mouse.action, mouse_action::release);
    EXPECT_EQ(release_middle.at(0).mouse.button, mouse_button::middle);

    parser_runner release_right;
    release_right.feed_string("\033[<2;2;2m");
    ASSERT_EQ(release_right.size(), 1U);
    EXPECT_EQ(release_right.at(0).mouse.button, mouse_button::right);

    parser_runner release_other;
    release_other.feed_string("\033[<3;2;2m");
    ASSERT_EQ(release_other.size(), 1U);
    EXPECT_EQ(release_other.at(0).mouse.button, mouse_button::none);

    parser_runner move_middle;
    move_middle.feed_string("\033[<33;2;2M");
    ASSERT_EQ(move_middle.size(), 1U);
    EXPECT_EQ(move_middle.at(0).mouse.action, mouse_action::move);
    EXPECT_EQ(move_middle.at(0).mouse.button, mouse_button::middle);

    parser_runner move_right;
    move_right.feed_string("\033[<34;2;2M");
    ASSERT_EQ(move_right.size(), 1U);
    EXPECT_EQ(move_right.at(0).mouse.button, mouse_button::right);

    parser_runner move_other;
    move_other.feed_string("\033[<35;2;2M");
    ASSERT_EQ(move_other.size(), 1U);
    EXPECT_EQ(move_other.at(0).mouse.button, mouse_button::none);

    parser_runner move_left;
    move_left.feed_string("\033[<32;2;2M");
    ASSERT_EQ(move_left.size(), 1U);
    EXPECT_EQ(move_left.at(0).mouse.action, mouse_action::move);
    EXPECT_EQ(move_left.at(0).mouse.button, mouse_button::left);

    parser_runner modifiers;
    modifiers.feed_string("\033[<28;2;2M");
    ASSERT_EQ(modifiers.size(), 1U);
    EXPECT_EQ(modifiers.at(0).mouse.mods, key_modifier::shift | key_modifier::alt | key_modifier::ctrl);

    parser_runner short_body;
    short_body.feed_string("\033[<M");
    EXPECT_EQ(short_body.size(), 0U);
}

TEST(TuiInputParserTest, ResetClearsPendingStateAndCsiLengthLimitRecovers) {
    parser_runner runner;
    runner.feed_string("\033[200~abc");
    EXPECT_TRUE(runner.parser.in_paste());
    runner.parser.reset();
    EXPECT_FALSE(runner.parser.in_paste());
    runner.feed_string("z");
    ASSERT_GE(runner.size(), 1U);
    EXPECT_EQ(runner.at(runner.size() - 1).key.cp.value(), static_cast<uint32_t>('z'));

    parser_runner long_csi;
    string sequence("\033[");
    for (int i = 0; i < 40; ++i) {
        sequence += "1";
    }
    long_csi.feed_string(sequence.view());
    ASSERT_GE(long_csi.size(), 1U);
    long_csi.feed_string("q");
    ASSERT_GE(long_csi.size(), 2U);
    EXPECT_EQ(long_csi.at(long_csi.size() - 1).key.cp.value(), static_cast<uint32_t>('q'));

    parser_runner esc_then_csi;
    esc_then_csi.feed_bytes("\x1b[\x1b[A", 5);
    ASSERT_GE(esc_then_csi.size(), 1U);
    EXPECT_EQ(esc_then_csi.at(esc_then_csi.size() - 1).key.key, key_event::type::up);
}
