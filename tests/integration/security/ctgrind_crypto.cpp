#include "../../../src/core/crypto/ct_arith.hpp"
#include <NeForce/core/crypto/bigint.hpp>
#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/crypto/rsa.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <valgrind/memcheck.h>
#include <valgrind/valgrind.h>
using namespace neforce;

namespace {
    constexpr string_view ecdh_private_der =
            "30770201010420618db1b7b3e2fec48dbb7344e1a8c4e82382d326db5b714033c46dce5759a20b"
            "a00a06082a8648ce3d030107a144034200049466858bae99651443b3edeec75d021fa5439801cf7465fd8cb62d6ee53e2"
            "a86c8328da5b7b952d3a4176c94733de5f65cee7844032392a63670cb17da6e977a";
    constexpr string_view ecdh_peer_point =
            "0491ec6b41aed357920015573e514f236f2ce6d2cc86d23a1d31c49bd1bd0c070abd8bb30fa28a646bea7d7cb7efef55"
            "3d2304e65ccdaa9fa230ce714844f809cd";
    constexpr string_view ecdh_expected = "d74dd867edc1aa524a58063c90fd4523a8c46f6ba766d93a99c4b94f2474e93f";
    constexpr string_view digest_hex = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
    constexpr string_view x25519_private_hex = "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a";
    constexpr string_view x25519_peer_hex = "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f";
    constexpr string_view x25519_expected_hex = "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742";

    bool check(const bool condition, string_view what) {
        if (!condition) {
            eprintfln("FAIL: {}", what);
            return false;
        }
        return true;
    }

    byte_vector hex_bytes(string_view text) {
        const optional<byte_vector> bytes = from_hex(text);
        if (!bytes) {
            return {};
        }
        return *bytes;
    }

    optional<byte_vector> read_der(string_view relative) {
        file input;
        if (!input.open(path(relative), false, file_access::read)) {
            return none;
        }
        const string content = input.read_binary();
        byte_vector out;
        for (size_t i = 0; i < content.size(); ++i) {
            out.push_back(static_cast<byte_t>(content[i]));
        }
        return out;
    }

    void taint_bigint(bigint& value) {
        if (!value.limbs_.empty()) {
            VALGRIND_MAKE_MEM_UNDEFINED(value.limbs_.data(), value.limbs_.size() * sizeof(uint32_t));
        }
    }

    void define_bigint(bigint& value) {
        if (!value.limbs_.empty()) {
            VALGRIND_MAKE_MEM_DEFINED(value.limbs_.data(), value.limbs_.size() * sizeof(uint32_t));
        }
    }

    void define_bytes(byte_vector& value) {
        if (!value.empty()) {
            VALGRIND_MAKE_MEM_DEFINED(value.data(), value.size());
        }
    }

    constexpr size_t p256_count = 8;
    constexpr size_t p256_high_count = p256_count + 1;

    constexpr uint32_t p256_modulus[p256_count] = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0x00000000U,
                                                   0x00000000U, 0x00000000U, 0x00000001U, 0xFFFFFFFFU};
    constexpr uint32_t p256_minus_two[p256_count] = {0xFFFFFFFDU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0x00000000U,
                                                     0x00000000U, 0x00000000U, 0x00000001U, 0xFFFFFFFFU};
    constexpr uint32_t p256_r2[p256_count] = {0x00000003U, 0x00000000U, 0xFFFFFFFFU, 0xFFFFFFFBU,
                                              0xFFFFFFFEU, 0xFFFFFFFFU, 0xFFFFFFFDU, 0x00000004U};
    constexpr uint32_t p256_one_mont[p256_count] = {0x00000001U, 0x00000000U, 0x00000000U, 0xFFFFFFFFU,
                                                    0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFEU, 0x00000000U};
    constexpr uint32_t p256_zero[p256_count] = {};
    constexpr uint32_t p256_one[p256_count] = {1U};
    constexpr uint32_t p256_two[p256_count] = {2U};
    constexpr uint32_t p256_three[p256_count] = {3U};
    constexpr uint32_t p256_five[p256_count] = {5U};
    constexpr uint32_t p256_seven[p256_count] = {7U};
    constexpr uint32_t p256_thirty_two[p256_count] = {0x20U};
    constexpr uint32_t p256_p_minus_1[p256_count] = {0xFFFFFFFEU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0x00000000U,
                                                     0x00000000U, 0x00000000U, 0x00000001U, 0xFFFFFFFFU};
    constexpr uint32_t p256_p_plus_7[p256_count] = {0x00000006U, 0x00000000U, 0x00000000U, 0x00000001U,
                                                    0x00000000U, 0x00000000U, 0x00000001U, 0xFFFFFFFFU};
    constexpr uint32_t p256_max[p256_count] = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU,
                                               0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU};
    constexpr uint32_t p256_max_reduced[p256_count] = {0x00000000U, 0x00000000U, 0x00000000U, 0xFFFFFFFFU,
                                                       0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFEU, 0x00000000U};
    constexpr uint32_t p256_inv2[p256_count] = {0x00000000U, 0x00000000U, 0x80000000U, 0x00000000U,
                                                0x00000000U, 0x80000000U, 0x80000000U, 0x7FFFFFFFU};
    constexpr uint32_t p256_inv3[p256_count] = {0x55555555U, 0x55555555U, 0x55555555U, 0xAAAAAAABU,
                                                0xAAAAAAAAU, 0xAAAAAAAAU, 0x00000000U, 0xAAAAAAAAU};
    constexpr uint32_t p256_mont_2[p256_count] = {0x00000002U, 0x00000000U, 0x00000000U, 0xFFFFFFFEU,
                                                  0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFDU, 0x00000001U};
    constexpr uint32_t p256_mont_3[p256_count] = {0x00000003U, 0x00000000U, 0x00000000U, 0xFFFFFFFDU,
                                                  0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFCU, 0x00000002U};
    constexpr uint32_t p256_mont_6[p256_count] = {0x00000006U, 0x00000000U, 0x00000000U, 0xFFFFFFFAU,
                                                  0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFF9U, 0x00000005U};
    constexpr uint32_t p256_mont_32[p256_count] = {0x00000020U, 0x00000000U, 0x00000000U, 0xFFFFFFE0U,
                                                   0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFDFU, 0x0000001FU};
    constexpr uint32_t p256_mont_p_minus_1[p256_count] = {0xFFFFFFFEU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0x00000001U,
                                                          0x00000000U, 0x00000000U, 0x00000002U, 0xFFFFFFFEU};
    constexpr uint32_t p256_mont_high[p256_count] = {0xB7391974U, 0x1190756DU, 0x60F8205EU, 0xCD514774U,
                                                     0x7FBD8556U, 0x34548CF3U, 0x0BBFDA65U, 0xF55F9BA8U};
    constexpr uint32_t p256_normal_high[p256_count] = {0x9BED71B6U, 0x7CA60AB9U, 0x4EC0ACA0U, 0x88891376U,
                                                       0x4384A234U, 0x2ECE4AF6U, 0x667E625CU, 0xE104F265U};
    constexpr uint32_t p256_exponent_high[p256_count] = {0x00000005U, 0x00000000U, 0x00000000U, 0x00000000U,
                                                         0x00000000U, 0x00000000U, 0x00000000U, 0x80000000U};

    constexpr uint32_t p256_zero_high[p256_high_count] = {};
    constexpr uint32_t p256_seven_high[p256_high_count] = {7U};
    constexpr uint32_t p256_p_minus_1_high[p256_high_count] = {0xFFFFFFFEU, 0xFFFFFFFFU, 0xFFFFFFFFU,
                                                               0x00000000U, 0x00000000U, 0x00000000U,
                                                               0x00000001U, 0xFFFFFFFFU, 0x00000000U};
    constexpr uint32_t p256_p_high[p256_high_count] = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0x00000000U, 0x00000000U,
                                                       0x00000000U, 0x00000001U, 0xFFFFFFFFU, 0x00000000U};
    constexpr uint32_t p256_p_plus_7_high[p256_high_count] = {0x00000006U, 0x00000000U, 0x00000000U,
                                                              0x00000001U, 0x00000000U, 0x00000000U,
                                                              0x00000001U, 0xFFFFFFFFU, 0x00000000U};
    constexpr uint32_t p256_r[p256_high_count] = {0x00000000U, 0x00000000U, 0x00000000U, 0x00000000U, 0x00000000U,
                                                  0x00000000U, 0x00000000U, 0x00000000U, 0x00000001U};
    constexpr uint32_t p256_r_plus_p_minus_1[p256_high_count] = {0xFFFFFFFEU, 0xFFFFFFFFU, 0xFFFFFFFFU,
                                                                 0x00000000U, 0x00000000U, 0x00000000U,
                                                                 0x00000001U, 0xFFFFFFFFU, 0x00000001U};
    constexpr uint32_t p256_r_minus_1[p256_high_count] = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU,
                                                          0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU,
                                                          0xFFFFFFFFU, 0xFFFFFFFFU, 0x00000000U};
    constexpr uint32_t p256_r_minus_p[p256_high_count] = {0x00000001U, 0x00000000U, 0x00000000U,
                                                          0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU,
                                                          0xFFFFFFFEU, 0x00000000U, 0x00000000U};

    constexpr byte_t bytes_sequence[32] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A,
                                           0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
                                           0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F};
    constexpr uint32_t bytes_sequence_limbs[p256_count] = {0x1C1D1E1FU, 0x18191A1BU, 0x14151617U, 0x10111213U,
                                                           0x0C0D0E0FU, 0x08090A0BU, 0x04050607U, 0x00010203U};
    constexpr byte_t bytes_five[5] = {0x11, 0x22, 0x33, 0x44, 0x55};
    constexpr uint32_t bytes_five_limbs[2] = {0x22334455U, 0x00000011U};
    constexpr byte_t bytes_ten[10] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x01, 0x02, 0x03, 0x04};
    constexpr uint32_t bytes_ten_limbs[2] = {0x01020304U, 0xCCDDEEFFU};
    constexpr byte_t bytes_ten_out[10] = {0x00, 0x00, 0xCC, 0xDD, 0xEE, 0xFF, 0x01, 0x02, 0x03, 0x04};

    void taint_memory(void* data, const size_t size) {
        if (size != 0) {
            VALGRIND_MAKE_MEM_UNDEFINED(data, size);
        }
    }

    void define_memory(void* data, const size_t size) {
        if (size != 0) {
            VALGRIND_MAKE_MEM_DEFINED(data, size);
        }
    }

    void load_words(uint32_t* destination, const uint32_t* source, const size_t count) {
        for (size_t i = 0; i < count; ++i) {
            destination[i] = source[i];
        }
    }

    void load_bytes(byte_t* destination, const byte_t* source, const size_t count) {
        for (size_t i = 0; i < count; ++i) {
            destination[i] = source[i];
        }
    }

    bool check_words(const uint32_t* actual, const uint32_t* expected, const size_t count, string_view what) {
        for (size_t i = 0; i < count; ++i) {
            if (actual[i] != expected[i]) {
                return check(false, what);
            }
        }
        return true;
    }

    bool check_bytes(const byte_t* actual, const byte_t* expected, const size_t count, string_view what) {
        for (size_t i = 0; i < count; ++i) {
            if (actual[i] != expected[i]) {
                return check(false, what);
            }
        }
        return true;
    }

    volatile uint32_t positive_control_sink = 0;

    bool run_positive_control_branch(const uint32_t seed) {
        volatile uint32_t secret = seed;
        VALGRIND_MAKE_MEM_UNDEFINED(const_cast<uint32_t*>(&secret), sizeof(secret));
        if (secret != 0) {
            positive_control_sink += 1;
        }
        VALGRIND_MAKE_MEM_DEFINED(const_cast<uint32_t*>(&secret), sizeof(secret));
        return true;
    }

    bool run_positive_control_address(const uint32_t seed) {
        volatile uint32_t secret_index = seed & 1U;
        const uint32_t table[4] = {11U, 22U, 33U, 44U};
        VALGRIND_MAKE_MEM_UNDEFINED(const_cast<uint32_t*>(&secret_index), sizeof(secret_index));
        volatile uint32_t value = table[secret_index];
        VALGRIND_MAKE_MEM_DEFINED(const_cast<uint32_t*>(&secret_index), sizeof(secret_index));
        VALGRIND_MAKE_MEM_DEFINED(const_cast<uint32_t*>(&value), sizeof(value));
        return check(value <= 44U, "positive control address value");
    }

    bool run_x25519() {
        const byte_vector private_bytes = hex_bytes(x25519_private_hex);
        const byte_vector peer_bytes = hex_bytes(x25519_peer_hex);
        const byte_vector expected = hex_bytes(x25519_expected_hex);
        x25519_private_key private_key{};
        x25519_public_key peer{};
        for (size_t i = 0; i < 32; ++i) {
            private_key[i] = private_bytes[i];
            peer[i] = peer_bytes[i];
        }
        VALGRIND_MAKE_MEM_UNDEFINED(private_key.data(), private_key.size());
        x25519_public_key shared = x25519::exchange(private_key, peer);
        VALGRIND_MAKE_MEM_DEFINED(shared.data(), shared.size());
        for (size_t i = 0; i < 32; ++i) {
            if (shared[i] != expected[i]) {
                return check(false, "x25519 shared secret mismatch");
            }
        }
        return true;
    }

    bool run_ecdh() {
        const byte_vector der = hex_bytes(ecdh_private_der);
        const byte_vector peer_bytes = hex_bytes(ecdh_peer_point);
        const byte_vector expected = hex_bytes(ecdh_expected);
        const optional<ec_private_key> key = ec_private_key::parse(der.view());
        if (!check(key.has_value(), "ecdh private key parse")) {
            return false;
        }
        const optional<ec_public_key> peer = ec_public_key::parse(ec_curve::secp256r1, peer_bytes.view());
        if (!check(peer.has_value(), "ecdh peer parse")) {
            return false;
        }
        ec_private_key secret = *key;
        taint_bigint(secret.scalar_);
        byte_vector shared = secret.exchange(*peer);
        define_bytes(shared);
        if (!check(shared.size() == expected.size(), "ecdh shared size")) {
            return false;
        }
        for (size_t i = 0; i < shared.size(); ++i) {
            if (shared[i] != expected[i]) {
                return check(false, "ecdh shared secret mismatch");
            }
        }
        return true;
    }

    bool run_ecdsa() {
        const byte_vector der = hex_bytes(ecdh_private_der);
        const byte_vector digest = hex_bytes(digest_hex);
        const optional<ec_private_key> key = ec_private_key::parse(der.view());
        if (!check(key.has_value(), "ecdsa private key parse")) {
            return false;
        }
        const ec_public_key public_key = key->public_key();
        ec_private_key secret = *key;
        taint_bigint(secret.scalar_);
        ecdsa_signature signature = secret.sign(digest.view());
        define_bigint(signature.r);
        define_bigint(signature.s);
        return check(public_key.verify(digest.view(), signature), "ecdsa signature verify");
    }

    void taint_rsa_secrets(rsa_private_key& key) {
        taint_bigint(key.private_exponent_);
        taint_bigint(key.prime1_);
        taint_bigint(key.prime2_);
        taint_bigint(key.exponent1_);
        taint_bigint(key.exponent2_);
        taint_bigint(key.coefficient_);
    }

    optional<rsa_private_key> load_rsa_key() {
        const optional<byte_vector> der = read_der("tests/resource/vectors/rsa/keys/rsa2048a_pkcs8.der");
        if (!der) {
            return none;
        }
        return rsa_private_key::parse(der->view());
    }

    bool run_rsa_pkcs1() {
        const optional<rsa_private_key> parsed = load_rsa_key();
        if (!check(parsed.has_value(), "rsa private key parse")) {
            return false;
        }
        rsa_private_key key = *parsed;
        const rsa_public_key public_key = key.public_key();
        const byte_vector digest = hex_bytes(digest_hex);
        taint_rsa_secrets(key);
        byte_vector signature = key.sign_pkcs1(digest_algorithm::sha256, digest.view());
        define_bytes(signature);
        return check(public_key.verify_pkcs1(digest_algorithm::sha256, digest.view(), signature.view()),
                     "rsa pkcs1 signature verify");
    }

    bool run_rsa_pss() {
        const optional<rsa_private_key> parsed = load_rsa_key();
        if (!check(parsed.has_value(), "rsa private key parse")) {
            return false;
        }
        rsa_private_key key = *parsed;
        const rsa_public_key public_key = key.public_key();
        const byte_vector digest = hex_bytes(digest_hex);
        taint_rsa_secrets(key);
        byte_vector signature = key.sign_pss(digest_algorithm::sha256, digest.view(), 32);
        define_bytes(signature);
        return check(public_key.verify_pss(digest_algorithm::sha256, digest.view(), signature.view(), 32),
                     "rsa pss signature verify");
    }

    bool run_rsa_keygen() {
        const rsa_private_key generated = rsa_private_key::generate(2048);
        if (!check(generated.is_valid(), "rsa keygen result validity")) {
            return false;
        }
        if (!check(!bigint::montgomery_cache_contains(generated.prime1_) &&
                           !bigint::montgomery_cache_contains(generated.prime2_) &&
                           !bigint::montgomery_cache_contains(generated.modulus_),
                   "rsa keygen secret primes entered the public Montgomery cache")) {
            return false;
        }

        const bigint public_exponent(65537);
        const bigint prime1 = generated.prime1_;
        const bigint prime2 = generated.prime2_;
        const bigint prime1_minus_one = prime1.sub(bigint(1));
        const bigint prime2_minus_one = prime2.sub(bigint(1));
        const bigint phi = prime1_minus_one.mul(prime2_minus_one);

        // Exercise the keygen secret-inverse path with secret modulus operands.
        bigint tainted_phi = phi;
        taint_bigint(tainted_phi);
        const optional<bigint> secret_exponent = public_exponent.mod_inverse_secret(tainted_phi, false);
        if (!check(secret_exponent.has_value(), "rsa keygen even inverse")) {
            return false;
        }
        bigint derived_exponent = *secret_exponent;
        define_bigint(derived_exponent);
        if (!check(derived_exponent.compare(generated.private_exponent_) == 0,
                   "rsa keygen even inverse result mismatch")) {
            return false;
        }

        bigint tainted_prime1 = prime1;
        bigint tainted_prime2 = prime2;
        taint_bigint(tainted_prime1);
        taint_bigint(tainted_prime2);
        const optional<bigint> secret_coefficient = tainted_prime2.mod_inverse_secret(tainted_prime1, true);
        if (!check(secret_coefficient.has_value(), "rsa keygen odd inverse")) {
            return false;
        }
        bigint derived_coefficient = *secret_coefficient;
        define_bigint(derived_coefficient);
        if (!check(derived_coefficient.compare(generated.coefficient_) == 0,
                   "rsa keygen odd inverse result mismatch")) {
            return false;
        }

        bigint tainted_exponent = generated.private_exponent_;
        bigint tainted_prime1_order = prime1_minus_one;
        bigint tainted_prime2_order = prime2_minus_one;
        taint_bigint(tainted_exponent);
        taint_bigint(tainted_prime1_order);
        taint_bigint(tainted_prime2_order);
        bigint derived_exponent1 = tainted_exponent.mod_secret(tainted_prime1_order);
        bigint derived_exponent2 = tainted_exponent.mod_secret(tainted_prime2_order);
        define_bigint(derived_exponent1);
        define_bigint(derived_exponent2);
        if (!check(derived_exponent1.compare(generated.exponent1_) == 0 &&
                           derived_exponent2.compare(generated.exponent2_) == 0,
                   "rsa keygen mod_secret result mismatch")) {
            return false;
        }

        // Exercise the secret-modulus arithmetic used by Miller-Rabin with a secret modulus.
        // Keep the expected values independent of the secret modulus so that no public-modulus API
        // receives the generated prime during the reference calculation.
        bigint base(2);
        bigint modulus = prime1;
        const bigint exponent(1);
        taint_bigint(base);
        taint_bigint(modulus);
        const bigint::secret_modulus_context context = bigint::secret_modulus_prepare(modulus);
        bigint derived = base.mod_exp_secret(exponent, context);
        define_bigint(derived);
        if (!check(derived.compare(bigint(2)) == 0, "rsa keygen secret modulus exponent mismatch")) {
            return false;
        }
        bigint secret_product = base.mod_mul_secret(base, context);
        define_bigint(secret_product);
        if (!check(secret_product.compare(bigint(4)) == 0, "rsa keygen secret modulus multiply mismatch")) {
            return false;
        }

        if (!check(!bigint::montgomery_cache_contains(generated.prime1_) &&
                           !bigint::montgomery_cache_contains(generated.prime2_),
                   "rsa keygen secret primes entered the public Montgomery cache after tainted operations")) {
            return false;
        }
        eprintln("rsa_keygen: generated_2048=yes public_cache_clean=yes secret_modulus_exp=yes secret_modulus_mul=yes");
        return true;
    }

    bool run_bigint_mod_exp() {
        const optional<rsa_private_key> parsed = load_rsa_key();
        if (!check(parsed.has_value(), "rsa private key parse for mod_exp")) {
            return false;
        }
        const bigint base(2);
        const bigint modulus = parsed->modulus_;
        const bigint expected = base.mod_exp(parsed->private_exponent_, modulus);
        bigint exponent = parsed->private_exponent_;
        taint_bigint(exponent);
        bigint actual = base.mod_exp(exponent, modulus);
        define_bigint(actual);
        return check(actual.compare(expected) == 0, "bigint mod_exp result mismatch");
    }

    bool run_bigint_modular() {
        const optional<rsa_private_key> parsed = load_rsa_key();
        if (!check(parsed.has_value(), "rsa private key parse for modular")) {
            return false;
        }
        const bigint modulus = parsed->modulus_;
        const bigint prime1 = parsed->prime1_;
        const bigint prime2 = parsed->prime2_;
        const bigint exponent = parsed->private_exponent_;
        const bigint near_modulus = modulus.sub(prime1);

        // Reference values are computed before any secret operand is marked undefined.
        const bigint expected_add = prime1.mod_add(prime2, modulus);
        const bigint expected_add_reverse = prime2.mod_add(prime1, modulus);
        const bigint expected_add_near = near_modulus.mod_add(prime1, modulus);
        const bigint expected_sub = prime1.mod_sub(prime2, modulus);
        const bigint expected_sub_reverse = prime2.mod_sub(prime1, modulus);
        const bigint expected_sub_near = near_modulus.mod_sub(prime1, modulus);
        const bigint expected_mul = prime1.mod_mul(prime2, modulus);
        const bigint expected_mul_near = near_modulus.mod_mul(prime1, modulus);
        const bigint expected_exponent_add = exponent.mod_add(prime1, modulus);
        const bigint expected_exponent_sub = exponent.mod_sub(prime2, modulus);
        const bigint expected_exponent_mul = exponent.mod_mul(prime2, modulus);
        const int expected_compare = prime1.compare(prime2);
        const int expected_compare_reverse = prime2.compare(prime1);
        const int expected_compare_exponent = exponent.compare(prime1);
        const byte_vector expected_fixed_narrow = prime1.to_fixed_bytes(256, true);
        const byte_vector expected_fixed_full = exponent.to_fixed_bytes(256, true);

        bigint secret_prime1 = prime1;
        bigint secret_prime2 = prime2;
        bigint secret_exponent = exponent;
        bigint secret_near_modulus = near_modulus;
        taint_bigint(secret_prime1);
        taint_bigint(secret_prime2);
        taint_bigint(secret_exponent);
        taint_bigint(secret_near_modulus);

        bigint actual_add = secret_prime1.mod_add(secret_prime2, modulus);
        define_bigint(actual_add);
        bigint actual_add_reverse = secret_prime2.mod_add(secret_prime1, modulus);
        define_bigint(actual_add_reverse);
        bigint actual_add_near = secret_near_modulus.mod_add(secret_prime1, modulus);
        define_bigint(actual_add_near);
        bigint actual_sub = secret_prime1.mod_sub(secret_prime2, modulus);
        define_bigint(actual_sub);
        bigint actual_sub_reverse = secret_prime2.mod_sub(secret_prime1, modulus);
        define_bigint(actual_sub_reverse);
        bigint actual_sub_near = secret_near_modulus.mod_sub(secret_prime1, modulus);
        define_bigint(actual_sub_near);
        bigint actual_mul = secret_prime1.mod_mul(secret_prime2, modulus);
        define_bigint(actual_mul);
        bigint actual_mul_near = secret_near_modulus.mod_mul(secret_prime1, modulus);
        define_bigint(actual_mul_near);
        bigint actual_exponent_add = secret_exponent.mod_add(secret_prime1, modulus);
        define_bigint(actual_exponent_add);
        bigint actual_exponent_sub = secret_exponent.mod_sub(secret_prime2, modulus);
        define_bigint(actual_exponent_sub);
        bigint actual_exponent_mul = secret_exponent.mod_mul(secret_prime2, modulus);
        define_bigint(actual_exponent_mul);
        int actual_compare = secret_prime1.compare(secret_prime2);
        define_memory(&actual_compare, sizeof(actual_compare));
        int actual_compare_reverse = secret_prime2.compare(secret_prime1);
        define_memory(&actual_compare_reverse, sizeof(actual_compare_reverse));
        int actual_compare_exponent = secret_exponent.compare(secret_prime1);
        define_memory(&actual_compare_exponent, sizeof(actual_compare_exponent));

        bool ok = true;
        ok = check(actual_add.compare(expected_add) == 0, "bigint mod_add result mismatch") && ok;
        ok = check(actual_add_reverse.compare(expected_add_reverse) == 0, "bigint mod_add reverse result mismatch") &&
             ok;
        ok = check(actual_add_near.compare(expected_add_near) == 0, "bigint mod_add near modulus result mismatch") &&
             ok;
        ok = check(actual_sub.compare(expected_sub) == 0, "bigint mod_sub result mismatch") && ok;
        ok = check(actual_sub_reverse.compare(expected_sub_reverse) == 0, "bigint mod_sub reverse result mismatch") &&
             ok;
        ok = check(actual_sub_near.compare(expected_sub_near) == 0, "bigint mod_sub near modulus result mismatch") &&
             ok;
        ok = check(actual_mul.compare(expected_mul) == 0, "bigint mod_mul result mismatch") && ok;
        ok = check(actual_mul_near.compare(expected_mul_near) == 0, "bigint mod_mul near modulus result mismatch") &&
             ok;
        ok = check(actual_exponent_add.compare(expected_exponent_add) == 0,
                   "bigint exponent mod_add result mismatch") &&
             ok;
        ok = check(actual_exponent_sub.compare(expected_exponent_sub) == 0,
                   "bigint exponent mod_sub result mismatch") &&
             ok;
        ok = check(actual_exponent_mul.compare(expected_exponent_mul) == 0,
                   "bigint exponent mod_mul result mismatch") &&
             ok;
        ok = check(actual_compare == expected_compare, "bigint compare result mismatch") && ok;
        ok = check(actual_compare_reverse == expected_compare_reverse, "bigint compare reverse result mismatch") && ok;
        ok = check(actual_compare_exponent == expected_compare_exponent, "bigint compare exponent result mismatch") &&
             ok;

        byte_vector actual_fixed_narrow = secret_prime1.to_fixed_bytes(256, true);
        define_bytes(actual_fixed_narrow);
        ok = check(actual_fixed_narrow.size() == expected_fixed_narrow.size(), "bigint to_fixed_bytes narrow size") &&
             ok;
        ok = check_bytes(actual_fixed_narrow.data(), expected_fixed_narrow.data(), actual_fixed_narrow.size(),
                         "bigint to_fixed_bytes narrow mismatch") &&
             ok;

        byte_vector actual_fixed_full = secret_exponent.to_fixed_bytes(256, true);
        define_bytes(actual_fixed_full);
        ok = check(actual_fixed_full.size() == expected_fixed_full.size(), "bigint to_fixed_bytes full size") && ok;
        ok = check_bytes(actual_fixed_full.data(), expected_fixed_full.data(), actual_fixed_full.size(),
                         "bigint to_fixed_bytes full mismatch") &&
             ok;

        bigint select_target = prime1;
        bigint select_candidate = prime2;
        taint_bigint(select_target);
        taint_bigint(select_candidate);
        uint32_t select_mask = 0x00000000U;
        taint_memory(&select_mask, sizeof(select_mask));
        select_target.conditional_assign_mask(select_candidate, select_mask);
        define_bigint(select_target);
        ok = check(select_target.compare(prime1) == 0, "bigint conditional_assign_mask zero") && ok;

        select_target = prime1;
        taint_bigint(select_target);
        select_mask = 0xFFFFFFFFU;
        taint_memory(&select_mask, sizeof(select_mask));
        select_target.conditional_assign_mask(select_candidate, select_mask);
        define_bigint(select_target);
        ok = check(select_target.compare(prime2) == 0, "bigint conditional_assign_mask all ones") && ok;

        bigint condition_target = prime1;
        bigint condition_candidate = prime2;
        taint_bigint(condition_target);
        taint_bigint(condition_candidate);
        bool secret_condition = true;
        taint_memory(&secret_condition, sizeof(secret_condition));
        condition_target.conditional_assign(condition_candidate, secret_condition);
        define_bigint(condition_target);
        ok = check(condition_target.compare(prime2) == 0, "bigint conditional_assign true") && ok;

        condition_target = prime1;
        taint_bigint(condition_target);
        secret_condition = false;
        taint_memory(&secret_condition, sizeof(secret_condition));
        condition_target.conditional_assign(condition_candidate, secret_condition);
        define_bigint(condition_target);
        ok = check(condition_target.compare(prime1) == 0, "bigint conditional_assign false") && ok;
        return ok;
    }

    bool initialize_p256_context(inner::ct_mont_context& context) {
        // ct_mont_init is public test scaffolding; it is outside the M1 model scope.
        inner::ct_mont_init(context, p256_modulus, p256_count, 256);
        bool ok = true;
        ok = check(context.count == p256_count, "p256 context count") && ok;
        ok = check(context.bits == 256, "p256 context bits") && ok;
        ok = check(context.n0 == 1U, "p256 context n0") && ok;
        ok = check_words(context.modulus, p256_modulus, p256_count, "p256 context modulus") && ok;
        ok = check_words(context.minus_two, p256_minus_two, p256_count, "p256 context minus_two") && ok;
        ok = check_words(context.r2, p256_r2, p256_count, "p256 context r2") && ok;
        ok = check_words(context.one_mont, p256_one_mont, p256_count, "p256 context one_mont") && ok;
        return ok;
    }

    bool check_reduce_once(const inner::ct_mont_context& context, const uint32_t* value_source,
                           const uint32_t* expected, string_view what) {
        uint32_t value[p256_count];
        uint32_t result[p256_count] = {};
        load_words(value, value_source, p256_count);
        taint_memory(value, sizeof(value));
        inner::ct_reduce_once(result, value, context);
        define_memory(result, sizeof(result));
        return check_words(result, expected, p256_count, what);
    }

    bool check_mod_add(const inner::ct_mont_context& context, const uint32_t* lhs_source, const uint32_t* rhs_source,
                       const uint32_t* expected, string_view what) {
        uint32_t lhs[p256_count];
        uint32_t rhs[p256_count];
        uint32_t result[p256_count] = {};
        load_words(lhs, lhs_source, p256_count);
        load_words(rhs, rhs_source, p256_count);
        taint_memory(lhs, sizeof(lhs));
        taint_memory(rhs, sizeof(rhs));
        inner::ct_mod_add(result, lhs, rhs, context);
        define_memory(result, sizeof(result));
        return check_words(result, expected, p256_count, what);
    }

    bool check_mod_sub(const inner::ct_mont_context& context, const uint32_t* lhs_source, const uint32_t* rhs_source,
                       const uint32_t* expected, string_view what) {
        uint32_t lhs[p256_count];
        uint32_t rhs[p256_count];
        uint32_t result[p256_count] = {};
        load_words(lhs, lhs_source, p256_count);
        load_words(rhs, rhs_source, p256_count);
        taint_memory(lhs, sizeof(lhs));
        taint_memory(rhs, sizeof(rhs));
        inner::ct_mod_sub(result, lhs, rhs, context);
        define_memory(result, sizeof(result));
        return check_words(result, expected, p256_count, what);
    }

    bool check_cond_sub_high(const inner::ct_mont_context& context, const uint32_t* value_source,
                             const uint32_t* expected, string_view what) {
        uint32_t value[p256_high_count];
        uint32_t result[p256_high_count] = {};
        load_words(value, value_source, p256_high_count);
        taint_memory(value, sizeof(value));
        inner::ct_cond_sub_high(result, value, context.modulus, context.count);
        define_memory(result, sizeof(result));
        return check_words(result, expected, p256_high_count, what);
    }

    bool check_mont_mul(const inner::ct_mont_context& context, const uint32_t* lhs_source, const uint32_t* rhs_source,
                        const uint32_t* expected, string_view what) {
        uint32_t lhs[p256_count];
        uint32_t rhs[p256_count];
        uint32_t result[p256_count] = {};
        load_words(lhs, lhs_source, p256_count);
        load_words(rhs, rhs_source, p256_count);
        taint_memory(lhs, sizeof(lhs));
        taint_memory(rhs, sizeof(rhs));
        inner::ct_mont_mul(result, lhs, rhs, context);
        define_memory(result, sizeof(result));
        return check_words(result, expected, p256_count, what);
    }

    bool check_mont_pow(const inner::ct_mont_context& context, const uint32_t* base_source,
                        const uint32_t* exponent_source, const uint32_t* expected, string_view what) {
        uint32_t base[p256_count];
        uint32_t exponent[p256_count];
        uint32_t result[p256_count] = {};
        load_words(base, base_source, p256_count);
        load_words(exponent, exponent_source, p256_count);
        taint_memory(base, sizeof(base));
        taint_memory(exponent, sizeof(exponent));
        inner::ct_mont_pow(result, base, exponent, context);
        define_memory(result, sizeof(result));
        return check_words(result, expected, p256_count, what);
    }

    bool check_mod_exp_normal(const inner::ct_mont_context& context, const uint32_t* base_source,
                              const uint32_t* exponent_source, const uint32_t* expected, string_view what) {
        uint32_t base[p256_count];
        uint32_t exponent[p256_count];
        uint32_t result[p256_count] = {};
        load_words(base, base_source, p256_count);
        load_words(exponent, exponent_source, p256_count);
        taint_memory(base, sizeof(base));
        taint_memory(exponent, sizeof(exponent));
        inner::ct_mod_exp_normal(result, base, exponent, context);
        define_memory(result, sizeof(result));
        return check_words(result, expected, p256_count, what);
    }

    bool check_mod_inverse_prime(const inner::ct_mont_context& context, const uint32_t* value_source,
                                 const uint32_t* expected, string_view what) {
        uint32_t value[p256_count];
        uint32_t result[p256_count] = {};
        load_words(value, value_source, p256_count);
        taint_memory(value, sizeof(value));
        inner::ct_mod_inverse_prime(result, value, context);
        define_memory(result, sizeof(result));
        return check_words(result, expected, p256_count, what);
    }

    bool run_ct_arith_base() {
        bool ok = true;
        {
            uint32_t lhs[4] = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU};
            uint32_t rhs[4] = {0x00000001U, 0x00000000U, 0x00000000U, 0x00000000U};
            uint32_t result[4] = {};
            taint_memory(lhs, sizeof(lhs));
            taint_memory(rhs, sizeof(rhs));
            uint32_t carry = inner::ct_add(result, lhs, rhs, 4);
            define_memory(&carry, sizeof(carry));
            define_memory(result, sizeof(result));
            const uint32_t expected[4] = {};
            ok = check_words(result, expected, 4, "ct_add carry result") && ok;
            ok = check(carry == 1U, "ct_add carry") && ok;
        }
        {
            uint32_t lhs[4] = {0x12345678U, 0x00000000U, 0x00000000U, 0x00000000U};
            uint32_t rhs[4] = {0x87654321U, 0x00000000U, 0x00000000U, 0x00000000U};
            uint32_t result[4] = {};
            taint_memory(lhs, sizeof(lhs));
            taint_memory(rhs, sizeof(rhs));
            uint32_t carry = inner::ct_add(result, lhs, rhs, 4);
            define_memory(&carry, sizeof(carry));
            define_memory(result, sizeof(result));
            const uint32_t expected[4] = {0x99999999U, 0x00000000U, 0x00000000U, 0x00000000U};
            ok = check_words(result, expected, 4, "ct_add result") && ok;
            ok = check(carry == 0U, "ct_add no carry") && ok;
        }
        {
            uint32_t lhs[4] = {};
            uint32_t rhs[4] = {0x00000001U, 0x00000000U, 0x00000000U, 0x00000000U};
            uint32_t result[4] = {};
            taint_memory(lhs, sizeof(lhs));
            taint_memory(rhs, sizeof(rhs));
            uint32_t borrow = inner::ct_sub(result, lhs, rhs, 4);
            define_memory(&borrow, sizeof(borrow));
            define_memory(result, sizeof(result));
            const uint32_t expected[4] = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU};
            ok = check_words(result, expected, 4, "ct_sub borrow result") && ok;
            ok = check(borrow == 1U, "ct_sub borrow") && ok;
        }
        {
            uint32_t lhs[4] = {0x12345678U, 0x00000000U, 0x00000000U, 0x00000000U};
            uint32_t rhs[4] = {0x12345678U, 0x00000000U, 0x00000000U, 0x00000000U};
            uint32_t result[4] = {};
            taint_memory(lhs, sizeof(lhs));
            taint_memory(rhs, sizeof(rhs));
            uint32_t borrow = inner::ct_sub(result, lhs, rhs, 4);
            define_memory(&borrow, sizeof(borrow));
            define_memory(result, sizeof(result));
            const uint32_t expected[4] = {};
            ok = check_words(result, expected, 4, "ct_sub equal result") && ok;
            ok = check(borrow == 0U, "ct_sub no borrow") && ok;
        }
        {
            uint32_t lhs[4] = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU};
            uint32_t rhs[4] = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU};
            uint32_t result[8] = {};
            taint_memory(lhs, sizeof(lhs));
            taint_memory(rhs, sizeof(rhs));
            inner::ct_mul(result, lhs, rhs, 4);
            define_memory(result, sizeof(result));
            const uint32_t expected[8] = {0x00000001U, 0x00000000U, 0x00000000U, 0x00000000U,
                                          0xFFFFFFFEU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU};
            ok = check_words(result, expected, 8, "ct_mul max") && ok;
        }
        {
            uint32_t lhs[4] = {0x00000002U, 0x00000000U, 0x00000000U, 0x00000000U};
            uint32_t rhs[4] = {0x00000003U, 0x00000000U, 0x00000000U, 0x00000000U};
            uint32_t result[8] = {};
            taint_memory(lhs, sizeof(lhs));
            taint_memory(rhs, sizeof(rhs));
            inner::ct_mul(result, lhs, rhs, 4);
            define_memory(result, sizeof(result));
            const uint32_t expected[8] = {0x00000006U};
            ok = check_words(result, expected, 8, "ct_mul small") && ok;
        }
        {
            uint32_t lhs[4] = {0x00000000U, 0x00000000U, 0x00000000U, 0x00000001U};
            uint32_t rhs[4] = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0x00000000U};
            taint_memory(lhs, sizeof(lhs));
            taint_memory(rhs, sizeof(rhs));
            int ordering = inner::ct_compare(lhs, rhs, 4);
            define_memory(&ordering, sizeof(ordering));
            ok = check(ordering == 1, "ct_compare greater") && ok;
        }
        {
            uint32_t lhs[4] = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0x00000000U};
            uint32_t rhs[4] = {0x00000000U, 0x00000000U, 0x00000000U, 0x00000001U};
            taint_memory(lhs, sizeof(lhs));
            taint_memory(rhs, sizeof(rhs));
            int ordering = inner::ct_compare(lhs, rhs, 4);
            define_memory(&ordering, sizeof(ordering));
            ok = check(ordering == -1, "ct_compare less") && ok;
        }
        {
            uint32_t lhs[4] = {0x00000001U, 0x00000002U, 0x00000003U, 0x00000004U};
            uint32_t rhs[4] = {0x00000001U, 0x00000002U, 0x00000003U, 0x00000004U};
            taint_memory(lhs, sizeof(lhs));
            taint_memory(rhs, sizeof(rhs));
            int ordering = inner::ct_compare(lhs, rhs, 4);
            define_memory(&ordering, sizeof(ordering));
            ok = check(ordering == 0, "ct_compare equal") && ok;
        }
        {
            uint32_t value[4] = {};
            taint_memory(value, sizeof(value));
            uint32_t nonzero = inner::ct_nonzero(value, 4);
            define_memory(&nonzero, sizeof(nonzero));
            ok = check(nonzero == 0U, "ct_nonzero zero") && ok;
        }
        {
            uint32_t value[4] = {0x00000000U, 0x00000000U, 0x00000001U, 0x00000000U};
            taint_memory(value, sizeof(value));
            uint32_t nonzero = inner::ct_nonzero(value, 4);
            define_memory(&nonzero, sizeof(nonzero));
            ok = check(nonzero == 1U, "ct_nonzero nonzero") && ok;
        }
        {
            uint32_t lhs[4] = {0xAAAAAAAAU, 0xBBBBBBBBU, 0xCCCCCCCCU, 0xDDDDDDDDU};
            uint32_t rhs[4] = {0x55555555U, 0x66666666U, 0x77777777U, 0x88888888U};
            uint32_t result[4] = {};
            taint_memory(lhs, sizeof(lhs));
            taint_memory(rhs, sizeof(rhs));
            uint32_t mask = 0x00000000U;
            taint_memory(&mask, sizeof(mask));
            inner::ct_select(result, lhs, rhs, mask, 4);
            define_memory(result, sizeof(result));
            const uint32_t expected[4] = {0xAAAAAAAAU, 0xBBBBBBBBU, 0xCCCCCCCCU, 0xDDDDDDDDU};
            ok = check_words(result, expected, 4, "ct_select zero mask") && ok;
            mask = 0xFFFFFFFFU;
            taint_memory(&mask, sizeof(mask));
            inner::ct_select(result, lhs, rhs, mask, 4);
            define_memory(result, sizeof(result));
            const uint32_t expected_ones[4] = {0x55555555U, 0x66666666U, 0x77777777U, 0x88888888U};
            ok = check_words(result, expected_ones, 4, "ct_select all-ones mask") && ok;
            mask = 0x0000FFFFU;
            taint_memory(&mask, sizeof(mask));
            inner::ct_select(result, lhs, rhs, mask, 4);
            define_memory(result, sizeof(result));
            const uint32_t expected_partial[4] = {0xAAAA5555U, 0xBBBB6666U, 0xCCCC7777U, 0xDDDD8888U};
            ok = check_words(result, expected_partial, 4, "ct_select partial mask") && ok;
        }
        {
            uint32_t value[4] = {0x00000001U, 0x80000000U, 0x00000000U, 0x00000001U};
            taint_memory(value, sizeof(value));
            uint32_t mask = inner::ct_bit_mask(value, 0);
            define_memory(&mask, sizeof(mask));
            ok = check(mask == 0xFFFFFFFFU, "ct_bit_mask bit 0") && ok;
            mask = inner::ct_bit_mask(value, 31);
            define_memory(&mask, sizeof(mask));
            ok = check(mask == 0x00000000U, "ct_bit_mask bit 31") && ok;
            mask = inner::ct_bit_mask(value, 32);
            define_memory(&mask, sizeof(mask));
            ok = check(mask == 0x00000000U, "ct_bit_mask bit 32") && ok;
            mask = inner::ct_bit_mask(value, 63);
            define_memory(&mask, sizeof(mask));
            ok = check(mask == 0xFFFFFFFFU, "ct_bit_mask bit 63") && ok;
            mask = inner::ct_bit_mask(value, 96);
            define_memory(&mask, sizeof(mask));
            ok = check(mask == 0xFFFFFFFFU, "ct_bit_mask bit 96") && ok;
            mask = inner::ct_bit_mask(value, 127);
            define_memory(&mask, sizeof(mask));
            ok = check(mask == 0x00000000U, "ct_bit_mask bit 127") && ok;
        }
        {
            ok = check(inner::ct_mask_of(true) == 0xFFFFFFFFU, "ct_mask_of true") && ok;
            ok = check(inner::ct_mask_of(false) == 0x00000000U, "ct_mask_of false") && ok;
        }
        {
            uint32_t target[4] = {0x11111111U, 0x22222222U, 0x33333333U, 0x44444444U};
            inner::ct_zero(target, 4);
            const uint32_t expected[4] = {};
            ok = check_words(target, expected, 4, "ct_zero") && ok;
        }
        {
            uint32_t source[4] = {0x11111111U, 0x22222222U, 0x33333333U, 0x44444444U};
            uint32_t destination[4] = {};
            taint_memory(source, sizeof(source));
            inner::ct_copy(destination, source, 4);
            define_memory(destination, sizeof(destination));
            const uint32_t expected[4] = {0x11111111U, 0x22222222U, 0x33333333U, 0x44444444U};
            ok = check_words(destination, expected, 4, "ct_copy") && ok;
        }
        {
            uint32_t value = 0x00000003U;
            taint_memory(&value, sizeof(value));
            uint32_t inverse = inner::ct_inverse_mod_2_32(value);
            define_memory(&inverse, sizeof(inverse));
            ok = check(inverse == 0xAAAAAAABU, "ct_inverse_mod_2_32 3") && ok;
        }
        {
            uint32_t value = 0x00000001U;
            taint_memory(&value, sizeof(value));
            uint32_t inverse = inner::ct_inverse_mod_2_32(value);
            define_memory(&inverse, sizeof(inverse));
            ok = check(inverse == 0x00000001U, "ct_inverse_mod_2_32 1") && ok;
        }
        {
            uint32_t value = 0xFFFFFFFFU;
            taint_memory(&value, sizeof(value));
            uint32_t inverse = inner::ct_inverse_mod_2_32(value);
            define_memory(&inverse, sizeof(inverse));
            ok = check(inverse == 0xFFFFFFFFU, "ct_inverse_mod_2_32 max") && ok;
        }
        return ok;
    }

    bool run_ct_arith_mod() {
        inner::ct_mont_context context;
        if (!initialize_p256_context(context)) {
            return false;
        }
        bool ok = true;
        ok = check_reduce_once(context, p256_modulus, p256_zero, "ct_reduce_once p") && ok;
        ok = check_reduce_once(context, p256_p_plus_7, p256_seven, "ct_reduce_once p+7") && ok;
        ok = check_reduce_once(context, p256_max, p256_max_reduced, "ct_reduce_once max") && ok;
        ok = check_reduce_once(context, p256_p_minus_1, p256_p_minus_1, "ct_reduce_once p-1") && ok;
        ok = check_mod_add(context, p256_p_minus_1, p256_two, p256_one, "ct_mod_add p-1 plus 2") && ok;
        ok = check_mod_add(context, p256_p_minus_1, p256_p_minus_1, p256_minus_two, "ct_mod_add p-1 plus p-1") && ok;
        ok = check_mod_add(context, p256_one, p256_two, p256_three, "ct_mod_add 1 plus 2") && ok;
        ok = check_mod_add(context, p256_p_minus_1, p256_one, p256_zero, "ct_mod_add p-1 plus 1") && ok;
        ok = check_mod_sub(context, p256_one, p256_two, p256_p_minus_1, "ct_mod_sub 1 minus 2") && ok;
        ok = check_mod_sub(context, p256_zero, p256_p_minus_1, p256_one, "ct_mod_sub 0 minus p-1") && ok;
        ok = check_mod_sub(context, p256_p_minus_1, p256_zero, p256_p_minus_1, "ct_mod_sub p-1 minus 0") && ok;
        ok = check_mod_sub(context, p256_five, p256_three, p256_two, "ct_mod_sub 5 minus 3") && ok;
        ok = check_cond_sub_high(context, p256_p_minus_1_high, p256_p_minus_1_high, "ct_cond_sub_high p-1") && ok;
        ok = check_cond_sub_high(context, p256_p_high, p256_zero_high, "ct_cond_sub_high p") && ok;
        ok = check_cond_sub_high(context, p256_p_plus_7_high, p256_seven_high, "ct_cond_sub_high p+7") && ok;
        ok = check_cond_sub_high(context, p256_r_plus_p_minus_1, p256_r_minus_1, "ct_cond_sub_high r plus p-1") && ok;
        ok = check_cond_sub_high(context, p256_r, p256_r_minus_p, "ct_cond_sub_high r") && ok;
        return ok;
    }

    bool run_ct_arith_mont() {
        inner::ct_mont_context context;
        if (!initialize_p256_context(context)) {
            return false;
        }
        bool ok = true;
        ok = check_mont_mul(context, p256_mont_2, p256_mont_3, p256_mont_6, "ct_mont_mul mont(2) mont(3)") && ok;
        ok = check_mont_mul(context, p256_mont_p_minus_1, p256_mont_p_minus_1, p256_one_mont,
                            "ct_mont_mul mont(p-1) squared") &&
             ok;
        ok = check_mont_pow(context, p256_mont_2, p256_five, p256_mont_32, "ct_mont_pow exponent 5") && ok;
        ok = check_mont_pow(context, p256_mont_2, p256_exponent_high, p256_mont_high, "ct_mont_pow high exponent") &&
             ok;
        ok = check_mont_pow(context, p256_mont_2, p256_zero, p256_one_mont, "ct_mont_pow exponent 0") && ok;
        ok = check_mod_exp_normal(context, p256_two, p256_five, p256_thirty_two, "ct_mod_exp_normal 2^5") && ok;
        ok = check_mod_exp_normal(context, p256_p_minus_1, p256_two, p256_one, "ct_mod_exp_normal (p-1)^2") && ok;
        ok = check_mod_exp_normal(context, p256_five, p256_zero, p256_one, "ct_mod_exp_normal 5^0") && ok;
        ok = check_mod_exp_normal(context, p256_two, p256_exponent_high, p256_normal_high,
                                  "ct_mod_exp_normal high exponent") &&
             ok;
        ok = check_mod_exp_normal(context, p256_zero, p256_five, p256_zero, "ct_mod_exp_normal 0^5") && ok;
        ok = check_mod_inverse_prime(context, p256_two, p256_inv2, "ct_mod_inverse_prime 2") && ok;
        ok = check_mod_inverse_prime(context, p256_three, p256_inv3, "ct_mod_inverse_prime 3") && ok;
        ok = check_mod_inverse_prime(context, p256_one, p256_one, "ct_mod_inverse_prime 1") && ok;
        ok = check_mod_inverse_prime(context, p256_p_minus_1, p256_p_minus_1, "ct_mod_inverse_prime p-1") && ok;
        ok = check_mod_inverse_prime(context, p256_zero, p256_zero, "ct_mod_inverse_prime 0") && ok;
        return ok;
    }

    bool run_ct_arith_bytes() {
        bool ok = true;
        {
            byte_t input[32];
            uint32_t result[p256_count] = {};
            load_bytes(input, bytes_sequence, 32);
            taint_memory(input, sizeof(input));
            inner::ct_from_bytes(result, p256_count, input, 32);
            define_memory(result, sizeof(result));
            ok = check_words(result, bytes_sequence_limbs, p256_count, "ct_from_bytes 32 bytes") && ok;
        }
        {
            byte_t input[5];
            uint32_t result[2] = {};
            load_bytes(input, bytes_five, 5);
            taint_memory(input, sizeof(input));
            inner::ct_from_bytes(result, 2, input, 5);
            define_memory(result, sizeof(result));
            ok = check_words(result, bytes_five_limbs, 2, "ct_from_bytes 5 bytes") && ok;
        }
        {
            byte_t input[10];
            uint32_t result[2] = {};
            load_bytes(input, bytes_ten, 10);
            taint_memory(input, sizeof(input));
            inner::ct_from_bytes(result, 2, input, 10);
            define_memory(result, sizeof(result));
            ok = check_words(result, bytes_ten_limbs, 2, "ct_from_bytes 10 bytes truncation") && ok;
        }
        {
            uint32_t value[p256_count];
            byte_t output[32] = {};
            load_words(value, bytes_sequence_limbs, p256_count);
            taint_memory(value, sizeof(value));
            inner::ct_to_bytes(output, 32, value, p256_count);
            define_memory(output, sizeof(output));
            ok = check_bytes(output, bytes_sequence, 32, "ct_to_bytes 32 bytes") && ok;
        }
        {
            uint32_t value[2];
            byte_t output[5] = {};
            load_words(value, bytes_five_limbs, 2);
            taint_memory(value, sizeof(value));
            inner::ct_to_bytes(output, 5, value, 2);
            define_memory(output, sizeof(output));
            ok = check_bytes(output, bytes_five, 5, "ct_to_bytes 5 bytes") && ok;
        }
        {
            uint32_t value[2];
            byte_t output[10] = {};
            load_words(value, bytes_ten_limbs, 2);
            taint_memory(value, sizeof(value));
            inner::ct_to_bytes(output, 10, value, 2);
            define_memory(output, sizeof(output));
            ok = check_bytes(output, bytes_ten_out, 10, "ct_to_bytes 10 bytes padding") && ok;
        }
        return ok;
    }
} // namespace


int main(const int argc, char** argv) {
    if (argc != 2) {
        eprintln("usage: {} <x25519|ecdh|ecdsa|rsa_keygen|bigint_mod_exp|bigint_modular|rsa_pkcs1|rsa_pss|"
                 "ct_arith_base|ct_arith_mod|ct_arith_mont|ct_arith_bytes|"
                 "positive_control_branch|positive_control_address>",
                 argv[0]);
        return 2;
    }
    if (!RUNNING_ON_VALGRIND) {
        eprintln("ctgrind: must run under Valgrind (use run_ctgrind.sh)");
        return 125;
    }
    eprintln("ctgrind: running under Valgrind");
    bool ok = false;
    if (string_compare(argv[1], "x25519") == 0) {
        ok = run_x25519();
    } else if (string_compare(argv[1], "ecdh") == 0) {
        ok = run_ecdh();
    } else if (string_compare(argv[1], "ecdsa") == 0) {
        ok = run_ecdsa();
    } else if (string_compare(argv[1], "rsa_keygen") == 0) {
        ok = run_rsa_keygen();
    } else if (string_compare(argv[1], "positive_control_branch") == 0) {
        ok = run_positive_control_branch(static_cast<uint32_t>(argc));
    } else if (string_compare(argv[1], "positive_control_address") == 0) {
        ok = run_positive_control_address(static_cast<uint32_t>(argc));
    } else if (string_compare(argv[1], "bigint_mod_exp") == 0) {
        ok = run_bigint_mod_exp();
    } else if (string_compare(argv[1], "bigint_modular") == 0) {
        ok = run_bigint_modular();
    } else if (string_compare(argv[1], "rsa_pkcs1") == 0) {
        ok = run_rsa_pkcs1();
    } else if (string_compare(argv[1], "rsa_pss") == 0) {
        ok = run_rsa_pss();
    } else if (string_compare(argv[1], "ct_arith_base") == 0) {
        ok = run_ct_arith_base();
    } else if (string_compare(argv[1], "ct_arith_mod") == 0) {
        ok = run_ct_arith_mod();
    } else if (string_compare(argv[1], "ct_arith_mont") == 0) {
        ok = run_ct_arith_mont();
    } else if (string_compare(argv[1], "ct_arith_bytes") == 0) {
        ok = run_ct_arith_bytes();
    } else {
        eprintln("unknown mode: {}", argv[1]);
        return 2;
    }
    return ok ? 0 : 1;
}
