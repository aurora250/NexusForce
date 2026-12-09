#include <NeForce/logging/log_sink.hpp>
#include <gtest/gtest.h>
using namespace neforce;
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

#endif
