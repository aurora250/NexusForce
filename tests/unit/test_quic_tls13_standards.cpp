#include <gtest/gtest.h>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/network/http/http3/quic_tls13.hpp>
using namespace neforce;
using namespace neforce::http;

namespace {
    string read_text_file(const path& file) {
        const neforce::file f(file);
        return f.read();
    }

    bool resolve_test_certificate(path& cert, path& key) {
        path base = path::current_path();
        for (int depth = 0; depth < 5; ++depth) {
            const path cert_candidate = base / "tests/resource/test-server.crt";
            const path key_candidate = base / "tests/resource/test-server.key";
            if (cert_candidate.exists() && key_candidate.exists()) {
                cert = cert_candidate;
                key = key_candidate;
                return true;
            }
            base = base.parent_path();
        }
        return false;
    }
} // namespace


TEST(QuicTls13Test, FullOneRttHandshakeMatchesKeys) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert_path);
    server_config.private_key_pem = read_text_file(key_path);
    server_config.alpn = "h3";
    server_config.verify_peer = false;

    quic_tls13_config client_config;
    client_config.alpn = "h3";
    client_config.verify_peer = false;

    quic_tls13_client client(client_config);
    quic_tls13_server server(server_config);

    const byte_vector client_hello = client.make_client_hello();
    EXPECT_FALSE(client_hello.empty());

    byte_vector server_hello;
    byte_vector server_flight;
    ASSERT_TRUE(server.accept_client_hello(
            string_view(reinterpret_cast<const char*>(client_hello.data()), client_hello.size()), server_hello,
            server_flight));
    EXPECT_FALSE(server_hello.empty());
    EXPECT_FALSE(server_flight.empty());

    ASSERT_TRUE(client.accept_server_hello(
            string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size())));
    EXPECT_TRUE(client.hello_complete());

    byte_vector client_finished;
    ASSERT_TRUE(client.accept_server_flight(
            string_view(reinterpret_cast<const char*>(server_flight.data()), server_flight.size()), client_finished));
    EXPECT_TRUE(client.complete());
    EXPECT_EQ(client_finished.size(), 36u);

    ASSERT_TRUE(server.accept_client_finished(
            string_view(reinterpret_cast<const char*>(client_finished.data()), client_finished.size())));
    EXPECT_TRUE(server.complete());

    const quic_packet_keys client_hs = client.client_handshake_keys();
    const quic_packet_keys server_hs = server.client_handshake_keys();
    EXPECT_EQ(byte_vector(client_hs.key, client_hs.key + 16), byte_vector(server_hs.key, server_hs.key + 16));
    EXPECT_EQ(byte_vector(client_hs.iv, client_hs.iv + 12), byte_vector(server_hs.iv, server_hs.iv + 12));

    const quic_packet_keys client_ap = client.client_application_keys();
    const quic_packet_keys server_ap = server.client_application_keys();
    EXPECT_EQ(byte_vector(client_ap.key, client_ap.key + 16), byte_vector(server_ap.key, server_ap.key + 16));
    EXPECT_EQ(byte_vector(client_ap.iv, client_ap.iv + 12), byte_vector(server_ap.iv, server_ap.iv + 12));
}

TEST(QuicTls13Test, TamperedServerFinishedIsRejected) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert_path);
    server_config.private_key_pem = read_text_file(key_path);

    quic_tls13_client client({});
    quic_tls13_server server(server_config);
    const byte_vector client_hello = client.make_client_hello();
    byte_vector server_hello;
    byte_vector server_flight;
    ASSERT_TRUE(server.accept_client_hello(
            string_view(reinterpret_cast<const char*>(client_hello.data()), client_hello.size()), server_hello,
            server_flight));
    ASSERT_TRUE(client.accept_server_hello(
            string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size())));

    server_flight.back() ^= 0x01;
    byte_vector client_finished;
    EXPECT_FALSE(client.accept_server_flight(
            string_view(reinterpret_cast<const char*>(server_flight.data()), server_flight.size()), client_finished));
}
