#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/logging/file_sink.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class FileSinkTest : public ::testing::Test {
protected:
    path dir;
    path filename;
    void SetUp() override {
        dir = path("test_log_dir_" + to_string(steady_clock::now().since_epoch().count()));
        filesystem::create_directories(dir);
        filename = dir / path("test_log.log");
    }
    void TearDown() override { filesystem::remove_all(dir); }

    log_event make_event(string msg) {
        log_event ev;
        ev.dt = datetime::now();
        ev.level = log_level::INFO;
        ev.message = move(msg);
        ev.loc = source_location{"test.cpp", "test", 1};
        ev.context = make_shared<flat_unordered_map<string, string>>();
        return ev;
    }
};

TEST_F(FileSinkTest, CreateAndWrite) {
    {
        file_sink sink(filename, 1_KB, false);
        sink.set_formatter(make_unique<log_formatter>("[{level}] {message}"));
        sink.log(make_event("hello file"));
        sink.flush();
    }
    file in;
    ASSERT_TRUE(in.open(filename));
    string content = in.read();
    EXPECT_NE(content.find("INFO"), string::npos);
    EXPECT_NE(content.find("hello file"), string::npos);
    in.close();
}

TEST_F(FileSinkTest, SizeRotation) {
    {
        file_sink sink(filename, 100_B, false);
        sink.set_formatter(make_unique<log_formatter>("{message}"));
        for (int i = 0; i < 20; ++i) {
            auto ev = make_event("data block number " + to_string(i));
            sink.log(ev);
        }
        sink.flush();
    }
    file f1;
    EXPECT_TRUE(f1.open(filename));
    f1.close();
    file f2;
    EXPECT_TRUE(f2.open(path(filename.str() + ".1")));
    f2.close();
}

TEST_F(FileSinkTest, DateRotationEnabled) {
    {
        file_sink sink(filename, 10_MB, true);
        sink.set_formatter(make_unique<log_formatter>("{message}"));
        sink.log(make_event("dated log"));
        sink.flush();
    }
    path expected(filename.str() + "." + datetime::now().date().to_string());
    file in;
    EXPECT_TRUE(in.open(expected));
    in.close();
}

TEST_F(FileSinkTest, MaxFilesRetention) {
    {
        file_sink sink(filename, 50_B, false, 2);
        sink.set_formatter(make_unique<log_formatter>("{message}"));
        for (int i = 0; i < 30; ++i) {
            auto ev = make_event("data block number " + to_string(i));
            sink.log(ev);
        }
        sink.flush();
    }
    file f1, f2;
    EXPECT_TRUE(f1.open(filename) || f2.open(path(filename.str() + ".1")));
    if (f1.is_opened()) {
        f1.close();
    }
    if (f2.is_opened()) {
        f2.close();
    }
}

TEST_F(FileSinkTest, SetFormatterWhileLogging) {
    {
        file_sink sink(filename, 10_MB, false);
        sink.set_formatter(make_unique<log_formatter>("{message}"));

        vector<thread> workers;
        for (int i = 0; i < 2; ++i) {
            workers.emplace_back([&sink, this] {
                for (int j = 0; j < 100; ++j) {
                    sink.log(make_event("concurrent message"));
                }
            });
        }
        workers.emplace_back([&sink] {
            for (int i = 0; i < 100; ++i) {
                sink.set_formatter(make_unique<log_formatter>(i % 2 == 0 ? "{message}" : "[{level}] {message}"));
            }
        });
        for (auto& worker: workers) {
            worker.join();
        }
        sink.flush();
    }

    file in;
    ASSERT_TRUE(in.open(filename));
    const string content = in.read();
    in.close();
    EXPECT_NE(content.find("concurrent message"), string::npos);
}

TEST_F(FileSinkTest, OpenOnDirectoryPathThrows) {
    const path target = dir / path("directory.log");
    ASSERT_TRUE(filesystem::create_directories(target));
    EXPECT_THROW(file_sink(target, 1_KB, false), file_exception);
}

TEST_F(FileSinkTest, CreatesMissingParentDirectories) {
    const path nested = dir / path("nested") / path("child") / path("app.log");
    {
        file_sink sink(nested, 1_KB, false);
        sink.set_formatter(make_unique<log_formatter>("{message}"));
        sink.log(make_event("nested message"));
        sink.flush();
    }
    file in;
    ASSERT_TRUE(in.open(nested));
    const string content = in.read();
    in.close();
    EXPECT_NE(content.find("nested message"), string::npos);
}

TEST_F(FileSinkTest, DateRotationWithSizeAndRetention) {
    {
        file_sink sink(filename, 80_B, true, 2);
        sink.set_formatter(make_unique<log_formatter>("{message}"));
        for (int i = 0; i < 20; ++i) {
            sink.log(make_event("dated block " + to_string(i)));
        }
        sink.flush();
    }
    const path active(filename.str() + "." + datetime::now().date().to_string());
    file in;
    ASSERT_TRUE(in.open(active));
    const string content = in.read();
    in.close();
    EXPECT_NE(content.find("dated block"), string::npos);
}

TEST_F(FileSinkTest, FlushIntervalZeroStillWrites) {
    {
        file_sink sink(filename, 10_MB, false);
        sink.set_formatter(make_unique<log_formatter>("{message}"));
        sink.set_flush_interval(0);
        sink.log(make_event("no auto flush"));
        sink.flush();
    }
    file in;
    ASSERT_TRUE(in.open(filename));
    const string content = in.read();
    in.close();
    EXPECT_NE(content.find("no auto flush"), string::npos);
}
