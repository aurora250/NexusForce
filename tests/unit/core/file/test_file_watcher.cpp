#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/file_watcher.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/sync/condition_variable.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <fcntl.h>
#    include <pthread.h>
#    include <signal.h>
#    include <sys/resource.h>
#    include <sys/stat.h>
#    include <unistd.h>
#endif
using namespace neforce;

namespace {
    struct watcher_capture {
        mutex mtx;
        condition_variable cv;
        vector<path> paths;
        vector<file_watcher::event> types;

        void record(const path& p, file_watcher::event e) {
            lock<mutex> lk(mtx);
            paths.push_back(p);
            types.push_back(e);
            cv.notify_all();
        }

        bool wait_for_name(const char* name, path& out_path, file_watcher::event& out_event,
                           const uint32_t timeout_ms = 5000) {
            unique_lock<mutex> lk(mtx);
            return cv.wait_for(lk, milliseconds(timeout_ms), [&] {
                for (size_t i = 0; i < paths.size(); ++i) {
                    if (paths[i].filename() == name) {
                        out_path = paths[i];
                        out_event = types[i];
                        return true;
                    }
                }
                return false;
            });
        }

        bool wait_for_event(const char* name, const file_watcher::event wanted, path& out_path,
                            const uint32_t timeout_ms = 5000) {
            unique_lock<mutex> lk(mtx);
            return cv.wait_for(lk, milliseconds(timeout_ms), [&] {
                for (size_t i = 0; i < paths.size(); ++i) {
                    if (paths[i].filename() == name && types[i] == wanted) {
                        out_path = paths[i];
                        return true;
                    }
                }
                return false;
            });
        }
    };

#ifdef NEFORCE_PLATFORM_LINUX
    void ignore_watcher_signal(int) {}

    struct signal_action_guard {
        int signo;
        struct ::sigaction previous{};
        bool installed = false;

        explicit signal_action_guard(const int number) :
        signo(number) {
            struct ::sigaction action{};
            action.sa_handler = ignore_watcher_signal;
            action.sa_flags = 0;
            ::sigemptyset(&action.sa_mask);
            installed = ::sigaction(signo, &action, &previous) == 0;
        }

        ~signal_action_guard() {
            if (installed) {
                ::sigaction(signo, &previous, nullptr);
            }
        }
    };
#endif
} // namespace


class FileWatcherTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_watcher_test_" + to_string(process::current_id()));
        if (test_dir_.exists()) {
            filesystem::remove_all(test_dir_);
        }
        filesystem::create_directories(test_dir_);
    }

    void TearDown() override {
        if (test_dir_.exists()) {
            filesystem::remove_all(test_dir_);
        }
    }

    path get_path(const string& name) const { return test_dir_ / path(name); }

    static void wait_ms(uint32_t ms) { this_thread::sleep_for(milliseconds(ms)); }

    path test_dir_;
};

TEST_F(FileWatcherTest, Constructor) { EXPECT_NO_THROW(file_watcher watcher(test_dir_, false)); }

TEST_F(FileWatcherTest, ConstructorRecursive) { EXPECT_NO_THROW(file_watcher watcher(test_dir_, true)); }

TEST_F(FileWatcherTest, ConstructorNonExistentPath) {
    path non_existent = test_dir_ / path("does_not_exist");
    EXPECT_THROW(file_watcher(non_existent, false), system_exception);
}

TEST_F(FileWatcherTest, ConstructorFileInsteadOfDirectory) {
    auto p = get_path("file_not_dir.txt");
    filesystem::create_and_write(p, "data");

    EXPECT_THROW(file_watcher(p, false), system_exception);
}

TEST_F(FileWatcherTest, StartStop) {
    file_watcher watcher(test_dir_, false);

    int call_count = 0;
    auto cb = [&](const path&, file_watcher::event) { ++call_count; };

    EXPECT_TRUE(watcher.start(cb));
    EXPECT_TRUE(watcher.is_watching());
    watcher.stop();
    EXPECT_FALSE(watcher.is_watching());
}

TEST_F(FileWatcherTest, StartAlreadyWatching) {
    file_watcher watcher(test_dir_, false);

    auto cb = [](const path&, file_watcher::event) {};

    EXPECT_TRUE(watcher.start(cb));
    EXPECT_FALSE(watcher.start(cb));
    watcher.stop();
}

TEST_F(FileWatcherTest, FileCreatedEvent) {
    file_watcher watcher(test_dir_, false);

    path created_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    mutex mtx;
    condition_variable cv;
    bool event_received = false;

    auto cb = [&](const path& p, file_watcher::event e) {
        lock<mutex> lk(mtx);
        created_path = p;
        captured_event = e;
        event_received = true;
        cv.notify_one();
    };

    EXPECT_TRUE(watcher.start(cb, file_watcher::event::created));

    auto new_file = get_path("created.txt");
    wait_ms(100);

    filesystem::create_and_write(new_file, "new content");

    {
        unique_lock<mutex> lk(mtx);
        EXPECT_TRUE(cv.wait_for(lk, milliseconds(5000), [&] { return event_received; }));
    }

    watcher.stop();

    if (event_received) {
        EXPECT_EQ(captured_event, file_watcher::event::created);
        EXPECT_EQ(created_path.filename(), "created.txt");
    }
}

TEST_F(FileWatcherTest, FileDeletedEvent) {
    auto delete_file = get_path("to_delete.txt");
    filesystem::create_and_write(delete_file, "delete me");

    file_watcher watcher(test_dir_, false);

    path deleted_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    mutex mtx;
    condition_variable cv;
    bool event_received = false;

    auto cb = [&](const path& p, file_watcher::event e) {
        lock<mutex> lk(mtx);
        deleted_path = p;
        captured_event = e;
        event_received = true;
        cv.notify_one();
    };

    EXPECT_TRUE(watcher.start(cb, file_watcher::event::deleted));

    wait_ms(100);
    filesystem::remove(delete_file);

    {
        unique_lock<mutex> lk(mtx);
        EXPECT_TRUE(cv.wait_for(lk, milliseconds(5000), [&] { return event_received; }));
    }

    watcher.stop();

    if (event_received) {
        EXPECT_EQ(captured_event, file_watcher::event::deleted);
        EXPECT_EQ(deleted_path.filename(), "to_delete.txt");
    }
}

TEST_F(FileWatcherTest, FileModifiedEvent) {
    auto modify_file = get_path("to_modify.txt");
    filesystem::create_and_write(modify_file, "original");

    file_watcher watcher(test_dir_, false);

    path modified_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    mutex mtx;
    condition_variable cv;
    bool event_received = false;

    auto cb = [&](const path& p, file_watcher::event e) {
        lock<mutex> lk(mtx);
        modified_path = p;
        captured_event = e;
        event_received = true;
        cv.notify_one();
    };

    EXPECT_TRUE(watcher.start(cb, file_watcher::event::modified));

    wait_ms(100);

    {
        file f(modify_file, true, file_access::write, file_shared::share_read);
        f.write("modified content", 16);
    }

    {
        unique_lock<mutex> lk(mtx);
        EXPECT_TRUE(cv.wait_for(lk, milliseconds(5000), [&] { return event_received; }));
    }

    watcher.stop();

    if (event_received) {
        EXPECT_EQ(captured_event, file_watcher::event::modified);
    }
}

#ifdef NEFORCE_PLATFORM_LINUX

TEST_F(FileWatcherTest, FileAccessedEvent) {
    auto access_file = get_path("to_access.txt");
    filesystem::create_and_write(access_file, "access me");

    wait_ms(100);

    file_watcher watcher(test_dir_, false);

    path accessed_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    mutex mtx;
    condition_variable cv;
    bool event_received = false;

    auto cb = [&](const path& p, file_watcher::event e) {
        lock<mutex> lk(mtx);
        accessed_path = p;
        captured_event = e;
        event_received = true;
        cv.notify_one();
    };

    EXPECT_TRUE(watcher.start(cb, file_watcher::event::accessed));

    wait_ms(100);

    {
        file f(access_file);
        ignore = f.read();
    }

    {
        unique_lock<mutex> lk(mtx);
        cv.wait_for(lk, milliseconds(5000), [&] { return event_received; });
    }

    watcher.stop();
}

#endif

TEST_F(FileWatcherTest, AllEvents) {
    file_watcher watcher(test_dir_, false);

    int call_count = 0;
    mutex mtx;
    condition_variable cv;

    auto cb = [&](const path&, file_watcher::event) {
        lock<mutex> lk(mtx);
        ++call_count;
        cv.notify_one();
    };

    EXPECT_TRUE(watcher.start(cb, file_watcher::event::all));

    wait_ms(100);

    auto new_file = get_path("all_events.txt");
    filesystem::create_and_write(new_file, "trigger");

    {
        unique_lock<mutex> lk(mtx);
        cv.wait_for(lk, milliseconds(5000), [&] { return call_count > 0; });
    }

    watcher.stop();
    EXPECT_GT(call_count, 0);
}

TEST_F(FileWatcherTest, WatchPath) {
    file_watcher watcher(test_dir_, false);

    EXPECT_EQ(watcher.watch_path(), test_dir_);
    EXPECT_EQ(watcher.watch_path().str(), test_dir_.str());
}

TEST_F(FileWatcherTest, CurrentEvents) {
    file_watcher watcher(test_dir_, false);

    EXPECT_EQ(watcher.current_events(), file_watcher::event::all);

    auto cb = [](const path&, file_watcher::event) {};
    watcher.start(cb, file_watcher::event::created);
    EXPECT_EQ(watcher.current_events(), file_watcher::event::created);
    watcher.stop();
}

TEST_F(FileWatcherTest, IsWatching) {
    file_watcher watcher(test_dir_, false);

    EXPECT_FALSE(watcher.is_watching());

    auto cb = [](const path&, file_watcher::event) {};
    watcher.start(cb);
    EXPECT_TRUE(watcher.is_watching());
    watcher.stop();
    EXPECT_FALSE(watcher.is_watching());
}

TEST_F(FileWatcherTest, IsRecursive) {
    file_watcher watcher1(test_dir_, false);
    EXPECT_FALSE(watcher1.is_recursive());

    file_watcher watcher2(test_dir_, true);
    EXPECT_TRUE(watcher2.is_recursive());
}

TEST_F(FileWatcherTest, UpdateWatchWhileStopped) {
    file_watcher watcher(test_dir_, false);

    EXPECT_TRUE(watcher.update_watch(file_watcher::event::created));
    EXPECT_EQ(watcher.current_events(), file_watcher::event::created);

    EXPECT_TRUE(watcher.update_watch(file_watcher::event::modified));
    EXPECT_EQ(watcher.current_events(), file_watcher::event::modified);
}

TEST_F(FileWatcherTest, UpdateWatchWhileWatching) {
    file_watcher watcher(test_dir_, false);

    auto cb = [](const path&, file_watcher::event) {};
    watcher.start(cb, file_watcher::event::created);

    EXPECT_TRUE(watcher.update_watch(file_watcher::event::deleted));
    EXPECT_EQ(watcher.current_events(), file_watcher::event::deleted);
    EXPECT_TRUE(watcher.is_watching());

    watcher.stop();
}

TEST_F(FileWatcherTest, UpdateWatchSameValue) {
    file_watcher watcher(test_dir_, false);

    auto cb = [](const path&, file_watcher::event) {};
    watcher.start(cb, file_watcher::event::created);
    EXPECT_TRUE(watcher.update_watch(file_watcher::event::created));
    EXPECT_TRUE(watcher.is_watching());
    watcher.stop();
}

TEST_F(FileWatcherTest, UpdateRecursiveWhileStopped) {
    file_watcher watcher(test_dir_, false);

    EXPECT_TRUE(watcher.update_recursive(true));
    EXPECT_TRUE(watcher.is_recursive());

    EXPECT_TRUE(watcher.update_recursive(false));
    EXPECT_FALSE(watcher.is_recursive());
}

TEST_F(FileWatcherTest, UpdateRecursiveWhileWatching) {
    file_watcher watcher(test_dir_, false);

    auto cb = [](const path&, file_watcher::event) {};
    watcher.start(cb);

    EXPECT_TRUE(watcher.update_recursive(true));
    EXPECT_TRUE(watcher.is_recursive());
    EXPECT_TRUE(watcher.is_watching());

    watcher.stop();
}

TEST_F(FileWatcherTest, UpdateRecursiveSameValue) {
    file_watcher watcher(test_dir_, false);

    auto cb = [](const path&, file_watcher::event) {};
    watcher.start(cb);
    EXPECT_TRUE(watcher.update_recursive(false));
    EXPECT_TRUE(watcher.is_watching());
    watcher.stop();
}

TEST_F(FileWatcherTest, UpdateRecursiveWithoutCallback) {
    file_watcher watcher(test_dir_, false);

    EXPECT_TRUE(watcher.update_recursive(true));
    EXPECT_TRUE(watcher.is_recursive());
}

TEST_F(FileWatcherTest, UpdateWatchWithoutCallback) {
    file_watcher watcher(test_dir_, false);

    EXPECT_TRUE(watcher.update_watch(file_watcher::event::created));
    EXPECT_EQ(watcher.current_events(), file_watcher::event::created);
}

TEST_F(FileWatcherTest, DestructorStopsWatching) {
    auto cb = [](const path&, file_watcher::event) {};

    {
        file_watcher watcher(test_dir_, false);
        watcher.start(cb);
        EXPECT_TRUE(watcher.is_watching());
    }

    SUCCEED();
}

TEST_F(FileWatcherTest, MultipleEventsReceived) {
    file_watcher watcher(test_dir_, false);

    int call_count = 0;
    mutex mtx;
    condition_variable cv;

    auto cb = [&](const path&, file_watcher::event) {
        lock<mutex> lk(mtx);
        ++call_count;
        if (call_count >= 2) {
            cv.notify_one();
        }
    };

    EXPECT_TRUE(watcher.start(cb, file_watcher::event::created));

    wait_ms(100);

    filesystem::create_and_write(get_path("multi_a.txt"), "a");
    filesystem::create_and_write(get_path("multi_b.txt"), "b");

    {
        unique_lock<mutex> lk(mtx);
        cv.wait_for(lk, milliseconds(5000), [&] { return call_count >= 2; });
    }

    watcher.stop();
    EXPECT_GE(call_count, 2);
}

TEST_F(FileWatcherTest, SubdirectoryFileCreatedNonRecursive) {
    auto subdir = get_path("subdir_nonrec");
    filesystem::create_directories(subdir);

    file_watcher watcher(test_dir_, false);

    int call_count = 0;
    mutex mtx;
    condition_variable cv;

    auto cb = [&](const path&, file_watcher::event) {
        lock<mutex> lk(mtx);
        ++call_count;
        cv.notify_one();
    };

    EXPECT_TRUE(watcher.start(cb, file_watcher::event::created));

    wait_ms(100);

    filesystem::create_and_write(subdir / path("nested.txt"), "nested");

    {
        unique_lock<mutex> lk(mtx);
        cv.wait_for(lk, milliseconds(2000));
    }

    watcher.stop();
}

TEST_F(FileWatcherTest, SubdirectoryFileCreatedRecursive) {
    auto subdir = get_path("subdir_rec");
    filesystem::create_directories(subdir);

    wait_ms(100);

    file_watcher watcher(test_dir_, true);

    path created_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    mutex mtx;
    condition_variable cv;
    bool event_received = false;

    auto cb = [&](const path& p, file_watcher::event e) {
        lock<mutex> lk(mtx);
        created_path = p;
        captured_event = e;
        event_received = true;
        cv.notify_one();
    };

    EXPECT_TRUE(watcher.start(cb, file_watcher::event::created));

    wait_ms(100);
    filesystem::create_and_write(subdir / path("nested_rec.txt"), "recursive");

    {
        unique_lock<mutex> lk(mtx);
        cv.wait_for(lk, milliseconds(5000), [&] { return event_received; });
    }

    watcher.stop();
}

TEST_F(FileWatcherTest, StopThenRestart) {
    file_watcher watcher(test_dir_, false);

    auto cb = [](const path&, file_watcher::event) {};

    EXPECT_TRUE(watcher.start(cb, file_watcher::event::created));
    watcher.stop();
    EXPECT_FALSE(watcher.is_watching());

    EXPECT_TRUE(watcher.start(cb, file_watcher::event::modified));
    EXPECT_TRUE(watcher.is_watching());
    watcher.stop();
}

TEST_F(FileWatcherTest, UpdateWhileWatchingWithoutCallback) {
    file_watcher watcher(test_dir_, false);

    EXPECT_TRUE(watcher.start(nullptr, file_watcher::event::created));
    EXPECT_TRUE(watcher.is_watching());
    EXPECT_TRUE(watcher.update_watch(file_watcher::event::deleted));
    EXPECT_EQ(watcher.current_events(), file_watcher::event::deleted);
    EXPECT_FALSE(watcher.is_watching());

    EXPECT_TRUE(watcher.start(nullptr, file_watcher::event::deleted));
    EXPECT_TRUE(watcher.update_recursive(true));
    EXPECT_TRUE(watcher.is_recursive());
    EXPECT_FALSE(watcher.is_watching());

    EXPECT_TRUE(watcher.start(nullptr, file_watcher::event::deleted));
    EXPECT_TRUE(watcher.update_recursive(false));
    EXPECT_FALSE(watcher.is_recursive());
    EXPECT_FALSE(watcher.is_watching());
}

TEST_F(FileWatcherTest, RecursiveDirectoryCreationRegistersNewWatches) {
#ifdef NEFORCE_PLATFORM_LINUX
    file_watcher watcher(test_dir_, true);
    watcher_capture capture;

    ASSERT_TRUE(watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                              file_watcher::event::created));

    const auto created_dir = get_path("created_dir");
    ASSERT_TRUE(filesystem::create_directories(created_dir));
    path captured_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    ASSERT_TRUE(capture.wait_for_name("created_dir", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), created_dir.str());

    const auto inner = created_dir / path("inner");
    ASSERT_TRUE(filesystem::create_directories(inner));
    ASSERT_TRUE(capture.wait_for_name("inner", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), inner.str());

    const auto leaf = inner / path("leaf.txt");
    ASSERT_TRUE(filesystem::create_and_write(leaf, "leaf"));
    ASSERT_TRUE(capture.wait_for_name("leaf.txt", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), leaf.str());

    const auto short_parent = get_path("d");
    ASSERT_TRUE(filesystem::create_directories(short_parent));
    ASSERT_TRUE(capture.wait_for_name("d", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), short_parent.str());

    const auto short_child = short_parent / path("e");
    ASSERT_TRUE(filesystem::create_directories(short_child));
    ASSERT_TRUE(capture.wait_for_name("e", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), short_child.str());

    const auto short_file = short_child / path("f");
    ASSERT_TRUE(filesystem::create_and_write(short_file, "short"));
    ASSERT_TRUE(capture.wait_for_name("f", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), short_file.str());

    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, RecursiveStartMapsNestedDirectories) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto nested = get_path("nest");
    const auto deep = nested / path("a") / path("b");
    ASSERT_TRUE(filesystem::create_directories(deep));
    ASSERT_TRUE(filesystem::create_and_write(nested / path("top.txt"), "top"));
    ASSERT_TRUE(filesystem::create_and_write(deep / path("deep.txt"), "deep"));
    ASSERT_EQ(::symlink("a", (nested / path("link")).str().data()), 0);

    file_watcher watcher(test_dir_, true);
    watcher_capture capture;
    ASSERT_TRUE(watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                              file_watcher::event::created));

    const auto probe = deep / path("probe.txt");
    ASSERT_TRUE(filesystem::create_and_write(probe, "probe"));
    path captured_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    ASSERT_TRUE(capture.wait_for_name("probe.txt", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), probe.str());

    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, RecursiveStartMapsLongEntryNames) {
#ifdef NEFORCE_PLATFORM_LINUX
    const string long_name(40, 'l');
    string long_file_name = long_name;
    long_file_name += "f";
    const auto short_dir = get_path("s");
    const auto long_nested = short_dir / path(long_name);
    ASSERT_TRUE(filesystem::create_directories(long_nested));
    ASSERT_TRUE(filesystem::create_directories(get_path(long_name)));
    ASSERT_TRUE(filesystem::create_and_write(short_dir / path(long_file_name), "long"));

    file_watcher watcher(test_dir_, true);
    watcher_capture capture;
    ASSERT_TRUE(watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                              file_watcher::event::created));

    const auto probe = long_nested / path("long_probe.txt");
    ASSERT_TRUE(filesystem::create_and_write(probe, "probe"));
    path captured_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    ASSERT_TRUE(capture.wait_for_name("long_probe.txt", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), probe.str());

    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, RecursiveSubdirectoryRemovalErasesWatch) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto child = get_path("watched_child");
    ASSERT_TRUE(filesystem::create_directories(child));

    file_watcher watcher(test_dir_, true);
    watcher_capture capture;
    ASSERT_TRUE(watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                              file_watcher::event::all));

    ASSERT_TRUE(filesystem::remove_directory(child));
    path captured_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    ASSERT_TRUE(capture.wait_for_event("watched_child", file_watcher::event::deleted, captured_path));
    EXPECT_EQ(captured_path.str(), child.str());

    const auto probe = get_path("after_child_removal.txt");
    ASSERT_TRUE(filesystem::create_and_write(probe, "probe"));
    ASSERT_TRUE(capture.wait_for_name("after_child_removal.txt", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);

    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, WatchedRootRemovalDropsWatch) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto watched = get_path("root_to_remove");
    ASSERT_TRUE(filesystem::create_directories(watched));

    file_watcher watcher(watched, true);
    watcher_capture capture;
    ASSERT_TRUE(watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                              file_watcher::event::all));

    ASSERT_TRUE(filesystem::remove_directory(watched));
    wait_ms(300);
    EXPECT_TRUE(watcher.is_watching());

    watcher.stop();
    EXPECT_FALSE(watcher.is_watching());
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, RelativeShortWatchPathReportsNestedEvents) {
#ifdef NEFORCE_PLATFORM_LINUX
    ASSERT_TRUE(filesystem::create_directories(test_dir_ / path("a") / path("b")));
    const string original = environment::current_directory();
    ASSERT_EQ(::chdir(test_dir_.str().data()), 0);

    file_watcher watcher(path("."), true);
    watcher_capture capture;
    const bool started = watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                                       file_watcher::event::created);

    const int restored = ::chdir(original.data());
    ASSERT_EQ(restored, 0);
    ASSERT_TRUE(started);

    const auto probe = test_dir_ / path("a") / path("b") / path("probe.txt");
    ASSERT_TRUE(filesystem::create_and_write(probe, "probe"));
    path captured_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    ASSERT_TRUE(capture.wait_for_name("probe.txt", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), "./a/b/probe.txt");

    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, RecursiveWatcherSkipsUnreadableSubdirectories) {
#ifdef NEFORCE_PLATFORM_LINUX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const auto blocked = get_path("blocked_dir");
    ASSERT_TRUE(filesystem::create_directories(blocked));
    ASSERT_EQ(::chmod(blocked.str().data(), 0000), 0);

    file_watcher watcher(test_dir_, true);
    watcher_capture capture;
    const bool started = watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                                       file_watcher::event::created);
    ASSERT_EQ(::chmod(blocked.str().data(), 0755), 0);
    ASSERT_TRUE(started);

    const auto probe = get_path("root_probe.txt");
    ASSERT_TRUE(filesystem::create_and_write(probe, "probe"));
    path captured_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    ASSERT_TRUE(capture.wait_for_name("root_probe.txt", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), probe.str());

    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, StartFailsWhenWatchPathWasRemoved) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto directory = get_path("removed_before_start");
    ASSERT_TRUE(filesystem::create_directories(directory));
    file_watcher watcher(directory, false);
    ASSERT_TRUE(filesystem::remove_directory(directory));

    watcher_capture capture;
    EXPECT_FALSE(watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                               file_watcher::event::created));
    EXPECT_FALSE(watcher.is_watching());
    EXPECT_EQ(watcher.current_events(), file_watcher::event::created);
    EXPECT_EQ(watcher.watch_path().str(), directory.str());
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, WatchPathWithTrailingSeparator) {
#ifdef NEFORCE_PLATFORM_LINUX
    const path trailing(test_dir_.str() + "/");
    file_watcher watcher(trailing, false);
    EXPECT_EQ(watcher.watch_path().str(), trailing.str());

    watcher_capture capture;
    ASSERT_TRUE(watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                              file_watcher::event::created));

    const auto probe = get_path("trailing_probe.txt");
    ASSERT_TRUE(filesystem::create_and_write(probe, "probe"));
    path captured_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    ASSERT_TRUE(capture.wait_for_name("trailing_probe.txt", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), probe.str());

    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, RecursiveWatcherHandlesWatchRootRename) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto watched = get_path("watched_root");
    const auto renamed = get_path("watched_root_renamed");
    ASSERT_TRUE(filesystem::create_directories(watched));

    file_watcher watcher(watched, true);
    watcher_capture capture;
    ASSERT_TRUE(watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                              file_watcher::event::created));

    ASSERT_TRUE(filesystem::rename(watched, renamed));
    wait_ms(300);

    const auto probe = renamed / path("probe.txt");
    ASSERT_TRUE(filesystem::create_and_write(probe, "probe"));
    path captured_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    ASSERT_TRUE(capture.wait_for_name("probe.txt", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), (watched / path("probe.txt")).str());

    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, RecursiveNewUnreadableDirectoryWatchFails) {
#ifdef NEFORCE_PLATFORM_LINUX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    file_watcher watcher(test_dir_, true);
    watcher_capture capture;
    ASSERT_TRUE(watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                              file_watcher::event::created));

    const auto blocked = get_path("created_blocked");
    ASSERT_EQ(::mkdir(blocked.str().data(), 0000), 0);
    path captured_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    ASSERT_TRUE(capture.wait_for_name("created_blocked", captured_path, captured_event));
    ASSERT_EQ(::chmod(blocked.str().data(), 0755), 0);
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), blocked.str());

    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, NullCallbackEventsAreIgnored) {
#ifdef NEFORCE_PLATFORM_LINUX
    file_watcher watcher(test_dir_, false);
    ASSERT_TRUE(watcher.start(nullptr, file_watcher::event::created));

    const auto probe = get_path("null_callback.txt");
    ASSERT_TRUE(filesystem::create_and_write(probe, "probe"));
    wait_ms(300);
    EXPECT_TRUE(watcher.is_watching());

    watcher.stop();
    EXPECT_FALSE(watcher.is_watching());
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, WatchThreadSurvivesSignalInterrupts) {
#ifdef NEFORCE_PLATFORM_LINUX
    signal_action_guard guard(SIGUSR1);
    ASSERT_TRUE(guard.installed);

    file_watcher watcher(test_dir_, false);
    watcher_capture capture;
    ASSERT_TRUE(watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                              file_watcher::event::created));

    const auto first = get_path("signal_first.txt");
    ASSERT_TRUE(filesystem::create_and_write(first, "first"));
    path captured_path;
    file_watcher::event captured_event = file_watcher::event::accessed;
    ASSERT_TRUE(capture.wait_for_name("signal_first.txt", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), first.str());

    sigset_t blocked{};
    sigset_t previous_mask{};
    ::sigemptyset(&blocked);
    ::sigaddset(&blocked, SIGUSR1);
    const int block_result = ::pthread_sigmask(SIG_BLOCK, &blocked, &previous_mask);
    if (block_result == 0) {
        for (int index = 0; index < 64; ++index) {
            static_cast<void>(::kill(::getpid(), SIGUSR1));
            wait_ms(2);
        }
    }
    const int unblock_result = ::pthread_sigmask(SIG_SETMASK, &previous_mask, nullptr);
    ASSERT_EQ(block_result, 0);
    ASSERT_EQ(unblock_result, 0);
    EXPECT_TRUE(watcher.is_watching());

    const auto second = get_path("signal_second.txt");
    ASSERT_TRUE(filesystem::create_and_write(second, "second"));
    ASSERT_TRUE(capture.wait_for_name("signal_second.txt", captured_path, captured_event));
    EXPECT_EQ(captured_event, file_watcher::event::created);
    EXPECT_EQ(captured_path.str(), second.str());

    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, StartFailsWhenInotifyDescriptorsUnavailable) {
#ifdef NEFORCE_PLATFORM_LINUX
    struct ::rlimit original{};
    ASSERT_EQ(::getrlimit(RLIMIT_NOFILE, &original), 0);
    file_watcher watcher(test_dir_, false);
    watcher_capture capture;

    struct ::rlimit limited{};
    limited.rlim_cur = 0;
    limited.rlim_max = original.rlim_max;
    ASSERT_EQ(::setrlimit(RLIMIT_NOFILE, &limited), 0);
    const bool started = watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                                       file_watcher::event::created);
    const int restore_result = ::setrlimit(RLIMIT_NOFILE, &original);

    ASSERT_EQ(restore_result, 0);
    EXPECT_FALSE(started);
    EXPECT_FALSE(watcher.is_watching());
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, StartFailsWhenEventDescriptorUnavailable) {
#ifdef NEFORCE_PLATFORM_LINUX
    struct ::rlimit original{};
    ASSERT_EQ(::getrlimit(RLIMIT_NOFILE, &original), 0);
    file_watcher watcher(test_dir_, false);
    watcher_capture capture;

    struct ::rlimit limited{};
    limited.rlim_cur = original.rlim_cur > 256 ? 256 : original.rlim_cur;
    limited.rlim_max = original.rlim_max;
    ASSERT_EQ(::setrlimit(RLIMIT_NOFILE, &limited), 0);

    vector<int> descriptors;
    for (;;) {
        const int fd = ::open("/dev/null", O_RDONLY);
        if (fd < 0) {
            break;
        }
        descriptors.push_back(fd);
    }
    const bool exhausted = !descriptors.empty();
    if (!descriptors.empty()) {
        const int released = descriptors.back();
        descriptors.pop_back();
        static_cast<void>(::close(released));
    }
    const bool started = watcher.start([&capture](const path& p, file_watcher::event e) { capture.record(p, e); },
                                       file_watcher::event::created);
    for (size_t index = 0; index < descriptors.size(); ++index) {
        static_cast<void>(::close(descriptors[index]));
    }
    const int restore_result = ::setrlimit(RLIMIT_NOFILE, &original);

    ASSERT_EQ(restore_result, 0);
    EXPECT_TRUE(exhausted);
    EXPECT_FALSE(started);
    EXPECT_FALSE(watcher.is_watching());
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, DirectorySelfAttributeDoesNotEmitEmptyNameEvent) {
#ifdef NEFORCE_PLATFORM_LINUX
    file_watcher watcher(test_dir_, false);
    mutex mtx;
    condition_variable cv;
    vector<path> captured;

    auto cb = [&](const path& p, file_watcher::event) {
        lock<mutex> lk(mtx);
        captured.push_back(p);
        cv.notify_all();
    };

    ASSERT_TRUE(watcher.start(cb, file_watcher::event::modified));
    wait_ms(100);
    ASSERT_EQ(::chmod(test_dir_.str().data(), 0700), 0);

    const auto target = get_path("after_directory_attrib.txt");
    filesystem::create_and_write(target, "x");
    {
        unique_lock<mutex> lk(mtx);
        ASSERT_TRUE(cv.wait_for(lk, milliseconds(5000), [&] {
            for (size_t i = 0; i < captured.size(); ++i) {
                if (captured[i].filename() == "after_directory_attrib.txt") {
                    return true;
                }
            }
            return false;
        }));
        ASSERT_EQ(captured.size(), 1u);
        EXPECT_EQ(captured[0].filename(), "after_directory_attrib.txt");
    }
    watcher.stop();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileWatcherTest, StaleBufferTailDoesNotEmitPhantomEvent) {
#ifdef NEFORCE_PLATFORM_LINUX
    file_watcher watcher(test_dir_, false);
    mutex mtx;
    condition_variable cv;
    vector<path> captured;
    bool block_first = true;
    bool first_entered = false;
    bool release = false;

    auto cb = [&](const path& p, file_watcher::event) {
        unique_lock<mutex> lk(mtx);
        captured.push_back(p);
        if (block_first) {
            block_first = false;
            first_entered = true;
            cv.notify_all();
            cv.wait(lk, [&] { return release; });
        } else {
            cv.notify_all();
        }
    };

    ASSERT_TRUE(watcher.start([&](const path& p, file_watcher::event e) { cb(p, e); }, file_watcher::event::created));
    ASSERT_TRUE(filesystem::create_and_write(test_dir_ / path("a_000"), "x"));
    {
        unique_lock<mutex> lk(mtx);
        ASSERT_TRUE(cv.wait_for(lk, milliseconds(5000), [&] { return first_entered; }));
    }

    for (int i = 0; i < 200; ++i) {
        string name = "b_";
        name += static_cast<char>('0' + (i / 100));
        name += static_cast<char>('0' + ((i / 10) % 10));
        name += static_cast<char>('0' + (i % 10));
        ASSERT_TRUE(filesystem::create_and_write(test_dir_ / path(name), "x"));
    }
    {
        unique_lock<mutex> lk(mtx);
        release = true;
        cv.notify_all();
    }
    {
        unique_lock<mutex> lk(mtx);
        ASSERT_TRUE(cv.wait_for(lk, milliseconds(5000), [&] { return captured.size() >= 201; }));
    }
    watcher.stop();
    {
        lock<mutex> lk(mtx);
        captured.clear();
    }

    ASSERT_TRUE(watcher.start([&](const path& p, file_watcher::event e) { cb(p, e); }, file_watcher::event::created));
    wait_ms(100);
    ASSERT_TRUE(filesystem::create_and_write(test_dir_ / path("z_000"), "x"));
    {
        unique_lock<mutex> lk(mtx);
        ASSERT_TRUE(cv.wait_for(lk, milliseconds(5000), [&] {
            for (const auto& p: captured) {
                if (p.filename() == "z_000") {
                    return true;
                }
            }
            return false;
        }));
    }
    wait_ms(100);
    watcher.stop();
    {
        lock<mutex> lk(mtx);
        ASSERT_EQ(captured.size(), 1u);
        EXPECT_EQ(captured[0].filename(), "z_000");
    }
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}
