#include <NeForce/network/http/http_auth.hpp>
#include <NeForce/core/crypto/bigint.hpp>
#include <NeForce/core/crypto/digest.hpp>
#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/crypto/rsa.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/file/json/json_parser.hpp>
#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/kdf/bcrypt.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/numeric/random.hpp>
#include <NeForce/core/time/datetime.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr uint32_t MAX_PBKDF2_ITERATIONS = 10'000'000;

    string_view text_of(const byte_vector& value) noexcept {
        return {reinterpret_cast<const char*>(value.data()), value.size()};
    }

    byte_vector base64url_decode(const string_view input) { return base64::decode_url(input); }

    vector<string_view> split(const string_view value, const char separator) {
        vector<string_view> parts;
        size_t start = 0;
        while (start <= value.size()) {
            const size_t end = value.find(separator, start);
            if (end == string_view::npos) {
                parts.push_back(value.view(start, value.size() - start));
                break;
            }
            parts.push_back(value.view(start, end - start));
            start = end + 1;
        }
        return parts;
    }

    string json_string_value(const json_value* value) {
        if (value == nullptr || !value->is_string()) {
            return {};
        }
        const auto text = value->as_string().get_value();
        return text;
    }

    // Parses a JWT NumericDate. Missing values, strings, booleans, fractional numbers and negative
    // integers are rejected so that expiry enforcement can never be bypassed by a malformed claim.
    bool json_numeric_date(const json_value* value, uint64_t& output) {
        if (value == nullptr || !value->is_number()) {
            return false;
        }
        switch (value->kind()) {
            case json_kind::integer: {
                const int64_t raw = value->as_number().as_integer();
                if (raw < 0) {
                    return false;
                }
                output = static_cast<uint64_t>(raw);
                return true;
            }
            case json_kind::uinteger:
                output = value->as_number().as_uinteger();
                return output <= static_cast<uint64_t>(numeric_traits<int64_t>::max());
            default:
                return false;
        }
    }

    bool parse_uint32(const string_view text, uint32_t& out) noexcept {
        if (text.empty()) {
            return false;
        }
        uint64_t value = 0;
        for (const char c: text) {
            if (!is_digit(c)) {
                return false;
            }
            value = value * 10 + static_cast<uint64_t>(c - '0');
            if (value > MAX_PBKDF2_ITERATIONS) {
                return false;
            }
        }
        out = static_cast<uint32_t>(value);
        return true;
    }

    void der_append_length(byte_vector& output, const size_t length) {
        if (length < 0x80) {
            output.push_back(static_cast<byte_t>(length));
            return;
        }
        byte_t buffer[sizeof(size_t)] = {};
        size_t count = 0;
        size_t remaining = length;
        while (remaining > 0) {
            buffer[count++] = static_cast<byte_t>(remaining & 0xFFU);
            remaining >>= 8;
        }
        output.push_back(static_cast<byte_t>(0x80U | count));
        for (size_t i = count; i > 0; --i) {
            output.push_back(buffer[i - 1]);
        }
    }

    byte_vector der_integer(const_byte_view value) {
        size_t begin = 0;
        while (begin + 1 < value.size() && value[begin] == 0) {
            ++begin;
        }
        const bool needs_padding = value.size() > begin && (value[begin] & 0x80U) != 0;
        byte_vector output;
        output.push_back(0x02);
        der_append_length(output, value.size() - begin + (needs_padding ? 1 : 0));
        if (needs_padding) {
            output.push_back(0x00);
        }
        for (size_t i = begin; i < value.size(); ++i) {
            output.push_back(value[i]);
        }
        return output;
    }

    byte_vector rsa_public_key_der(const_byte_view modulus, const_byte_view exponent) {
        byte_vector body = der_integer(modulus);
        const byte_vector encoded_exponent = der_integer(exponent);
        for (const byte_t item: encoded_exponent) {
            body.push_back(item);
        }
        byte_vector output;
        output.push_back(0x30);
        der_append_length(output, body.size());
        for (const byte_t item: body) {
            output.push_back(item);
        }
        return output;
    }

    const http_jwk* select_jwk(const http_jwks& jwks, const string_view kid, const string_view alg,
                               const string_view kty) noexcept {
        const http_jwk* selected = nullptr;
        for (const auto& key: jwks.keys) {
            if (key.kty.view() != kty) {
                continue;
            }
            if (!key.alg.empty() && key.alg.view() != alg) {
                continue;
            }
            if (!key.use.empty() && key.use.view() != "sig") {
                continue;
            }
            if (!kid.empty()) {
                if (key.kid.view() == kid) {
                    return &key;
                }
                continue;
            }
            if (selected != nullptr) {
                // Ambiguous when no kid is supplied and multiple keys match.
                return nullptr;
            }
            selected = &key;
        }
        return selected;
    }

    bool verify_rs256(const http_jwks& jwks, const string_view kid, const const_byte_view signing_input,
                      const const_byte_view signature) {
        const http_jwk* key = select_jwk(jwks, kid, "RS256", "RSA");
        if (key == nullptr) {
            return false;
        }
        const byte_vector modulus = base64url_decode(key->n.view());
        const byte_vector exponent = base64url_decode(key->e.view());
        if (modulus.empty() || exponent.empty()) {
            return false;
        }
        const byte_vector der = rsa_public_key_der(bytes_of(modulus), bytes_of(exponent));
        const auto public_key = rsa_public_key::parse(bytes_of(der));
        if (!public_key || !public_key->is_valid()) {
            return false;
        }
        const byte_vector digest = SHA256::hash(signing_input);
        return public_key->verify_pkcs1(digest_algorithm::sha256, bytes_of(digest), signature);
    }

    bool verify_es256(const http_jwks& jwks, const string_view kid, const const_byte_view signing_input,
                      const const_byte_view signature) {
        const http_jwk* key = select_jwk(jwks, kid, "ES256", "EC");
        if (key == nullptr || key->crv != "P-256" || signature.size() != 64) {
            return false;
        }
        const byte_vector x = base64url_decode(key->x.view());
        const byte_vector y = base64url_decode(key->y.view());
        if (x.size() > 32 || y.size() > 32) {
            return false;
        }

        byte_vector point;
        point.reserve(65);
        point.push_back(0x04);
        for (size_t i = x.size(); i < 32; ++i) {
            point.push_back(0x00);
        }
        for (const byte_t item: x) {
            point.push_back(item);
        }
        for (size_t i = y.size(); i < 32; ++i) {
            point.push_back(0x00);
        }
        for (const byte_t item: y) {
            point.push_back(item);
        }

        const auto public_key = ec_public_key::parse(ec_curve::secp256r1, bytes_of(point));
        if (!public_key || !public_key->is_valid()) {
            return false;
        }

        const byte_vector digest = SHA256::hash(signing_input);
        const ecdsa_signature parsed{bigint::from_bytes({signature.data(), 32}),
                                     bigint::from_bytes({signature.data() + 32, 32})};
        return public_key->verify(bytes_of(digest), parsed);
    }

    byte_vector pbkdf2_hmac_sha256(const string_view password, const_byte_view salt, const uint32_t iterations) {
        byte_vector block;
        block.reserve(salt.size() + 4);
        for (const byte_t item: salt) {
            block.push_back(item);
        }
        block.push_back(0x00);
        block.push_back(0x00);
        block.push_back(0x00);
        block.push_back(0x01);

        byte_vector u = HMAC::hash(hmac_algorithm::sha256, bytes_of(password), bytes_of(block));
        byte_vector output = u;
        for (uint32_t i = 1; i < iterations; ++i) {
            u = HMAC::hash(hmac_algorithm::sha256, bytes_of(password), bytes_of(u));
            for (size_t j = 0; j < output.size() && j < u.size(); ++j) {
                output[j] = static_cast<byte_t>(output[j] ^ u[j]);
            }
        }
        return output;
    }

    bool json_audience_contains(const http_jwt_claims& claims, const string_view expected) noexcept {
        for (const auto& item: claims.audiences) {
            if (item.view() == expected) {
                return true;
            }
        }
        return claims.audiences.empty() && claims.audience.view() == expected;
    }
} // namespace


optional<http_jwks> http_jwks::parse(const string_view json) {
    json_parser parser(json);
    const auto document = parser.try_parse();
    if (!document || !document->root().is_object()) {
        return none;
    }
    const json_value* keys = document->root().as_object().get_member("keys");
    if (keys == nullptr || !keys->is_array()) {
        return none;
    }

    http_jwks result;
    for (const auto& item: keys->as_array()) {
        if (!item.is_object()) {
            continue;
        }
        const auto object = item.as_object();
        http_jwk key;
        key.kty = json_string_value(object.get_member("kty"));
        key.kid = json_string_value(object.get_member("kid"));
        key.alg = json_string_value(object.get_member("alg"));
        key.use = json_string_value(object.get_member("use"));
        key.n = json_string_value(object.get_member("n"));
        key.e = json_string_value(object.get_member("e"));
        key.crv = json_string_value(object.get_member("crv"));
        key.x = json_string_value(object.get_member("x"));
        key.y = json_string_value(object.get_member("y"));
        if (!key.kty.empty()) {
            result.keys.push_back(move(key));
        }
    }
    return result;
}

const http_jwk* http_jwks::find(const string_view kid) const noexcept {
    if (kid.empty()) {
        return nullptr;
    }
    for (const auto& key: keys) {
        if (key.kid.view() == kid) {
            return &key;
        }
    }
    return nullptr;
}

http_jwt_verifier::http_jwt_verifier() = default;

http_jwt_verifier::http_jwt_verifier(string secret, string issuer, string audience) :
secret_(move(secret)),
issuer_(move(issuer)),
audience_(move(audience)) {}

http_jwt_verifier::http_jwt_verifier(http_jwks keys, string issuer, string audience) :
jwks_(move(keys)),
issuer_(move(issuer)),
audience_(move(audience)) {}

void http_jwt_verifier::set_secret(string secret) { secret_ = move(secret); }

void http_jwt_verifier::set_jwks(http_jwks keys) { jwks_ = move(keys); }

bool http_jwt_verifier::set_jwks_json(const string_view json) {
    auto keys = http_jwks::parse(json);
    if (!keys) {
        return false;
    }
    jwks_ = move(*keys);
    return true;
}

void http_jwt_verifier::set_issuer(string issuer) { issuer_ = move(issuer); }

void http_jwt_verifier::set_audience(string audience) { audience_ = move(audience); }

void http_jwt_verifier::set_audiences(vector<string> audiences) { audiences_ = move(audiences); }

void http_jwt_verifier::set_clock_skew(seconds sec) noexcept { clock_skew_ = sec; }

bool http_jwt_verifier::verify(const string_view token, http_jwt_claims& claims, const uint64_t now) const {
    try {
        const auto parts = split(token, '.');
        if (parts.size() != 3) {
            return false;
        }

        const byte_vector header_bytes = base64url_decode(parts[0]);
        json_parser header_parser(text_of(header_bytes));
        const auto header_document = header_parser.try_parse();
        if (!header_document || !header_document->root().is_object()) {
            return false;
        }
        const auto header = header_document->root().as_object();
        const string alg = json_string_value(header.get_member("alg"));
        if (alg.empty() || alg == "none") {
            return false;
        }
        const string kid = json_string_value(header.get_member("kid"));

        const string signed_content(parts[0].data(), parts[0].size());
        const string signing_string = signed_content + "." + string(parts[1].data(), parts[1].size());
        const byte_vector signature = base64url_decode(parts[2]);

        if (alg == "HS256") {
            if (secret_.empty()) {
                return false;
            }
            const byte_vector mac = HMAC::hash(hmac_algorithm::sha256, bytes_of(secret_), bytes_of(signing_string));
            if (!constant_time_equal(bytes_of(mac), bytes_of(signature))) {
                return false;
            }
        } else if (alg == "RS256") {
            if (!verify_rs256(jwks_, kid.view(), bytes_of(signing_string), bytes_of(signature))) {
                return false;
            }
        } else if (alg == "ES256") {
            if (!verify_es256(jwks_, kid.view(), bytes_of(signing_string), bytes_of(signature))) {
                return false;
            }
        } else {
            return false;
        }

        const byte_vector payload_bytes = base64url_decode(parts[1]);
        json_parser payload_parser(text_of(payload_bytes));
        const auto payload_document = payload_parser.try_parse();
        if (!payload_document || !payload_document->root().is_object()) {
            return false;
        }
        const auto object = payload_document->root().as_object();

        claims = http_jwt_claims{};
        claims.issuer = json_string_value(object.get_member("iss"));
        claims.subject = json_string_value(object.get_member("sub"));

        const json_value* audience = object.get_member("aud");
        if (audience != nullptr && audience->is_string()) {
            claims.audience = json_string_value(audience);
            claims.audiences.push_back(claims.audience);
        } else if (audience != nullptr && audience->is_array()) {
            for (const auto& item: audience->as_array()) {
                if (item.is_string()) {
                    const string value = json_string_value(&item);
                    claims.audiences.push_back(value);
                    if (claims.audience.empty()) {
                        claims.audience = value;
                    }
                }
            }
        }

        const json_value* roles = object.get_member("roles");
        if (roles != nullptr && roles->is_array()) {
            for (const auto& role: roles->as_array()) {
                if (role.is_string()) {
                    claims.roles.push_back(json_string_value(&role));
                }
            }
        }

        uint64_t expires_at = 0;
        if (!json_numeric_date(object.get_member("exp"), expires_at)) {
            return false;
        }
        uint64_t not_before = 0;
        const json_value* nbf_value = object.get_member("nbf");
        if (nbf_value != nullptr && !json_numeric_date(nbf_value, not_before)) {
            return false;
        }
        uint64_t issued_at = 0;
        const json_value* iat_value = object.get_member("iat");
        if (iat_value != nullptr && !json_numeric_date(iat_value, issued_at)) {
            return false;
        }
        claims.expires_at = seconds{static_cast<int64_t>(expires_at)};
        claims.not_before = seconds{static_cast<int64_t>(not_before)};
        claims.issued_at = issued_at;
        const seconds cur = now == 0 ? static_cast<uint64_t>(timestamp::now().value()) : now;
        if (!issuer_.empty() && claims.issuer != issuer_) {
            return false;
        }

        if (!audiences_.empty()) {
            bool audience_ok = false;
            for (const auto& expected: audiences_) {
                if (!expected.empty() && json_audience_contains(claims, expected.view())) {
                    audience_ok = true;
                    break;
                }
            }
            if (!audience_ok) {
                return false;
            }
        } else if (!audience_.empty() && !json_audience_contains(claims, audience_.view())) {
            return false;
        }

        if (cur > claims.expires_at && cur - claims.expires_at > clock_skew_) {
            return false;
        }
        if (claims.not_before.count() != 0 && cur < claims.not_before && claims.not_before - cur > clock_skew_) {
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

optional<http_basic_credentials> http_parse_basic(const string_view header) {
    constexpr string_view prefix = "Basic ";
    if (header.size() <= prefix.size() || !http_iequals(header.head(prefix.size()), prefix)) {
        return none;
    }
    const string decoded = base64_decode(header.substr(prefix.size()));
    const auto cursor = decoded.find(':');
    if (cursor == string::npos) {
        return none;
    }
    http_basic_credentials credentials;
    credentials.username = decoded.substr(0, cursor);
    credentials.password = decoded.substr(cursor + 1);
    return credentials;
}

optional<string> http_parse_bearer(const string_view header) {
    constexpr string_view prefix = "Bearer ";
    if (header.size() <= prefix.size() || !http_iequals(header.head(prefix.size()), prefix)) {
        return none;
    }
    return string(header.data() + prefix.size(), header.size() - prefix.size());
}

string http_www_authenticate(const string_view scheme, const string_view realm, const string_view error) {
    string output(scheme);
    output += " realm=\"";
    output += realm;
    output += "\"";
    if (!error.empty()) {
        output += ", error=\"";
        output += error;
        output += "\"";
    }
    return output;
}

string http_www_authenticate(const vector<string>& challenges) {
    string output;
    for (const auto& challenge: challenges) {
        if (challenge.empty()) {
            continue;
        }
        if (!output.empty()) {
            output += ", ";
        }
        output += challenge;
    }
    return output;
}

void http_rbac::grant(const string& role, const string& permission) { permissions_[role].push_back(permission); }

bool http_rbac::allowed(const vector<string>& roles, const string_view permission) const {
    for (const auto& role: roles) {
        const auto it = permissions_.find(role);
        if (it == permissions_.end()) {
            continue;
        }
        for (const auto& item: it->second) {
            if (item.view() == permission || item == "*") {
                return true;
            }
        }
    }
    return false;
}

http_password_scheme http_password_hash::scheme_of(const string_view encoded) noexcept {
    if (encoded.starts_with("pbkdf2_sha256$")) {
        return http_password_scheme::pbkdf2_sha256;
    }
    if (encoded.starts_with("$2a$") || encoded.starts_with("$2b$") || encoded.starts_with("$2y$")) {
        return http_password_scheme::bcrypt;
    }
    if (encoded.starts_with("$argon2id$")) {
        return http_password_scheme::argon2id;
    }
    return http_password_scheme::unknown;
}

optional<string> http_password_hash::hash(const string_view password, const http_password_scheme scheme,
                                          const uint32_t work_factor) {
    if (scheme == http_password_scheme::pbkdf2_sha256) {
        const uint32_t iterations = work_factor == 0 ? default_iterations() : work_factor;
        if (iterations == 0 || iterations > MAX_PBKDF2_ITERATIONS) {
            return none;
        }
        byte_vector salt(16);
        const uint64_t salt_high = secret::next_uint64();
        const uint64_t salt_low = secret::next_uint64();
        for (size_t i = 0; i < 8; ++i) {
            salt[i] = static_cast<byte_t>((salt_high >> (8 * i)) & 0xFFU);
            salt[8 + i] = static_cast<byte_t>((salt_low >> (8 * i)) & 0xFFU);
        }
        const byte_vector digest = pbkdf2_hmac_sha256(password, bytes_of(salt), iterations);
        string encoded = "pbkdf2_sha256$";
        encoded += to_string(iterations);
        encoded += "$";
        encoded += base64::encode(bytes_of(salt));
        encoded += "$";
        encoded += base64::encode(bytes_of(digest));
        return encoded;
    }
    if (scheme == http_password_scheme::bcrypt) {
        const uint32_t cost = work_factor == 0 ? default_bcrypt_cost() : work_factor;
        try {
            return bcrypt::hash(password, cost);
        } catch (...) {
            return none;
        }
    }
    // TODO: P2 implement Argon2id verification/migration (or reject argon2id records explicitly during import);
    // Argon2id is recognized for diagnostics only and currently fails closed.
    // Argon2id is recognized by scheme_of for migration/diagnostics, but NeForce core has no Argon2 backend:
    // hash() returns none, verify() fails closed, and needs_rehash() returns true so callers can migrate safely.
    return none;
}

bool http_password_hash::verify(const string_view password, const string_view encoded) noexcept {
    try {
        switch (scheme_of(encoded)) {
            case http_password_scheme::pbkdf2_sha256: {
                const auto parts = split(encoded, '$');
                if (parts.size() != 4 || parts[0] != "pbkdf2_sha256") {
                    return false;
                }
                uint32_t iterations = 0;
                if (!parse_uint32(parts[1], iterations) || iterations == 0 || iterations > MAX_PBKDF2_ITERATIONS) {
                    return false;
                }
                const byte_vector salt = base64::decode(parts[2]);
                const byte_vector expected = base64::decode(parts[3]);
                if (salt.empty() || expected.empty()) {
                    return false;
                }
                const byte_vector actual = pbkdf2_hmac_sha256(password, bytes_of(salt), iterations);
                return constant_time_equal(bytes_of(actual), bytes_of(expected));
            }
            case http_password_scheme::bcrypt:
                return bcrypt::verify(password, encoded);
            case http_password_scheme::argon2id:
                // Explicitly unsupported: never treat an Argon2id record as a match.
            case http_password_scheme::unknown:
                return false;
        }
    } catch (...) {
        return false;
    }
    return false;
}

bool http_password_hash::needs_rehash(const string_view encoded, const uint32_t work_factor) noexcept {
    try {
        switch (scheme_of(encoded)) {
            case http_password_scheme::pbkdf2_sha256: {
                const auto parts = split(encoded, '$');
                if (parts.size() != 4) {
                    return true;
                }
                uint32_t iterations = 0;
                if (!parse_uint32(parts[1], iterations)) {
                    return true;
                }
                const byte_vector salt = base64::decode(parts[2]);
                const byte_vector digest = base64::decode(parts[3]);
                if (salt.empty() || digest.empty()) {
                    return true;
                }
                const uint32_t target = work_factor == 0 ? default_iterations() : work_factor;
                return iterations < target;
            }
            case http_password_scheme::bcrypt: {
                if (!bcrypt::is_valid_hash(encoded) || encoded.size() < 7 || encoded[4] < '0' || encoded[4] > '9' ||
                    encoded[5] < '0' || encoded[5] > '9') {
                    return true;
                }
                const uint32_t cost =
                        static_cast<uint32_t>(encoded[4] - '0') * 10U + static_cast<uint32_t>(encoded[5] - '0');
                const uint32_t target = work_factor == 0 ? default_bcrypt_cost() : work_factor;
                return cost < target;
            }
            case http_password_scheme::argon2id:
            case http_password_scheme::unknown:
                return true;
        }
    } catch (...) {
        return true;
    }
    return true;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
