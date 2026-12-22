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

TEST(LogFormatterTest, ContextPlaceholderWithoutKeyIsLiteral) {
    log_formatter formatter("{context.}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "test";
    ev.loc = source_location{"test.cpp", "test_func", 42};
    auto ctx = make_shared<flat_unordered_map<string, string>>();
    (*ctx)[""] = "should not be used";
    ev.context = ctx;
    EXPECT_EQ(formatter.format(ev), "{context.}");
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

TEST(LogFormatterTest, LongUnknownPlaceholder) {
    log_formatter formatter("{not_a_known_placeholder}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "test";
    ev.loc = source_location{"test.cpp", "test_func", 42};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    EXPECT_EQ(formatter.format(ev), "{not_a_known_placeholder}");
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

TEST(LogFormatterTest, PatternWithoutPlaceholders) {
    log_formatter formatter("plain literal");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "ignored";
    ev.loc = source_location{"test.cpp", "fn", 1};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    EXPECT_EQ(formatter.format(ev), "plain literal");
}

TEST(LogFormatterTest, UnclosedPlaceholderStaysLiteral) {
    log_formatter formatter("prefix {unclosed");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "ignored";
    ev.loc = source_location{"test.cpp", "fn", 1};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    EXPECT_EQ(formatter.format(ev), "prefix {unclosed");
}

TEST(LogFormatterTest, AdjacentAndEmptyPlaceholders) {
    log_formatter formatter("{}[{level}]{name}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::WARN;
    ev.message = "ignored";
    ev.logger_name = "app.mod";
    ev.loc = source_location{"test.cpp", "fn", 1};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    EXPECT_EQ(formatter.format(ev), "{}[WARN]app.mod");
}

TEST(LogFormatterTest, ContextNullReturnsEmpty) {
    log_formatter formatter("a{context.key}b");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "ignored";
    ev.loc = source_location{"test.cpp", "fn", 1};
    ev.context = nullptr;
    EXPECT_EQ(formatter.format(ev), "ab");
}

TEST(LogFormatterTest, WindowsPathBasename) {
    log_formatter formatter("{file}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "ignored";
    ev.loc = source_location{"C:\\dir\\sub\\file.cpp", "fn", 1};
    ev.context = make_shared<flat_unordered_map<string, string>>();
    EXPECT_EQ(formatter.format(ev), "file.cpp");
}

TEST(LogFormatterTest, EmptyLocationAndAllFields) {
    log_formatter empty_file("{file}");
    log_event minimal;
    minimal.dt = datetime::now();
    minimal.level = log_level::ERROR;
    minimal.message = "m";
    minimal.loc = source_location{};
    minimal.context = make_shared<flat_unordered_map<string, string>>();
    EXPECT_EQ(empty_file.format(minimal), "");

    log_formatter full("{time}|{level}|{file}|{filepath}|{line}|{func}|{thread}|{name}|{message}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::FATAL;
    ev.message = "body";
    ev.logger_name = "logger.name";
    ev.loc = source_location{"/var/log/source.cpp", "handler", 77};
    ev.thread_id = this_thread::id();
    ev.context = make_shared<flat_unordered_map<string, string>>();
    const string result = full.format(ev);
    EXPECT_NE(result.find(ev.dt.to_string()), string::npos);
    EXPECT_NE(result.find("FATAL"), string::npos);
    EXPECT_NE(result.find("source.cpp"), string::npos);
    EXPECT_NE(result.find("/var/log/source.cpp"), string::npos);
    EXPECT_NE(result.find("|77|"), string::npos);
    EXPECT_NE(result.find("handler"), string::npos);
    EXPECT_NE(result.find("logger.name"), string::npos);
    EXPECT_NE(result.find("|body"), string::npos);
}

TEST(LogFormatterTest, FormatToReusesBuffer) {
    const log_formatter formatter("[{level}] {message}");
    log_event ev;
    ev.dt = datetime::now();
    ev.level = log_level::INFO;
    ev.message = "first";
    ev.loc = source_location{"test.cpp", "test_func", 1};
    string buffer = "stale content";
    formatter.format_to(ev, buffer);
    EXPECT_EQ(buffer, "[INFO] first");
    ev.message = "second";
    formatter.format_to(ev, buffer);
    EXPECT_EQ(buffer, "[INFO] second");
}

TEST(LogFormatterTest, PadsSmallTimeComponents) {
    const log_formatter formatter("{time}");
    log_event ev;
    ev.dt = datetime(1900, 1, 1, 1, 1, 1);
    ev.level = log_level::INFO;
    ev.message = "msg";
    ev.loc = source_location{"test.cpp", "test_func", 1};
    EXPECT_EQ(formatter.format(ev), "1900-01-01 01:01:01");
}
