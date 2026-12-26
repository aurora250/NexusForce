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
} // namespace


int main(const int argc, char** argv) {
    if (argc != 2) {
        eprintln("usage: {} <x25519|ecdh|ecdsa|bigint_mod_exp|rsa_pkcs1|rsa_pss>", argv[0]);
        return 2;
    }
    if (RUNNING_ON_VALGRIND) {
        eprintln("ctgrind: running under Valgrind");
    }
    bool ok = false;
    if (string_compare(argv[1], "x25519") == 0) {
        ok = run_x25519();
    } else if (string_compare(argv[1], "ecdh") == 0) {
        ok = run_ecdh();
    } else if (string_compare(argv[1], "ecdsa") == 0) {
        ok = run_ecdsa();
    } else if (string_compare(argv[1], "bigint_mod_exp") == 0) {
        ok = run_bigint_mod_exp();
    } else if (string_compare(argv[1], "rsa_pkcs1") == 0) {
        ok = run_rsa_pkcs1();
    } else if (string_compare(argv[1], "rsa_pss") == 0) {
        ok = run_rsa_pss();
    } else {
        eprintln("unknown mode: {}", argv[1]);
        return 2;
    }
    return ok ? 0 : 1;
}
