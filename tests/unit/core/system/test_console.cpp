#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/system/environment.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <fcntl.h>
#    include <unistd.h>
#endif
using namespace neforce;

namespace {
#ifdef NEFORCE_PLATFORM_POSIX
    class console_capture {
    private:
        int saved_out_ = -1;
        int saved_err_ = -1;
        int read_fd_ = -1;
        bool active_ = false;
        string data_;

    public:
        console_capture() {
            int fds[2] = {-1, -1};
            if (::pipe(fds) != 0) {
                return;
            }
            read_fd_ = fds[0];
            saved_out_ = ::dup(STDOUT_FILENO);
            saved_err_ = ::dup(STDERR_FILENO);
            if (saved_out_ < 0 || saved_err_ < 0) {
                ::close(fds[0]);
                ::close(fds[1]);
                read_fd_ = -1;
                if (saved_out_ >= 0) {
                    ::close(saved_out_);
                }
                if (saved_err_ >= 0) {
                    ::close(saved_err_);
                }
                return;
            }
            (void) ::dup2(fds[1], STDOUT_FILENO);
            (void) ::dup2(fds[1], STDERR_FILENO);
            ::close(fds[1]);
            const int flags = ::fcntl(read_fd_, F_GETFL, 0);
            (void) ::fcntl(read_fd_, F_SETFL, flags | O_NONBLOCK);
            active_ = true;
        }

        ~console_capture() { (void) finish(); }

        string finish() {
            if (!active_) {
                return data_;
            }
            (void) ::dup2(saved_out_, STDOUT_FILENO);
            (void) ::dup2(saved_err_, STDERR_FILENO);
            ::close(saved_out_);
            ::close(saved_err_);
            saved_out_ = -1;
            saved_err_ = -1;
            char buffer[512];
            for (;;) {
                const ssize_t n = ::read(read_fd_, buffer, sizeof(buffer));
                if (n > 0) {
                    data_.append(buffer, static_cast<size_t>(n));
                    continue;
                }
                break;
            }
            ::close(read_fd_);
            read_fd_ = -1;
            active_ = false;
            return data_;
        }
    };
#else
    class console_capture {
    public:
        string finish() { return {}; }
    };
#endif

    class env_guard {
    private:
        string name_;
        bool existed_ = false;
        string value_;

    public:
        explicit env_guard(const string& name) :
        name_(name) {
            existed_ = environment::exists(name_);
            if (existed_) {
                value_ = environment::get(name_);
            }
        }

        ~env_guard() {
            if (existed_) {
                environment::set(name_, value_);
            } else {
                environment::unset(name_);
            }
        }
    };
} // namespace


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

TEST(SysConsoleClipboardTest, CoversEmptyPayloadMissingSeparatorAndIncompleteTerminator) {
    size_t consumed = 7;
    EXPECT_TRUE(sys_console::parse_clipboard_response("\033]52;c;\a"_sv, &consumed).empty());
    EXPECT_EQ(consumed, 8U);

    consumed = 7;
    EXPECT_TRUE(sys_console::parse_clipboard_response("\033]52;c\a"_sv, &consumed).empty());
    EXPECT_EQ(consumed, 0U);

    consumed = 7;
    EXPECT_TRUE(sys_console::parse_clipboard_response("\033]5"_sv, &consumed).empty());
    EXPECT_EQ(consumed, 0U);

    consumed = 7;
    EXPECT_TRUE(sys_console::parse_clipboard_response("\033]52;c;aGVsbG8=\033"_sv, &consumed).empty());
    EXPECT_EQ(consumed, 0U);

    EXPECT_TRUE(sys_console::parse_clipboard_response("\033]52;c;\a"_sv).empty());
    const string text = sys_console::parse_clipboard_response("\033]52;c;YQ==\a"_sv);
    EXPECT_EQ(text, "a"_sv);
}

TEST(SysConsoleOutputTest, StreamsUncoloredAndColoredText) {
#ifdef NEFORCE_PLATFORM_POSIX
    auto& device = sys_console::instance();
    console_capture capture;
    device.print_string(string("AAA"));
    device.print_string(string_view("BBB"));
    device.print_string("CCC");
    device.println();
    device.print("P", 1);
    device.println("L", 2);
    device.printf("{}:{}", 3, 4);
    device.printfln("{}", 5);
    device.eprint("E");
    device.eprint(6);
    device.eprintln();
    device.eprintln("EL", 7);
    device.eprintf("{}", 8);
    device.eprintfln("{}", 9);
    const string plain = capture.finish();
    EXPECT_NE(plain.find("AAABBBCCC\n"), string::npos);
    EXPECT_NE(plain.find("P1L2\n"), string::npos);
    EXPECT_NE(plain.find("3:45\n"), string::npos);
    EXPECT_NE(plain.find("E6\nEL7\n89\n"), string::npos);

    console_capture color_capture;
    const color sample(10, 20, 30);
    const string basic_code = to_string(sample.to_ansi_basic(false));
    const string background_code = to_string(sample.to_ansi_basic(true));
    const string ansi256_code = to_string(sample.to_ansi_256());
    device.set_color(sample, true);
    device.set_color(sample, false);
    device.set_background_color(sample, true);
    device.set_background_color(sample, false);
    device.set_color(integer32{31});
    device.reset_color();
    device.set_bold(true);
    device.set_bold(false);
    device.set_underline(true);
    device.set_underline(false);
    device.set_blink(true);
    device.set_blink(false);
    device.set_reverse(true);
    device.set_reverse(false);
    device.reset_text_attributes();
    device.printc(color(10, 20, 30), "X");
    device.printcf(color(10, 20, 30), "{}", 1);
    device.printcln(color(10, 20, 30), "Y");
    device.printcfln(color(10, 20, 30), "{}", 2);
    const string colored = color_capture.finish();
    const string expected_prefix = "\033[38;5;" + ansi256_code + "m" + "\033[" + basic_code + "m" + "\033[48;5;" +
                                   ansi256_code + "m" + "\033[" + background_code + "m" + "\033[31m" + "\033[39;49m" +
                                   "\033[1m\033[22m\033[4m\033[24m\033[5m\033[25m\033[7m\033[27m\033[0m";
    EXPECT_NE(colored.find(expected_prefix), string::npos);
    EXPECT_NE(colored.find("X\033[0m"), string::npos);
    EXPECT_NE(colored.find("Y\033[0m\n"), string::npos);
    EXPECT_NE(colored.find("2\033[0m\n"), string::npos);
#else
    GTEST_SKIP() << "output capture requires POSIX file descriptors";
#endif
}

TEST(SysConsoleOutputTest, EmitsControlSequencesAndTracksToggleState) {
#ifdef NEFORCE_PLATFORM_POSIX
    auto& device = sys_console::instance();
    console_capture capture;
    device.clear();
    device.set_cursor_position(3, 4);
    device.save_cursor_position();
    device.restore_cursor_position();
    device.hide_cursor(true);
    device.hide_cursor(false);
    device.set_scroll_region(2, 8);
    device.reset_scroll_region();
    device.set_window_title("title");
    device.copy_to_clipboard("hello");
    device.request_clipboard();
    device.enable_alternate_screen_buffer(true);
    device.enable_alternate_screen_buffer(true);
    device.enable_alternate_screen_buffer(false);
    device.enable_alternate_screen_buffer(false);
    device.enable_mouse(true);
    const bool mouse_enabled = device.is_mouse_enabled();
    device.enable_mouse(true);
    device.enable_mouse(false);
    const bool mouse_disabled = !device.is_mouse_enabled();
    device.enable_bracketed_paste(true);
    const bool paste_enabled = device.is_bracketed_paste_enabled();
    device.enable_bracketed_paste(true);
    device.enable_bracketed_paste(false);
    const bool paste_disabled = !device.is_bracketed_paste_enabled();
    device.set_output_utf8();
    device.enable_virtual_terminal_processing(true);
    device.enable_virtual_terminal_processing(false);
    device.progress_bar(50.0, 4, false);
    device.progress_bar(-5.0, 4, true);
    device.progress_bar(150.0, 4, true);
    device.progress_bar(0.5, 0, false);
    device.flush();
    const string out = capture.finish();
    EXPECT_TRUE(mouse_enabled);
    EXPECT_TRUE(mouse_disabled);
    EXPECT_TRUE(paste_enabled);
    EXPECT_TRUE(paste_disabled);
    EXPECT_NE(out.find("\033[2J\033[1;1H"), string::npos);
    EXPECT_NE(out.find("\033[3;4H"), string::npos);
    EXPECT_NE(out.find("\033[s\033[u"), string::npos);
    EXPECT_NE(out.find("\033[?25l\033[?25h"), string::npos);
    EXPECT_NE(out.find("\033[2;8r\033[r"), string::npos);
    EXPECT_NE(out.find("\033]0;title\033\\"), string::npos);
    EXPECT_NE(out.find("\033]52;c;aGVsbG8=\a"), string::npos);
    EXPECT_NE(out.find("\033]52;c;?\a"), string::npos);
    EXPECT_NE(out.find("\033[?1049h\033[?1049l"), string::npos);
    EXPECT_NE(out.find("\033[?1000h\033[?1003h\033[?1006h"), string::npos);
    EXPECT_NE(out.find("\033[?1006l\033[?1003l\033[?1000l"), string::npos);
    EXPECT_NE(out.find("\033[?2004h"), string::npos);
    EXPECT_NE(out.find("\033[?2004l"), string::npos);
    EXPECT_NE(out.find("\r[##  ]"), string::npos);
    EXPECT_NE(out.find("\r[    ] 0%"), string::npos);
    EXPECT_NE(out.find("\r[####] 100%"), string::npos);
    EXPECT_NE(out.find("\r[]"), string::npos);
#else
    GTEST_SKIP() << "output capture requires POSIX file descriptors";
#endif
}

TEST(SysConsoleOutputTest, TypewriterNotificationAndFadeEffects) {
#ifdef NEFORCE_PLATFORM_POSIX
    auto& device = sys_console::instance();
    console_capture capture;
    device.typewriter_print("ab", milliseconds(0));
    device.typewriter_println("cd", milliseconds(0));
    device.notification("notice", milliseconds(0), false);
    device.fade_in("in", milliseconds(0));
    device.fade_out("out", milliseconds(0));
    device.fade_in_out("both", milliseconds(0), milliseconds(0), milliseconds(0));
    device.flash_screen();
    const string out = capture.finish();
    EXPECT_NE(out.find("abcd\n"), string::npos);
    EXPECT_NE(out.find("\n[NOTIFICATION] notice\n"), string::npos);
    EXPECT_NE(out.find("inout"), string::npos);
    EXPECT_NE(out.find("both"), string::npos);
#else
    GTEST_SKIP() << "output capture requires POSIX file descriptors";
#endif
}

TEST(SysConsoleEnvironmentTest, QueriesTerminalCapabilitiesFromEnvironment) {
    env_guard term("TERM");
    env_guard lang("LANG");
    env_guard lc_all("LC_ALL");
    env_guard lc_ctype("LC_CTYPE");
    env_guard colorterm("COLORTERM");
    env_guard columns("COLUMNS");
    env_guard lines("LINES");
    auto& device = sys_console::instance();

#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(sys_console::console_type(), "windows_console");
#else
    environment::unset("TERM");
    EXPECT_EQ(sys_console::console_type(), "unknown");
    environment::set("TERM", "xterm-256color");
    EXPECT_EQ(sys_console::console_type(), "xterm-256color");
    const bool interactive = device.is_interactive();
    EXPECT_EQ(device.supports_colors(), interactive);
    if (!interactive) {
        EXPECT_FALSE(device.supports_colors());
        EXPECT_FALSE(device.supports_truecolor());
        EXPECT_FALSE(device.supports_256_color());
    }
    environment::set("COLORTERM", "truecolor");
    if (device.supports_colors()) {
        EXPECT_TRUE(device.supports_truecolor());
        EXPECT_TRUE(device.supports_256_color());
    }
    environment::set("TERM", "screen");
    if (device.supports_colors()) {
        EXPECT_FALSE(device.supports_256_color());
    }
    environment::set("TERM", "");
    EXPECT_FALSE(device.supports_colors());
    environment::unset("TERM");
    EXPECT_FALSE(device.supports_colors());
#endif

#ifndef NEFORCE_PLATFORM_WINDOWS
    environment::unset("LANG");
    environment::unset("LC_ALL");
    environment::unset("LC_CTYPE");
    EXPECT_FALSE(device.supports_unicode());
    environment::set("LANG", "zh_CN.UTF-8");
    EXPECT_TRUE(device.supports_unicode());
    environment::set("LC_ALL", "C");
    EXPECT_FALSE(device.supports_unicode());
    environment::set("LC_CTYPE", "en_US.utf8");
    EXPECT_TRUE(device.supports_unicode());
    environment::set("LC_CTYPE", "C");
    environment::set("LC_ALL", "UTF-8");
    EXPECT_FALSE(device.supports_unicode());
    environment::set("LC_CTYPE", "");
    EXPECT_TRUE(device.supports_unicode());
#else
    (void) device.supports_unicode();
#endif

    if (!device.is_interactive()) {
        environment::set("COLUMNS", "123");
        environment::set("LINES", "45");
        const auto size = device.get_console_size();
        EXPECT_GT(size.width, 0);
        EXPECT_GT(size.height, 0);
        environment::unset("COLUMNS");
        environment::unset("LINES");
        const auto fallback = device.get_console_size();
        EXPECT_GT(fallback.width, 0);
        EXPECT_GT(fallback.height, 0);
    }
    (void) device.is_terminal_resized();
    EXPECT_FALSE(device.is_terminal_resized());
#ifdef NEFORCE_PLATFORM_WINDOWS
    (void) device.read_clipboard(0);
#else
    console_capture clipboard_capture;
    const bool clipboard_empty = device.read_clipboard(0).empty();
    (void) clipboard_capture.finish();
    EXPECT_TRUE(clipboard_empty);
#endif
}
