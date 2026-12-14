#include <NeForce/core/thread/thread_exit_notifier.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    void count_exit(void* count) { ++*static_cast<int*>(count); }
} // namespace


TEST(CoreThreadExitNotifierTest, UnsubscribingMiddleListenerLeavesOthersRegistered) {
    int first = 0;
    int middle = 0;
    int last = 0;
    thread_exit_listener a{count_exit, &first, nullptr, nullptr};
    thread_exit_listener b{count_exit, &middle, nullptr, nullptr};
    thread_exit_listener c{count_exit, &last, nullptr, nullptr};
    bool deferred = false;
    thread worker([&] {
        thread_exit_notifier::subscribe(&a);
        thread_exit_notifier::subscribe(&b);
        thread_exit_notifier::subscribe(&c);
        thread_exit_notifier::unsubscribe(&b);
        thread_exit_notifier::unsubscribe(&b);
        deferred = (first == 0 && middle == 0 && last == 0);
    });
    worker.join();
    EXPECT_TRUE(deferred);
    EXPECT_EQ(first, 1);
    EXPECT_EQ(middle, 0);
    EXPECT_EQ(last, 1);
    EXPECT_EQ(a.chain, nullptr);
    EXPECT_EQ(b.chain, nullptr);
    EXPECT_EQ(c.chain, nullptr);
}
