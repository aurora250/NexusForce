#include <gtest/gtest.h>
#include <NeForce/network/http/http3/quic_packet_protection.hpp>
using namespace neforce;
using namespace neforce::http;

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
