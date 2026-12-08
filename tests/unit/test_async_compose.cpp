#include <NeForce/core/async/coroutine/channel.hpp>
#include <NeForce/core/async/coroutine/select.hpp>
#include <NeForce/core/async/coroutine/async_scope.hpp>
#include <NeForce/core/async/coroutine/compose.hpp>
#include <NeForce/core/async/coroutine/sync_await.hpp>
#include <NeForce/core/async/io/process.hpp>
#include <NeForce/core/async/execution/thread_pool.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/async/io/stream.hpp>
#include <NeForce/core/async/io/registered_buffer.hpp>
#include <NeForce/core/system/pipe.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#ifndef NEFORCE_PLATFORM_WINDOWS
#    include <sys/socket.h>
#    include <unistd.h>
#endif
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/async/coroutine/task.hpp>
#include <NeForce/core/async/coroutine/timer.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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

TEST(AsyncScope, JoinWaitsAllChildren) {
    thread_pool pool;
    pool.start(2);
    async_scope scope(pool.get_executor());
    atomic<int> done{0};
    for (int i = 0; i < 4; ++i) {
        scope.spawn(make_task([&done]() -> task<void> {
            co_await sleep_for(milliseconds(10));
            done.fetch_add(1);
        }));
    }
    auto joined = sync_wait(scope.join());
    EXPECT_TRUE(joined.has_value());
    EXPECT_EQ(done.load(), 4);
    pool.stop();
}

TEST(AsyncScope, JoinReturnsFirstError) {
    thread_pool pool;
    pool.start(1);
    async_scope scope(pool.get_executor());
    scope.spawn(make_task([]() -> task<result<int>> { co_return neforce::unexpected(errc::invalid_argument); }));
    auto joined = sync_wait(scope.join());
    ASSERT_FALSE(joined.has_value());
    EXPECT_EQ(joined.error(), errc::invalid_argument);
    pool.stop();
}

TEST(AsyncScope, CancelRecordsReason) {
    thread_pool pool;
    pool.start(2);
    async_scope scope(pool.get_executor());
    scope.spawn(make_task([]() -> task<void> { co_await sleep_for(milliseconds(200)); }));
    scope.cancel();
    auto joined = sync_wait(scope.join());
    ASSERT_FALSE(joined.has_value());
    EXPECT_EQ(joined.error(), errc::operation_canceled);
    pool.stop();
}

TEST(ComposeWhenAll, RunsConcurrently) {
    thread_pool pool;
    pool.start(2);
    auto body = []() -> task<int> {
        auto children = co_await when_all(
                []() -> task<int> {
                    co_await sleep_for(milliseconds(40));
                    co_return 1;
                }(),
                []() -> task<int> {
                    co_await sleep_for(milliseconds(40));
                    co_return 2;
                }());
        co_return _NEFORCE get<0>(children) + _NEFORCE get<1>(children);
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    const auto begin = steady_clock::now();
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), 3);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - begin).count();
    EXPECT_LT(elapsed, 110);
    pool.stop();
}

TEST(ComposeWhenAll, SupportsVoidChildren) {
    thread_pool pool;
    pool.start(2);
    auto body = []() -> task<int> {
        auto children = co_await when_all([]() -> task<void> { co_await sleep_for(milliseconds(5)); }(),
                                          []() -> task<void> { co_await sleep_for(milliseconds(5)); }());
        static_cast<void>(children);
        co_return 1;
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), 1);
    static_cast<void>(pool.stop());
}

TEST(ComposeWhenAll, ExceptionPropagates) {
    thread_pool pool;
    pool.start(2);
    auto body = []() -> task<int> {
        auto children = co_await when_all(
                []() -> task<int> {
                    co_await sleep_for(milliseconds(10));
                    throw value_exception("boom");
                    co_return 1;
                }(),
                []() -> task<int> {
                    co_await sleep_for(milliseconds(200));
                    co_return 2;
                }());
        co_return _NEFORCE get<0>(children);
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    EXPECT_THROW(sync_wait(_NEFORCE move(hot)), value_exception);
    pool.stop();
}

TEST(ComposeWhenAny, ReturnsFastestIndex) {
    thread_pool pool;
    pool.start(2);
    auto body = []() -> task<size_t> {
        co_return co_await when_any(
                []() -> task<int> {
                    co_await sleep_for(milliseconds(150));
                    co_return 1;
                }(),
                []() -> task<int> {
                    co_await sleep_for(milliseconds(10));
                    co_return 2;
                }());
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), 1u);
    this_thread::sleep_for(milliseconds(200));
    pool.stop();
}

TEST(ComposeTimeout, Expires) {
    thread_pool pool;
    pool.start(2);
    auto body = []() -> task<result<int>> {
        co_return co_await timeout(
                []() -> task<int> {
                    co_await sleep_for(milliseconds(200));
                    co_return 1;
                }(),
                milliseconds(20));
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    auto outcome = sync_wait(_NEFORCE move(hot));
    ASSERT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), errc::timed_out);
    this_thread::sleep_for(milliseconds(220));
    pool.stop();
}

TEST(ComposeTimeout, CompletesBeforeDeadline) {
    thread_pool pool;
    pool.start(1);
    auto body = []() -> task<result<int>> {
        co_return co_await timeout([]() -> task<int> { co_return 5; }(), milliseconds(100));
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    auto outcome = sync_wait(_NEFORCE move(hot));
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(*outcome, 5);
    pool.stop();
}

TEST(SyncAwaitTest, DrivesReadyAwaitable) {
    channel<int> ch(2);
    ASSERT_TRUE(ch.try_write(17));
    auto value = sync_await(ch.async_read());
    ASSERT_TRUE(value.has_value());
    EXPECT_EQ(*value, 17);
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST(WatchProcess, ReportsExitCode) {
    thread_pool pool;
    pool.start(1);
    process p;
    p.start("/bin/sh", vector<string>{"-c", "exit 7"});
    auto hot = spawn(any_executor(pool.get_executor()), watch_process(p, milliseconds(5)));
    auto code = sync_wait(_NEFORCE move(hot));
    ASSERT_TRUE(code.has_value());
    EXPECT_EQ(*code, 7);
    pool.stop();
}
#endif

#ifndef NEFORCE_PLATFORM_WINDOWS
namespace {
    template <typename T>
    bool drive_until(reactor& ctx, task<T>& hot, const int64_t timeout_ms = 3000) {
        const auto deadline = steady_clock::now() + milliseconds(timeout_ms);
        while (!hot.done() && steady_clock::now() < deadline) {
            static_cast<void>(ctx.run_one(10));
        }
        return hot.done();
    }
} // namespace

TEST(ReactorCoroutine, AsyncWaitReadsPipe) {
    pipe channel(false);
    ASSERT_EQ(channel.write("hi", 2), 2);

    reactor ctx;
    char buffer[4]{};
    auto body = [&]() -> task<size_t> {
        auto ready =
                co_await ctx.async_wait(channel.native_read_handle(), io_event::readable, cancellation_slot{});
        EXPECT_TRUE(ready.has_value());
        co_return static_cast<size_t>(channel.read(buffer, sizeof(buffer)));
    };
    auto hot = spawn(any_executor(ctx.get_executor()), body());
    ASSERT_TRUE(drive_until(ctx, hot));
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), 2u);
    EXPECT_EQ(buffer[0], 'h');
}

TEST(ReactorCoroutine, AsyncSubmitSocketPair) {
    int fds[2]{-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);

    reactor ctx;
    char buffer[4]{};
    auto body = [&]() -> task<size_t> {
        io_request write_request;
        write_request.type = io_request::kind::write;
        write_request.handle = fds[0];
        const char payload[] = "ok";
        write_request.data = const_cast<char*>(payload);
        write_request.size = 2;
        auto written = co_await ctx.async_submit(write_request, cancellation_slot{});
        EXPECT_TRUE(written.has_value());

        io_request read_request;
        read_request.type = io_request::kind::read;
        read_request.handle = fds[1];
        read_request.data = buffer;
        read_request.size = sizeof(buffer);
        auto read = co_await ctx.async_submit(read_request, cancellation_slot{});
        EXPECT_TRUE(read.has_value());
        co_return *read;
    };
    auto hot = spawn(any_executor(ctx.get_executor()), body());
    ASSERT_TRUE(drive_until(ctx, hot));
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), 2u);
    EXPECT_EQ(buffer[0], 'o');
    ::close(fds[0]);
    ::close(fds[1]);
}

TEST(ReactorCoroutine, CancelledWaitCompletes) {
    int fds[2]{-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);

    reactor ctx;
    cancellation_source source;
    auto body = [&]() -> task<result<io_event>> {
        co_return co_await ctx.async_wait(fds[1], io_event::readable, cancellation_slot{});
    };
    auto cold = body();
    cold.set_cancellation_slot(source.signal().slot());
    auto hot = spawn(any_executor(ctx.get_executor()), _NEFORCE move(cold));
    source.cancel();
    auto outcome = sync_wait(_NEFORCE move(hot));
    ASSERT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), errc::operation_canceled);
    ::close(fds[0]);
    ::close(fds[1]);
}

#endif

TEST(RegisteredBufferTest, AcquireRequiresPool) {
    reactor ctx;
    auto missing = registered_buffer::acquire(ctx);
    EXPECT_FALSE(missing.has_value());

    reactor::options opts;
    opts.buffer_pool_size = 2;
    reactor with_pool(opts);
    auto buffer = registered_buffer::acquire(with_pool);
    ASSERT_TRUE(buffer.has_value());
    EXPECT_EQ(buffer->owner(), &with_pool);
    EXPECT_EQ(buffer->bytes().size(), registered_buffer::block_size);
}

TEST(StreamContract, SocketsAreStreams) {
    static_assert(is_base_of_v<stream, tcp_socket>);
    static_assert(is_base_of_v<stream, ssl_socket>);
    SUCCEED();
}
