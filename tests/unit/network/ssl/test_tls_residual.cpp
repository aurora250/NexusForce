#include "../../../../src/network/ssl/tls_crypto.hpp"
#include <NeForce/network/ssl/ssl_acceptor.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_session_cache.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/ssl/sni_manager.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
#include <NeForce/network/tcp/tcp_server.hpp>
#include <NeForce/core/time/duration.hpp>
#include <helper/bytes.hpp>
#include <helper/http_helpers.hpp>
#include <helper/tls_vectors.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::append_extension;
using neforce::test::text_bytes;
using namespace neforce::inner;

namespace {
    optional<tls_session> make_session(const tls_version version = tls_version::tls_1_3,
                                       const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       const uint32_t age_add = 0, const bool with_fingerprint = false) {
        const byte_vector id = text_bytes("session-id");
        const byte_vector secret = byte_vector(32, 0x5a);
        const byte_vector ticket = text_bytes("ticket");
        const byte_vector fingerprint = with_fingerprint ? byte_vector(32, 0x7c) : byte_vector();
        return tls_session::create(version, suite, const_byte_view(id.data(), id.size()),
                                   const_byte_view(secret.data(), secret.size()),
                                   const_byte_view(ticket.data(), ticket.size()), system_clock::now(), seconds(3600),
                                   false, age_add, const_byte_view(fingerprint.data(), fingerprint.size()));
    }

    bool receive_exact(tcp_socket& socket, const size_t size, byte_vector& buffer) {
        buffer.resize(size);
        size_t received = 0;
        while (received < size) {
            const ssize_t count = socket.receive({reinterpret_cast<char*>(buffer.data()) + received, size - received});
            if (count <= 0) {
                return false;
            }
            received += static_cast<size_t>(count);
        }
        return true;
    }

    bool receive_record(tcp_socket& socket, byte_vector& record) {
        byte_vector header;
        if (!receive_exact(socket, 5, header)) {
            return false;
        }
        const size_t length = (static_cast<size_t>(header[3]) << 8) | header[4];
        byte_vector payload;
        if (length > 0 && !receive_exact(socket, length, payload)) {
            return false;
        }
        record = header;
        record.insert(record.end(), payload.begin(), payload.end());
        return true;
    }

    byte_vector make_client_hello_without_key_share() {
        byte_vector extensions;
        {
            const byte_t data[3] = {0x02, 0x03, 0x04};
            append_extension(extensions, 0x002b, data, sizeof(data));
        }
        {
            const byte_t data[4] = {0x00, 0x02, 0x00, 0x1d};
            append_extension(extensions, 0x000a, data, sizeof(data));
        }
        {
            const byte_t data[4] = {0x00, 0x02, 0x04, 0x03};
            append_extension(extensions, 0x000d, data, sizeof(data));
        }

        byte_vector body;
        const byte_t version[2] = {0x03, 0x03};
        body.insert(body.end(), version, version + 2);
        const byte_vector random = byte_vector(32, 0x42);
        body.insert(body.end(), random.begin(), random.end());
        body.push_back(0);
        body.push_back(0x00);
        body.push_back(0x02);
        body.push_back(0x13);
        body.push_back(0x01);
        body.push_back(0x01);
        body.push_back(0x00);
        body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
        body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
        body.insert(body.end(), extensions.begin(), extensions.end());

        byte_vector handshake;
        handshake.push_back(1);
        handshake.push_back(0);
        handshake.push_back(static_cast<byte_t>((body.size() >> 8) & 0xFF));
        handshake.push_back(static_cast<byte_t>(body.size() & 0xFF));
        handshake.insert(handshake.end(), body.begin(), body.end());

        byte_vector record;
        record.push_back(22);
        record.push_back(0x03);
        record.push_back(0x01);
        record.push_back(static_cast<byte_t>((handshake.size() >> 8) & 0xFF));
        record.push_back(static_cast<byte_t>(handshake.size() & 0xFF));
        record.insert(record.end(), handshake.begin(), handshake.end());
        return record;
    }

    bool find_extension_value(const_byte_view extensions, const uint16_t wanted, const_byte_view& value) {
        const optional<vector<tls_extension>> parsed = tls_parse_extensions(extensions);
        return parsed.has_value() && tls_find_extension(*parsed, wanted, value);
    }

    struct client_hello_info {
        byte_vector random;
        byte_vector session_id;
        byte_vector suites;
        byte_vector extensions;
    };

    bool parse_client_hello_info(const_byte_view body, client_hello_info& info) {
        if (body.size() < 2 + 32 + 1) {
            return false;
        }
        info.random.assign(body.data() + 2, body.data() + 2 + 32);
        size_t offset = 2 + 32;
        const uint8_t session_length = body[offset++];
        if (offset + session_length > body.size()) {
            return false;
        }
        info.session_id.assign(body.data() + offset, body.data() + offset + session_length);
        offset += session_length;
        if (offset + 2 > body.size()) {
            return false;
        }
        const uint16_t suites_length = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
        offset += 2;
        if (offset + suites_length > body.size()) {
            return false;
        }
        info.suites.assign(body.data() + offset, body.data() + offset + suites_length);
        offset += suites_length;
        if (offset + 1 > body.size()) {
            return false;
        }
        const uint8_t compression_length = body[offset++];
        if (offset + compression_length > body.size()) {
            return false;
        }
        offset += compression_length;
        if (offset + 2 > body.size()) {
            return false;
        }
        const uint16_t extensions_length = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
        offset += 2;
        if (offset + extensions_length != body.size()) {
            return false;
        }
        info.extensions.assign(body.data() + offset, body.data() + offset + extensions_length);
        return true;
    }

    bool parse_server_hello_body(const_byte_view body, const_byte_view& random, const_byte_view& extensions,
                                 uint16_t& cipher, uint8_t& compression) {
        if (body.size() < 2 + 32 + 1) {
            return false;
        }
        random = const_byte_view(body.data() + 2, 32);
        size_t offset = 2 + 32;
        const uint8_t session_length = body[offset++];
        if (offset + session_length > body.size()) {
            return false;
        }
        offset += session_length;
        if (offset + 3 > body.size()) {
            return false;
        }
        cipher = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
        offset += 2;
        compression = body[offset++];
        if (offset + 2 > body.size()) {
            return false;
        }
        const uint16_t extensions_length = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
        offset += 2;
        if (offset + extensions_length != body.size()) {
            return false;
        }
        extensions = const_byte_view(body.data() + offset, extensions_length);
        return true;
    }

    byte_t hello_retry_random_bytes[32] = {0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C,
                                           0x02, 0x1E, 0x65, 0xB8, 0x91, 0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB,
                                           0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C};
} // namespace


TEST(TlsResidualTest, ExtensionParserRejectsDuplicatesAndTruncation) {
    const byte_t valid[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x2b, 0x00, 0x00};
    const optional<vector<tls_extension>> parsed = tls_parse_extensions(const_byte_view(valid, sizeof(valid)));
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->size(), 2u);

    const byte_t duplicate[8] = {0x00, 0x2b, 0x00, 0x00, 0x00, 0x2b, 0x00, 0x00};
    EXPECT_FALSE(tls_parse_extensions(const_byte_view(duplicate, sizeof(duplicate))).has_value());

    const byte_t truncated[6] = {0x00, 0x2b, 0x00, 0x04, 0x01, 0x02};
    EXPECT_FALSE(tls_parse_extensions(const_byte_view(truncated, sizeof(truncated))).has_value());

    const_byte_view value{};
    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(tls_find_extension(*parsed, 0x002b, value));
    EXPECT_TRUE(value.empty());
    EXPECT_FALSE(tls_find_extension(*parsed, 0x0033, value));
}

TEST(TlsResidualTest, TicketAgeRoundTripAndWindow) {
    const uint32_t age_add = 0xFFFFF000U;
    EXPECT_EQ(tls_obfuscated_ticket_age(age_add, -1), age_add);
    const uint32_t obfuscated = tls_obfuscated_ticket_age(age_add, 1500);
    EXPECT_EQ(obfuscated, static_cast<uint32_t>(age_add + 1500U));
    EXPECT_TRUE(tls_ticket_age_valid(obfuscated, age_add, 1500, 60000));
    EXPECT_FALSE(tls_ticket_age_valid(obfuscated, age_add, 1500 + 120000, 60000));
    EXPECT_FALSE(tls_ticket_age_valid(obfuscated, age_add, -5, 60000));
    const uint32_t wrapped = tls_obfuscated_ticket_age(0xFFFFFF00U, 512);
    EXPECT_TRUE(tls_ticket_age_valid(wrapped, 0xFFFFFF00U, 512, 1000));
}

TEST(TlsResidualTest, SessionCarriesAgeAddAndClientCertificateFingerprint) {
    const optional<tls_session> session =
            make_session(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, 0x12345678U, true);
    ASSERT_TRUE(session.has_value());
    EXPECT_EQ(session->age_add(), 0x12345678U);
    ASSERT_EQ(session->client_certificate_fingerprint().size(), 32u);
    EXPECT_EQ(session->client_certificate_fingerprint()[0], 0x7c);

    const byte_vector serialized = session->serialize();
    const optional<tls_session> restored =
            tls_session::deserialize(const_byte_view(serialized.data(), serialized.size()));
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(restored->age_add(), 0x12345678U);
    ASSERT_EQ(restored->client_certificate_fingerprint().size(), 32u);
    EXPECT_EQ(restored->client_certificate_fingerprint()[0], 0x7c);

    const byte_vector secret = byte_vector(32, 0x33);
    const byte_vector invalid_fingerprint = byte_vector(17, 0x44);
    EXPECT_FALSE(tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                     const_byte_view(secret.data(), secret.size()), const_byte_view(),
                                     system_clock::now(), seconds(60), false, 0,
                                     const_byte_view(invalid_fingerprint.data(), invalid_fingerprint.size()))
                         .has_value());
}

TEST(TlsResidualTest, SessionCacheHandleOwnsAndReleasesSessions) {
    ssl_session_cache cache;
    for (int index = 0; index < 40; ++index) {
        cache.store("example.com", ports(443), new shared_ptr<tls_session>(new tls_session(*make_session())));
    }
    const auto stats = cache.get_stats();
    EXPECT_EQ(stats.stored, 40u);
    EXPECT_EQ(stats.evicted, 8u);
    {
        const auto handle = cache.acquire_handle("example.com", ports(443));
        EXPECT_TRUE(static_cast<bool>(handle));
        EXPECT_NE(handle.get(), nullptr);
    }
    cache.clear();
    EXPECT_EQ(cache.acquire("example.com", ports(443)), nullptr);
}

TEST(TlsResidualTest, SessionCachePurgesExpiredEntries) {
    ssl_session_cache cache;
    const byte_vector secret = byte_vector(32, 0x11);
    const optional<tls_session> expired =
            tls_session::create(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
                                const_byte_view(), const_byte_view(secret.data(), secret.size()), const_byte_view(),
                                system_clock::now() - time_cast<system_clock::duration>(seconds(120)), seconds(60));
    ASSERT_TRUE(expired.has_value());
    cache.store("example.com", ports(443), new shared_ptr<tls_session>(new tls_session(*expired)));
    EXPECT_EQ(cache.get_stats().expired, 0u);

    cache.store("example.com", ports(443), new shared_ptr<tls_session>(new tls_session(*make_session())));
    EXPECT_EQ(cache.get_stats().expired, 1u);
    auto* acquired = cache.acquire("example.com", ports(443));
    ASSERT_NE(acquired, nullptr);
    ssl_stream::free_session(acquired);
    EXPECT_EQ(cache.acquire("example.com", ports(443)), nullptr);
}

TEST(TlsResidualTest, AcceptorUsesSniManagerToSelectContext) {
    ssl_context default_context(ssl_method::tls_server);
    ASSERT_TRUE(default_context.load_certificate(server_cert, server_key));
    default_context.set_alpn_protos({"http/1.1"});

    ssl_context special_context(ssl_method::tls_server);
    ASSERT_TRUE(special_context.load_certificate(server_cert, server_key));
    special_context.set_alpn_protos({"h3"});

    auto sni = make_shared<sni_manager>();
    sni->add_host("special.example", move(special_context));
    sni->set_default_context(default_context.share());

    ssl_acceptor acceptor;
    acceptor.set_ssl_context(move(default_context));
    acceptor.set_sni_manager(sni);
    EXPECT_TRUE(acceptor.has_sni_manager());
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());

    atomic<bool> stop{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            try {
                auto completed = acceptor.accept_ssl_nonblock();
                if (!completed) {
                    this_thread::sleep_for(milliseconds(5));
                    continue;
                }
                char buffer[8];
                (void) completed->receive({buffer, sizeof(buffer)});
                completed->close();
            } catch (...) {
            }
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_alpn_protos({"http/1.1", "h3"});
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "special.example");
        EXPECT_EQ(client.get_alpn_negotiated(), "h3");
        client.close();
    }
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "unknown.example");
        EXPECT_EQ(client.get_alpn_negotiated(), "http/1.1");
        client.close();
    }
    stop.store(true);
    server_thread.join();
    acceptor.clear_sni_manager();
    EXPECT_FALSE(acceptor.has_sni_manager());
}

TEST(TlsResidualTest, ClientSocketVerifiesReferenceIdentitySeparatelyFromSni) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(certificate, key));
    reactor io;
    ssl_server server(ports(0u), io, 2);
    server.set_ssl_context(move(context));
    server.set_client_handler([](unique_ptr<tcp_socket>) {});
    ASSERT_TRUE(server.start());
    const auto endpoint = ip_address::loopback(server.port());
    ssl_context trust(ssl_method::tls_client);
    ASSERT_TRUE(trust.load_verify_locations(certificate, path{}));
    ssl_socket wrong;
    wrong.open();
    ASSERT_TRUE(wrong.connect(endpoint, milliseconds(1000)));
    EXPECT_THROW(wrong.init_client_ssl(trust, "wrong.example", nullptr, milliseconds(1500), "localhost"),
                 ssl_exception);
    EXPECT_FALSE(wrong.is_open());
    ssl_socket correct;
    correct.open();
    ASSERT_TRUE(correct.connect(endpoint, milliseconds(1000)));
    EXPECT_NO_THROW(correct.init_client_ssl(trust, "127.0.0.1", nullptr, milliseconds(1500)));
    server.stop();
}

TEST(TlsResidualTest, PlainTunnelUsesOriginContextWithoutOverridingPolicy) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(certificate, key));
    reactor server_io;
    ssl_server server(ports(0u), server_io, 2);
    server.set_ssl_context(move(context));
    server.set_client_handler([](unique_ptr<tcp_socket>) {});
    ASSERT_TRUE(server.start());
    reactor client_io;
    tcp_client client(client_io);
    ssl_context origin(ssl_method::tls_client);
    ASSERT_TRUE(origin.load_verify_locations(certificate, path{}));
    origin.set_max_version(tls_version::tls_1_2);
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    ASSERT_TRUE(client.upgrade_to_ssl_for_origin(origin.clone(), "localhost"));
    EXPECT_EQ(static_cast<ssl_socket&>(client.socket()).get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    client.disconnect();
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    EXPECT_FALSE(client.upgrade_to_ssl_for_origin(origin.clone(), "unrelated.example"));
    EXPECT_FALSE(client.is_connected());
    server.stop();
}

TEST(TlsResidualTest, Tls13OnlyListenerRejectsTls12AndAcceptsTls13) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(certificate, key));
    server_context.set_min_version(tls_version::tls_1_3);
    reactor io;
    ssl_server server(ports(0u), io, 2);
    server.set_ssl_context(move(server_context));
    server.set_client_handler([](unique_ptr<tcp_socket>) {});
    ASSERT_TRUE(server.start());
    const auto endpoint = ip_address::loopback(server.port());
    ssl_context tls12(ssl_method::tls_client);
    tls12.set_verify_mode(ssl_verify::none);
    tls12.set_max_version(tls_version::tls_1_2);
    ssl_socket legacy;
    legacy.open();
    ASSERT_TRUE(legacy.connect(endpoint, milliseconds(1000)));
    EXPECT_THROW(legacy.init_client_ssl(tls12, "localhost", nullptr, milliseconds(1500)), ssl_exception);
    ssl_context tls13(ssl_method::tls_client);
    tls13.set_verify_mode(ssl_verify::none);
    tls13.set_min_version(tls_version::tls_1_3);
    ssl_socket current;
    current.open();
    ASSERT_TRUE(current.connect(endpoint, milliseconds(1000)));
    ASSERT_NO_THROW(current.init_client_ssl(tls13, "localhost", nullptr, milliseconds(1500)));
    EXPECT_EQ(current.get_ssl_stream().protocol_version(), tls_version::tls_1_3);
    server.stop();
}

TEST(TlsResidualTest, AuthenticatedTls13CloseIsReportedAsEof) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(certificate, key));
    reactor io;
    ssl_server server(ports(0u), io, 2);
    server.set_ssl_context(move(server_context));
    server.set_client_handler([](unique_ptr<tcp_socket> socket) {
        socket->send_all(memory_view<const char>("ok", 2));
        static_cast<ssl_socket&>(*socket).get_ssl_stream().shutdown();
        socket->close();
    });
    ASSERT_TRUE(server.start());
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_min_version(tls_version::tls_1_3);
    ssl_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(ip_address::loopback(server.port()), milliseconds(1000)));
    ASSERT_NO_THROW(socket.init_client_ssl(client_context, "localhost", nullptr, milliseconds(1500)));
    char data[16];
    EXPECT_EQ(socket.receive(memory_view<char>(data, sizeof(data))), 2);
    EXPECT_EQ(socket.receive(memory_view<char>(data, sizeof(data))), 0);
    EXPECT_EQ(socket.receive(memory_view<char>(data, sizeof(data))), 0);
    server.stop();
}

TEST(TlsResidualTest, TlsClientDeadlineClosesAnUnresponsivePeer) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(1000)));
    auto peer = acceptor.accept();
    ASSERT_TRUE(peer.is_open());
    ssl_context context(ssl_method::tls_client);
    const auto start = steady_clock::now();
    EXPECT_THROW(client.init_client_ssl(context, "localhost", nullptr, milliseconds(100)), ssl_exception);
    EXPECT_FALSE(client.is_open());
    EXPECT_LT(time_cast<milliseconds>(steady_clock::now() - start).count(), 1000);
}

TEST(TlsResidualTest, Tls13MutualAuthTicketBindsClientCertificate) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.load_verify_locations(server_cert, path()));
    server_context.require_client_certificate();
    server_context.enable_session_reuse(true);

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            try {
                ssl_socket socket(move(*client));
                socket.init_server_ssl(server_context);
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                socket.close();
            } catch (...) {
            }
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(client_context.load_certificate(server_cert, server_key));
    client_context.enable_session_reuse(true);

    void* exported = nullptr;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "localhost");
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        EXPECT_NE(session, nullptr);
        if (session != nullptr) {
            EXPECT_TRUE(session->resumable());
            exported = client.get_ssl_stream().export_session();
        }
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    client.init_client_ssl(client_context, "localhost", exported);
    EXPECT_TRUE(client.get_ssl_stream().session_reused());
    client.close();
    ssl_stream::free_session(exported);
    stop.store(true);
    server_thread.join();
}

TEST(TlsResidualTest, Tls12MutualAuthSessionIsNotResumed) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.load_verify_locations(server_cert, path()));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.require_client_certificate();

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            try {
                ssl_socket socket(move(*client));
                socket.init_server_ssl(server_context);
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                socket.close();
            } catch (...) {
            }
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    ASSERT_TRUE(client_context.load_certificate(server_cert, server_key));

    void* exported = nullptr;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "localhost");
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        EXPECT_NE(session, nullptr);
        if (session != nullptr) {
            exported = client.get_ssl_stream().export_session();
        }
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    client.init_client_ssl(client_context, "localhost", exported);
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    ssl_stream::free_session(exported);
    stop.store(true);
    server_thread.join();
}


TEST(TlsResidualTest, Tls13TicketIssuedWithoutClientCertificateFallsBackToFullHandshake) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.load_verify_locations(server_cert, path()));
    server_context.enable_session_reuse(true);

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    atomic<int> served{0};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            try {
                ssl_socket socket(move(*client));
                socket.init_server_ssl(server_context);
                served.fetch_add(1);
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                socket.close();
            } catch (...) {
            }
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(client_context.load_certificate(server_cert, server_key));
    client_context.enable_session_reuse(true);

    void* exported = nullptr;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "localhost");
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        EXPECT_NE(session, nullptr);
        if (session != nullptr) {
            exported = client.get_ssl_stream().export_session();
        }
        client.close();
    }

    server_context.require_client_certificate();

    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "localhost", exported);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.close();
    }
    if (exported != nullptr) {
        ssl_stream::free_session(exported);
    }
    stop.store(true);
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}


TEST(TlsResidualTest, Tls13ServerRejectsEarlyDataExtension) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    atomic<bool> failed{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            try {
                ssl_socket socket(move(*client));
                socket.init_server_ssl(server_context);
            } catch (...) {
                failed.store(true);
            }
        }
    });

    byte_vector extensions;
    {
        const byte_t data[3] = {0x02, 0x03, 0x04};
        append_extension(extensions, 0x002b, data, sizeof(data));
    }
    {
        const byte_t data[2] = {0x00, 0x1d};
        append_extension(extensions, 0x001d, data, sizeof(data));
    }
    {
        const byte_vector key_share = byte_vector(32, 0x55);
        append_extension(extensions, 0x0033, key_share.data(), key_share.size());
    }
    {
        const byte_t data[4] = {0x00, 0x00, 0x00, 0x00};
        append_extension(extensions, 0x002a, data, sizeof(data));
    }

    byte_vector body;
    const byte_t version[2] = {0x03, 0x03};
    body.insert(body.end(), version, version + 2);
    const byte_vector random = byte_vector(32, 0x42);
    body.insert(body.end(), random.begin(), random.end());
    body.push_back(0);
    body.push_back(0x00);
    body.push_back(0x02);
    body.push_back(0x13);
    body.push_back(0x01);
    body.push_back(0x01);
    body.push_back(0x00);
    body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
    body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
    body.insert(body.end(), extensions.begin(), extensions.end());
    byte_vector handshake;
    handshake.push_back(1);
    handshake.push_back(0);
    handshake.push_back(static_cast<byte_t>((body.size() >> 8) & 0xFF));
    handshake.push_back(static_cast<byte_t>(body.size() & 0xFF));
    handshake.insert(handshake.end(), body.begin(), body.end());
    byte_vector record;
    record.push_back(22);
    record.push_back(0x03);
    record.push_back(0x01);
    record.push_back(static_cast<byte_t>((handshake.size() >> 8) & 0xFF));
    record.push_back(static_cast<byte_t>(handshake.size() & 0xFF));
    record.insert(record.end(), handshake.begin(), handshake.end());

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
    for (int attempt = 0; attempt < 200 && !failed.load(); ++attempt) {
        this_thread::sleep_for(milliseconds(10));
    }
    client.close();
    stop.store(true);
    server_thread.join();
    EXPECT_TRUE(failed.load());
}

TEST(TlsResidualTest, Tls13ServerEmitsHelloRetryRequestWithoutKeyShare) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto pending = acceptor.accept_nonblock();
            if (!pending) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            try {
                ssl_socket socket(move(*pending));
                socket.set_nonblocking(false);
                socket.init_server_ssl(server_context);
            } catch (...) {
            }
        }
    });

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    const byte_vector hello = make_client_hello_without_key_share();
    client.send_all({reinterpret_cast<const char*>(hello.data()), hello.size()});

    byte_vector record;
    ASSERT_TRUE(receive_record(client, record));
    ASSERT_GE(record.size(), 9u);
    EXPECT_EQ(record[0], 22);
    EXPECT_EQ(record[5], 2);
    const_byte_view body(record.data() + 9, record.size() - 9);
    const_byte_view random{};
    const_byte_view extensions{};
    uint16_t cipher = 0;
    uint8_t compression = 0;
    ASSERT_TRUE(parse_server_hello_body(body, random, extensions, cipher, compression));
    ASSERT_EQ(random.size(), 32u);
    EXPECT_EQ(memcmp(random.data(), hello_retry_random_bytes, 32), 0);
    EXPECT_EQ(cipher, 0x1301);
    EXPECT_EQ(compression, 0);
    const_byte_view key_share{};
    ASSERT_TRUE(find_extension_value(extensions, 0x0033, key_share));
    ASSERT_EQ(key_share.size(), 2u);
    EXPECT_EQ(key_share[0], 0x00);
    EXPECT_EQ(key_share[1], 0x1d);
    const_byte_view cookie{};
    ASSERT_TRUE(find_extension_value(extensions, 0x002c, cookie));
    EXPECT_FALSE(cookie.empty());
    client.close();
    stop.store(true);
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ClientAnswersHelloRetryRequest) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    const byte_vector cookie = text_bytes("hrr-cookie-value");
    bool cookie_echoed = false;
    bool key_share_resent = false;
    bool fields_preserved = false;

    atomic<bool> stop{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto pending = acceptor.accept_nonblock();
            if (!pending) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            tcp_socket client = move(*pending);
            client.set_nonblocking(false);
            try {
                byte_vector first_record;
                if (!receive_record(client, first_record) || first_record.size() < 9) {
                    return;
                }
                const_byte_view first_body(first_record.data() + 9, first_record.size() - 9);
                client_hello_info first;
                if (!parse_client_hello_info(first_body, first)) {
                    return;
                }
                byte_vector hrr_body;
                hrr_body.push_back(0x03);
                hrr_body.push_back(0x03);
                hrr_body.insert(hrr_body.end(), hello_retry_random_bytes,
                                hello_retry_random_bytes + sizeof(hello_retry_random_bytes));
                hrr_body.push_back(static_cast<byte_t>(first.session_id.size()));
                hrr_body.insert(hrr_body.end(), first.session_id.begin(), first.session_id.end());
                hrr_body.push_back(first.suites.empty() ? 0x13 : first.suites[0]);
                hrr_body.push_back(first.suites.size() < 2 ? 0x01 : first.suites[1]);
                hrr_body.push_back(0);
                byte_vector extensions;
                const byte_t versions[2] = {0x03, 0x04};
                append_extension(extensions, 0x002b, versions, sizeof(versions));
                const byte_t group[2] = {0x00, 0x1d};
                append_extension(extensions, 0x0033, group, sizeof(group));
                append_extension(extensions, 0x002c, cookie.data(), cookie.size());
                hrr_body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
                hrr_body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
                hrr_body.insert(hrr_body.end(), extensions.begin(), extensions.end());

                byte_vector hrr_message;
                hrr_message.push_back(2);
                hrr_message.push_back(static_cast<byte_t>((hrr_body.size() >> 16) & 0xFF));
                hrr_message.push_back(static_cast<byte_t>((hrr_body.size() >> 8) & 0xFF));
                hrr_message.push_back(static_cast<byte_t>(hrr_body.size() & 0xFF));
                hrr_message.insert(hrr_message.end(), hrr_body.begin(), hrr_body.end());
                byte_vector hrr_record;
                hrr_record.push_back(22);
                hrr_record.push_back(0x03);
                hrr_record.push_back(0x03);
                hrr_record.push_back(static_cast<byte_t>((hrr_message.size() >> 8) & 0xFF));
                hrr_record.push_back(static_cast<byte_t>(hrr_message.size() & 0xFF));
                hrr_record.insert(hrr_record.end(), hrr_message.begin(), hrr_message.end());
                client.send_all({reinterpret_cast<const char*>(hrr_record.data()), hrr_record.size()});

                byte_vector second_record;
                if (!receive_record(client, second_record) || second_record.size() < 9) {
                    return;
                }
                const_byte_view second_body(second_record.data() + 9, second_record.size() - 9);
                client_hello_info second;
                if (!parse_client_hello_info(second_body, second)) {
                    return;
                }
                fields_preserved =
                        first.random.size() == second.random.size() &&
                        memcmp(first.random.data(), second.random.data(), first.random.size()) == 0 &&
                        first.session_id.size() == second.session_id.size() &&
                        memcmp(first.session_id.data(), second.session_id.data(), first.session_id.size()) == 0 &&
                        first.suites.size() == second.suites.size() &&
                        memcmp(first.suites.data(), second.suites.data(), first.suites.size()) == 0;
                const_byte_view extensions_view(second.extensions.data(), second.extensions.size());
                const_byte_view echoed{};
                cookie_echoed = find_extension_value(extensions_view, 0x002c, echoed) &&
                                echoed.size() == cookie.size() &&
                                memcmp(echoed.data(), cookie.data(), cookie.size()) == 0;
                const_byte_view share{};
                key_share_resent = find_extension_value(extensions_view, 0x0033, share) && share.size() >= 6 &&
                                   share[2] == 0x00 && share[3] == 0x1d;
                client.close();
            } catch (...) {
            }
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    EXPECT_THROW(client.init_client_ssl(client_context, "localhost"), ssl_exception);
    client.close();
    stop.store(true);
    server_thread.join();
    EXPECT_TRUE(cookie_echoed);
    EXPECT_TRUE(key_share_resent);
    EXPECT_TRUE(fields_preserved);
}

TEST(TlsResidualTest, Tls12ClientRejectsServerHelloWithoutUncompressedPointFormats) {
    struct point_format_case {
        const char* name;
        byte_t formats[2];
        bool rejected;
    };
    const point_format_case cases[] = {{"compressed_only", {1, 1}, true}, {"uncompressed", {1, 0}, false}};
    for (const point_format_case& item: cases) {
        SCOPED_TRACE(item.name);
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        atomic<bool> stop{false};
        thread server_thread([&]() {
            while (!stop.load()) {
                auto pending = acceptor.accept_nonblock();
                if (!pending) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                tcp_socket client = move(*pending);
                client.set_nonblocking(false);
                byte_vector hello;
                if (!receive_record(client, hello)) {
                    return;
                }
                byte_vector body;
                const byte_t version[2] = {0x03, 0x03};
                body.insert(body.end(), version, version + 2);
                const byte_vector random = byte_vector(32, 0x33);
                body.insert(body.end(), random.begin(), random.end());
                body.push_back(0x00);
                const byte_t cipher[2] = {0xC0, 0x2F};
                body.insert(body.end(), cipher, cipher + 2);
                body.push_back(0x00);
                byte_vector extensions;
                append_extension(extensions, 0x000B, item.formats, sizeof(item.formats));
                body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
                body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
                body.insert(body.end(), extensions.begin(), extensions.end());

                byte_vector handshake;
                handshake.push_back(2);
                handshake.push_back(static_cast<byte_t>((body.size() >> 16) & 0xFF));
                handshake.push_back(static_cast<byte_t>((body.size() >> 8) & 0xFF));
                handshake.push_back(static_cast<byte_t>(body.size() & 0xFF));
                handshake.insert(handshake.end(), body.begin(), body.end());

                byte_vector record;
                record.push_back(static_cast<byte_t>(tls_content_type::handshake));
                record.push_back(0x03);
                record.push_back(0x03);
                record.push_back(static_cast<byte_t>((handshake.size() >> 8) & 0xFF));
                record.push_back(static_cast<byte_t>(handshake.size() & 0xFF));
                record.insert(record.end(), handshake.begin(), handshake.end());
                client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
                this_thread::sleep_for(milliseconds(100));
                client.close();
                return;
            }
        });

        ssl_context context(ssl_method::tls_client);
        context.set_max_version(tls_version::tls_1_2);
        tcp_socket socket;
        socket.open();
        ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
        ssl_stream stream(context);
        stream.set_fd(socket.native_handle());
        stream.set_peer_identity("localhost");
        const bool established = stream.connect();
        const string error = stream.last_error();
        stop.store(true);
        server_thread.join();
        EXPECT_FALSE(established);
        if (item.rejected) {
            EXPECT_NE(error.find("ec_point_formats"), string::npos) << error.data();
        } else {
            EXPECT_EQ(error.find("ec_point_formats"), string::npos) << error.data();
        }
    }
}
