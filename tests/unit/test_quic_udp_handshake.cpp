#include <gtest/gtest.h>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/network/http/http3/quic_udp_transport.hpp>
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
