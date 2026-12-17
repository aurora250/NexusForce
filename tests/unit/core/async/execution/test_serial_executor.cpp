#include <NeForce/core/async/execution/serial_executor.hpp>
#include <NeForce/core/async/execution/thread_pool.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(StrandTest, Post) {
    reactor ctx;
    serial_executor str(ctx);
    int count = 0;
    str.post([&] { ++count; });
    ctx.run_one(1);
    EXPECT_EQ(count, 1);
}

TEST(StrandTest, Dispatch) {
    reactor ctx;
    serial_executor str(ctx);
    int count = 0;
    str.dispatch([&] { ++count; });
    EXPECT_EQ(count, 1);
}

TEST(StrandTest, DispatchRethrowsHandlerFailureToTheCaller) {
    reactor ctx;
    serial_executor str(ctx);

    EXPECT_THROW(str.dispatch([] { NEFORCE_THROW_EXCEPTION(value_exception("handler failed")); }), value_exception);

    int ran = 0;
    str.dispatch([&ran] { ++ran; });
    EXPECT_EQ(ran, 1);
}

TEST(StrandTest, DispatchRethrowsForeignExceptionAsValueException) {
    reactor ctx;
    serial_executor str(ctx);

    EXPECT_THROW(str.dispatch([] { throw 42; }), value_exception);

    int ran = 0;
    str.dispatch([&ran] { ++ran; });
    EXPECT_EQ(ran, 1);
}

TEST(StrandTest, DispatchKeepsQueuedHandlersRunnableAfterFailure) {
    reactor ctx;
    serial_executor str(ctx);

    EXPECT_THROW(str.dispatch([] { NEFORCE_THROW_EXCEPTION(value_exception("handler failed")); }), value_exception);

    int queued = 0;
    str.post([&queued] { ++queued; });
    ctx.run();
    EXPECT_EQ(queued, 1);
}

TEST(StrandTest, ForeignExceptionInQueuedHandlerDoesNotLockTheStrand) {
    reactor ctx;
    serial_executor str(ctx);

    ignore = str.post([] { throw 7; });
    ctx.run();

    int ran = 0;
    str.post([&ran] { ++ran; });
    ctx.run();
    EXPECT_EQ(ran, 1);
}

TEST(StrandTest, ConcurrentPostsAreNotLost) {
    reactor ctx;
    serial_executor str(ctx);
    reactor::work guard(ctx);

    constexpr int producer_count = 4;
    constexpr int per_producer = 5000;
    constexpr int total = producer_count * per_producer;
    atomic<int> delivered{0};

    vector<thread> producers;
    producers.reserve(producer_count);
    for (int i = 0; i < producer_count; ++i) {
        producers.emplace_back([&] {
            for (int j = 0; j < per_producer; ++j) {
                str.post([&] {
                    if (delivered.fetch_add(1, memory_order_relaxed) + 1 == total) {
                        ctx.stop();
                    }
                });
            }
        });
    }

    ctx.run();
    for (auto& producer: producers) {
        producer.join();
    }
    EXPECT_EQ(delivered.load(memory_order_relaxed), total);
}

TEST(StrandTest, Serialization) {
    reactor ctx;
    serial_executor str(ctx);
    atomic<int> running{0};
    atomic<int> max_concurrent{0};

    for (int i = 0; i < 100; ++i) {
        str.post([&] {
            int cur = running.fetch_add(1, memory_order_relaxed) + 1;
            int prev = max_concurrent.load(memory_order_relaxed);
            while (cur > prev &&
                   !max_concurrent.compare_exchange_weak(prev, cur, memory_order_relaxed, memory_order_relaxed)) {
            }
            this_thread::relax();
            running.fetch_sub(1, memory_order_relaxed);
        });
    }
    ctx.run();
    EXPECT_EQ(max_concurrent.load(), 1);
}


TEST(SerialExecutorTest, ExecutesInFifoOrder) {
    reactor ctx;
    serial_executor serial(ctx);
    vector<int> order;
    serial.execute([&] { order.push_back(1); });
    serial.execute([&] { order.push_back(2); });
    serial.execute([&] { order.push_back(3); });
    static_cast<void>(ctx.run_one(0));
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 1);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 3);
}

TEST(SerialExecutorTest, HandlersNeverRunConcurrently) {
    thread_pool pool;
    ASSERT_TRUE(pool.start(4));
    serial_executor serial(any_executor(pool.get_executor()));
    atomic<int> running{0};
    atomic<int> max_running{0};
    atomic<int> done{0};
    for (int i = 0; i < 64; ++i) {
        serial.execute([&] {
            const int current = running.fetch_add(1) + 1;
            int previous = max_running.load();
            while (current > previous && !max_running.compare_exchange_weak(previous, current)) {
            }
            running.fetch_sub(1);
            done.fetch_add(1);
        });
    }
    const auto deadline = steady_clock::now() + seconds(5);
    while (done.load() < 64 && steady_clock::now() < deadline) {
        this_thread::sleep_for(milliseconds(1));
    }
    static_cast<void>(pool.stop());
    EXPECT_EQ(done.load(), 64);
    EXPECT_EQ(max_running.load(), 1);
}

TEST(SerialExecutorTest, StrandFactoryCreatesSerialDomain) {
    reactor ctx;
    const auto base = any_executor(ctx.get_executor());
    const auto serial = strand(base);
    EXPECT_TRUE(static_cast<bool>(serial.base()));
    EXPECT_EQ(serial.base(), base);
}

TEST(SerialExecutorExtra, QueuedKnownExceptionStillRunsFollowingTasks) {
    reactor ctx;
    serial_executor serial(ctx);
    int ran = 0;
    ignore = serial.post([] { NEFORCE_THROW_EXCEPTION(value_exception("queued failure")); });
    ignore = serial.post([&ran] { ++ran; });
    ctx.run();
    EXPECT_EQ(ran, 1);
}

TEST(SerialExecutorExtra, ScheduleAtAndContextAccessors) {
    reactor ctx;
    serial_executor serial(ctx);
    int ran = 0;
    EXPECT_FALSE(serial.running_in_this_thread());
    EXPECT_EQ(&serial.context(), &ctx);
    EXPECT_TRUE(static_cast<bool>(serial.base()));
    EXPECT_EQ(serial.base().context(), &ctx);
    EXPECT_TRUE(serial == serial);
    serial_executor other(ctx);
    EXPECT_FALSE(serial == other);
    EXPECT_TRUE(serial.get_executor().execute([&ran] { ++ran; }));
    ctx.run();
    EXPECT_EQ(ran, 1);

    int scheduled = 0;
    EXPECT_TRUE(serial.schedule_at(steady_clock::now(), [&scheduled] { ++scheduled; }));
    for (int i = 0; i < 50 && scheduled == 0; ++i) {
        static_cast<void>(ctx.run_one(10));
    }
    EXPECT_EQ(scheduled, 1);
}

TEST(SerialExecutorExtra, RejectedBaseExecuteClearsScheduledFlag) {
    serial_executor detached(any_executor{});
    int ran = 0;
    EXPECT_TRUE(detached.execute([&ran] { ++ran; }));
    EXPECT_EQ(ran, 0);
    EXPECT_FALSE(detached.running_in_this_thread());
    EXPECT_FALSE(static_cast<bool>(detached.base()));
}
