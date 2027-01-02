#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_t nibble(char c) { return byte_t(c <= '9' ? c - '0' : (c | 32) - 'a' + 10); }

    void fill_hex(const char* hex, byte_t* out, size_t length) {
        for (size_t i = 0; i < length; ++i) {
            out[i] = byte_t((nibble(hex[2 * i]) << 4) | nibble(hex[2 * i + 1]));
        }
    }

    template <size_t N>
    array<byte_t, N> make_key(const char* hex) {
        array<byte_t, N> key{};
        fill_hex(hex, key.data(), N);
        return key;
    }
} // namespace


TEST(X25519Test, Rfc7748Vectors) {
    const x25519_private_key alice = make_key<32>("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    const x25519_private_key bob = make_key<32>("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
    const x25519_public_key alice_public = x25519::public_from_private(alice);
    const x25519_public_key bob_public = x25519::public_from_private(bob);
    EXPECT_EQ(to_hex(byte_vector(alice_public.data(), 32)),
              "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
    EXPECT_EQ(to_hex(byte_vector(bob_public.data(), 32)),
              "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
    EXPECT_EQ(to_hex(byte_vector(x25519::exchange(alice, bob_public).data(), 32)),
              "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");
    EXPECT_EQ(to_hex(byte_vector(x25519::exchange(bob, alice_public).data(), 32)),
              "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");
}

TEST(X25519Test, AllZeroPeerRejected) {
    const x25519_private_key key = x25519::generate_private();
    const x25519_public_key zero{};
    EXPECT_THROW(ignore = x25519::exchange(key, zero), value_exception);
}

TEST(X25519Test, RejectsLowOrderPeerPoints) {
    const x25519_private_key key = x25519::generate_private();
    const char* low_order[] = {"0100000000000000000000000000000000000000000000000000000000000000",
                               "e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800",
                               "5f9c95bca3508c24b1d0b1559c83ef5b04445cc4581c8e86d8224eddd09f1157",
                               "ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"};
    for (const char* point: low_order) {
        const x25519_public_key peer = make_key<32>(point);
        EXPECT_THROW(ignore = x25519::exchange(key, peer), value_exception);
    }
}

TEST(X25519Test, AllZeroSharedSecretGuardIsPeerDetermined) {
    const char* keys[] = {"0000000000000000000000000000000000000000000000000000000000000000",
                          "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff",
                          "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a",
                          "0100000000000000000000000000000000000000000000000000000000000000"};
    const char* low_order[] = {"0000000000000000000000000000000000000000000000000000000000000000",
                               "0100000000000000000000000000000000000000000000000000000000000000",
                               "e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800",
                               "5f9c95bca3508c24b1d0b1559c83ef5b04445cc4581c8e86d8224eddd09f1157",
                               "ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"};
    const x25519_public_key base = make_key<32>("0900000000000000000000000000000000000000000000000000000000000000");
    for (const char* key_hex: keys) {
        const x25519_private_key key = make_key<32>(key_hex);
        for (const char* point: low_order) {
            const x25519_public_key peer = make_key<32>(point);
            EXPECT_THROW(ignore = x25519::exchange(key, peer), value_exception);
        }
        const x25519_public_key shared = x25519::exchange(key, base);
        byte_t accumulator = 0;
        for (size_t i = 0; i < shared.size(); ++i) {
            accumulator = byte_t(accumulator | shared[i]);
        }
        EXPECT_NE(accumulator, byte_t(0));
    }
}

TEST(X25519Test, RandomExchangeAgrees) {
    const x25519_private_key a = x25519::generate_private();
    const x25519_private_key b = x25519::generate_private();
    const x25519_public_key a_public = x25519::public_from_private(a);
    const x25519_public_key b_public = x25519::public_from_private(b);
    EXPECT_EQ(to_hex(byte_vector(x25519::exchange(a, b_public).data(), 32)),
              to_hex(byte_vector(x25519::exchange(b, a_public).data(), 32)));
}

TEST(Ed25519Test, Rfc8032VectorOne) {
    const ed25519_private_key seed = make_key<32>("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    const ed25519_public_key public_key = ed25519::public_from_private(seed);
    EXPECT_EQ(to_hex(byte_vector(public_key.data(), 32)),
              "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    const array<byte_t, 64> signature = ed25519::sign(seed, const_byte_view());
    EXPECT_EQ(to_hex(byte_vector(signature.data(), 64)),
              "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0"
              "595bbe24655141438e7a100b");
    EXPECT_TRUE(ed25519::verify(public_key, const_byte_view(), const_byte_view(signature.data(), 64)));
}

TEST(Ed25519Test, Rfc8032VectorTwo) {
    const ed25519_private_key seed = make_key<32>("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb");
    const ed25519_public_key public_key = ed25519::public_from_private(seed);
    EXPECT_EQ(to_hex(byte_vector(public_key.data(), 32)),
              "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
    const byte_t message[] = {0x72};
    const array<byte_t, 64> signature = ed25519::sign(seed, const_byte_view(message, 1));
    EXPECT_EQ(to_hex(byte_vector(signature.data(), 64)),
              "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eae"
              "b4302aeeb00d291612bb0c00");
    EXPECT_TRUE(ed25519::verify(public_key, const_byte_view(message, 1), const_byte_view(signature.data(), 64)));
}

TEST(Ed25519Test, RejectsScalarEqualToGroupOrder) {
    ed25519_public_key identity{};
    identity[0] = 1;
    array<byte_t, 64> signature{};
    signature[0] = 1;
    const array<byte_t, 32> order = make_key<32>("edd3f55c1a631258d69cf7a2def9de1400000000000000000000000000000010");
    for (size_t index = 0; index < 32; ++index) {
        signature[32 + index] = order[index];
    }
    EXPECT_FALSE(ed25519::verify(identity, const_byte_view(), const_byte_view(signature.data(), signature.size())));
}

TEST(Ed25519Test, RejectsNonCanonicalSmallOrderPublicKeyEncoding) {
    const ed25519_public_key noncanonical =
            make_key<32>("edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f");
    const byte_t message[] = {'n', 'o', 'n', 'c', 'a', 'n',  'o',  'n',  'i',
                              'c', 'a', 'l', '-', 'y', 0x02, 0x00, 0x00, 0x00};
    array<byte_t, 64> signature{};
    signature[0] = 1;
    EXPECT_FALSE(ed25519::verify(noncanonical, const_byte_view(message, sizeof(message)),
                                 const_byte_view(signature.data(), signature.size())));
}

TEST(Ed25519Test, RejectsIdentitySmallOrderAndMixedOrderPublicKeys) {
    const ed25519_public_key identity =
            make_key<32>("0100000000000000000000000000000000000000000000000000000000000000");
    const ed25519_public_key order_two =
            make_key<32>("ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f");
    const ed25519_public_key order_four{};
    const ed25519_public_key order_four_negative =
            make_key<32>("0000000000000000000000000000000000000000000000000000000000000080");
    const ed25519_public_key order_eight_a =
            make_key<32>("26e8958fc2b227b045c3f489f2ef98f0d5dfac05d3c63339b13802886d53fc05");
    const ed25519_public_key order_eight_b =
            make_key<32>("26e8958fc2b227b045c3f489f2ef98f0d5dfac05d3c63339b13802886d53fc85");
    const ed25519_public_key order_eight_c =
            make_key<32>("c7176a703d4dd84fba3c0b760d10670f2a2053fa2c39ccc64ec7fd7792ac037a");
    const ed25519_public_key order_eight_d =
            make_key<32>("c7176a703d4dd84fba3c0b760d10670f2a2053fa2c39ccc64ec7fd7792ac03fa");
    const ed25519_public_key mixed_order =
            make_key<32>("9599999999999999999999999999999999999999999999999999999999999999");
    const ed25519_public_key valid = make_key<32>("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    array<byte_t, 64> forged_signature{};
    forged_signature[0] = 1;
    const byte_t message[] = {'f', 'o', 'r', 'g', 'e', 'd'};
    const const_byte_view message_view(message, sizeof(message));

    EXPECT_FALSE(ed25519::verify(identity, message_view, const_byte_view(forged_signature.data(), 64)));
    EXPECT_FALSE(ed25519::verify(order_two, message_view, const_byte_view(forged_signature.data(), 64)));
    EXPECT_FALSE(ed25519::verify(order_four, message_view, const_byte_view(forged_signature.data(), 64)));
    EXPECT_FALSE(ed25519::verify(order_eight_a, message_view, const_byte_view(forged_signature.data(), 64)));
    EXPECT_FALSE(ed25519::verify(mixed_order, message_view, const_byte_view(forged_signature.data(), 64)));
    EXPECT_FALSE(ed25519::is_valid_public_key(identity));
    EXPECT_FALSE(ed25519::is_valid_public_key(order_two));
    EXPECT_FALSE(ed25519::is_valid_public_key(order_four));
    EXPECT_FALSE(ed25519::is_valid_public_key(order_four_negative));
    EXPECT_FALSE(ed25519::is_valid_public_key(order_eight_a));
    EXPECT_FALSE(ed25519::is_valid_public_key(order_eight_b));
    EXPECT_FALSE(ed25519::is_valid_public_key(order_eight_c));
    EXPECT_FALSE(ed25519::is_valid_public_key(order_eight_d));
    EXPECT_FALSE(ed25519::is_valid_public_key(mixed_order));
    EXPECT_TRUE(ed25519::is_valid_public_key(valid));
}

TEST(Ed25519Test, RejectsTamperedSignatureAndMessage) {
    const ed25519_private_key seed = ed25519::generate_private();
    const ed25519_public_key public_key = ed25519::public_from_private(seed);
    const byte_t message[] = {1, 2, 3, 4};
    array<byte_t, 64> signature = ed25519::sign(seed, const_byte_view(message, 4));
    EXPECT_TRUE(ed25519::verify(public_key, const_byte_view(message, 4), const_byte_view(signature.data(), 64)));
    const byte_t other[] = {1, 2, 3, 5};
    EXPECT_FALSE(ed25519::verify(public_key, const_byte_view(other, 4), const_byte_view(signature.data(), 64)));
    signature[0] = byte_t(signature[0] ^ 0x01);
    EXPECT_FALSE(ed25519::verify(public_key, const_byte_view(message, 4), const_byte_view(signature.data(), 64)));
}

TEST(Ed25519Test, RejectsUninitializedSeed) {
    const ed25519_private_key seed{};
    EXPECT_FALSE(ed25519::is_valid_private_key(seed));
    EXPECT_THROW(static_cast<void>(ed25519::public_from_private(seed)), value_exception);
    EXPECT_THROW(static_cast<void>(ed25519::sign(seed, const_byte_view())), value_exception);
}

TEST(Ed25519Test, CoversPointDecodeEdgeBranches) {
    const ed25519_private_key seed = make_key<32>("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    const ed25519_public_key valid = ed25519::public_from_private(seed);
    const array<byte_t, 64> signature = ed25519::sign(seed, const_byte_view());

    ed25519_public_key non_square{};
    non_square[0] = 2;
    EXPECT_FALSE(ed25519::verify(non_square, const_byte_view(), const_byte_view(signature.data(), 64)));

    ed25519_public_key sqrt_minus_one{};
    sqrt_minus_one[0] = 3;
    EXPECT_FALSE(ed25519::verify(sqrt_minus_one, const_byte_view(), const_byte_view(signature.data(), 64)));

    ed25519_public_key negative_zero{};
    negative_zero[0] = 1;
    negative_zero[31] = 0x80;
    EXPECT_FALSE(ed25519::verify(negative_zero, const_byte_view(), const_byte_view(signature.data(), 64)));

    ed25519_public_key invalid_sign{};
    invalid_sign[0] = 1;
    EXPECT_FALSE(ed25519::verify(invalid_sign, const_byte_view(), const_byte_view(signature.data(), 64)));

    EXPECT_TRUE(ed25519::verify(valid, const_byte_view(), const_byte_view(signature.data(), 64)));
}
