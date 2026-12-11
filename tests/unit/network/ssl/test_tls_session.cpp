#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_vector bytes_of(const string_view text) {
        byte_vector result;
        result.assign(reinterpret_cast<const byte_t*>(text.data()),
                      reinterpret_cast<const byte_t*>(text.data()) + text.size());
        return result;
    }

    optional<tls_session> make_session(const tls_version version = tls_version::tls_1_3,
                                       const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256) {
        const byte_vector id = bytes_of("session-id");
        const byte_vector secret = byte_vector(32, 0x5a);
        const byte_vector ticket = bytes_of("ticket");
        return tls_session::create(version, suite, const_byte_view(id.data(), id.size()),
                                   const_byte_view(secret.data(), secret.size()),
                                   const_byte_view(ticket.data(), ticket.size()),
                                   system_clock::from_seconds(seconds(1700000000)), seconds(3600));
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
