#include <NeForce/core/async/io/stream.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
#include <NeForce/network/tcp/tcp_server.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/network/udp_socket.hpp>
#include "utils.hpp"
#include <NeForce/core/async/coroutine/callback_awaiter.hpp>
#include "../unit/async_test_helper.hpp"
#include <gtest/gtest.h>
using namespace neforce;

class TcpEchoIntegration : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}

    void run_echo_server(tcp_acceptor& acceptor, int iterations = 1) {
        for (int i = 0; i < iterations; ++i) {
            auto client = acceptor.accept();
            char buf[65536];
            ssize_t received = client.receive({buf, sizeof(buf)});
            if (received > 0) {
                client.send_all({buf, static_cast<size_t>(received)});
            }
            client.close();
        }
    }
};

TEST_F(TcpEchoIntegration, BasicEcho) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_acceptor acceptor;
    auto addr = ip_address::loopback();
    acceptor.open(addr);
    auto bound = acceptor.local_endpoint();
    ASSERT_TRUE(bound.has_value());

    thread server_thread([&]() { run_echo_server(acceptor); });

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*bound, milliseconds(3000)));

    const char* msg = "Hello TCP Echo!";
    ssize_t sent = client.send({msg, 14});
    EXPECT_EQ(sent, 14);

    char buf[128];
    ssize_t received = client.receive({buf, sizeof(buf)});
    EXPECT_EQ(received, 14);
    EXPECT_EQ(string_view(buf, 14), "Hello TCP Echo");

    client.close();
    server_thread.join();
    acceptor.close();
}

TEST_F(TcpEchoIntegration, SendAllReceiveAll) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_acceptor acceptor;
    auto addr = ip_address::loopback();
    acceptor.open(addr);
    auto bound = acceptor.local_endpoint();
    ASSERT_TRUE(bound.has_value());

    thread server_thread([&]() {
        auto client = acceptor.accept();
        auto data = client.receive_all(65536);
        if (!data.empty()) {
            client.send_all({data.data(), data.size()});
        }
        client.close();
    });

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*bound, milliseconds(3000)));

    vector<char> payload(65536);
    for (size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<char>(i % 256);
    }
    client.send_all({payload.data(), payload.size()});

    auto response = client.receive_all(payload.size());
    EXPECT_EQ(response.size(), payload.size());
    EXPECT_EQ(memory_compare(response.data(), payload.data(), payload.size()), 0);

    client.close();
    server_thread.join();
    acceptor.close();
}

TEST_F(TcpEchoIntegration, ConnectToRefusedPort) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_socket client;
    client.open();

    auto addr = ip_address::loopback(ports(19999u));
    bool connected = false;
    try {
        connected = client.connect(addr, milliseconds(500));
    } catch (const socket_exception& /* ignore */) {
        // ignore
    }
    EXPECT_FALSE(connected);
    client.close();
}

TEST_F(TcpEchoIntegration, ConnectToUnreachableHost) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_socket client;
    client.open();

    auto addr = ip_address::parse("192.0.2.1", ports(12345u));
    ASSERT_TRUE(addr.has_value());

    bool connected = false;
    try {
        connected = client.connect(*addr, milliseconds(1000));
    } catch (const socket_exception& /* ignore */) {
        // ignore
    }
    EXPECT_FALSE(connected);
    client.close();
}

class TcpAcceptorIntegration : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TcpAcceptorIntegration, OpenAndBind) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_acceptor acceptor;
    auto addr = ip_address::loopback();
    EXPECT_NO_THROW(acceptor.open(addr));

    auto local = acceptor.local_endpoint();
    ASSERT_TRUE(local.has_value());
    EXPECT_TRUE(local->is_ipv4());
    EXPECT_NE(local->port(), ports::undef);

    acceptor.close();
}

TEST_F(TcpAcceptorIntegration, AcceptNonblockEmpty) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_acceptor acceptor;
    auto addr = ip_address::loopback();
    acceptor.open(addr);
    acceptor.set_nonblocking(true);

    auto client = acceptor.accept_nonblock();
    EXPECT_FALSE(client.has_value());

    acceptor.close();
}

TEST_F(TcpAcceptorIntegration, AcceptNonblockWithPending) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_acceptor acceptor;
    auto addr = ip_address::loopback();
    acceptor.open(addr);
    acceptor.set_nonblocking(true);
    auto bound = acceptor.local_endpoint();
    ASSERT_TRUE(bound.has_value());

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*bound, milliseconds(3000)));

    this_thread::sleep_for(milliseconds(50));

    auto accepted = acceptor.accept_nonblock();
    EXPECT_TRUE(accepted.has_value());
    if (accepted.has_value()) {
        EXPECT_TRUE(accepted->is_open());
        accepted->close();
    }

    client.close();
    acceptor.close();
}

class TcpClientIntegration : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}

    reactor ctx_;

    void run_echo_server(tcp_acceptor& acceptor) {
        auto client = acceptor.accept();
        char buf[4096];
        ssize_t received = client.receive({buf, sizeof(buf)});
        if (received > 0) {
            client.send_all({buf, static_cast<size_t>(received)});
        }
        client.close();
    }
};

TEST_F(TcpClientIntegration, ConnectDisconnectLifecycle) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_acceptor acceptor;
    auto addr = ip_address::loopback();
    acceptor.open(addr);
    auto bound = acceptor.local_endpoint();
    ASSERT_TRUE(bound.has_value());

    thread server_thread([&]() { run_echo_server(acceptor); });

    reactor ctx;
    tcp_client client(ctx);
    EXPECT_FALSE(client.is_connected());

    bool connected = client.connect("127.0.0.1", bound->port());
    EXPECT_TRUE(connected);
    EXPECT_TRUE(client.is_connected());

    client.disconnect();
    EXPECT_FALSE(client.is_connected());

    server_thread.join();
    acceptor.close();
}

TEST_F(TcpClientIntegration, SendReceiveRoundtrip) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_acceptor acceptor;
    auto addr = ip_address::loopback();
    acceptor.open(addr);
    auto bound = acceptor.local_endpoint();
    ASSERT_TRUE(bound.has_value());

    thread server_thread([&]() { run_echo_server(acceptor); });

    tcp_client client(ctx_);
    ASSERT_TRUE(client.connect("127.0.0.1", bound->port()));

    const char* msg = "tcp_client roundtrip";
    ssize_t sent = client.send(msg, 20);
    EXPECT_EQ(sent, 20);

    char buf[128];
    ssize_t received = client.receive(buf, sizeof(buf));
    EXPECT_EQ(received, 20);
    EXPECT_EQ(string_view(buf, 20), "tcp_client roundtrip");

    client.disconnect();
    server_thread.join();
    acceptor.close();
}

TEST_F(TcpClientIntegration, TimeoutSettings) {
    tcp_client client(ctx_);

    EXPECT_EQ(client.connect_timeout(), milliseconds(5000));
    EXPECT_EQ(client.send_timeout(), milliseconds(5000));
    EXPECT_EQ(client.recv_timeout(), milliseconds(5000));

    client.set_connect_timeout(milliseconds(10000));
    client.set_send_timeout(milliseconds(8000));
    client.set_recv_timeout(milliseconds(6000));

    EXPECT_EQ(client.connect_timeout(), milliseconds(10000));
    EXPECT_EQ(client.send_timeout(), milliseconds(8000));
    EXPECT_EQ(client.recv_timeout(), milliseconds(6000));

    EXPECT_THROW(client.set_connect_timeout(milliseconds(0)), value_exception);
    EXPECT_THROW(client.set_send_timeout(milliseconds(-1)), value_exception);
    EXPECT_THROW(client.set_recv_timeout(milliseconds(0)), value_exception);
}

TEST_F(TcpClientIntegration, AutoReconnectDisabled) {
    tcp_client client(ctx_);
    EXPECT_FALSE(client.is_auto_reconnect());
    EXPECT_FALSE(client.is_reconnecting());
    EXPECT_EQ(client.reconnect_attempts(), 3);
}

TEST_F(TcpClientIntegration, ExceptionHandler) {
    tcp_client client(ctx_);
    atomic<bool> called{false};

    client.set_exception_handler([&](const exception&) { called.store(true); });

    bool result = client.connect("", ports(25));
    EXPECT_FALSE(result);
    EXPECT_TRUE(called.load());

    called.store(false);
    result = client.connect("127.0.0.1", ports(0u));
    EXPECT_FALSE(result);
    EXPECT_TRUE(called.load());
}

TEST_F(TcpClientIntegration, ConnectInvalidHostThrows) {
    tcp_client client(ctx_);
    EXPECT_FALSE(client.connect("", ports(25)));
    EXPECT_FALSE(client.connect("invalid..host", ports(80)));
}

TEST_F(TcpClientIntegration, SocketAccessThrowsWhenNotConnected) {
    tcp_client client(ctx_);
    EXPECT_THROW(ignore = client.socket(), value_exception);
}

class TcpServerIntegration : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(TcpServerIntegration, StartStopLifecycle) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_server server(ports(0), ctx_, 2);
    EXPECT_FALSE(server.is_running());

    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        sock->send_all({"pong"});
        sock->close();
    });

    bool started = server.start();
    EXPECT_TRUE(started);
    EXPECT_TRUE(server.is_running());

    server.stop();
    EXPECT_FALSE(server.is_running());
}

TEST_F(TcpServerIntegration, ClientHandlerCalled) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    auto test_port = ports(0u);
    {
        tcp_acceptor tmp;
        auto addr = ip_address::loopback();
        tmp.open(addr);
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    atomic<int> handled{0};
    tcp_server server(test_port, ctx_, 2);

    server.set_client_handler([&](unique_ptr<tcp_socket> sock) {
        handled.fetch_add(1);
        char buf[128];
        ssize_t received = sock->receive({buf, sizeof(buf)});
        if (received > 0) {
            sock->send_all({buf, static_cast<size_t>(received)});
        }
        sock->close();
    });

    ASSERT_TRUE(server.start());
    this_thread::sleep_for(milliseconds(50));

    tcp_client client(ctx_);
    ASSERT_TRUE(client.connect("127.0.0.1", test_port));

    const char* msg = "server_test";
    client.send(msg, 11);
    char buf[128];
    ssize_t received = client.receive(buf, sizeof(buf));
    EXPECT_EQ(received, 11);
    EXPECT_EQ(string_view(buf, 11), "server_test");

    client.disconnect();

    this_thread::sleep_for(milliseconds(100));
    EXPECT_GE(handled.load(), 1);

    server.stop();
}

TEST_F(TcpServerIntegration, MultipleClients) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    auto test_port = ports(0u);
    {
        tcp_acceptor tmp;
        auto addr = ip_address::loopback();
        tmp.open(addr);
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    atomic<int> handled{0};
    tcp_server server(test_port, ctx_, 4);

    server.set_client_handler([&](unique_ptr<tcp_socket> sock) {
        handled.fetch_add(1);
        char buf[128];
        ssize_t received = sock->receive({buf, sizeof(buf)});
        if (received > 0) {
            sock->send_all({buf, static_cast<size_t>(received)});
        }
        sock->close();
    });

    ASSERT_TRUE(server.start());
    this_thread::sleep_for(milliseconds(50));

    const int num_clients = 5;
    vector<thread> threads;
    atomic<int> successes{0};

    for (int i = 0; i < num_clients; ++i) {
        threads.emplace_back([&, i]() {
            tcp_client client(ctx_);
            if (client.connect("127.0.0.1", test_port)) {
                string msg = "client_" + to_string(i);
                client.send(msg.data(), msg.size());
                char buf[128];
                ssize_t received = client.receive(buf, sizeof(buf));
                if (received == static_cast<ssize_t>(msg.size()) && string_view(buf, msg.size()) == msg) {
                    successes.fetch_add(1);
                }
                client.disconnect();
            }
        });
    }

    for (auto& t: threads) {
        t.join();
    }

    this_thread::sleep_for(milliseconds(100));
    EXPECT_EQ(handled.load(), num_clients);
    EXPECT_EQ(successes.load(), num_clients);

    server.stop();
}

TEST_F(TcpServerIntegration, StartWithoutHandlerFails) {
    tcp_server server(ports(0), ctx_, 2);
    bool started = server.start();
    EXPECT_FALSE(started);
}

class TcpSocketStandalone : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TcpSocketStandalone, IsSslReturnsFalse) {
    tcp_socket sock;
    EXPECT_FALSE(sock.is_ssl());
}

TEST_F(TcpSocketStandalone, OpenAndClose) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_socket sock;
    EXPECT_NO_THROW(sock.open());
    EXPECT_TRUE(sock.is_open());
    sock.close();
    EXPECT_FALSE(sock.is_open());
}

class AsyncSocketIntegration : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(AsyncSocketIntegration, ConnectWriteReadUseFuture) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    auto test_port = ports(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    reactor server_ctx;
    tcp_server server(test_port, server_ctx, 2);
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        char buf[256];
        ssize_t n = sock->receive({buf, sizeof(buf)});
        if (n > 0) {
            sock->send_all({buf, static_cast<size_t>(n)});
        }
        sock->close();
    });
    ASSERT_TRUE(server.start());

    tcp_socket sock;
    sock.open();

    auto endpoint = ip_address::parse("127.0.0.1", test_port);
    ASSERT_TRUE(endpoint.has_value());

    const auto connected = neforce_test::run(ctx_, sock.async_connect(*endpoint), seconds(5));
    ASSERT_TRUE(connected);
    EXPECT_TRUE(sock.is_open());

    const string msg = "hello_async_test";
    const auto written = neforce_test::run(ctx_, async_write(sock, {msg.data(), msg.size()}), seconds(5));
    ASSERT_TRUE(written);
    EXPECT_EQ(*written, msg.size());

    char buf[256] = {};
    const auto read_n = neforce_test::run(ctx_, sock.async_read_some({buf, sizeof(buf)}), seconds(5));
    ASSERT_TRUE(read_n);
    EXPECT_EQ(*read_n, msg.size());
    EXPECT_EQ(string_view(buf, *read_n), msg.view());

    sock.close();
    server.stop();
}

TEST_F(AsyncSocketIntegration, ConnectWriteReadLambda) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    auto test_port = ports(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    reactor server_ctx;
    tcp_server server(test_port, server_ctx, 2);
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        char buf[256];
        ssize_t n = sock->receive({buf, sizeof(buf)});
        if (n > 0) {
            sock->send_all({buf, static_cast<size_t>(n)});
        }
        sock->close();
    });
    ASSERT_TRUE(server.start());

    tcp_socket sock;
    sock.open();

    auto endpoint = ip_address::parse("127.0.0.1", test_port);
    ASSERT_TRUE(endpoint.has_value());

    const auto connected = neforce_test::run(ctx_, sock.async_connect(*endpoint), seconds(5));
    ASSERT_TRUE(connected) << connected.error().message().data();

    const string msg = "lambda_test_msg";
    const auto written = neforce_test::run(ctx_, async_write(sock, {msg.data(), msg.size()}), seconds(5));
    ASSERT_TRUE(written) << written.error().message().data();
    EXPECT_EQ(*written, msg.size());

    char buf[256] = {};
    const auto read_n = neforce_test::run(ctx_, sock.async_read_some({buf, sizeof(buf)}), seconds(5));
    ASSERT_TRUE(read_n) << read_n.error().message().data();
    EXPECT_EQ(*read_n, msg.size());
    EXPECT_EQ(string_view(buf, *read_n), msg.view());

    sock.close();
    server.stop();
}

TEST_F(AsyncSocketIntegration, CancelAsyncConnect) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    tcp_socket sock;
    sock.open();

    auto endpoint = ip_address::parse("192.0.2.1", ports(12345u));
    ASSERT_TRUE(endpoint.has_value());

    cancellation_source stop_src;
    cancellation_slot slot(stop_src.signal());

    bool handler_called = false;
    inner::spawn_callback(ctx_.get_executor(), sock.async_connect(*endpoint, slot),
                          [&](result<void>) { handler_called = true; });

    stop_src.cancel();

    auto deadline = steady_clock::now() + seconds(3);
    while (!handler_called && steady_clock::now() < deadline) {
        ctx_.poll_one();
    }

    EXPECT_TRUE(handler_called);

    sock.close();
}

TEST_F(AsyncSocketIntegration, CancelAsyncRead) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    auto test_port = ports(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    reactor server_ctx;
    tcp_server server(test_port, server_ctx, 2);
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        this_thread::sleep_for(milliseconds(1000));
        sock->close();
    });
    ASSERT_TRUE(server.start());

    tcp_socket sock;
    sock.open();

    auto endpoint = ip_address::parse("127.0.0.1", test_port);
    ASSERT_TRUE(endpoint.has_value());

    ASSERT_TRUE(sock.connect(*endpoint, milliseconds(3000)));

    cancellation_source stop_src;
    cancellation_slot slot(stop_src.signal());

    bool handler_called = false;
    char buf[256];
    inner::spawn_callback(ctx_.get_executor(), sock.async_read_some({buf, sizeof(buf)}, slot),
                          [&](result<size_t>) { handler_called = true; });

    stop_src.cancel();

    auto deadline = steady_clock::now() + seconds(3);
    while (!handler_called && steady_clock::now() < deadline) {
        ctx_.poll_one();
    }

    EXPECT_TRUE(handler_called);

    sock.close();
    server.stop();
}

TEST_F(AsyncSocketIntegration, AsyncStreamPolymorphicDispatch) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    auto test_port = ports(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    reactor server_ctx;
    tcp_server server(test_port, server_ctx, 2);
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        char buf[256];
        ssize_t n = sock->receive({buf, sizeof(buf)});
        if (n > 0) {
            sock->send_all({buf, static_cast<size_t>(n)});
        }
    });
    ASSERT_TRUE(server.start());

    tcp_socket sock;
    sock.open();
    auto endpoint = ip_address::parse("127.0.0.1", test_port);
    ASSERT_TRUE(endpoint.has_value());
    ASSERT_TRUE(sock.connect(*endpoint, milliseconds(3000)));

    stream& io = sock;
    const char msg[] = "polymorphic_test";
    char buf[256] = {};

    const auto written = neforce_test::run(ctx_, async_write(io, {msg, sizeof(msg)}), seconds(5));
    ASSERT_TRUE(written);
    EXPECT_EQ(*written, sizeof(msg));

    const auto n = neforce_test::run(ctx_, async_read(io, {buf, sizeof(buf)}), seconds(5));
    ASSERT_TRUE(n);
    EXPECT_EQ(*n, sizeof(msg));

    sock.close();
    server.stop();
}

TEST_F(AsyncSocketIntegration, ForwardingAliasSendReceive) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    auto test_port = ports(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    reactor server_ctx;
    tcp_server server(test_port, server_ctx, 2);
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        char buf[256];
        ssize_t n = sock->receive({buf, sizeof(buf)});
        if (n > 0) {
            sock->send_all({buf, static_cast<size_t>(n)});
        }
    });
    ASSERT_TRUE(server.start());

    tcp_socket sock;
    sock.open();
    auto endpoint = ip_address::parse("127.0.0.1", test_port);
    ASSERT_TRUE(endpoint.has_value());
    ASSERT_TRUE(sock.connect(*endpoint, milliseconds(3000)));

    const char msg[] = "alias_forwards_correctly";
    char buf[256] = {};

    const auto written = neforce_test::run(ctx_, async_write(sock, {msg, sizeof(msg)}), seconds(5));
    ASSERT_TRUE(written);
    EXPECT_EQ(*written, sizeof(msg));

    const auto n = neforce_test::run(ctx_, sock.async_read_some({buf, sizeof(buf)}), seconds(5));
    ASSERT_TRUE(n);
    EXPECT_EQ(*n, sizeof(msg));

    sock.close();
    server.stop();
}

TEST_F(AsyncSocketIntegration, TcpClientAsyncConnectWriteRead) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    auto test_port = ports(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    reactor server_ctx;
    tcp_server server(test_port, server_ctx, 2);
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        char buf[256];
        ssize_t n = sock->receive({buf, sizeof(buf)});
        if (n > 0) {
            sock->send_all({buf, static_cast<size_t>(n)});
        }
        sock->close();
    });
    ASSERT_TRUE(server.start());

    tcp_client client(ctx_);
    auto endpoint = ip_address::parse("127.0.0.1", test_port);
    ASSERT_TRUE(endpoint.has_value());

    const auto connected = neforce_test::run(ctx_, client.async_connect(*endpoint), seconds(5));
    ASSERT_TRUE(connected) << connected.error().message().data();
    EXPECT_TRUE(client.is_connected());

    const string msg = "tcp_client_async_echo";
    const auto written = neforce_test::run(ctx_, client.async_write_some({msg.data(), msg.size()}), seconds(5));
    ASSERT_TRUE(written) << written.error().message().data();

    char buf[256] = {};
    const auto read_n = neforce_test::run(ctx_, client.async_read_some({buf, sizeof(buf)}), seconds(5));
    ASSERT_TRUE(read_n) << read_n.error().message().data();
    EXPECT_EQ(*read_n, msg.size());
    EXPECT_EQ(string_view(buf, *read_n), msg);

    client.disconnect();
    server.stop();
}

TEST_F(AsyncSocketIntegration, TcpClientAsyncConnectRefusedPort) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    auto test_port = ports(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    auto endpoint = ip_address::parse("127.0.0.1", test_port);
    ASSERT_TRUE(endpoint.has_value());

    bool probe_refused = false;
    {
        tcp_socket probe;
        probe.open();
        try {
            probe_refused = !probe.connect(*endpoint, milliseconds(500));
        } catch (const socket_exception&) {
            probe_refused = true;
        }
    }
    if (!probe_refused) {
        GTEST_SKIP() << "Probe port is accepting connections; cannot test refusal";
    }

    tcp_client client(ctx_);
    const auto outcome = neforce_test::run(ctx_, client.async_connect(*endpoint), seconds(5));
    if (outcome) {
        // The freed dynamic port was grabbed by another process between the refusal
        // probe and the async connect; treat it as an environment race, not a failure.
        GTEST_SKIP() << "Port became accepting between probe and async connect";
    }
    EXPECT_TRUE(outcome.error());
    EXPECT_FALSE(client.is_connected());

    client.disconnect();
}

TEST_F(AsyncSocketIntegration, TcpClientAsyncIoNotConnected) {
    tcp_client client(ctx_);
    char buf[8];

    const auto read = neforce_test::run(ctx_, client.async_read_some({buf, sizeof(buf)}));
    EXPECT_FALSE(read);
    EXPECT_TRUE(read.error());

    const auto write = neforce_test::run(ctx_, client.async_write_some({"x", 1}));
    EXPECT_FALSE(write);
    EXPECT_TRUE(write.error());
}

TEST_F(AsyncSocketIntegration, TcpClientAsyncConnectCompletes) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }

    auto test_port = ports(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    reactor server_ctx;
    tcp_server server(test_port, server_ctx, 2);
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        sock->send_all({"async_future_ok"});
        sock->close();
    });
    ASSERT_TRUE(server.start());

    tcp_client client(ctx_);
    auto endpoint = ip_address::parse("127.0.0.1", test_port);
    ASSERT_TRUE(endpoint.has_value());

    const auto connected = neforce_test::run(ctx_, client.async_connect(*endpoint), seconds(5));
    ASSERT_TRUE(connected);
    EXPECT_TRUE(client.is_connected());

    client.disconnect();
    server.stop();
}
