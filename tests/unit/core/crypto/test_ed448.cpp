#include <NeForce/core/crypto/ed448.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_t nibble(const char chr) { return static_cast<byte_t>(chr <= '9' ? chr - '0' : (chr | 32) - 'a' + 10); }

    template <size_t Size>
    array<byte_t, Size> make_bytes(const char* hex) {
        array<byte_t, Size> result{};
        for (size_t i = 0; i < Size; ++i) {
            result[i] = static_cast<byte_t>((nibble(hex[2 * i]) << 4) | nibble(hex[2 * i + 1]));
        }
        return result;
    }
} // namespace


TEST(Ed448Test, Rfc8032VectorBlank) {
    const ed448_private_key seed = make_bytes<57>("6c82a562cb808d10d632be89c8513ebf6c929f34ddfa8c9f63c9960ef6e348a3528c"
                                                  "8a3fcc2f044e39a3fc5b94492f8f032e7549a20098f95b");
    const ed448_public_key public_key = make_bytes<57>("5fd7449b59b461fd2ce787ec616ad46a1da1342485a70e1f8a0ea75d80e9677"
                                                       "8edf124769b46c7061bd6783df1e50f6cd1fa1abeafe8256180");
    const const_byte_view message_view;
    const ed448_signature signature = ed448::sign(seed, message_view);
    EXPECT_EQ(to_hex(byte_vector(ed448::public_from_private(seed).data(), 57)),
              "5fd7449b59b461fd2ce787ec616ad46a1da1342485a70e1f8a0ea75d80e96778edf124769b46c7061bd6783df1e50f6cd1fa1abe"
              "afe8256180");
    EXPECT_EQ(to_hex(byte_vector(signature.data(), 114)),
              "533a37f6bbe457251f023c0d88f976ae2dfb504a843e34d2074fd823d41a591f2b233f034f628281f2fd7a22"
              "ddd47d7828c59bd0a21bfd3980ff0d2028d4b18a9df63e006c5d1c2d345b925d8dc00b4104852db99ac5c7cd"
              "da8530a113a0f4dbb61149f05a7363268c71d95808ff2e652600");
    EXPECT_TRUE(ed448::verify(public_key, message_view, {signature.data(), 114}));
}

TEST(Ed448Test, Rfc8032VectorOneOctet) {
    const ed448_private_key seed = make_bytes<57>("c4eab05d357007c632f3dbb48489924d552b08fe0c353a0d4a1f00acda2c463afbea"
                                                  "67c5e8d2877c5e3bc397a659949ef8021e954e0a12274e");
    const ed448_public_key public_key = make_bytes<57>("43ba28f430cdff456ae531545f7ecd0ac834a55d9358c0372bfa0c6c6798c08"
                                                       "66aea01eb00742802b8438ea4cb82169c235160627b4c3a9480");
    const byte_vector message = {0x03};
    const const_byte_view message_view(message.data(), message.size());
    const ed448_signature signature = ed448::sign(seed, message_view);
    EXPECT_EQ(to_hex(byte_vector(ed448::public_from_private(seed).data(), 57)),
              "43ba28f430cdff456ae531545f7ecd0ac834a55d9358c0372bfa0c6c6798c0866aea01eb00742802b8438ea4cb82169c23516062"
              "7b4c3a9480");
    EXPECT_EQ(to_hex(byte_vector(signature.data(), 114)),
              "26b8f91727bd62897af15e41eb43c377efb9c610d48f2335cb0bd0087810f4352541b143c4b981b7e18f62de"
              "8ccdf633fc1bf037ab7cd779805e0dbcc0aae1cbcee1afb2e027df36bc04dcecbf154336c19f0af7e0a64729"
              "05e799f1953d2a0ff3348ab21aa4adafd1d234441cf807c03a00");
    EXPECT_TRUE(ed448::verify(public_key, message_view, {signature.data(), 114}));
}

TEST(Ed448Test, Rfc8032Vector11Octets) {
    const ed448_private_key seed = make_bytes<57>("cd23d24f714274e744343237b93290f511f6425f98e64459ff203e8985083ffdf605"
                                                  "00553abc0e05cd02184bdb89c4ccd67e187951267eb328");
    const ed448_public_key public_key = make_bytes<57>("dcea9e78f35a1bf3499a831b10b86c90aac01cd84b67a0109b55a36e9328b1e"
                                                       "365fce161d71ce7131a543ea4cb5f7e9f1d8b00696447001400");
    const byte_vector message = {0x0c, 0x3e, 0x54, 0x40, 0x74, 0xec, 0x63, 0xb0, 0x26, 0x5e, 0x0c};
    const const_byte_view message_view(message.data(), message.size());
    const ed448_signature signature = ed448::sign(seed, message_view);
    EXPECT_EQ(to_hex(byte_vector(ed448::public_from_private(seed).data(), 57)),
              "dcea9e78f35a1bf3499a831b10b86c90aac01cd84b67a0109b55a36e9328b1e365fce161d71ce7131a543ea4cb5f7e9f1d8b0069"
              "6447001400");
    EXPECT_EQ(to_hex(byte_vector(signature.data(), 114)),
              "1f0a8888ce25e8d458a21130879b840a9089d999aaba039eaf3e3afa090a09d389dba82c4ff2ae8ac5cdfb7c"
              "55e94d5d961a29fe0109941e00b8dbdeea6d3b051068df7254c0cdc129cbe62db2dc957dbb47b51fd3f213fb"
              "8698f064774250a5028961c9bf8ffd973fe5d5c206492b140e00");
    EXPECT_TRUE(ed448::verify(public_key, message_view, {signature.data(), 114}));
}

TEST(Ed448Test, RejectsTamperedMessage) {
    const ed448_public_key public_key = make_bytes<57>("5fd7449b59b461fd2ce787ec616ad46a1da1342485a70e1f8a0ea75d80e9677"
                                                       "8edf124769b46c7061bd6783df1e50f6cd1fa1abeafe8256180");
    const ed448_signature signature =
            make_bytes<114>("533a37f6bbe457251f023c0d88f976ae2dfb504a843e34d2074fd823d41a591f2b233f034f628281f2fd7a22dd"
                            "d47d7828c59bd0a21bfd3980ff0d2028d4b18a9df63e006c5d1c2d345b925d8dc00b4104852db99ac5c7cdda85"
                            "30a113a0f4dbb61149f05a7363268c71d95808ff2e652600");
    const byte_t message[] = {0x00};
    EXPECT_FALSE(ed448::verify(public_key, const_byte_view{message, 1}, {signature.data(), 114}));
}

TEST(Ed448Test, RejectsTamperedSignature) {
    const ed448_public_key public_key = make_bytes<57>("5fd7449b59b461fd2ce787ec616ad46a1da1342485a70e1f8a0ea75d80e9677"
                                                       "8edf124769b46c7061bd6783df1e50f6cd1fa1abeafe8256180");
    ed448_signature signature =
            make_bytes<114>("533a37f6bbe457251f023c0d88f976ae2dfb504a843e34d2074fd823d41a591f2b233f034f628281f2fd7a22dd"
                            "d47d7828c59bd0a21bfd3980ff0d2028d4b18a9df63e006c5d1c2d345b925d8dc00b4104852db99ac5c7cdda85"
                            "30a113a0f4dbb61149f05a7363268c71d95808ff2e652600");
    EXPECT_TRUE(ed448::verify(public_key, const_byte_view{}, {signature.data(), 114}));
    signature[0] ^= 0x01;
    EXPECT_FALSE(ed448::verify(public_key, const_byte_view{}, {signature.data(), 114}));
    signature[0] ^= 0x01;
    signature[113] ^= 0x80;
    EXPECT_FALSE(ed448::verify(public_key, const_byte_view{}, {signature.data(), 114}));
}

TEST(Ed448Test, RejectsInvalidLengths) {
    const ed448_public_key public_key = make_bytes<57>("5fd7449b59b461fd2ce787ec616ad46a1da1342485a70e1f8a0ea75d80e9677"
                                                       "8edf124769b46c7061bd6783df1e50f6cd1fa1abeafe8256180");
    const ed448_signature signature =
            make_bytes<114>("533a37f6bbe457251f023c0d88f976ae2dfb504a843e34d2074fd823d41a591f2b233f034f628281f2fd7a22dd"
                            "d47d7828c59bd0a21bfd3980ff0d2028d4b18a9df63e006c5d1c2d345b925d8dc00b4104852db99ac5c7cdda85"
                            "30a113a0f4dbb61149f05a7363268c71d95808ff2e652600");
    EXPECT_FALSE(ed448::verify(public_key, const_byte_view{}, {signature.data(), 113}));
    EXPECT_FALSE(ed448::verify(public_key, const_byte_view{}, {signature.data(), 115}));
}

TEST(Ed448Test, RejectsOutOfRangeScalar) {
    const ed448_public_key public_key = make_bytes<57>("5fd7449b59b461fd2ce787ec616ad46a1da1342485a70e1f8a0ea75d80e9677"
                                                       "8edf124769b46c7061bd6783df1e50f6cd1fa1abeafe8256180");
    ed448_signature signature{};
    for (size_t i = 0; i < 114; ++i) {
        signature[i] = 0xFF;
    }
    EXPECT_FALSE(ed448::verify(public_key, const_byte_view{}, {signature.data(), 114}));
}

TEST(Ed448Test, SignVerifyRoundTrip) {
    const ed448_private_key seed = ed448::generate_private();
    const ed448_public_key public_key = ed448::public_from_private(seed);
    const byte_t message[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
    const ed448_signature signature = ed448::sign(seed, const_byte_view{message, 8});
    EXPECT_TRUE(ed448::verify(public_key, const_byte_view{message, 8}, {signature.data(), 114}));
    const byte_t tampered[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEE};
    EXPECT_FALSE(ed448::verify(public_key, const_byte_view{tampered, 8}, {signature.data(), 114}));
}

TEST(Ed448Test, RejectsMalformedPublicKeysAndSignatures) {
    const ed448_private_key seed = ed448::generate_private();
    const ed448_public_key public_key = ed448::public_from_private(seed);
    const ed448_signature signature = ed448::sign(seed, const_byte_view());

    ed448_public_key bad_bits = public_key;
    bad_bits[56] = static_cast<byte_t>(bad_bits[56] | 0x01U);
    EXPECT_FALSE(ed448::verify(bad_bits, const_byte_view(), {signature.data(), 114}));

    ed448_public_key oversized{};
    for (size_t i = 0; i < 56; ++i) {
        oversized[i] = 0xFF;
    }
    oversized[56] = 0x00;
    EXPECT_FALSE(ed448::verify(oversized, const_byte_view(), {signature.data(), 114}));

    ed448_public_key zero_x_negative{};
    zero_x_negative[0] = 0x01;
    zero_x_negative[56] = 0x80;
    EXPECT_FALSE(ed448::verify(zero_x_negative, const_byte_view(), {signature.data(), 114}));

    ed448_public_key all_zero{};
    EXPECT_FALSE(ed448::verify(all_zero, const_byte_view(), {signature.data(), 114}));

    ed448_signature bad_r = signature;
    for (size_t i = 0; i < 57; ++i) {
        bad_r[i] = 0xFF;
    }
    EXPECT_FALSE(ed448::verify(public_key, const_byte_view(), {bad_r.data(), 114}));

    ed448_signature zero_s = signature;
    for (size_t i = 57; i < 114; ++i) {
        zero_s[i] = 0x00;
    }
    EXPECT_FALSE(ed448::verify(public_key, const_byte_view(), {zero_s.data(), 114}));

    EXPECT_EQ(to_hex(byte_vector(ed448::public_from_private(seed).data(), 57)),
              to_hex(byte_vector(ed448::public_from_private(seed).data(), 57)));
    const ed448_signature second = ed448::sign(seed, const_byte_view());
    EXPECT_EQ(to_hex(byte_vector(signature.data(), 114)), to_hex(byte_vector(second.data(), 114)));
    EXPECT_FALSE(public_key.empty());
}

TEST(Ed448Test, CoversPointDecodeAndEncodeBranches) {
    const ed448_private_key seed = ed448::generate_private();
    const ed448_public_key public_key = ed448::public_from_private(seed);
    const ed448_signature signature = ed448::sign(seed, const_byte_view());

    ed448_public_key non_square{};
    non_square[0] = 2;
    EXPECT_FALSE(ed448::verify(non_square, const_byte_view(), {signature.data(), 114}));

    bool saw_odd = false;
    bool saw_even = false;
    for (byte_t index = 1; index <= 16 && !(saw_odd && saw_even); ++index) {
        ed448_private_key candidate{};
        candidate[0] = index;
        const ed448_public_key encoded = ed448::public_from_private(candidate);
        if ((encoded[56] & 0x80) != 0) {
            saw_odd = true;
        } else {
            saw_even = true;
        }
    }
    EXPECT_TRUE(saw_odd);
    EXPECT_TRUE(saw_even);
    EXPECT_TRUE(ed448::verify(public_key, const_byte_view(), {signature.data(), 114}));
}

TEST(Ed448Test, RejectsScalarEqualToGroupOrder) {
    ed448_public_key identity{};
    identity[0] = 1;
    ed448_signature signature{};
    signature[0] = 1;
    const auto order = make_bytes<57>(
            "f34458ab92c27823558fc58d72c26c219036d6ae49db4ec4e923ca7cffffffffffffffffffffffffffffffffffffffff"
            "ffffffffffffff3f00");
    for (size_t index = 0; index < 57; ++index) {
        signature[57 + index] = order[index];
    }
    EXPECT_FALSE(ed448::verify(identity, const_byte_view(), {signature.data(), signature.size()}));
}

TEST(Ed448Test, RejectsNonCanonicalSmallOrderPublicKeyEncoding) {
    const ed448_public_key noncanonical = make_bytes<57>(
            "fffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffffffffffffffffffffffffffffffffffffffffffff"
            "ffffff00");
    const byte_t message[] = {'n', 'o', 'n', 'c', 'a', 'n',  'o',  'n',  'i',
                              'c', 'a', 'l', '-', 'y', 0x03, 0x00, 0x00, 0x00};
    ed448_signature signature{};
    signature[0] = 1;
    EXPECT_FALSE(ed448::verify(noncanonical, const_byte_view(message, sizeof(message)),
                               {signature.data(), signature.size()}));
}

TEST(Ed448Test, RejectsIdentityPointEncoding) {
    ed448_public_key identity{};
    identity[0] = 0x01;
    const ed448_signature signature{};
    EXPECT_FALSE(ed448::verify(identity, const_byte_view(), {signature.data(), 114}));
}

TEST(Ed448Test, RejectsIdentitySmallOrderAndMixedOrderPublicKeys) {
    const ed448_public_key identity = make_bytes<57>("01000000000000000000000000000000000000000000000000000000000000000"
                                                     "0000000000000000000000000000000000000000000000000");
    const ed448_public_key order_two = make_bytes<57>(
            "fefffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffffffffffffffffffffffffffffffffffffffff"
            "ffffffffff00");
    const ed448_public_key order_four = make_bytes<57>("000000000000000000000000000000000000000000000000000000000000000"
                                                       "000000000000000000000000000000000000000000000000000");
    const ed448_public_key order_four_negative =
            make_bytes<57>("0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
                           "00000000000000000000080");
    const ed448_public_key mixed_order = make_bytes<57>(
            "eb05cf0da486f767523728b1d3ec42023bc68319e3002cc5283d5ffae0638778bf675c938c8c15b49d3836a9c8df8977db"
            "4349918eb9c09680");
    const ed448_public_key valid = make_bytes<57>(
            "5fd7449b59b461fd2ce787ec616ad46a1da1342485a70e1f8a0ea75d80e96778edf124769b46c7061bd6783df1e50f6cd1"
            "fa1abeafe8256180");
    ed448_signature forged_signature{};
    forged_signature[0] = 0x01;
    const byte_t message[] = {'f', 'o', 'r', 'g', 'e', 'd'};
    const const_byte_view message_view(message, sizeof(message));

    EXPECT_FALSE(ed448::verify(identity, message_view, {forged_signature.data(), 114}));
    EXPECT_FALSE(ed448::verify(order_two, message_view, {forged_signature.data(), 114}));
    EXPECT_FALSE(ed448::verify(order_four, message_view, {forged_signature.data(), 114}));
    EXPECT_FALSE(ed448::verify(mixed_order, message_view, {forged_signature.data(), 114}));
    EXPECT_FALSE(ed448::is_valid_public_key(identity));
    EXPECT_FALSE(ed448::is_valid_public_key(order_two));
    EXPECT_FALSE(ed448::is_valid_public_key(order_four));
    EXPECT_FALSE(ed448::is_valid_public_key(order_four_negative));
    EXPECT_FALSE(ed448::is_valid_public_key(mixed_order));
    EXPECT_TRUE(ed448::is_valid_public_key(valid));
}
