#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include "../../../../helper/http_helpers.hpp"
#include "../../../../../src/network/http/http3/quic_tls13.hpp"
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::read_text_file;
using neforce::test::resolve_test_certificate;

namespace {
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

    uint16_t read_be16(const byte_vector& message, const size_t offset) {
        return static_cast<uint16_t>((message[offset] << 8) | message[offset + 1]);
    }

    void write_be16(byte_vector& message, const size_t offset, const uint16_t value) {
        message[offset] = static_cast<byte_t>(value >> 8);
        message[offset + 1] = static_cast<byte_t>(value & 0xFFU);
    }

    void update_handshake_length(byte_vector& message) {
        const uint32_t length = static_cast<uint32_t>(message.size() - 4);
        message[1] = static_cast<byte_t>((length >> 16) & 0xFFU);
        message[2] = static_cast<byte_t>((length >> 8) & 0xFFU);
        message[3] = static_cast<byte_t>(length & 0xFFU);
    }

    byte_vector make_handshake_message(const byte_t type, const byte_vector& body) {
        byte_vector message;
        byte_writer writer(message);
        writer.write_u8(type);
        writer.write_be24(static_cast<uint32_t>(body.size()));
        writer.write_bytes(body);
        return message;
    }

    void resize_handshake_message(byte_vector& message, const size_t size) {
        message.resize(size);
        update_handshake_length(message);
    }

    bool find_extension_in(const byte_vector& message, const size_t extensions_offset, const uint16_t wanted,
                           size_t& type_offset, size_t& data_offset, uint16_t& length) {
        size_t offset = extensions_offset;
        while (offset + 4 <= message.size()) {
            const uint16_t type = read_be16(message, offset);
            const uint16_t size = read_be16(message, offset + 2);
            offset += 4;
            if (offset + size > message.size()) {
                return false;
            }
            if (type == wanted) {
                type_offset = offset - 4;
                data_offset = offset;
                length = size;
                return true;
            }
            offset += size;
        }
        return false;
    }

    void rewrite_extension(byte_vector& message, const size_t extensions_offset, const uint16_t wanted,
                           const byte_vector* replacement) {
        byte_vector rebuilt(message.begin(), message.begin() + static_cast<ptrdiff_t>(extensions_offset - 2));
        byte_vector list;
        bool found = false;
        size_t offset = extensions_offset;
        while (offset + 4 <= message.size()) {
            const size_t entry_start = offset;
            const uint16_t type = read_be16(message, offset);
            const uint16_t length = read_be16(message, offset + 2);
            offset += 4;
            if (offset + length > message.size()) {
                break;
            }
            const size_t entry_end = offset + length;
            if (!found && type == wanted) {
                found = true;
                if (replacement != nullptr) {
                    const uint16_t new_length = static_cast<uint16_t>(replacement->size());
                    list.push_back(static_cast<byte_t>(type >> 8));
                    list.push_back(static_cast<byte_t>(type & 0xFFU));
                    list.push_back(static_cast<byte_t>(new_length >> 8));
                    list.push_back(static_cast<byte_t>(new_length & 0xFFU));
                    list.insert(list.end(), replacement->begin(), replacement->end());
                }
            } else {
                list.insert(list.end(), message.begin() + static_cast<ptrdiff_t>(entry_start),
                            message.begin() + static_cast<ptrdiff_t>(entry_end));
            }
            offset = entry_end;
        }
        const uint16_t list_length = static_cast<uint16_t>(list.size());
        rebuilt.push_back(static_cast<byte_t>(list_length >> 8));
        rebuilt.push_back(static_cast<byte_t>(list_length & 0xFFU));
        rebuilt.insert(rebuilt.end(), list.begin(), list.end());
        message = move(rebuilt);
        update_handshake_length(message);
    }

    struct der_slice {
        byte_t tag{0};
        size_t start{0};
        size_t content{0};
        size_t end{0};
    };

    bool read_der_slice(const byte_t* data, const size_t size, const size_t offset, der_slice& out) {
        if (offset + 2 > size) {
            return false;
        }
        out.tag = data[offset];
        size_t position = offset + 1;
        const byte_t first = data[position++];
        size_t length = 0;
        if ((first & 0x80U) == 0U) {
            length = first;
        } else {
            const size_t octets = first & 0x7FU;
            if (octets == 0 || octets > 4 || position + octets > size) {
                return false;
            }
            for (size_t i = 0; i < octets; ++i) {
                length = (length << 8) | data[position++];
            }
        }
        if (length > size - position) {
            return false;
        }
        out.start = offset;
        out.content = position;
        out.end = position + length;
        return true;
    }

    void append_der_length(byte_vector& output, size_t length) {
        if (length < 0x80U) {
            output.push_back(static_cast<byte_t>(length));
            return;
        }
        byte_t bytes[4]{};
        size_t count = 0;
        while (length != 0 && count < sizeof(bytes)) {
            bytes[count++] = static_cast<byte_t>(length & 0xFFU);
            length >>= 8;
        }
        output.push_back(static_cast<byte_t>(0x80U | count));
        for (size_t i = count; i > 0; --i) {
            output.push_back(bytes[i - 1]);
        }
    }

    byte_vector der_tlv(const byte_t tag, const byte_t* content, const size_t length) {
        byte_vector output;
        output.push_back(tag);
        append_der_length(output, length);
        if (length != 0) {
            output.insert(output.end(), content, content + length);
        }
        return output;
    }

    bool append_huge_unknown_extension(const byte_vector& base, const size_t payload_size, byte_vector& output) {
        der_slice top;
        der_slice tbs;
        der_slice algorithm;
        der_slice signature;
        if (!read_der_slice(base.data(), base.size(), 0, top) || top.tag != 0x30 || top.end != base.size() ||
            !read_der_slice(base.data(), base.size(), top.content, tbs) || tbs.tag != 0x30 ||
            !read_der_slice(base.data(), base.size(), tbs.end, algorithm) || algorithm.tag != 0x30 ||
            !read_der_slice(base.data(), base.size(), algorithm.end, signature) || signature.tag != 0x03 ||
            signature.end != top.end) {
            return false;
        }
        byte_vector oid{0x06, 0x01, 0x2A};
        const byte_vector payload(payload_size, 0);
        const byte_vector octet = der_tlv(0x04, payload.data(), payload.size());
        byte_vector extension_content = oid;
        extension_content.insert(extension_content.end(), octet.begin(), octet.end());
        const byte_vector extension = der_tlv(0x30, extension_content.data(), extension_content.size());

        der_slice wrapper;
        bool has_wrapper = false;
        size_t cursor = tbs.content;
        while (cursor < tbs.end) {
            der_slice child;
            if (!read_der_slice(base.data(), base.size(), cursor, child)) {
                return false;
            }
            if (child.tag == 0xA3) {
                if (has_wrapper) {
                    return false;
                }
                wrapper = child;
                has_wrapper = true;
            }
            cursor = child.end;
        }
        if (cursor != tbs.end) {
            return false;
        }

        byte_vector wrapper_bytes;
        if (has_wrapper) {
            der_slice sequence;
            if (!read_der_slice(base.data(), base.size(), wrapper.content, sequence) || sequence.tag != 0x30 ||
                sequence.end != wrapper.end) {
                return false;
            }
            byte_vector sequence_content(base.begin() + static_cast<ptrdiff_t>(sequence.content),
                                         base.begin() + static_cast<ptrdiff_t>(sequence.end));
            sequence_content.insert(sequence_content.end(), extension.begin(), extension.end());
            const byte_vector sequence_bytes = der_tlv(0x30, sequence_content.data(), sequence_content.size());
            wrapper_bytes = der_tlv(0xA3, sequence_bytes.data(), sequence_bytes.size());
        } else {
            const byte_vector sequence_bytes = der_tlv(0x30, extension.data(), extension.size());
            wrapper_bytes = der_tlv(0xA3, sequence_bytes.data(), sequence_bytes.size());
        }

        byte_vector tbs_content;
        cursor = tbs.content;
        while (cursor < tbs.end) {
            der_slice child;
            if (!read_der_slice(base.data(), base.size(), cursor, child)) {
                return false;
            }
            if (child.tag == 0xA3) {
                tbs_content.insert(tbs_content.end(), wrapper_bytes.begin(), wrapper_bytes.end());
            } else {
                tbs_content.insert(tbs_content.end(), base.begin() + static_cast<ptrdiff_t>(child.start),
                                   base.begin() + static_cast<ptrdiff_t>(child.end));
            }
            cursor = child.end;
        }
        if (!has_wrapper) {
            tbs_content.insert(tbs_content.end(), wrapper_bytes.begin(), wrapper_bytes.end());
        }
        const byte_vector tbs_bytes = der_tlv(0x30, tbs_content.data(), tbs_content.size());
        byte_vector top_content = tbs_bytes;
        top_content.insert(top_content.end(), base.begin() + static_cast<ptrdiff_t>(algorithm.start),
                           base.begin() + static_cast<ptrdiff_t>(algorithm.end));
        top_content.insert(top_content.end(), base.begin() + static_cast<ptrdiff_t>(signature.start),
                           base.begin() + static_cast<ptrdiff_t>(signature.end));
        output = der_tlv(0x30, top_content.data(), top_content.size());
        return true;
    }

    byte_vector certificate_der_of_size(const byte_vector& base, const size_t target) {
        if (target <= base.size()) {
            return {};
        }
        size_t payload = target - base.size();
        for (int attempt = 0; attempt < 16; ++attempt) {
            byte_vector der;
            if (!append_huge_unknown_extension(base, payload, der)) {
                return {};
            }
            if (der.size() == target) {
                return der;
            }
            if (der.size() < target) {
                payload += target - der.size();
            } else {
                const size_t excess = der.size() - target;
                if (excess > payload) {
                    return {};
                }
                payload -= excess;
            }
        }
        return {};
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

TEST(QuicTls13Test, ClientAuthenticationRequiresTrustPurposeAndMatchingKey) {
    path cert;
    path key;
    ASSERT_TRUE(resolve_test_certificate(cert, key));
    const auto dtls = cert.parent_path() / "crypto" / "ecc-dtls";
    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert);
    server_config.private_key_pem = read_text_file(key);
    server_config.require_client_certificate = true;
    ASSERT_TRUE(server_config.trust_store.load_file(dtls / "ca.crt"));

    const auto authenticate = [&](const path& client_cert, const path& client_key) {
        quic_tls13_config client_config;
        client_config.verify_peer = false;
        client_config.certificate_pem = read_text_file(client_cert);
        client_config.private_key_pem = read_text_file(client_key);
        quic_tls13_client client(move(client_config));
        quic_tls13_server server(server_config);
        const auto hello = client.make_client_hello();
        byte_vector server_hello;
        byte_vector flight;
        byte_vector finished;
        EXPECT_TRUE(server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                               server_hello, flight));
        EXPECT_TRUE(client.accept_server_hello(
                string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size())));
        if (!client.accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                         finished)) {
            return false;
        }
        return server.accept_client_finished(
                string_view(reinterpret_cast<const char*>(finished.data()), finished.size()));
    };
    EXPECT_TRUE(authenticate(dtls / "client-ec.crt", dtls / "client-ec.key"));
    EXPECT_FALSE(authenticate(cert, key));
    EXPECT_FALSE(authenticate(dtls / "server-ec.crt", dtls / "server-ec.key"));
    EXPECT_FALSE(authenticate(dtls / "client-ec.crt", dtls / "server-ec.key"));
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

TEST(QuicTls13Test, CertificateChainSkipsMalformedPemBlocks) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    vector<byte_vector> baseline;
    ASSERT_TRUE(quic_certificate_chain_to_der(cert_pem.view(), baseline));
    ASSERT_FALSE(baseline.empty());
    const string bad_blocks[] = {
            "-----BEGIN CERTIFICATE-----\n!!!!\n-----END CERTIFICATE-----\n",
            "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n",
    };
    for (const string& bad: bad_blocks) {
        vector<byte_vector> chain;
        const string bad_first = bad + cert_pem;
        ASSERT_TRUE(quic_certificate_chain_to_der(bad_first.view(), chain));
        ASSERT_EQ(chain.size(), baseline.size());
        EXPECT_EQ(chain.front(), baseline.front());

        const string bad_middle = cert_pem + bad + cert_pem;
        ASSERT_TRUE(quic_certificate_chain_to_der(bad_middle.view(), chain));
        ASSERT_EQ(chain.size(), baseline.size() * 2);
        EXPECT_EQ(chain.front(), baseline.front());
        EXPECT_EQ(chain[baseline.size()], baseline.front());

        EXPECT_FALSE(quic_certificate_chain_to_der(bad.view(), chain));
        EXPECT_TRUE(chain.empty());
    }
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

TEST(QuicTls13Test, ClientHelloDoesNotUseCompatibilitySessionId) {
    quic_tls13_client client(quic_tls13_config{});
    const auto hello = client.make_client_hello();
    const size_t session_id_length_offset = 4 + 2 + 32;
    ASSERT_GT(hello.size(), session_id_length_offset);
    EXPECT_EQ(hello[session_id_length_offset], 0u);
}

TEST(QuicTls13Test, ClientHelloAcceptsUnusedOffersButRequiresSelectedCipher) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_tls13_config config;
    config.certificate_pem = read_text_file(cert);
    config.private_key_pem = read_text_file(key);
    const quic_tls13_config client_config;
    quic_tls13_client client(client_config);
    const auto original = client.make_client_hello();
    ASSERT_GT(original.size(), 44u);
    ASSERT_EQ(original[38], 0u);
    const size_t suites_length = (static_cast<size_t>(original[39]) << 8) | original[40];
    ASSERT_GE(suites_length, 2u);
    const size_t compression_offset = 41 + suites_length;
    ASSERT_LT(compression_offset, original.size());
    const size_t extensions_offset = compression_offset + 1 + original[compression_offset];
    ASSERT_LT(extensions_offset + 2, original.size());

    const auto add_status_request = [extensions_offset](byte_vector& hello) {
        const byte_vector status_request{0x00, 0x05, 0x00, 0x05, 0x01, 0x00, 0x00, 0x00, 0x00};
        hello.insert(hello.end(), status_request.begin(), status_request.end());
        const auto message_size = hello.size() - 4;
        hello[1] = static_cast<byte_t>(message_size >> 16);
        hello[2] = static_cast<byte_t>(message_size >> 8);
        hello[3] = static_cast<byte_t>(message_size);
        const auto extension_size = hello.size() - extensions_offset - 2;
        hello[extensions_offset] = static_cast<byte_t>(extension_size >> 8);
        hello[extensions_offset + 1] = static_cast<byte_t>(extension_size);
    };
    const auto accepts = [&](const byte_vector& hello) {
        quic_tls13_server server(config);
        byte_vector server_hello;
        byte_vector flight;
        return server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                          server_hello, flight);
    };
    auto with_extra_offer = original;
    add_status_request(with_extra_offer);
    EXPECT_TRUE(accepts(with_extra_offer));
    add_status_request(with_extra_offer);
    EXPECT_FALSE(accepts(with_extra_offer));

    auto unsupported_suite = original;
    for (size_t pos = 41; pos < compression_offset; pos += 2) {
        unsupported_suite[pos] = 0x13;
        unsupported_suite[pos + 1] = 0x02;
    }
    EXPECT_FALSE(accepts(unsupported_suite));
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

TEST(QuicTls13Test, RejectsHandshakeStepsBeforeRequiredState) {
    quic_tls13_config config;
    config.verify_peer = false;
    quic_tls13_client client(config);
    byte_vector client_finished;
    EXPECT_FALSE(client.accept_server_flight(string_view(), client_finished));
    const byte_vector client_hello = client.make_client_hello();
    EXPECT_FALSE(client_hello.empty());
    EXPECT_FALSE(client.accept_server_hello(string_view("not a server hello", 18)));

    quic_tls13_server server(config);
    byte_vector server_hello;
    byte_vector server_flight;
    EXPECT_FALSE(server.accept_client_hello(string_view(), server_hello, server_flight));
    EXPECT_FALSE(server.accept_client_finished(string_view()));
}

TEST(QuicTls13Test, RejectsMalformedAlpnAndSignatureExtensions) {
    quic_tls13_config config;
    config.verify_peer = false;
    quic_tls13_client client(config);
    const byte_vector hello = client.make_client_hello();
    ASSERT_GT(hello.size(), 47u);

    const auto find_extension = [](const byte_vector& message, const uint16_t wanted, size_t& data_offset,
                                   uint16_t& data_length) {
        size_t offset = 47;
        while (offset + 4 <= message.size()) {
            const uint16_t type = static_cast<uint16_t>((message[offset] << 8) | message[offset + 1]);
            const uint16_t length = static_cast<uint16_t>((message[offset + 2] << 8) | message[offset + 3]);
            offset += 4;
            if (offset + length > message.size()) {
                return false;
            }
            if (type == wanted) {
                data_offset = offset;
                data_length = length;
                return true;
            }
            offset += length;
        }
        return false;
    };

    size_t alpn_offset = 0;
    uint16_t alpn_length = 0;
    ASSERT_TRUE(find_extension(hello, 0x0010, alpn_offset, alpn_length));
    ASSERT_GE(alpn_length, 5u);
    {
        byte_vector malformed = hello;
        malformed[alpn_offset] = 0x00;
        malformed[alpn_offset + 1] = 0x04;
        quic_tls13_server server(quic_tls13_config{});
        byte_vector server_hello;
        byte_vector server_flight;
        EXPECT_FALSE(server.accept_client_hello(
                string_view(reinterpret_cast<const char*>(malformed.data()), malformed.size()), server_hello,
                server_flight));
    }
    {
        byte_vector malformed = hello;
        malformed[alpn_offset + 2] = 0x00;
        quic_tls13_server server(quic_tls13_config{});
        byte_vector server_hello;
        byte_vector server_flight;
        EXPECT_FALSE(server.accept_client_hello(
                string_view(reinterpret_cast<const char*>(malformed.data()), malformed.size()), server_hello,
                server_flight));
    }

    size_t algorithms_offset = 0;
    uint16_t algorithms_length = 0;
    ASSERT_TRUE(find_extension(hello, 0x000D, algorithms_offset, algorithms_length));
    ASSERT_GE(algorithms_length, 2u);
    {
        byte_vector malformed = hello;
        malformed[algorithms_offset] = 0x00;
        malformed[algorithms_offset + 1] = 0x00;
        quic_tls13_server server(quic_tls13_config{});
        byte_vector server_hello;
        byte_vector server_flight;
        EXPECT_FALSE(server.accept_client_hello(
                string_view(reinterpret_cast<const char*>(malformed.data()), malformed.size()), server_hello,
                server_flight));
    }
}

TEST(QuicTls13Extra, RejectsMalformedServerHelloStructure) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert_path);
    server_config.private_key_pem = read_text_file(key_path);
    quic_tls13_config hello_config;
    hello_config.verify_peer = false;
    quic_tls13_client handshake_client(hello_config);
    const byte_vector hello = handshake_client.make_client_hello();
    quic_tls13_server server(server_config);
    byte_vector base;
    byte_vector flight;
    ASSERT_TRUE(server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()), base,
                                           flight));
    ASSERT_GT(base.size(), 44u);

    const auto accepts = [](const byte_vector& candidate) {
        quic_tls13_config config;
        config.verify_peer = false;
        quic_tls13_client client(config);
        static_cast<void>(client.make_client_hello());
        return client.accept_server_hello(
                string_view(reinterpret_cast<const char*>(candidate.data()), candidate.size()));
    };

    size_t versions_type = 0;
    size_t versions_data = 0;
    uint16_t versions_length = 0;
    ASSERT_TRUE(find_extension_in(base, 44, 0x002b, versions_type, versions_data, versions_length));
    size_t key_type = 0;
    size_t key_data = 0;
    uint16_t key_length = 0;
    ASSERT_TRUE(find_extension_in(base, 44, 0x0033, key_type, key_data, key_length));

    {
        byte_vector candidate = base;
        candidate[38] = 0xff;
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        resize_handshake_message(candidate, 39);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        resize_handshake_message(candidate, 42);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        write_be16(candidate, 42, static_cast<uint16_t>(read_be16(base, 42) + 1));
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        write_be16(candidate, versions_type, 0x0000);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        write_be16(candidate, key_type, read_be16(base, versions_type));
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        write_be16(candidate, versions_type + 2, read_be16(base, 42));
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        write_be16(candidate, versions_data, 0x0303);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate(base.begin(), base.begin() + static_cast<ptrdiff_t>(versions_data + versions_length));
        write_be16(candidate, 42, static_cast<uint16_t>(candidate.size() - 44));
        update_handshake_length(candidate);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate(base.begin(), base.begin() + static_cast<ptrdiff_t>(key_data + 2));
        write_be16(candidate, key_type + 2, 2);
        write_be16(candidate, 42, static_cast<uint16_t>(candidate.size() - 44));
        update_handshake_length(candidate);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        write_be16(candidate, key_data + 2, 31);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        write_be16(candidate, key_data, 0x0017);
        EXPECT_FALSE(accepts(candidate));
    }
}

TEST(QuicTls13Extra, RejectsMalformedClientHelloStructure) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert_path);
    server_config.private_key_pem = read_text_file(key_path);
    quic_tls13_config hello_config;
    quic_tls13_client hello_client(hello_config);
    const byte_vector base = hello_client.make_client_hello();
    ASSERT_GT(base.size(), 47u);
    quic_tls13_server server(server_config);
    const auto accepts = [&server](const byte_vector& candidate) {
        byte_vector server_hello;
        byte_vector flight;
        return server.accept_client_hello(
                string_view(reinterpret_cast<const char*>(candidate.data()), candidate.size()), server_hello, flight);
    };

    size_t versions_type = 0;
    size_t versions_data = 0;
    uint16_t versions_length = 0;
    ASSERT_TRUE(find_extension_in(base, 47, 0x002b, versions_type, versions_data, versions_length));
    size_t signature_type = 0;
    size_t signature_data = 0;
    uint16_t signature_length = 0;
    ASSERT_TRUE(find_extension_in(base, 47, 0x000d, signature_type, signature_data, signature_length));
    size_t alpn_type = 0;
    size_t alpn_data = 0;
    uint16_t alpn_length = 0;
    ASSERT_TRUE(find_extension_in(base, 47, 0x0010, alpn_type, alpn_data, alpn_length));
    size_t key_type = 0;
    size_t key_data = 0;
    uint16_t key_length = 0;
    ASSERT_TRUE(find_extension_in(base, 47, 0x0033, key_type, key_data, key_length));

    {
        byte_vector candidate = base;
        candidate[38] = 0xff;
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        resize_handshake_message(candidate, 40);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        resize_handshake_message(candidate, 43);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        candidate[43] = 2;
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        resize_handshake_message(candidate, 46);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        write_be16(candidate, 45, static_cast<uint16_t>(read_be16(base, 45) + 1));
        EXPECT_FALSE(accepts(candidate));
    }
    const byte_vector empty;
    {
        byte_vector candidate = base;
        rewrite_extension(candidate, 47, 0x002b, &empty);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        const byte_vector versions{0x02, 0x03, 0x03};
        rewrite_extension(candidate, 47, 0x002b, &versions);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        rewrite_extension(candidate, 47, 0x000d, &empty);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        const byte_vector algorithms{0x00, 0x02, 0x05, 0x03};
        rewrite_extension(candidate, 47, 0x000d, &algorithms);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        rewrite_extension(candidate, 47, 0x0010, &empty);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        rewrite_extension(candidate, 47, 0x0033, nullptr);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        const byte_vector keyshare{0x01};
        rewrite_extension(candidate, 47, 0x0033, &keyshare);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        write_be16(candidate, key_data, static_cast<uint16_t>(read_be16(base, key_data) - 1));
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        const byte_vector keyshare{0x00, 0x03, 0x01, 0x02, 0x03};
        rewrite_extension(candidate, 47, 0x0033, &keyshare);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        const byte_vector keyshare{0x00, 0x06, 0x00, 0x1d, 0x00, 0x20, 0x01, 0x02};
        rewrite_extension(candidate, 47, 0x0033, &keyshare);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        write_be16(candidate, key_data + 2, 0x0017);
        EXPECT_FALSE(accepts(candidate));
    }
    {
        byte_vector candidate = base;
        const byte_vector algorithms{0x00, 0x02, 0x04, 0x03};
        rewrite_extension(candidate, 47, 0x000d, &algorithms);
        EXPECT_FALSE(accepts(candidate));
    }
}

TEST(QuicTls13Extra, RejectsMalformedServerFlightMessages) {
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
    ASSERT_EQ(messages.size(), 4u);

    const auto rejects = [&](const vector<byte_vector>& mutated) {
        const byte_vector flight = join_messages(mutated, mutated.size());
        byte_vector finished;
        return !client->accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                             finished);
    };
    const auto rejects_with = [&](const size_t index, byte_vector replacement) {
        vector<byte_vector> mutated = messages;
        mutated[index] = move(replacement);
        return rejects(mutated);
    };
    const byte_vector empty;
    {
        vector<byte_vector> mutated = messages;
        mutated[0] = make_handshake_message(8, byte_vector{0x01});
        EXPECT_TRUE(rejects(mutated));
    }
    {
        vector<byte_vector> mutated = messages;
        write_be16(mutated[0], 4, static_cast<uint16_t>(mutated[0].size() - 7));
        EXPECT_TRUE(rejects(mutated));
    }
    {
        vector<byte_vector> mutated = messages;
        size_t type_offset = 0;
        size_t data_offset = 0;
        uint16_t length = 0;
        ASSERT_TRUE(find_extension_in(mutated[0], 6, 0x0010, type_offset, data_offset, length));
        write_be16(mutated[0], type_offset, 0x002b);
        EXPECT_TRUE(rejects(mutated));
    }
    {
        vector<byte_vector> mutated = messages;
        rewrite_extension(mutated[0], 6, 0x0010, &empty);
        EXPECT_TRUE(rejects(mutated));
    }
    {
        vector<byte_vector> mutated = messages;
        const byte_vector payload{0x00, 0x04, 0x02, 'h', '3'};
        rewrite_extension(mutated[0], 6, 0x0010, &payload);
        EXPECT_TRUE(rejects(mutated));
    }
    {
        vector<byte_vector> mutated = messages;
        const byte_vector payload{0x00, 0x03, 0x01, 'h', '3'};
        rewrite_extension(mutated[0], 6, 0x0010, &payload);
        EXPECT_TRUE(rejects(mutated));
    }
    EXPECT_TRUE(rejects_with(1, make_handshake_message(11, byte_vector{})));
    EXPECT_TRUE(rejects_with(1, make_handshake_message(12, byte_vector(4, 0))));
    {
        byte_vector certificate = make_empty_certificate_message();
        certificate[4] = 1;
        EXPECT_TRUE(rejects_with(1, certificate));
    }
    {
        byte_vector certificate = make_empty_certificate_message();
        certificate[5] = 0;
        certificate[6] = 0;
        certificate[7] = 1;
        EXPECT_TRUE(rejects_with(1, certificate));
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be24(2);
        writer.write_u8(0);
        writer.write_u8(0);
        EXPECT_TRUE(rejects_with(1, make_handshake_message(11, body)));
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be24(5);
        writer.write_u8(0);
        writer.write_u8(0);
        writer.write_u8(0);
        writer.write_u8(0);
        writer.write_u8(0);
        EXPECT_TRUE(rejects_with(1, make_handshake_message(11, body)));
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be24(4);
        writer.write_u8(0);
        writer.write_u8(0);
        writer.write_u8(1);
        writer.write_u8('a');
        EXPECT_TRUE(rejects_with(1, make_handshake_message(11, body)));
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be24(6);
        writer.write_u8(0);
        writer.write_u8(0);
        writer.write_u8(1);
        writer.write_u8('a');
        writer.write_be16(5);
        EXPECT_TRUE(rejects_with(1, make_handshake_message(11, body)));
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be24(7);
        writer.write_u8(0);
        writer.write_u8(0);
        writer.write_u8(1);
        writer.write_u8('a');
        writer.write_be16(1);
        writer.write_u8(0);
        EXPECT_TRUE(rejects_with(1, make_handshake_message(11, body)));
    }
    EXPECT_TRUE(rejects_with(2, make_handshake_message(15, byte_vector{})));
    EXPECT_TRUE(rejects_with(2, make_handshake_message(14, byte_vector(4, 0))));
    {
        byte_vector certificate_verify = messages[2];
        certificate_verify[6] = 0;
        certificate_verify[7] = 0;
        EXPECT_TRUE(rejects_with(2, certificate_verify));
    }
    EXPECT_TRUE(rejects_with(3, make_handshake_message(20, byte_vector{0x01})));
}

TEST(QuicTls13Extra, AlpnNegotiationPaths) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);
    const auto handshake = [&](const string& server_alpn, const string& client_alpn) {
        quic_tls13_config server_config;
        server_config.certificate_pem = cert_pem;
        server_config.private_key_pem = key_pem;
        server_config.alpn = server_alpn;
        quic_tls13_config client_config;
        client_config.verify_peer = false;
        client_config.alpn = client_alpn;
        quic_tls13_client client(client_config);
        quic_tls13_server server(server_config);
        const byte_vector hello = client.make_client_hello();
        byte_vector server_hello;
        byte_vector flight;
        if (!server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                        server_hello, flight)) {
            return false;
        }
        if (!client.accept_server_hello(
                    string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size()))) {
            return false;
        }
        byte_vector finished;
        return client.accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                           finished);
    };
    EXPECT_TRUE(handshake("", ""));
    EXPECT_TRUE(handshake("h3", "h3"));
    EXPECT_FALSE(handshake("h3", "http/1.1"));

    quic_tls13_config client_config;
    client_config.verify_peer = false;
    byte_vector client_hello;
    byte_vector server_hello;
    vector<byte_vector> messages;
    unique_ptr<quic_tls13_client> prepared;
    ASSERT_TRUE(prepare_handshake(client_config, cert_pem, key_pem, client_hello, server_hello, messages, prepared));
    const byte_vector flight = join_messages(messages, messages.size());
    {
        quic_tls13_config mismatch_config;
        mismatch_config.verify_peer = false;
        mismatch_config.alpn = "http/1.1";
        quic_tls13_client mismatch(mismatch_config);
        static_cast<void>(mismatch.make_client_hello());
        ASSERT_TRUE(mismatch.accept_server_hello(
                string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size())));
        byte_vector finished;
        EXPECT_FALSE(mismatch.accept_server_flight(
                string_view(reinterpret_cast<const char*>(flight.data()), flight.size()), finished));
    }
    {
        quic_tls13_config mismatch_config;
        mismatch_config.verify_peer = false;
        mismatch_config.alpn.clear();
        quic_tls13_client mismatch(mismatch_config);
        static_cast<void>(mismatch.make_client_hello());
        ASSERT_TRUE(mismatch.accept_server_hello(
                string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size())));
        byte_vector finished;
        EXPECT_FALSE(mismatch.accept_server_flight(
                string_view(reinterpret_cast<const char*>(flight.data()), flight.size()), finished));
    }
}

TEST(QuicTls13Extra, RejectsMalformedClientAuthServerFlight) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert_path);
    server_config.private_key_pem = read_text_file(key_path);
    server_config.require_client_certificate = true;
    quic_tls13_config client_config;
    client_config.verify_peer = false;
    quic_tls13_client client(client_config);
    quic_tls13_server server(server_config);
    const byte_vector hello = client.make_client_hello();
    byte_vector server_hello;
    byte_vector flight;
    ASSERT_TRUE(server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                           server_hello, flight));
    ASSERT_TRUE(client.accept_server_hello(
            string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size())));
    vector<byte_vector> messages;
    ASSERT_TRUE(split_messages(flight, messages));
    ASSERT_EQ(messages.size(), 5u);

    const auto rejects = [&](const vector<byte_vector>& mutated) {
        const byte_vector combined = join_messages(mutated, mutated.size());
        byte_vector finished;
        return !client.accept_server_flight(
                string_view(reinterpret_cast<const char*>(combined.data()), combined.size()), finished);
    };
    const auto with_request = [&](byte_vector request) {
        vector<byte_vector> mutated = messages;
        mutated[1] = move(request);
        return rejects(mutated);
    };
    EXPECT_TRUE(with_request(make_handshake_message(13, byte_vector{})));
    {
        byte_vector request = messages[1];
        request[4] = 1;
        EXPECT_TRUE(with_request(move(request)));
    }
    {
        byte_vector request = messages[1];
        write_be16(request, 5, 0);
        EXPECT_TRUE(with_request(move(request)));
    }
    {
        byte_vector body{0x00, 0x00, 0x01, 0x00};
        EXPECT_TRUE(with_request(make_handshake_message(13, body)));
    }
    {
        byte_vector body{0x00, 0x00, 0x05, 0x00, 0x0d, 0x00, 0x05, 0x00};
        EXPECT_TRUE(with_request(make_handshake_message(13, body)));
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be16(16);
        for (int i = 0; i < 2; ++i) {
            writer.write_be16(0x000d);
            writer.write_be16(4);
            writer.write_u8(0);
            writer.write_u8(2);
            writer.write_u8(0x04);
            writer.write_u8(0x03);
        }
        EXPECT_TRUE(with_request(make_handshake_message(13, body)));
    }
}

TEST(QuicTls13Extra, RejectsClientCertificateAndKeyFailures) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);
    const auto dtls = cert_path.parent_path() / "crypto" / "ecc-dtls";
    const auto run_with_client = [&](quic_tls13_config client_config) {
        quic_tls13_config server_config;
        server_config.certificate_pem = cert_pem;
        server_config.private_key_pem = key_pem;
        server_config.require_client_certificate = true;
        quic_tls13_client client(move(client_config));
        quic_tls13_server server(server_config);
        const byte_vector hello = client.make_client_hello();
        byte_vector server_hello;
        byte_vector flight;
        if (!server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                        server_hello, flight)) {
            return false;
        }
        if (!client.accept_server_hello(
                    string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size()))) {
            return false;
        }
        byte_vector finished;
        return client.accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                           finished);
    };
    {
        quic_tls13_config config;
        config.verify_peer = false;
        config.certificate_pem = "not a certificate";
        config.private_key_pem = "not a key";
        EXPECT_FALSE(run_with_client(config));
    }
    {
        quic_tls13_config config;
        config.verify_peer = false;
        config.certificate_pem = read_text_file(dtls / "client-ec.crt");
        config.private_key_pem = "not a key";
        EXPECT_FALSE(run_with_client(config));
    }
}

TEST(QuicTls13Extra, ServerCertificateAndKeyFailures) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);
    quic_tls13_config client_config;
    client_config.verify_peer = false;
    quic_tls13_client client(client_config);
    const byte_vector hello = client.make_client_hello();
    const auto accepts = [&](quic_tls13_config server_config) {
        quic_tls13_server server(move(server_config));
        byte_vector server_hello;
        byte_vector flight;
        return server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                          server_hello, flight);
    };
    {
        quic_tls13_config config;
        config.certificate_pem = "not a certificate";
        config.private_key_pem = key_pem;
        EXPECT_FALSE(accepts(config));
    }
    {
        quic_tls13_config config;
        config.certificate_pem = cert_pem;
        config.private_key_pem = "not a key";
        EXPECT_FALSE(accepts(config));
    }
}

TEST(QuicTls13Extra, RejectsMalformedClientFinished) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const auto dtls = cert_path.parent_path() / "crypto" / "ecc-dtls";
    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert_path);
    server_config.private_key_pem = read_text_file(key_path);
    server_config.require_client_certificate = true;
    ASSERT_TRUE(server_config.trust_store.load_file(dtls / "ca.crt"));
    quic_tls13_config client_config;
    client_config.verify_peer = false;
    client_config.certificate_pem = read_text_file(dtls / "client-ec.crt");
    client_config.private_key_pem = read_text_file(dtls / "client-ec.key");
    quic_tls13_client client(client_config);
    quic_tls13_server server(server_config);
    const byte_vector hello = client.make_client_hello();
    byte_vector server_hello;
    byte_vector server_flight;
    ASSERT_TRUE(server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                           server_hello, server_flight));
    ASSERT_TRUE(client.accept_server_hello(
            string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size())));
    byte_vector client_finished;
    ASSERT_TRUE(client.accept_server_flight(
            string_view(reinterpret_cast<const char*>(server_flight.data()), server_flight.size()), client_finished));
    vector<byte_vector> messages;
    ASSERT_TRUE(split_messages(client_finished, messages));
    ASSERT_EQ(messages.size(), 3u);

    const auto rejects = [&](const vector<byte_vector>& mutated) {
        const byte_vector combined = join_messages(mutated, mutated.size());
        return !server.accept_client_finished(
                string_view(reinterpret_cast<const char*>(combined.data()), combined.size()));
    };
    {
        vector<byte_vector> mutated = messages;
        mutated[0] = make_empty_certificate_message();
        EXPECT_TRUE(rejects(mutated));
    }
    {
        vector<byte_vector> mutated = messages;
        mutated[1] = make_handshake_message(15, byte_vector{});
        EXPECT_TRUE(rejects(mutated));
    }
    {
        vector<byte_vector> mutated = messages;
        mutated[2].back() ^= 0x01;
        EXPECT_TRUE(rejects(mutated));
    }
    {
        vector<byte_vector> mutated = messages;
        mutated[2] = make_handshake_message(20, byte_vector{0x01});
        EXPECT_TRUE(rejects(mutated));
    }
    EXPECT_TRUE(server.accept_client_finished(
            string_view(reinterpret_cast<const char*>(client_finished.data()), client_finished.size())));
    EXPECT_TRUE(server.complete());
}

TEST(QuicTls13Extra, KeyAccessorsAndSecretsMatchAcrossEndpoints) {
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
    byte_vector server_hello;
    byte_vector server_flight;
    ASSERT_TRUE(server.accept_client_hello(
            string_view(reinterpret_cast<const char*>(client_hello.data()), client_hello.size()), server_hello,
            server_flight));
    ASSERT_TRUE(client.accept_server_hello(
            string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size())));
    byte_vector client_finished;
    ASSERT_TRUE(client.accept_server_flight(
            string_view(reinterpret_cast<const char*>(server_flight.data()), server_flight.size()), client_finished));
    ASSERT_TRUE(server.accept_client_finished(
            string_view(reinterpret_cast<const char*>(client_finished.data()), client_finished.size())));

    const auto keys_equal = [](const quic_packet_keys& left, const quic_packet_keys& right) {
        return byte_vector(left.key, left.key + 16) == byte_vector(right.key, right.key + 16) &&
               byte_vector(left.iv, left.iv + 12) == byte_vector(right.iv, right.iv + 12) &&
               byte_vector(left.hp, left.hp + 16) == byte_vector(right.hp, right.hp + 16) && left.valid && right.valid;
    };
    EXPECT_TRUE(keys_equal(client.client_handshake_keys(), server.client_handshake_keys()));
    EXPECT_TRUE(keys_equal(client.server_handshake_keys(), server.server_handshake_keys()));
    EXPECT_TRUE(keys_equal(client.client_application_keys(), server.client_application_keys()));
    EXPECT_TRUE(keys_equal(client.server_application_keys(), server.server_application_keys()));
    EXPECT_EQ(client.secrets().client_hs_secret, server.secrets().client_hs_secret);
    EXPECT_EQ(client.secrets().server_hs_secret, server.secrets().server_hs_secret);
    EXPECT_EQ(client.secrets().client_ap_secret, server.secrets().client_ap_secret);
    EXPECT_EQ(client.secrets().server_ap_secret, server.secrets().server_ap_secret);
    EXPECT_EQ(client.secrets().exporter_secret, server.secrets().exporter_secret);
    EXPECT_EQ(client.key_schedule().master_secret, server.key_schedule().master_secret);
    EXPECT_EQ(client.client_hello_bytes(), client_hello);
}

TEST(QuicCryptoTest, Tls13ClientHelloTrailingZeroLengthExtensionAccepted) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_tls13_config client_config;
    client_config.verify_peer = false;
    quic_tls13_client client(client_config);
    byte_vector hello = client.make_client_hello();
    ASSERT_GT(hello.size(), 47u);
    const size_t suites_length = (static_cast<size_t>(hello[39]) << 8) | hello[40];
    const size_t compression_offset = 41 + suites_length;
    const size_t extensions_offset = compression_offset + 1 + hello[compression_offset];
    ASSERT_LT(extensions_offset + 2, hello.size());
    const byte_t trailing[4] = {0x12, 0x34, 0x00, 0x00};
    hello.insert(hello.end(), trailing, trailing + 4);
    const size_t extension_size = hello.size() - extensions_offset - 2;
    hello[extensions_offset] = static_cast<byte_t>(extension_size >> 8);
    hello[extensions_offset + 1] = static_cast<byte_t>(extension_size & 0xffU);
    const size_t message_size = hello.size() - 4;
    hello[1] = static_cast<byte_t>((message_size >> 16) & 0xffU);
    hello[2] = static_cast<byte_t>((message_size >> 8) & 0xffU);
    hello[3] = static_cast<byte_t>(message_size & 0xffU);

    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert_path);
    server_config.private_key_pem = read_text_file(key_path);
    quic_tls13_server server(server_config);
    byte_vector server_hello;
    byte_vector flight;
    EXPECT_TRUE(server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                           server_hello, flight));
}

TEST(QuicCryptoTest, Tls13EmptyEncryptedExtensionsCompleteHandshake) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert_path);
    server_config.private_key_pem = read_text_file(key_path);
    server_config.alpn.clear();
    quic_tls13_config client_config;
    client_config.verify_peer = false;
    client_config.alpn.clear();
    quic_tls13_client client(client_config);
    quic_tls13_server server(server_config);
    const byte_vector hello = client.make_client_hello();
    byte_vector server_hello;
    byte_vector flight;
    ASSERT_TRUE(server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                           server_hello, flight));
    vector<byte_vector> messages;
    ASSERT_TRUE(split_messages(flight, messages));
    ASSERT_EQ(messages.size(), 4u);
    ASSERT_EQ(messages[0].size(), 6u);
    ASSERT_TRUE(client.accept_server_hello(
            string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size())));
    byte_vector client_finished;
    ASSERT_TRUE(client.accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                            client_finished));
    EXPECT_TRUE(server.accept_client_finished(
            string_view(reinterpret_cast<const char*>(client_finished.data()), client_finished.size())));
}

TEST(QuicCryptoTest, QuicTls13AcceptsTrailingPartialKeyShareEntry) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert_path);
    server_config.private_key_pem = read_text_file(key_path);
    quic_tls13_config client_config;
    quic_tls13_client hello_client(client_config);
    const byte_vector base = hello_client.make_client_hello();
    size_t key_type = 0;
    size_t key_data = 0;
    uint16_t key_length = 0;
    ASSERT_TRUE(find_extension_in(base, 47, 0x0033, key_type, key_data, key_length));
    ASSERT_GE(key_length, 38u);
    byte_vector keyshare(base.begin() + static_cast<ptrdiff_t>(key_data),
                         base.begin() + static_cast<ptrdiff_t>(key_data + key_length));
    write_be16(keyshare, 0, static_cast<uint16_t>(read_be16(keyshare, 0) + 4));
    keyshare.push_back(0x00);
    keyshare.push_back(0x17);
    keyshare.push_back(0x00);
    keyshare.push_back(0x00);
    byte_vector candidate = base;
    rewrite_extension(candidate, 47, 0x0033, &keyshare);

    quic_tls13_server server(server_config);
    byte_vector server_hello;
    byte_vector flight;
    EXPECT_TRUE(server.accept_client_hello(
            string_view(reinterpret_cast<const char*>(candidate.data()), candidate.size()), server_hello, flight));
}

TEST(QuicCryptoTest, QuicTls13RejectsUnknownServerHelloExtensionTypes) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_tls13_config server_config;
    server_config.certificate_pem = read_text_file(cert_path);
    server_config.private_key_pem = read_text_file(key_path);
    quic_tls13_config client_config;
    client_config.verify_peer = false;
    quic_tls13_client hello_client(client_config);
    const byte_vector hello = hello_client.make_client_hello();
    quic_tls13_server server(server_config);
    byte_vector base;
    byte_vector flight;
    ASSERT_TRUE(server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()), base,
                                           flight));
    ASSERT_GT(base.size(), 44u);

    byte_vector candidate = base;
    candidate.push_back(0x00);
    candidate.push_back(0x00);
    candidate.push_back(0x00);
    candidate.push_back(0x00);
    write_be16(candidate, 42, static_cast<uint16_t>(read_be16(base, 42) + 4));
    update_handshake_length(candidate);
    quic_tls13_config probe_config;
    probe_config.verify_peer = false;
    quic_tls13_client probe(probe_config);
    ASSERT_FALSE(probe.make_client_hello().empty());
    byte_vector zero_extensions(base.begin(), base.begin() + 44);
    write_be16(zero_extensions, 42, 0);
    update_handshake_length(zero_extensions);
    EXPECT_FALSE(probe.accept_server_hello(
            string_view(reinterpret_cast<const char*>(zero_extensions.data()), zero_extensions.size())));

    for (uint32_t type = 0; type <= 0xFFFFU; ++type) {
        candidate[candidate.size() - 4] = static_cast<byte_t>((type >> 8) & 0xFFU);
        candidate[candidate.size() - 3] = static_cast<byte_t>(type & 0xFFU);
        candidate[candidate.size() - 2] = 0x00;
        candidate[candidate.size() - 1] = 0x00;
        ASSERT_FALSE(probe.accept_server_hello(
                string_view(reinterpret_cast<const char*>(candidate.data()), candidate.size())))
                << "extension type " << type;
    }
}

TEST(QuicCryptoTest, QuicTls13AcceptsCertificateListAtSizeBoundary) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    vector<byte_vector> chain;
    ASSERT_TRUE(quic_certificate_chain_to_der(cert_pem.view(), chain));
    ASSERT_FALSE(chain.empty());
    const size_t target = 0xFFFFFFU - 5U;
    string giant_pem;
    {
        const byte_vector padded = certificate_der_of_size(chain.front(), target);
        ASSERT_EQ(padded.size(), target);
        const optional<x509_cert> parsed = x509_cert::parse(const_byte_view(padded.data(), padded.size()));
        ASSERT_TRUE(parsed.has_value());
        giant_pem = parsed->pem();
    }

    quic_tls13_config server_config;
    server_config.certificate_pem = move(giant_pem);
    server_config.private_key_pem = read_text_file(key_path);
    quic_tls13_config client_config;
    client_config.verify_peer = false;
    quic_tls13_client client(client_config);
    const byte_vector hello = client.make_client_hello();
    quic_tls13_server server(move(server_config));
    byte_vector server_hello;
    byte_vector flight;
    EXPECT_TRUE(server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                           server_hello, flight));
}

TEST(QuicCryptoTest, QuicTls13BuildsClientCertificateAtSizeBoundary) {
    path cert_path;
    path key_path;
    if (!resolve_test_certificate(cert_path, key_path)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const string cert_pem = read_text_file(cert_path);
    const string key_pem = read_text_file(key_path);
    vector<byte_vector> chain;
    ASSERT_TRUE(quic_certificate_chain_to_der(cert_pem.view(), chain));
    ASSERT_FALSE(chain.empty());
    const size_t target = 0xFFFFFBU - 5U;
    string giant_pem;
    {
        const byte_vector padded = certificate_der_of_size(chain.front(), target);
        ASSERT_EQ(padded.size(), target);
        const optional<x509_cert> parsed = x509_cert::parse(const_byte_view(padded.data(), padded.size()));
        ASSERT_TRUE(parsed.has_value());
        giant_pem = parsed->pem();
    }

    quic_tls13_config server_config;
    server_config.certificate_pem = cert_pem;
    server_config.private_key_pem = key_pem;
    server_config.require_client_certificate = true;
    quic_tls13_config client_config;
    client_config.verify_peer = false;
    client_config.certificate_pem = move(giant_pem);
    client_config.private_key_pem = key_pem;
    quic_tls13_client client(move(client_config));
    quic_tls13_server server(move(server_config));
    const byte_vector hello = client.make_client_hello();
    byte_vector server_hello;
    byte_vector flight;
    ASSERT_TRUE(server.accept_client_hello(string_view(reinterpret_cast<const char*>(hello.data()), hello.size()),
                                           server_hello, flight));
    ASSERT_TRUE(client.accept_server_hello(
            string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size())));
    byte_vector client_finished;
    EXPECT_TRUE(client.accept_server_flight(string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                                            client_finished));
}
