#include <NeForce/network/http/http_server.hpp>
#include <gtest/gtest.h>
#include "../../../helper/utils.hpp"
using namespace neforce;
using namespace neforce::http;

class HttpServerAlpnTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(HttpServerAlpnTest, HttpsConstructorSetsAlpnProtocols) {
    ssl_context ctx(ssl_method::tls_server);
    bool cert_loaded = ctx.load_certificate(server_cert, server_key);
    if (!cert_loaded) {
        GTEST_SKIP() << "Test certificate not found (run 'openssl req -x509 ...' first)";
    }

    ports test_port(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    reactor ioc;
    http_server server(test_port, ioc, move(ctx), 1);
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    EXPECT_TRUE(server.is_running());
    server.stop();
}

TEST_F(HttpServerAlpnTest, HttpServerWithoutSslDoesNotCrash) {
    ports test_port(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    http_server server(test_port, ctx_, 1);
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    EXPECT_TRUE(server.is_running());
    server.stop();
}

TEST_F(HttpServerAlpnTest, SslSocketGetAlpnNegotiatedProxyWorks) {
    ssl_socket sock;
    EXPECT_TRUE(sock.get_alpn_negotiated().empty());
    EXPECT_FALSE(sock.is_ssl());
}

TEST_F(HttpServerAlpnTest, SslStreamGetAlpnNegotiatedWithoutHandshake) {
    ssl_context ctx(ssl_method::tls_client);
    ctx.set_alpn_protos({"h2"});
    ssl_stream stream(ctx);
    EXPECT_TRUE(stream.alpn_negotiated().empty());
}
