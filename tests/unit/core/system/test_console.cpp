#include <NeForce/core/system/console.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SysConsoleClipboardTest, ParsesBelTerminatedResponse) {
    size_t consumed = 0;
    const string text = sys_console::parse_clipboard_response("\033]52;c;aGVsbG8=\a"_sv, &consumed);
    EXPECT_EQ(text, "hello"_sv);
    EXPECT_EQ(consumed, 16U);
}

TEST(SysConsoleClipboardTest, ParsesStringTerminatedResponse) {
    size_t consumed = 0;
    const string text = sys_console::parse_clipboard_response("\033]52;c;aGVsbG8=\033\\"_sv, &consumed);
    EXPECT_EQ(text, "hello"_sv);
    EXPECT_EQ(consumed, 17U);
}

TEST(SysConsoleClipboardTest, ParsesNonPrimarySelection) {
    const string text = sys_console::parse_clipboard_response("\033]52;p;c2VsZWN0aW9u\a"_sv);
    EXPECT_EQ(text, "selection"_sv);
}

TEST(SysConsoleClipboardTest, RejectsRefusalAndIncompleteInput) {
    size_t consumed = 7;
    EXPECT_TRUE(sys_console::parse_clipboard_response("\033]52;c;?\a"_sv, &consumed).empty());
    EXPECT_EQ(consumed, 9U);

    consumed = 7;
    EXPECT_TRUE(sys_console::parse_clipboard_response("\033]52;c;aGVs"_sv, &consumed).empty());
    EXPECT_EQ(consumed, 0U);

    consumed = 7;
    EXPECT_TRUE(sys_console::parse_clipboard_response("plain text"_sv, &consumed).empty());
    EXPECT_EQ(consumed, 0U);
}
