#include <NeForce/logging/log_formatter.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(LogFormatterTest, ParseBasicPattern) {
    log_formatter formatter("[{time}] [{level}] {message}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "Hello";
    ev.loc = source_location{"test.cpp", "test_func", 42};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    string result = formatter.format(ev);
    EXPECT_NE(result.find("INFO"), string::npos);
    EXPECT_NE(result.find("Hello"), string::npos);
}

TEST(LogFormatterTest, ContextPlaceholder) {
    log_formatter formatter("{context.user}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "test";
    ev.loc = source_location{"test.cpp", "test_func", 42};
    auto ctx = make_shared<flat_unordered_map<string, string>>();
    (*ctx)["user"] = "admin";
    ev.context = ctx;
    string result = formatter.format(ev);
    EXPECT_EQ(result, "admin");
}

TEST(LogFormatterTest, MissingContextKey) {
    log_formatter formatter("{context.missing}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "test";
    ev.loc = source_location{"test.cpp", "test_func", 42};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    string result = formatter.format(ev);
    EXPECT_EQ(result, "");
}

TEST(LogFormatterTest, UnknownPlaceholder) {
    log_formatter formatter("{unknown}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "test";
    ev.loc = source_location{"test.cpp", "test_func", 42};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    string result = formatter.format(ev);
    EXPECT_EQ(result, "{unknown}");
}

TEST(LogFormatterTest, FileLineFuncThread) {
    log_formatter formatter("{file}:{line} {func} {thread}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "msg";
    ev.loc = source_location{"test.cpp", "main", 42};
    ev.thread_id = this_thread::id();
    ev.context = make_shared<flat_unordered_map<string, string>>();
    string result = formatter.format(ev);
    EXPECT_NE(result.find("test.cpp"), string::npos);
    EXPECT_NE(result.find("42"), string::npos);
    EXPECT_NE(result.find("main"), string::npos);
}

TEST(LogFormatterTest, FileOnlyBasename) {
    log_formatter formatter("{file}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "msg";
    ev.loc = source_location{"/home/user/project/src/main.cpp", "main", 99};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    string result = formatter.format(ev);
    EXPECT_EQ(result, "main.cpp");
    EXPECT_EQ(result.find('/'), string::npos);
}

TEST(LogFormatterTest, FilePathFull) {
    log_formatter formatter("{filepath}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "msg";
    ev.loc = source_location{"/home/user/project/src/main.cpp", "main", 99};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    string result = formatter.format(ev);
    EXPECT_NE(result.find("/home/user"), string::npos);
}
