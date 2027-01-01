#include <NeForce/core/string/string.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <helper/io_interposition.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <cerrno>
#    include <fcntl.h>
#    include <unistd.h>
#endif
#ifdef NEFORCE_PLATFORM_LINUX
#    include <dlfcn.h>
#    include <stdarg.h>
#    include <sys/ioctl.h>
#    include <termios.h>
#endif
using namespace neforce;

#ifdef NEFORCE_PLATFORM_LINUX
static bool fake_tty_active = false;
static bool fake_tty_tcgetattr_fail = false;
static bool fake_tty_tcsetattr_fail = false;
static bool fake_io_active = false;
static int fake_io_read_fd = -1;
static int fake_io_read_errno = 0;
static int fake_io_read_remaining = 0;
static int fake_io_write_fd = -1;
static int fake_io_write_errno = 0;
static int fake_io_write_remaining = 0;
static bool fake_ioctl_active = false;
static unsigned short fake_ioctl_cols = 0;
static unsigned short fake_ioctl_rows = 0;

extern "C" __attribute__((visibility("default"))) int isatty(const int file_descriptor) noexcept {
    static auto real_isatty = reinterpret_cast<int (*)(int)>(::dlsym(RTLD_NEXT, "isatty"));
    if (fake_tty_active) {
        (void) file_descriptor;
        return 1;
    }
    if (real_isatty == nullptr) {
        return 0;
    }
    return real_isatty(file_descriptor);
}

extern "C" __attribute__((visibility("default"))) int tcgetattr(const int file_descriptor,
                                                                struct termios* attributes) noexcept {
    static auto real_tcgetattr = reinterpret_cast<int (*)(int, struct termios*)>(::dlsym(RTLD_NEXT, "tcgetattr"));
    if (fake_tty_active) {
        (void) file_descriptor;
        if (fake_tty_tcgetattr_fail) {
            return -1;
        }
        if (attributes != nullptr) {
            *attributes = ::termios{};
        }
        return 0;
    }
    if (real_tcgetattr == nullptr) {
        return -1;
    }
    return real_tcgetattr(file_descriptor, attributes);
}

extern "C" __attribute__((visibility("default"))) int tcsetattr(const int file_descriptor, const int actions,
                                                                const struct termios* attributes) noexcept {
    static auto real_tcsetattr =
            reinterpret_cast<int (*)(int, int, const struct termios*)>(::dlsym(RTLD_NEXT, "tcsetattr"));
    if (fake_tty_active) {
        (void) file_descriptor;
        (void) actions;
        (void) attributes;
        if (fake_tty_tcsetattr_fail) {
            return -1;
        }
        return 0;
    }
    if (real_tcsetattr == nullptr) {
        return -1;
    }
    return real_tcsetattr(file_descriptor, actions, attributes);
}

extern "C" __attribute__((visibility("default"))) int tcflush(const int file_descriptor,
                                                              const int queue_selector) noexcept {
    static auto real_tcflush = reinterpret_cast<int (*)(int, int)>(::dlsym(RTLD_NEXT, "tcflush"));
    if (fake_tty_active) {
        (void) file_descriptor;
        (void) queue_selector;
        return 0;
    }
    if (real_tcflush == nullptr) {
        return -1;
    }
    return real_tcflush(file_descriptor, queue_selector);
}

extern "C" __attribute__((visibility("default"))) int ioctl(const int file_descriptor, const unsigned long request,
                                                            ...) noexcept {
    static auto real_ioctl = reinterpret_cast<int (*)(int, unsigned long, ...)>(::dlsym(RTLD_NEXT, "ioctl"));
    va_list args;
    va_start(args, request);
    if (fake_ioctl_active && request == TIOCGWINSZ) {
        auto* window = va_arg(args, struct winsize*);
        va_end(args);
        if (window == nullptr) {
            return -1;
        }
        window->ws_col = fake_ioctl_cols;
        window->ws_row = fake_ioctl_rows;
        window->ws_xpixel = 0;
        window->ws_ypixel = 0;
        return 0;
    }
    void* argument = va_arg(args, void*);
    va_end(args);
    if (real_ioctl == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    return real_ioctl(file_descriptor, request, argument);
}

extern "C" __attribute__((visibility("default"))) ssize_t read(const int file_descriptor, void* buffer,
                                                               const size_t count) {
    if (test::io_hooks().read_hook != nullptr) {
        int error = 0;
        const ssize_t hooked = test::io_hooks().read_hook(file_descriptor, buffer, count, error);
        if (hooked != -2) {
            errno = error;
            return hooked;
        }
    }
    static auto real_read = reinterpret_cast<ssize_t (*)(int, void*, size_t)>(::dlsym(RTLD_NEXT, "read"));
    if (fake_io_active && file_descriptor == fake_io_read_fd && fake_io_read_remaining > 0) {
        --fake_io_read_remaining;
        errno = fake_io_read_errno;
        return -1;
    }
    if (real_read == nullptr) {
        return -1;
    }
    return real_read(file_descriptor, buffer, count);
}

extern "C" __attribute__((visibility("default"))) ssize_t write(const int file_descriptor, const void* buffer,
                                                                const size_t count) {
    static auto real_write = reinterpret_cast<ssize_t (*)(int, const void*, size_t)>(::dlsym(RTLD_NEXT, "write"));
    if (fake_io_active && file_descriptor == fake_io_write_fd && fake_io_write_remaining > 0) {
        --fake_io_write_remaining;
        errno = fake_io_write_errno;
        return -1;
    }
    if (real_write == nullptr) {
        return -1;
    }
    return real_write(file_descriptor, buffer, count);
}
#endif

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
    device.set_color(31);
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

TEST(SysConsoleClipboardTest, IgnoresTerminatorOutsideView) {
    const string terminated = "\033]52;c;aGVsbG8=\a";
    const string_view without_bell(terminated.data(), terminated.size() - 1);
    size_t consumed = 7;
    EXPECT_TRUE(sys_console::parse_clipboard_response(without_bell, &consumed).empty());
    EXPECT_EQ(consumed, 0U);

    const string completed = "\033]52;c;aGVsbG8=\033\\";
    const string_view without_backslash(completed.data(), completed.size() - 1);
    consumed = 7;
    EXPECT_TRUE(sys_console::parse_clipboard_response(without_backslash, &consumed).empty());
    EXPECT_EQ(consumed, 0U);
}

#ifdef NEFORCE_PLATFORM_POSIX

namespace {
    void write_all(const int descriptor, const string_view data) {
        size_t offset = 0;
        while (offset < data.size()) {
            const ssize_t written = ::write(descriptor, data.data() + offset, data.size() - offset);
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (written == 0) {
                break;
            }
            offset += static_cast<size_t>(written);
        }
    }

    class console_stdin {
    private:
        int saved_in_ = -1;
        int write_fd_ = -1;

    public:
        console_stdin() = default;

        explicit console_stdin(const string_view data) { (void) open(data, false); }

        console_stdin(const console_stdin&) = delete;
        console_stdin& operator=(const console_stdin&) = delete;

        ~console_stdin() { restore(); }

        bool open(const string_view data, const bool keep_write_open) {
            int descriptors[2] = {-1, -1};
            if (::pipe(descriptors) != 0) {
                return false;
            }
            saved_in_ = ::dup(STDIN_FILENO);
            if (saved_in_ < 0) {
                ::close(descriptors[0]);
                ::close(descriptors[1]);
                return false;
            }
            (void) ::dup2(descriptors[0], STDIN_FILENO);
            ::close(descriptors[0]);
            write_fd_ = descriptors[1];
            write_all(write_fd_, data);
            if (!keep_write_open) {
                ::close(write_fd_);
                write_fd_ = -1;
            }
            return true;
        }

        int write_end() const noexcept { return write_fd_; }

        void close_write() {
            if (write_fd_ >= 0) {
                ::close(write_fd_);
                write_fd_ = -1;
            }
        }

        void set_nonblocking() const {
            const int current = ::fcntl(STDIN_FILENO, F_GETFL, 0);
            if (current >= 0) {
                (void) ::fcntl(STDIN_FILENO, F_SETFL, current | O_NONBLOCK);
            }
        }

        void restore() {
            if (saved_in_ >= 0) {
                (void) ::dup2(saved_in_, STDIN_FILENO);
                ::close(saved_in_);
                saved_in_ = -1;
            }
            close_write();
        }

        string finish() {
            restore();
            return {};
        }
    };
} // namespace

#    ifdef NEFORCE_PLATFORM_LINUX

namespace {
    class fake_tty {
    private:
        bool previous_;

    public:
        fake_tty() :
        previous_(fake_tty_active) {
            fake_tty_active = true;
        }

        ~fake_tty() { fake_tty_active = previous_; }

        fake_tty(const fake_tty&) = delete;
        fake_tty& operator=(const fake_tty&) = delete;
    };

    class fake_console_window {
    public:
        fake_console_window(const unsigned short columns, const unsigned short rows) {
            fake_ioctl_active = true;
            fake_ioctl_cols = columns;
            fake_ioctl_rows = rows;
        }

        ~fake_console_window() {
            fake_ioctl_active = false;
            fake_ioctl_cols = 0;
            fake_ioctl_rows = 0;
        }

        fake_console_window(const fake_console_window&) = delete;
        fake_console_window& operator=(const fake_console_window&) = delete;
    };

    class fake_io_read_fault {
    public:
        fake_io_read_fault(const int file_descriptor, const int error_code, const int count) {
            fake_io_active = true;
            fake_io_read_fd = file_descriptor;
            fake_io_read_errno = error_code;
            fake_io_read_remaining = count;
        }

        ~fake_io_read_fault() {
            fake_io_read_remaining = 0;
            fake_io_read_fd = -1;
            fake_io_active = false;
        }

        fake_io_read_fault(const fake_io_read_fault&) = delete;
        fake_io_read_fault& operator=(const fake_io_read_fault&) = delete;
    };

    class fake_io_write_fault {
    public:
        fake_io_write_fault(const int file_descriptor, const int error_code, const int count) {
            fake_io_active = true;
            fake_io_write_fd = file_descriptor;
            fake_io_write_errno = error_code;
            fake_io_write_remaining = count;
        }

        ~fake_io_write_fault() {
            fake_io_write_remaining = 0;
            fake_io_write_fd = -1;
            fake_io_active = false;
        }

        fake_io_write_fault(const fake_io_write_fault&) = delete;
        fake_io_write_fault& operator=(const fake_io_write_fault&) = delete;
    };

    class fake_tty_termios_fault {
    private:
        bool getattr_previous_;
        bool setattr_previous_;

    public:
        fake_tty_termios_fault(const bool getattr_fail, const bool setattr_fail) :
        getattr_previous_(fake_tty_tcgetattr_fail),
        setattr_previous_(fake_tty_tcsetattr_fail) {
            fake_tty_tcgetattr_fail = getattr_fail;
            fake_tty_tcsetattr_fail = setattr_fail;
        }

        ~fake_tty_termios_fault() {
            fake_tty_tcgetattr_fail = getattr_previous_;
            fake_tty_tcsetattr_fail = setattr_previous_;
        }

        fake_tty_termios_fault(const fake_tty_termios_fault&) = delete;
        fake_tty_termios_fault& operator=(const fake_tty_termios_fault&) = delete;
    };
} // namespace

#    endif

TEST(SysConsoleOutputTest, EmptyStringsEmitNoBytes) {
    auto& device = sys_console::instance();
    console_capture capture;
    device.print_string(string{});
    device.print_string(string_view{});
    device.print_string("");
    device.print_error(string{});
    device.print_error(string_view{});
    device.print_error("");
    const string out = capture.finish();
    EXPECT_TRUE(out.empty());
}

TEST(SysConsoleOutputTest, ProgressBarBoundaries) {
    auto& device = sys_console::instance();
    {
        console_capture capture;
        device.progress_bar(1.0, 4, true);
        const string out = capture.finish();
        EXPECT_NE(out.find("[####] 100%"), string::npos);
    }
    {
        console_capture capture;
        device.progress_bar(100.0, 4, true);
        device.progress_bar(0.0, 4, true);
        device.progress_bar(0.5, 4, true, '=', '-');
        device.progress_bar(50.0, 0, true);
        const string out = capture.finish();
        EXPECT_NE(out.find("[####] 100%"), string::npos);
        EXPECT_NE(out.find("[    ] 0%"), string::npos);
        EXPECT_NE(out.find("[==--] 50%"), string::npos);
        EXPECT_NE(out.find("[] 50%"), string::npos);
    }
}

TEST(SysConsoleOutputTest, NotificationZeroDurationOmitsClearSequence) {
    auto& device = sys_console::instance();
    console_capture capture;
    device.notification("notice", milliseconds(0), false);
    const string out = capture.finish();
    EXPECT_NE(out.find("[NOTIFICATION] notice"), string::npos);
    EXPECT_EQ(out.find("\033[2K"), string::npos);
}

TEST(SysConsoleEnvironmentTest, ConsoleSizeUsesEnvironmentFallback) {
    auto& device = sys_console::instance();
    if (device.is_interactive()) {
        GTEST_SKIP() << "console size is queried from the active terminal";
    }
    env_guard columns("COLUMNS");
    env_guard lines("LINES");
    environment::unset("COLUMNS");
    environment::unset("LINES");
    auto size = device.get_console_size();
    EXPECT_EQ(size.width, 80);
    EXPECT_EQ(size.height, 24);
    environment::set("COLUMNS", "120");
    environment::set("LINES", "40");
    size = device.get_console_size();
    EXPECT_EQ(size.width, 120);
    EXPECT_EQ(size.height, 40);
    environment::unset("LINES");
    size = device.get_console_size();
    EXPECT_EQ(size.width, 80);
    EXPECT_EQ(size.height, 24);
    environment::set("LINES", "40");
    environment::unset("COLUMNS");
    size = device.get_console_size();
    EXPECT_EQ(size.width, 80);
    EXPECT_EQ(size.height, 24);
    environment::set("COLUMNS", "100");
    environment::set("LINES", "50");
    static_cast<void>(device.is_terminal_resized());
    environment::set("COLUMNS", "140");
    environment::set("LINES", "60");
    EXPECT_TRUE(device.is_terminal_resized());
    EXPECT_FALSE(device.is_terminal_resized());
}

TEST(SysConsoleInputTest, NonInteractivePasswordReadsLineWithoutPrompt) {
    auto& device = sys_console::instance();
    console_capture capture;
    console_stdin input("secret\n"_sv);
    const string value = device.password("Prompt: ");
    const string out = capture.finish();
    EXPECT_EQ(value, "secret");
    EXPECT_TRUE(out.empty());
}

TEST(SysConsoleClipboardTest, NonInteractiveReadReturnsEmpty) {
    auto& device = sys_console::instance();
    console_stdin input("\033]52;c;aGVsbG8=\a"_sv);
    EXPECT_TRUE(device.read_clipboard(50).empty());
}

#    ifdef NEFORCE_PLATFORM_LINUX

TEST(SysConsoleInputTest, RedirectedInputReadsLinesAndTokens) {
    auto& device = sys_console::instance();
    fake_tty tty;
    {
        console_stdin input("first\r\nsecond word extra\n"_sv);
        EXPECT_EQ(device.readln(), "first");
        EXPECT_EQ(device.readln(), "second word extra");
    }
    {
        console_stdin input("  alpha beta\n  gamma\n"_sv);
        EXPECT_EQ(device.read(), "alpha");
        EXPECT_EQ(device.read(), "beta");
        EXPECT_EQ(device.read(), "gamma");
    }
}

TEST(SysConsoleInputTest, RedirectedInputEndOfStreamReportsEnd) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_stdin input(string_view{});
    EXPECT_TRUE(device.readln().empty());
    errno = EINTR;
    EXPECT_TRUE(device.read().empty());
    errno = EINTR;
    EXPECT_EQ(device.read_char(), '\0');
    errno = EINTR;
    EXPECT_EQ(device.getch(), -1);
    errno = EINTR;
    EXPECT_FALSE(device.kbhit());
}

TEST(SysConsoleInputTest, RedirectedInputCharacters) {
    auto& device = sys_console::instance();
    fake_tty tty;
    {
        console_stdin input("\rQ"_sv);
        EXPECT_EQ(device.read_char(), '\n');
        EXPECT_EQ(device.read_char(), 'Q');
        EXPECT_EQ(device.read_char(), '\0');
    }
    {
        console_stdin input("Z"_sv);
        EXPECT_EQ(device.getch(), 'Z');
        EXPECT_EQ(device.getch(), -1);
    }
    {
        console_stdin input("K"_sv);
        EXPECT_TRUE(device.kbhit());
        EXPECT_TRUE(device.kbhit());
        EXPECT_EQ(device.getch(), 'K');
        EXPECT_EQ(device.getch(), -1);
    }
}

TEST(SysConsoleInputTest, IgnoreDiscardsOneLine) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_stdin input("drop me\nkeep\n"_sv);
    device.ignore();
    EXPECT_EQ(device.readln(), "keep");
}

TEST(SysConsoleInputTest, PauseAndConfirmationUseConsoleInput) {
    auto& device = sys_console::instance();
    fake_tty tty;
    {
        console_capture capture;
        console_stdin input("x\ny"_sv);
        EXPECT_TRUE(device.confirmation("Confirm: ", 'y', 'n'));
        const string out = capture.finish();
        EXPECT_NE(out.find("Confirm: "), string::npos);
        EXPECT_NE(out.find("Please enter 'y' or 'n'."), string::npos);
    }
    {
        console_capture capture;
        console_stdin input("q"_sv);
        device.pause("Pause: ");
        const string out = capture.finish();
        EXPECT_NE(out.find("Pause: "), string::npos);
    }
}

TEST(SysConsoleInputTest, QueryCursorPositionParsesResponseAndRejectsMalformed) {
    auto& device = sys_console::instance();
    fake_tty tty;
    {
        console_capture capture;
        console_stdin input("\033[10;20R"_sv);
        const auto position = device.query_cursor_position();
        const string out = capture.finish();
        EXPECT_EQ(position.width, 20);
        EXPECT_EQ(position.height, 10);
        EXPECT_NE(out.find("\033[6n"), string::npos);
    }
    {
        console_capture capture;
        console_stdin input("xyzR"_sv);
        const auto position = device.query_cursor_position();
        static_cast<void>(capture.finish());
        EXPECT_EQ(position.width, 0);
        EXPECT_EQ(position.height, 0);
    }
    {
        console_capture capture;
        console_stdin input("a;bR"_sv);
        const auto position = device.query_cursor_position();
        static_cast<void>(capture.finish());
        EXPECT_EQ(position.width, 0);
        EXPECT_EQ(position.height, 0);
    }
}

TEST(SysConsoleOutputTest, FadeZeroDurationWithColorSupportPrintsOnlyText) {
    auto& device = sys_console::instance();
    env_guard term("TERM");
    environment::set("TERM", "xterm-256color");
    fake_tty tty;
    console_capture capture;
    device.fade_in("t", milliseconds(0));
    const string out = capture.finish();
    EXPECT_EQ(out, "t");
}

TEST(SysConsoleOutputTest, FadeLoopRunsFinalStep) {
    auto& device = sys_console::instance();
    env_guard term("TERM");
    environment::set("TERM", "xterm-256color");
    fake_tty tty;
    console_capture capture;
    device.fade_in("x", milliseconds(1));
    const string out = capture.finish();
    size_t count = 0;
    for (const char value: out) {
        if (value == 'x') {
            ++count;
        }
    }
    EXPECT_EQ(count, 51U);
}

TEST(SysConsoleOutputTest, FadeOutIncludesInitialAndLoopText) {
    auto& device = sys_console::instance();
    env_guard term("TERM");
    environment::set("TERM", "xterm-256color");
    fake_tty tty;
    console_capture capture;
    device.fade_out("y", milliseconds(1));
    const string out = capture.finish();
    size_t count = 0;
    for (const char value: out) {
        if (value == 'y') {
            ++count;
        }
    }
    EXPECT_EQ(count, 52U);
}

TEST(SysConsoleOutputTest, FadeInOutHoldsAndRemovesFrame) {
    auto& device = sys_console::instance();
    env_guard term("TERM");
    environment::set("TERM", "xterm-256color");
    fake_tty tty;
    console_capture capture;
    device.fade_in_out("z", milliseconds(0), milliseconds(1), milliseconds(0));
    const string out = capture.finish();
    size_t count = 0;
    for (const char value: out) {
        if (value == 'z') {
            ++count;
        }
    }
    EXPECT_EQ(count, 2U);
    EXPECT_NE(out.find("\033[s"), string::npos);
    EXPECT_NE(out.find("\r\033[2K"), string::npos);
}

TEST(SysConsoleInputTest, PasswordInteractiveMasksLengthAndBoundaries) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input("a\x7f\n"_sv);
    const string value = device.password("P: ", '*', true);
    const string out = capture.finish();
    EXPECT_TRUE(value.empty());
    EXPECT_NE(out.find("* [1]"), string::npos);
    EXPECT_EQ(out.find(" [0]"), string::npos);
}

TEST(SysConsoleInputTest, PasswordHandlesControlKeysAndInterrupt) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input("ab\x7f c  \x17\x15\x03"_sv);
    EXPECT_THROW(device.password("P: ", '\0', false), console_exception);
    static_cast<void>(capture.finish());
}

TEST(SysConsoleInputTest, PasswordAcceptsSpaceAndTildeCharacters) {
    auto& device = sys_console::instance();
    fake_tty tty;
    {
        console_capture capture;
        console_stdin input(" \n"_sv);
        EXPECT_EQ(device.password("P: ", '*', false), " ");
        static_cast<void>(capture.finish());
    }
    {
        console_capture capture;
        console_stdin input("~\n"_sv);
        EXPECT_EQ(device.password("P: ", '*', false), "~");
        static_cast<void>(capture.finish());
    }
}

TEST(SysConsoleInputTest, PasswordInteractiveEndOfInputReturnsEmpty) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input(string_view{});
    errno = EINTR;
    const string value = device.password("P: ", '*', false);
    static_cast<void>(capture.finish());
    EXPECT_TRUE(value.empty());
}

TEST(SysConsoleClipboardTest, ReadClipboardWaitsForResponseArrival) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input;
    ASSERT_TRUE(input.open(string_view{}, true));
    input.set_nonblocking();
    const int write_fd = input.write_end();
    thread writer([write_fd]() {
        this_thread::sleep_for(milliseconds(30));
        write_all(write_fd, "\033]52;c;aGVsbG8=\a"_sv);
    });
    const string value = device.read_clipboard(600);
    writer.join();
    input.restore();
    static_cast<void>(capture.finish());
    EXPECT_EQ(value, "hello");
}

TEST(SysConsoleClipboardTest, ReadClipboardAccumulatesSplitResponse) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input;
    ASSERT_TRUE(input.open(string_view{}, true));
    write_all(input.write_end(), "\033]52;c;aGVs"_sv);
    input.set_nonblocking();
    const int write_fd = input.write_end();
    thread writer([write_fd]() {
        this_thread::sleep_for(milliseconds(30));
        write_all(write_fd, "bG8=\a"_sv);
    });
    const string value = device.read_clipboard(600);
    writer.join();
    input.restore();
    static_cast<void>(capture.finish());
    EXPECT_EQ(value, "hello");
}

TEST(SysConsoleClipboardTest, ReadClipboardStopsOnEndOfInput) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input(string_view{});
    const auto start = steady_clock::now();
    const string value = device.read_clipboard(600);
    const auto elapsed = steady_clock::now() - start;
    static_cast<void>(capture.finish());
    EXPECT_TRUE(value.empty());
    EXPECT_LT(elapsed, milliseconds(300));
}

TEST(SysConsoleEnvironmentTest, TerminalCapabilitiesWithFakeTty) {
    auto& device = sys_console::instance();
    env_guard term("TERM");
    env_guard colorterm("COLORTERM");
    environment::set("TERM", "xterm-256color");
    environment::set("COLORTERM", "truecolor");
    fake_tty tty;
    EXPECT_TRUE(device.supports_colors());
    EXPECT_TRUE(device.supports_truecolor());
    EXPECT_TRUE(device.supports_256_color());
    EXPECT_TRUE(device.is_interactive());
    environment::unset("COLORTERM");
    EXPECT_FALSE(device.supports_truecolor());
    environment::set("COLORTERM", "24bit");
    EXPECT_TRUE(device.supports_truecolor());
    environment::set("TERM", "screen");
    EXPECT_TRUE(device.supports_colors());
    EXPECT_FALSE(device.supports_256_color());
}

TEST(SysConsoleOutputTest, WriteFaultRetriesOnEintr) {
    auto& device = sys_console::instance();
    {
        console_capture capture;
        {
            fake_io_write_fault fault(STDOUT_FILENO, EINTR, 1);
            device.print_string("retry");
        }
        const string out = capture.finish();
        EXPECT_NE(out.find("retry"), string::npos);
    }
    {
        console_capture capture;
        {
            fake_io_write_fault fault(STDOUT_FILENO, EIO, 1);
            device.print_string("dropped");
        }
        const string out = capture.finish();
        EXPECT_TRUE(out.empty());
    }
    {
        console_capture capture;
        {
            fake_io_write_fault fault(STDERR_FILENO, EINTR, 1);
            device.print_error("retry-err");
        }
        const string out = capture.finish();
        EXPECT_NE(out.find("retry-err"), string::npos);
    }
    {
        console_capture capture;
        {
            fake_io_write_fault fault(STDERR_FILENO, EIO, 1);
            device.print_error("dropped-err");
        }
        const string out = capture.finish();
        EXPECT_TRUE(out.empty());
    }
}

TEST(SysConsoleInputTest, ReadFaultRetriesOnEintr) {
    auto& device = sys_console::instance();
    fake_tty tty;
    {
        console_capture capture;
        {
            console_stdin input("Q"_sv);
            fake_io_read_fault fault(STDIN_FILENO, EINTR, 1);
            EXPECT_EQ(device.read_char(), 'Q');
        }
        static_cast<void>(capture.finish());
    }
    {
        console_stdin input("Q"_sv);
        fake_io_read_fault fault(STDIN_FILENO, EINTR, 1);
        EXPECT_EQ(device.getch(), 'Q');
    }
    {
        console_stdin input("abc "_sv);
        fake_io_read_fault fault(STDIN_FILENO, EINTR, 1);
        EXPECT_EQ(device.read(), "abc");
    }
    {
        console_capture capture;
        console_stdin input("x\n"_sv);
        fake_io_read_fault fault(STDIN_FILENO, EINTR, 1);
        EXPECT_EQ(device.password("P: ", '*', false), "x");
        static_cast<void>(capture.finish());
    }
}

TEST(SysConsoleOutputTest, TypewriterPositiveDelayCoversPunctuationAndSound) {
    auto& device = sys_console::instance();
    {
        const string text = "a.b!c?d,e;f:g h";
        console_capture capture;
        device.typewriter_print(text.view(), milliseconds(1), true);
        const string out = capture.finish();
        EXPECT_EQ(out, text);
    }
    {
        fake_tty tty;
        console_capture capture;
        device.typewriter_print("a .\t\n", milliseconds(1), true);
        const string out = capture.finish();
        EXPECT_NE(out.find('a'), string::npos);
        EXPECT_NE(out.find('\a'), string::npos);
        EXPECT_NE(out.find('\n'), string::npos);
    }
}

TEST(SysConsoleOutputTest, BeepAndNotificationPlaySound) {
    auto& device = sys_console::instance();
    env_guard term("TERM");
    environment::unset("TERM");
    fake_tty tty;
    console_capture capture;
    device.beep();
    device.notification("sound", milliseconds(0), true);
    const string out = capture.finish();
    EXPECT_NE(out.find("\a"), string::npos);
    EXPECT_NE(out.find("[NOTIFICATION] sound"), string::npos);
    EXPECT_TRUE(device.is_interactive());
}

TEST(SysConsoleOutputTest, BeepWithoutTerminalDoesNotThrow) {
    auto& device = sys_console::instance();
    if (device.is_interactive()) {
        GTEST_SKIP() << "a terminal is attached";
    }
    console_capture capture;
    device.beep();
    const string out = capture.finish();
    EXPECT_TRUE(out.empty() || out.find('\a') != string::npos);
}

TEST(SysConsoleOutputTest, NotificationPositiveDurationClearsLine) {
    auto& device = sys_console::instance();
    console_capture capture;
    device.notification("timed", milliseconds(1), false);
    const string out = capture.finish();
    EXPECT_NE(out.find("[NOTIFICATION] timed"), string::npos);
    EXPECT_NE(out.find("\033[2K"), string::npos);
}

TEST(SysConsoleOutputTest, FlashScreenWithFakeTty) {
    auto& device = sys_console::instance();
    env_guard term("TERM");
    environment::unset("TERM");
    fake_tty tty;
    {
        console_capture capture;
        device.flash_screen();
        const string out = capture.finish();
        EXPECT_TRUE(out.empty());
    }
    environment::set("TERM", "xterm-256color");
    {
        console_capture capture;
        device.flash_screen();
        const string out = capture.finish();
        EXPECT_NE(out.find("\033[7m"), string::npos);
        EXPECT_NE(out.find("\033[0m"), string::npos);
    }
}

TEST(SysConsoleOutputTest, FadeEmptyTextWithColorSupport) {
    auto& device = sys_console::instance();
    env_guard term("TERM");
    environment::set("TERM", "xterm-256color");
    fake_tty tty;
    console_capture capture;
    device.fade_in("", milliseconds(1));
    const string out = capture.finish();
    EXPECT_TRUE(out.empty());
}

TEST(SysConsoleInputTest, ConfirmationDeclineReturnsFalse) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input("N"_sv);
    EXPECT_FALSE(device.confirmation("Decline: ", 'y', 'n'));
    const string out = capture.finish();
    EXPECT_NE(out.find("Decline: "), string::npos);
}

TEST(SysConsoleInputTest, PasswordMaskedControlKeys) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input("ab\x15"
                        "cd \x17"
                        "x\n"_sv);
    const string value = device.password("P: ", '*', false);
    const string out = capture.finish();
    EXPECT_EQ(value, "x");
    EXPECT_NE(out.find("\b \b"), string::npos);
}

TEST(SysConsoleInputTest, PasswordHandlesBackspaceAndCarriageReturn) {
    auto& device = sys_console::instance();
    fake_tty tty;
    {
        console_capture capture;
        console_stdin input("ab\b\n"_sv);
        EXPECT_EQ(device.password("P: ", '*', false), "a");
        static_cast<void>(capture.finish());
    }
    {
        console_capture capture;
        console_stdin input("\b\r"_sv);
        EXPECT_TRUE(device.password("P: ", '*', false).empty());
        static_cast<void>(capture.finish());
    }
}

TEST(SysConsoleInputTest, PasswordLengthDisplayUpdatesOnBackspace) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input("abc\x7f\n"_sv);
    const string value = device.password("P: ", '*', true);
    const string out = capture.finish();
    EXPECT_EQ(value, "ab");
    EXPECT_NE(out.find(" [3]"), string::npos);
    EXPECT_NE(out.find(" [2]"), string::npos);
}

TEST(SysConsoleClipboardTest, ReadClipboardHandlesTermiosFailures) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    {
        console_stdin input(string_view{});
        fake_tty_termios_fault fault(true, false);
        EXPECT_TRUE(device.read_clipboard(50).empty());
    }
    {
        console_stdin input(string_view{});
        fake_tty_termios_fault fault(false, true);
        EXPECT_TRUE(device.read_clipboard(50).empty());
    }
    static_cast<void>(capture.finish());
}

TEST(SysConsoleClipboardTest, ReadClipboardTimesOutWithoutResponse) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input;
    ASSERT_TRUE(input.open(string_view{}, true));
    const string value = device.read_clipboard(20);
    input.restore();
    static_cast<void>(capture.finish());
    EXPECT_TRUE(value.empty());
}

TEST(SysConsoleInputTest, QueryCursorPositionTimesOutWithoutTerminator) {
    auto& device = sys_console::instance();
    fake_tty tty;
    console_capture capture;
    console_stdin input(string_view{});
    const auto position = device.query_cursor_position();
    static_cast<void>(capture.finish());
    EXPECT_EQ(position.width, 0);
    EXPECT_EQ(position.height, 0);
}

TEST(SysConsoleEnvironmentTest, TerminalCapabilitiesTermVariants) {
    auto& device = sys_console::instance();
    env_guard term("TERM");
    env_guard colorterm("COLORTERM");
    fake_tty tty;
    environment::unset("COLORTERM");
    environment::set("TERM", "tmux-256color");
    EXPECT_TRUE(device.supports_colors());
    EXPECT_TRUE(device.supports_256_color());
    environment::set("TERM", "rxvt-unicode");
    EXPECT_TRUE(device.supports_colors());
    EXPECT_FALSE(device.supports_256_color());
    environment::set("TERM", "my-color");
    EXPECT_TRUE(device.supports_colors());
    EXPECT_FALSE(device.supports_256_color());
    environment::set("TERM", "dumb");
    EXPECT_FALSE(device.supports_colors());
    EXPECT_FALSE(device.supports_256_color());
    environment::set("TERM", "xterm-256color");
    EXPECT_TRUE(device.supports_colors());
    EXPECT_TRUE(device.supports_256_color());
    environment::set("TERM", "xterm-truecolor");
    EXPECT_TRUE(device.supports_colors());
    EXPECT_TRUE(device.supports_256_color());
    environment::set("TERM", "xterm-direct");
    EXPECT_TRUE(device.supports_colors());
    EXPECT_TRUE(device.supports_256_color());
    environment::set("COLORTERM", "kitty");
    EXPECT_FALSE(device.supports_truecolor());
    environment::set("COLORTERM", "truecolor");
    EXPECT_TRUE(device.supports_truecolor());
    environment::set("COLORTERM", "24bit");
    EXPECT_TRUE(device.supports_truecolor());
    environment::unset("COLORTERM");
    EXPECT_FALSE(device.supports_truecolor());
}

TEST(SysConsoleEnvironmentTest, ConsoleSizeUsesIoctl) {
    auto& device = sys_console::instance();
    fake_console_window window(132, 43);
    const auto size = device.get_console_size();
    EXPECT_EQ(size.width, 132);
    EXPECT_EQ(size.height, 43);
}

TEST(SysConsoleInputTest, ReadFaultStopsOnNonEintrError) {
    auto& device = sys_console::instance();
    fake_tty tty;
    {
        console_stdin input("abc "_sv);
        fake_io_read_fault fault(STDIN_FILENO, EIO, 1);
        EXPECT_TRUE(device.read().empty());
    }
    {
        console_stdin input("Q"_sv);
        fake_io_read_fault fault(STDIN_FILENO, EIO, 1);
        EXPECT_EQ(device.read_char(), '\0');
    }
}

TEST(SysConsoleInputTest, PasswordHandlesEndOfInputAndIgnoredControl) {
    auto& device = sys_console::instance();
    fake_tty tty;
    {
        console_capture capture;
        console_stdin input(string_view{});
        EXPECT_TRUE(device.password("P: ", '*', false).empty());
        static_cast<void>(capture.finish());
    }
    {
        console_capture capture;
        console_stdin input(string_view("a\x01"
                                        "b\n"));
        EXPECT_EQ(device.password("P: ", '*', false), "ab");
        static_cast<void>(capture.finish());
    }
}

#    endif

TEST(SysConsoleOutputTest, TypewriterPositiveDelayWithoutSound) {
    auto& device = sys_console::instance();
    console_capture capture;
    device.typewriter_print("ab", milliseconds(1), false);
    EXPECT_EQ(capture.finish(), "ab");
}

#endif

TEST(SysConsoleClipboardTest, IgnoresMismatchedTerminator) {
    const string data = "\033]52;c;aGVsbG8=\033X";
    size_t consumed = 7;
    EXPECT_TRUE(sys_console::parse_clipboard_response(data.view(), &consumed).empty());
    EXPECT_EQ(consumed, 0U);
}
