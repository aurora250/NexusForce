#include "../../../../../src/network/http/http3/quic_packet_protection.hpp"
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

TEST(QuicPacketProtectionTest, VerifiesV1RetryIntegrityWithOriginalDestinationId) {
    const byte_vector original{0x83, 0x94, 0xc8, 0xf0, 0x3e, 0x51, 0x57, 0x08};
    const byte_vector retry{0xff, 0x00, 0x00, 0x00, 0x01, 0x00, 0x08, 0xf0, 0x67, 0xa5, 0x50, 0x2a,
                            0x42, 0x62, 0xb5, 0x74, 0x6f, 0x6b, 0x65, 0x6e, 0x04, 0xa2, 0x65, 0xba,
                            0x2e, 0xff, 0x4d, 0x82, 0x90, 0x58, 0xfb, 0x3f, 0x0f, 0x24, 0x96, 0xba};
    EXPECT_TRUE(quic_verify_retry_integrity(retry.view(), original));
    EXPECT_FALSE(quic_verify_retry_integrity(retry.view(), byte_vector(8, 0x11)));
}

TEST(QuicPacketProtectionTest, InitialPacketRoundtrip) {
    quic_packet_keys client;
    quic_packet_keys server;
    const byte_vector dcid = {0x83, 0x94, 0xc8, 0xf0, 0x3e, 0x51, 0x57, 0x08};
    quic_derive_initial_keys(dcid, client, server);
    const byte_vector scid = {0x01, 0x02, 0x03, 0x04};
    const byte_vector payload = {0x01, 0x02, 0x03, 0x04, 0x05};

    const auto protected_packet = quic_protect_packet(client, true, 0, dcid, scid, 2, payload);
    ASSERT_FALSE(protected_packet.empty());

    bool long_header = false;
    uint8_t long_type = 0;
    byte_vector parsed_dcid;
    byte_vector parsed_scid;
    uint64_t packet_number = 0;
    byte_vector decrypted;
    ASSERT_TRUE(quic_unprotect_packet(client, const_byte_view(protected_packet.data(), protected_packet.size()),
                                      long_header, long_type, parsed_dcid, parsed_scid, packet_number, decrypted));
    EXPECT_TRUE(long_header);
    EXPECT_EQ(long_type, 0);
    EXPECT_EQ(parsed_dcid, dcid);
    EXPECT_EQ(parsed_scid, scid);
    EXPECT_EQ(packet_number, 2u);
    EXPECT_EQ(decrypted, payload);
}

TEST(QuicPacketProtectionTest, ShortPacketRoundtripAndTamperRejected) {
    quic_packet_keys keys;
    for (int i = 0; i < 16; ++i) {
        keys.key[i] = static_cast<byte_t>(i);
        keys.hp[i] = static_cast<byte_t>(16 + i);
    }
    for (int i = 0; i < 12; ++i) {
        keys.iv[i] = static_cast<byte_t>(i);
    }
    const byte_vector dcid(8, 0x11);
    const byte_vector payload = {0x00, 0x01, 0x02};
    auto packet = quic_protect_packet(keys, false, 0, dcid, {}, 7, payload);
    ASSERT_FALSE(packet.empty());

    bool long_header = true;
    uint8_t long_type = 0;
    byte_vector parsed_dcid;
    byte_vector parsed_scid;
    uint64_t packet_number = 0;
    byte_vector decrypted;
    ASSERT_TRUE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                      parsed_dcid, parsed_scid, packet_number, decrypted));
    EXPECT_FALSE(long_header);
    EXPECT_EQ(packet_number, 7u);
    EXPECT_EQ(decrypted, payload);

    packet.back() ^= 0x01;
    EXPECT_FALSE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                       parsed_dcid, parsed_scid, packet_number, decrypted));
}

TEST(QuicPacketProtectionTest, ReportsReservedBitsViolation) {
    const quic_packet_keys keys{};
    const byte_vector dcid(8, 0x22);
    auto packet = quic_protect_packet(keys, false, 0, dcid, {}, 1, {0x01});
    ASSERT_FALSE(packet.empty());
    packet[0] ^= 0x08;
    bool long_header = false;
    uint8_t long_type = 0;
    byte_vector destination;
    byte_vector source;
    uint64_t packet_number = 0;
    byte_vector payload;
    bool reserved_bits_invalid = false;
    EXPECT_FALSE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                       destination, source, packet_number, payload, none, nullptr, dcid.size(), nullptr,
                                       &reserved_bits_invalid));
    EXPECT_TRUE(reserved_bits_invalid);
}

TEST(QuicPacketProtectionTest, SingleByteControlPacketIsPaddedAndAuthenticated) {
    const quic_packet_keys keys{};
    const byte_vector dcid(8, 0x16);
    const auto packet = quic_protect_packet(keys, false, 0, dcid, {}, 1, {0x1e});
    ASSERT_FALSE(packet.empty());
    bool long_header = true;
    uint8_t long_type = 0;
    byte_vector destination;
    byte_vector source;
    uint64_t packet_number = 0;
    byte_vector payload;
    ASSERT_TRUE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                      destination, source, packet_number, payload));
    EXPECT_EQ(packet_number, 1u);
    const byte_vector expected{0x1e, 0x00};
    EXPECT_EQ(payload, expected);
}
