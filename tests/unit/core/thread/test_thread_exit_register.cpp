#include <NeForce/core/thread/thread_exit_register.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct callback_node : thread_exit_elt {
        int id_;
        int* order_;
        size_t* count_;
    };

    void record_exit(void* address) {
        auto& node = *static_cast<callback_node*>(static_cast<thread_exit_elt*>(address));
        node.order_[(*node.count_)++] = node.id_;
    }
} // namespace


TEST(CoreThreadExitRegisterTest, InvokesCallbacksOnceInReverseRegistrationOrder) {
    int order[3]{};
    size_t count = 0;
    bool deferred = false;
    callback_node a{{}, 1, order, &count};
    callback_node b{{}, 2, order, &count};
    callback_node c{{}, 3, order, &count};
    thread worker([&] {
        thread_exit_register(&a, record_exit);
        thread_exit_register(&b, record_exit);
        thread_exit_register(&c, record_exit);
        deferred = (count == 0);
    });
    worker.join();
    EXPECT_TRUE(deferred);
    ASSERT_EQ(count, 3u);
    EXPECT_EQ(order[0], 3);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 1);
}

TEST(CoreThreadExitRegisterTest, ThreadWithoutRegisteredCallbacksExitsCleanly) {
    atomic<int> completed{0};
    thread worker([&] {
        thread worker_inner([&] { completed.fetch_add(1); });
        worker_inner.join();
        completed.fetch_add(1);
    });
    worker.join();
    EXPECT_EQ(completed.load(), 2);
}
