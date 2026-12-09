#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class FileLockerTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_locker_test");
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

    path test_dir_;
};

TEST_F(FileLockerTest, Constructor) {
    auto p = get_path("ctor_test.txt");
    filesystem::create_and_write(p, "locker constructor test");

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    SUCCEED();
}

TEST_F(FileLockerTest, LockRegion) {
    auto p = get_path("lock_region.txt");
    filesystem::create_and_write(p, string(200, 'X'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock(0, 100, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock(0, 100));
}

TEST_F(FileLockerTest, LockWholeFile) {
    auto p = get_path("lock_whole.txt");
    filesystem::create_and_write(p, "lock entire file test data");

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock_whole(file_lock::exclusive));
    EXPECT_TRUE(locker.unlock_whole());
}

TEST_F(FileLockerTest, LockZeroLength) {
    auto p = get_path("lock_zero.txt");
    filesystem::create_and_write(p, string(100, 'Z'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock(50, 0, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock(50, 0));
}

TEST_F(FileLockerTest, LockSharedMode) {
    auto p = get_path("lock_shared.txt");
    filesystem::create_and_write(p, string(100, 'S'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock(0, 50, file_lock::shared));
    EXPECT_TRUE(locker.unlock(0, 50));
}

TEST_F(FileLockerTest, LockExclusiveMode) {
    auto p = get_path("lock_exclusive.txt");
    filesystem::create_and_write(p, string(100, 'E'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock(0, 50, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock(0, 50));
}

TEST_F(FileLockerTest, Unlock) {
    auto p = get_path("unlock_test.txt");
    filesystem::create_and_write(p, string(100, 'U'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock(10, 80, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock(10, 80));
}

TEST_F(FileLockerTest, LockMultipleRegions) {
    auto p = get_path("lock_multi.txt");
    filesystem::create_and_write(p, string(200, 'M'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock(0, 50, file_lock::exclusive));
    EXPECT_TRUE(locker.lock(100, 50, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock(0, 50));
    EXPECT_TRUE(locker.unlock(100, 50));
}

TEST_F(FileLockerTest, TryLockSuccess) {
    auto p = get_path("try_lock_ok.txt");
    filesystem::create_and_write(p, string(100, 'T'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.try_lock(0, 100, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock(0, 100));
}

TEST_F(FileLockerTest, TryLockShared) {
    auto p = get_path("try_lock_shared.txt");
    filesystem::create_and_write(p, string(100, 'T'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.try_lock(0, 100, file_lock::shared));
    EXPECT_TRUE(locker.unlock(0, 100));
}

TEST_F(FileLockerTest, IsLockedFalse) {
    auto p = get_path("is_locked_false.txt");
    filesystem::create_and_write(p, string(100, 'I'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    file_lock lock_out = file_lock::exclusive;
    EXPECT_FALSE(locker.is_locked(0, 100, &lock_out));
}

TEST_F(FileLockerTest, IsLockedTrueExclusive) {
    auto p = get_path("is_locked_true.txt");
    filesystem::create_and_write(p, string(100, 'I'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock(0, 100, file_lock::exclusive));

#ifdef NEFORCE_PLATFORM_WINDOWS
    bool is_locked = locker.is_locked(0, 100, nullptr);
    EXPECT_TRUE(locker.unlock(0, 100));
    EXPECT_TRUE(is_locked);
#else
    EXPECT_TRUE(locker.unlock(0, 100));
#endif
}

TEST_F(FileLockerTest, IsLockedNullOutput) {
    auto p = get_path("is_locked_null.txt");
    filesystem::create_and_write(p, string(100, 'N'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_FALSE(locker.is_locked(0, 100, nullptr));

    EXPECT_TRUE(locker.lock(0, 100, file_lock::exclusive));
#ifdef NEFORCE_PLATFORM_WINDOWS
    bool locked = locker.is_locked(0, 100, nullptr);
    EXPECT_TRUE(locker.unlock(0, 100));
    EXPECT_TRUE(locked);
#else
    EXPECT_TRUE(locker.unlock(0, 100));
#endif
}

TEST_F(FileLockerTest, LockNegativeOffset) {
    auto p = get_path("lock_neg_offset.txt");
    filesystem::create_and_write(p, "data");

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_FALSE(locker.lock(-1, 10, file_lock::exclusive));
}

TEST_F(FileLockerTest, LockNegativeLength) {
    auto p = get_path("lock_neg_length.txt");
    filesystem::create_and_write(p, "data");

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_FALSE(locker.lock(0, -1, file_lock::exclusive));
}

TEST_F(FileLockerTest, UnlockNegativeOffset) {
    auto p = get_path("unlock_neg.txt");
    filesystem::create_and_write(p, "data");

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_FALSE(locker.unlock(-1, 10));
}

TEST_F(FileLockerTest, UnlockNegativeLength) {
    auto p = get_path("unlock_neg_len.txt");
    filesystem::create_and_write(p, "data");

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_FALSE(locker.unlock(0, -1));
}

TEST_F(FileLockerTest, LockThenRelockSameRegion) {
    auto p = get_path("relock_same.txt");
    filesystem::create_and_write(p, string(100, 'R'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock(0, 50, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock(0, 50));
    EXPECT_TRUE(locker.lock(0, 50, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock(0, 50));
}

TEST_F(FileLockerTest, LockWholeFileShortcut) {
    auto p = get_path("lock_whole_shortcut.txt");
    filesystem::create_and_write(p, string(50, 'W'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock_whole(file_lock::shared));
    EXPECT_TRUE(locker.unlock_whole());
}

TEST_F(FileLockerTest, UnlockWholeFileShortcut) {
    auto p = get_path("unlock_whole_shortcut.txt");
    filesystem::create_and_write(p, string(50, 'U'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    EXPECT_TRUE(locker.lock(0, 50, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock_whole());
}

TEST_F(FileLockerTest, TryLockContention) {
    auto p = get_path("try_lock_contention.txt");
    filesystem::create_and_write(p, string(100, 'C'));

    file f1(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker1(f1.native_handle());

    EXPECT_TRUE(locker1.lock(0, 100, file_lock::exclusive));

    file f2(p, false, file_access::read, file_shared::share_read);
    file_locker locker2(f2.native_handle());

    EXPECT_FALSE(locker2.try_lock(0, 100, file_lock::exclusive));

    EXPECT_TRUE(locker1.unlock(0, 100));
}

class FileLockGuardTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_lockguard_test");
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

    path test_dir_;
};

TEST_F(FileLockGuardTest, ConstructorLocks) {
    auto p = get_path("guard_ctor.txt");
    filesystem::create_and_write(p, string(100, 'G'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    {
        file_lock_guard guard(locker, 0, 100, file_lock::exclusive);
        EXPECT_TRUE(guard.is_locked());
    }
}

TEST_F(FileLockGuardTest, DestructorUnlocks) {
    auto p = get_path("guard_dtor.txt");
    filesystem::create_and_write(p, string(100, 'D'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    {
        file_lock_guard guard(locker, 0, 100, file_lock::exclusive);
        EXPECT_TRUE(guard.is_locked());
    }

    EXPECT_TRUE(locker.try_lock(0, 100, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock(0, 100));
}

TEST_F(FileLockGuardTest, ManualUnlock) {
    auto p = get_path("guard_manual_unlock.txt");
    filesystem::create_and_write(p, string(100, 'M'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    file_lock_guard guard(locker, 0, 100, file_lock::exclusive);
    EXPECT_TRUE(guard.is_locked());

    EXPECT_TRUE(guard.unlock());
    EXPECT_FALSE(guard.is_locked());
}

TEST_F(FileLockGuardTest, UnlockWhenNotLocked) {
    auto p = get_path("guard_unlock_not_locked.txt");
    filesystem::create_and_write(p, string(100, 'N'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    file_lock_guard guard(locker, 0, 100, file_lock::exclusive);
    EXPECT_TRUE(guard.is_locked());

    EXPECT_TRUE(guard.unlock());
    EXPECT_FALSE(guard.unlock());
}

TEST_F(FileLockGuardTest, DoubleDestructorSafe) {
    auto p = get_path("guard_double_dtor.txt");
    filesystem::create_and_write(p, string(100, 'S'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    {
        file_lock_guard guard(locker, 0, 100, file_lock::exclusive);
        EXPECT_TRUE(guard.is_locked());
        guard.unlock();
    }

    SUCCEED();
}

TEST_F(FileLockGuardTest, SharedLock) {
    auto p = get_path("guard_shared.txt");
    filesystem::create_and_write(p, string(100, 'S'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    {
        file_lock_guard guard(locker, 0, 100, file_lock::shared);
        EXPECT_TRUE(guard.is_locked());
    }
}

TEST_F(FileLockGuardTest, IsLocked) {
    auto p = get_path("guard_is_locked.txt");
    filesystem::create_and_write(p, string(100, 'I'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    file_lock_guard guard(locker, 0, 100, file_lock::exclusive);
    EXPECT_TRUE(guard.is_locked());

    guard.unlock();
    EXPECT_FALSE(guard.is_locked());
}

TEST_F(FileLockGuardTest, PartialFileLock) {
    auto p = get_path("guard_partial.txt");
    filesystem::create_and_write(p, string(200, 'P'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());

    {
        file_lock_guard guard(locker, 50, 100, file_lock::exclusive);
        EXPECT_TRUE(guard.is_locked());
    }

    EXPECT_TRUE(locker.try_lock(50, 100, file_lock::exclusive));
    EXPECT_TRUE(locker.unlock(50, 100));
}
