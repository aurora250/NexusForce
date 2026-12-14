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
