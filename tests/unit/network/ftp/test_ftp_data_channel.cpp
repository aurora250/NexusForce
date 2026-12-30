#include <NeForce/network/ftp/ftp_data_channel.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <helper/network_helpers.hpp>
#include <helper/async.hpp>
#include <helper/tls_vectors.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::ftp;

namespace {
    void send_text(tcp_socket& socket, const string_view text) {
        socket.send_all(memory_view<const char>(text.data(), text.size()));
    }
    struct ftp_data_pair {
        tcp_socket client;
        tcp_socket server;
    };

    ftp_data_pair make_data_pair() {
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

    string receive_exact(tcp_socket& socket, const size_t count) {
        string result;
        char buffer[64]{};
        while (result.size() < count) {
            const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (received <= 0) {
                break;
            }
            result.append(buffer, static_cast<size_t>(received));
        }
        return result;
    }
} // namespace


TEST(FtpDataChannel, PasvAndEpsvParsing) {
    const auto pasv = parse_pasv_port("Entering Passive Mode (127,0,0,1,10,20).");
    ASSERT_TRUE(pasv.has_value());
    EXPECT_EQ(pasv->value(), 2580);

    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode (127,0,0,1,10).").has_value());
    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode (127,0,0,1,999,20).").has_value());

    const auto epsv = parse_epsv_port("Entering Extended Passive Mode (|||6446|)");
    ASSERT_TRUE(epsv.has_value());
    EXPECT_EQ(epsv->value(), 6446);

    const auto custom = parse_epsv_port("Entering Extended Passive Mode (!!!21!)");
    ASSERT_TRUE(custom.has_value());
    EXPECT_EQ(custom->value(), 21);

    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|||0|)").has_value());
    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|||1000000|)").has_value());
    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|||21!)").has_value());
}

TEST(FtpDataChannel, PortAndEprtArguments) {
    const auto ipv4 = ip_address::parse("127.0.0.1", ports{2580});
    ASSERT_TRUE(ipv4.has_value());
    EXPECT_EQ(format_port_argument(*ipv4, ports{2580}), "127,0,0,1,10,20");
    ip_address parsed;
    ASSERT_TRUE(parse_port_argument("127,0,0,1,10,20", parsed));
    EXPECT_EQ(parsed.to_ip_string(), "127.0.0.1");
    EXPECT_EQ(parsed.port().value(), 2580);
    EXPECT_FALSE(parse_port_argument("127,0,0,1,0,0", parsed));

    EXPECT_EQ(format_eprt_argument(*ipv4, ports{2580}), "|1|127.0.0.1|2580|");
    ASSERT_TRUE(parse_eprt_argument("|1|127.0.0.1|2580|", parsed));
    EXPECT_EQ(parsed.to_ip_string(), "127.0.0.1");
    EXPECT_FALSE(parse_eprt_argument("|2|127.0.0.1|2580|", parsed));

    const auto ipv6 = ip_address::parse("::1", ports{2121});
    ASSERT_TRUE(ipv6.has_value());
    EXPECT_EQ(format_eprt_argument(*ipv6, ports{2121}), "|2|::1|2121|");
    ASSERT_TRUE(parse_eprt_argument("|2|::1|2121|", parsed));
    EXPECT_TRUE(parsed.is_ipv6());
}

TEST(FtpDataChannel, PasvAndEpsvRejectMalformed) {
    EXPECT_FALSE(parse_pasv_port("").has_value());
    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode ()").has_value());
    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode (127,0,0,1,10,20").has_value());
    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode (127,0,0,1,10,20,30)").has_value());
    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode (127,0,0,1,a,20)").has_value());
    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode (127,0,0,1,256,20)").has_value());
    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode (127,0,0,1,0,0)").has_value());
    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode (127,0,0,1,-1,20)").has_value());
    const auto max_port = parse_pasv_port("Entering Passive Mode (127,0,0,1,255,255)");
    ASSERT_TRUE(max_port.has_value());
    EXPECT_EQ(max_port->value(), 65535);

    EXPECT_FALSE(parse_epsv_port("").has_value());
    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|||)").has_value());
    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode ( |||21|)").has_value());
    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|!|21|)").has_value());
    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|||abc|)").has_value());
    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|||65536|)").has_value());
    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|||21|extra)").has_value());
    const auto custom = parse_epsv_port("Entering Extended Passive Mode (]]]21])");
    ASSERT_TRUE(custom.has_value());
    EXPECT_EQ(custom->value(), 21);
    const auto max_epsv = parse_epsv_port("Entering Extended Passive Mode (|||65535|)");
    ASSERT_TRUE(max_epsv.has_value());
    EXPECT_EQ(max_epsv->value(), 65535);
}

TEST(FtpDataChannel, PortAndEprtFormattingErrors) {
    const ip_address empty;
    EXPECT_THROW(static_cast<void>(format_port_argument(empty, ports{21})), ftp_exception);
    EXPECT_THROW(static_cast<void>(format_eprt_argument(empty, ports{21})), ftp_exception);

    const auto valid = ip_address::parse("127.0.0.1", ports{21});
    ASSERT_TRUE(valid.has_value());
    EXPECT_THROW(static_cast<void>(format_port_argument(*valid, ports{0})), ftp_exception);
    EXPECT_THROW(static_cast<void>(format_eprt_argument(*valid, ports{0})), ftp_exception);

    const auto ipv6 = ip_address::parse("::1", ports{21});
    ASSERT_TRUE(ipv6.has_value());
    EXPECT_THROW(static_cast<void>(format_port_argument(*ipv6, ports{21})), ftp_exception);
}

TEST(FtpDataChannel, PortAndEprtParsingErrors) {
    ip_address parsed;
    EXPECT_FALSE(parse_port_argument("", parsed));
    EXPECT_FALSE(parse_port_argument("127,0,0,1,10", parsed));
    EXPECT_FALSE(parse_port_argument("127,0,0,1,10,20,30", parsed));
    EXPECT_FALSE(parse_port_argument("127,0,0,1,256,20", parsed));
    EXPECT_FALSE(parse_port_argument("127,0,0,1,0,0", parsed));
    EXPECT_FALSE(parse_port_argument("127,0,0,999,10,20", parsed));

    EXPECT_FALSE(parse_eprt_argument("", parsed));
    EXPECT_FALSE(parse_eprt_argument("|1|127.0.0.1|21", parsed));
    EXPECT_FALSE(parse_eprt_argument("|1|127.0.0.1|21|extra", parsed));
    EXPECT_FALSE(parse_eprt_argument("|3|127.0.0.1|21|", parsed));
    EXPECT_FALSE(parse_eprt_argument("|11|127.0.0.1|21|", parsed));
    EXPECT_FALSE(parse_eprt_argument("|1|127.0.0.1|0|", parsed));
    EXPECT_FALSE(parse_eprt_argument("|1|127.0.0.1|65536|", parsed));
    EXPECT_FALSE(parse_eprt_argument("|1|127.0.0.1|abc|", parsed));
    EXPECT_FALSE(parse_eprt_argument("|1|not-an-ip|21|", parsed));
    EXPECT_FALSE(parse_eprt_argument("|1|::1|21|", parsed));
    EXPECT_FALSE(parse_eprt_argument("|2|127.0.0.1|21|", parsed));
    EXPECT_FALSE(parse_eprt_argument(" |1|127.0.0.1|21|", parsed));
    EXPECT_TRUE(parse_port_argument("127,0,0,1,255,255", parsed));
    EXPECT_EQ(parsed.port().value(), 65535);
    EXPECT_TRUE(parse_eprt_argument("!1!127.0.0.1!21!", parsed));
    EXPECT_TRUE(parse_eprt_argument("~2~::1~21~", parsed));
    EXPECT_EQ(parsed.port().value(), 21);
    EXPECT_FALSE(parse_eprt_argument("\x1f"
                                     "1"
                                     "\x1f"
                                     "127.0.0.1"
                                     "\x1f"
                                     "21"
                                     "\x1f",
                                     parsed));
    EXPECT_FALSE(parse_eprt_argument("\x7f"
                                     "1"
                                     "\x7f"
                                     "127.0.0.1"
                                     "\x7f"
                                     "21"
                                     "\x7f",
                                     parsed));
}

TEST(FtpDataChannel, ChannelReadWriteAndMove) {
    auto pair = make_data_pair();
    ftp_data_channel channel{move(pair.server)};
    EXPECT_TRUE(channel.is_open());
    EXPECT_FALSE(channel.is_tls_active());
    EXPECT_FALSE(channel.session_reused());

    const string payload = "hello channel";
    pair.client.send_all(memory_view<const char>(payload.data(), payload.size()));
    pair.client.close();
    const auto received = channel.read_all();
    ASSERT_EQ(received.size(), payload.size());
    EXPECT_EQ(string_view(received.data(), received.size()), "hello channel");
    channel.close();
    EXPECT_FALSE(channel.is_open());
    channel.close();

    auto second = make_data_pair();
    ftp_data_channel writer{move(second.server)};
    writer.write_all("abc", 3);
    EXPECT_EQ(receive_exact(second.client, 3), "abc");
    writer.close();

    auto third = make_data_pair();
    ftp_data_channel first{move(third.server)};
    ftp_data_channel moved{move(first)};
    EXPECT_TRUE(moved.is_open());
    EXPECT_FALSE(first.is_open());
    auto target_pair = make_data_pair();
    ftp_data_channel target{move(target_pair.server)};
    target = move(target);
    target = move(moved);
    EXPECT_TRUE(target.is_open());
    EXPECT_FALSE(moved.is_open());
    target.close();
}

TEST(FtpDataChannel, ReadAllRespectsLimitAndTlsGuards) {
    auto pair = make_data_pair();
    ftp_data_channel channel{move(pair.server)};
    send_text(pair.client, "0123456789");
    EXPECT_THROW(static_cast<void>(channel.read_all(4_B)), ftp_exception);
    pair.client.close();
    channel.close();

    ftp_data_channel closed;
    EXPECT_FALSE(closed.is_open());
    ssl_context ctx{ssl_method::tls_server};
    EXPECT_THROW(closed.start_tls_client(ctx), ftp_exception);
    EXPECT_THROW(closed.start_tls_server(ctx), ftp_exception);
}

TEST(FtpDataChannel, ListenerTimeoutAndAccept) {
    ftp_data_listener listener;
    EXPECT_FALSE(listener.is_open());
    EXPECT_EQ(listener.local_port().value(), 0);
    EXPECT_FALSE(listener.accept(milliseconds{0}).has_value());
    listener.close();

    listener.open(ip_family::inet4);
    EXPECT_TRUE(listener.is_open());
    const ports port = listener.local_port();
    ASSERT_NE(port.value(), 0);
    EXPECT_FALSE(listener.accept(milliseconds{0}).has_value());

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(ip_address::loopback(port), milliseconds{2000}));
    auto accepted = listener.accept(milliseconds{2000});
    ASSERT_TRUE(accepted.has_value());
    EXPECT_TRUE(accepted->is_open());
    accepted->write_all("from server", 11);
    EXPECT_EQ(receive_exact(client, 11), "from server");

    send_text(client, "from client");
    client.close();
    const auto data = accepted->read_all();
    EXPECT_EQ(string_view(data.data(), data.size()), "from client");
    accepted->close();
    listener.close();
    EXPECT_FALSE(listener.is_open());

    ftp_data_listener other;
    other.open(ip_family::inet4);
    ASSERT_NE(other.local_port().value(), 0);
    ftp_data_listener moved{move(other)};
    EXPECT_TRUE(moved.is_open());
    EXPECT_FALSE(other.is_open());
    ftp_data_listener target;
    target = move(moved);
    EXPECT_TRUE(target.is_open());
    EXPECT_FALSE(moved.is_open());
    target.close();
}

#ifdef NEFORCE_STANDARD_20
TEST(FtpDataChannel, AsyncPlainReadWriteAndAccept) {
    reactor ctx;
    auto pair = make_data_pair();
    ftp_data_channel channel{move(pair.server)};
    send_text(pair.client, "async data");
    pair.client.close();
    const auto data = ::test::run(ctx, channel.async_read_all(64, {}));
    ASSERT_TRUE(data) << data.error().message().data();
    EXPECT_EQ(string_view(data->data(), data->size()), "async data");
    channel.close();

    auto limit_pair = make_data_pair();
    ftp_data_channel limited{move(limit_pair.server)};
    send_text(limit_pair.client, "0123456789");
    EXPECT_FALSE(::test::run(ctx, limited.async_read_all(4, {})));
    limit_pair.client.close();
    limited.close();

    auto write_pair = make_data_pair();
    ftp_data_channel writer{move(write_pair.server)};
    ASSERT_TRUE(::test::run(ctx, writer.async_write_all(string_view("async out"), {})));
    EXPECT_EQ(receive_exact(write_pair.client, 9), "async out");
    writer.close();

    ftp_data_channel closed_channel;
    EXPECT_FALSE(::test::run(ctx, closed_channel.async_read_all(8, {})));
    EXPECT_FALSE(::test::run(ctx, closed_channel.async_write_all(string_view("x"), {})));

    ftp_data_listener listener;
    listener.open(ip_family::inet4, ip_address::loopback(ports{0}));
    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(ip_address::loopback(listener.local_port()), milliseconds{2000}));
    auto accepted = ::test::run(ctx, listener.async_accept({}));
    ASSERT_TRUE(accepted) << accepted.error().message().data();
    EXPECT_TRUE(accepted->is_open());
    accepted->close();
    listener.close();
    EXPECT_FALSE(::test::run(ctx, listener.async_accept({})));

    ftp_data_channel closed_for_tls;
    ssl_context ctx_server{ssl_method::tls_server};
    EXPECT_FALSE(::test::run(ctx, closed_for_tls.async_start_tls_client(ctx_server, "localhost", nullptr, {})));
    EXPECT_FALSE(::test::run(ctx, closed_for_tls.async_start_tls_server(ctx_server, nullptr, {})));
}

TEST(FtpDataChannel, AsyncTlsClientAndServer) {
    path cert;
    path key;
    if (!neforce::test::resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "TLS test certificate is not available";
    }
    ssl_context server_ctx{ssl_method::tls_server};
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    ssl_context client_ctx{ssl_method::tls_client};
    client_ctx.set_verify_mode(ssl_verify::none);

    reactor ctx;
    {
        auto pair = make_data_pair();
        ftp_data_channel channel{move(pair.server)};
        bool server_ok = false;
        thread server_thread([&] {
            ssl_stream stream{server_ctx};
            stream.set_fd(pair.client.release());
            stream.accept();
            server_ok = true;
            char buffer[16]{};
            const ssize_t got = stream.read(buffer, sizeof(buffer));
            server_ok = got == 7;
            stream.close();
        });
        const auto handshake = ::test::run(ctx, channel.async_start_tls_client(client_ctx, "localhost", nullptr, {}));
        ASSERT_TRUE(handshake) << handshake.error().message().data();
        ASSERT_TRUE(::test::run(ctx, channel.async_write_all(string_view("payload"), {})));
        channel.close();
        server_thread.join();
        EXPECT_TRUE(server_ok);
        EXPECT_TRUE(channel.is_tls_active() == false);
    }
    {
        auto pair = make_data_pair();
        ftp_data_channel channel{move(pair.server)};
        bool client_ok = false;
        thread client_thread([&] {
            ssl_stream stream{client_ctx};
            stream.set_fd(pair.client.release());
            stream.set_sni_hostname("localhost");
            client_ok = stream.connect();
            char buffer[16]{};
            const ssize_t got = stream.read(buffer, sizeof(buffer));
            client_ok = client_ok && got == 7;
            stream.close();
        });
        const auto handshake = ::test::run(ctx, channel.async_start_tls_server(server_ctx, nullptr, {}));
        ASSERT_TRUE(handshake) << handshake.error().message().data();
        ASSERT_TRUE(::test::run(ctx, channel.async_write_all(string_view("payload"), {})));
        channel.close();
        client_thread.join();
        EXPECT_TRUE(client_ok);
    }
    {
        auto pair = make_data_pair();
        ftp_data_channel channel{move(pair.server)};
        pair.client.close();
        EXPECT_FALSE(::test::run(ctx, channel.async_start_tls_client(client_ctx, "localhost", nullptr, {})));
    }
    {
        auto pair = make_data_pair();
        ftp_data_channel channel{move(pair.server)};
        pair.client.close();
        EXPECT_FALSE(::test::run(ctx, channel.async_start_tls_server(server_ctx, nullptr, {})));
    }
}
#endif
