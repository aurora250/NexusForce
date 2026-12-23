#include <NeForce/network/http/http_auth.hpp>
#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/crypto/rsa.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    constexpr string_view rsa_private_pkcs8_b64 =
            "MIIEvgIBADANBgkqhkiG9w0BAQEFAASCBKgwggSkAgEAAoIBAQDmHFdquObjMup0O7UtVqONq3bP8/tfAScfK/cN8Jen22stX2+"
            "dAeDTz1VazaUwx1WGKLOdQ7RZOY47sKxEhKWx2OPeoRVTyHyQPt2BPYUEp1sPtEC+zwhOC3nYVY00r/IGqq0iILsN2B7Moa/fz9Fz"
            "y4GxUUVXKRtgILBypK8IshKUC80B9D5j0L0PL8l56+0h0hKbTAndT55hKqBlQHsFes9Y0qr/6VMaUeJhn70+S7Mql2I/qeE7HEB0g"
            "JYhy3PMtGeTeBRT9nO9iz85JtM4WLZ5Jxbd4mHDgYkKC0Ju/4iCSvW+P1RQLUMruhb2uIFwLn1HePWJei0Ju5RpxnEfAgMBAAECgg"
            "EAOzB4FeYI0dEjeJFxKX/bIxJDRftaodXgk8aRzl6gC9fHSkz9nzO/+ouex3QVNSZY6+DlTqL/LWI+IUFxFlDOdCA3gOkLXNk5nTrm"
            "bBuAbzGDHVd+vfXwC28tQMXExBQr26YkUZ58rvNz/KvsWtQQasoiipM+lExpE8Fk0aBlu4Thdn5IV40PksVoGilFqPrwyFLdFC9hXH"
            "EfO/BWqbP5b90Io93xB6a8rM32K0UjPCWqj61S8g8aC0FQ2CY3z3j0wd+8pMHsTi79gnLOfmbdBErjtnZb7OZnNWQ03VFNoPzTpenA"
            "FNd3eouB971CRWWox6ezPxHlZeiSaHATRUIbIQKBgQD/gtnMIG/NYZSg1t7XYcmWzxFChXRbeqrytpDUzDpvXS5EsGi6j84hLqF2qS"
            "1Njx6cA7NM2N58wXkr0ePYTLN8ObB6WF29wmoddXJXHqqKVX2aXlc2O7+Obc0Vn4toh0374GBRi+5lnYNLeBtaDloieUjdRmyajDXq"
            "A3EYdpvsvwKBgQDmjQyxku4/s7M5d6jOxHzKEV37qUE5WT5IeEH2/8Fwq5wpkxN6hh1NCOub7OFJij635jzf/mWVSwhwWD6xy2SrLt"
            "7dXIi7kd7Fnp2LCDvjo0+eG5XeQqfqPwSjI1WwEBjOKC2388lcbsB3M1boTLZD+VO50vDoMVzzG4OJBxOzoQKBgCXaT8PS5l1J4If3"
            "bSoBXakO4iK1vKg0wxCUBV7RJrMK3ejlLY698S6vRtJae9CqrEE2tyBiXIuk6fuY66VGr6xuq3tkjfanz6qvlJHdhCxcP/BXm5n4Pg"
            "euspxKd4+zw9TVx88s6NN7A1Fx6LNtvuKujyHg5gP7U51ohx+1qqHnAoGBAMz1W/GJY9Cx2oUeQa3/s8iYA+s0ns1y7xHSByKkX73g"
            "ciXroIduLyJK6dpmjimogvVN85RWPsyoNcpaSPIalVYxhuNX3h6SIW+iAQCWw1ct2hv+/g7nRwvSFjdJtGWfCc5MnchJLBvGQcg2le"
            "5SND7dqncqdgyVxcJCFX9+ER/BAoGBALrv8daOB/14o/vyN2zYVklFk26gz8G8zcgNlaIeGyxFiIheJ9Pp6Nr96ceUEirGtpBsb7bd"
            "x+hUAbF+a6qeHOHe6g9fqweo1GDow1rObeUadcTZbotDfe0ShoyBioVwrVw7MPgVFxklbKfK4zqPmq5hpuNukYjhlCG/mlTU56Ie";

    constexpr string_view rsa_modulus_b64 =
            "5hxXarjm4zLqdDu1LVajjat2z_P7XwEnHyv3DfCXp9trLV9vnQHg089VWs2lMMdVhiiznUO0WTmOO7CsRISlsdjj3qEVU8h8kD7d"
            "gT2FBKdbD7RAvs8ITgt52FWNNK_yBqqtIiC7DdgezKGv38_Rc8uBsVFFVykbYCCwcqSvCLISlAvNAfQ-Y9C9Dy_JeevtIdISm0wJ"
            "3U-eYSqgZUB7BXrPWNKq_-lTGlHiYZ-9PkuzKpdiP6nhOxxAdICWIctzzLRnk3gUU_ZzvYs_OSbTOFi2eScW3eJhw4GJCgtCbv-I"
            "gkr1vj9UUC1DK7oW9riBcC59R3j1iXotCbuUacZxHw";

    constexpr string_view rsa_exponent_b64 = "AQAB";

    string b64url(const const_byte_view data) { return base64::encode_url(data, false); }

    string b64url(const string_view text) {
        return b64url(const_byte_view{reinterpret_cast<const byte_t*>(text.data()), text.size()});
    }

    string b64url(const byte_vector& data) { return b64url(data.view()); }

    string make_hs256(const string& secret, const string& payload, const string& kid = {}) {
        const string header = kid.empty() ? R"({"alg":"HS256","typ":"JWT"})"
                                          : R"({"alg":"HS256","typ":"JWT","kid":")" + kid + R"("})";
        const string signing = b64url(header.view()) + "." + b64url(payload.view());
        const byte_vector mac = HMAC::hash(hmac_algorithm::sha256, bytes_of(secret.view()), bytes_of(signing.view()));
        return signing + "." + b64url(mac);
    }

    optional<rsa_private_key> load_rsa_private_key() {
        const byte_vector der = base64::decode(rsa_private_pkcs8_b64);
        return rsa_private_key::parse(der.view());
    }

    string make_rs256(const rsa_private_key& key, const string& payload, const string& kid) {
        const string header = R"({"alg":"RS256","kid":")" + kid + R"("})";
        const string signing = b64url(header.view()) + "." + b64url(payload.view());
        const byte_vector digest = SHA256::hash(bytes_of(signing.view()));
        const byte_vector signature = key.sign_pkcs1(digest_algorithm::sha256, digest.view());
        return signing + "." + b64url(signature);
    }

    string make_es256(const ec_private_key& key, const string& payload, const string& kid) {
        const string header = R"({"alg":"ES256","kid":")" + kid + R"("})";
        const string signing = b64url(header.view()) + "." + b64url(payload.view());
        const byte_vector digest = SHA256::hash(bytes_of(signing.view()));
        const ecdsa_signature signature = key.sign(digest.view());
        const byte_vector r = signature.r.to_bytes(32);
        const byte_vector s = signature.s.to_bytes(32);
        byte_vector raw;
        raw.reserve(r.size() + s.size());
        for (const byte_t item: r) {
            raw.push_back(item);
        }
        for (const byte_t item: s) {
            raw.push_back(item);
        }
        return signing + "." + b64url(raw);
    }

    string rsa_jwks_json() {
        return R"({"keys":[{"kty":"RSA","kid":"rsa-1","alg":"RS256","use":"sig","n":")" + string(rsa_modulus_b64) +
               R"(","e":")" + string(rsa_exponent_b64) + R"("}]})";
    }

    string ec_jwks_json(const ec_public_key& key, const string& kid) {
        const byte_vector point = key.encode();
        if (point.size() != 65) {
            return {};
        }
        const string x = b64url(const_byte_view{point.data() + 1, 32});
        const string y = b64url(const_byte_view{point.data() + 33, 32});
        return R"({"keys":[{"kty":"RSA","kid":"rsa-1","alg":"RS256","n":")" + string(rsa_modulus_b64) + R"(","e":")" +
               string(rsa_exponent_b64) + R"("},{"kty":"EC","kid":")" + kid +
               R"(","alg":"ES256","use":"sig","crv":"P-256","x":")" + x + R"(","y":")" + y + R"("}]})";
    }

    string tamper_signature(const string& token) {
        string tampered = token;
        if (tampered.size() < 2) {
            return tampered;
        }
        // Flip a character well inside the signature so unused base64
        // padding bits cannot leave the decoded signature unchanged.
        auto& target = tampered[tampered.size() - 10];
        target = target == 'A' ? 'B' : 'A';
        return tampered;
    }
} // namespace


TEST(HttpAuthTest, ParsesBasicAndBearerAndChallenge) {
    const auto basic = http_parse_basic(("Basic " + base64_encode("alice:s3cr3t")).view());
    ASSERT_TRUE(basic.has_value());
    EXPECT_EQ(basic->username, "alice");
    EXPECT_EQ(basic->password, "s3cr3t");

    const auto bearer = http_parse_bearer("Bearer abc.def.ghi");
    ASSERT_TRUE(bearer.has_value());
    EXPECT_EQ(*bearer, "abc.def.ghi");
    EXPECT_FALSE(http_parse_bearer("Basic x").has_value());
    EXPECT_EQ(http_www_authenticate("Bearer", "api", "invalid_token"), "Bearer realm=\"api\", error=\"invalid_token\"");
}

TEST(HttpAuthTest, CombinesMultipleChallenges) {
    const string basic = http_www_authenticate("Basic", "api");
    const string bearer = http_www_authenticate("Bearer", "api", "invalid_token");
    EXPECT_EQ(http_www_authenticate(vector<string>{basic, bearer}),
              "Basic realm=\"api\", Bearer realm=\"api\", error=\"invalid_token\"");
}

TEST(HttpAuthTest, ValidatesHs256ClaimsRolesAndExpiry) {
    http_jwt_verifier verifier("secret", "issuer", "audience");
    const string token = make_hs256(
            "secret",
            R"({"iss":"issuer","aud":"audience","sub":"alice","exp":2000000000,"nbf":1000000000,"roles":["admin","user"]})");
    http_jwt_claims claims;
    ASSERT_TRUE(verifier.verify(token.view(), claims, 1500000000));
    EXPECT_EQ(claims.subject, "alice");
    ASSERT_EQ(claims.roles.size(), 2u);
    EXPECT_EQ(claims.roles[0], "admin");

    EXPECT_FALSE(verifier.verify(token.view(), claims, 3000000000));
    EXPECT_FALSE(verifier.verify(make_hs256("wrong", R"({"iss":"issuer","aud":"audience","exp":2000000000})").view(),
                                 claims, 1500000000));
    EXPECT_FALSE(verifier.verify(make_hs256("secret", R"({"iss":"other","aud":"audience","exp":2000000000})").view(),
                                 claims, 1500000000));
}

TEST(HttpAuthTest, ParsesJwksAndSelectsKid) {
    const auto parsed = http_jwks::parse(rsa_jwks_json().view());
    ASSERT_TRUE(parsed.has_value());
    ASSERT_EQ(parsed->keys.size(), 1u);
    const http_jwk* key = parsed->find("rsa-1");
    ASSERT_NE(key, nullptr);
    EXPECT_EQ(key->kty, "RSA");
    EXPECT_EQ(key->kid, "rsa-1");
    EXPECT_EQ(parsed->find("missing"), nullptr);
    const auto empty = http_jwks::parse(R"({"keys":[]})");
    ASSERT_TRUE(empty.has_value());
    EXPECT_TRUE(empty->keys.empty());
}

TEST(HttpAuthTest, VerifiesRs256WithSelectedKid) {
    auto key = load_rsa_private_key();
    ASSERT_TRUE(key.has_value());
    const auto jwks = http_jwks::parse(rsa_jwks_json().view());
    ASSERT_TRUE(jwks.has_value());

    http_jwt_verifier verifier(*jwks, "issuer", "api");
    const string payload =
            R"({"iss":"issuer","aud":"api","sub":"alice","exp":2000000000,"nbf":1000000000,"roles":["admin"]})";
    const string token = make_rs256(*key, payload, "rsa-1");

    http_jwt_claims claims;
    ASSERT_TRUE(verifier.verify(token.view(), claims, 1500000000));
    EXPECT_EQ(claims.subject, "alice");
    EXPECT_EQ(claims.audience, "api");
    ASSERT_EQ(claims.roles.size(), 1u);
    EXPECT_EQ(claims.roles[0], "admin");

    EXPECT_FALSE(verifier.verify(tamper_signature(token).view(), claims, 1500000000));
    EXPECT_FALSE(verifier.verify(make_rs256(*key, payload, "rsa-unknown").view(), claims, 1500000000));
}

TEST(HttpAuthTest, VerifiesEs256WithSelectedKid) {
    const ec_private_key key = ec_private_key::generate(ec_curve::secp256r1);
    ASSERT_TRUE(key.is_valid());
    const auto jwks = http_jwks::parse(ec_jwks_json(key.public_key(), "ec-1").view());
    ASSERT_TRUE(jwks.has_value());

    http_jwt_verifier verifier(*jwks, "issuer", "api");
    const string payload = R"({"iss":"issuer","aud":"api","sub":"bob","exp":2000000000})";
    const string token = make_es256(key, payload, "ec-1");

    http_jwt_claims claims;
    ASSERT_TRUE(verifier.verify(token.view(), claims, 1500000000));
    EXPECT_EQ(claims.subject, "bob");

    EXPECT_FALSE(verifier.verify(tamper_signature(token).view(), claims, 1500000000));
    EXPECT_FALSE(verifier.verify(make_es256(key, payload, "ec-unknown").view(), claims, 1500000000));
}

TEST(HttpAuthTest, SupportsAudienceArray) {
    http_jwt_verifier verifier("secret", "issuer", "api");
    const string payload = R"({"iss":"issuer","aud":["other","api"],"exp":2000000000})";
    http_jwt_claims claims;
    ASSERT_TRUE(verifier.verify(make_hs256("secret", payload).view(), claims, 1500000000));
    ASSERT_EQ(claims.audiences.size(), 2u);
    EXPECT_EQ(claims.audience, "other");

    const string single = R"({"iss":"issuer","aud":"other","exp":2000000000})";
    EXPECT_FALSE(verifier.verify(make_hs256("secret", single).view(), claims, 1500000000));

    verifier.set_audiences({"first", "second"});
    const string second = R"({"iss":"issuer","aud":"second","exp":2000000000})";
    EXPECT_TRUE(verifier.verify(make_hs256("secret", second).view(), claims, 1500000000));
}

TEST(HttpAuthTest, RejectsExpiredAndNotYetValidTokensWithSkew) {
    http_jwt_verifier verifier("secret");
    const uint64_t now = 2000000000;
    verifier.set_clock_skew(60);

    const string expired = R"({"exp":)" + to_string(now - 120) + "}";
    const string just_expired = R"({"exp":)" + to_string(now - 30) + "}";
    const string future = R"({"nbf":)" + to_string(now + 120) + R"(,"exp":)" + to_string(now + 3600) + "}";
    const string soon = R"({"nbf":)" + to_string(now + 30) + R"(,"exp":)" + to_string(now + 3600) + "}";

    http_jwt_claims claims;
    EXPECT_FALSE(verifier.verify(make_hs256("secret", expired).view(), claims, now));
    EXPECT_TRUE(verifier.verify(make_hs256("secret", just_expired).view(), claims, now));
    EXPECT_FALSE(verifier.verify(make_hs256("secret", future).view(), claims, now));
    EXPECT_TRUE(verifier.verify(make_hs256("secret", soon).view(), claims, now));
}

TEST(HttpAuthTest, RejectsNoneAndAlgorithmConfusion) {
    const string payload = R"({"iss":"issuer","aud":"api","exp":2000000000})";
    const string none_token = b64url(R"({"alg":"none"})") + "." + b64url(payload.view()) + ".";
    http_jwt_claims claims;

    http_jwt_verifier hs_verifier("secret", "issuer", "api");
    EXPECT_FALSE(hs_verifier.verify(none_token.view(), claims, 1500000000));
    EXPECT_FALSE(hs_verifier.verify(make_hs256("secret", payload).view(), claims, 3000000000));

    const auto jwks = http_jwks::parse(rsa_jwks_json().view());
    ASSERT_TRUE(jwks.has_value());
    http_jwt_verifier rsa_verifier(*jwks, "issuer", "api");
    EXPECT_FALSE(rsa_verifier.verify(make_hs256("secret", payload).view(), claims, 1500000000));

    auto key = load_rsa_private_key();
    ASSERT_TRUE(key.has_value());
    EXPECT_FALSE(hs_verifier.verify(make_rs256(*key, payload, "rsa-1").view(), claims, 1500000000));
}

TEST(HttpAuthTest, Pbkdf2HashVerifyAndRehash) {
    const auto encoded = http_password_hash::hash("correct horse", http_password_scheme::pbkdf2_sha256, 1000);
    ASSERT_TRUE(encoded.has_value());
    EXPECT_TRUE(encoded->starts_with("pbkdf2_sha256$1000$"));
    EXPECT_TRUE(http_password_hash::verify("correct horse", encoded->view()));
    EXPECT_FALSE(http_password_hash::verify("wrong horse", encoded->view()));
    EXPECT_TRUE(http_password_hash::needs_rehash(encoded->view(), 2000));
    EXPECT_FALSE(http_password_hash::needs_rehash(encoded->view(), 500));
    EXPECT_EQ(http_password_hash::scheme_of(encoded->view()), http_password_scheme::pbkdf2_sha256);
    EXPECT_TRUE(http_password_hash::needs_rehash("pbkdf2_sha256$1000$bad$bad", 500));
    EXPECT_TRUE(http_password_hash::needs_rehash("$2b$not-a-bcrypt-hash", 1));
    EXPECT_FALSE(http_password_hash::verify("correct horse", "pbkdf2_sha256$bad$c2FsdA==$aGFzaA=="));
}

TEST(HttpAuthTest, Pbkdf2MatchesKnownVector) {
    // RFC 7914 style PBKDF2-HMAC-SHA256 known-answer vector:
    // P="password", S="salt", c=1, dkLen=32.
    EXPECT_TRUE(http_password_hash::verify("password",
                                           "pbkdf2_sha256$1$c2FsdA==$Eg+2z/z4syxD5yJSVsT4N6hlSMkszDVICAWYfLcL4Xs="));
}

TEST(HttpAuthTest, BcryptHashVerifyAndRehash) {
    const auto encoded = http_password_hash::hash("correct horse", http_password_scheme::bcrypt, 4);
    ASSERT_TRUE(encoded.has_value());
    EXPECT_TRUE(encoded->starts_with("$2"));
    EXPECT_TRUE(http_password_hash::verify("correct horse", encoded->view()));
    EXPECT_FALSE(http_password_hash::verify("wrong horse", encoded->view()));
    EXPECT_TRUE(http_password_hash::needs_rehash(encoded->view(), 5));
    EXPECT_FALSE(http_password_hash::needs_rehash(encoded->view(), 4));
    EXPECT_EQ(http_password_hash::scheme_of(encoded->view()), http_password_scheme::bcrypt);
}

TEST(HttpAuthTest, Argon2idIsReportedUnsupported) {
    EXPECT_FALSE(http_password_hash::hash("secret", http_password_scheme::argon2id).has_value());
    EXPECT_FALSE(http_password_hash::hash("secret", http_password_scheme::argon2id, 3).has_value());
    const string encoded = "$argon2id$v=19$m=65536,t=3,p=4$c2FsdA$aGFzaA";
    EXPECT_EQ(http_password_hash::scheme_of(encoded.view()), http_password_scheme::argon2id);
    EXPECT_FALSE(http_password_hash::verify("secret", encoded.view()));
    EXPECT_TRUE(http_password_hash::needs_rehash(encoded.view()));
    EXPECT_FALSE(http_password_hash::verify("secret", "$argon2id$v=19$m=1,t=1,p=1$c2FsdA"));
}

TEST(HttpAuthTest, UnknownPasswordSchemeIsRejected) {
    EXPECT_EQ(http_password_hash::scheme_of("plain-text"), http_password_scheme::unknown);
    EXPECT_FALSE(http_password_hash::verify("secret", "plain-text"));
    EXPECT_TRUE(http_password_hash::needs_rehash("plain-text"));
}

TEST(HttpAuthTest, RbacGrantsRolesAndWildcard) {
    http_rbac rbac;
    rbac.grant("admin", "users:write");
    rbac.grant("admin", "users:read");
    rbac.grant("super", "*");
    EXPECT_TRUE(rbac.allowed({"admin"}, "users:write"));
    EXPECT_FALSE(rbac.allowed({"user"}, "users:write"));
    EXPECT_TRUE(rbac.allowed({"super"}, "anything"));
}

TEST(HttpAuthExtra, ParsesBasicBearerAndChallengeEdges) {
    EXPECT_FALSE(http_parse_basic("").has_value());
    EXPECT_FALSE(http_parse_basic("Basic ").has_value());
    EXPECT_FALSE(http_parse_basic("Basic").has_value());
    EXPECT_FALSE(http_parse_basic("Bearer x").has_value());
    EXPECT_FALSE(http_parse_basic(("Basic " + base64_encode("nocolon")).view()).has_value());
    const auto colon_password = http_parse_basic(("Basic " + base64_encode("user:pass:word")).view());
    ASSERT_TRUE(colon_password.has_value());
    EXPECT_EQ(colon_password->username, "user");
    EXPECT_EQ(colon_password->password, "pass:word");

    EXPECT_FALSE(http_parse_bearer("").has_value());
    EXPECT_FALSE(http_parse_bearer("Bearer ").has_value());
    EXPECT_FALSE(http_parse_bearer("Bear x").has_value());
    EXPECT_EQ(http_www_authenticate("Basic", "realm"), "Basic realm=\"realm\"");
    EXPECT_EQ(http_www_authenticate(vector<string>{}), "");
    EXPECT_EQ(http_www_authenticate(vector<string>{"", "A", "", "B"}), "A, B");
}

TEST(HttpAuthExtra, JwksParseRejectsAndSkipsInvalidEntries) {
    EXPECT_FALSE(http_jwks::parse("").has_value());
    EXPECT_FALSE(http_jwks::parse("not json").has_value());
    EXPECT_FALSE(http_jwks::parse("[]").has_value());
    EXPECT_FALSE(http_jwks::parse("{}").has_value());
    EXPECT_FALSE(http_jwks::parse(R"({"keys":1})").has_value());

    const auto parsed = http_jwks::parse(R"({"keys":[1,{},{"kty":"RSA","kid":"k1"},{"kid":"missing-kty"}]})");
    ASSERT_TRUE(parsed.has_value());
    ASSERT_EQ(parsed->keys.size(), 1u);
    EXPECT_EQ(parsed->keys[0].kid, "k1");
    EXPECT_EQ(parsed->find(""), nullptr);
    EXPECT_NE(parsed->find("k1"), nullptr);
    EXPECT_EQ(parsed->find("nope"), nullptr);
}

TEST(HttpAuthExtra, VerifierSettersMalformedTokensAndAudienceLists) {
    http_jwt_claims claims;
    const string token = make_hs256("secret", R"({"iss":"issuer","aud":"api","sub":"alice","exp":2000000000})");
    http_jwt_verifier default_verifier;
    EXPECT_FALSE(default_verifier.verify(token.view(), claims, 1000));
    EXPECT_FALSE(default_verifier.verify("only.two", claims, 1000));

    http_jwt_verifier verifier;
    EXPECT_FALSE(verifier.set_jwks_json("{}"));
    EXPECT_FALSE(verifier.set_jwks_json("not-json"));
    ASSERT_TRUE(verifier.set_jwks_json(rsa_jwks_json().view()));
    const auto rsa_key = load_rsa_private_key();
    ASSERT_TRUE(rsa_key.has_value());
    const string rs_token =
            make_rs256(*rsa_key, R"({"iss":"issuer","aud":"api","sub":"bob","exp":2000000000})", "rsa-1");
    verifier.set_issuer("issuer");
    verifier.set_audience("api");
    ASSERT_TRUE(verifier.verify(rs_token.view(), claims, 1500000000));
    EXPECT_EQ(claims.subject, "bob");

    verifier.set_issuer("other");
    EXPECT_FALSE(verifier.verify(rs_token.view(), claims, 1500000000));
    verifier.set_issuer("issuer");
    verifier.set_audience("wrong");
    EXPECT_FALSE(verifier.verify(rs_token.view(), claims, 1500000000));
    verifier.set_audience("api");
    verifier.set_audiences({"missing", "api"});
    EXPECT_TRUE(verifier.verify(rs_token.view(), claims, 1500000000));
    verifier.set_audiences({""});
    EXPECT_FALSE(verifier.verify(rs_token.view(), claims, 1500000000));

    verifier.set_secret("secret");
    verifier.set_issuer("issuer");
    verifier.set_audiences({});
    verifier.set_audience("api");
    EXPECT_TRUE(verifier.verify(token.view(), claims, 1000));

    const string unknown_alg = b64url(R"({"alg":"PS256"})") + "." + b64url(R"({})") + "." + b64url("sig");
    EXPECT_FALSE(verifier.verify(unknown_alg.view(), claims, 1000));
    const string none_alg = b64url(R"({"alg":"none"})") + "." + b64url(R"({})") + ".";
    EXPECT_FALSE(verifier.verify(none_alg.view(), claims, 1000));
    const string no_alg = b64url(R"({"typ":"JWT"})") + "." + b64url(R"({})") + ".";
    EXPECT_FALSE(verifier.verify(no_alg.view(), claims, 1000));
    const string bad_header = b64url("notjson") + "." + b64url("payload") + ".c2ln";
    EXPECT_FALSE(verifier.verify(bad_header.view(), claims, 1000));
    EXPECT_FALSE(verifier.verify(make_hs256("secret", "not-json").view(), claims, 1000));
    EXPECT_FALSE(verifier.verify(make_hs256("secret", "[]").view(), claims, 1000));
    const string bad_signature = b64url(R"({"alg":"HS256"})") + "." + b64url(R"({"sub":"x"})") + ".!!!";
    EXPECT_FALSE(verifier.verify(bad_signature.view(), claims, 1000));

    const string weird_payload =
            R"({"iss":"issuer","aud":["missing",5,"api"],"sub":"carol","roles":["admin",7,"user"],"exp":2000000000})";
    ASSERT_TRUE(verifier.verify(make_hs256("secret", weird_payload).view(), claims, 1000));
    EXPECT_EQ(claims.audience, "missing");
    ASSERT_EQ(claims.audiences.size(), 2u);
    EXPECT_EQ(claims.audiences[0], "missing");
    EXPECT_EQ(claims.audiences[1], "api");
    ASSERT_EQ(claims.roles.size(), 2u);
    EXPECT_EQ(claims.roles[0], "admin");
    EXPECT_EQ(claims.roles[1], "user");
    EXPECT_EQ(claims.expires_at.count(), 2000000000);
}

TEST(HttpAuthExtra, Pbkdf2IterationBounds) {
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$0$c2FsdA==$ZGlnZXN0"));
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$0000$c2FsdA==$ZGlnZXN0"));
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$10000001$c2FsdA==$ZGlnZXN0"));
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$4294967295$c2FsdA==$ZGlnZXN0"));
    EXPECT_FALSE(http_password_hash::hash("pw", http_password_scheme::pbkdf2_sha256, 10000001).has_value());
    EXPECT_FALSE(http_password_hash::needs_rehash("pbkdf2_sha256$10000000$c2FsdA==$ZGlnZXN0", 10000000));
    EXPECT_TRUE(http_password_hash::needs_rehash("pbkdf2_sha256$10000000$c2FsdA==$ZGlnZXN0", 10000001));
    const auto small = http_password_hash::hash("pw", http_password_scheme::pbkdf2_sha256, 1);
    ASSERT_TRUE(small.has_value());
    EXPECT_TRUE(http_password_hash::verify("pw", small->view()));
}

TEST(HttpAuthExtra, PasswordHashErrorPaths) {
    EXPECT_FALSE(http_password_hash::hash("pw", http_password_scheme::pbkdf2_sha256, 10000001).has_value());
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$1000$abc"));
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$1000$abc$def$ghi"));
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$$c2FsdA==$ZGlnZXN0"));
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$10000001$c2FsdA==$ZGlnZXN0"));
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$1000$$"));
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$1000$!!!$!!!"));

    EXPECT_TRUE(http_password_hash::needs_rehash("pbkdf2_sha256$1000$abc"));
    EXPECT_TRUE(http_password_hash::needs_rehash("pbkdf2_sha256$abc$c2FsdA==$ZGlnZXN0"));
    EXPECT_TRUE(http_password_hash::needs_rehash("pbkdf2_sha256$10000001$c2FsdA==$ZGlnZXN0"));
    EXPECT_TRUE(http_password_hash::needs_rehash("pbkdf2_sha256$1000$$"));
    EXPECT_TRUE(http_password_hash::needs_rehash("$2a$"));
    EXPECT_TRUE(http_password_hash::needs_rehash("$2b$12$short"));
    EXPECT_TRUE(http_password_hash::needs_rehash("not-a-hash"));
}

TEST(HttpAuthExtended, JwksSelectionFiltersAmbiguityAndMalformedKeys) {
    auto key = load_rsa_private_key();
    ASSERT_TRUE(key.has_value());
    const string payload = R"({"iss":"issuer","aud":"api","sub":"alice","exp":2000000000})";
    const string modulus = string(rsa_modulus_b64);
    const string exponent = string(rsa_exponent_b64);

    {
        const string json = R"({"keys":[{"kty":"RSA","kid":"rsa-1","alg":"RS512","use":"sig","n":")" + modulus +
                            R"(","e":")" + exponent + R"("}]})";
        const auto jwks = http_jwks::parse(json.view());
        ASSERT_TRUE(jwks.has_value());
        http_jwt_verifier verifier(*jwks, "issuer", "api");
        http_jwt_claims claims;
        EXPECT_FALSE(verifier.verify(make_rs256(*key, payload, "rsa-1").view(), claims, 1500000000));
    }
    {
        const string json = R"({"keys":[{"kty":"RSA","kid":"rsa-1","alg":"RS256","use":"enc","n":")" + modulus +
                            R"(","e":")" + exponent + R"("}]})";
        const auto jwks = http_jwks::parse(json.view());
        ASSERT_TRUE(jwks.has_value());
        http_jwt_verifier verifier(*jwks, "issuer", "api");
        http_jwt_claims claims;
        EXPECT_FALSE(verifier.verify(make_rs256(*key, payload, "rsa-1").view(), claims, 1500000000));
    }
    {
        const string json = R"({"keys":[{"kty":"RSA","kid":"rsa-1","alg":"RS256","use":"sig","n":")" + modulus +
                            R"(","e":")" + exponent +
                            R"("},{"kty":"RSA","kid":"rsa-2","alg":"RS256","use":"sig","n":")" + modulus +
                            R"(","e":")" + exponent + R"("}]})";
        const auto jwks = http_jwks::parse(json.view());
        ASSERT_TRUE(jwks.has_value());
        http_jwt_verifier verifier(*jwks, "issuer", "api");
        http_jwt_claims claims;
        EXPECT_FALSE(verifier.verify(make_rs256(*key, payload, "").view(), claims, 1500000000));
        EXPECT_TRUE(verifier.verify(make_rs256(*key, payload, "rsa-2").view(), claims, 1500000000));
        EXPECT_EQ(claims.subject, "alice");
    }
    {
        const string json =
                R"({"keys":[{"kty":"RSA","kid":"rsa-1","n":")" + modulus + R"(","e":")" + exponent + R"("}]})";
        const auto jwks = http_jwks::parse(json.view());
        ASSERT_TRUE(jwks.has_value());
        http_jwt_verifier verifier(*jwks, "issuer", "api");
        http_jwt_claims claims;
        EXPECT_TRUE(verifier.verify(make_rs256(*key, payload, "").view(), claims, 1500000000));
        EXPECT_TRUE(verifier.verify(make_rs256(*key, payload, "rsa-1").view(), claims, 1500000000));
    }
    {
        const string empty_modulus = R"({"keys":[{"kty":"RSA","kid":"r","alg":"RS256","n":"","e":"AQAB"}]})";
        const string empty_exponent =
                R"({"keys":[{"kty":"RSA","kid":"r","alg":"RS256","n":")" + modulus + R"(","e":""}]})";
        const string invalid_modulus = R"({"keys":[{"kty":"RSA","kid":"r","alg":"RS256","n":"AAAA","e":"AQAB"}]})";
        const string cases[] = {empty_modulus, empty_exponent, invalid_modulus};
        for (const auto& json: cases) {
            const auto jwks = http_jwks::parse(json.view());
            ASSERT_TRUE(jwks.has_value());
            http_jwt_verifier verifier(*jwks, "issuer", "api");
            http_jwt_claims claims;
            EXPECT_FALSE(verifier.verify(make_rs256(*key, payload, "r").view(), claims, 1500000000));
        }
    }
    {
        const byte_vector raw_modulus = base64::decode_url(rsa_modulus_b64);
        string padded_modulus;
        padded_modulus.push_back('\0');
        padded_modulus += string(reinterpret_cast<const char*>(raw_modulus.data()), raw_modulus.size());
        const string padded_b64 = b64url(padded_modulus.view());
        const string json = R"({"keys":[{"kty":"RSA","kid":"rsa-1","alg":"RS256","n":")" + padded_b64 + R"(","e":")" +
                            exponent + R"("}]})";
        const auto jwks = http_jwks::parse(json.view());
        ASSERT_TRUE(jwks.has_value());
        http_jwt_verifier verifier(*jwks, "issuer", "api");
        http_jwt_claims claims;
        EXPECT_TRUE(verifier.verify(make_rs256(*key, payload, "rsa-1").view(), claims, 1500000000));
    }
}

TEST(HttpAuthExtended, Es256KeyShapeAndPointValidation) {
    const ec_private_key key = ec_private_key::generate(ec_curve::secp256r1);
    ASSERT_TRUE(key.is_valid());
    const string payload = R"({"iss":"issuer","aud":"api","sub":"bob","exp":2000000000})";
    const string signature_token = make_es256(key, payload, "ec-bad");

    const string short_x = b64url(string_view("x"));
    const string short_y = b64url(string_view("y"));
    const string oversized_bytes(33, 'x');
    const string point_x_bytes(32, '\x01');
    const string point_y_bytes(32, '\x02');
    const string long_x = b64url(oversized_bytes.view());
    const string point_x = b64url(point_x_bytes.view());
    const string point_y = b64url(point_y_bytes.view());

    const string wrong_curve = R"({"keys":[{"kty":"EC","kid":"ec-bad","alg":"ES256","use":"sig","crv":"P-384","x":")" +
                               short_x + R"(","y":")" + short_y + R"("}]})";
    const string oversized_x = R"({"keys":[{"kty":"EC","kid":"ec-bad","alg":"ES256","use":"sig","crv":"P-256","x":")" +
                               long_x + R"(","y":")" + short_y + R"("}]})";
    const string invalid_point =
            R"({"keys":[{"kty":"EC","kid":"ec-bad","alg":"ES256","use":"sig","crv":"P-256","x":")" + point_x +
            R"(","y":")" + point_y + R"("}]})";
    const string cases[] = {wrong_curve, oversized_x, invalid_point};
    for (const auto& json: cases) {
        const auto jwks = http_jwks::parse(json.view());
        ASSERT_TRUE(jwks.has_value());
        http_jwt_verifier verifier(*jwks, "issuer", "api");
        http_jwt_claims claims;
        EXPECT_FALSE(verifier.verify(signature_token.view(), claims, 1500000000));
    }
}

TEST(HttpAuthExtended, SetJwksReplacesKeysAndBcryptRejectsInvalidCost) {
    auto key = load_rsa_private_key();
    ASSERT_TRUE(key.has_value());
    const auto jwks = http_jwks::parse(rsa_jwks_json().view());
    ASSERT_TRUE(jwks.has_value());

    http_jwt_verifier verifier;
    verifier.set_jwks(*jwks);
    verifier.set_issuer("issuer");
    verifier.set_audience("api");
    const string payload = R"({"iss":"issuer","aud":"api","sub":"carol","exp":2000000000})";
    http_jwt_claims claims;
    ASSERT_TRUE(verifier.verify(make_rs256(*key, payload, "rsa-1").view(), claims, 1500000000));
    EXPECT_EQ(claims.subject, "carol");

    EXPECT_FALSE(http_password_hash::hash("pw", http_password_scheme::bcrypt, 3).has_value());
    EXPECT_FALSE(http_password_hash::hash("pw", http_password_scheme::bcrypt, 32).has_value());
}

TEST(HttpAuthExtra, JsonFieldShapeVariantsAndHeaderNonObject) {
    const auto string_fields = http_jwks::parse(
            R"({"keys":[{"kty":5,"kid":true,"alg":[],"use":{},"n":"abc","e":"AQAB"},
                        {"kty":"RSA","kid":"k","alg":7,"use":[],"n":"abc","e":"AQAB"}]})");
    ASSERT_TRUE(string_fields.has_value());
    ASSERT_EQ(string_fields->keys.size(), 1u);
    EXPECT_EQ(string_fields->keys[0].kid, "k");
    EXPECT_TRUE(string_fields->keys[0].alg.empty());
    EXPECT_TRUE(string_fields->keys[0].use.empty());

    http_jwt_verifier verifier("secret", "issuer", "api");
    http_jwt_claims claims;
    const string non_object_header = b64url("[]") + "." + b64url(R"({"iss":"issuer","aud":"api"})") + "." + b64url("x");
    EXPECT_FALSE(verifier.verify(non_object_header.view(), claims, 1500000000));

    const string numeric_audience = R"({"iss":"issuer","aud":5})";
    EXPECT_FALSE(verifier.verify(make_hs256("secret", numeric_audience).view(), claims, 1500000000));
    const string null_audience = R"({"iss":"issuer","aud":null})";
    EXPECT_FALSE(verifier.verify(make_hs256("secret", null_audience).view(), claims, 1500000000));

    http_jwt_verifier unchecked("secret", "issuer");
    const string non_array_roles = R"({"iss":"issuer","roles":"admin","exp":2000000000})";
    ASSERT_TRUE(unchecked.verify(make_hs256("secret", non_array_roles).view(), claims, 1500000000));
    EXPECT_TRUE(claims.roles.empty());
}

TEST(HttpAuthExtra, AudienceArrayCoversWideVectorGrowth) {
    http_jwt_verifier verifier;
    verifier.set_secret("secret");
    verifier.set_issuer("issuer");
    verifier.set_audiences({"e"});
    const string payload = R"({"iss":"issuer","aud":["a","b","c","d","e"],"exp":2000000000})";
    http_jwt_claims claims;
    ASSERT_TRUE(verifier.verify(make_hs256("secret", payload).view(), claims, 1500000000));
    ASSERT_EQ(claims.audiences.size(), 5u);
    EXPECT_EQ(claims.audiences[0], "a");
    EXPECT_EQ(claims.audiences[4], "e");
    EXPECT_EQ(claims.audience, "a");
}

TEST(HttpAuthExtended, Es256ShortCoordinatePaddingAndSignatureLength) {
    const ec_private_key key = ec_private_key::generate(ec_curve::secp256r1);
    ASSERT_TRUE(key.is_valid());
    const string payload = R"({"iss":"issuer","aud":"api","sub":"bob","exp":2000000000})";

    const string short_x_bytes(31, '\x01');
    const string short_y_bytes(31, '\x02');
    const string short_x = b64url(short_x_bytes.view());
    const string short_y = b64url(short_y_bytes.view());
    const string padded_jwks = R"({"keys":[{"kty":"EC","kid":"ec-pad","alg":"ES256","use":"sig","crv":"P-256","x":")" +
                               short_x + R"(","y":")" + short_y + R"("}]})";
    {
        const auto jwks = http_jwks::parse(padded_jwks.view());
        ASSERT_TRUE(jwks.has_value());
        http_jwt_verifier verifier(*jwks, "issuer", "api");
        const string header = b64url(R"({"alg":"ES256","kid":"ec-pad"})");
        const string signing = header + "." + b64url(payload.view());
        const string signature(64, '\0');
        const string token = signing + "." + b64url(signature.view());
        http_jwt_claims claims;
        EXPECT_FALSE(verifier.verify(token.view(), claims, 1500000000));
    }
    {
        const string long_y_bytes(33, '\x03');
        const string long_y = b64url(long_y_bytes.view());
        const string long_x = b64url(string(32, '\x04').view());
        const string jwks_json = R"({"keys":[{"kty":"EC","kid":"ec-y","alg":"ES256","use":"sig","crv":"P-256","x":")" +
                                 long_x + R"(","y":")" + long_y + R"("}]})";
        const auto jwks = http_jwks::parse(jwks_json.view());
        ASSERT_TRUE(jwks.has_value());
        http_jwt_verifier verifier(*jwks, "issuer", "api");
        const string header = b64url(R"({"alg":"ES256","kid":"ec-y"})");
        const string signing = header + "." + b64url(payload.view());
        const string signature(64, '\0');
        const string token = signing + "." + b64url(signature.view());
        http_jwt_claims claims;
        EXPECT_FALSE(verifier.verify(token.view(), claims, 1500000000));
    }
    {
        const auto jwks = http_jwks::parse(ec_jwks_json(key.public_key(), "ec-short-sig").view());
        ASSERT_TRUE(jwks.has_value());
        http_jwt_verifier verifier(*jwks, "issuer", "api");
        const string header = b64url(R"({"alg":"ES256","kid":"ec-short-sig"})");
        const string signing = header + "." + b64url(payload.view());
        const string signature(63, '\x05');
        const string token = signing + "." + b64url(signature.view());
        http_jwt_claims claims;
        EXPECT_FALSE(verifier.verify(token.view(), claims, 1500000000));
    }
}

TEST(HttpAuthExtra, BearerRejectsLongerNonBearerHeader) {
    EXPECT_FALSE(http_parse_bearer("Basic abcdef").has_value());
    EXPECT_FALSE(http_parse_bearer("BearerX abcdef").has_value());
    EXPECT_FALSE(http_parse_bearer("BearerToken").has_value());
}

TEST(HttpAuthExtra, RbacMissingPermissionsAndRepeatedGrants) {
    http_rbac rbac;
    rbac.grant("editor", "read");
    rbac.grant("editor", "write");
    rbac.grant("editor", "delete");
    rbac.grant("editor", "publish");
    EXPECT_TRUE(rbac.allowed({"editor"}, "publish"));
    EXPECT_FALSE(rbac.allowed({"editor"}, "unknown"));
    EXPECT_FALSE(rbac.allowed({"missing"}, "read"));
    EXPECT_FALSE(rbac.allowed({}, "read"));
}

TEST(HttpAuthExtra, PasswordSchemeAliasesAndEmptyEncodedParts) {
    EXPECT_EQ(http_password_hash::scheme_of("$2y$12$short"), http_password_scheme::bcrypt);
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$1$c2FsdA==$"));
    EXPECT_FALSE(http_password_hash::verify("pw", "pbkdf2_sha256$1$$ZGlnZXN0"));
    EXPECT_TRUE(http_password_hash::verify("password",
                                           "pbkdf2_sha256$1$c2FsdA==$Eg+2z/z4syxD5yJSVsT4N6hlSMkszDVICAWYfLcL4Xs="));
    EXPECT_TRUE(http_password_hash::needs_rehash("pbkdf2_sha256$1$c2FsdA==$", 1));
    EXPECT_TRUE(http_password_hash::needs_rehash("pbkdf2_sha256$1$$ZGlnZXN0", 1));

    const auto pbkdf2 = http_password_hash::hash("pw", http_password_scheme::pbkdf2_sha256, 1);
    ASSERT_TRUE(pbkdf2.has_value());
    EXPECT_TRUE(http_password_hash::needs_rehash(pbkdf2->view()));
    EXPECT_FALSE(http_password_hash::needs_rehash(pbkdf2->view(), 1));

    const auto bcrypt = http_password_hash::hash("pw", http_password_scheme::bcrypt, 4);
    ASSERT_TRUE(bcrypt.has_value());
    EXPECT_TRUE(http_password_hash::needs_rehash(bcrypt->view()));
    EXPECT_FALSE(http_password_hash::needs_rehash(bcrypt->view(), 4));
}

TEST(HttpAuthExtra, PasswordHashDefaultWorkFactors) {
    const auto pbkdf2 = http_password_hash::hash("pw", http_password_scheme::pbkdf2_sha256);
    ASSERT_TRUE(pbkdf2.has_value());
    EXPECT_TRUE(pbkdf2->starts_with("pbkdf2_sha256$210000$"));
    const auto bcrypt = http_password_hash::hash("pw", http_password_scheme::bcrypt);
    ASSERT_TRUE(bcrypt.has_value());
    EXPECT_TRUE(bcrypt->starts_with("$2"));
    EXPECT_TRUE(bcrypt->contains("$12$"));
}

TEST(HttpAuthSecurity, ExpiryClaimIsMandatoryAndStrictlyNumeric) {
    http_jwt_verifier verifier("secret", "issuer", "api");
    http_jwt_claims claims;
    const auto check = [&](const string& payload, const bool expected) {
        const string token = make_hs256("secret", payload);
        EXPECT_EQ(verifier.verify(token.view(), claims, 1500000000), expected);
    };
    check(R"({"iss":"issuer","aud":"api","sub":"alice"})", false);
    check(R"({"iss":"issuer","aud":"api","sub":"alice","exp":"2000000000"})", false);
    check(R"({"iss":"issuer","aud":"api","sub":"alice","exp":2000000000.5})", false);
    check(R"({"iss":"issuer","aud":"api","sub":"alice","exp":-1})", false);
    check(R"({"iss":"issuer","aud":"api","sub":"alice","exp":0})", false);
    check(R"({"iss":"issuer","aud":"api","sub":"alice","exp":2000000000,"nbf":"1000"})", false);
    check(R"({"iss":"issuer","aud":"api","sub":"alice","exp":2000000000,"iat":true})", false);
    check(R"({"iss":"issuer","aud":"api","sub":"alice","exp":2000000000})", true);
}

TEST(HttpAuthSecurity, AuthSchemeMatchingIsCaseInsensitive) {
    const auto basic = http_parse_basic(("bAsIc " + base64_encode("alice:s3cr3t")).view());
    ASSERT_TRUE(basic.has_value());
    EXPECT_EQ(basic->username, "alice");
    EXPECT_EQ(basic->password, "s3cr3t");

    const auto bearer = http_parse_bearer("bearer abc.def.ghi");
    ASSERT_TRUE(bearer.has_value());
    EXPECT_EQ(*bearer, "abc.def.ghi");
}
