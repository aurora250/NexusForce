#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/core/file/file.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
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

    byte_vector name_attribute(const byte_vector& encoded_oid, const byte_t tag, const byte_vector& value) {
        return sequence({oid_tlv(encoded_oid), tlv(tag, value)});
    }

    byte_vector name_rdn(const vector<byte_vector>& attributes) {
        byte_vector content;
        for (const byte_vector& attribute: attributes) {
            for (const byte_t value: attribute) {
                content.push_back(value);
            }
        }
        return tlv(0x31, content);
    }

    byte_vector utf16be_ascii(const string_view text) {
        byte_vector out;
        for (const char character: text) {
            out.push_back(0);
            out.push_back(static_cast<byte_t>(character));
        }
        return out;
    }

    byte_vector certificate_with_subject_name(const byte_vector& subject_name) {
        const byte_vector algorithm = sha256_rsa_algorithm();
        vector<byte_vector> tbs_parts;
        tbs_parts.push_back(tlv(0xA0, tlv(0x02, {0x02})));
        tbs_parts.push_back(tlv(0x02, {0x01}));
        tbs_parts.push_back(algorithm);
        tbs_parts.push_back(sequence({}));
        tbs_parts.push_back(sequence({time_element(0x17, "261130221904Z"), time_element(0x17, "361127221904Z")}));
        tbs_parts.push_back(subject_name);
        tbs_parts.push_back(sequence({}));
        byte_vector all;
        const byte_vector tbs = sequence(tbs_parts);
        for (const byte_t value: tbs) {
            all.push_back(value);
        }
        for (const byte_t value: algorithm) {
            all.push_back(value);
        }
        const byte_vector signature = tlv(0x03, {0x00, 0x01, 0x02});
        for (const byte_t value: signature) {
            all.push_back(value);
        }
        return tlv(0x30, all);
    }

    optional<x509_cert> parse_with_subject_name(const byte_vector& subject_name) {
        const byte_vector der = certificate_with_subject_name(subject_name);
        return x509_cert::parse(const_byte_view(der.data(), der.size()));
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

    optional<x509_cert> parse_with_excluded_name_constraint(const byte_t base_tag, const string_view base_text) {
        static const byte_vector name_constraints_oid = from_hex("551d1e").value();
        const byte_vector subtree = sequence({tlv(base_tag, ascii(base_text))});
        const byte_vector constraints = sequence({tlv(0xA1, subtree)});
        const byte_vector ext = extension(name_constraints_oid, constraints, true);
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

TEST(X509Test, DecodesDistinguishedNameCharacterSets) {
    const byte_vector cn_oid = from_hex("550403").value();
    const byte_vector email_oid = from_hex("2a864886f70d010901").value();
    const byte_vector utf8_chinese = from_hex("e5bca0e4b889").value();
    const byte_vector bmp_chinese = from_hex("5f204e09").value();
    const byte_vector universal_zurich = from_hex("0000005a000000fc00000072000000690000006300000068").value();
    const byte_vector t61_cafe = {0x63, 0x61, 0x66, 0xE9};

    const auto parse_name = [&](const byte_vector& oid, const byte_t tag, const byte_vector& value) {
        return parse_with_subject_name(sequence({name_rdn({name_attribute(oid, tag, value)})}));
    };
    const auto expected = [](const char* prefix, const byte_vector& value) {
        string result(prefix);
        result.append(reinterpret_cast<const char*>(value.data()), value.size());
        return result;
    };

    const auto utf8_cert = parse_name(cn_oid, 0x0C, utf8_chinese);
    ASSERT_TRUE(utf8_cert.has_value());
    EXPECT_EQ(utf8_cert->subject().common_name(), expected("", utf8_chinese));
    EXPECT_EQ(utf8_cert->subject().to_string(), expected("CN=", utf8_chinese));

    const auto bmp_cert = parse_name(cn_oid, 0x1E, bmp_chinese);
    ASSERT_TRUE(bmp_cert.has_value());
    EXPECT_EQ(bmp_cert->subject().common_name(), expected("", utf8_chinese));
    EXPECT_EQ(bmp_cert->subject().to_string(), expected("CN=", utf8_chinese));

    const byte_vector universal_expected = from_hex("5ac3bc72696368").value();
    const auto universal_cert = parse_name(cn_oid, 0x1C, universal_zurich);
    ASSERT_TRUE(universal_cert.has_value());
    EXPECT_EQ(universal_cert->subject().common_name(), expected("", universal_expected));
    EXPECT_EQ(universal_cert->subject().to_string(), expected("CN=", universal_expected));

    const byte_vector cafe_expected = from_hex("636166c3a9").value();
    const auto t61_cert = parse_name(cn_oid, 0x14, t61_cafe);
    ASSERT_TRUE(t61_cert.has_value());
    EXPECT_EQ(t61_cert->subject().common_name(), expected("", cafe_expected));
    EXPECT_EQ(t61_cert->subject().to_string(), expected("CN=", cafe_expected));

    const auto printable_cert = parse_name(cn_oid, 0x13, ascii("Alice"));
    ASSERT_TRUE(printable_cert.has_value());
    EXPECT_EQ(printable_cert->subject().common_name(), string_view("Alice"));

    const auto ia5_cert = parse_name(email_oid, 0x16, ascii("user@example.com"));
    ASSERT_TRUE(ia5_cert.has_value());
    EXPECT_EQ(ia5_cert->subject().to_string(), string_view("emailAddress=user@example.com"));
}

TEST(X509Test, RejectsInvalidDistinguishedNameCharacterSets) {
    const byte_vector cn_oid = from_hex("550403").value();
    const auto parse_value = [&](const byte_t tag, const byte_vector& value) {
        return parse_with_subject_name(sequence({name_rdn({name_attribute(cn_oid, tag, value)})}));
    };
    EXPECT_FALSE(parse_value(0x0C, {0xC0, 0x80}).has_value());
    EXPECT_FALSE(parse_value(0x0C, {0xE4, 0xBD}).has_value());
    EXPECT_FALSE(parse_value(0x0C, {0xED, 0xA0, 0x80}).has_value());
    EXPECT_FALSE(parse_value(0x0C, {0xF4, 0x90, 0x80, 0x80}).has_value());
    EXPECT_FALSE(parse_value(0x1E, {0x00}).has_value());
    EXPECT_FALSE(parse_value(0x1E, {0xD8, 0x00, 0x00, 0x41}).has_value());
    EXPECT_FALSE(parse_value(0x1E, {0xDC, 0x00}).has_value());
    EXPECT_FALSE(parse_value(0x1C, {0x00, 0x00, 0x00}).has_value());
    EXPECT_FALSE(parse_value(0x1C, {0x00, 0x11, 0x00, 0x00}).has_value());
    EXPECT_FALSE(parse_value(0x1C, {0x00, 0x00, 0xD8, 0x00}).has_value());
    EXPECT_FALSE(parse_value(0x13, {0x40}).has_value());
    EXPECT_FALSE(parse_value(0x16, {0x80}).has_value());
}

TEST(X509Test, ComparesDistinguishedNamesByRfc5280) {
    const byte_vector cn_oid = from_hex("550403").value();
    const byte_vector ou_oid = from_hex("55040b").value();
    const byte_vector o_oid = from_hex("55040a").value();
    const auto parse_name = [&](const byte_vector& name) {
        const byte_vector der = certificate_with_subject_name(name);
        const optional<x509_cert> certificate = x509_cert::parse(const_byte_view(der.data(), der.size()));
        return certificate;
    };
    const byte_vector dn_case_whitespace_a =
            sequence({name_rdn({name_attribute(cn_oid, 0x0C, ascii("  Alice   Smith  "))}),
                      name_rdn({name_attribute(o_oid, 0x0C, ascii("Example"))})});
    const byte_vector dn_case_whitespace_b =
            sequence({name_rdn({name_attribute(cn_oid, 0x13, ascii("alice smith"))}),
                      name_rdn({name_attribute(o_oid, 0x1E, utf16be_ascii("example"))})});
    const byte_vector certificate_der_a = certificate_with_subject_name(dn_case_whitespace_a);
    const byte_vector certificate_der_b = certificate_with_subject_name(dn_case_whitespace_b);
    const auto cert_a = x509_cert::parse(const_byte_view(certificate_der_a.data(), certificate_der_a.size()));
    const auto cert_b = x509_cert::parse(const_byte_view(certificate_der_b.data(), certificate_der_b.size()));
    ASSERT_TRUE(cert_a.has_value());
    ASSERT_TRUE(cert_b.has_value());
    EXPECT_TRUE(cert_a->subject().equals(cert_b->subject()));
    EXPECT_NE(cert_a->subject().to_string(), cert_b->subject().to_string());
    EXPECT_EQ(to_hex(cert_a->der()), to_hex(certificate_der_a));
    EXPECT_EQ(to_hex(cert_b->der()), to_hex(certificate_der_b));

    const byte_vector multi_rdn_a =
            name_rdn({name_attribute(cn_oid, 0x0C, ascii("Alice")), name_attribute(ou_oid, 0x0C, ascii("Dev"))});
    const byte_vector multi_rdn_b =
            name_rdn({name_attribute(ou_oid, 0x13, ascii(" dev ")), name_attribute(cn_oid, 0x0C, ascii("ALICE"))});
    const byte_vector dn_multi_a = sequence({multi_rdn_a, name_rdn({name_attribute(o_oid, 0x0C, ascii("Org"))})});
    const byte_vector dn_multi_b = sequence({multi_rdn_b, name_rdn({name_attribute(o_oid, 0x0C, ascii("org"))})});
    const auto cert_multi_a = parse_name(dn_multi_a);
    const auto cert_multi_b = parse_name(dn_multi_b);
    ASSERT_TRUE(cert_multi_a.has_value());
    ASSERT_TRUE(cert_multi_b.has_value());
    EXPECT_TRUE(cert_multi_a->subject().equals(cert_multi_b->subject()));

    const byte_vector dn_order_reversed =
            sequence({name_rdn({name_attribute(o_oid, 0x0C, ascii("Org"))}), multi_rdn_a});
    const auto cert_order = parse_name(dn_order_reversed);
    ASSERT_TRUE(cert_order.has_value());
    EXPECT_FALSE(cert_multi_a->subject().equals(cert_order->subject()));

    const byte_vector dn_missing_rdn = sequence({multi_rdn_a});
    const auto cert_missing = parse_name(dn_missing_rdn);
    ASSERT_TRUE(cert_missing.has_value());
    EXPECT_FALSE(cert_multi_a->subject().equals(cert_missing->subject()));

    const byte_vector dn_different_value =
            sequence({multi_rdn_a, name_rdn({name_attribute(o_oid, 0x0C, ascii("Other"))})});
    const auto cert_different = parse_name(dn_different_value);
    ASSERT_TRUE(cert_different.has_value());
    EXPECT_FALSE(cert_multi_a->subject().equals(cert_different->subject()));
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
            "2611302219Z", // UTCTime without seconds
    };
    for (const string_view value: invalid) {
        const byte_t tag = value.size() >= 15 ? 0x18 : 0x17;
        EXPECT_FALSE(parse_with_times(tag, value, value).has_value()) << string(value.data(), value.size()).data();
    }
    EXPECT_FALSE(parse_with_times(0x17, "2611302219Z", "2611302219Z").has_value());
    EXPECT_FALSE(parse_with_times(0x18, "202611302219Z", "202611302219Z").has_value());
}

TEST(X509Test, RejectsMalformedDnsAndEmailNames) {
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x82, ascii("evil.test.."))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x82, ascii("evil..test"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x82, ascii(".test"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x81, ascii("evil@evil.test.."))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x81, ascii("evil@evil..test"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x81, ascii("evil@.test"))})).has_value());
    const optional<x509_cert> trailing = parse_with_san(sequence({tlv(0x82, ascii("example.com."))}));
    ASSERT_TRUE(trailing.has_value());
    ASSERT_EQ(trailing->dns_names().size(), 1u);
    EXPECT_EQ(trailing->dns_names()[0], string_view("example.com."));
    const optional<x509_cert> email_trailing = parse_with_san(sequence({tlv(0x81, ascii("user@example.com."))}));
    ASSERT_TRUE(email_trailing.has_value());
}

TEST(X509Test, ExcludedNameConstraintsRejectMalformedNames) {
    const optional<x509_cert> dns_ca = parse_with_excluded_name_constraint(0x82, ".test");
    ASSERT_TRUE(dns_ca.has_value());
    const optional<x509_cert> dns_leaf = parse_with_san(sequence({tlv(0x82, ascii("evil.test"))}));
    ASSERT_TRUE(dns_leaf.has_value());
    EXPECT_FALSE(dns_ca->permits_certificate(*dns_leaf));
    const optional<x509_cert> trailing_leaf = parse_with_san(sequence({tlv(0x82, ascii("evil.test."))}));
    ASSERT_TRUE(trailing_leaf.has_value());
    EXPECT_FALSE(dns_ca->permits_certificate(*trailing_leaf));
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x82, ascii("evil.test.."))})).has_value());

    const optional<x509_cert> email_ca = parse_with_excluded_name_constraint(0x81, ".test");
    ASSERT_TRUE(email_ca.has_value());
    const optional<x509_cert> email_leaf = parse_with_san(sequence({tlv(0x81, ascii("evil@evil.test"))}));
    ASSERT_TRUE(email_leaf.has_value());
    EXPECT_FALSE(email_ca->permits_certificate(*email_leaf));
    const optional<x509_cert> trailing_email_leaf = parse_with_san(sequence({tlv(0x81, ascii("evil@evil.test."))}));
    ASSERT_TRUE(trailing_email_leaf.has_value());
    EXPECT_FALSE(email_ca->permits_certificate(*trailing_email_leaf));
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x81, ascii("evil@evil.test.."))})).has_value());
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

TEST(X509Test, DefaultConstructedAccessorsAreSafe) {
    const x509_cert certificate;
    EXPECT_FALSE(certificate.is_valid());
    EXPECT_TRUE(certificate.der().empty());
    EXPECT_TRUE(certificate.pem().empty());
    EXPECT_TRUE(certificate.raw().empty());
    EXPECT_EQ(certificate.version(), 0u);
    EXPECT_TRUE(certificate.serial_number().empty());
    EXPECT_TRUE(certificate.subject().is_empty());
    EXPECT_TRUE(certificate.issuer().is_empty());
    EXPECT_TRUE(certificate.subject_public_key_info().empty());
    EXPECT_FALSE(certificate.has_subject_alt_name());
    EXPECT_FALSE(certificate.has_key_usage());
    EXPECT_FALSE(certificate.key_cert_sign());
    EXPECT_FALSE(certificate.has_path_len_constraint());
    EXPECT_EQ(certificate.path_len_constraint(), 0u);
    EXPECT_FALSE(certificate.has_unknown_critical_extension());
    EXPECT_TRUE(certificate.dns_names().empty());
    EXPECT_TRUE(certificate.ip_addresses().empty());
    EXPECT_TRUE(certificate.email_addresses().empty());
    EXPECT_TRUE(certificate.uri_names().empty());
    EXPECT_FALSE(certificate.has_extended_key_usage());
    EXPECT_TRUE(certificate.permits_purpose(x509_purpose::server_auth));
    EXPECT_FALSE(certificate.has_name_constraints());
    EXPECT_FALSE(certificate.permits_certificate(certificate));
    EXPECT_FALSE(certificate.is_ca());
    EXPECT_FALSE(certificate.is_self_signed());
    EXPECT_FALSE(certificate.verify_signature(certificate));
}

TEST(X509Test, RejectsMalformedCertificateFields) {
    const byte_vector algorithm = sha256_rsa_algorithm();
    auto build = [&algorithm](const vector<byte_vector>& tbs_parts, const byte_vector& outer_signature = {}) {
        byte_vector body;
        const byte_vector tbs = sequence(tbs_parts);
        for (const byte_t value: tbs) {
            body.push_back(value);
        }
        for (const byte_t value: algorithm) {
            body.push_back(value);
        }
        const byte_vector signature = outer_signature.empty() ? tlv(0x03, {0x00, 0x01, 0x02}) : outer_signature;
        for (const byte_t value: signature) {
            body.push_back(value);
        }
        return tlv(0x30, body);
    };
    auto standard_parts = [&algorithm]() {
        vector<byte_vector> parts;
        parts.push_back(tlv(0xA0, tlv(0x02, {0x02})));
        parts.push_back(tlv(0x02, {0x01}));
        parts.push_back(algorithm);
        parts.push_back(sequence({}));
        parts.push_back(sequence({time_element(0x17, "261130221904Z"), time_element(0x17, "361127221904Z")}));
        parts.push_back(sequence({}));
        parts.push_back(sequence({}));
        return parts;
    };
    const byte_vector baseline = build(standard_parts());
    ASSERT_TRUE(x509_cert::parse(const_byte_view(baseline.data(), baseline.size())).has_value());

    {
        auto parts = standard_parts();
        parts[0] = tlv(0xA0, tlv(0x02, {0x03}));
        const byte_vector der = build(parts);
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    {
        auto parts = standard_parts();
        parts[0] = tlv(0x80, {0x02, 0x01, 0x02});
        const byte_vector der = build(parts);
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    {
        auto parts = standard_parts();
        parts[0] = tlv(0xA0, tlv(0x04, {0x02}));
        const byte_vector der = build(parts);
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    {
        auto parts = standard_parts();
        parts[0] = tlv(0xA0, tlv(0x02, {0x00, 0x02}));
        const byte_vector der = build(parts);
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    for (const byte_vector& serial: {tlv(0x02, {0x00}), tlv(0x02, {0x80}), tlv(0x02, {})}) {
        auto parts = standard_parts();
        parts[1] = serial;
        const byte_vector der = build(parts);
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    {
        auto parts = standard_parts();
        parts[3] = tlv(0x30, tlv(0x02, {0x01}));
        const byte_vector der = build(parts);
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    {
        auto parts = standard_parts();
        parts[4] = sequence({time_element(0x17, "361127221904Z"), time_element(0x17, "261130221904Z")});
        const byte_vector der = build(parts);
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    {
        auto parts = standard_parts();
        parts.push_back(tlv(0xA2, tlv(0x30, {})));
        const byte_vector der = build(parts);
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    {
        auto parts = standard_parts();
        parts.push_back(tlv(0xA3, sequence({})));
        parts.push_back(tlv(0xA3, sequence({})));
        const byte_vector der = build(parts);
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    {
        const vector<byte_vector> parts = standard_parts();
        const byte_vector der = build(parts, tlv(0x03, {0x01, 0x00}));
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    {
        const byte_vector valid = build(standard_parts());
        byte_vector trailing = valid;
        const byte_vector extra = tlv(0x05, {});
        trailing.insert(trailing.end(), extra.begin(), extra.end());
        EXPECT_FALSE(x509_cert::parse(const_byte_view(trailing.data(), trailing.size())).has_value());
    }
    EXPECT_FALSE(x509_cert::parse_pem(string_view("-----BEGIN CERTIFICATE-----\n@@@\n-----END CERTIFICATE-----"))
                         .has_value());
}

TEST(X509Test, ParsesMalformedExtensionStructuresAsInvalid) {
    const byte_vector oid = from_hex("551d11").value();
    auto parse_with_ext = [](const vector<byte_vector>& extensions) {
        const byte_vector der =
                certificate_with(time_element(0x17, "261130221904Z"), time_element(0x17, "361127221904Z"), extensions);
        return x509_cert::parse(const_byte_view(der.data(), der.size()));
    };
    EXPECT_FALSE(parse_with_ext({sequence({oid_tlv(oid)})}).has_value());
    EXPECT_FALSE(parse_with_ext({sequence({oid_tlv(oid), tlv(0x01, {0x00, 0x00}), tlv(0x04, {})})}).has_value());
    EXPECT_FALSE(parse_with_ext({sequence({oid_tlv(oid), tlv(0x05, {}), tlv(0x04, {})})}).has_value());
    const optional<x509_cert> empty_oid = parse_with_ext({sequence({oid_tlv({}), tlv(0x04, {})})});
    ASSERT_TRUE(empty_oid.has_value());
    EXPECT_FALSE(empty_oid->has_unknown_critical_extension());
    const byte_vector valid_san = sequence({tlv(0x82, ascii("example.com"))});
    const optional<x509_cert> san_cert = parse_with_ext({sequence({oid_tlv(oid), tlv(0x04, valid_san)})});
    ASSERT_TRUE(san_cert.has_value());
    const optional<x509_cert> duplicate_san = parse_with_ext(
            {sequence({oid_tlv(oid), tlv(0x04, valid_san)}), sequence({oid_tlv(oid), tlv(0x04, valid_san)})});
    ASSERT_TRUE(duplicate_san.has_value());
    EXPECT_EQ(duplicate_san->dns_names().size(), 2u);
    const byte_vector unknown_oid = from_hex("551d63").value();
    const optional<x509_cert> unknown_critical =
            parse_with_ext({sequence({oid_tlv(unknown_oid), tlv(0x01, {0xFF}), tlv(0x04, tlv(0x05, {}))})});
    ASSERT_TRUE(unknown_critical.has_value());
    EXPECT_TRUE(unknown_critical->has_unknown_critical_extension());
}


TEST(X509Test, ExposesCertificateSignatureAlgorithm) {
    const x509_cert invalid;
    EXPECT_FALSE(invalid.certificate_signature_algorithm().has_value());
    const byte_vector rsa_pem = read_file("tests/resource/test-server.crt");
    if (!rsa_pem.empty()) {
        const optional<x509_cert> rsa_cert =
                x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(rsa_pem.data()), rsa_pem.size()));
        ASSERT_TRUE(rsa_cert.has_value());
        const optional<signature_algorithm> algorithm = rsa_cert->certificate_signature_algorithm();
        ASSERT_TRUE(algorithm.has_value());
        EXPECT_EQ(*algorithm, signature_algorithm::rsa_pkcs1_sha256);
    }
    const byte_vector ec_pem = read_file("tests/resource/crypto/ecc-dtls/server-ec.crt");
    if (!ec_pem.empty()) {
        const optional<x509_cert> ec_cert =
                x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(ec_pem.data()), ec_pem.size()));
        ASSERT_TRUE(ec_cert.has_value());
        const optional<signature_algorithm> algorithm = ec_cert->certificate_signature_algorithm();
        ASSERT_TRUE(algorithm.has_value());
        EXPECT_EQ(*algorithm, signature_algorithm::ecdsa_secp256r1_sha256);
    }
}
