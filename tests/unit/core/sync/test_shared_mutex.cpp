#include <NeForce/core/sync/shared_mutex.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreSharedMutexTest, ReadLockAllowsAReaderAndExcludesAWriter) {
    shared_mutex mtx;
    bool shared_result = false;
    bool exclusive_result = true;
    {
        shared_lock<shared_mutex> reader(mtx);
        ASSERT_TRUE(reader.owns_lock());
        thread worker([&] {
            exclusive_result = mtx.try_lock();
            if (exclusive_result) {
                mtx.unlock();
            }
            shared_result = mtx.try_lock_shared();
            if (shared_result) {
                mtx.unlock_shared();
            }
        });
        worker.join();
    }
    EXPECT_FALSE(exclusive_result);
    EXPECT_TRUE(shared_result);
    ASSERT_TRUE(mtx.try_lock());
    mtx.unlock();
}

TEST(CoreSharedMutexTest, ExclusiveLockExcludesAReaderAndMoveKeepsOwnership) {
    shared_mutex mtx;
    bool acquired = true;
    {
        lock<shared_mutex> writer(mtx);
        thread worker([&] {
            acquired = mtx.try_lock_shared();
            if (acquired) {
                mtx.unlock_shared();
            }
        });
        worker.join();
    }
    EXPECT_FALSE(acquired);
    shared_lock<shared_mutex> source(mtx);
    shared_lock<shared_mutex> moved(neforce::move(source));
    EXPECT_FALSE(source.owns_lock());
    ASSERT_TRUE(moved.owns_lock());
    moved.unlock();
    EXPECT_FALSE(moved.owns_lock());
    EXPECT_TRUE(moved.try_lock());
}

TEST(CoreSharedMutexTest, SharedLockUnmanagedAndQuietOperations) {
    shared_lock<shared_mutex> empty;
    EXPECT_FALSE(empty.owns_lock());
    EXPECT_EQ(empty.mutex(), nullptr);
    EXPECT_NO_THROW(empty.lock());
    EXPECT_FALSE(empty.owns_lock());
    EXPECT_NO_THROW(empty.unlock());
    EXPECT_FALSE(empty.try_lock());
    EXPECT_EQ(empty.release(), nullptr);

    shared_mutex mtx;
    shared_lock<shared_mutex> deferred(mtx, lock_defer_tag{});
    deferred.unlock();
    EXPECT_FALSE(deferred.owns_lock());
    deferred.lock();
    EXPECT_TRUE(deferred.owns_lock());
    deferred.lock();
    EXPECT_TRUE(deferred.owns_lock());
    EXPECT_TRUE(deferred.try_lock());
    deferred.unlock();
    EXPECT_FALSE(deferred.owns_lock());
    deferred.unlock();
    EXPECT_FALSE(deferred.owns_lock());
    EXPECT_TRUE(deferred.try_lock());
    deferred.unlock();

    shared_lock<shared_mutex> quiet(mtx, lock_quiet_tag{});
    EXPECT_TRUE(quiet.owns_lock());
    shared_lock<shared_mutex> assigned;
    assigned = move(quiet);
    EXPECT_TRUE(assigned.owns_lock());
    EXPECT_FALSE(quiet.owns_lock());
    assigned = move(assigned);
    EXPECT_TRUE(assigned.owns_lock());
    shared_lock<shared_mutex> other(mtx, lock_defer_tag{});
    other.lock();
    assigned.unlock();
    assigned = move(other);
    EXPECT_TRUE(assigned.owns_lock());
    EXPECT_FALSE(other.owns_lock());
    shared_mutex* released = assigned.release();
    EXPECT_EQ(released, &mtx);
    EXPECT_FALSE(assigned.owns_lock());
    EXPECT_TRUE(mtx.try_lock_shared());
    mtx.unlock_shared();
}
