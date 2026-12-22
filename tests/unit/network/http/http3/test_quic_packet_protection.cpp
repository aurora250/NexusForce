#include "../../../../../src/network/http/http3/quic_packet_protection.hpp"
#include <NeForce/network/http/http3/quic_protocol.hpp>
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

TEST(QuicPacketProtectionTest, ProtectRejectsInvalidArguments) {
    const quic_packet_keys keys{};
    const byte_vector dcid(8, 0x11);
    const byte_vector scid(8, 0x22);
    EXPECT_TRUE(quic_protect_packet(keys, false, 0, dcid, scid, (1ULL << 62), {}).empty());
    EXPECT_TRUE(quic_protect_packet(keys, false, 0, byte_vector(21, 0x11), scid, 1, {}).empty());
    EXPECT_TRUE(quic_protect_packet(keys, true, 0, dcid, byte_vector(21, 0x22), 1, {}).empty());
    EXPECT_TRUE(quic_protect_packet(keys, true, 3, dcid, scid, 1, {}).empty());
    EXPECT_FALSE(quic_protect_packet(keys, true, 1, byte_vector(20, 0x11), byte_vector(20, 0x22), 1, {}).empty());
    EXPECT_FALSE(quic_protect_packet(keys, true, 2, byte_vector(20, 0x11), byte_vector(20, 0x22), 1, {}).empty());
}

TEST(QuicPacketProtectionTest, RejectsShortAndMalformedInputPackets) {
    EXPECT_FALSE(quic_verify_retry_integrity(const_byte_view(), {}));
    const byte_vector short_retry(16, 0x00);
    EXPECT_FALSE(quic_verify_retry_integrity(const_byte_view(short_retry.data(), short_retry.size()), {}));
    const byte_vector oversized_cid(21, 0x00);
    const byte_vector sample_packet(17, 0x00);
    EXPECT_FALSE(
            quic_verify_retry_integrity(const_byte_view(sample_packet.data(), sample_packet.size()), oversized_cid));

    const quic_packet_keys keys{};
    bool long_header = false;
    uint8_t long_type = 0;
    byte_vector dcid;
    byte_vector scid;
    uint64_t packet_number = 0;
    byte_vector payload;
    size_t consumed = 0;
    const byte_vector too_short(20, 0x00);
    EXPECT_FALSE(quic_unprotect_packet(keys, const_byte_view(too_short.data(), too_short.size()), long_header,
                                       long_type, dcid, scid, packet_number, payload, none, &consumed, 8));
    EXPECT_EQ(consumed, 0u);

    const byte_vector short_without_room(25, 0x00);
    EXPECT_FALSE(quic_unprotect_packet(keys, const_byte_view(short_without_room.data(), short_without_room.size()),
                                       long_header, long_type, dcid, scid, packet_number, payload, none, nullptr, 8));
    const byte_vector long_with_bad_cid(40, 0x00);
    EXPECT_FALSE(quic_unprotect_packet(keys, const_byte_view(long_with_bad_cid.data(), long_with_bad_cid.size()),
                                       long_header, long_type, dcid, scid, packet_number, payload, none, nullptr, 21));
}

TEST(QuicPacketProtectionTest, RejectsMalformedLongHeaderFields) {
    const quic_packet_keys keys{};
    bool long_header = false;
    uint8_t long_type = 0;
    byte_vector dcid;
    byte_vector scid;
    uint64_t packet_number = 0;
    byte_vector payload;

    const auto rejects = [&](const byte_vector& packet) {
        return !quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type, dcid,
                                      scid, packet_number, payload);
    };

    byte_vector invalid_form(40, 0x00);
    invalid_form[0] = 0x80;
    EXPECT_TRUE(rejects(invalid_form));
    invalid_form[0] = 0xC0;
    EXPECT_TRUE(rejects(invalid_form));

    byte_vector bad_dcid_length(40, 0x00);
    bad_dcid_length[0] = 0xC0;
    bad_dcid_length[4] = 0x01;
    bad_dcid_length[5] = 21;
    EXPECT_TRUE(rejects(bad_dcid_length));

    byte_vector bad_scid_length(40, 0x00);
    bad_scid_length[0] = 0xC0;
    bad_scid_length[4] = 0x01;
    bad_scid_length[6] = 21;
    EXPECT_TRUE(rejects(bad_scid_length));

    byte_vector retry_type(40, 0x00);
    retry_type[0] = 0xF0;
    retry_type[4] = 0x01;
    EXPECT_TRUE(rejects(retry_type));

    byte_vector bad_token_length(40, 0x00);
    bad_token_length[0] = 0xC0;
    bad_token_length[4] = 0x01;
    bad_token_length[7] = 0x7F;
    bad_token_length[8] = 0xFF;
    EXPECT_TRUE(rejects(bad_token_length));

    byte_vector bad_length(40, 0x00);
    bad_length[0] = 0xC0;
    bad_length[4] = 0x01;
    bad_length[8] = 0x03;
    EXPECT_TRUE(rejects(bad_length));
}

TEST(QuicPacketProtectionTest, ReportsKeyPhaseAndConsumedLength) {
    const quic_packet_keys keys{};
    const byte_vector dcid(8, 0x33);
    const byte_vector payload{0x01, 0x02};
    const auto packet = quic_protect_packet(keys, false, 0, dcid, {}, 1, payload, true);
    ASSERT_FALSE(packet.empty());

    bool long_header = true;
    uint8_t long_type = 0;
    byte_vector destination;
    byte_vector source;
    uint64_t packet_number = 0;
    byte_vector decrypted;
    size_t consumed = 0;
    bool key_phase = false;
    ASSERT_TRUE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                      destination, source, packet_number, decrypted, none, &consumed, dcid.size(),
                                      nullptr, nullptr));
    EXPECT_FALSE(long_header);
    EXPECT_EQ(packet_number, 1u);
    EXPECT_EQ(consumed, packet.size());
    EXPECT_EQ(decrypted, payload);

    consumed = 0;
    ASSERT_TRUE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                      destination, source, packet_number, decrypted, none, &consumed, dcid.size(),
                                      &key_phase));
    EXPECT_TRUE(key_phase);
    EXPECT_EQ(consumed, packet.size());
    EXPECT_EQ(packet_number, 1u);
}

namespace {
    byte_vector make_retry_packet(const byte_vector& original, const byte_vector& destination,
                                  const byte_vector& source, const byte_vector& token) {
        byte_vector packet;
        packet.push_back(0xf0);
        packet.push_back(0);
        packet.push_back(0);
        packet.push_back(0);
        packet.push_back(1);
        packet.push_back(static_cast<byte_t>(destination.size()));
        packet.insert(packet.end(), destination.begin(), destination.end());
        packet.push_back(static_cast<byte_t>(source.size()));
        packet.insert(packet.end(), source.begin(), source.end());
        packet.insert(packet.end(), token.begin(), token.end());
        const byte_t key[16] = {0xbe, 0x0c, 0x69, 0x0b, 0x9f, 0x66, 0x57, 0x5a,
                                0x1d, 0x76, 0x6b, 0x54, 0xe3, 0x68, 0xc8, 0x4e};
        const byte_t nonce[12] = {0x46, 0x15, 0x99, 0xd3, 0x5d, 0x63, 0x2b, 0xf2, 0x23, 0x98, 0x25, 0xbb};
        byte_vector aad{static_cast<byte_t>(original.size())};
        aad.insert(aad.end(), original.begin(), original.end());
        aad.insert(aad.end(), packet.begin(), packet.end());
        byte_vector ciphertext;
        byte_t tag[16] = {};
        if (!quic_aead_encrypt(key, nonce, aad, {}, ciphertext, tag)) {
            return {};
        }
        packet.insert(packet.end(), tag, tag + 16);
        return packet;
    }
} // namespace

TEST(QuicPacketProtectionTest, ProtectUsesVarintMaxAndPacketNumberLengthBoundaries) {
    const quic_packet_keys keys{};
    const byte_vector dcid(8, 0x11);
    const byte_vector payload{0x01, 0x02, 0x03, 0x04, 0x05};
    EXPECT_FALSE(quic_protect_packet(keys, false, 0, dcid, {}, quic_varint_max, payload).empty());
    const auto two_byte = quic_protect_packet(keys, false, 0, dcid, {}, 0xffff, payload);
    const auto four_byte = quic_protect_packet(keys, false, 0, dcid, {}, 0x10000, payload);
    ASSERT_FALSE(two_byte.empty());
    ASSERT_FALSE(four_byte.empty());
    EXPECT_EQ(two_byte.size(), 32u);
    EXPECT_EQ(four_byte.size(), 34u);
}

TEST(QuicPacketProtectionTest, RetryIntegrityAcceptsTwentyByteOriginalDestinationId) {
    byte_vector original(20);
    for (size_t index = 0; index < original.size(); ++index) {
        original[index] = static_cast<byte_t>(0x80 + index);
    }
    const byte_vector retry = make_retry_packet(original, byte_vector(8, 0x11), byte_vector(8, 0x22),
                                                byte_vector{'t', 'o', 'k', 'e', 'n'});
    ASSERT_FALSE(retry.empty());
    EXPECT_TRUE(quic_verify_retry_integrity(retry.view(), original));
}

TEST(QuicPacketProtectionTest, UnprotectAcceptsMinimumSizeAndMaximumConnectionIds) {
    const quic_packet_keys keys{};
    bool long_header = false;
    uint8_t long_type = 0;
    byte_vector destination;
    byte_vector source;
    uint64_t packet_number = 0;
    byte_vector payload;
    size_t consumed = 0;
    {
        const auto minimal = quic_protect_packet(keys, false, 0, {}, {}, 1, {});
        ASSERT_FALSE(minimal.empty());
        EXPECT_EQ(minimal.size(), 21u);
        EXPECT_TRUE(quic_unprotect_packet(keys, const_byte_view(minimal.data(), minimal.size()), long_header, long_type,
                                          destination, source, packet_number, payload, none, &consumed, 0));
        EXPECT_FALSE(long_header);
        EXPECT_EQ(packet_number, 1u);
    }
    {
        const byte_vector dcid(20, 0x33);
        const auto packet = quic_protect_packet(keys, false, 0, dcid, {}, 0x10000, {});
        ASSERT_FALSE(packet.empty());
        EXPECT_EQ(packet.size(), 41u);
        EXPECT_TRUE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                          destination, source, packet_number, payload, none, &consumed, dcid.size()));
        EXPECT_TRUE(destination == dcid);
        EXPECT_EQ(packet_number, 0x10000u);
    }
    {
        const byte_vector dcid(20, 0x44);
        const auto packet = quic_protect_packet(keys, true, 0, dcid, {}, 1, {0x01});
        ASSERT_FALSE(packet.empty());
        EXPECT_TRUE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                          destination, source, packet_number, payload, none, &consumed, dcid.size()));
        EXPECT_TRUE(destination == dcid);
    }
    {
        const byte_vector scid(20, 0x55);
        const auto packet = quic_protect_packet(keys, true, 0, byte_vector(8, 0x66), scid, 1, {0x01});
        ASSERT_FALSE(packet.empty());
        EXPECT_TRUE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                          destination, source, packet_number, payload, none, &consumed,
                                          destination.size()));
        EXPECT_TRUE(source == scid);
    }
    {
        const auto packet = quic_protect_packet(keys, true, 0, byte_vector(8, 0x77), {}, 0x10000, {});
        ASSERT_FALSE(packet.empty());
        EXPECT_TRUE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                          destination, source, packet_number, payload, none, &consumed,
                                          destination.size()));
        EXPECT_EQ(packet_number, 0x10000u);
    }
}

TEST(QuicPacketProtectionTest, UnprotectDecodesVarintMaxPacketNumber) {
    const quic_packet_keys keys{};
    const byte_vector dcid(8, 0x88);
    const byte_vector payload{0x01};
    const auto packet = quic_protect_packet(keys, false, 0, dcid, {}, quic_varint_max, payload);
    ASSERT_FALSE(packet.empty());
    bool long_header = false;
    uint8_t long_type = 0;
    byte_vector destination;
    byte_vector source;
    uint64_t packet_number = 0;
    byte_vector decrypted;
    ASSERT_TRUE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                      destination, source, packet_number, decrypted, quic_varint_max - 1, nullptr,
                                      dcid.size()));
    EXPECT_EQ(packet_number, quic_varint_max);
    EXPECT_TRUE(decrypted == payload);
}

TEST(QuicPacketProtectionTest, RetryIntegrityRejectsTagOnlyPacketEvenWhenTagMatches) {
    const byte_t key[16] = {0xbe, 0x0c, 0x69, 0x0b, 0x9f, 0x66, 0x57, 0x5a,
                            0x1d, 0x76, 0x6b, 0x54, 0xe3, 0x68, 0xc8, 0x4e};
    const byte_t nonce[12] = {0x46, 0x15, 0x99, 0xd3, 0x5d, 0x63, 0x2b, 0xf2, 0x23, 0x98, 0x25, 0xbb};
    const byte_vector aad{0x00};
    byte_vector ciphertext;
    byte_t tag[16] = {};
    ASSERT_TRUE(quic_aead_encrypt(key, nonce, aad, {}, ciphertext, tag));
    const byte_vector tag_only(tag, tag + 16);
    ASSERT_EQ(tag_only.size(), quic_retry_integrity_tag_size);
    EXPECT_FALSE(quic_verify_retry_integrity(tag_only.view(), {}));
}

TEST(QuicPacketProtectionTest, LongHeaderRejectsPacketWithoutScidLengthByteButKeepsParsedDcid) {
    const quic_packet_keys keys{};
    bool long_header = false;
    uint8_t long_type = 0;
    byte_vector dcid(1, 0xAA);
    byte_vector scid(1, 0xBB);
    uint64_t packet_number = 0;
    byte_vector payload;
    byte_vector packet(21, 0x00);
    packet[0] = 0xD0;
    packet[4] = 0x01;
    packet[5] = 14;
    for (size_t i = 0; i < 14; ++i) {
        packet[6 + i] = static_cast<byte_t>(0x20 + i);
    }
    EXPECT_FALSE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                       dcid, scid, packet_number, payload));
    ASSERT_EQ(dcid.size(), 14u);
    for (size_t i = 0; i < 14; ++i) {
        EXPECT_EQ(dcid[i], static_cast<byte_t>(0x20 + i));
    }
    EXPECT_TRUE(scid.empty());
}

TEST(QuicPacketProtectionTest, LongHeaderRejectsPacketWithoutPayloadAfterScidButKeepsParsedScid) {
    const quic_packet_keys keys{};
    bool long_header = false;
    uint8_t long_type = 0;
    byte_vector dcid(1, 0xAA);
    byte_vector scid(1, 0xBB);
    uint64_t packet_number = 0;
    byte_vector payload;
    byte_vector packet(21, 0x00);
    packet[0] = 0xD0;
    packet[4] = 0x01;
    packet[5] = 0;
    packet[6] = 14;
    for (size_t i = 0; i < 14; ++i) {
        packet[7 + i] = static_cast<byte_t>(0x40 + i);
    }
    EXPECT_FALSE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                       dcid, scid, packet_number, payload));
    EXPECT_TRUE(dcid.empty());
    ASSERT_EQ(scid.size(), 14u);
    for (size_t i = 0; i < 14; ++i) {
        EXPECT_EQ(scid[i], static_cast<byte_t>(0x40 + i));
    }
}

TEST(QuicPacketProtectionTest, LongHeaderRejectsTokenConsumingAllRemainingBytes) {
    const quic_packet_keys keys{};
    bool long_header = false;
    uint8_t long_type = 0;
    byte_vector dcid;
    byte_vector scid;
    uint64_t packet_number = 0;
    byte_vector payload;
    byte_vector packet(21, 0x00);
    packet[0] = 0xC0;
    packet[4] = 0x01;
    packet[7] = 13;
    EXPECT_FALSE(quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                       dcid, scid, packet_number, payload));
}
