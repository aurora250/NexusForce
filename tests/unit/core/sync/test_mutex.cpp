#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreMutexTest, GuardReleasesLockForAnotherThread) {
    mutex mtx;
    auto contender = [&mtx](bool& acquired) {
        acquired = mtx.try_lock();
        if (acquired) {
            mtx.unlock();
        }
    };
    bool acquired = true;
    {
        lock<mutex> guard(mtx);
        thread worker(contender, ref(acquired));
        worker.join();
        EXPECT_FALSE(acquired);
    }
    thread worker(contender, ref(acquired));
    worker.join();
    EXPECT_TRUE(acquired);
}

TEST(CoreMutexTest, DeferredUniqueLockCanBeMovedAndReacquired) {
    mutex mtx;
    unique_lock<mutex> held(mtx, lock_defer_tag{});
    EXPECT_FALSE(held.owns_lock());
    ASSERT_TRUE(held.try_lock());
    unique_lock<mutex> moved(neforce::move(held));
    EXPECT_FALSE(held.owns_lock());
    ASSERT_TRUE(moved.owns_lock());
    moved.unlock_quiet();
    EXPECT_FALSE(moved.owns_lock());
    EXPECT_TRUE(moved.try_lock());
}

TEST(CoreMutexTest, RecursiveMutexRequiresMatchingUnlocks) {
    recursive_mutex mtx;
    mtx.lock();
    const bool nested = mtx.try_lock();
    EXPECT_TRUE(nested);
    if (nested) {
        mtx.unlock();
    }
    bool acquired = true;
    thread worker([&] {
        acquired = mtx.try_lock();
        if (acquired) {
            mtx.unlock();
        }
    });
    worker.join();
    mtx.unlock();
    EXPECT_FALSE(acquired);
    ASSERT_TRUE(mtx.try_lock());
    mtx.unlock();
}

TEST(CoreMutexTest, UniqueLockUnmanagedQuietAndMoveAssignment) {
    unique_lock<mutex> empty;
    EXPECT_FALSE(empty.owns_lock());
    EXPECT_EQ(empty.mutex(), nullptr);
    EXPECT_NO_THROW(empty.lock_quiet());
    EXPECT_FALSE(empty.owns_lock());
    EXPECT_NO_THROW(empty.unlock_quiet());
    EXPECT_FALSE(empty.try_lock());
    EXPECT_EQ(empty.release(), nullptr);

    mutex mtx;
    unique_lock<mutex> deferred(mtx, lock_defer_tag{});
    deferred.unlock_quiet();
    EXPECT_FALSE(deferred.owns_lock());
    deferred.lock_quiet();
    EXPECT_TRUE(deferred.owns_lock());
    deferred.lock_quiet();
    EXPECT_TRUE(deferred.owns_lock());
    EXPECT_TRUE(deferred.try_lock());
    deferred.unlock_quiet();
    EXPECT_FALSE(deferred.owns_lock());
    deferred.unlock_quiet();
    EXPECT_FALSE(deferred.owns_lock());
    EXPECT_TRUE(deferred.try_lock());
    EXPECT_TRUE(deferred.owns_lock());
    deferred.unlock_quiet();

    unique_lock<mutex> quiet_ctor(mtx, lock_quiet_tag{});
    EXPECT_TRUE(quiet_ctor.owns_lock());
    unique_lock<mutex> assigned;
    assigned = move(quiet_ctor);
    EXPECT_FALSE(quiet_ctor.owns_lock());
    EXPECT_TRUE(assigned.owns_lock());
    assigned = move(assigned);
    EXPECT_TRUE(assigned.owns_lock());
    assigned.unlock_quiet();
    unique_lock<mutex> other(mtx, lock_defer_tag{});
    other.lock_quiet();
    assigned = move(other);
    EXPECT_TRUE(assigned.owns_lock());
    EXPECT_FALSE(other.owns_lock());
    mutex* released = assigned.release();
    EXPECT_EQ(released, &mtx);
    EXPECT_FALSE(assigned.owns_lock());
    mtx.unlock();
    EXPECT_TRUE(mtx.try_lock());
    mtx.unlock();
}
