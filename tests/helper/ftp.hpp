#ifndef NEFORCE_TESTS_FTP_HELPER_HPP__
#define NEFORCE_TESTS_FTP_HELPER_HPP__
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <gtest/gtest.h>
namespace test {
    using namespace neforce;

    struct tcp_pair {
        tcp_socket client;
        tcp_socket server;
    };

    inline tcp_pair make_tcp_pair() {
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

    inline string read_control_line(tcp_socket& sock) {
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
} // namespace test
#endif // NEFORCE_TESTS_FTP_HELPER_HPP__
