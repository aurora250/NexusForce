#include <NeForce/logging/log_sink.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    class probe_sink final : public log_sink {
    public:
        string last;
        size_t flushes = 0;

        void log(const log_event& event) override { last = format_event(event); }

        void flush() override { ++flushes; }

        void reset_last_flush() { last_flush_ = steady_clock::now(); }

        void rewind_last_flush(int64_t ms) { last_flush_ = steady_clock::now() - milliseconds(ms); }

        log_event make_event(const log_level level, const string& message) const {
            log_event ev;
            ev.dt = datetime::now();
            ev.level = level;
            ev.message = message;
            ev.loc = source_location{"test.cpp", "test", 1};
            ev.context = make_shared<flat_unordered_map<string, string>>();
            return ev;
        }
    };
} // namespace


TEST(LogSinkTest, DefaultFormatterAndCustomFormatter) {
    probe_sink sink;
    log_event ev = sink.make_event(log_level::INFO, "hello");
    sink.log(ev);
    EXPECT_EQ(sink.last, "[INFO] hello");
    sink.set_formatter(make_unique<log_formatter>("<{level}> {message}"));
    sink.log(ev);
    EXPECT_EQ(sink.last, "<INFO> hello");
    sink.set_formatter(nullptr);
    sink.log(ev);
    EXPECT_EQ(sink.last, "[INFO] hello");
}

TEST(LogSinkTest, AutoFlushIntervalConfiguration) {
    probe_sink sink;
    EXPECT_FALSE(sink.should_auto_flush());
    sink.set_flush_interval(0);
    EXPECT_FALSE(sink.should_auto_flush());
    sink.set_flush_interval(-5);
    EXPECT_FALSE(sink.should_auto_flush());
    sink.set_flush_interval(1000);
    sink.reset_last_flush();
    EXPECT_FALSE(sink.should_auto_flush());
    sink.rewind_last_flush(900);
    EXPECT_FALSE(sink.should_auto_flush());
    sink.rewind_last_flush(1000);
    EXPECT_TRUE(sink.should_auto_flush());
}

TEST(LogSinkTest, LevelColorsDistinctAndDefault) {
    const color& trace = level_color(log_level::TRACE);
    const color& debug = level_color(log_level::DEBUG);
    const color& info = level_color(log_level::INFO);
    const color& warn = level_color(log_level::WARN);
    const color& error = level_color(log_level::ERROR);
    const color& fatal = level_color(log_level::FATAL);
    const color& fallback = level_color(log_level::OFF);
    EXPECT_NE(trace.to_string(), debug.to_string());
    EXPECT_NE(info.to_string(), warn.to_string());
    EXPECT_NE(error.to_string(), fatal.to_string());
    EXPECT_EQ(fallback.to_string(), color::white().to_string());
}

#ifdef NEFORCE_PLATFORM_LINUX

TEST(ConsoleSinkTest, FormatAndOutput) {
    console_sink sink;
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::WARN;
    ev.message = "console test";
    ev.loc = source_location{"test.cpp", "test", 1};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    testing::internal::CaptureStdout();
    sink.log(ev);
    std::string output = testing::internal::GetCapturedStdout();
    EXPECT_NE(output.find("WARN"), std::string::npos);
    EXPECT_NE(output.find("console test"), std::string::npos);
}

TEST(ConsoleSinkTest, FlushDoesNotThrow) {
    console_sink sink;
    EXPECT_NO_THROW(sink.flush());
}

TEST(ConsoleSinkTest, LogsEveryLevelAndInvalidFallback) {
    console_sink sink;
    for (int i = 0; i <= 6; ++i) {
        log_event ev;
        ev.dt = datetime::now();
        ev.level = static_cast<log_level>(i);
        ev.message = "level message";
        ev.loc = source_location{"test.cpp", "test", 1};
        ev.context = make_shared<flat_unordered_map<string, string>>();
        EXPECT_NO_THROW(sink.log(ev));
    }
}

TEST(SyslogSinkTest, CreateAndLog) {
    syslog_sink sink("test_app", syslog_facility::user);
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "syslog test message";
    ev.loc = source_location{"test.cpp", "test", 1};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    EXPECT_NO_THROW(sink.log(ev));
    EXPECT_NO_THROW(sink.flush());
}

TEST(SyslogSinkTest, Formatting) {
    syslog_sink sink("test_fmt", syslog_facility::daemon);
    sink.set_formatter(make_unique<log_formatter>("[{level}] {message}"));
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::ERROR;
    ev.message = "formatted syslog";
    ev.loc = source_location{"test.cpp", "test", 1};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    EXPECT_NO_THROW(sink.log(ev));
}

TEST(SyslogSinkTest, EmptyIdentAndAllPriorityLevels) {
    {
        syslog_sink sink;
        for (int i = 0; i <= 6; ++i) {
            log_event ev;
            ev.dt = datetime::now();
            ev.level = static_cast<log_level>(i);
            ev.message = "priority message";
            ev.loc = source_location{"test.cpp", "test", 1};
            ev.context = make_shared<flat_unordered_map<string, string>>();
            EXPECT_NO_THROW(sink.log(ev));
        }
    }
    syslog_sink second("second_ident", syslog_facility::local0);
    EXPECT_NO_THROW(second.flush());
}

TEST(SyslogSinkTest, MultipleSinksLifecycle) {
    auto make = [](const char* ident, const syslog_facility facility) {
        return make_shared<syslog_sink>(ident, facility);
    };
    auto first = make("first_ident", syslog_facility::user);
    auto second = make("second_ident", syslog_facility::daemon);
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "multi syslog";
    ev.loc = source_location{"test.cpp", "test", 1};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    EXPECT_NO_THROW(first->log(ev));
    EXPECT_NO_THROW(second->log(ev));
    second.reset();
    EXPECT_NO_THROW(first->log(ev));
    first.reset();
    auto third = make("third_ident", syslog_facility::local0);
    EXPECT_NO_THROW(third->log(ev));
    EXPECT_NO_THROW(third->flush());
}

#endif
