#include <NeForce/network/ftp/ftp_session.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::ftp;

namespace {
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

    string read_control_line(tcp_socket& sock) {
        string line;
        char ch = 0;
        while (true) {
            const ssize_t received = sock.receive(memory_view<char>(&ch, 1));
            if (received <= 0) {
                return line;
            }
            if (ch == '\n') {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                return line;
            }
            line += ch;
        }
    }
} // namespace


TEST(FtpSession, PassiveModeRoundTrip) {
    auto pair = make_tcp_pair();
    ftp_session session{move(pair.server)};

    session.enter_passive(ip_family::inet4);
    session.reply_pasv();
    const string reply = read_control_line(pair.client);
    ASSERT_TRUE(reply.starts_with("227 "));

    const auto port = parse_pasv_port(reply.view());
    ASSERT_TRUE(port.has_value());

    tcp_socket data_client;
    data_client.open(ip_family::inet4);
    ASSERT_TRUE(data_client.connect(ip_address::loopback(*port), milliseconds{2000}));

    auto data = session.accept_data(milliseconds{2000});
    ASSERT_TRUE(data.has_value());
    data->write_all("payload", 7);

    char buffer[16]{};
    const ssize_t received = data_client.receive(memory_view<char>(buffer, sizeof(buffer)));
    EXPECT_EQ(received, 7);
    EXPECT_EQ(string_view(buffer, 7), "payload");
}

TEST(FtpSession, RejectsSpoofedActiveModeAddress) {
    auto pair = make_tcp_pair();
    ftp_session session{move(pair.server)};

    const auto spoofed = ip_address::parse("10.0.0.1", ports{2580});
    ASSERT_TRUE(spoofed.has_value());
    const string argument = format_port_argument(*spoofed, ports{2580});
    EXPECT_THROW(static_cast<void>(session.open_active(argument.view(), false)), ftp_exception);
}
