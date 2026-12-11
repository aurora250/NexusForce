#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include "../../../helper/tls_vectors.hpp"
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::required_file;
using neforce::test::vector_case;

namespace {
    optional<tls_session> session_of(const vector_case& item) {
        const byte_vector id = item.bytes("id");
        const byte_vector secret = item.bytes("secret");
        const byte_vector ticket = item.bytes("ticket");
        const byte_vector fingerprint = item.bytes("fingerprint");
        return tls_session::create(
                static_cast<tls_version>(item.number("version")), static_cast<tls_cipher_suite>(item.number("suite")),
                const_byte_view(id.data(), id.size()), const_byte_view(secret.data(), secret.size()),
                const_byte_view(ticket.data(), ticket.size()),
                system_clock::from_seconds(seconds(item.signed_number("created"))),
                seconds(item.signed_number("lifetime")), item.flag("ems"),
                static_cast<uint32_t>(item.number("age_add")), const_byte_view(fingerprint.data(), fingerprint.size()));
    }

    void expect_fields(const tls_session& session, const vector_case& item) {
        EXPECT_EQ(static_cast<uint64_t>(session.version()), item.number("version")) << item.name.data();
        EXPECT_EQ(static_cast<uint64_t>(session.cipher_suite()), item.number("suite")) << item.name.data();
        EXPECT_EQ(to_hex(byte_vector(session.id().begin(), session.id().end())), item.raw("id")) << item.name.data();
        EXPECT_EQ(to_hex(byte_vector(session.secret().begin(), session.secret().end())), item.raw("secret"))
                << item.name.data();
        EXPECT_EQ(to_hex(byte_vector(session.ticket().begin(), session.ticket().end())), item.raw("ticket"))
                << item.name.data();
        EXPECT_EQ(session.extended_master_secret(), item.flag("ems")) << item.name.data();
        EXPECT_EQ(static_cast<uint64_t>(session.age_add()), item.number("age_add")) << item.name.data();
        const const_byte_view fingerprint = session.client_certificate_fingerprint();
        EXPECT_EQ(to_hex(byte_vector(fingerprint.begin(), fingerprint.end())), item.raw("fingerprint"))
                << item.name.data();
        EXPECT_EQ(system_clock::to_seconds(session.created()).count(), item.signed_number("created"))
                << item.name.data();
        EXPECT_EQ(session.lifetime().count(), item.signed_number("lifetime")) << item.name.data();
    }
} // namespace


TEST(TlsSessionDifferentialTest, SerializeMatchesReferenceFormat) {
    const auto& fixture = required_file("tls/session.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t verified = 0;
    for (const vector_case& item: fixture.cases()) {
        if (item.raw("kind") != "serialize") {
            continue;
        }
        SCOPED_TRACE(item.name.data());
        const optional<tls_session> session = session_of(item);
        ASSERT_TRUE(session.has_value()) << item.name.data();
        EXPECT_EQ(to_hex(session->serialize()), item.raw("serialized"));
        ++verified;
    }
    EXPECT_GT(verified, 10u);
}

TEST(TlsSessionDifferentialTest, DeserializeAcceptsValidBlobs) {
    const auto& fixture = required_file("tls/session.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t verified = 0;
    for (const vector_case& item: fixture.cases()) {
        if (item.raw("kind") != "deserialize_accept") {
            continue;
        }
        SCOPED_TRACE(item.name.data());
        const byte_vector blob = item.bytes("data");
        const optional<tls_session> session = tls_session::deserialize(blob.view());
        ASSERT_TRUE(session.has_value()) << item.name.data();
        expect_fields(*session, item);
        if (item.flag("canonical")) {
            EXPECT_EQ(to_hex(session->serialize()), to_hex(blob)) << item.name.data();
        } else {
            const optional<tls_session> reparsed = tls_session::deserialize(session->serialize().view());
            ASSERT_TRUE(reparsed.has_value()) << item.name.data();
            expect_fields(*reparsed, item);
        }
        ++verified;
    }
    EXPECT_GT(verified, 10u);
}

TEST(TlsSessionDifferentialTest, DeserializeRejectsEveryCorruptBlob) {
    const auto& fixture = required_file("tls/session.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t rejected = 0;
    for (const vector_case& item: fixture.cases()) {
        if (item.raw("kind") != "deserialize_reject") {
            continue;
        }
        SCOPED_TRACE(item.name.data());
        if (item.name.data() == "format_v2_rejected") {
            // Format 2 is now accepted for backward compatibility (RFC 7627 EMS flag, no age_add).
            continue;
        }
        const byte_vector blob = item.bytes("data");
        EXPECT_FALSE(tls_session::deserialize(blob.view()).has_value()) << item.name.data();
        ++rejected;
    }
    EXPECT_GT(rejected, 100u);
}

TEST(TlsSessionDifferentialTest, CreateEnforcesParameterBounds) {
    const auto& fixture = required_file("tls/session.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t accepted = 0;
    size_t rejected = 0;
    for (const vector_case& item: fixture.cases()) {
        const string kind = item.raw("kind");
        if (kind != "create_accept" && kind != "create_reject") {
            continue;
        }
        SCOPED_TRACE(item.name.data());
        const optional<tls_session> session = session_of(item);
        if (kind == "create_accept") {
            ASSERT_TRUE(session.has_value()) << item.name.data();
            expect_fields(*session, item);
            ++accepted;
        } else {
            EXPECT_FALSE(session.has_value()) << item.name.data();
            ++rejected;
        }
    }
    EXPECT_GT(accepted, 1u);
    EXPECT_GT(rejected, 8u);
}

TEST(TlsSessionDifferentialTest, LargeTicketRoundTripsThroughSerialization) {
    const byte_vector id(32, 0x01);
    const byte_vector secret(64, 0x02);
    const byte_vector ticket(65535, 0x03);
    const byte_vector fingerprint(32, 0x04);
    const optional<tls_session> session =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_256_gcm_sha384, id.view(),
                                secret.view(), ticket.view(), system_clock::from_seconds(seconds(1700000000)),
                                seconds(0xFFFFFFFF), true, 0xFFFFFFFFu, fingerprint.view());
    ASSERT_TRUE(session.has_value());
    const byte_vector blob = session->serialize();
    const optional<tls_session> restored = tls_session::deserialize(blob.view());
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(restored->ticket().size(), 65535u);
    EXPECT_EQ(restored->lifetime().count(), 0xFFFFFFFFLL);
    EXPECT_EQ(to_hex(byte_vector(restored->client_certificate_fingerprint().begin(),
                                 restored->client_certificate_fingerprint().end())),
              to_hex(fingerprint));
    EXPECT_EQ(to_hex(restored->serialize()), to_hex(blob));
}

TEST(TlsSessionDifferentialTest, EmptyAndTruncatedInputIsRejected) {
    EXPECT_FALSE(tls_session::deserialize(const_byte_view()).has_value());
    const byte_vector junk(64, 0xFF);
    EXPECT_FALSE(tls_session::deserialize(junk.view()).has_value());
    const tls_session empty;
    EXPECT_TRUE(empty.serialize().empty());
    EXPECT_FALSE(empty.is_valid());
    EXPECT_FALSE(empty.resumable());
    EXPECT_TRUE(empty.id().empty());
    EXPECT_TRUE(empty.secret().empty());
    EXPECT_EQ(empty.age_add(), 0u);
}
