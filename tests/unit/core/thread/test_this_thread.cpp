#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ThisThreadTest, GetId) {
    const auto main_id = this_thread::id();
    thread::id worker_id;
    thread worker([&] { worker_id = this_thread::id(); });
    const auto created_id = worker.get_id();
    worker.join();
    EXPECT_EQ(worker_id, created_id);
    EXPECT_NE(worker_id, main_id);
    EXPECT_EQ(this_thread::id(), main_id);
}

TEST(ThisThreadTest, WorkerNameRoundTripsWithoutChangingCallingThread) {
    char before[64]{};
    const bool caller_has_name = this_thread::name(before, sizeof(before));
    char worker_name[64]{};
    bool set = false;
    bool read = false;
    thread worker([&] {
        set = this_thread::set_name("nf-unit-worker");
        read = this_thread::name(worker_name, sizeof(worker_name));
    });
    worker.join();
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (!read) {
        GTEST_SKIP() << "Thread descriptions are unavailable";
    }
#endif
    EXPECT_TRUE(set);
    ASSERT_TRUE(read);
    EXPECT_STREQ(worker_name, "nf-unit-worker");
    if (caller_has_name) {
        char after[64]{};
        EXPECT_TRUE(this_thread::name(after, sizeof(after)));
        EXPECT_STREQ(after, before);
    }
}
