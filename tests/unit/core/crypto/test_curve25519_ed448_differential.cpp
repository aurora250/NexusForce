#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/ed448.hpp>
#include <helper/vec_crypto_util.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    template <size_t Size>
    array<byte_t, Size> fixed(const byte_vector& data) {
        array<byte_t, Size> result{};
        const size_t copied = data.size() < Size ? data.size() : Size;
        for (size_t i = 0; i < copied; ++i) {
            result[i] = data[i];
        }
        return result;
    }

    string_view text(const byte_vector& data) {
        return string_view(reinterpret_cast<const char*>(data.data()), data.size());
    }
} // namespace


TEST(X25519DifferentialTest, Rfc7748AndPythonInterop) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/curve25519/x25519.tsv"_s);
    ASSERT_FALSE(rows.empty());
    size_t accepted = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 96).data());
        const x25519_private_key private_key = fixed<32>(veccrypto::hex(row.at(0)));
        const x25519_public_key expected_public = fixed<32>(veccrypto::hex(row.at(1)));
        const x25519_public_key peer = fixed<32>(veccrypto::hex(row.at(2)));
        const x25519_public_key derived = x25519::public_from_private(private_key);
        EXPECT_EQ(to_hex(byte_vector(derived.data(), 32)), to_hex(byte_vector(expected_public.data(), 32)));
        if (row.at(4) == "1") {
            const x25519_public_key shared = x25519::exchange(private_key, peer);
            EXPECT_EQ(to_hex(byte_vector(shared.data(), 32)), row.at(3));
            ++accepted;
        } else {
            EXPECT_THROW(static_cast<void>(x25519::exchange(private_key, peer)), value_exception);
            ++rejected;
        }
    }
    EXPECT_GT(accepted, 20U);
    EXPECT_GT(rejected, 5U);
}

TEST(X25519DifferentialTest, Rfc7748IteratedVectors) {
    const byte_vector nine_bytes = veccrypto::hex(string("09") + string(62, '0'));
    const x25519_private_key nine = fixed<32>(nine_bytes);
    const x25519_public_key base = nine;
    const string one_iteration = "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079";
    const string thousand_iterations = "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51";
    EXPECT_EQ(to_hex(byte_vector(x25519::public_from_private(nine).data(), 32)), one_iteration);
    const byte_vector first = byte_vector(x25519::exchange(nine, base).data(), 32);
    EXPECT_EQ(to_hex(first), one_iteration);
    x25519_private_key current = fixed<32>(first);
    x25519_public_key previous = nine;
    for (size_t iteration = 1; iteration < 1000; ++iteration) {
        const x25519_public_key next = x25519::exchange(current, previous);
        previous = fixed<32>(byte_vector(current.data(), 32));
        current = fixed<32>(byte_vector(next.data(), 32));
    }
    EXPECT_EQ(to_hex(byte_vector(current.data(), 32)), thousand_iterations);
}

TEST(X25519DifferentialTest, GeneratedPrivateKeysAreUsable) {
    const x25519_private_key first = x25519::generate_private();
    const x25519_private_key second = x25519::generate_private();
    EXPECT_NE(to_hex(byte_vector(first.data(), 32)), to_hex(byte_vector(second.data(), 32)));
    const x25519_public_key first_public = x25519::public_from_private(first);
    const x25519_public_key second_public = x25519::public_from_private(second);
    const x25519_public_key first_shared = x25519::exchange(first, second_public);
    const x25519_public_key second_shared = x25519::exchange(second, first_public);
    EXPECT_EQ(to_hex(byte_vector(first_shared.data(), 32)), to_hex(byte_vector(second_shared.data(), 32)));
}

TEST(Ed25519DifferentialTest, Rfc8032AndPythonInterop) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/curve25519/ed25519.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 96).data());
        const ed25519_private_key seed = fixed<32>(veccrypto::hex(row.at(1)));
        const ed25519_public_key public_key = fixed<32>(veccrypto::hex(row.at(2)));
        const byte_vector message = veccrypto::hex(row.at(3));
        const array<byte_t, 64> signature = fixed<64>(veccrypto::hex(row.at(4)));
        EXPECT_TRUE(ed25519::is_valid_private_key(seed));
        const ed25519_public_key derived = ed25519::public_from_private(seed);
        EXPECT_EQ(to_hex(byte_vector(derived.data(), 32)), row.at(2));
        const array<byte_t, 64> produced = ed25519::sign(seed, message.view());
        EXPECT_EQ(to_hex(byte_vector(produced.data(), 64)), row.at(4));
        EXPECT_TRUE(ed25519::verify(public_key, message.view(), {signature.data(), 64}));
        const array<byte_t, 64> repeated = ed25519::sign(seed, message.view());
        EXPECT_EQ(to_hex(byte_vector(repeated.data(), 64)), row.at(4));
        if (!message.empty()) {
            byte_vector changed = message;
            changed[changed.size() / 2] ^= 0x01;
            EXPECT_FALSE(ed25519::verify(public_key, changed.view(), {signature.data(), 64}));
        }
    }
}

TEST(Ed448DifferentialTest, Rfc8032AndPythonInterop) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/curve25519/ed448.tsv");
    ASSERT_FALSE(rows.empty());
    size_t index = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 96).data());
        const ed448_private_key seed = fixed<57>(veccrypto::hex(row.at(1)));
        const ed448_public_key public_key = fixed<57>(veccrypto::hex(row.at(2)));
        const byte_vector message = veccrypto::hex(row.at(3));
        const ed448_signature signature = fixed<114>(veccrypto::hex(row.at(4)));
        if (index < 3) {
            const ed448_public_key derived = ed448::public_from_private(seed);
            EXPECT_EQ(to_hex(byte_vector(derived.data(), 57)), row.at(2));
        }
        const ed448_signature produced = ed448::sign(seed, message.view());
        EXPECT_EQ(to_hex(byte_vector(produced.data(), 114)), row.at(4));
        EXPECT_TRUE(ed448::verify(public_key, message.view(), {signature.data(), 114}));
        if (!message.empty()) {
            byte_vector changed = message;
            changed[0] ^= 0x80;
            EXPECT_FALSE(ed448::verify(public_key, changed.view(), {signature.data(), 114}));
        }
        ++index;
    }
}

TEST(EdDsaDifferentialTest, RejectsNonCanonicalPointsAndScalars) {
    const vector<veccrypto::table_row> rows =
            veccrypto::load_table("tests/resource/vectors/curve25519/ed_noncanonical.tsv");
    ASSERT_FALSE(rows.empty());
    size_t accepted = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 96).data());
        const string& kind = row.at(0);
        const byte_vector public_bytes = veccrypto::hex(row.at(1));
        const byte_vector message = veccrypto::hex(row.at(2));
        const byte_vector signature_bytes = veccrypto::hex(row.at(3));
        const bool expect = row.at(4) == "1";
        if (kind == "ed25519") {
            const ed25519_public_key public_key = fixed<32>(public_bytes);
            const array<byte_t, 64> signature = fixed<64>(signature_bytes);
            EXPECT_EQ(ed25519::verify(public_key, message.view(), {signature.data(), 64}), expect);
        } else {
            const ed448_public_key public_key = fixed<57>(public_bytes);
            const ed448_signature signature = fixed<114>(signature_bytes);
            EXPECT_EQ(ed448::verify(public_key, message.view(), {signature.data(), 114}), expect);
        }
        expect ? ++accepted : ++rejected;
    }
    EXPECT_GT(rejected, 10U);
    EXPECT_GT(accepted, 0U);
}

TEST(EdDsaDifferentialTest, RejectsWrongLengthsAndUninitializedSeeds) {
    const ed25519_private_key ed25519_seed = ed25519::generate_private();
    const ed25519_public_key ed25519_public = ed25519::public_from_private(ed25519_seed);
    const array<byte_t, 64> ed25519_signature = ed25519::sign(ed25519_seed, const_byte_view());
    EXPECT_FALSE(ed25519::verify(ed25519_public, const_byte_view(), {ed25519_signature.data(), 63}));
    EXPECT_FALSE(ed25519::verify(ed25519_public, const_byte_view(), {ed25519_signature.data(), 65}));
    EXPECT_FALSE(ed25519::verify(ed25519_public, const_byte_view(), const_byte_view()));
    for (size_t index = 0; index < 64; ++index) {
        array<byte_t, 64> tampered = ed25519_signature;
        tampered[index] ^= 0x01;
        EXPECT_FALSE(ed25519::verify(ed25519_public, const_byte_view(), {tampered.data(), 64})) << index;
    }
    const ed25519_private_key zero_seed{};
    EXPECT_FALSE(ed25519::is_valid_private_key(zero_seed));
    EXPECT_THROW(static_cast<void>(ed25519::public_from_private(zero_seed)), value_exception);
    EXPECT_THROW(static_cast<void>(ed25519::sign(zero_seed, const_byte_view())), value_exception);
    const ed448_private_key ed448_seed = ed448::generate_private();
    const ed448_public_key ed448_public = ed448::public_from_private(ed448_seed);
    const ed448_signature ed448_sig = ed448::sign(ed448_seed, const_byte_view());
    EXPECT_FALSE(ed448::verify(ed448_public, const_byte_view(), {ed448_sig.data(), 113}));
    EXPECT_FALSE(ed448::verify(ed448_public, const_byte_view(), {ed448_sig.data(), 115}));
    for (size_t index = 0; index < 114; index += 7) {
        ed448_signature tampered = ed448_sig;
        tampered[index] ^= 0x01;
        EXPECT_FALSE(ed448::verify(ed448_public, const_byte_view(), {tampered.data(), 114})) << index;
    }
    const ed448_private_key ed448_zero{};
    EXPECT_THROW(static_cast<void>(ed448::public_from_private(ed448_zero)), value_exception);
    EXPECT_THROW(static_cast<void>(ed448::sign(ed448_zero, const_byte_view())), value_exception);
}

TEST(X25519DifferentialTest, RejectsLowOrderPeerPoints) {
    const x25519_private_key key = x25519::generate_private();
    const char* points[] = {"0100000000000000000000000000000000000000000000000000000000000000",
                            "e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800",
                            "5f9c95bca3508c24b1d0b1559c83ef5b04445cc4581c8e86d8224eddd09f1157",
                            "ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"};
    for (const char* point: points) {
        const x25519_public_key peer = fixed<32>(veccrypto::hex(point));
        EXPECT_THROW(static_cast<void>(x25519::exchange(key, peer)), value_exception);
    }
}

TEST(Ed448DifferentialTest, RejectsIdentityPointEncoding) {
    ed448_public_key identity{};
    identity[0] = 0x01;
    const ed448_signature signature{};
    EXPECT_FALSE(ed448::verify(identity, const_byte_view(), {signature.data(), 114}));
}
