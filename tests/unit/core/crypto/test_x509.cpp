#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/core/file/file.hpp>
#include <gtest/gtest.h>
#include "../../../helper/utils.hpp"
using namespace neforce;

namespace {
    byte_vector length_bytes(size_t length) {
        byte_vector out;
        if (length < 0x80) {
            out.push_back(byte_t(length));
            return out;
        }
        byte_t reversed[4];
        size_t count = 0;
        while (length != 0) {
            reversed[count++] = byte_t(length & 0xFF);
            length >>= 8;
        }
        out.push_back(byte_t(0x80 | count));
        for (size_t i = count; i > 0; --i) {
            out.push_back(reversed[i - 1]);
        }
        return out;
    }

    byte_vector tlv(byte_t tag, const byte_vector& content) {
        byte_vector out;
        out.push_back(tag);
        const byte_vector length = length_bytes(content.size());
        for (byte_t b: length) {
            out.push_back(b);
        }
        for (byte_t b: content) {
            out.push_back(b);
        }
        return out;
    }

    byte_vector ascii(const string_view text) {
        byte_vector out;
        for (size_t i = 0; i < text.size(); ++i) {
            out.push_back(static_cast<byte_t>(text[i]));
        }
        return out;
    }

    byte_vector sequence(const vector<byte_vector>& parts) {
        byte_vector content;
        for (const byte_vector& part: parts) {
            for (byte_t b: part) {
                content.push_back(b);
            }
        }
        return tlv(0x30, content);
    }

    byte_vector oid_tlv(const byte_vector& content) { return tlv(0x06, content); }

    byte_vector sha256_rsa_algorithm() {
        static const byte_vector content = from_hex("2a864886f70d01010b").value();
        byte_vector parts;
        const byte_vector encoded = oid_tlv(content);
        for (byte_t b: encoded) {
            parts.push_back(b);
        }
        const byte_vector null_value = tlv(0x05, {});
        for (byte_t b: null_value) {
            parts.push_back(b);
        }
        return sequence({parts});
    }

    byte_vector time_element(byte_t tag, const string_view text) { return tlv(tag, ascii(text)); }

    byte_vector extension(const byte_vector& encoded_oid, const byte_vector& value, bool critical) {
        vector<byte_vector> parts;
        parts.push_back(oid_tlv(encoded_oid));
        if (critical) {
            parts.push_back(tlv(0x01, {0xFF}));
        }
        parts.push_back(tlv(0x04, value));
        return sequence(parts);
    }

    byte_vector certificate_with(const byte_vector& not_before, const byte_vector& not_after,
                                 const vector<byte_vector>& extensions = {}) {
        const byte_vector algorithm = sha256_rsa_algorithm();
        vector<byte_vector> tbs_parts;
        tbs_parts.push_back(tlv(0xA0, tlv(0x02, {0x02})));
        tbs_parts.push_back(tlv(0x02, {0x01}));
        tbs_parts.push_back(algorithm);
        tbs_parts.push_back(sequence({}));
        tbs_parts.push_back(sequence({not_before, not_after}));
        tbs_parts.push_back(sequence({}));
        tbs_parts.push_back(sequence({}));
        if (!extensions.empty()) {
            byte_vector encoded_extensions;
            for (const byte_vector& item: extensions) {
                for (byte_t b: item) {
                    encoded_extensions.push_back(b);
                }
            }
            tbs_parts.push_back(tlv(0xA3, sequence({encoded_extensions})));
        }
        byte_vector all;
        const byte_vector tbs = sequence(tbs_parts);
        for (byte_t b: tbs) {
            all.push_back(b);
        }
        for (byte_t b: algorithm) {
            all.push_back(b);
        }
        const byte_vector signature = tlv(0x03, {0x00, 0x01, 0x02});
        for (byte_t b: signature) {
            all.push_back(b);
        }
        return tlv(0x30, all);
    }

    optional<x509_cert> parse_with_times(const byte_t tag, const string_view not_before, const string_view not_after) {
        const byte_vector der = certificate_with(time_element(tag, not_before), time_element(tag, not_after));
        return x509_cert::parse(const_byte_view(der.data(), der.size()));
    }

    byte_vector general_name(byte_t tag, const byte_vector& content) { return tlv(tag, content); }

    optional<x509_cert> parse_with_san(const byte_vector& san_sequence) {
        static const byte_vector san_oid = from_hex("551d11").value();
        const byte_vector ext = extension(san_oid, san_sequence, false);
        const byte_vector der =
                certificate_with(time_element(0x17, "261130221904Z"), time_element(0x17, "361127221904Z"), {ext});
        return x509_cert::parse(const_byte_view(der.data(), der.size()));
    }

    optional<x509_cert> read_crypto_fixture(const string_view name) {
        string relative = "tests/resource/crypto/";
        relative += name;
        const byte_vector pem = read_file(relative.view());
        if (pem.empty()) {
            return none;
        }
        return x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    }
} // namespace


TEST(X509Test, ParsesRepositoryCertificate) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP() << "tests/resource/test-server.crt not found";
    }
    const string_view text(reinterpret_cast<const char*>(pem.data()), pem.size());
    const optional<pem_block> block = pem_decode(text);
    ASSERT_TRUE(block.has_value());
    const optional<x509_cert> certificate = x509_cert::parse(const_byte_view(block->der.data(), block->der.size()));
    ASSERT_TRUE(certificate.has_value());
    EXPECT_EQ(certificate->version(), 3u);
    EXPECT_EQ(certificate->subject().to_string(), string_view("CN=localhost"));
    EXPECT_EQ(certificate->issuer().to_string(), string_view("CN=localhost"));
    EXPECT_FALSE(certificate->serial_number().empty());
    EXPECT_TRUE(certificate->is_ca());
    EXPECT_TRUE(certificate->is_self_signed());
    EXPECT_TRUE(certificate->subject_public_key().is_valid());
    ASSERT_EQ(certificate->dns_names().size(), 1u);
    EXPECT_EQ(certificate->dns_names()[0], string_view("localhost"));
    ASSERT_EQ(certificate->ip_addresses().size(), 1u);
    EXPECT_EQ(certificate->ip_addresses()[0], string_view("127.0.0.1"));
    EXPECT_TRUE(certificate->verify_signature(*certificate));
}

TEST(X509Test, TimeValidityIsOrdered) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP();
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    EXPECT_LT(certificate->not_before(), certificate->not_after());
}

TEST(X509Test, PemRoundTrip) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP();
    }
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(pem.data()), pem.size()));
    ASSERT_TRUE(certificate.has_value());
    const string encoded = certificate->pem();
    EXPECT_NE(encoded.find("BEGIN CERTIFICATE"), string::npos);
    const optional<x509_cert> again = x509_cert::parse_pem(encoded.view());
    ASSERT_TRUE(again.has_value());
    EXPECT_EQ(to_hex(again->der()), to_hex(certificate->der()));
}

TEST(X509Test, RejectsTrailingData) {
    const byte_vector pem = read_file("tests/resource/test-server.crt");
    if (pem.empty()) {
        GTEST_SKIP();
    }
    string_view cursor(reinterpret_cast<const char*>(pem.data()), pem.size());
    const optional<pem_block> block = pem_decode_next(cursor);
    ASSERT_TRUE(block.has_value());
    byte_vector extended(block->der.begin(), block->der.end());
    const byte_t trailing[] = {0xDE, 0xAD, 0xBE, 0xEF};
    extended.insert(extended.end(), trailing, trailing + 4);
    EXPECT_FALSE(x509_cert::parse(const_byte_view(extended.data(), extended.size())).has_value());
}

TEST(X509Test, RejectsMalformedData) {
    EXPECT_FALSE(x509_cert::parse(const_byte_view()).has_value());
    EXPECT_FALSE(x509_cert::parse_pem(string_view("garbage")).has_value());
    byte_vector der = from_hex("3003020101").value();
    EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
}

TEST(X509Test, AcceptsStrictUtcAndGeneralizedTimes) {
    EXPECT_TRUE(parse_with_times(0x17, "261130221904Z", "361127221904Z").has_value());
    EXPECT_TRUE(parse_with_times(0x17, "2611302219Z", "3611272219Z").has_value());
    EXPECT_TRUE(parse_with_times(0x18, "20261130221904Z", "20361127221904Z").has_value());
    EXPECT_TRUE(parse_with_times(0x18, "20240229221904Z", "20240301221904Z").has_value());
}

TEST(X509Test, RejectsMalformedTimes) {
    constexpr string_view invalid[] = {
            "261130221904",   // missing Z
            "261130221904ZZ", // trailing character
            "260230221904Z",  // February 30
            "261330221904Z",  // month 13
            "261130241904Z",  // hour 24
            "261130226004Z",  // minute 60
            "261130221960Z",  // second 60
            "230229221904Z",  // February 29 in a non-leap year
            "2611302219040Z", // too many digits
            "2611302219Z0",   // Z in the wrong place
            "20261130221904", // GeneralizedTime without Z
            "20261130221904ZZ", "20261330221904Z", "2026113022190Z",
    };
    for (const string_view value: invalid) {
        const byte_t tag = value.size() >= 15 ? 0x18 : 0x17;
        EXPECT_FALSE(parse_with_times(tag, value, value).has_value()) << string(value.data(), value.size()).data();
    }
}

TEST(X509Test, SubjectAltNameValidation) {
    const byte_vector valid_dns = sequence({tlv(0x82, ascii("example.com"))});
    const optional<x509_cert> good = parse_with_san(valid_dns);
    ASSERT_TRUE(good.has_value());
    ASSERT_EQ(good->dns_names().size(), 1u);
    EXPECT_EQ(good->dns_names()[0], string_view("example.com"));

    EXPECT_FALSE(parse_with_san(sequence({tlv(0x82, {})})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x82, {0x61, 0x00, 0x62})})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x82, {0x61, 0x01, 0x62})})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x82, ascii("bad name"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x87, {1, 2, 3})})).has_value());

    const optional<x509_cert> ipv4 = parse_with_san(sequence({tlv(0x87, {192, 168, 0, 1})}));
    ASSERT_TRUE(ipv4.has_value());
    ASSERT_EQ(ipv4->ip_addresses().size(), 1u);
    EXPECT_EQ(ipv4->ip_addresses()[0], string_view("192.168.0.1"));

    byte_vector ipv6(16, 0);
    ipv6[15] = 1;
    const optional<x509_cert> canonical = parse_with_san(sequence({tlv(0x87, ipv6)}));
    ASSERT_TRUE(canonical.has_value());
    ASSERT_EQ(canonical->ip_addresses().size(), 1u);
    EXPECT_EQ(canonical->ip_addresses()[0], string_view("::1"));
}

TEST(X509Test, VerifiesRsaPssWithDeclaredSaltLength) {
    for (const char* name: {"pss20.crt", "pss32.crt"}) {
        const optional<x509_cert> certificate = read_crypto_fixture(name);
        if (!certificate) {
            GTEST_SKIP() << "crypto fixture not found";
        }
        EXPECT_TRUE(certificate->verify_signature(*certificate)) << name;
        EXPECT_TRUE(certificate->is_self_signed()) << name;
    }
}

TEST(X509Test, VerifiesRsaPssWithDistinctMgfDigest) {
    const optional<x509_cert> certificate = read_crypto_fixture("pss_mgf_mismatch.crt");
    if (!certificate) {
        GTEST_SKIP() << "crypto fixture not found";
    }
    EXPECT_TRUE(certificate->verify_signature(*certificate));
    EXPECT_TRUE(certificate->is_self_signed());
}

TEST(X509Test, VerifiesRsaPssSha1AndDefaultParameters) {
    for (const char* name: {"pss_sha1.crt", "pss_mgf_sha1.crt"}) {
        const optional<x509_cert> certificate = read_crypto_fixture(name);
        if (!certificate) {
            GTEST_SKIP() << "crypto fixture not found";
        }
        EXPECT_TRUE(certificate->verify_signature(*certificate)) << name;
        EXPECT_TRUE(certificate->is_self_signed()) << name;
    }
}


TEST(X509Test, ParsePemRequiresCertificateLabel) {
    const byte_vector der = from_hex("3003020101").value();
    const string private_pem = pem_encode("PRIVATE KEY", const_byte_view(der.data(), der.size()));
    EXPECT_FALSE(x509_cert::parse_pem(private_pem.view()).has_value());
    const string certificate_pem = pem_encode("CERTIFICATE", const_byte_view(der.data(), der.size()));
    EXPECT_FALSE(x509_cert::parse_pem(certificate_pem.view()).has_value());
}


TEST(X509Test, RejectsOuterInnerSignatureAlgorithmMismatch) {
    const byte_vector inner = sha256_rsa_algorithm();
    const byte_vector ecdsa_oid = from_hex("2a8648ce3d040302").value();
    const byte_vector outer = sequence({oid_tlv(ecdsa_oid)});
    vector<byte_vector> tbs_parts;
    tbs_parts.push_back(tlv(0xA0, tlv(0x02, {0x02})));
    tbs_parts.push_back(tlv(0x02, {0x01}));
    tbs_parts.push_back(inner);
    tbs_parts.push_back(sequence({}));
    tbs_parts.push_back(sequence({time_element(0x17, "261130221904Z"), time_element(0x17, "361127221904Z")}));
    tbs_parts.push_back(sequence({}));
    tbs_parts.push_back(sequence({}));
    byte_vector body;
    const byte_vector tbs = sequence(tbs_parts);
    for (byte_t b: tbs) {
        body.push_back(b);
    }
    for (byte_t b: outer) {
        body.push_back(b);
    }
    const byte_vector signature = tlv(0x03, {0x00, 0x01, 0x02});
    for (byte_t b: signature) {
        body.push_back(b);
    }
    const byte_vector der = tlv(0x30, body);
    EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
}
