#include <NeForce/core/async/coroutine/channel.hpp>
#include <NeForce/core/async/coroutine/select.hpp>
#include <NeForce/core/async/execution/thread_pool.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ChannelTest, WriteReadBasic) {
    channel<int> ch(3);
    EXPECT_TRUE(ch.empty());

    EXPECT_TRUE(ch.try_write(1));
    EXPECT_TRUE(ch.try_write(2));
    EXPECT_TRUE(ch.try_write(3));
    EXPECT_FALSE(ch.try_write(4));
    EXPECT_EQ(ch.size(), 3u);

    int val = 0;
    EXPECT_TRUE(ch.try_read(val));
    EXPECT_EQ(val, 1);
    EXPECT_TRUE(ch.try_read(val));
    EXPECT_EQ(val, 2);
    EXPECT_TRUE(ch.try_read(val));
    EXPECT_EQ(val, 3);
    EXPECT_FALSE(ch.try_read(val));
    EXPECT_TRUE(ch.empty());
}

TEST(ChannelTest, CloseWakesReaders) {
    channel<int> ch(1);
    ch.close();

    int val = 0;
    EXPECT_FALSE(ch.try_write(1));
    EXPECT_FALSE(ch.try_read(val));
    EXPECT_TRUE(ch.is_closed());
}

TEST(ChannelTest, BlockingWriteRead) {
    channel<int> ch(2);
    atomic<bool> done{false};

    thread writer([&]() {
        for (int i = 1; i <= 5; ++i) {
            ch.write(i);
        }
        ch.close();
    });

    int sum = 0;
    int val = 0;
    while (ch.read(val)) {
        sum += val;
    }
    EXPECT_EQ(sum, 15);

    writer.join();
}

TEST(ChannelTest, ReaderBlocksUntilData) {
    channel<int> ch(1);
    atomic<int> received{0};

    thread reader([&]() {
        int val = 0;
        if (ch.read(val)) {
            received.store(val);
        }
    });

    this_thread::sleep_for(milliseconds(20));
    EXPECT_EQ(received.load(), 0);

    EXPECT_TRUE(ch.write(7));
    reader.join();
    EXPECT_EQ(received.load(), 7);
}

TEST(ChannelTest, BlockingBounce) {
    for (int round = 0; round < 100; ++round) {
        channel<int> ch(1);
        thread writer([&ch]() {
            for (int i = 1; i <= 5; ++i) {
                ch.write(i);
            }
            ch.close();
        });

        int sum = 0;
        int val = 0;
        while (ch.read(val)) {
            sum += val;
        }
        writer.join();
        ASSERT_EQ(sum, 15);
    }
}

TEST(ChannelTest, CloseWakesBlockedWriter) {
    channel<int> ch(1);
    ASSERT_TRUE(ch.write(1));

    atomic<bool> returned{false};
    atomic<bool> written{true};
    thread writer([&]() {
        written.store(ch.write(2));
        returned.store(true);
    });

    this_thread::sleep_for(milliseconds(20));
    EXPECT_FALSE(returned.load());

    ch.close();
    writer.join();
    EXPECT_TRUE(returned.load());
    EXPECT_FALSE(written.load());

    int val = 0;
    EXPECT_TRUE(ch.read(val));
    EXPECT_EQ(val, 1);
    EXPECT_FALSE(ch.read(val));
}

TEST(ChannelTest, CapacityZeroSynchronous) {
    channel<int> ch(0);
    atomic<int> stage{0};

    thread reader([&]() {
        int val = 0;
        stage.store(1);
        EXPECT_TRUE(ch.read(val));
        EXPECT_EQ(val, 42);
        stage.store(2);
    });

    while (stage.load() != 1) { /* spin */
    }
    this_thread::sleep_for(milliseconds(10));
    EXPECT_EQ(stage.load(), 1);

    EXPECT_TRUE(ch.write(42));
    reader.join();
    EXPECT_EQ(stage.load(), 2);
}

TEST(ChannelTest, MultiProducerMultiConsumer) {
    channel<int> ch(32);
    constexpr int producers = 4;
    constexpr int per_producer = 500;
    atomic<long long> sum{0};
    atomic<int> consumed{0};
    vector<thread> consumers;
    for (int i = 0; i < 4; ++i) {
        consumers.emplace_back([&] {
            int value = 0;
            while (ch.read(value)) {
                sum.fetch_add(value, memory_order_relaxed);
                consumed.fetch_add(1, memory_order_relaxed);
            }
        });
    }
    vector<thread> writers;
    for (int p = 1; p <= producers; ++p) {
        writers.emplace_back([&, p] {
            for (int i = 0; i < per_producer; ++i) {
                ch.write(p);
            }
        });
    }
    for (auto& writer: writers) {
        writer.join();
    }
    ch.close();
    for (auto& consumer: consumers) {
        consumer.join();
    }
    EXPECT_EQ(consumed.load(), producers * per_producer);
    EXPECT_EQ(sum.load(), static_cast<long long>(producers * (producers + 1) / 2 * per_producer));
}

TEST(ChannelTest, MaxCapacityUnbounded) {
    channel<int> ch(channel<int>::capacity_max);
    for (int i = 0; i < 1000; ++i) {
        EXPECT_TRUE(ch.try_write(i));
    }
    EXPECT_EQ(ch.size(), 1000u);
    ch.close();
}

TEST(ChannelAwaitable, BufferedReadWrite) {
    channel<int> ch(2);
    auto body = [&]() -> task<result<int>> {
        auto w = co_await ch.async_write(7);
        NEFORCE_CO_TRYV(w);
        co_return co_await ch.async_read();
    };
    auto value = sync_wait(body());
    ASSERT_TRUE(value.has_value());
    EXPECT_EQ(*value, 7);
}

TEST(ChannelAwaitable, ReadSuspendsUntilBlockingWrite) {
    channel<int> ch(1);
    auto body = [&]() -> task<result<int>> { co_return co_await ch.async_read(); };
    auto hot = spawn(any_executor(make_inline_executor()), body());
    thread writer([&] {
        this_thread::sleep_for(milliseconds(10));
        EXPECT_TRUE(ch.write(42));
    });
    auto value = sync_wait(_NEFORCE move(hot));
    writer.join();
    ASSERT_TRUE(value.has_value());
    EXPECT_EQ(*value, 42);
}

TEST(ChannelAwaitable, WriteSuspendsUntilBlockingRead) {
    channel<int> ch(1);
    auto body = [&]() -> task<result<void>> { co_return co_await ch.async_write(9); };
    auto hot = spawn(any_executor(make_inline_executor()), body());
    thread reader([&] {
        this_thread::sleep_for(milliseconds(10));
        int out = 0;
        EXPECT_TRUE(ch.read(out));
        EXPECT_EQ(out, 9);
    });
    auto value = sync_wait(_NEFORCE move(hot));
    reader.join();
    ASSERT_TRUE(value.has_value());
}

TEST(ChannelAwaitable, ClosedChannelReportsBrokenPipe) {
    channel<int> ch(1);
    ch.close();
    auto body = [&]() -> task<result<int>> { co_return co_await ch.async_read(); };
    auto value = sync_wait(body());
    ASSERT_FALSE(value.has_value());
    EXPECT_EQ(value.error(), errc::broken_pipe);
}

TEST(ChannelAwaitable, CancellationWakesReader) {
    channel<int> ch(1);
    cancellation_source source;
    auto body = [&]() -> task<result<int>> { co_return co_await ch.async_read(); };
    auto cold = body();
    cold.set_cancellation_slot(source.signal().slot());
    auto hot = spawn(any_executor(make_inline_executor()), _NEFORCE move(cold));
    source.cancel();
    auto value = sync_wait(_NEFORCE move(hot));
    ASSERT_FALSE(value.has_value());
    EXPECT_EQ(value.error(), errc::operation_canceled);
}

TEST(ChannelAwaitable, UnbufferedHandoffBetweenCoroutines) {
    channel<int> ch(0);
    atomic<int> received{0};
    auto reader = [&]() -> task<void> {
        auto value = co_await ch.async_read();
        if (value) {
            received.store(*value);
        }
    };
    auto hot_reader = spawn(any_executor(make_inline_executor()), reader());
    auto writer = [&]() -> task<void> { co_await ch.async_write(123); };
    sync_wait(writer());
    sync_wait(_NEFORCE move(hot_reader));
    EXPECT_EQ(received.load(), 123);
}

TEST(ChannelAwaitable, CloseWakesPendingReader) {
    channel<int> ch(1);
    atomic<bool> closed_seen{false};
    auto body = [&]() -> task<void> {
        auto value = co_await ch.async_read();
        if (!value && value.error() == errc::operation_canceled) {
            closed_seen.store(true);
        }
    };
    auto hot = spawn(any_executor(make_inline_executor()), body());
    ch.close();
    sync_wait(_NEFORCE move(hot));
    EXPECT_TRUE(closed_seen.load());
}

TEST(ChannelAwaitable, CancellationWakesPendingWriter) {
    channel<int> ch(1);
    ASSERT_TRUE(ch.try_write(1));
    cancellation_source source;
    auto body = [&]() -> task<result<void>> { co_return co_await ch.async_write(2); };
    auto cold = body();
    cold.set_cancellation_slot(source.signal().slot());
    auto hot = spawn(any_executor(make_inline_executor()), _NEFORCE move(cold));
    source.cancel();
    auto value = sync_wait(_NEFORCE move(hot));
    ASSERT_FALSE(value.has_value());
    EXPECT_EQ(value.error(), errc::operation_canceled);
    int out = 0;
    EXPECT_TRUE(ch.try_read(out));
    EXPECT_EQ(out, 1);
}

TEST(ChannelAwaitable, PreCancelledWriterReportsCancellation) {
    channel<int> ch(1);
    ASSERT_TRUE(ch.try_write(1));
    cancellation_source source;
    source.cancel();
    auto body = [&]() -> task<result<void>> { co_return co_await ch.async_write(2); };
    auto cold = body();
    cold.set_cancellation_slot(source.signal().slot());
    auto hot = spawn(any_executor(make_inline_executor()), _NEFORCE move(cold));
    auto value = sync_wait(_NEFORCE move(hot));
    ASSERT_FALSE(value.has_value());
    EXPECT_EQ(value.error(), errc::operation_canceled);
}

TEST(ChannelAwaitable, CloseWakesPendingWriter) {
    channel<int> ch(1);
    ASSERT_TRUE(ch.try_write(1));
    auto body = [&]() -> task<result<void>> { co_return co_await ch.async_write(2); };
    auto hot = spawn(any_executor(make_inline_executor()), body());
    ch.close();
    auto value = sync_wait(_NEFORCE move(hot));
    ASSERT_FALSE(value.has_value());
    EXPECT_EQ(value.error(), errc::operation_canceled);
    int out = 0;
    EXPECT_TRUE(ch.try_read(out));
    EXPECT_EQ(out, 1);
    EXPECT_FALSE(ch.try_read(out));
}

TEST(ChannelAwaitable, TryReadRefillsFromQueuedWriter) {
    channel<int> ch(1);
    ASSERT_TRUE(ch.try_write(1));
    auto body = [&]() -> task<result<void>> { co_return co_await ch.async_write(2); };
    auto hot = spawn(any_executor(make_inline_executor()), body());
    int out = 0;
    EXPECT_TRUE(ch.try_read(out));
    EXPECT_EQ(out, 1);
    auto write_result = sync_wait(_NEFORCE move(hot));
    EXPECT_TRUE(write_result.has_value());
    EXPECT_EQ(ch.size(), 1u);
    EXPECT_TRUE(ch.try_read(out));
    EXPECT_EQ(out, 2);
}

TEST(ChannelAwaitable, ReadRefillsFromQueuedWriter) {
    channel<int> ch(1);
    ASSERT_TRUE(ch.try_write(1));
    auto body = [&]() -> task<result<void>> { co_return co_await ch.async_write(2); };
    auto hot = spawn(any_executor(make_inline_executor()), body());
    int out = 0;
    EXPECT_TRUE(ch.read(out));
    EXPECT_EQ(out, 1);
    auto write_result = sync_wait(_NEFORCE move(hot));
    EXPECT_TRUE(write_result.has_value());
    EXPECT_TRUE(ch.try_read(out));
    EXPECT_EQ(out, 2);
}

TEST(ChannelAwaitable, AwaiterMethodsHandleCancelledAndNullHandles) {
    channel<int> ch(1);
    auto reader = ch.async_read();
    reader.cancel();
    reader.cancel();
    reader.wake();
    auto writer = ch.async_write(5);
    writer.cancel();
    writer.cancel();
    writer.wake();
    auto active_writer = ch.async_write(8);
    EXPECT_TRUE(active_writer.claim());
    EXPECT_FALSE(active_writer.claim());
    EXPECT_TRUE(active_writer.claimed());
    int taken = 0;
    EXPECT_TRUE(active_writer.take_value(taken));
    EXPECT_EQ(taken, 8);
    EXPECT_FALSE(active_writer.take_value(taken));
}

TEST(ChannelSelect, PicksReadyChannel) {
    channel<int> first(2);
    channel<int> second(2);
    ASSERT_TRUE(second.try_write(11));
    auto body = [&]() -> task<size_t> {
        auto selected = co_await select(first.async_read(), second.async_read());
        EXPECT_FALSE(selected.cancelled());
        co_return selected.index();
    };
    EXPECT_EQ(sync_wait(body()), 1u);
    int out = 0;
    EXPECT_FALSE(first.try_read(out));
}

TEST(ChannelSelect, LoserKeepsItsValue) {
    channel<int> first(2);
    channel<int> second(2);
    ASSERT_TRUE(first.try_write(1));
    ASSERT_TRUE(second.try_write(2));
    auto body = [&]() -> task<int> {
        auto selected = co_await select(first.async_read(), second.async_read());
        EXPECT_EQ(selected.index(), 0u);
        auto value = selected.get<0>();
        co_return value ? *value : -1;
    };
    EXPECT_EQ(sync_wait(body()), 1);
    int out = 0;
    ASSERT_TRUE(second.try_read(out));
    EXPECT_EQ(out, 2);
}

TEST(ChannelSelect, CancelledSelectRemovesWaiters) {
    channel<int> first(2);
    channel<int> second(2);
    cancellation_source source;
    auto body = [&]() -> task<int> {
        auto selected = co_await select(first.async_read(), second.async_read());
        if (selected.cancelled()) {
            co_return -1;
        }
        co_return static_cast<int>(selected.index());
    };
    auto cold = body();
    cold.set_cancellation_slot(source.signal().slot());
    auto hot = spawn(any_executor(make_inline_executor()), _NEFORCE move(cold));
    source.cancel();
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), -1);
    EXPECT_TRUE(first.try_write(5));
    int out = 0;
    ASSERT_TRUE(first.try_read(out));
    EXPECT_EQ(out, 5);
}

TEST(ChannelSelect, MixedReadAndWrite) {
    channel<int> input(2);
    channel<int> output(2);
    auto body = [&]() -> task<size_t> {
        auto selected = co_await select(input.async_read(), output.async_write(21));
        co_return selected.index();
    };
    EXPECT_EQ(sync_wait(body()), 1u);
    int out = 0;
    ASSERT_TRUE(output.try_read(out));
    EXPECT_EQ(out, 21);
}

TEST(ChannelSelect, TimerWinsWhenNoValueArrives) {
    thread_pool pool;
    pool.start(1);
    auto body = []() -> task<int> {
        channel<int> channel;
        const auto selected = co_await select(channel.async_read(), sleep_for(milliseconds(20)));
        co_return static_cast<int>(selected.index());
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), 1);
    static_cast<void>(pool.stop());
}

TEST(ChannelSelect, ChannelWinsBeforeTimer) {
    thread_pool pool;
    pool.start(2);
    auto body = [&pool]() -> task<int> {
        channel<int> channel;
        auto writer = spawn(any_executor(pool.get_executor()), make_task([&channel]() -> task<void> {
                                co_await sleep_for(milliseconds(10));
                                co_await channel.async_write(7);
                            }));
        auto selected = co_await select(channel.async_read(), sleep_for(milliseconds(500)));
        co_await _NEFORCE move(writer);
        int value = 0;
        if (selected.index() == 0) {
            auto outcome = selected.template get<0>();
            if (outcome) {
                value = *outcome;
            }
        }
        co_return value;
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), 7);
    static_cast<void>(pool.stop());
}

TEST(ChannelSelect, TimerSelectCancellationRemovesWinner) {
    thread_pool pool;
    pool.start(1);
    auto body = [&pool]() -> task<int> {
        channel<int> channel;
        cancellation_source source;
        auto operation = make_task([&]() -> task<int> {
            auto selected = co_await select(channel.async_read(), sleep_for(milliseconds(200)));
            co_return selected.cancelled() ? -1 : static_cast<int>(selected.index());
        });
        operation.set_cancellation_slot(source.signal().slot());
        auto running = spawn(any_executor(pool.get_executor()), _NEFORCE move(operation));
        source.cancel();
        co_return co_await _NEFORCE move(running);
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), -1);
    static_cast<void>(pool.stop());
}
