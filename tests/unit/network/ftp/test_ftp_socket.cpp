#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/ftp/ftp_socket.hpp>
#include <helper/async.hpp>
#include <helper/network_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::read_control_line;
using namespace neforce::ftp;

namespace {
    void send_text(tcp_socket& socket, const string_view text) {
        socket.send_all(memory_view<const char>(text.data(), text.size()));
    }

    class testable_ftp_socket : public ftp_socket {
    public:
        explicit testable_ftp_socket(tcp_socket&& sock) :
        ftp_socket(sock.release()) {}

        using ftp_socket::read_response;
        using ftp_socket::send_response;
    };

    struct tcp_pair {
        tcp_socket client;
        tcp_socket server;
    };

    tcp_pair make_tcp_pair() {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback(ports{0}));
        const auto endpoint = acceptor.local_endpoint();
        EXPECT_TRUE(endpoint.has_value());

        tcp_socket client;
        client.open();
        EXPECT_TRUE(client.connect(ip_address::loopback(endpoint->port()), milliseconds{2000}));
        tcp_socket server = acceptor.accept();
        return {move(client), move(server)};
    }

    class extended_ftp_socket : public ftp_socket {
    public:
        extended_ftp_socket() = default;

        explicit extended_ftp_socket(tcp_socket&& sock) :
        ftp_socket(sock.release()) {}

        using ftp_socket::async_ctrl_read_line;
        using ftp_socket::async_ctrl_recv;
        using ftp_socket::async_ctrl_send;
        using ftp_socket::async_read_response;
        using ftp_socket::async_write_all;
        using ftp_socket::clear_buffer;
        using ftp_socket::ctrl_read_line;
        using ftp_socket::ctrl_recv;
        using ftp_socket::ctrl_send;
        using ftp_socket::drop_control_tls;
        using ftp_socket::export_tls_session;
        using ftp_socket::read_response;
        using ftp_socket::reset_tls;
        using ftp_socket::send_multiline_response;
        using ftp_socket::send_response;
    };
} // namespace


TEST(FtpSocket, ReadAndWriteResponseOverTcp) {
    auto pair = make_tcp_pair();
    testable_ftp_socket socket{move(pair.server)};

    send_text(pair.client, "220 Hello\r\n");
    const auto hello = socket.read_response();
    EXPECT_EQ(hello.code, 220);
    EXPECT_EQ(hello.message, "Hello");

    socket.send_response(200, "OK");
    EXPECT_EQ(read_control_line(pair.client), "200 OK");
}

TEST(FtpSocket, ReadMultilineAndRejectOverlongLine) {
    {
        auto pair = make_tcp_pair();
        testable_ftp_socket socket{move(pair.server)};
        send_text(pair.client, "211-Features:\r\n UTF8\r\n MDTM\r\n211 End\r\n");
        const auto response = socket.read_response();
        EXPECT_EQ(response.code, 211);
        EXPECT_EQ(response.message, "Features:\n UTF8\n MDTM\nEnd");
    }
    {
        auto pair = make_tcp_pair();
        testable_ftp_socket socket{move(pair.server)};
        string line(ftp_socket::max_line_length.bytes() + 10, 'A');
        line += "\r\n";
        pair.client.send_all(memory_view<const char>(line.data(), line.size()));
        EXPECT_THROW(socket.read_response(), ftp_exception);
    }
}

TEST(FtpSocket, ReadLineAndBufferState) {
    auto pair = make_tcp_pair();
    extended_ftp_socket socket{move(pair.server)};

    send_text(pair.client, "one\r\n");
    string line;
    EXPECT_TRUE(socket.ctrl_read_line(line));
    EXPECT_EQ(line, "one");

    send_text(pair.client, "two\n");
    EXPECT_TRUE(socket.ctrl_read_line(line));
    EXPECT_EQ(line, "two");

    send_text(pair.client, "\r\n");
    EXPECT_TRUE(socket.ctrl_read_line(line));
    EXPECT_TRUE(line.empty());

    char probe = 0;
    EXPECT_EQ(socket.ctrl_recv(&probe, 0), 0);

    pair.client.close();
    EXPECT_FALSE(socket.ctrl_read_line(line));
    EXPECT_TRUE(line.empty());

    extended_ftp_socket idle;
    EXPECT_EQ(idle.ctrl_recv(&probe, 1), -1);
    EXPECT_EQ(idle.ctrl_send(&probe, 1), -1);
    idle = move(idle);
    EXPECT_FALSE(idle.ctrl_read_line(line));
}

TEST(FtpSocket, LineLengthLimitAndOverlongResponse) {
    auto pair = make_tcp_pair();
    extended_ftp_socket socket{move(pair.server)};
    socket.set_max_line_length(byte_size{4});
    send_text(pair.client, "123\r\n");
    string line;
    EXPECT_TRUE(socket.ctrl_read_line(line));
    EXPECT_EQ(line, "123");
    send_text(pair.client, "12345\r\n");
    EXPECT_THROW(static_cast<void>(socket.ctrl_read_line(line)), ftp_exception);

    socket.clear_buffer();
    socket.set_max_line_length(byte_size{0});
    send_text(pair.client, "123456789\r\n");
    EXPECT_TRUE(socket.ctrl_read_line(line));
    EXPECT_EQ(line, "123456789");
}

TEST(FtpSocket, ResponseErrorsAndConnectionClose) {
    {
        auto pair = make_tcp_pair();
        extended_ftp_socket socket{move(pair.server)};
        pair.client.close();
        EXPECT_THROW(static_cast<void>(socket.read_response()), ftp_exception);
    }
    {
        auto pair = make_tcp_pair();
        extended_ftp_socket socket{move(pair.server)};
        send_text(pair.client, "220-\r\n220 done\r\n");
        const auto response = socket.read_response(2);
        EXPECT_EQ(response.code, 220);
        EXPECT_EQ(response.message, "\ndone");
        send_text(pair.client, "220-\r\nsecond\r\n220 done\r\n");
        EXPECT_THROW(static_cast<void>(socket.read_response(2)), ftp_exception);
    }
    {
        auto pair = make_tcp_pair();
        extended_ftp_socket socket{move(pair.server)};
        send_text(pair.client, "220 One\r\n");
        const auto response = socket.read_response();
        EXPECT_EQ(response.code, 220);
        EXPECT_EQ(response.message, "One");
        socket.clear_buffer();
    }
}

TEST(FtpSocket, SendResponseValidationAndMultiline) {
    {
        auto pair = make_tcp_pair();
        extended_ftp_socket socket{move(pair.server)};
        EXPECT_THROW(socket.send_response(99, "bad"), ftp_exception);
        EXPECT_THROW(socket.send_response(600, "bad"), ftp_exception);
        EXPECT_THROW(socket.send_response(200, "bad\rtext"), ftp_exception);
        EXPECT_THROW(socket.send_response(200, "bad\ntext"), ftp_exception);

        ftp_response response;
        response.code = 250;
        response.message = "Done";
        socket.send_response(response);
        EXPECT_EQ(read_control_line(pair.client), "250 Done");
    }
    {
        auto pair = make_tcp_pair();
        extended_ftp_socket socket{move(pair.server)};
        EXPECT_THROW(socket.send_multiline_response(99, {"a", "b"}), ftp_exception);
        EXPECT_THROW(socket.send_multiline_response(211, {"only"}), ftp_exception);
        EXPECT_THROW(socket.send_multiline_response(211, {"bad\r", "b"}), ftp_exception);
        EXPECT_THROW(socket.send_multiline_response(211, {"a", "bad\n", "end"}), ftp_exception);
        EXPECT_THROW(socket.send_multiline_response(211, {"a", "end\r"}), ftp_exception);

        socket.send_multiline_response(211, {"First", "Middle", "Last"});
        EXPECT_EQ(read_control_line(pair.client), "211-First");
        EXPECT_EQ(read_control_line(pair.client), "Middle");
        EXPECT_EQ(read_control_line(pair.client), "211 Last");
    }
}

TEST(FtpSocket, TlsStateAndMoveSemantics) {
    {
        auto pair = make_tcp_pair();
        extended_ftp_socket socket{move(pair.server)};
        EXPECT_FALSE(socket.is_tls_active());
        EXPECT_FALSE(socket.is_data_protected());
        const auto info = socket.get_tls_info();
        EXPECT_FALSE(info.active);
        EXPECT_FALSE(info.data_channel);
        EXPECT_FALSE(info.peer_verified);
        EXPECT_FALSE(static_cast<bool>(socket.export_tls_session()));

        socket.drop_control_tls();
        EXPECT_FALSE(socket.is_tls_active());
        socket.reset_tls();
        EXPECT_FALSE(socket.is_tls_active());
        EXPECT_FALSE(socket.is_data_protected());
    }
    {
        auto pair = make_tcp_pair();
        extended_ftp_socket socket{move(pair.server)};
        send_text(pair.client, "200 One\r\n200 Two\r\n");
        const auto first = socket.read_response();
        EXPECT_EQ(first.message, "One");
        extended_ftp_socket moved{move(socket)};
        const auto second = moved.read_response();
        EXPECT_EQ(second.message, "Two");

        auto other_pair = make_tcp_pair();
        extended_ftp_socket other{move(other_pair.server)};
        send_text(other_pair.client, "201 Other\r\n");
        other = move(moved);
        send_text(pair.client, "202 Moved\r\n");
        const auto after = other.read_response();
        EXPECT_EQ(after.code, 202);
        EXPECT_EQ(after.message, "Moved");
    }
    {
        auto pair = make_tcp_pair();
        extended_ftp_socket first{move(pair.server)};
        send_text(pair.client, "210 A\r\n210 B\r\n");
        EXPECT_EQ(first.read_response().code, 210);
        extended_ftp_socket second{move(first)};
        auto third_pair = make_tcp_pair();
        extended_ftp_socket third{move(third_pair.server)};
        second = move(third);
        send_text(third_pair.client, "203 Moved\r\n");
        EXPECT_EQ(second.read_response().code, 203);
    }
    {
        auto source_pair = make_tcp_pair();
        extended_ftp_socket source{move(source_pair.server)};
        send_text(source_pair.client, "204 A\r\n204 B\r\n");
        ASSERT_EQ(source.read_response().code, 204);
        auto target_pair = make_tcp_pair();
        extended_ftp_socket target{move(target_pair.server)};
        target = move(source);
        const auto buffered = target.read_response();
        EXPECT_EQ(buffered.code, 204);
        EXPECT_EQ(buffered.message, "B");
    }
}

#ifdef NEFORCE_STANDARD_20
TEST(FtpSocket, AsyncControlPrimitives) {
    reactor ctx;
    auto pair = make_tcp_pair();
    extended_ftp_socket socket{move(pair.server)};
    socket.set_nonblocking(true);

    ASSERT_TRUE(::test::run(ctx, socket.async_write_all("", {})));
    char empty_probe = 0;
    const auto empty_recv = ::test::run(ctx, socket.async_ctrl_recv(memory_view<char>(&empty_probe, 0), {}));
    ASSERT_TRUE(empty_recv);
    EXPECT_EQ(*empty_recv, 0U);

    send_text(pair.client, "one\r\n220 Two\r\n");
    string line;
    const auto read_line = ::test::run(ctx, socket.async_ctrl_read_line(line, {}));
    ASSERT_TRUE(read_line);
    EXPECT_TRUE(*read_line);
    EXPECT_EQ(line, "one");

    const auto response = ::test::run(ctx, socket.async_read_response({}));
    ASSERT_TRUE(response);
    EXPECT_EQ(response->code, 220);
    EXPECT_EQ(response->message, "Two");

    ASSERT_TRUE(::test::run(ctx, socket.async_write_all("PONG\r\n", {})));
    EXPECT_EQ(read_control_line(pair.client), "PONG");

    const auto limited = [&] {
        socket.set_max_line_length(byte_size{4});
        send_text(pair.client, "12345\r\n");
        string overlong;
        return ::test::run(ctx, socket.async_ctrl_read_line(overlong, {}));
    }();
    EXPECT_FALSE(limited);
}

TEST(FtpSocket, AsyncControlErrorsAndClose) {
    reactor ctx;
    {
        auto pair = make_tcp_pair();
        extended_ftp_socket socket{move(pair.server)};
        socket.set_nonblocking(true);
        send_text(pair.client, "bad\r\n");
        EXPECT_FALSE(::test::run(ctx, socket.async_read_response({})));
    }
    {
        auto pair = make_tcp_pair();
        extended_ftp_socket socket{move(pair.server)};
        socket.set_nonblocking(true);
        pair.client.close();
        string line;
        const auto eof = ::test::run(ctx, socket.async_ctrl_read_line(line, {}));
        ASSERT_TRUE(eof);
        EXPECT_FALSE(*eof);
        EXPECT_FALSE(::test::run(ctx, socket.async_read_response({})));
    }
    {
        extended_ftp_socket closed;
        string line;
        EXPECT_FALSE(::test::run(ctx, closed.async_ctrl_read_line(line, {})));
        EXPECT_FALSE(::test::run(ctx, closed.async_read_response({})));
        EXPECT_FALSE(::test::run(ctx, closed.async_write_all("x", {})));
        const auto sent = ::test::run(ctx, closed.async_ctrl_send(memory_view<const char>("x", 1), {}));
        EXPECT_FALSE(sent);
        char probe = 0;
        const auto recv = ::test::run(ctx, closed.async_ctrl_recv(memory_view<char>(&probe, 0), {}));
        ASSERT_TRUE(recv);
        EXPECT_EQ(*recv, 0U);
    }
}
#endif
