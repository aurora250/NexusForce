#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/system/pipe.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <helper/async.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <sys/socket.h>
#    include <unistd.h>
#endif
using namespace neforce;

namespace {
    reactor::options completion_options(const size_t batch = 8, const size_t pool = 0) {
        reactor::options opts;
        opts.kind = reactor::backend::completion;
        opts.batch = batch;
        opts.buffer_pool_size = pool;
        return opts;
    }

    template <typename T>
    bool drive_until(reactor& ctx, task<T>& hot, const int64_t timeout_ms = 3000) {
        const auto deadline = steady_clock::now() + milliseconds(timeout_ms);
        while (!hot.done() && steady_clock::now() < deadline) {
            static_cast<void>(ctx.run_one(10));
        }
        return hot.done();
    }
} // namespace


TEST(CompletionBackend, SubmitReadWriteOnSocketPair) {
#ifdef NEFORCE_PLATFORM_LINUX
    int fds[2] = {-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
    ASSERT_EQ(::write(fds[1], "hello", 5), 5);

    reactor ctx(completion_options());
    if (ctx.kind() != reactor::backend::completion) {
        ::close(fds[0]);
        ::close(fds[1]);
        GTEST_SKIP() << "io_uring is unavailable";
    }

    char buffer[16] = {};
    auto reader = make_task([&]() -> task<result<size_t>> {
        io_request request{};
        request.type = io_request::kind::read;
        request.handle = fds[0];
        request.data = buffer;
        request.size = sizeof(buffer);
        co_return co_await ctx.async_submit(request, cancellation_slot{});
    });
    const auto read = test::run(ctx, move(reader));
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, 5u);
    EXPECT_EQ(string_view(buffer, *read), "hello");

    auto writer = make_task([&]() -> task<result<size_t>> {
        io_request request{};
        request.type = io_request::kind::write;
        request.handle = fds[0];
        request.data = const_cast<char*>("world");
        request.size = 5;
        co_return co_await ctx.async_submit(request, cancellation_slot{});
    });
    const auto written = test::run(ctx, move(writer));
    ASSERT_TRUE(written);
    EXPECT_EQ(*written, 5u);

    ::close(fds[0]);
    ::close(fds[1]);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(CompletionBackend, TcpSocketReadIntoRegisteredBuffer) {
#ifdef NEFORCE_PLATFORM_LINUX
    int fds[2] = {-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
    ASSERT_EQ(::write(fds[1], "fixed", 5), 5);

    reactor ctx(completion_options(8, 2));
    if (ctx.kind() != reactor::backend::completion || !ctx.has_registered_buffers()) {
        ::close(fds[0]);
        ::close(fds[1]);
        GTEST_SKIP() << "io_uring or registered buffers are unavailable";
    }

    auto buffer = registered_buffer::acquire(ctx);
    ASSERT_TRUE(buffer);
    tcp_socket socket(fds[0]);
    socket.bind_reactor(ctx);

    const auto read = test::run(ctx, socket.read_into(*buffer));
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, 5u);
    EXPECT_EQ(string_view(buffer->bytes().data(), *read), "fixed");

    ::close(fds[1]);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(CompletionBackend, TcpSocketAsyncReadWriteUsesCompletionPath) {
#ifdef NEFORCE_PLATFORM_LINUX
    int fds[2] = {-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);

    reactor ctx(completion_options());
    if (ctx.kind() != reactor::backend::completion) {
        ::close(fds[0]);
        ::close(fds[1]);
        GTEST_SKIP() << "io_uring is unavailable";
    }

    tcp_socket socket(fds[0]);
    socket.bind_reactor(ctx);

    ASSERT_EQ(::write(fds[1], "completion", 10), 10);

    auto reader = make_task([&]() -> task<result<size_t>> {
        char buffer[16] = {};
        const auto n = co_await socket.async_read_some(buffer);
        if (!n) {
            co_return unexpected(n.error());
        }
        co_return *n;
    });
    const auto read = test::run(ctx, move(reader));
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, 10u);

    auto writer = make_task([&]() -> task<result<size_t>> {
        co_return co_await socket.async_write_some(memory_view<const char>("completion", 10));
    });
    const auto written = test::run(ctx, move(writer));
    ASSERT_TRUE(written);
    EXPECT_EQ(*written, 10u);

    char peer[16] = {};
    EXPECT_EQ(::read(fds[1], peer, sizeof(peer)), 10);
    EXPECT_EQ(string_view(peer, 10), "completion");

    ::close(fds[1]);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(CompletionBackend, CancelPendingReadCompletesOnce) {
#ifdef NEFORCE_PLATFORM_LINUX
    int fds[2] = {-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);

    reactor ctx(completion_options());
    if (ctx.kind() != reactor::backend::completion) {
        ::close(fds[0]);
        ::close(fds[1]);
        GTEST_SKIP() << "io_uring is unavailable";
    }

    cancellation_source source;
    cancellation_slot slot(source.signal());
    char buffer[8] = {};
    atomic<int> calls{0};
    error_code error;

    auto operation = make_task([&]() -> task<void> {
        io_request request{};
        request.type = io_request::kind::read;
        request.handle = fds[0];
        request.data = buffer;
        request.size = sizeof(buffer);
        const auto outcome = co_await ctx.async_submit(request, slot);
        error = outcome ? error_code{} : outcome.error();
        calls.fetch_add(1);
    });
    detach(spawn(any_executor(ctx.get_executor()), move(operation)));
    source.cancel();

    const auto deadline = steady_clock::now() + seconds(3);
    while (calls.load() == 0 && steady_clock::now() < deadline) {
        ctx.run_one(20);
    }
    EXPECT_EQ(calls.load(), 1);
    EXPECT_EQ(error, make_operation_aborted());
    EXPECT_EQ(ctx.completion_pending(), 0u);

    ::close(fds[0]);
    ::close(fds[1]);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(CompletionBackend, AcceptCompletesFromAnotherThread) {
#ifdef NEFORCE_PLATFORM_LINUX
    tcp_acceptor listener;
    listener.open(ip_address::loopback());
    const auto bound = listener.local_endpoint();
    ASSERT_TRUE(bound.has_value());
    const auto listener_handle = listener.native_handle();

    reactor ctx(completion_options());
    if (ctx.kind() != reactor::backend::completion) {
        listener.close();
        GTEST_SKIP() << "io_uring is unavailable";
    }

    long accepted = -1;
    auto accept_task = make_task([&]() -> task<void> {
        io_request request{};
        request.type = io_request::kind::accept;
        request.handle = listener_handle;
        const auto outcome = co_await ctx.async_submit(request, cancellation_slot{});
        if (outcome) {
            accepted = static_cast<long>(*outcome);
        }
    });

    thread client([&] {
        this_thread::sleep_for(milliseconds(20));
        tcp_socket socket;
        socket.open();
        static_cast<void>(socket.connect(*bound, milliseconds(2000)));
        this_thread::sleep_for(milliseconds(50));
        socket.close();
    });

    detach(spawn(any_executor(ctx.get_executor()), move(accept_task)));
    const auto deadline = steady_clock::now() + seconds(3);
    while (accepted < 0 && steady_clock::now() < deadline) {
        ctx.run_one(20);
    }
    EXPECT_GE(accepted, 0);
    if (accepted >= 0) {
        tcp_socket peer(static_cast<native_socket_type>(accepted));
        peer.close();
    }
    client.join();
    listener.close();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(CompletionBackend, TcpAcceptorAndSocketRoundTrip) {
#ifdef NEFORCE_PLATFORM_LINUX
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const auto bound = acceptor.local_endpoint();
    ASSERT_TRUE(bound.has_value());

    reactor ctx(completion_options());
    if (ctx.kind() != reactor::backend::completion) {
        acceptor.close();
        GTEST_SKIP() << "io_uring is unavailable";
    }

    thread client([&] {
        this_thread::sleep_for(milliseconds(20));
        tcp_socket socket;
        socket.open();
        if (socket.connect(*bound, milliseconds(2000))) {
            socket.send_all(memory_view<const char>("ping", 4));
            this_thread::sleep_for(milliseconds(100));
        }
        socket.close();
    });

    auto accepted = test::run(ctx, acceptor.async_accept(), seconds(3));
    ASSERT_TRUE(accepted);
    char buffer[8] = {};
    const auto read = test::run(ctx, accepted->async_read_some(buffer), seconds(3));
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, 4u);
    EXPECT_EQ(string_view(buffer, *read), "ping");
    accepted->close();
    client.join();
    acceptor.close();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(CompletionBackend, TcpSocketAsyncConnectCompletes) {
#ifdef NEFORCE_PLATFORM_LINUX
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const auto bound = acceptor.local_endpoint();
    ASSERT_TRUE(bound.has_value());

    reactor ctx(completion_options());
    if (ctx.kind() != reactor::backend::completion) {
        acceptor.close();
        GTEST_SKIP() << "io_uring is unavailable";
    }

    acceptor.set_nonblocking(true);
    thread server([&] {
        const auto deadline = steady_clock::now() + seconds(3);
        while (steady_clock::now() < deadline) {
            auto peer = acceptor.accept_nonblock();
            if (peer) {
                this_thread::sleep_for(milliseconds(50));
                peer->close();
                return;
            }
            this_thread::sleep_for(milliseconds(5));
        }
    });

    tcp_socket client;
    client.open();
    client.bind_reactor(ctx);
    const auto connected = test::run(ctx, client.async_connect(*bound), seconds(3));
    if (connected) {
        client.close();
    }
    server.join();
    acceptor.close();
    ASSERT_TRUE(connected) << connected.error().message().data();
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(CompletionBackend, BatchOptionIsExposed) {
#ifdef NEFORCE_PLATFORM_LINUX
    reactor ctx(completion_options(7));
    EXPECT_EQ(ctx.batch(), 7u);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(ReactorCoroutine, AsyncWaitReadsPipe) {
#ifdef NEFORCE_PLATFORM_LINUX
    neforce::pipe channel(false);
    ASSERT_EQ(channel.write("hi", 2), 2);

    reactor ctx;
    char buffer[4]{};
    auto body = [&]() -> task<size_t> {
        auto ready = co_await ctx.async_wait(channel.native_read_handle(), io_event::readable, cancellation_slot{});
        EXPECT_TRUE(ready.has_value());
        co_return static_cast<size_t>(channel.read(buffer, sizeof(buffer)));
    };
    auto hot = spawn(any_executor(ctx.get_executor()), body());
    ASSERT_TRUE(drive_until(ctx, hot));
    EXPECT_EQ(sync_wait(move(hot)), 2u);
    EXPECT_EQ(buffer[0], 'h');
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(ReactorCoroutine, AsyncSubmitSocketPair) {
#ifdef NEFORCE_PLATFORM_LINUX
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
    EXPECT_EQ(sync_wait(move(hot)), 2u);
    EXPECT_EQ(buffer[0], 'o');
    ::close(fds[0]);
    ::close(fds[1]);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(ReactorCoroutine, CancelledWaitCompletes) {
#ifdef NEFORCE_PLATFORM_LINUX
    int fds[2]{-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);

    reactor ctx;
    cancellation_source source;
    auto body = [&]() -> task<result<io_event>> {
        co_return co_await ctx.async_wait(fds[1], io_event::readable, cancellation_slot{});
    };
    auto cold = body();
    cold.set_cancellation_slot(source.signal().slot());
    auto hot = spawn(any_executor(ctx.get_executor()), move(cold));
    source.cancel();
    auto outcome = sync_wait(move(hot));
    ASSERT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), errc::operation_canceled);
    ::close(fds[0]);
    ::close(fds[1]);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(ReactorTest, AddFdAgainOnSameFdUpdatesTheWatchedDirection) {
#ifdef NEFORCE_PLATFORM_LINUX
    neforce::pipe channel(false);

    reactor ctx;
    int write_ready_calls = 0;
    int read_ready_calls = 0;

    ctx.add_fd(channel.native_read_handle(), epoll_event::out,
               [&](native_socket_type, epoll_event, error_code) { ++write_ready_calls; });

    const char payload = 'x';
    ASSERT_EQ(channel.write(&payload, 1), 1);

    ctx.add_fd(channel.native_read_handle(), epoll_event::in,
               [&](native_socket_type, epoll_event, error_code) { ++read_ready_calls; });

    for (int i = 0; i < 10 && read_ready_calls == 0; ++i) {
        ctx.run_one(50);
    }

    EXPECT_EQ(read_ready_calls, 1);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST(ReactorTest, RunOneReturnsImmediatelyWhenIdle) {
    reactor ctx;
    const auto start = steady_clock::now();
    EXPECT_EQ(ctx.run_one(300), 0u);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);
    EXPECT_LT(elapsed.count(), 100);
}

TEST(ReactorTest, RunOneBlocksWhileWorkIsOutstanding) {
    reactor ctx;
    ctx.work_started();

    const auto start = steady_clock::now();
    EXPECT_EQ(ctx.run_one(120), 0u);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);

#ifdef NEFORCE_PLATFORM_MACOS
    if (elapsed.count() < 0) {
        GTEST_SKIP() << "monotonic clock is unavailable in this macOS environment";
    }
#endif
    EXPECT_GE(elapsed.count(), 60);
    ctx.work_finished();
}

TEST(ReactorTest, RunOneDrainsWorkPostedWhileWaiting) {
    reactor ctx;
    ctx.work_started();

    atomic<bool> ran{false};
    thread t([&] {
        this_thread::sleep_for(milliseconds(20));
        ctx.post([&] { ran = true; });
        ctx.work_finished();
    });

    size_t handled = 0;
    const auto deadline = steady_clock::now() + seconds(2);
    while (handled == 0 && steady_clock::now() < deadline) {
        handled += ctx.run_one(100);
    }
    EXPECT_EQ(handled, 1u);
    EXPECT_TRUE(ran.load());
    t.join();
}

TEST(ReactorTest, PostAndRun) {
    reactor ctx;
    int count = 0;
    ctx.post([&] { ++count; });
    ctx.post([&] { ++count; });
    EXPECT_EQ(ctx.run(), 2u);
    EXPECT_EQ(count, 2);
}

TEST(ReactorTest, Dispatch) {
    reactor ctx;
    int count = 0;
    ctx.dispatch([&] { ++count; });
    EXPECT_EQ(count, 1);
}

TEST(ReactorTest, Stop) {
    reactor ctx;
    reactor::work w(ctx);
    atomic<bool> ran{false};
    thread t([&] {
        ctx.run();
        ran = true;
    });
    this_thread::sleep_for(milliseconds(10));
    ctx.stop();
    t.join();
    EXPECT_TRUE(ran);
}

TEST(ReactorTest, WorkPreventsExit) {
    reactor ctx;
    reactor::work w(ctx);
    atomic<bool> started{false};
    thread t([&] {
        started = true;
        ctx.run();
    });

    while (!started) {
        this_thread::relax();
    }
    this_thread::sleep_for(milliseconds(20));
    EXPECT_TRUE(started);

    ctx.post([] {});
    this_thread::sleep_for(milliseconds(20));
    ctx.stop();
    t.join();
}

TEST(ReactorTest, ScheduleTimer) {
    reactor ctx;
    int count = 0;
    ctx.schedule_timer(1, [&] { ++count; });
    ctx.run();
    EXPECT_EQ(count, 1);
}

TEST(ReactorTest, CancelTimer) {
    reactor ctx;
    int count = 0;
    auto id = ctx.schedule_timer(10000, [&] { ++count; });
    bool ok = ctx.cancel_timer(id);
    EXPECT_TRUE(ok);

    reactor::work w(ctx);
    ctx.post([] {});
    ctx.run_one(1);
    EXPECT_EQ(count, 0);
}

TEST(ReactorTest, Poll) {
    reactor ctx;
    int count = 0;
    ctx.post([&] { ++count; });
    ctx.post([&] { ++count; });
    size_t n = ctx.poll();
    EXPECT_EQ(n, 2u);
    EXPECT_EQ(count, 2);
}

TEST(ReactorTest, PollOne) {
    reactor ctx;
    int count = 0;
    ctx.post([&] { ++count; });
    ctx.post([&] { ++count; });
    EXPECT_EQ(ctx.poll_one(), 1u);
    EXPECT_EQ(count, 1);
    EXPECT_EQ(ctx.poll_one(), 1u);
    EXPECT_EQ(count, 2);
}

TEST(ReactorTest, Restart) {
    reactor ctx;
    ctx.stop();
    EXPECT_TRUE(ctx.stopped());
    ctx.restart();
    EXPECT_FALSE(ctx.stopped());
}


TEST(ReactorTest, DrainRunsQueuedHandlersIncludingNewlyPosted) {
    reactor ctx;
    int count = 0;
    ctx.post([&] { ++count; });
    ctx.post([&] {
        ++count;
        ctx.post([&] { ++count; });
    });

    EXPECT_EQ(ctx.drain(), 3u);
    EXPECT_EQ(count, 3);
    EXPECT_TRUE(ctx.stopped());
    EXPECT_EQ(ctx.poll(), 0u);
}

TEST(ReactorTest, DrainRunsExpiredTimers) {
    reactor ctx;
    int fired = 0;
    ctx.schedule_timer(0, [&] { ++fired; });
    this_thread::sleep_for(milliseconds(5));

    EXPECT_EQ(ctx.drain(), 1u);
    EXPECT_EQ(fired, 1);
}

TEST(ReactorTest, DrainLeavesFutureTimersUntouched) {
    reactor ctx;
    bool fired = false;
    ctx.schedule_timer(10000, [&] { fired = true; });

    EXPECT_EQ(ctx.drain(), 0u);
    EXPECT_FALSE(fired);
}

TEST(ReactorTest, DrainStopsLoopEvenWithOutstandingWork) {
    reactor ctx;
    reactor::work work(ctx);

    EXPECT_EQ(ctx.drain(), 0u);
    EXPECT_TRUE(ctx.stopped());
    EXPECT_EQ(ctx.run(), 0u);
}
