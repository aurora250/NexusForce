#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <helper/bytes.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::text_bytes;

namespace {
    optional<tls_session> make_session(const tls_version version = tls_version::tls_1_3,
                                       const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256) {
        const byte_vector id = text_bytes("session-id");
        const byte_vector secret = byte_vector(32, 0x5a);
        const byte_vector ticket = text_bytes("ticket");
        return tls_session::create(version, suite, const_byte_view(id.data(), id.size()),
                                   const_byte_view(secret.data(), secret.size()),
                                   const_byte_view(ticket.data(), ticket.size()),
                                   system_clock::from_seconds(seconds(1700000000)), seconds(3600));
    }

    byte_vector sign_session_body(byte_vector body) {
        const byte_vector digest = SHA256::hash(const_byte_view(body.data(), body.size()));
        body.insert(body.end(), digest.begin(), digest.begin() + 16);
        return body;
    }

    byte_vector make_session_body(const uint8_t format) {
        const byte_vector secret = byte_vector(32, 0x11);
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(format);
        writer.write_be16(static_cast<uint16_t>(tls_version::tls_1_2));
        writer.write_be16(static_cast<uint16_t>(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256));
        writer.write_be64(1700000000ULL);
        writer.write_be32(3600);
        writer.write_u8(1);
        writer.write_u8(0x33);
        writer.write_be16(static_cast<uint16_t>(secret.size()));
        writer.write_bytes(secret);
        writer.write_be16(0);
        if (format >= 2) {
            writer.write_u8(0);
        }
        if (format >= 3) {
            writer.write_be32(0);
            writer.write_u8(0);
        }
        return body;
    }
} // namespace


TEST(TlsSessionTest, DefaultSessionIsInvalid) {
    const tls_session session;
    EXPECT_FALSE(session.is_valid());
    EXPECT_FALSE(session.resumable());
    EXPECT_TRUE(session.id().empty());
    EXPECT_TRUE(session.secret().empty());
    EXPECT_TRUE(session.ticket().empty());
    EXPECT_TRUE(session.serialize().empty());
}

TEST(TlsSessionTest, CreatePopulatesFields) {
    const optional<tls_session> session = make_session();
    ASSERT_TRUE(session.has_value());
    EXPECT_TRUE(session->is_valid());
    EXPECT_EQ(session->version(), tls_version::tls_1_3);
    EXPECT_EQ(session->cipher_suite(), tls_cipher_suite::tls_aes_128_gcm_sha256);
    EXPECT_EQ(session->secret().size(), 32u);
    EXPECT_EQ(session->id().size(), 10u);
    EXPECT_EQ(session->ticket().size(), 6u);
    EXPECT_EQ(session->created(), system_clock::from_seconds(seconds(1700000000)));
    EXPECT_EQ(session->lifetime().count(), 3600);
}

TEST(TlsSessionTest, ResumableDependsOnExpiry) {
    const byte_vector secret = byte_vector(16, 0x11);
    const optional<tls_session> live = tls_session::create(
            tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, const_byte_view(),
            const_byte_view(secret.data(), secret.size()), const_byte_view(), system_clock::now(), seconds(60));
    ASSERT_TRUE(live.has_value());
    EXPECT_TRUE(live->resumable());

    const optional<tls_session> expired =
            tls_session::create(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
                                const_byte_view(), const_byte_view(secret.data(), secret.size()), const_byte_view(),
                                system_clock::now() - time_cast<system_clock::duration>(seconds(120)), seconds(60));
    ASSERT_TRUE(expired.has_value());
    EXPECT_FALSE(expired->resumable());
}

TEST(TlsSessionTest, SerializeRoundTrip) {
    const optional<tls_session> session = make_session();
    ASSERT_TRUE(session.has_value());
    const byte_vector serialized = session->serialize();
    ASSERT_FALSE(serialized.empty());

    const optional<tls_session> restored =
            tls_session::deserialize(const_byte_view(serialized.data(), serialized.size()));
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(restored->version(), session->version());
    EXPECT_EQ(restored->cipher_suite(), session->cipher_suite());
    EXPECT_EQ(restored->id().size(), session->id().size());
    EXPECT_EQ(restored->secret().size(), session->secret().size());
    EXPECT_EQ(restored->ticket().size(), session->ticket().size());
    EXPECT_EQ(restored->created(), session->created());
    EXPECT_EQ(restored->lifetime().count(), session->lifetime().count());
    const byte_vector again = restored->serialize();
    ASSERT_EQ(again.size(), serialized.size());
    for (size_t index = 0; index < serialized.size(); ++index) {
        EXPECT_EQ(again[index], serialized[index]);
    }
}

TEST(TlsSessionTest, RejectsCorruptedSerializedData) {
    const optional<tls_session> session = make_session();
    ASSERT_TRUE(session.has_value());
    byte_vector serialized = session->serialize();

    byte_vector corrupted = serialized;
    corrupted[corrupted.size() - 1] = static_cast<byte_t>(corrupted.back() ^ 0x01U);
    EXPECT_FALSE(tls_session::deserialize(const_byte_view(corrupted.data(), corrupted.size())).has_value());

    corrupted = serialized;
    corrupted[0] = 9;
    EXPECT_FALSE(tls_session::deserialize(const_byte_view(corrupted.data(), corrupted.size())).has_value());

    corrupted = serialized;
    corrupted[3] = 0xFF;
    EXPECT_FALSE(tls_session::deserialize(const_byte_view(corrupted.data(), corrupted.size())).has_value());

    EXPECT_FALSE(tls_session::deserialize(const_byte_view(serialized.data(), serialized.size() - 1)).has_value());
    EXPECT_FALSE(tls_session::deserialize(const_byte_view()).has_value());
}

TEST(TlsSessionTest, RejectsInvalidCreateParameters) {
    const byte_vector secret = byte_vector(32, 0x22);
    const byte_vector long_secret = byte_vector(65, 0x22);
    const byte_vector long_id = byte_vector(33, 0x33);

    EXPECT_FALSE(tls_session::create(tls_version::tls_1_2, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                     const_byte_view(secret.data(), secret.size()), const_byte_view(),
                                     system_clock::now(), seconds(60))
                         .has_value());
    EXPECT_FALSE(tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256,
                                     const_byte_view(long_id.data(), long_id.size()),
                                     const_byte_view(secret.data(), secret.size()), const_byte_view(),
                                     system_clock::now(), seconds(60))
                         .has_value());
    EXPECT_FALSE(tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                     const_byte_view(), const_byte_view(), system_clock::now(), seconds(60))
                         .has_value());
    EXPECT_FALSE(tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                     const_byte_view(long_secret.data(), long_secret.size()), const_byte_view(),
                                     system_clock::now(), seconds(60))
                         .has_value());
    EXPECT_FALSE(tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                     const_byte_view(secret.data(), secret.size()), const_byte_view(),
                                     system_clock::now(), seconds(0))
                         .has_value());
    EXPECT_FALSE(tls_session::create(tls_version::tls_1_2, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                     const_byte_view(secret.data(), secret.size()), const_byte_view(),
                                     system_clock::now(), seconds(60))
                         .has_value());
}

TEST(TlsSessionTest, CopiesShareImmutableData) {
    const optional<tls_session> session = make_session();
    ASSERT_TRUE(session.has_value());
    const tls_session copy = *session;
    ASSERT_TRUE(copy.is_valid());
    EXPECT_EQ(copy.serialize().size(), session->serialize().size());
    EXPECT_EQ(copy.secret().size(), session->secret().size());
}

TEST(TlsSessionTest, InvalidSessionGettersReturnDefaults) {
    const tls_session session;
    EXPECT_EQ(session.version(), tls_version::tls_1_2);
    EXPECT_EQ(session.cipher_suite(), tls_cipher_suite::tls_aes_128_gcm_sha256);
    EXPECT_FALSE(session.extended_master_secret());
    EXPECT_EQ(session.age_add().count(), 0u);
    EXPECT_TRUE(session.client_certificate_fingerprint().empty());
    EXPECT_EQ(session.created(), system_clock::time_point());
    EXPECT_EQ(session.lifetime(), seconds(0));
    EXPECT_EQ(session.expires(), system_clock::time_point());
}

TEST(TlsSessionTest, DeserializeRejectsTruncatedSectionsWithValidChecksum) {
    const auto signed_blob = [](byte_vector& body) -> byte_vector {
        const byte_vector digest = SHA256::hash(const_byte_view(body.data(), body.size()));
        body.insert(body.end(), digest.begin(), digest.begin() + 16);
        return body;
    };
    byte_vector no_ticket_length;
    {
        byte_writer writer(no_ticket_length);
        writer.write_u8(1);
        writer.write_be16(static_cast<uint16_t>(tls_version::tls_1_2));
        writer.write_be16(static_cast<uint16_t>(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256));
        writer.write_be64(1700000000ULL);
        writer.write_be32(3600);
        writer.write_u8(1);
        writer.write_u8(0x11);
        writer.write_be16(1);
        writer.write_u8(0x22);
    }
    const byte_vector signed_no_ticket = signed_blob(no_ticket_length);
    EXPECT_FALSE(
            tls_session::deserialize(const_byte_view(signed_no_ticket.data(), signed_no_ticket.size())).has_value());

    byte_vector missing_ticket;
    {
        byte_writer writer(missing_ticket);
        writer.write_u8(1);
        writer.write_be16(static_cast<uint16_t>(tls_version::tls_1_2));
        writer.write_be16(static_cast<uint16_t>(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256));
        writer.write_be64(1700000000ULL);
        writer.write_be32(3600);
        writer.write_u8(1);
        writer.write_u8(0x11);
        writer.write_be16(1);
        writer.write_u8(0x22);
        writer.write_be16(1);
    }
    const byte_vector signed_missing_ticket = signed_blob(missing_ticket);
    EXPECT_FALSE(tls_session::deserialize(const_byte_view(signed_missing_ticket.data(), signed_missing_ticket.size()))
                         .has_value());

    byte_vector missing_ems;
    {
        byte_writer writer(missing_ems);
        writer.write_u8(2);
        writer.write_be16(static_cast<uint16_t>(tls_version::tls_1_2));
        writer.write_be16(static_cast<uint16_t>(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256));
        writer.write_be64(1700000000ULL);
        writer.write_be32(3600);
        writer.write_u8(0);
        writer.write_be16(1);
        writer.write_u8(0x22);
        writer.write_be16(0);
    }
    const byte_vector signed_missing_ems = signed_blob(missing_ems);
    EXPECT_FALSE(tls_session::deserialize(const_byte_view(signed_missing_ems.data(), signed_missing_ems.size()))
                         .has_value());

    byte_vector missing_fingerprint;
    {
        byte_writer writer(missing_fingerprint);
        writer.write_u8(3);
        writer.write_be16(static_cast<uint16_t>(tls_version::tls_1_3));
        writer.write_be16(static_cast<uint16_t>(tls_cipher_suite::tls_aes_128_gcm_sha256));
        writer.write_be64(1700000000ULL);
        writer.write_be32(3600);
        writer.write_u8(0);
        writer.write_be16(1);
        writer.write_u8(0x22);
        writer.write_be16(0);
        writer.write_u8(1);
        writer.write_be32(7);
        writer.write_u8(32);
    }
    const byte_vector signed_missing_fingerprint = signed_blob(missing_fingerprint);
    EXPECT_FALSE(tls_session::deserialize(
                         const_byte_view(signed_missing_fingerprint.data(), signed_missing_fingerprint.size()))
                         .has_value());
}

TEST(TlsSessionTest, DeserializesFormatOneWithoutEmsAndFormatTwoWithEms) {
    const byte_vector secret = byte_vector(32, 0x66);
    const auto make_blob = [&secret](const uint8_t format, const uint8_t ems) -> byte_vector {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(format);
        writer.write_be16(static_cast<uint16_t>(tls_version::tls_1_2));
        writer.write_be16(static_cast<uint16_t>(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256));
        writer.write_be64(1700000000ULL);
        writer.write_be32(3600);
        writer.write_u8(1);
        writer.write_u8(0x33);
        writer.write_be16(static_cast<uint16_t>(secret.size()));
        writer.write_bytes(secret);
        writer.write_be16(2);
        writer.write_u8(0x44);
        writer.write_u8(0x55);
        if (format >= 2) {
            writer.write_u8(ems);
        }
        const byte_vector digest = SHA256::hash(const_byte_view(body.data(), body.size()));
        body.insert(body.end(), digest.begin(), digest.begin() + 16);
        return body;
    };
    const byte_vector format_one = make_blob(1, 0);
    const optional<tls_session> parsed_one =
            tls_session::deserialize(const_byte_view(format_one.data(), format_one.size()));
    ASSERT_TRUE(parsed_one.has_value());
    EXPECT_FALSE(parsed_one->extended_master_secret());
    EXPECT_EQ(parsed_one->ticket().size(), 2u);
    const byte_vector format_two = make_blob(2, 1);
    const optional<tls_session> parsed_two =
            tls_session::deserialize(const_byte_view(format_two.data(), format_two.size()));
    ASSERT_TRUE(parsed_two.has_value());
    EXPECT_TRUE(parsed_two->extended_master_secret());
    EXPECT_EQ(parsed_two->age_add().count(), 0u);
    EXPECT_TRUE(parsed_two->client_certificate_fingerprint().empty());
}

TEST(TlsSessionTest, SerializesAndRestoresPeerCertificateChain) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP() << "tests/resource/test-server.crt not found";
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    const byte_vector der = certificate->der();
    ASSERT_FALSE(der.empty());

    const optional<tls_session> base = make_session();
    ASSERT_TRUE(base.has_value());
    vector<byte_vector> chain;
    chain.push_back(der);
    const tls_session attached = base->with_peer_certificates(chain);
    ASSERT_TRUE(attached.is_valid());
    ASSERT_EQ(attached.peer_certificates().size(), 1u);
    EXPECT_EQ(attached.peer_certificates().front(), der);

    const byte_vector serialized = attached.serialize();
    ASSERT_FALSE(serialized.empty());
    EXPECT_EQ(serialized.front(), 4U);
    const optional<tls_session> restored =
            tls_session::deserialize(const_byte_view(serialized.data(), serialized.size()));
    ASSERT_TRUE(restored.has_value());
    ASSERT_EQ(restored->peer_certificates().size(), 1u);
    EXPECT_EQ(restored->peer_certificates().front(), der);
    EXPECT_EQ(restored->serialize(), serialized);
}

TEST(TlsSessionTest, RejectsInvalidPeerCertificateChain) {
    const optional<tls_session> base = make_session();
    ASSERT_TRUE(base.has_value());

    vector<byte_vector> invalid;
    invalid.push_back(byte_vector{0x01, 0x02, 0x03});
    EXPECT_FALSE(base->with_peer_certificates(invalid).is_valid());
    vector<byte_vector> empty_certificate;
    empty_certificate.push_back(byte_vector());
    EXPECT_FALSE(base->with_peer_certificates(empty_certificate).is_valid());

    const auto make_chain_blob = [](const uint8_t certificate_count, const byte_vector& certificate_der) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(4);
        writer.write_be16(static_cast<uint16_t>(tls_version::tls_1_3));
        writer.write_be16(static_cast<uint16_t>(tls_cipher_suite::tls_aes_128_gcm_sha256));
        writer.write_be64(1700000000ULL);
        writer.write_be32(3600);
        writer.write_u8(0);
        const byte_vector secret(32, 0x11);
        writer.write_be16(static_cast<uint16_t>(secret.size()));
        writer.write_bytes(secret);
        writer.write_be16(0);
        writer.write_u8(0);
        writer.write_be32(0);
        writer.write_u8(0);
        writer.write_u8(certificate_count);
        if (certificate_count != 0) {
            writer.write_be32(static_cast<uint32_t>(certificate_der.size()));
            writer.write_bytes(certificate_der);
        }
        const byte_vector digest = SHA256::hash(const_byte_view(body.data(), body.size()));
        body.insert(body.end(), digest.begin(), digest.begin() + 16);
        return body;
    };

    const byte_vector malformed = make_chain_blob(1, byte_vector{0x01, 0x02, 0x03});
    EXPECT_FALSE(tls_session::deserialize(const_byte_view(malformed.data(), malformed.size())).has_value());
    const byte_vector empty_chain = make_chain_blob(0, byte_vector());
    EXPECT_FALSE(tls_session::deserialize(const_byte_view(empty_chain.data(), empty_chain.size())).has_value());
}

TEST(TlsSessionTest, CreateRejectsInvalidVersionSuiteAndOversizedTicket) {
    const byte_vector secret(32, 0x22);
    EXPECT_FALSE(tls_session::create(static_cast<tls_version>(0x0301), tls_cipher_suite::tls_aes_128_gcm_sha256,
                                     const_byte_view(), secret.view(), const_byte_view(), system_clock::now(),
                                     seconds(60))
                         .has_value());
    EXPECT_FALSE(tls_session::create(tls_version::tls_1_3, static_cast<tls_cipher_suite>(0xFFFF), const_byte_view(),
                                     secret.view(), const_byte_view(), system_clock::now(), seconds(60))
                         .has_value());
    const byte_vector oversized_ticket(65536, 0x11);
    EXPECT_FALSE(tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                     secret.view(), oversized_ticket.view(), system_clock::now(), seconds(60))
                         .has_value());
}

TEST(TlsSessionTest, DefaultSessionPeerCertificatesAndOversizedChains) {
    const tls_session empty;
    EXPECT_TRUE(empty.peer_certificates().empty());
    EXPECT_FALSE(empty.with_peer_certificates(vector<byte_vector>()).is_valid());
    const optional<tls_session> base = make_session();
    ASSERT_TRUE(base.has_value());
    vector<byte_vector> too_many;
    for (size_t index = 0; index < 33; ++index) {
        too_many.push_back(byte_vector{0x01});
    }
    EXPECT_FALSE(base->with_peer_certificates(too_many).is_valid());
    vector<byte_vector> oversized;
    oversized.push_back(byte_vector(static_cast<size_t>(1024u * 1024u) + 1u, 0x01));
    EXPECT_FALSE(base->with_peer_certificates(oversized).is_valid());
}

TEST(TlsSessionTest, DeserializeRejectsFormatVersionTimestampAndLengthErrors) {
    byte_vector body = make_session_body(1);
    body[0] = 0;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());
    body = make_session_body(1);
    body[0] = 5;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());

    body = make_session_body(1);
    body[5] = 0x80;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());
    body = make_session_body(1);
    body[13] = 0;
    body[14] = 0;
    body[15] = 0;
    body[16] = 0;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());

    body = make_session_body(1);
    body[17] = 33;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());
    body = make_session_body(1);
    body[19] = 0;
    body[20] = 0;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());
    body = make_session_body(1);
    body[19] = 0;
    body[20] = 65;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());
    body = make_session_body(1);
    body[19] = 0;
    body[20] = 64;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());
    body = make_session_body(1);
    body[53] = 0;
    body[54] = 5;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());

    body = make_session_body(3);
    body[60] = 16;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());
    body = make_session_body(3);
    body[60] = 32;
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());

    body = make_session_body(3);
    body[0] = 4;
    body.push_back(33);
    EXPECT_FALSE(tls_session::deserialize(sign_session_body(body).view()).has_value());

    body = make_session_body(3);
    body[0] = 4;
    body.push_back(1);
    {
        byte_vector with_zero = body;
        byte_writer writer(with_zero);
        writer.write_be32(0);
        EXPECT_FALSE(tls_session::deserialize(sign_session_body(with_zero).view()).has_value());
        byte_vector with_large = body;
        byte_writer large_writer(with_large);
        large_writer.write_be32(1024u * 1024u + 1u);
        EXPECT_FALSE(tls_session::deserialize(sign_session_body(with_large).view()).has_value());
        byte_vector truncated = body;
        byte_writer truncated_writer(truncated);
        truncated_writer.write_be32(4);
        truncated_writer.write_u8(0xAA);
        truncated_writer.write_u8(0xBB);
        EXPECT_FALSE(tls_session::deserialize(sign_session_body(truncated).view()).has_value());
    }
}

TEST(TlsSessionTest, DeserializeRestoresMultiplePeerCertificates) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP() << "tests/resource/test-server.crt not found";
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    const byte_vector der = certificate->der();
    byte_vector body = make_session_body(3);
    body[0] = 4;
    body.push_back(2);
    {
        byte_writer writer(body);
        for (int index = 0; index < 2; ++index) {
            writer.write_be32(static_cast<uint32_t>(der.size()));
            writer.write_bytes(der);
        }
    }
    const byte_vector blob = sign_session_body(body);
    const optional<tls_session> restored = tls_session::deserialize(blob.view());
    ASSERT_TRUE(restored.has_value());
    ASSERT_EQ(restored->peer_certificates().size(), 2u);
    EXPECT_EQ(restored->peer_certificates().front(), der);
}

TEST(TlsSessionTest, RoundTripsVerificationMetadata) {
    const optional<tls_session> session = make_session();
    ASSERT_TRUE(session.has_value());
    tls_session_verification verification;
    verification.identity = "localhost";
    verification.verify_peer = true;
    verification.ocsp_stapling = true;
    verification.require_ocsp_stapling = false;
    verification.verify_depth = 5;
    verification.revocation_policy = ssl_revocation_policy::required;
    tls_session attached = session->with_verification(verification);
    ASSERT_TRUE(attached.is_valid());
    const byte_vector serialized = attached.serialize();
    ASSERT_FALSE(serialized.empty());
    EXPECT_EQ(serialized.front(), 5U);
    const optional<tls_session> restored = tls_session::deserialize(serialized.view());
    ASSERT_TRUE(restored.has_value());
    const optional<tls_session_verification> round_tripped = restored->verification();
    ASSERT_TRUE(round_tripped.has_value());
    EXPECT_EQ(round_tripped->identity, "localhost");
    EXPECT_TRUE(round_tripped->verify_peer);
    EXPECT_TRUE(round_tripped->ocsp_stapling);
    EXPECT_FALSE(round_tripped->require_ocsp_stapling);
    EXPECT_EQ(round_tripped->verify_depth, 5u);
    EXPECT_EQ(round_tripped->revocation_policy, ssl_revocation_policy::required);

    const byte_vector pem = read_file("tests/resource/test-server.crt");
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    const tls_session with_chain = attached.with_peer_certificates({certificate->der()});
    ASSERT_TRUE(with_chain.is_valid());
    const optional<tls_session> restored_chain = tls_session::deserialize(with_chain.serialize().view());
    ASSERT_TRUE(restored_chain.has_value());
    EXPECT_EQ(restored_chain->peer_certificates().size(), 1u);
    EXPECT_TRUE(restored_chain->verification().has_value());

    tls_session_verification too_long;
    too_long.identity = string(256, 'a');
    EXPECT_FALSE(session->with_verification(too_long).is_valid());
}
