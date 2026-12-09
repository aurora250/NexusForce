#include <NeForce/core/sync/named_mutex.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class NamedMutexTest : public ::testing::Test {
protected:
    void TearDown() override {
        if (!mutex_name_.empty()) {
            named_mutex::remove(mutex_name_);
        }
    }
    string mutex_name_{"neforce_test_mutex_" + to_string(process::current_id())};
};

TEST_F(NamedMutexTest, CreateMutex) {
    EXPECT_NO_THROW({
        named_mutex mtx(mutex_name_, true);
        EXPECT_TRUE(mtx.is_valid());
        EXPECT_EQ(mtx.name(), mutex_name_);
    });
}

TEST_F(NamedMutexTest, LockUnlock) {
    named_mutex mtx(mutex_name_, true);
    EXPECT_NO_THROW(mtx.lock());
    EXPECT_NO_THROW(mtx.unlock());
}

TEST_F(NamedMutexTest, TryLock) {
    named_mutex mtx(mutex_name_, true);
    EXPECT_TRUE(mtx.try_lock());
    mtx.unlock();
}

TEST_F(NamedMutexTest, MoveSemantics) {
    named_mutex mtx1(mutex_name_, true);
    EXPECT_TRUE(mtx1.is_valid());
    named_mutex mtx2(move(mtx1));
    EXPECT_TRUE(mtx2.is_valid());
    EXPECT_FALSE(mtx1.is_valid());
}

TEST_F(NamedMutexTest, MovedFromIsInvalidAndUnnamed) {
    named_mutex mtx1(mutex_name_, true);
    named_mutex mtx2(move(mtx1));

    EXPECT_FALSE(mtx1.is_valid());
    EXPECT_TRUE(mtx1.name().empty());
    EXPECT_EQ(mtx2.name(), mutex_name_);
}

TEST_F(NamedMutexTest, DefaultConstructedIsInvalidAndUnnamed) {
    named_mutex mtx;

    EXPECT_FALSE(mtx.is_valid());
    EXPECT_TRUE(mtx.name().empty());
    EXPECT_FALSE(mtx.try_lock());
}
