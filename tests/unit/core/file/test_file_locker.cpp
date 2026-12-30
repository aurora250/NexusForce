#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/process.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <sys/types.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif
using namespace neforce;

namespace {
#ifdef NEFORCE_PLATFORM_POSIX
    class lock_holder_process {
    public:
        lock_holder_process() = default;
        lock_holder_process(const lock_holder_process&) = delete;
        lock_holder_process& operator=(const lock_holder_process&) = delete;
        ~lock_holder_process() { stop(); }

        bool start(const path& p, const file_lock mode) {
            int ready[2] = {-1, -1};
            int release[2] = {-1, -1};
            if (::pipe(ready) != 0) {
                return false;
            }
            if (::pipe(release) != 0) {
                ::close(ready[0]);
                ::close(ready[1]);
                return false;
            }
            const ::pid_t pid = ::fork();
            if (pid < 0) {
                ::close(ready[0]);
                ::close(ready[1]);
                ::close(release[0]);
                ::close(release[1]);
                return false;
            }
            if (pid == 0) {
                ::close(ready[0]);
                ::close(release[1]);
                char ok = 0;
                {
                    file holder;
                    if (holder.open(p, false, file_access::read_write, file_shared::share_read)) {
                        file_locker locker(holder.native_handle());
                        if (locker.try_lock(0, 100, mode)) {
                            ok = 1;
                        }
                    }
                    (void) ::write(ready[1], &ok, 1);
                    char token = 0;
                    (void) ::read(release[0], &token, 1);
                }
                ::_exit(ok == 1 ? 0 : 1);
            }
            ::close(ready[1]);
            ::close(release[0]);
            char ok = 0;
            const auto got = ::read(ready[0], &ok, 1);
            ::close(ready[0]);
            if (got != 1 || ok != 1) {
                ::close(release[1]);
                int status = 0;
                (void) ::waitpid(pid, &status, 0);
                return false;
            }
            pid_ = pid;
            release_fd_ = release[1];
            return true;
        }

        void stop() {
            if (release_fd_ >= 0) {
                const char token = 1;
                (void) ::write(release_fd_, &token, 1);
                ::close(release_fd_);
                release_fd_ = -1;
            }
            if (pid_ > 0) {
                int status = 0;
                (void) ::waitpid(pid_, &status, 0);
                pid_ = -1;
            }
        }

    private:
        ::pid_t pid_ = -1;
        int release_fd_ = -1;
    };
#endif
} // namespace


class FileLockerTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_locker_test_" + to_string(process::current_id()));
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

TEST_F(FileLockerTest, MoveConstructedLockerUsesOriginalHandle) {
    auto p = get_path("locker_move_ctor.txt");
    filesystem::create_and_write(p, string(100, 'M'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker original(f.native_handle());
    file_locker moved(move(original));

    EXPECT_TRUE(moved.lock(0, 50, file_lock::exclusive));
    EXPECT_TRUE(moved.unlock(0, 50));
}

TEST_F(FileLockerTest, MoveAssignedLockerUsesNewHandle) {
    auto p1 = get_path("locker_move_assign_a.txt");
    auto p2 = get_path("locker_move_assign_b.txt");
    filesystem::create_and_write(p1, string(100, 'A'));
    filesystem::create_and_write(p2, string(100, 'B'));

    file f1(p1, false, file_access::read_write, file_shared::share_read);
    file f2(p2, false, file_access::read_write, file_shared::share_read);
    file_locker source(f1.native_handle());
    file_locker target(f2.native_handle());
    target = move(source);

    EXPECT_TRUE(target.lock_whole(file_lock::exclusive));
    EXPECT_TRUE(target.unlock_whole());
}

TEST_F(FileLockerTest, IsLockedInvalidHandleReportsFalse) {
#ifdef NEFORCE_PLATFORM_POSIX
    file_locker locker(static_cast<file_locker::native_handle_type>(-1));
    file_lock lock_out = file_lock::exclusive;
    EXPECT_FALSE(locker.is_locked(0, 100, &lock_out));
    EXPECT_FALSE(locker.is_locked(0, 100, nullptr));
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FileLockerTest, IsLockedDetectsExclusiveLockFromOtherProcess) {
#ifdef NEFORCE_PLATFORM_POSIX
    auto p = get_path("is_locked_other_exclusive.txt");
    filesystem::create_and_write(p, string(100, 'E'));
    lock_holder_process holder;
    ASSERT_TRUE(holder.start(p, file_lock::exclusive));

    file f(p, false, file_access::read, file_shared::share_read);
    ASSERT_TRUE(f.is_opened());
    file_locker locker(f.native_handle());
    file_lock lock_out = file_lock::shared;
    EXPECT_TRUE(locker.is_locked(0, 100, &lock_out));
    EXPECT_EQ(lock_out, file_lock::exclusive);
    EXPECT_TRUE(locker.is_locked(0, 100, nullptr));

    holder.stop();
    EXPECT_FALSE(locker.is_locked(0, 100, &lock_out));
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FileLockerTest, IsLockedDetectsSharedLockFromOtherProcess) {
#ifdef NEFORCE_PLATFORM_POSIX
    auto p = get_path("is_locked_other_shared.txt");
    filesystem::create_and_write(p, string(100, 'S'));
    lock_holder_process holder;
    ASSERT_TRUE(holder.start(p, file_lock::shared));

    file f(p, false, file_access::read, file_shared::share_read);
    ASSERT_TRUE(f.is_opened());
    file_locker locker(f.native_handle());
    file_lock lock_out = file_lock::exclusive;
    EXPECT_TRUE(locker.is_locked(0, 100, &lock_out));
    EXPECT_EQ(lock_out, file_lock::shared);
    EXPECT_TRUE(locker.is_locked(0, 100, nullptr));

    holder.stop();
    EXPECT_FALSE(locker.is_locked(0, 100, &lock_out));
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FileLockerTest, TryLockSharedSucceedsAgainstSharedHolder) {
#ifdef NEFORCE_PLATFORM_POSIX
    auto p = get_path("try_lock_shared_holder.txt");
    filesystem::create_and_write(p, string(100, 'H'));
    lock_holder_process holder;
    ASSERT_TRUE(holder.start(p, file_lock::shared));

    file f(p, false, file_access::read_write, file_shared::share_read);
    ASSERT_TRUE(f.is_opened());
    file_locker locker(f.native_handle());
    EXPECT_FALSE(locker.try_lock(0, 100, file_lock::exclusive));
    EXPECT_TRUE(locker.try_lock(0, 100, file_lock::shared));
    EXPECT_TRUE(locker.unlock(0, 100));
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

class FileLockGuardTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_lockguard_test_" + to_string(process::current_id()));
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

TEST_F(FileLockGuardTest, ConstructionFailureLeavesGuardUnlocked) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    file_locker locker(static_cast<file_locker::native_handle_type>(INVALID_HANDLE_VALUE));
#else
    file_locker locker(static_cast<file_locker::native_handle_type>(-1));
#endif
    {
        file_lock_guard guard(locker, 0, 100, file_lock::exclusive);
        EXPECT_FALSE(guard.is_locked());
        EXPECT_FALSE(guard.unlock());
    }
}

TEST_F(FileLockGuardTest, UnlockFailureKeepsGuardLocked) {
    auto p = get_path("guard_unlock_failure.txt");
    filesystem::create_and_write(p, string(100, 'F'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_locker locker(f.native_handle());
    {
        file_lock_guard guard(locker, 0, 100, file_lock::exclusive);
        ASSERT_TRUE(guard.is_locked());
        f.close();
        EXPECT_FALSE(guard.unlock());
        EXPECT_TRUE(guard.is_locked());
    }
}
