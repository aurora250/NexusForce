#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/logging/file_sink.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <sys/stat.h>
#    include <unistd.h>
#endif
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

    bool wait_removed(const path& target) {
        for (int i = 0; i < 200; ++i) {
            if (!target.exists()) {
                return true;
            }
            this_thread::sleep_for(5_ms);
        }
        return !target.exists();
    }

    void touch(const path& target) {
        file f;
        ASSERT_TRUE(f.open(target, false, file_access::write, file_shared::share_write, file_creation::open_force));
        f.close();
    }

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
    EXPECT_TRUE(path(filename.str() + ".13").exists());
    EXPECT_TRUE(path(filename.str() + ".14").exists());
    EXPECT_TRUE(wait_removed(path(filename.str() + ".12")));
}

TEST_F(FileSinkTest, RetentionScansPastCurrentIndex) {
    const path old_one(filename.str() + ".1");
    const path old_five(filename.str() + ".5");
    touch(old_one);
    touch(old_five);
    {
        file_sink sink(filename, 10_MB, false, 2);
    }
    EXPECT_FALSE(old_one.exists());
    EXPECT_TRUE(old_five.exists());
}

TEST_F(FileSinkTest, RestartCleanupRemovesOldFiles) {
    const path old_one(filename.str() + ".1");
    const path old_two(filename.str() + ".2");
    const path old_three(filename.str() + ".3");
    touch(old_one);
    touch(old_two);
    touch(old_three);
    {
        file_sink sink(filename, 10_MB, false, 2);
    }
    EXPECT_TRUE(filename.exists());
    EXPECT_FALSE(old_one.exists());
    EXPECT_FALSE(old_two.exists());
    EXPECT_TRUE(old_three.exists());
}

TEST_F(FileSinkTest, RetentionRemovesOldDateFiles) {
    const path old_date = path(filename.str() + ".2020-01-09");
    const path old_date_one = path(filename.str() + ".2020-01-09.1");
    const path old_date_two = path(filename.str() + ".2020-01-09.2");
    touch(old_date);
    touch(old_date_one);
    touch(old_date_two);
    {
        file_sink sink(filename, 10_MB, true, 1);
        sink.log(make_event("today"));
        sink.flush();
    }
    EXPECT_FALSE(old_date.exists());
    EXPECT_FALSE(old_date_one.exists());
    EXPECT_FALSE(old_date_two.exists());
    EXPECT_TRUE(path(filename.str() + "." + datetime::now().date().to_string()).exists());
}

TEST_F(FileSinkTest, DeletedFileIsRecreated) {
#ifdef NEFORCE_PLATFORM_POSIX
    file_sink sink(filename, 10_MB, false);
    sink.set_formatter(make_unique<log_formatter>("{message}"));
    sink.log(make_event("first"));
    sink.flush();
    ASSERT_TRUE(filesystem::remove(filename));
    sink.log(make_event("second"));
    sink.flush();
    file in;
    ASSERT_TRUE(in.open(filename));
    const string content = in.read();
    in.close();
    EXPECT_EQ(content.find("first"), string::npos);
    EXPECT_NE(content.find("second"), string::npos);
#else
    SUCCEED();
#endif
}

TEST_F(FileSinkTest, WriteFailureOnFullDeviceThrows) {
    const path full("/dev/full");
    if (!full.exists()) {
        GTEST_SKIP() << "no /dev/full on this platform";
        return;
    }
    try {
        file_sink sink(full, 10_MB, false);
        sink.set_formatter(make_unique<log_formatter>("{message}"));
        sink.log(make_event("full device"));
        sink.flush();
        FAIL() << "expected file_exception";
    } catch (const file_exception&) {
        SUCCEED();
    }
}

TEST_F(FileSinkTest, RelativePathSurvivesWorkingDirectoryChange) {
#ifdef NEFORCE_PLATFORM_POSIX
    const path original = path::current_path();
    const path elsewhere = dir / path("elsewhere");
    ASSERT_TRUE(filesystem::create_directories(elsewhere));
    {
        file_sink sink(filename, 30_B, false);
        sink.set_formatter(make_unique<log_formatter>("{message}"));
        sink.log(make_event("before chdir"));
        ASSERT_EQ(::chdir(elsewhere.str().data()), 0);
        sink.log(make_event("after chdir one"));
        sink.log(make_event("after chdir two"));
        sink.log(make_event("after chdir three"));
        sink.flush();
        ASSERT_EQ(::chdir(original.str().data()), 0);
    }
    EXPECT_TRUE(path(filename.str() + ".1").exists());
    EXPECT_FALSE((elsewhere / path("test_log.log")).exists());
    EXPECT_FALSE((elsewhere / path("test_log.log.1")).exists());
#else
    SUCCEED();
#endif
}

TEST_F(FileSinkTest, UnlimitedRetentionKeepsExistingFiles) {
    const path old_one(filename.str() + ".1");
    touch(old_one);
    {
        file_sink sink(filename, 10_MB, false, 0);
        sink.log(make_event("keep"));
    }
    EXPECT_TRUE(old_one.exists());
}

TEST_F(FileSinkTest, AutoFlushWritesAfterInterval) {
    file_sink sink(filename, 10_MB, false);
    sink.set_formatter(make_unique<log_formatter>("{message}"));
    sink.set_flush_interval(20);
    for (int attempt = 0; attempt < 200 && !sink.should_auto_flush(); ++attempt) {
        this_thread::sleep_for(milliseconds(5));
    }
    ASSERT_TRUE(sink.should_auto_flush());
    sink.log(make_event("auto flush entry"));
    file in;
    ASSERT_TRUE(in.open(filename));
    const string content = in.read();
    in.close();
    EXPECT_NE(content.find("auto flush entry"), string::npos);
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
    const string prefix(filename.filename().data(), filename.filename().size());
    const string date_prefix = prefix + "." + datetime::now().date().to_string();
    size_t retained = 0;
    bool has_content = false;
    for (int attempt = 0; attempt < 200; ++attempt) {
        retained = 0;
        has_content = false;
        for (const auto& child: dir.child_files(true)) {
            const string name(child.filename());
            if (name.size() < date_prefix.size() || name.compare(0, date_prefix.size(), date_prefix) != 0) {
                continue;
            }
            file in;
            if (!in.open(child)) {
                continue;
            }
            ++retained;
            const string content = in.read();
            in.close();
            has_content = has_content || content.find("dated block") != string::npos;
        }
        if (retained == 2u) {
            break;
        }
        this_thread::sleep_for(5_ms);
    }
    EXPECT_EQ(retained, 2u);
    EXPECT_TRUE(has_content);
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

#ifdef NEFORCE_PLATFORM_POSIX
TEST_F(FileSinkTest, RetentionRemoveFailureThrows) {
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const path temp_dir = filesystem::temp_directory() /
                          path("neforce_log_perm_" + to_string(steady_clock::now().since_epoch().count()));
    ASSERT_TRUE(filesystem::create_directories(temp_dir));
    const path temp_file = temp_dir / path("perm.log");
    const path old_one(temp_file.str() + ".1");
    touch(old_one);
    touch(temp_file);
    ASSERT_EQ(::chmod(temp_dir.str().data(), 0555), 0);
    bool threw = false;
    try {
        file_sink sink(temp_file, 10_MB, false, 1);
    } catch (const file_exception&) {
        threw = true;
    }
    ASSERT_EQ(::chmod(temp_dir.str().data(), 0755), 0);
    filesystem::remove_all(temp_dir);
    EXPECT_TRUE(threw);
}
#endif

TEST_F(FileSinkTest, RetentionParsesIndexDigits) {
    const path index_two(filename.str() + ".2");
    const path index_nine(filename.str() + ".9");
    const path index_ten(filename.str() + ".10");
    touch(index_two);
    touch(index_nine);
    touch(index_ten);
    {
        file_sink sink(filename, 10_MB, false, 2);
    }
    EXPECT_FALSE(index_two.exists());
    EXPECT_FALSE(index_nine.exists());
    EXPECT_TRUE(index_ten.exists());
}

TEST_F(FileSinkTest, RetentionIgnoresTrailingDotFile) {
    const path trailing(filename.str() + ".");
    touch(trailing);
    {
        file_sink sink(filename, 10_MB, false, 1);
    }
    EXPECT_TRUE(trailing.exists());
}

TEST_F(FileSinkTest, RetentionIgnoresUnrelatedFiles) {
    const path invalid_index(filename.str() + ".1x");
    const path invalid_date(filename.str() + ".2020-01-0x");
    touch(invalid_index);
    touch(invalid_date);
    {
        file_sink sink(filename, 10_MB, false, 1);
    }
    EXPECT_TRUE(invalid_index.exists());
    EXPECT_TRUE(invalid_date.exists());
}

TEST_F(FileSinkTest, SetFlushIntervalWhileLogging) {
    {
        file_sink sink(filename, 10_MB, false);
        sink.set_formatter(make_unique<log_formatter>("{message}"));
        vector<thread> workers;
        for (int i = 0; i < 2; ++i) {
            workers.emplace_back([&sink, this] {
                for (int j = 0; j < 100; ++j) {
                    sink.log(make_event("interval message"));
                }
            });
        }
        workers.emplace_back([&sink] {
            for (int i = 0; i < 100; ++i) {
                sink.set_flush_interval(i % 2 == 0 ? 1 : 0);
            }
        });
        for (auto& worker: workers) {
            worker.join();
        }
        sink.set_flush_interval(0);
        sink.flush();
    }
    file in;
    ASSERT_TRUE(in.open(filename));
    const string content = in.read();
    in.close();
    EXPECT_NE(content.find("interval message"), string::npos);
}

TEST_F(FileSinkTest, ExternalRemovalCheckCanBeDisabled) {
#ifdef NEFORCE_PLATFORM_POSIX
    file_sink sink(filename, 10_MB, false, 0, false);
    sink.set_formatter(make_unique<log_formatter>("{message}"));
    sink.log(make_event("first"));
    sink.flush();
    ASSERT_TRUE(filesystem::remove(filename));
    sink.log(make_event("second"));
    sink.flush();
    EXPECT_FALSE(filename.exists());
#else
    SUCCEED();
#endif
}
