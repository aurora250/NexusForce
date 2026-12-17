#include <NeForce/core/thread/thread_exit_notifier.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    void count_exit(void* count) { ++*static_cast<int*>(count); }

    struct exit_order_entry {
        int id;
        int* order;
        size_t* count;
    };

    void record_exit_order(void* data) {
        auto* entry = static_cast<exit_order_entry*>(data);
        entry->order[(*entry->count)++] = entry->id;
    }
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

TEST(CoreThreadExitNotifierTest, UnsubscribingHeadAndAbsentListeners) {
    int order[4]{};
    size_t count = 0;
    exit_order_entry d0{10, order, &count};
    exit_order_entry d1{20, order, &count};
    exit_order_entry d2{30, order, &count};
    thread_exit_listener a{record_exit_order, &d0, nullptr, nullptr};
    thread_exit_listener b{record_exit_order, &d1, nullptr, nullptr};
    thread_exit_listener c{record_exit_order, &d2, nullptr, nullptr};
    thread_exit_listener unused{record_exit_order, &d0, nullptr, nullptr};
    thread worker([&] {
        thread_exit_notifier::subscribe(&a);
        thread_exit_notifier::subscribe(&b);
        thread_exit_notifier::subscribe(&c);
        thread_exit_notifier::unsubscribe(&unused);
        thread_exit_notifier::unsubscribe(&c);
        thread_exit_notifier::unsubscribe(&c);
        thread_exit_notifier::unsubscribe(&a);
    });
    worker.join();
    ASSERT_EQ(count, 1u);
    EXPECT_EQ(order[0], 20);
    EXPECT_EQ(a.chain, nullptr);
    EXPECT_EQ(b.chain, nullptr);
    EXPECT_EQ(c.chain, nullptr);
    EXPECT_EQ(unused.chain, nullptr);
}

TEST(CoreThreadExitNotifierTest, ListenerCallbacksRunInReverseSubscriptionOrder) {
    int order[3]{};
    size_t count = 0;
    exit_order_entry d0{1, order, &count};
    exit_order_entry d1{2, order, &count};
    exit_order_entry d2{3, order, &count};
    thread_exit_listener a{record_exit_order, &d0, nullptr, nullptr};
    thread_exit_listener b{record_exit_order, &d1, nullptr, nullptr};
    thread_exit_listener c{record_exit_order, &d2, nullptr, nullptr};
    thread worker([&] {
        thread_exit_notifier::subscribe(&a);
        thread_exit_notifier::subscribe(&b);
        thread_exit_notifier::subscribe(&c);
        EXPECT_EQ(count, 0u);
    });
    worker.join();
    ASSERT_EQ(count, 3u);
    EXPECT_EQ(order[0], 3);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 1);
}
