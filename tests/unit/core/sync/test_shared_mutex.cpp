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
