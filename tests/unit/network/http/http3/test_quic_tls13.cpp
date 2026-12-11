#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/network/http/http3/quic_tls13.hpp>
#include <gtest/gtest.h>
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

    bool split_messages(const byte_vector& flight, vector<byte_vector>& messages) {
        messages.clear();
        size_t offset = 0;
        while (offset < flight.size()) {
            if (offset + 4 > flight.size()) {
                return false;
            }
            const uint32_t length = (static_cast<uint32_t>(flight[offset + 1]) << 16) |
                                    (static_cast<uint32_t>(flight[offset + 2]) << 8) |
                                    static_cast<uint32_t>(flight[offset + 3]);
            if (offset + 4 + length > flight.size()) {
                return false;
            }
            messages.emplace_back(flight.begin() + offset, flight.begin() + offset + 4 + length);
            offset += 4 + length;
        }
        return !messages.empty();
    }

    byte_vector join_messages(const vector<byte_vector>& messages, const size_t count) {
        byte_vector flight;
        for (size_t index = 0; index < count && index < messages.size(); ++index) {
            flight.insert(flight.end(), messages[index].begin(), messages[index].end());
        }
        return flight;
    }

    bool prepare_handshake(const quic_tls13_config& client_config, const string& cert_pem, const string& key_pem,
                           byte_vector& client_hello, byte_vector& server_hello, vector<byte_vector>& messages,
                           unique_ptr<quic_tls13_client>& client) {
        quic_tls13_config server_config;
        server_config.certificate_pem = cert_pem;
        server_config.private_key_pem = key_pem;
        quic_tls13_server server(server_config);
        client = make_unique<quic_tls13_client>(client_config);
        client_hello = client->make_client_hello();
        byte_vector flight;
        if (!server.accept_client_hello(
                    string_view(reinterpret_cast<const char*>(client_hello.data()), client_hello.size()), server_hello,
                    flight)) {
            return false;
        }
        if (!client->accept_server_hello(
                    string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size()))) {
            return false;
        }
        return split_messages(flight, messages) && messages.size() == 4;
    }

    byte_vector make_empty_certificate_message() {
        byte_vector message;
        byte_writer writer(message);
        writer.write_u8(11);
        writer.write_be24(4);
        writer.write_u8(0);
        writer.write_be24(0);
        return message;
    }

    byte_vector certificate_verify_content_of(const byte_vector& client_hello, const byte_vector& server_hello,
                                              const vector<byte_vector>& messages) {
        byte_vector transcript;
        transcript.insert(transcript.end(), client_hello.view());
        transcript.insert(transcript.end(), server_hello.view());
        transcript.insert(transcript.end(), messages[0].view());
        transcript.insert(transcript.end(), messages[1].view());
        const byte_vector hash = SHA256::hash(transcript.view());
        byte_vector content(64, 0x20);
        constexpr string_view context = "TLS 1.3, server CertificateVerify";
        content.insert(content.end(), context.data(), context.data() + context.size());
        content.push_back(0);
        content.insert(content.end(), hash.view());
        return content;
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
    EXPECT_FALSE(client.complete());
}

TEST(QuicTls13Test, EncryptedExtensionsAloneDoesNotCompleteHandshake) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config client_config;
    client_config.verify_peer = false;
    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> client;
    ASSERT_TRUE(prepare_handshake(client_config, cert_pem, key_pem, client_hello, server_hello, messages, client));

    const byte_vector flight = join_messages(messages, 1);
    byte_vector client_finished;
    EXPECT_FALSE(client->accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                              client_finished));
    EXPECT_FALSE(client->complete());
    EXPECT_TRUE(client_finished.empty());
}

TEST(QuicTls13Test, MissingFinishedIsRejected) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config client_config;
    client_config.verify_peer = false;
    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> client;
    ASSERT_TRUE(prepare_handshake(client_config, cert_pem, key_pem, client_hello, server_hello, messages, client));

    const byte_vector flight = join_messages(messages, 3);
    byte_vector client_finished;
    EXPECT_FALSE(client->accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                              client_finished));
    EXPECT_FALSE(client->complete());
}

TEST(QuicTls13Test, MissingCertificateVerifyIsRejected) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config client_config;
    client_config.verify_peer = false;
    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> client;
    ASSERT_TRUE(prepare_handshake(client_config, cert_pem, key_pem, client_hello, server_hello, messages, client));

    byte_vector flight = join_messages(messages, 2);
    flight.insert(flight.end(), messages[3].begin(), messages[3].end());
    byte_vector client_finished;
    EXPECT_FALSE(client->accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                              client_finished));
    EXPECT_FALSE(client->complete());
}

TEST(QuicTls13Test, TamperedCertificateVerifyIsRejected) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config client_config;
    client_config.verify_peer = false;
    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> client;
    ASSERT_TRUE(prepare_handshake(client_config, cert_pem, key_pem, client_hello, server_hello, messages, client));

    vector<byte_vector> tampered = messages;
    ASSERT_GT(tampered[2].size(), 8u);
    tampered[2].back() ^= 0x01;
    const byte_vector flight = join_messages(tampered, tampered.size());
    byte_vector client_finished;
    EXPECT_FALSE(client->accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                              client_finished));
    EXPECT_FALSE(client->complete());
}

TEST(QuicTls13Test, CertificateVerifyContentMatchesExpectedConstruction) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config client_config;
    client_config.verify_peer = false;
    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> client;
    ASSERT_TRUE(prepare_handshake(client_config, cert_pem, key_pem, client_hello, server_hello, messages, client));

    const byte_vector expected = certificate_verify_content_of(client_hello, server_hello, messages);
    EXPECT_EQ(expected.size(), 130u);

    ASSERT_GT(messages[2].size(), 8u);
    const uint16_t scheme = static_cast<uint16_t>((messages[2][4] << 8) | messages[2][5]);
    const uint16_t signature_length = static_cast<uint16_t>((messages[2][6] << 8) | messages[2][7]);
    ASSERT_EQ(messages[2].size(), static_cast<size_t>(8 + signature_length));
    const byte_vector signature(messages[2].begin() + 8, messages[2].end());

    vector<byte_vector> chain;
    ASSERT_TRUE(quic_certificate_chain_to_der(cert_pem.view(), chain));
    const optional<x509_cert> leaf = x509_cert::parse(const_byte_view(chain.front().data(), chain.front().size()));
    ASSERT_TRUE(leaf.has_value());
    const public_key key = leaf->subject_public_key();
    ASSERT_TRUE(key.is_valid());
    EXPECT_TRUE(key.verify(static_cast<signature_algorithm>(scheme), expected.view(), signature.view()));

    byte_vector wrong_context = expected;
    wrong_context[64 + 14] = 'x';
    EXPECT_FALSE(key.verify(static_cast<signature_algorithm>(scheme), wrong_context.view(), signature.view()));
}

TEST(QuicTls13Test, CertificateMessageUsesTls13Encoding) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> client;
    ASSERT_TRUE(
            prepare_handshake(quic_tls13_config{}, cert_pem, key_pem, client_hello, server_hello, messages, client));

    const byte_vector& certificate = messages[1];
    ASSERT_GE(certificate.size(), 8u);
    EXPECT_EQ(certificate[0], 11);
    EXPECT_EQ(certificate[4], 0);
    const uint32_t list_length = (static_cast<uint32_t>(certificate[5]) << 16) |
                                 (static_cast<uint32_t>(certificate[6]) << 8) | certificate[7];
    EXPECT_EQ(static_cast<size_t>(list_length) + 8, certificate.size());
    const uint32_t der_length = (static_cast<uint32_t>(certificate[8]) << 16) |
                                (static_cast<uint32_t>(certificate[9]) << 8) | certificate[10];
    EXPECT_EQ(static_cast<size_t>(der_length) + 3 + 2, list_length);
    const size_t extension_offset = 11 + der_length;
    ASSERT_EQ(extension_offset + 2, certificate.size());
    EXPECT_EQ(certificate[extension_offset], 0);
    EXPECT_EQ(certificate[extension_offset + 1], 0);

    vector<byte_vector> chain;
    ASSERT_TRUE(quic_certificate_chain_to_der(cert_pem.view(), chain));
    ASSERT_FALSE(chain.empty());
    EXPECT_EQ(byte_vector(certificate.begin() + 11, certificate.begin() + 11 + der_length), chain.front());
}

TEST(QuicTls13Test, EmptyCertificateChainIsRejected) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config client_config;
    client_config.verify_peer = false;
    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> client;
    ASSERT_TRUE(prepare_handshake(client_config, cert_pem, key_pem, client_hello, server_hello, messages, client));

    byte_vector flight = messages[0];
    const byte_vector empty_certificate = make_empty_certificate_message();
    flight.insert(flight.end(), empty_certificate.begin(), empty_certificate.end());
    flight.insert(flight.end(), messages[2].begin(), messages[2].end());
    flight.insert(flight.end(), messages[3].begin(), messages[3].end());
    byte_vector client_finished;
    EXPECT_FALSE(client->accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                              client_finished));
    EXPECT_FALSE(client->complete());
}

TEST(QuicTls13Test, VerifyPeerDefaultsToTrue) {
    const quic_tls13_config config;
    EXPECT_TRUE(config.verify_peer);
}

TEST(QuicTls13Test, UntrustedServerCertificateIsRejected) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config client_config;
    EXPECT_TRUE(client_config.verify_peer);
    client_config.server_name = "localhost";
    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> client;
    ASSERT_TRUE(prepare_handshake(client_config, cert_pem, key_pem, client_hello, server_hello, messages, client));

    const byte_vector flight = join_messages(messages, messages.size());
    byte_vector client_finished;
    EXPECT_FALSE(client->accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                              client_finished));
    EXPECT_FALSE(client->complete());
}

TEST(QuicTls13Test, TrustedServerCertificateIsAccepted) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config client_config;
    client_config.server_name = "localhost";
    const optional<x509_cert> trusted = x509_cert::parse_pem(cert_pem.view());
    ASSERT_TRUE(trusted.has_value());
    client_config.trust_store.add_certificate(*trusted);

    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> client;
    ASSERT_TRUE(prepare_handshake(client_config, cert_pem, key_pem, client_hello, server_hello, messages, client));

    const byte_vector flight = join_messages(messages, messages.size());
    byte_vector client_finished;
    EXPECT_TRUE(client->accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                             client_finished));
    EXPECT_TRUE(client->complete());
    EXPECT_EQ(client_finished.size(), 36u);
}

TEST(QuicTls13Test, HostnameMismatchIsRejected) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config client_config;
    client_config.server_name = "example.com";
    const optional<x509_cert> trusted = x509_cert::parse_pem(cert_pem.view());
    ASSERT_TRUE(trusted.has_value());
    client_config.trust_store.add_certificate(*trusted);

    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> client;
    ASSERT_TRUE(prepare_handshake(client_config, cert_pem, key_pem, client_hello, server_hello, messages, client));

    const byte_vector flight = join_messages(messages, messages.size());
    byte_vector client_finished;
    EXPECT_FALSE(client->accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                              client_finished));
    EXPECT_FALSE(client->complete());
}

TEST(QuicTls13Test, AlpnMismatchIsRejected) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config client_config;
    client_config.verify_peer = false;
    client_config.alpn = "http/1.1";

    quic_tls13_config server_config;
    server_config.certificate_pem = cert_pem;
    server_config.private_key_pem = key_pem;
    server_config.alpn = "h3";

    quic_tls13_server server(server_config);
    quic_tls13_client client(client_config);
    const byte_vector client_hello = client.make_client_hello();
    byte_vector server_hello;
    byte_vector server_flight;
    EXPECT_FALSE(server.accept_client_hello(
            string_view(reinterpret_cast<const char*>(client_hello.data()), client_hello.size()), server_hello,
            server_flight));
    EXPECT_FALSE(server.complete());
}

TEST(QuicTls13Test, ResetAllowsFreshHandshake) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);

    quic_tls13_config server_config;
    server_config.certificate_pem = cert_pem;
    server_config.private_key_pem = key_pem;
    server_config.alpn = "h3";
    server_config.verify_peer = false;
    quic_tls13_config client_config;
    client_config.alpn = "h3";
    client_config.verify_peer = false;

    quic_tls13_client client(client_config);
    quic_tls13_server server(server_config);

    const auto handshake = [&]() {
        const byte_vector client_hello = client.make_client_hello();
        byte_vector server_hello;
        byte_vector server_flight;
        if (!server.accept_client_hello(
                    string_view(reinterpret_cast<const char*>(client_hello.data()), client_hello.size()), server_hello,
                    server_flight)) {
            return false;
        }
        if (!client.accept_server_hello(
                    string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size()))) {
            return false;
        }
        byte_vector client_finished;
        if (!client.accept_server_flight(
                    string_view(reinterpret_cast<const char*>(server_flight.data()), server_flight.size()),
                    client_finished)) {
            return false;
        }
        return server.accept_client_finished(
                string_view(reinterpret_cast<const char*>(client_finished.data()), client_finished.size()));
    };

    ASSERT_TRUE(handshake());
    EXPECT_TRUE(client.complete());
    EXPECT_TRUE(server.complete());

    client.reset();
    server.reset();
    EXPECT_FALSE(client.complete());
    EXPECT_FALSE(client.hello_complete());
    EXPECT_FALSE(server.complete());

    ASSERT_TRUE(handshake());
    EXPECT_TRUE(client.complete());
    EXPECT_TRUE(server.complete());
}

TEST(QuicTls13Test, TruncatedServerHelloDoesNotReadOutOfBounds) {
    for (size_t size = 0; size <= 40; ++size) {
        byte_vector malformed(size, 0);
        if (size >= 4) {
            malformed[0] = 2;
            malformed[3] = static_cast<byte_t>(size - 4);
        }
        quic_tls13_client client({});
        EXPECT_FALSE(client.accept_server_hello(
                string_view(reinterpret_cast<const char*>(malformed.data()), malformed.size())))
                << "size=" << size;
    }
}

TEST(QuicTls13Test, TruncatedClientHelloDoesNotReadOutOfBounds) {
    for (size_t size = 0; size <= 40; ++size) {
        byte_vector malformed(size, 0);
        if (size >= 4) {
            malformed[0] = 1;
            malformed[3] = static_cast<byte_t>(size - 4);
        }
        quic_tls13_server server({});
        byte_vector server_hello;
        byte_vector server_flight;
        EXPECT_FALSE(server.accept_client_hello(
                string_view(reinterpret_cast<const char*>(malformed.data()), malformed.size()), server_hello,
                server_flight))
                << "size=" << size;
    }
}
