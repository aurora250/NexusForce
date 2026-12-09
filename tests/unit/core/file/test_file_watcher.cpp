#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/file_watcher.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class FileWatcherTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_watcher_test");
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
