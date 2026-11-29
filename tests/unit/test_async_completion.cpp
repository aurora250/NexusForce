#include <NeForce/core/async/coroutine/task.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/async/coroutine/callback_awaiter.hpp>
#include <NeForce/core/async/io/registered_buffer.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include "async_test_helper.hpp"
#include <gtest/gtest.h>
#include <thread>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <arpa/inet.h>
#    include <netinet/in.h>
#    include <sys/socket.h>
#    include <unistd.h>
#endif
using namespace neforce;

#ifdef NEFORCE_PLATFORM_LINUX
namespace {
    reactor::options completion_options(const size_t batch = 8, const size_t pool = 0) {
        reactor::options opts;
        opts.kind = reactor::backend::completion;
        opts.batch = batch;
        opts.buffer_pool_size = pool;
        return opts;
    }
} // namespace

TEST(CompletionBackend, SubmitReadWriteOnSocketPair) {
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
    const auto read = neforce_test::run(ctx, _NEFORCE move(reader));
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
    const auto written = neforce_test::run(ctx, _NEFORCE move(writer));
    ASSERT_TRUE(written);
    EXPECT_EQ(*written, 5u);

    ::close(fds[0]);
    ::close(fds[1]);
}

TEST(CompletionBackend, TcpSocketReadIntoRegisteredBuffer) {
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

    const auto read = neforce_test::run(ctx, socket.read_into(*buffer));
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, 5u);
    EXPECT_EQ(string_view(buffer->bytes().data(), *read), "fixed");

    ::close(fds[1]);
}

TEST(CompletionBackend, TcpSocketAsyncReadWriteUsesCompletionPath) {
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
    const auto read = neforce_test::run(ctx, _NEFORCE move(reader));
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, 10u);

    auto writer = make_task([&]() -> task<result<size_t>> {
        co_return co_await socket.async_write_some(memory_view<const char>("completion", 10));
    });
    const auto written = neforce_test::run(ctx, _NEFORCE move(writer));
    ASSERT_TRUE(written);
    EXPECT_EQ(*written, 10u);

    char peer[16] = {};
    EXPECT_EQ(::read(fds[1], peer, sizeof(peer)), 10);
    EXPECT_EQ(string_view(peer, 10), "completion");

    ::close(fds[1]);
}

TEST(CompletionBackend, CancelPendingReadCompletesOnce) {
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
    detach(spawn(any_executor(ctx.get_executor()), _NEFORCE move(operation)));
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
}

TEST(CompletionBackend, AcceptCompletesFromAnotherThread) {
    const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(listener, 0);
    int reuse = 1;
    ::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    ::sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    ASSERT_EQ(::bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)), 0);
    ASSERT_EQ(::listen(listener, 4), 0);
    socklen_t length = sizeof(address);
    ASSERT_EQ(::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length), 0);

    reactor ctx(completion_options());
    if (ctx.kind() != reactor::backend::completion) {
        ::close(listener);
        GTEST_SKIP() << "io_uring is unavailable";
    }

    long accepted = -1;
    auto acceptor = make_task([&]() -> task<void> {
        io_request request{};
        request.type = io_request::kind::accept;
        request.handle = listener;
        const auto outcome = co_await ctx.async_submit(request, cancellation_slot{});
        if (outcome) {
            accepted = static_cast<long>(*outcome);
        }
    });

    thread client([&] {
        this_thread::sleep_for(milliseconds(20));
        const int client_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        static_cast<void>(::connect(client_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)));
        this_thread::sleep_for(milliseconds(50));
        ::close(client_fd);
    });

    detach(spawn(any_executor(ctx.get_executor()), _NEFORCE move(acceptor)));
    const auto deadline = steady_clock::now() + seconds(3);
    while (accepted < 0 && steady_clock::now() < deadline) {
        ctx.run_one(20);
    }
    EXPECT_GE(accepted, 0);
    if (accepted >= 0) {
        ::close(static_cast<int>(accepted));
    }
    client.join();
    ::close(listener);
}

TEST(CompletionBackend, TcpAcceptorAndSocketRoundTrip) {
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

    auto accepted = neforce_test::run(ctx, acceptor.async_accept(), seconds(3));
    ASSERT_TRUE(accepted);
    char buffer[8] = {};
    const auto read = neforce_test::run(ctx, accepted->async_read_some(buffer), seconds(3));
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, 4u);
    EXPECT_EQ(string_view(buffer, *read), "ping");
    accepted->close();
    client.join();
    acceptor.close();
}

TEST(CompletionBackend, TcpSocketAsyncConnectCompletes) {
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
    const auto connected = neforce_test::run(ctx, client.async_connect(*bound), seconds(3));
    if (connected) {
        client.close();
    }
    server.join();
    acceptor.close();
    ASSERT_TRUE(connected) << connected.error().message().data();
}

TEST(CompletionBackend, BatchOptionIsExposed) {
    reactor ctx(completion_options(7));
    EXPECT_EQ(ctx.batch(), 7u);
}
#endif
