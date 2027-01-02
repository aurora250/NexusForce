#include <NeForce/core/crypto/rsa.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include "crypto_internal.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t min_verify_bits = 1024;
    constexpr size_t min_sign_bits = 2048;
    constexpr size_t max_modulus_bits = 8192;
    constexpr size_t primality_rounds = 64;

    const byte_t rsa_oid_value[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01};

    const byte_t digest_info_prefix_sha1[] = {0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2B, 0x0E,
                                              0x03, 0x02, 0x1A, 0x05, 0x00, 0x04, 0x14};
    const byte_t digest_info_prefix_sha256[] = {0x30, 0x31, 0x30, 0x0D, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
                                                0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20};
    const byte_t digest_info_prefix_sha384[] = {0x30, 0x41, 0x30, 0x0D, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
                                                0x65, 0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30};
    const byte_t digest_info_prefix_sha512[] = {0x30, 0x51, 0x30, 0x0D, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
                                                0x65, 0x03, 0x04, 0x02, 0x03, 0x05, 0x00, 0x04, 0x40};

    const_byte_view digest_info_prefix(const digest_algorithm algorithm) noexcept {
        switch (algorithm) {
            case digest_algorithm::sha1:
                return {digest_info_prefix_sha1, sizeof(digest_info_prefix_sha1)};
            case digest_algorithm::sha256:
                return {digest_info_prefix_sha256, sizeof(digest_info_prefix_sha256)};
            case digest_algorithm::sha384:
                return {digest_info_prefix_sha384, sizeof(digest_info_prefix_sha384)};
            case digest_algorithm::sha512:
                return {digest_info_prefix_sha512, sizeof(digest_info_prefix_sha512)};
            default:
                return {};
        }
    }

    bool read_integer(const asn1_element& element, bigint& value) {
        if (element.tag != asn1_tag::integer) {
            return false;
        }
        const_byte_view bytes = element.value;
        if (bytes.empty()) {
            return false;
        }
        if ((bytes[0] & 0x80U) != 0) {
            return false;
        }
        if (bytes.size() > 1 && bytes[0] == 0x00U) {
            if ((bytes[1] & 0x80U) == 0) {
                return false;
            }
            bytes = bytes.view(1);
        }
        if (bytes.size() > 2048) {
            return false;
        }
        value = bigint::from_bytes(bytes);
        return true;
    }

    bool is_rsa_algorithm_identifier(const const_byte_view content) {
        der_reader reader(content);
        asn1_element identifier;
        if (!reader.next(identifier) || identifier.tag != asn1_tag::oid) {
            return false;
        }
        if (!constant_time_equal(identifier.value, const_byte_view(rsa_oid_value, sizeof(rsa_oid_value)))) {
            return false;
        }
        if (!reader.empty()) {
            asn1_element parameters;
            if (!reader.next(parameters) || !reader.empty()) {
                return false;
            }
            if (parameters.tag != asn1_tag::null_value || !parameters.value.empty()) {
                return false;
            }
        }
        return true;
    }

    struct public_components {
        bigint modulus;
        bigint exponent;
    };

    struct private_components {
        bigint modulus;
        bigint exponent;
        bigint private_exponent;
        bigint prime1;
        bigint prime2;
        bigint exponent1;
        bigint exponent2;
        bigint coefficient;
        bool has_crt = false;
    };

    bool parse_pkcs1_public_body(const const_byte_view content, public_components& out) {
        der_reader reader(content);
        asn1_element modulus_element;
        asn1_element exponent_element;
        if (!reader.next(modulus_element) || !read_integer(modulus_element, out.modulus)) {
            return false;
        }
        if (!reader.next(exponent_element) || !reader.empty()) {
            return false;
        }
        return read_integer(exponent_element, out.exponent);
    }

    bool parse_spki_body(const const_byte_view content, public_components& out) {
        der_reader reader(content);
        asn1_element algorithm;
        if (!reader.next(algorithm) || algorithm.tag != asn1_tag::sequence) {
            return false;
        }
        if (!is_rsa_algorithm_identifier(algorithm.value)) {
            return false;
        }
        asn1_element bit_string;
        if (!reader.next(bit_string) || !reader.empty()) {
            return false;
        }
        if (bit_string.tag != asn1_tag::bit_string) {
            return false;
        }
        if (bit_string.value.size() < 2 || bit_string.value[0] != 0x00U) {
            return false;
        }
        const const_byte_view inner = bit_string.value.view(1);
        der_reader inner_reader(inner);
        asn1_element sequence;
        if (!inner_reader.next(sequence) || !inner_reader.empty() || sequence.tag != asn1_tag::sequence) {
            return false;
        }
        return parse_pkcs1_public_body(sequence.value, out);
    }

    bool parse_public_der(const const_byte_view der, public_components& out) {
        der_reader reader(der);
        asn1_element outer;
        if (!reader.next(outer) || !reader.empty() || outer.tag != asn1_tag::sequence) {
            return false;
        }
        der_reader body(outer.value);
        asn1_element first;
        if (!body.next(first)) {
            return false;
        }
        if (first.tag == asn1_tag::sequence) {
            return parse_spki_body(outer.value, out);
        }
        if (first.tag != asn1_tag::integer) {
            return false;
        }
        return parse_pkcs1_public_body(outer.value, out);
    }

    bool parse_pkcs1_private_body(der_reader& reader, const asn1_element& modulus_element, private_components& out) {
        if (!read_integer(modulus_element, out.modulus)) {
            return false;
        }
        asn1_element element;
        if (!reader.next(element) || !read_integer(element, out.exponent)) {
            return false;
        }
        if (!reader.next(element) || !read_integer(element, out.private_exponent)) {
            return false;
        }
        if (!reader.next(element) || !read_integer(element, out.prime1)) {
            return false;
        }
        if (!reader.next(element) || !read_integer(element, out.prime2)) {
            return false;
        }
        if (!reader.next(element) || !read_integer(element, out.exponent1)) {
            return false;
        }
        if (!reader.next(element) || !read_integer(element, out.exponent2)) {
            return false;
        }
        if (!reader.next(element) || !read_integer(element, out.coefficient)) {
            return false;
        }
        if (!reader.empty()) {
            return false;
        }
        out.has_crt = !out.prime1.is_zero() && !out.prime2.is_zero() && !out.exponent1.is_zero() &&
                      !out.exponent2.is_zero() && !out.coefficient.is_zero();
        return true;
    }

    bool parse_pkcs1_private_content(const const_byte_view content, private_components& out) {
        der_reader reader(content);
        asn1_element outer;
        if (!reader.next(outer) || !reader.empty() || outer.tag != asn1_tag::sequence) {
            return false;
        }
        der_reader body(outer.value);
        asn1_element version_element;
        if (!body.next(version_element) || version_element.tag != asn1_tag::integer) {
            return false;
        }
        bigint version;
        if (!read_integer(version_element, version) || !version.is_zero()) {
            return false;
        }
        asn1_element modulus_element;
        if (!body.next(modulus_element) || modulus_element.tag != asn1_tag::integer) {
            return false;
        }
        return parse_pkcs1_private_body(body, modulus_element, out);
    }

    bool parse_private_der(const const_byte_view der, private_components& out) {
        der_reader reader(der);
        asn1_element outer;
        if (!reader.next(outer) || !reader.empty() || outer.tag != asn1_tag::sequence) {
            return false;
        }
        der_reader body(outer.value);
        asn1_element version_element;
        if (!body.next(version_element) || version_element.tag != asn1_tag::integer) {
            return false;
        }
        bigint version;
        if (!read_integer(version_element, version) || !version.is_zero()) {
            return false;
        }
        asn1_element next_element;
        if (!body.next(next_element)) {
            return false;
        }
        if (next_element.tag == asn1_tag::integer) {
            return parse_pkcs1_private_body(body, next_element, out);
        }
        if (next_element.tag == asn1_tag::sequence) {
            if (!is_rsa_algorithm_identifier(next_element.value)) {
                return false;
            }
            asn1_element octets;
            if (!body.next(octets) || !body.empty()) {
                return false;
            }
            if (octets.tag != asn1_tag::octet_string) {
                return false;
            }
            return parse_pkcs1_private_content(octets.value, out);
        }
        return false;
    }

    bool is_modulus_valid(const bigint& modulus, const bigint& exponent) noexcept {
        if (modulus.is_zero() || !modulus.is_odd()) {
            return false;
        }
        const size_t exponent_bits = exponent.bit_length();
        if (!exponent.is_odd() || exponent_bits < 2 || exponent_bits > 33) {
            return false;
        }
        const size_t bits = modulus.bit_length();
        return bits >= min_verify_bits && bits <= max_modulus_bits;
    }

    bool is_private_key_valid(const bigint& modulus, const bigint& exponent, const bigint& private_exponent,
                              const bigint& prime1, const bigint& prime2, const bigint& exponent1,
                              const bigint& exponent2, const bigint& coefficient, const bool has_crt) noexcept {
        if (!is_modulus_valid(modulus, exponent)) {
            return false;
        }
        if (private_exponent.is_zero()) {
            return false;
        }
        if (has_crt) {
            return !prime1.is_zero() && !prime2.is_zero() && !exponent1.is_zero() && !exponent2.is_zero() &&
                   !coefficient.is_zero();
        }
        return true;
    }

    bool build_digest_info(const digest_algorithm algorithm, const const_byte_view digest, byte_vector& output) {
        const size_t expected = digest_size(algorithm);
        if (expected == 0 || digest.size() != expected) {
            return false;
        }
        const const_byte_view prefix = digest_info_prefix(algorithm);
        if (prefix.empty()) {
            return false;
        }
        output.clear();
        output.reserve(prefix.size() + digest.size());
        for (size_t i = 0; i < prefix.size(); ++i) {
            output.push_back(prefix[i]);
        }
        for (size_t i = 0; i < digest.size(); ++i) {
            output.push_back(digest[i]);
        }
        return true;
    }

    bool parse_digest_info(const digest_algorithm algorithm, const const_byte_view data,
                           const const_byte_view expected_digest) {
        if (digest_size(algorithm) == 0 || expected_digest.size() != digest_size(algorithm)) {
            return false;
        }
        der_reader reader(data);
        asn1_element sequence;
        if (!reader.next(sequence) || sequence.tag != asn1_tag::sequence || !reader.enter(sequence)) {
            return false;
        }
        asn1_element identifier;
        if (!reader.next(identifier) || identifier.tag != asn1_tag::sequence) {
            return false;
        }
        digest_algorithm parsed{};
        if (!inner::parse_digest_algorithm_identifier(identifier.raw, parsed) || parsed != algorithm) {
            return false;
        }
        asn1_element digest_octets;
        if (!reader.next(digest_octets) || digest_octets.tag != asn1_tag::octet_string ||
            digest_octets.value.size() != expected_digest.size() ||
            !constant_time_equal(digest_octets.value, expected_digest) || !reader.empty()) {
            return false;
        }
        return reader.leave() && reader.empty();
    }

    byte_vector mgf1(const digest_algorithm algorithm, const const_byte_view seed, const size_t length) {
        if (digest_size(algorithm) == 0) {
            return {};
        }
        byte_vector output;
        output.reserve(length);
        byte_vector input;
        input.reserve(seed.size() + 4);
        for (uint32_t counter = 0; output.size() < length; ++counter) {
            input.clear();
            for (size_t i = 0; i < seed.size(); ++i) {
                input.push_back(seed[i]);
            }
            input.push_back(static_cast<byte_t>((counter >> 24) & 0xFFU));
            input.push_back(static_cast<byte_t>((counter >> 16) & 0xFFU));
            input.push_back(static_cast<byte_t>((counter >> 8) & 0xFFU));
            input.push_back(static_cast<byte_t>(counter & 0xFFU));
            const byte_vector block = inner::hash_digest(algorithm, input.view());
            if (block.empty()) {
                return {};
            }
            const size_t remaining = length - output.size();
            const size_t take = block.size() < remaining ? block.size() : remaining;
            for (size_t i = 0; i < take; ++i) {
                output.push_back(block[i]);
            }
        }
        return output;
    }

    void fill_random(byte_vector& buffer) {
        size_t offset = 0;
        while (offset < buffer.size()) {
            uint64_t word = secret::next_uint64();
            for (size_t i = 0; i < 8 && offset < buffer.size(); ++i) {
                buffer[offset] = static_cast<byte_t>(word & 0xFFU);
                ++offset;
                word >>= 8;
            }
        }
    }

    byte_vector random_bytes(const size_t length) {
        byte_vector buffer(length);
        fill_random(buffer);
        return buffer;
    }

    bigint random_below(const bigint& bound) {
        const size_t bits = bound.bit_length();
        if (bits == 0) {
            return bigint();
        }
        const size_t bytes = (bits + 7) / 8;
        const size_t excess = bytes * 8 - bits;
        for (;;) {
            byte_vector buffer(bytes);
            const inner::scrub_guard buffer_guard(buffer.data(), buffer.size());
            fill_random(buffer);
            if (excess != 0) {
                buffer[0] = static_cast<byte_t>(buffer[0] & (0xFFU >> excess));
            }
            bigint candidate = bigint::from_bytes(buffer.view());
            if (candidate.compare(bound) < 0) {
                return candidate;
            }
        }
    }

    // 64-bit odd multiplier with the top bit forced, so the blinded CRT exponents have a stable and public bit length;
    // the value itself is fresh for every private operation.
    bigint random_blinding_multiplier() {
        byte_vector buffer(8);
        const inner::scrub_guard buffer_guard(buffer.data(), buffer.size());
        fill_random(buffer);
        buffer[0] = static_cast<byte_t>(buffer[0] | 0x80U);
        buffer[7] = static_cast<byte_t>(buffer[7] | 0x01U);
        return bigint::from_bytes(buffer.view());
    }

    void generate_blinding_factors(const bigint& modulus, bigint& factor, bigint& inverse) {
        for (;;) {
            const bigint candidate = random_below(modulus);
            if (candidate.compare(bigint(2)) < 0) {
                continue;
            }
            const optional<bigint> candidate_inverse = candidate.mod_inverse(modulus);
            if (!candidate_inverse.has_value()) {
                continue;
            }
            factor = candidate;
            inverse = *candidate_inverse;
            return;
        }
    }

    constexpr uint32_t small_primes[] = {
            3,   5,   7,   11,  13,  17,  19,  23,  29,  31,  37,  41,  43,  47,  53,  59,  61,  67,  71,  73,  79,
            83,  89,  97,  101, 103, 107, 109, 113, 127, 131, 137, 139, 149, 151, 157, 163, 167, 173, 179, 181, 191,
            193, 197, 199, 211, 223, 227, 229, 233, 239, 241, 251, 257, 263, 269, 271, 277, 281, 283, 293, 307, 311,
            313, 317, 331, 337, 347, 349, 353, 359, 367, 373, 379, 383, 389, 397, 401, 409, 419, 421, 431, 433, 439,
            443, 449, 457, 461, 463, 467, 479, 487, 491, 499, 503, 509, 521, 523, 541, 547, 557, 563, 569, 571, 577,
            587, 593, 599, 601, 607, 613, 617, 619, 631, 641, 643, 647, 653, 659, 661, 673, 677, 683, 691, 701, 709,
            719, 727, 733, 739, 743, 751, 757, 761, 769, 773, 787, 797, 809, 811, 821, 823, 827, 829, 839, 853, 857,
            859, 863, 877, 881, 883, 887, 907, 911, 919, 929, 937, 941, 947, 953, 967, 971, 977, 983, 991, 997};

    bool has_small_prime_factor(const const_byte_view candidate) {
        for (size_t index = 0; index < sizeof(small_primes) / sizeof(small_primes[0]); ++index) {
            const uint32_t prime = small_primes[index];
            uint32_t remainder = 0;
            for (size_t i = 0; i < candidate.size(); ++i) {
                remainder = (remainder * 256U + candidate[i]) % prime;
            }
            if (remainder == 0) {
                return true;
            }
        }
        return false;
    }

    bigint generate_prime(const size_t bits, const bigint& public_exponent) {
        const size_t bytes = (bits + 7) / 8;
        const size_t significant = bits - (bytes - 1) * 8;
        const size_t excess = bytes * 8 - bits;
        const bigint one(1);
        for (;;) {
            byte_vector candidate(bytes);
            const inner::scrub_guard candidate_guard(candidate.data(), candidate.size());
            fill_random(candidate);
            if (excess != 0) {
                candidate[0] = static_cast<byte_t>(candidate[0] & (0xFFU >> excess));
            }
            if (significant >= 2) {
                candidate[0] = static_cast<byte_t>(candidate[0] | (0x03U << (significant - 2)));
            } else {
                candidate[0] = static_cast<byte_t>(candidate[0] | (0x01U << (significant - 1)));
            }
            candidate[bytes - 1] = static_cast<byte_t>(candidate[bytes - 1] | 0x01U);
            if (has_small_prime_factor(candidate.view())) {
                continue;
            }
            const bigint value = bigint::from_bytes(candidate.view());
            if (value.sub(one).mod(public_exponent).is_zero()) {
                continue;
            }
            if (!rsa_keygen_access::is_probable_prime(value, primality_rounds)) {
                continue;
            }
            return value;
        }
    }
} // namespace


bool rsa_keygen_access::is_probable_prime(const bigint& candidate, const size_t rounds) {
    if (candidate.compare(bigint(3)) < 0 || !candidate.is_odd()) {
        return false;
    }
    const bigint one(1);
    const bigint two(2);
    const bigint three(3);
    if (candidate.compare(three) == 0) {
        return true;
    }
    const bigint candidate_minus_one = candidate.sub(one);
    bigint odd_part = candidate_minus_one;
    size_t power = 0;
    while (!odd_part.is_odd()) {
        odd_part = odd_part.shr(1);
        ++power;
    }
    const bigint upper = candidate_minus_one.sub(two);
    const bigint::secret_modulus_context context = bigint::secret_modulus_prepare(candidate);
    for (size_t round = 0; round < rounds; ++round) {
        const bigint base = random_below(upper).add(two);
        bigint value = base.mod_exp_secret(odd_part, context);
        if (value.compare(one) == 0 || value.compare(candidate_minus_one) == 0) {
            continue;
        }
        bool composite = true;
        for (size_t i = 1; i < power; ++i) {
            value = value.mod_mul_secret(value, context);
            if (value.compare(candidate_minus_one) == 0) {
                composite = false;
                break;
            }
            if (value.compare(one) == 0) {
                break;
            }
        }
        if (composite) {
            return false;
        }
    }
    return true;
}

optional<bigint> rsa_keygen_access::mod_inverse_secret(const bigint& value, const bigint& modulus,
                                                       const bool modulus_is_odd) {
    return value.mod_inverse_secret(modulus, modulus_is_odd);
}

bigint rsa_keygen_access::mod_secret(const bigint& value, const bigint& modulus) { return value.mod_secret(modulus); }

rsa_public_key::rsa_public_key() noexcept :
bit_length_(0),
modulus_size_(0) {}

rsa_public_key::rsa_public_key(bigint modulus, bigint exponent) noexcept :
modulus_(move(modulus)),
exponent_(move(exponent)),
bit_length_(modulus_.bit_length()),
modulus_size_((modulus_.bit_length() + 7) / 8) {}

optional<rsa_public_key> rsa_public_key::parse(const const_byte_view der) {
    try {
        public_components components;
        if (!parse_public_der(der, components)) {
            return none;
        }
        if (!is_modulus_valid(components.modulus, components.exponent)) {
            return none;
        }
        return rsa_public_key(move(components.modulus), move(components.exponent));
    } catch (...) {
        return none;
    }
}

bool rsa_public_key::is_valid() const noexcept { return is_modulus_valid(modulus_, exponent_); }

size_t rsa_public_key::bit_length() const noexcept { return bit_length_; }

size_t rsa_public_key::modulus_size() const noexcept { return modulus_size_; }

bool rsa_public_key::verify_pkcs1(const digest_algorithm algorithm, const const_byte_view digest,
                                  const const_byte_view signature) const {
    try {
        if (!is_valid()) {
            return false;
        }
        const size_t modulus_bytes = modulus_size_;
        if (signature.size() != modulus_bytes || modulus_bytes < 11) {
            return false;
        }
        const bigint signature_value = bigint::from_bytes(signature);
        if (signature_value.compare(modulus_) >= 0) {
            return false;
        }
        const bigint message = signature_value.mod_exp_public(exponent_, modulus_);
        const byte_vector encoded = message.to_fixed_bytes(modulus_bytes);
        if (encoded.size() < 11 || encoded[0] != 0x00 || encoded[1] != 0x01) {
            return false;
        }
        size_t separator = 2;
        while (separator < encoded.size() && encoded[separator] == 0xFF) {
            ++separator;
        }
        if (separator < 10 || separator >= encoded.size() || encoded[separator] != 0x00) {
            return false;
        }
        const const_byte_view digest_info(encoded.data() + separator + 1, encoded.size() - separator - 1);
        return parse_digest_info(algorithm, digest_info, digest);
    } catch (...) {
        return false;
    }
}

bool rsa_public_key::verify_pss(const digest_algorithm algorithm, const const_byte_view digest,
                                const const_byte_view signature, const size_t salt_length) const noexcept {
    return verify_pss(algorithm, algorithm, digest, signature, salt_length);
}

bool rsa_public_key::verify_pss(const digest_algorithm algorithm, const digest_algorithm mgf_algorithm,
                                const const_byte_view digest, const const_byte_view signature,
                                const size_t salt_length) const noexcept {
    try {
        if (!is_valid()) {
            return false;
        }
        const size_t hash_length = digest_size(algorithm);
        const size_t mgf_hash_length = digest_size(mgf_algorithm);
        if (hash_length == 0 || mgf_hash_length == 0 || digest.size() != hash_length) {
            return false;
        }
        const size_t modulus_bytes = modulus_size_;
        if (signature.size() != modulus_bytes) {
            return false;
        }
        const size_t encoded_bits = bit_length_ - 1;
        const size_t encoded_length = (encoded_bits + 7) / 8;
        if (salt_length > encoded_length || encoded_length - salt_length < hash_length + 2) {
            return false;
        }
        const bigint signature_value = bigint::from_bytes(signature);
        if (signature_value.compare(modulus_) >= 0) {
            return false;
        }
        const bigint message = signature_value.mod_exp_public(exponent_, modulus_);
        if (message.bit_length() > encoded_bits) {
            return false;
        }
        const byte_vector encoded = message.to_fixed_bytes(encoded_length);
        const size_t db_length = encoded_length - hash_length - 1;
        const const_byte_view masked_db(encoded.data(), db_length);
        const const_byte_view encoded_hash(encoded.data() + db_length, hash_length);
        const size_t unused_bits = encoded_length * 8 - encoded_bits;
        uint8_t inconsistent = 0;
        if (encoded[encoded_length - 1] != 0xBC) {
            inconsistent = 1;
        }
        if (unused_bits != 0) {
            const auto mask = static_cast<byte_t>(0xFFU << (8 - unused_bits));
            if ((masked_db[0] & mask) != 0) {
                inconsistent = 1;
            }
        }
        const byte_vector db_mask = mgf1(mgf_algorithm, encoded_hash, db_length);
        if (db_mask.size() != db_length) {
            return false;
        }
        byte_vector db(db_length);
        for (size_t i = 0; i < db_length; ++i) {
            db[i] = static_cast<byte_t>(masked_db[i] ^ db_mask[i]);
        }
        if (unused_bits != 0) {
            db[0] = static_cast<byte_t>(db[0] & (0xFFU >> unused_bits));
        }
        const size_t padding_length = db_length - salt_length - 1;
        for (size_t i = 0; i < padding_length; ++i) {
            if (db[i] != 0x00U) {
                inconsistent = 1;
            }
        }
        if (db[padding_length] != 0x01U) {
            inconsistent = 1;
        }
        byte_vector message_prime;
        message_prime.reserve(8 + hash_length + salt_length);
        for (size_t i = 0; i < 8; ++i) {
            message_prime.push_back(0x00);
        }
        for (size_t i = 0; i < hash_length; ++i) {
            message_prime.push_back(digest[i]);
        }
        for (size_t i = 0; i < salt_length; ++i) {
            message_prime.push_back(db[padding_length + 1 + i]);
        }
        const byte_vector expected_hash = inner::hash_digest(algorithm, message_prime.view());
        if (expected_hash.size() != hash_length) {
            return false;
        }
        if (!constant_time_equal(encoded_hash, expected_hash.view())) {
            inconsistent = 1;
        }
        return inconsistent == 0;
    } catch (...) {
        return false;
    }
}

rsa_private_key::rsa_private_key() noexcept :
has_crt_(false),
valid_(false),
bit_length_(0),
modulus_size_(0) {}

rsa_private_key::~rsa_private_key() {
    private_exponent_.clear();
    prime1_.clear();
    prime2_.clear();
    exponent1_.clear();
    exponent2_.clear();
    coefficient_.clear();
    has_crt_ = false;
    valid_ = false;
}

rsa_private_key::rsa_private_key(const rsa_private_key& other) = default;

rsa_private_key& rsa_private_key::operator=(const rsa_private_key& other) = default;

rsa_private_key::rsa_private_key(rsa_private_key&& other) noexcept :
modulus_(move(other.modulus_)),
exponent_(move(other.exponent_)),
private_exponent_(move(other.private_exponent_)),
prime1_(move(other.prime1_)),
prime2_(move(other.prime2_)),
exponent1_(move(other.exponent1_)),
exponent2_(move(other.exponent2_)),
coefficient_(move(other.coefficient_)),
has_crt_(other.has_crt_),
valid_(other.valid_),
bit_length_(other.bit_length_),
modulus_size_(other.modulus_size_) {
    other.has_crt_ = false;
    other.bit_length_ = 0;
    other.modulus_size_ = 0;
    other.valid_ = false;
}

rsa_private_key& rsa_private_key::operator=(rsa_private_key&& other) noexcept {
    if (this != &other) {
        modulus_ = move(other.modulus_);
        exponent_ = move(other.exponent_);
        private_exponent_ = move(other.private_exponent_);
        prime1_ = move(other.prime1_);
        prime2_ = move(other.prime2_);
        exponent1_ = move(other.exponent1_);
        exponent2_ = move(other.exponent2_);
        coefficient_ = move(other.coefficient_);
        has_crt_ = other.has_crt_;
        valid_ = other.valid_;
        bit_length_ = other.bit_length_;
        modulus_size_ = other.modulus_size_;
        other.has_crt_ = false;
        other.bit_length_ = 0;
        other.modulus_size_ = 0;
        other.valid_ = false;
    }
    return *this;
}

rsa_private_key::rsa_private_key(bigint modulus, bigint exponent, bigint private_exponent, bigint prime1, bigint prime2,
                                 bigint exponent1, bigint exponent2, bigint coefficient, const bool has_crt) noexcept :
modulus_(move(modulus)),
exponent_(move(exponent)),
private_exponent_(move(private_exponent)),
prime1_(move(prime1)),
prime2_(move(prime2)),
exponent1_(move(exponent1)),
exponent2_(move(exponent2)),
coefficient_(move(coefficient)),
has_crt_(has_crt),
valid_(false),
bit_length_(modulus_.bit_length()),
modulus_size_((modulus_.bit_length() + 7) / 8) {
    valid_ = is_private_key_valid(modulus_, exponent_, private_exponent_, prime1_, prime2_, exponent1_, exponent2_,
                                  coefficient_, has_crt_);
}

optional<rsa_private_key> rsa_private_key::parse(const const_byte_view der) {
    try {
        private_components components;
        if (!parse_private_der(der, components)) {
            return none;
        }
        if (!is_modulus_valid(components.modulus, components.exponent)) {
            return none;
        }
        if (components.private_exponent.is_zero()) {
            return none;
        }
        if (components.has_crt) {
            if (components.prime1.is_zero() || components.prime2.is_zero()) {
                return none;
            }
            if (components.modulus.compare(components.prime1.mul(components.prime2)) != 0) {
                return none;
            }
        }
        return rsa_private_key(move(components.modulus), move(components.exponent), move(components.private_exponent),
                               move(components.prime1), move(components.prime2), move(components.exponent1),
                               move(components.exponent2), move(components.coefficient), components.has_crt);
    } catch (...) {
        return none;
    }
}

rsa_private_key rsa_private_key::generate(const size_t bits) {
    if (bits != 2048 && bits != 3072 && bits != 4096) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA key generation supports only 2048, 3072 or 4096 bits"));
    }
    const bigint public_exponent(65537);
    const size_t prime_bits = bits / 2;
    for (;;) {
        const bigint prime1 = generate_prime(prime_bits, public_exponent);
        const bigint prime2 = generate_prime(prime_bits, public_exponent);
        if (prime1.compare(prime2) == 0) {
            continue;
        }
        const bigint modulus = prime1.mul(prime2);
        if (modulus.bit_length() != bits) {
            continue;
        }
        const bigint prime1_minus_one = prime1.sub(bigint(1));
        const bigint prime2_minus_one = prime2.sub(bigint(1));
        const optional<bigint> private_exponent =
                rsa_keygen_access::mod_inverse_secret(public_exponent, prime1_minus_one.mul(prime2_minus_one), false);
        if (!private_exponent.has_value()) {
            continue;
        }
        const optional<bigint> coefficient = rsa_keygen_access::mod_inverse_secret(prime2, prime1, true);
        if (!coefficient.has_value()) {
            continue;
        }
        const bigint exponent1 = rsa_keygen_access::mod_secret(*private_exponent, prime1_minus_one);
        const bigint exponent2 = rsa_keygen_access::mod_secret(*private_exponent, prime2_minus_one);
        return rsa_private_key(modulus, public_exponent, *private_exponent, prime1, prime2, exponent1, exponent2,
                               *coefficient, true);
    }
}

bool rsa_private_key::is_valid() const noexcept { return valid_; }

size_t rsa_private_key::bit_length() const noexcept { return bit_length_; }

rsa_public_key rsa_private_key::public_key() const {
    if (!is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA private key is invalid"));
    }
    return rsa_public_key(modulus_, exponent_);
}

bigint rsa_private_key::private_exponentiate(const bigint& value) const {
    if (has_crt_) {
        // Exponent blinding: dP + t*(p-1) and dQ + s*(q-1) are equivalent exponents modulo the respective group order,
        // but the random multiples make single-trace timing and fault analysis against the modular exponentiation substantially harder.
        // The key has been validated, so p and q are nonzero and the subtraction cannot underflow;
        // the helper avoids re-checking the borrow on the signing path.
        const bigint prime1_order = prime1_.sub_no_underflow_check(bigint(1));
        const bigint prime2_order = prime2_.sub_no_underflow_check(bigint(1));
        const bigint blinded_exponent1 = exponent1_.add(random_blinding_multiplier().mul(prime1_order));
        const bigint blinded_exponent2 = exponent2_.add(random_blinding_multiplier().mul(prime2_order));
        // The CRT primes are secret moduli: all operations use the dedicated secret-modulus context,
        // which never consults or populates the thread-local public Montgomery cache.
        const bigint::secret_modulus_context context1 = bigint::secret_modulus_prepare(prime1_);
        const bigint::secret_modulus_context context2 = bigint::secret_modulus_prepare(prime2_);
        const bigint first = value.mod_exp_secret(blinded_exponent1, context1);
        const bigint second = value.mod_exp_secret(blinded_exponent2, context2);
        const bigint difference = first.mod_sub_secret(second, context1);
        const bigint adjustment = difference.mod_mul_secret(coefficient_, context1);
        return second.add(prime2_.mul(adjustment));
    }
    return value.mod_exp(private_exponent_, modulus_);
}

byte_vector rsa_private_key::sign_encoded(const byte_vector& encoded) const {
    const bigint message = bigint::from_bytes(encoded.view());
    bigint blind_factor;
    bigint blind_inverse;
    generate_blinding_factors(modulus_, blind_factor, blind_inverse);
    const bigint blinded = message.mod_mul(blind_factor.mod_exp_public(exponent_, modulus_), modulus_);
    const bigint blinded_signature = private_exponentiate(blinded);
    const bigint signature = blinded_signature.mod_mul(blind_inverse, modulus_);
    // CRT self-check (fault-injection defense):
    // re-encrypt with the public exponent and compare with the original encoded message.
    // A faulty CRT branch or a corrupted prime cannot survive.
    if (signature.mod_exp_public(exponent_, modulus_).compare(message) != 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA signature self-check failed"));
    }
    // The signature is reduced modulo the public modulus, so modulus_size_ is always sufficient.
    return signature.to_fixed_bytes(modulus_size_);
}

byte_vector rsa_private_key::sign_pkcs1(const digest_algorithm algorithm, const const_byte_view digest) const {
    if (!is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA private key is invalid"));
    }
    if (bit_length_ < min_sign_bits || bit_length_ > max_modulus_bits) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA modulus length is not supported for signing"));
    }
    byte_vector digest_info;
    if (!build_digest_info(algorithm, digest, digest_info)) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA digest length does not match the algorithm"));
    }
    if (modulus_size_ < digest_info.size() + 11) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA modulus is too short for PKCS#1 v1.5"));
    }
    const size_t padding_length = modulus_size_ - digest_info.size() - 3;
    byte_vector encoded(modulus_size_, 0);
    encoded[0] = 0x00;
    encoded[1] = 0x01;
    for (size_t i = 0; i < padding_length; ++i) {
        encoded[2 + i] = 0xFF;
    }
    encoded[2 + padding_length] = 0x00;
    for (size_t i = 0; i < digest_info.size(); ++i) {
        encoded[3 + padding_length + i] = digest_info[i];
    }
    return sign_encoded(encoded);
}

byte_vector rsa_private_key::sign_pss(const digest_algorithm algorithm, const const_byte_view digest,
                                      const size_t salt_length) const {
    if (!is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA private key is invalid"));
    }
    if (bit_length_ < min_sign_bits || bit_length_ > max_modulus_bits) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA modulus length is not supported for signing"));
    }
    const size_t hash_length = digest_size(algorithm);
    if (hash_length == 0 || digest.size() != hash_length) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA digest length does not match the algorithm"));
    }
    const size_t encoded_bits = bit_length_ - 1;
    const size_t encoded_length = (encoded_bits + 7) / 8;
    if (salt_length > encoded_length || encoded_length - salt_length < hash_length + 2) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA modulus is too short for RSASSA-PSS"));
    }
    const byte_vector salt = random_bytes(salt_length);
    byte_vector message_prime;
    message_prime.reserve(8 + hash_length + salt_length);
    for (size_t i = 0; i < 8; ++i) {
        message_prime.push_back(0x00);
    }
    for (size_t i = 0; i < hash_length; ++i) {
        message_prime.push_back(digest[i]);
    }
    for (size_t i = 0; i < salt_length; ++i) {
        message_prime.push_back(salt[i]);
    }
    const byte_vector hash_value = inner::hash_digest(algorithm, message_prime.view());
    if (hash_value.size() != hash_length) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA hash computation failed"));
    }
    const size_t db_length = encoded_length - hash_length - 1;
    const size_t padding_length = db_length - salt_length - 1;
    byte_vector db(db_length, 0);
    db[padding_length] = 0x01;
    for (size_t i = 0; i < salt_length; ++i) {
        db[padding_length + 1 + i] = salt[i];
    }
    const byte_vector db_mask = mgf1(algorithm, hash_value.view(), db_length);
    if (db_mask.size() != db_length) {
        NEFORCE_THROW_EXCEPTION(value_exception("RSA mask generation failed"));
    }
    byte_vector encoded(encoded_length, 0);
    for (size_t i = 0; i < db_length; ++i) {
        encoded[i] = static_cast<byte_t>(db[i] ^ db_mask[i]);
    }
    const size_t unused_bits = encoded_length * 8 - encoded_bits;
    if (unused_bits != 0) {
        encoded[0] = static_cast<byte_t>(encoded[0] & (0xFFU >> unused_bits));
    }
    for (size_t i = 0; i < hash_length; ++i) {
        encoded[db_length + i] = hash_value[i];
    }
    encoded[encoded_length - 1] = 0xBC;
    return sign_encoded(encoded);
}

NEFORCE_END_NAMESPACE__
