#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/ftp/ftp_socket.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::ftp;

namespace {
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


TEST(FtpSocket, ReadAndWriteResponseOverTcp) {
    auto pair = make_tcp_pair();
    testable_ftp_socket socket{move(pair.server)};

    pair.client.send_all("220 Hello\r\n");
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
        pair.client.send_all("211-Features:\r\n UTF8\r\n MDTM\r\n211 End\r\n");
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
