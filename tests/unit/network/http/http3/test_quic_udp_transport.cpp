#include <NeForce/core/file/file.hpp>
#include <NeForce/network/http/http3/quic_udp_transport.hpp>
#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    string read_file(const path& file) {
        const neforce::file f(file);
        return f.read();
    }

    bool find_cert(path& cert, path& key) {
        path base = path::current_path();
        for (int i = 0; i < 5; ++i) {
            if ((base / "tests/resource/test-server.crt").exists() &&
                (base / "tests/resource/test-server.key").exists()) {
                cert = base / "tests/resource/test-server.crt";
                key = base / "tests/resource/test-server.key";
                return true;
            }
            base = base.parent_path();
        }
        return false;
    }
} // namespace


TEST(QuicUdpHandshakeTest, ClientServerCompleteTlsHandshakeOverUdp) {
    path cert;
    path key;
    if (!find_cert(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(0, read_file(cert), read_file(key));
    shared_ptr<quic_udp_transport> server_transport;
    thread server_thread([&] { server_transport = server.accept(milliseconds(5000)); });
    this_thread::sleep_for(milliseconds(50));

    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    server_thread.join();
    ASSERT_NE(client, nullptr);
    ASSERT_NE(server_transport, nullptr);
    EXPECT_TRUE(client->connected());
    EXPECT_TRUE(server_transport->connected());
}

TEST(QuicUdpHttp3Test, GetOverRealUdpTlsAndHttp3) {
    path cert;
    path key;
    if (!find_cert(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    quic_udp_server server(0, read_file(cert), read_file(key));
    http_router router;
    router.get("/hello", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_header("content-type", "text/plain");
        response.body = "h3-over-udp";
    });

    atomic<bool> server_done{false};
    shared_ptr<quic_udp_transport> server_transport;
    thread server_thread([&] {
        server_transport = server.accept(milliseconds(5000));
        if (server_transport == nullptr) {
            server_done = true;
            return;
        }
        http3_server h3(*server_transport, router);
        h3.start();
        while (!server_done) {
            this_thread::sleep_for(milliseconds(10));
        }
    });
    this_thread::sleep_for(milliseconds(50));

    auto client_transport = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client_transport, nullptr);
    http3_client client(*client_transport);
    client.start();

    http_client_request request;
    request.method = http_method::GET();
    request.scheme = "https";
    request.host = "localhost";
    request.path = "/hello";
    const auto response = client.request(request, milliseconds(5000));

    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "h3-over-udp");
    EXPECT_EQ(response.header("content-type"), "text/plain");

    ASSERT_TRUE(client_transport->migrate(0));
    const auto second = client.request(request, milliseconds(5000));
    EXPECT_EQ(second.status, 200u);
    EXPECT_EQ(second.body, "h3-over-udp");

    server_done = true;
    server_thread.join();
}
