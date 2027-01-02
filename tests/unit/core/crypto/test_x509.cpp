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

    byte_vector concat_der(const vector<byte_vector>& parts) {
        byte_vector out;
        for (const byte_vector& part: parts) {
            out.insert(out.end(), part.begin(), part.end());
        }
        return out;
    }

    byte_vector oid_bytes(const char* hex) { return from_hex(string_view(hex)).value(); }

    byte_vector test_hex_bytes(const char* hex) { return from_hex(string_view(hex)).value(); }

    byte_vector test_certificate(const vector<byte_vector>& tbs_parts, const byte_vector& algorithm,
                                 const byte_vector& signature = tlv(0x03, {0x00, 0x01, 0x02})) {
        return tlv(0x30, concat_der({sequence(tbs_parts), algorithm, signature}));
    }

    vector<byte_vector> test_tbs_parts() {
        const byte_vector algorithm = sha256_rsa_algorithm();
        vector<byte_vector> parts;
        parts.push_back(tlv(0xA0, tlv(0x02, {0x02})));
        parts.push_back(tlv(0x02, {0x01}));
        parts.push_back(algorithm);
        parts.push_back(sequence({}));
        parts.push_back(sequence({time_element(0x17, "261130221904Z"), time_element(0x17, "361127221904Z")}));
        parts.push_back(sequence({}));
        parts.push_back(sequence({}));
        return parts;
    }

    byte_vector test_certificate_der(const vector<byte_vector>& extensions, const byte_vector& subject = sequence({}),
                                     const byte_vector& spki = sequence({})) {
        vector<byte_vector> parts = test_tbs_parts();
        parts[5] = subject;
        parts[6] = spki;
        if (!extensions.empty()) {
            parts.push_back(tlv(0xA3, sequence({concat_der(extensions)})));
        }
        return test_certificate(parts, sha256_rsa_algorithm());
    }

    optional<x509_cert> parse_test_cert(const byte_vector& der) {
        return x509_cert::parse(const_byte_view(der.data(), der.size()));
    }

    optional<x509_cert> parse_test_extensions(const vector<byte_vector>& extensions,
                                              const byte_vector& subject = sequence({})) {
        return parse_test_cert(test_certificate_der(extensions, subject));
    }

    byte_vector cn_subject_name(const string_view value) {
        return sequence({name_rdn({name_attribute(oid_bytes("550403"), 0x0C, ascii(value))})});
    }

    byte_vector nc_subtree(const byte_t base_tag, const byte_vector& base_content, const byte_vector& distance = {}) {
        return sequence({concat_der({tlv(base_tag, base_content), distance})});
    }

    byte_vector nc_extension(const vector<byte_vector>& permitted, const vector<byte_vector>& excluded,
                             const bool critical = true) {
        byte_vector content;
        if (!permitted.empty()) {
            const byte_vector wrapper = tlv(0xA0, concat_der(permitted));
            content.insert(content.end(), wrapper.begin(), wrapper.end());
        }
        if (!excluded.empty()) {
            const byte_vector wrapper = tlv(0xA1, concat_der(excluded));
            content.insert(content.end(), wrapper.begin(), wrapper.end());
        }
        return extension(oid_bytes("551d1e"), sequence({content}), critical);
    }

    byte_vector smtp_utf8_mailbox_entry(const byte_vector& mailbox) {
        return tlv(0xA0, concat_der({oid_tlv(oid_bytes("2b06010505070809")), tlv(0xA0, tlv(0x0C, mailbox))}));
    }

    optional<x509_cert> parse_leaf_with_san_entries(const vector<byte_vector>& entries) {
        return parse_test_extensions({extension(oid_bytes("551d11"), sequence({concat_der(entries)}), false)});
    }

    optional<x509_cert> parse_leaf_with_eai_mailbox(const byte_vector& mailbox) {
        return parse_leaf_with_san_entries({smtp_utf8_mailbox_entry(mailbox)});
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
    for (const byte_vector& serial: {tlv(0x02, {0x80}), tlv(0x02, {})}) {
        auto parts = standard_parts();
        parts[1] = serial;
        const byte_vector der = build(parts);
        EXPECT_FALSE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
    }
    {
        auto parts = standard_parts();
        parts[1] = tlv(0x02, {0x00});
        const byte_vector der = build(parts);
        const optional<x509_cert> zero_serial = x509_cert::parse(const_byte_view(der.data(), der.size()));
        ASSERT_TRUE(zero_serial.has_value());
        EXPECT_EQ(zero_serial->serial_number(), string("00"));
        // Parsing accepts serial zero for real trust anchors; x509_store rejects it for non-anchors.
    }
    {
        auto parts = standard_parts();
        parts.push_back(tlv(0x81, {0x00, 0x20}));
        parts.push_back(tlv(0x82, {0x00, 0x20}));
        const byte_vector der = build(parts);
        EXPECT_TRUE(x509_cert::parse(const_byte_view(der.data(), der.size())).has_value());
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

TEST(X509Test, FormatsIpv6Boundaries) {
    const optional<x509_cert> zero = parse_with_san(sequence({tlv(0x87, byte_vector(16, 0))}));
    ASSERT_TRUE(zero.has_value());
    ASSERT_EQ(zero->ip_addresses().size(), 1u);
    EXPECT_EQ(zero->ip_addresses()[0], string_view("::"));

    const byte_vector trailing_zero = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const optional<x509_cert> trailing = parse_with_san(sequence({tlv(0x87, trailing_zero)}));
    ASSERT_TRUE(trailing.has_value());
    EXPECT_EQ(trailing->ip_addresses()[0], string_view("2001:db8::"));

    const byte_vector single_zero = {0, 1, 0, 0, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7};
    const optional<x509_cert> single = parse_with_san(sequence({tlv(0x87, single_zero)}));
    ASSERT_TRUE(single.has_value());
    EXPECT_EQ(single->ip_addresses()[0], string_view("1:0:2:3:4:5:6:7"));

    const byte_vector two_runs = {0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 2, 0, 3, 0, 4};
    const optional<x509_cert> runs = parse_with_san(sequence({tlv(0x87, two_runs)}));
    ASSERT_TRUE(runs.has_value());
    EXPECT_EQ(runs->ip_addresses()[0], string_view("1::1:0:2:3:4"));

    const byte_vector equal_runs = {0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 2, 0, 3, 0, 4};
    const optional<x509_cert> equal = parse_with_san(sequence({tlv(0x87, equal_runs)}));
    ASSERT_TRUE(equal.has_value());
    EXPECT_EQ(equal->ip_addresses()[0], string_view("::1:0:0:2:3:4"));

    const byte_vector no_zero = {0, 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0, 8};
    const optional<x509_cert> none = parse_with_san(sequence({tlv(0x87, no_zero)}));
    ASSERT_TRUE(none.has_value());
    EXPECT_EQ(none->ip_addresses()[0], string_view("1:2:3:4:5:6:7:8"));
}

TEST(X509Test, FormatsIpv6WithEqualMiddleAndTrailingZeroRuns) {
    const byte_vector equal_runs = {0, 1, 0, 0, 0, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0};
    const optional<x509_cert> certificate = parse_with_san(sequence({tlv(0x87, equal_runs)}));
    ASSERT_TRUE(certificate.has_value());
    ASSERT_EQ(certificate->ip_addresses().size(), 1u);
    EXPECT_EQ(certificate->ip_addresses()[0], string_view("1::1:1:1:0:0"));
}

TEST(X509Test, ValidatesSubjectAltNameEntryEdges) {
    const optional<x509_cert> ignored_universal = parse_with_san(sequence({tlv(0x05, {})}));
    ASSERT_TRUE(ignored_universal.has_value());
    EXPECT_TRUE(ignored_universal->dns_names().empty());
    const optional<x509_cert> ignored_context = parse_with_san(sequence({tlv(0x83, {0x01})}));
    ASSERT_TRUE(ignored_context.has_value());
    EXPECT_TRUE(ignored_context->dns_names().empty());

    EXPECT_FALSE(parse_with_san(sequence({tlv(0x81, ascii("no-at-sign.example"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x81, ascii("@example.com"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x81, ascii("user@"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x81, ascii("user @example.com"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x82, ascii("."))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0x86, ascii("http://bad host"))})).has_value());

    const optional<x509_cert> uri = parse_with_san(sequence({tlv(0x86, ascii("http://example.com/path"))}));
    ASSERT_TRUE(uri.has_value());
    ASSERT_EQ(uri->uri_names().size(), 1u);
    EXPECT_EQ(uri->uri_names()[0], string_view("http://example.com/path"));
}

TEST(X509Test, RejectsMalformedSubjectAltNameExtensionValues) {
    const byte_vector oid = oid_bytes("551d11");
    EXPECT_FALSE(parse_test_extensions({extension(oid, byte_vector{}, false)}).has_value());
    EXPECT_FALSE(parse_test_extensions({extension(oid, tlv(0x04, {}), false)}).has_value());
    EXPECT_FALSE(parse_test_extensions({extension(oid, byte_vector{0x30, 0x05}, false)}).has_value());
    EXPECT_FALSE(parse_test_extensions({extension(oid, tlv(0x10, {}), false)}).has_value());
}

TEST(X509Test, ParsesSmtpUtf8MailboxAndRejectsMalformedOtherNames) {
    const byte_vector smtp_oid = oid_bytes("2b06010505070809");
    const byte_vector unknown_oid = oid_bytes("2b06010505070804");
    ASSERT_TRUE(parse_with_san(sequence({smtp_utf8_mailbox_entry(ascii("user@example.com"))})).has_value());
    ASSERT_TRUE(
            parse_with_san(sequence({smtp_utf8_mailbox_entry(test_hex_bytes("e794a8e688b7406578616d706c652e636f6d"))}))
                    .has_value());
    const byte_vector unknown_entry =
            tlv(0xA0, concat_der({oid_tlv(unknown_oid), tlv(0xA0, tlv(0x0C, ascii("ignored")))}));
    const optional<x509_cert> unknown = parse_with_san(sequence({unknown_entry}));
    ASSERT_TRUE(unknown.has_value());
    EXPECT_TRUE(unknown->email_addresses().empty());

    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, {})})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, tlv(0x05, {}))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, oid_tlv(smtp_oid))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, concat_der({oid_tlv(smtp_oid), tlv(0x05, {})}))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, concat_der({oid_tlv(smtp_oid), tlv(0xA1, {})}))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, concat_der({oid_tlv(smtp_oid), tlv(0x80, {})}))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, concat_der({oid_tlv(smtp_oid),
                                                                tlv(0xA0, tlv(0x0C, ascii("user@example.com"))),
                                                                tlv(0x05, {})}))}))
                         .has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, concat_der({oid_tlv(smtp_oid), tlv(0xA0, {})}))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, concat_der({oid_tlv(smtp_oid), tlv(0xA0, tlv(0x05, {}))}))}))
                         .has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, concat_der({oid_tlv(smtp_oid), tlv(0xA0, tlv(0x0C, {}))}))}))
                         .has_value());
    EXPECT_FALSE(
            parse_with_san(sequence({tlv(0xA0, concat_der({oid_tlv(smtp_oid),
                                                           tlv(0xA0, concat_der({tlv(0x0C, ascii("user@example.com")),
                                                                                 tlv(0x05, {})}))}))}))
                    .has_value());

    EXPECT_FALSE(parse_with_san(sequence({smtp_utf8_mailbox_entry(ascii("no-at-sign"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({smtp_utf8_mailbox_entry(ascii("@example.com"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({smtp_utf8_mailbox_entry(ascii("user@"))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({smtp_utf8_mailbox_entry(test_hex_bytes("610162406578616d706c652e636f6d"))}))
                         .has_value());
    EXPECT_FALSE(parse_with_san(sequence({smtp_utf8_mailbox_entry(test_hex_bytes("617f62406578616d706c652e636f6d"))}))
                         .has_value());
    EXPECT_FALSE(parse_with_san(sequence({smtp_utf8_mailbox_entry(ascii("user@bad..domain"))})).has_value());
}

TEST(X509Test, ParsesBasicConstraintsVariantsAndRejectsInvalid) {
    const byte_vector oid = oid_bytes("551d13");
    auto parse_bc = [&oid](const byte_vector& value) { return parse_test_extensions({extension(oid, value, false)}); };
    const optional<x509_cert> integer_only = parse_bc(sequence({tlv(0x02, {0x02})}));
    ASSERT_TRUE(integer_only.has_value());
    EXPECT_TRUE(integer_only->is_ca());
    EXPECT_TRUE(integer_only->has_path_len_constraint());
    EXPECT_EQ(integer_only->path_len_constraint(), 2u);
    const optional<x509_cert> boolean_only = parse_bc(sequence({tlv(0x01, {0xFF})}));
    ASSERT_TRUE(boolean_only.has_value());
    EXPECT_TRUE(boolean_only->is_ca());
    EXPECT_FALSE(boolean_only->has_path_len_constraint());
    EXPECT_FALSE(parse_bc(sequence({tlv(0x01, {0xFF, 0x00})})).has_value());
    EXPECT_FALSE(parse_bc(sequence({tlv(0x01, {0xFF}), tlv(0x04, {})})).has_value());
    EXPECT_FALSE(parse_bc(sequence({tlv(0x04, {})})).has_value());
    EXPECT_FALSE(parse_bc(tlv(0x05, {})).has_value());
    EXPECT_FALSE(parse_bc(byte_vector{}).has_value());
    EXPECT_FALSE(parse_bc(sequence({tlv(0x01, {0xFF}), tlv(0x02, {0x01}), tlv(0x05, {})})).has_value());
}

TEST(X509Test, ParsesKeyUsageVariantsAndRejectsInvalid) {
    const byte_vector oid = oid_bytes("551d0f");
    auto parse_ku = [&oid](const byte_vector& value) { return parse_test_extensions({extension(oid, value, false)}); };
    const optional<x509_cert> signing = parse_ku(tlv(0x03, {0x01, 0x04}));
    ASSERT_TRUE(signing.has_value());
    EXPECT_TRUE(signing->has_key_usage());
    EXPECT_TRUE(signing->key_cert_sign());
    const optional<x509_cert> not_signing = parse_ku(tlv(0x03, {0x01, 0x02}));
    ASSERT_TRUE(not_signing.has_value());
    EXPECT_FALSE(not_signing->key_cert_sign());
    EXPECT_FALSE(parse_ku(tlv(0x02, {0x01})).has_value());
    EXPECT_FALSE(parse_ku(tlv(0x03, {0x00})).has_value());
    EXPECT_FALSE(parse_ku(concat_der({tlv(0x03, {0x00, 0x04}), tlv(0x05, {})})).has_value());
}

TEST(X509Test, ParsesExtendedKeyUsageVariants) {
    const byte_vector oid = oid_bytes("551d25");
    auto parse_eku = [&oid](const byte_vector& value) { return parse_test_extensions({extension(oid, value, false)}); };
    const optional<x509_cert> server_only = parse_eku(sequence({oid_tlv(oid_bytes("2b06010505070301"))}));
    ASSERT_TRUE(server_only.has_value());
    EXPECT_TRUE(server_only->has_extended_key_usage());
    EXPECT_TRUE(server_only->permits_purpose(x509_purpose::server_auth));
    EXPECT_FALSE(server_only->permits_purpose(x509_purpose::client_auth));
    const optional<x509_cert> client_only = parse_eku(sequence({oid_tlv(oid_bytes("2b06010505070302"))}));
    ASSERT_TRUE(client_only.has_value());
    EXPECT_FALSE(client_only->permits_purpose(x509_purpose::server_auth));
    EXPECT_TRUE(client_only->permits_purpose(x509_purpose::client_auth));
    const optional<x509_cert> any = parse_eku(sequence({oid_tlv(oid_bytes("551d2500"))}));
    ASSERT_TRUE(any.has_value());
    EXPECT_TRUE(any->permits_purpose(x509_purpose::server_auth));
    EXPECT_TRUE(any->permits_purpose(x509_purpose::client_auth));
    const optional<x509_cert> unknown = parse_eku(sequence({oid_tlv(oid_bytes("2b06010505070309"))}));
    ASSERT_TRUE(unknown.has_value());
    EXPECT_FALSE(unknown->permits_purpose(x509_purpose::server_auth));
    EXPECT_FALSE(unknown->permits_purpose(x509_purpose::client_auth));
    EXPECT_FALSE(unknown->permits_purpose(static_cast<x509_purpose>(9)));
    EXPECT_TRUE(unknown->permits_purpose(x509_purpose::any));
    EXPECT_FALSE(parse_eku(tlv(0x04, {})).has_value());
    EXPECT_FALSE(parse_eku(sequence({tlv(0x02, {0x01})})).has_value());
    EXPECT_FALSE(parse_eku(sequence({})).has_value());
}

TEST(X509Test, ParsesNameConstraintsStructureAndRejectsMalformed) {
    const byte_vector oid = oid_bytes("551d1e");
    auto parse_nc = [&oid](const byte_vector& value, const bool critical = true) {
        return parse_test_extensions({extension(oid, value, critical)});
    };
    const byte_vector valid_value = sequence({tlv(0xA0, nc_subtree(0x82, ascii("example.com")))});
    const optional<x509_cert> valid = parse_nc(valid_value);
    ASSERT_TRUE(valid.has_value());
    EXPECT_TRUE(valid->has_name_constraints());
    EXPECT_FALSE(parse_nc(valid_value, false).has_value());
    EXPECT_FALSE(parse_nc(byte_vector{}).has_value());
    EXPECT_FALSE(parse_nc(tlv(0x04, {})).has_value());
    EXPECT_FALSE(parse_nc(sequence({tlv(0x05, {})})).has_value());
    EXPECT_FALSE(parse_nc(sequence({tlv(0x80, tlv(0x30, {}))})).has_value());
    EXPECT_FALSE(parse_nc(sequence({tlv(0xA2, tlv(0x30, {}))})).has_value());
    EXPECT_FALSE(parse_nc(sequence({tlv(0xA0, tlv(0x04, {}))})).has_value());
    EXPECT_FALSE(parse_nc(sequence({tlv(0xA0, sequence({}))})).has_value());
    EXPECT_FALSE(parse_nc(sequence({tlv(0xA0, sequence({tlv(0x05, {})}))})).has_value());
    EXPECT_FALSE(parse_nc(sequence({tlv(0xA0, nc_subtree(0xA2, ascii("example.com")))}), true).has_value());
    EXPECT_FALSE(parse_test_extensions({nc_extension({nc_subtree(0xA2, ascii("example.com"))}, {})}).has_value());
    EXPECT_FALSE(parse_nc(sequence({tlv(0xA0, nc_subtree(0x82, ascii("exa mple.com")))}), true).has_value());
    EXPECT_FALSE(parse_test_extensions({nc_extension({nc_subtree(0x81, ascii("@example.com"))}, {})}).has_value());
    EXPECT_FALSE(parse_test_extensions({nc_extension({nc_subtree(0x81, byte_vector{0x80})}, {})}).has_value());
    EXPECT_FALSE(parse_test_extensions({nc_extension({nc_subtree(0x82, ascii("bad..domain"))}, {})}).has_value());
    EXPECT_FALSE(parse_test_extensions({nc_extension({nc_subtree(0x86, ascii("http://bad host"))}, {})}).has_value());
    EXPECT_FALSE(parse_test_extensions({nc_extension({nc_subtree(0xA7, byte_vector(8, 0))}, {})}).has_value());
    EXPECT_FALSE(parse_test_extensions({nc_extension({nc_subtree(0x87, byte_vector(4, 1))}, {})}).has_value());
    EXPECT_FALSE(parse_test_extensions({nc_extension({nc_subtree(0x84, sequence({}))}, {})}).has_value());
    EXPECT_FALSE(parse_test_extensions({nc_extension({nc_subtree(0xA4, tlv(0x05, {}))}, {})}).has_value());
    const byte_vector directory_name = sequence({name_rdn({name_attribute(oid_bytes("550403"), 0x0C, ascii("Org"))})});
    const optional<x509_cert> with_directory =
            parse_test_extensions({nc_extension({nc_subtree(0xA4, directory_name)}, {})});
    ASSERT_TRUE(with_directory.has_value());
    EXPECT_TRUE(with_directory->has_name_constraints());
    const optional<x509_cert> with_unsupported = parse_test_extensions({nc_extension({nc_subtree(0xA0, {})}, {})});
    ASSERT_TRUE(with_unsupported.has_value());
    const x509_cert plain;
    EXPECT_FALSE(with_unsupported->permits_certificate(plain));
}

TEST(X509Test, ParsesNameConstraintsBaseDistance) {
    const byte_vector dns_base = tlv(0x82, ascii("example.com"));
    auto make_dns_subtree = [&dns_base](const byte_vector& extra) { return sequence({concat_der({dns_base, extra})}); };
    auto parse_subtree = [](const byte_vector& subtree) {
        return parse_test_extensions({nc_extension({subtree}, {})});
    };
    const optional<x509_cert> minimum_zero = parse_subtree(make_dns_subtree(tlv(0x80, {0x00})));
    ASSERT_TRUE(minimum_zero.has_value());
    const optional<x509_cert> minimum_one = parse_subtree(make_dns_subtree(tlv(0x80, {0x01})));
    ASSERT_TRUE(minimum_one.has_value());
    const optional<x509_cert> maximum = parse_subtree(make_dns_subtree(tlv(0x81, {0x00})));
    ASSERT_TRUE(maximum.has_value());
    const optional<x509_cert> leaf = parse_with_san(sequence({tlv(0x82, ascii("example.com"))}));
    ASSERT_TRUE(leaf.has_value());
    EXPECT_TRUE(minimum_zero->permits_certificate(*leaf));
    EXPECT_FALSE(minimum_one->permits_certificate(*leaf));
    EXPECT_FALSE(maximum->permits_certificate(*leaf));

    EXPECT_FALSE(parse_subtree(make_dns_subtree(tlv(0x02, {0x01}))).has_value());
    EXPECT_FALSE(parse_subtree(make_dns_subtree(tlv(0xA0, {0x01}))).has_value());
    EXPECT_FALSE(parse_subtree(make_dns_subtree(tlv(0x82, {0x00}))).has_value());
    EXPECT_FALSE(parse_subtree(make_dns_subtree(tlv(0x80, {0, 0, 0, 0, 0}))).has_value());
    EXPECT_FALSE(parse_subtree(make_dns_subtree(byte_vector{0x80})).has_value());
    EXPECT_FALSE(parse_subtree(make_dns_subtree(concat_der({tlv(0x80, {0x00}), tlv(0x05, {})}))).has_value());
    const optional<x509_cert> multiple = parse_subtree(concat_der({make_dns_subtree({}), make_dns_subtree({})}));
    EXPECT_TRUE(multiple.has_value());
}

TEST(X509Test, AcceptsFourByteNameConstraintBaseDistance) {
    const byte_vector dns_base = tlv(0x82, ascii("example.com"));
    auto make_dns_subtree = [&dns_base](const byte_vector& extra) { return sequence({concat_der({dns_base, extra})}); };
    auto parse_subtree = [](const byte_vector& subtree) {
        return parse_test_extensions({nc_extension({subtree}, {})});
    };
    const optional<x509_cert> minimum = parse_subtree(make_dns_subtree(tlv(0x80, {0x00, 0x00, 0x00, 0x00})));
    ASSERT_TRUE(minimum.has_value());
    const optional<x509_cert> maximum = parse_subtree(make_dns_subtree(tlv(0x81, {0x00, 0x00, 0x00, 0x00})));
    ASSERT_TRUE(maximum.has_value());
    const optional<x509_cert> leaf = parse_with_san(sequence({tlv(0x82, ascii("example.com"))}));
    ASSERT_TRUE(leaf.has_value());
    EXPECT_TRUE(minimum->permits_certificate(*leaf));
    EXPECT_FALSE(maximum->permits_certificate(*leaf));
}

TEST(X509Test, DistinguishesNonAsciiEaiDomainFromAsciiConstraint) {
    const byte_vector mailbox = concat_der({ascii("user@"), byte_vector{0x80}, ascii(".test")});
    const optional<x509_cert> leaf = parse_leaf_with_eai_mailbox(mailbox);
    ASSERT_TRUE(leaf.has_value());
    const optional<x509_cert> excluded = parse_test_extensions({nc_extension({}, {nc_subtree(0x81, ascii(".other"))})});
    ASSERT_TRUE(excluded.has_value());
    EXPECT_FALSE(excluded->permits_certificate(*leaf));
}

TEST(X509Test, AcceptsSpaceInSmtpUtf8MailboxLocalPart) {
    const optional<x509_cert> certificate =
            parse_with_san(sequence({smtp_utf8_mailbox_entry(ascii("user name@example.com"))}));
    ASSERT_TRUE(certificate.has_value());
}

TEST(X509Test, RejectsMalformedExtensionsAndCertificateEnvelopes) {
    const byte_vector san_oid = oid_bytes("551d11");
    const byte_vector algorithm = sha256_rsa_algorithm();
    const byte_vector tbs = sequence(test_tbs_parts());
    const byte_vector sig = tlv(0x03, {0x00, 0x01, 0x02});

    EXPECT_FALSE(parse_test_extensions({sequence({tlv(0x02, {0x01}), tlv(0x04, {})})}).has_value());
    EXPECT_FALSE(parse_test_extensions({sequence({oid_tlv(san_oid), tlv(0x01, {0xFF})})}).has_value());
    EXPECT_FALSE(parse_test_extensions({sequence({oid_tlv(san_oid), tlv(0x04, {}), tlv(0x05, {})})}).has_value());
    EXPECT_FALSE(parse_test_extensions({sequence({oid_tlv(san_oid), tlv(0x01, {0xFF}), tlv(0x04, {})})}).has_value());

    {
        auto parts = test_tbs_parts();
        parts.push_back(tlv(0x83, tlv(0x30, {})));
        EXPECT_FALSE(parse_test_cert(test_certificate(parts, algorithm)).has_value());
        auto not_sequence = test_tbs_parts();
        not_sequence.push_back(tlv(0xA3, tlv(0x05, {})));
        EXPECT_FALSE(parse_test_cert(test_certificate(not_sequence, algorithm)).has_value());
        auto not_sequence_primitive = test_tbs_parts();
        not_sequence_primitive.push_back(tlv(0xA3, tlv(0x10, {})));
        EXPECT_FALSE(parse_test_cert(test_certificate(not_sequence_primitive, algorithm)).has_value());
        auto bad_extension = test_tbs_parts();
        bad_extension.push_back(tlv(0xA3, sequence({tlv(0x05, {})})));
        EXPECT_FALSE(parse_test_cert(test_certificate(bad_extension, algorithm)).has_value());
        auto trailing_extension = test_tbs_parts();
        const byte_vector ext = extension(san_oid, sequence({}), false);
        trailing_extension.push_back(tlv(0xA3, concat_der({sequence({ext}), tlv(0x05, {})})));
        EXPECT_FALSE(parse_test_cert(test_certificate(trailing_extension, algorithm)).has_value());
    }

    EXPECT_FALSE(parse_test_cert(tlv(0x10, {})).has_value());
    EXPECT_FALSE(parse_test_cert(sequence({})).has_value());
    EXPECT_FALSE(parse_test_cert(sequence({tlv(0x04, {}), algorithm, sig})).has_value());
    EXPECT_FALSE(parse_test_cert(sequence({tbs, tlv(0x04, {}), sig})).has_value());
    EXPECT_FALSE(parse_test_cert(sequence({tbs, algorithm, tlv(0x04, {})})).has_value());
    EXPECT_FALSE(parse_test_cert(sequence({tbs, algorithm})).has_value());
    EXPECT_FALSE(parse_test_cert(sequence({tbs, algorithm, tlv(0x03, {})})).has_value());
    EXPECT_FALSE(parse_test_cert(sequence({tbs, algorithm, tlv(0x03, {0x01, 0x00})})).has_value());
    EXPECT_FALSE(parse_test_cert(sequence({tbs, algorithm, sig, tlv(0x05, {})})).has_value());

    {
        auto no_version = test_tbs_parts();
        no_version.erase(no_version.begin());
        const optional<x509_cert> v1 = parse_test_cert(test_certificate(no_version, algorithm));
        ASSERT_TRUE(v1.has_value());
        EXPECT_EQ(v1->version(), 1u);

        auto wrong_version_tag = test_tbs_parts();
        wrong_version_tag[0] = tlv(0xA1, tlv(0x02, {0x02}));
        EXPECT_FALSE(parse_test_cert(test_certificate(wrong_version_tag, algorithm)).has_value());

        auto primitive_version = test_tbs_parts();
        primitive_version[0] = tlv(0x80, tlv(0x02, {0x02}));
        EXPECT_FALSE(parse_test_cert(test_certificate(primitive_version, algorithm)).has_value());

        auto empty_version = test_tbs_parts();
        empty_version[0] = tlv(0xA0, {});
        EXPECT_FALSE(parse_test_cert(test_certificate(empty_version, algorithm)).has_value());

        auto non_integer_version = test_tbs_parts();
        non_integer_version[0] = tlv(0xA0, tlv(0x04, {0x02}));
        EXPECT_FALSE(parse_test_cert(test_certificate(non_integer_version, algorithm)).has_value());

        auto trailing_version = test_tbs_parts();
        trailing_version[0] = tlv(0xA0, concat_der({tlv(0x02, {0x02}), tlv(0x05, {})}));
        EXPECT_FALSE(parse_test_cert(test_certificate(trailing_version, algorithm)).has_value());

        vector<byte_vector> only_version;
        only_version.push_back(tlv(0xA0, tlv(0x02, {0x02})));
        EXPECT_FALSE(parse_test_cert(test_certificate(only_version, algorithm)).has_value());

        auto non_integer_serial = test_tbs_parts();
        non_integer_serial[1] = tlv(0x04, {0x01});
        EXPECT_FALSE(parse_test_cert(test_certificate(non_integer_serial, algorithm)).has_value());
    }

    {
        auto malformed = test_tbs_parts();
        malformed[2] = tlv(0x05, {});
        EXPECT_FALSE(parse_test_cert(test_certificate(malformed, algorithm)).has_value());

        auto issued_by_non_sequence = test_tbs_parts();
        issued_by_non_sequence[3] = tlv(0x05, {});
        EXPECT_FALSE(parse_test_cert(test_certificate(issued_by_non_sequence, algorithm)).has_value());

        auto issued_by_bad_name = test_tbs_parts();
        issued_by_bad_name[3] = tlv(0x30, tlv(0x05, {}));
        EXPECT_FALSE(parse_test_cert(test_certificate(issued_by_bad_name, algorithm)).has_value());

        auto missing_issuer = test_tbs_parts();
        missing_issuer.resize(3);
        EXPECT_FALSE(parse_test_cert(test_certificate(missing_issuer, algorithm)).has_value());

        auto bad_validity_tag = test_tbs_parts();
        bad_validity_tag[4] = tlv(0x05, {});
        EXPECT_FALSE(parse_test_cert(test_certificate(bad_validity_tag, algorithm)).has_value());

        auto empty_validity = test_tbs_parts();
        empty_validity[4] = sequence({});
        EXPECT_FALSE(parse_test_cert(test_certificate(empty_validity, algorithm)).has_value());

        auto one_time = test_tbs_parts();
        one_time[4] = sequence({time_element(0x17, "261130221904Z")});
        EXPECT_FALSE(parse_test_cert(test_certificate(one_time, algorithm)).has_value());

        auto extra_time = test_tbs_parts();
        extra_time[4] = sequence({time_element(0x17, "261130221904Z"), time_element(0x17, "361127221904Z"),
                                  time_element(0x17, "361127221904Z")});
        EXPECT_FALSE(parse_test_cert(test_certificate(extra_time, algorithm)).has_value());

        auto bad_after = test_tbs_parts();
        bad_after[4] = sequence({time_element(0x17, "261130221904Z"), time_element(0x17, "bad")});
        EXPECT_FALSE(parse_test_cert(test_certificate(bad_after, algorithm)).has_value());

        auto bad_subject_tag = test_tbs_parts();
        bad_subject_tag[5] = tlv(0x05, {});
        EXPECT_FALSE(parse_test_cert(test_certificate(bad_subject_tag, algorithm)).has_value());

        auto bad_subject_name = test_tbs_parts();
        bad_subject_name[5] = tlv(0x30, tlv(0x05, {}));
        EXPECT_FALSE(parse_test_cert(test_certificate(bad_subject_name, algorithm)).has_value());

        auto missing_subject = test_tbs_parts();
        missing_subject.resize(5);
        EXPECT_FALSE(parse_test_cert(test_certificate(missing_subject, algorithm)).has_value());

        auto bad_spki = test_tbs_parts();
        bad_spki[6] = tlv(0x05, {});
        EXPECT_FALSE(parse_test_cert(test_certificate(bad_spki, algorithm)).has_value());

        auto missing_spki = test_tbs_parts();
        missing_spki.resize(6);
        EXPECT_FALSE(parse_test_cert(test_certificate(missing_spki, algorithm)).has_value());
    }

    {
        auto wrong_trailing_class = test_tbs_parts();
        wrong_trailing_class.push_back(tlv(0xA3, sequence({})));
        wrong_trailing_class.push_back(tlv(0x05, {}));
        EXPECT_FALSE(parse_test_cert(test_certificate(wrong_trailing_class, algorithm)).has_value());
        auto wrong_trailing_tag = test_tbs_parts();
        wrong_trailing_tag.push_back(tlv(0xA3, sequence({})));
        wrong_trailing_tag.push_back(tlv(0xA2, tlv(0x30, {})));
        EXPECT_FALSE(parse_test_cert(test_certificate(wrong_trailing_tag, algorithm)).has_value());
    }
}

TEST(X509Test, HandlesUnknownSignatureAlgorithmAndMissingKeys) {
    const byte_vector unknown_algorithm = sequence({oid_tlv(oid_bytes("2a864886f70d010109"))});
    auto parts = test_tbs_parts();
    parts[2] = unknown_algorithm;
    const byte_vector der = test_certificate(parts, unknown_algorithm);
    const optional<x509_cert> unknown = parse_test_cert(der);
    ASSERT_TRUE(unknown.has_value());
    EXPECT_FALSE(unknown->certificate_signature_algorithm().has_value());
    EXPECT_FALSE(unknown->verify_signature(*unknown));
    EXPECT_FALSE(unknown->is_self_signed());

    const optional<x509_cert> plain = parse_test_cert(test_certificate(test_tbs_parts(), sha256_rsa_algorithm()));
    ASSERT_TRUE(plain.has_value());
    EXPECT_FALSE(plain->verify_signature(*plain));

    const optional<x509_cert> pss = read_crypto_fixture("pss20.crt");
    const optional<x509_cert> ec = read_crypto_fixture("ecc-dtls/server-ec.crt");
    const optional<x509_cert> other_rsa = read_crypto_fixture("revocation_root.crt");
    if (pss && ec && other_rsa) {
        EXPECT_FALSE(pss->verify_signature(*ec));
        EXPECT_FALSE(pss->verify_signature(*other_rsa));
    }
}


TEST(X509Test, PermitsCertificateDirectoryAndIpConstraints) {
    const byte_vector org_attr = name_rdn({name_attribute(oid_bytes("55040a"), 0x0C, ascii("Org"))});
    const byte_vector other_attr = name_rdn({name_attribute(oid_bytes("55040a"), 0x0C, ascii("Other"))});
    const byte_vector leaf_subject =
            sequence({org_attr, name_rdn({name_attribute(oid_bytes("550403"), 0x0C, ascii("Leaf"))})});
    const byte_vector org_name = sequence({org_attr});
    const byte_vector other_name = sequence({other_attr});
    const optional<x509_cert> leaf = parse_test_extensions({}, leaf_subject);
    ASSERT_TRUE(leaf.has_value());

    const optional<x509_cert> permit_dir = parse_test_extensions(
            {nc_extension({nc_subtree(0xA4, other_name), nc_subtree(0xA4, org_name), nc_subtree(0xA4, org_name)}, {})});
    ASSERT_TRUE(permit_dir.has_value());
    EXPECT_TRUE(permit_dir->permits_certificate(*leaf));
    const optional<x509_cert> permit_dir_miss =
            parse_test_extensions({nc_extension({nc_subtree(0xA4, other_name)}, {})});
    ASSERT_TRUE(permit_dir_miss.has_value());
    EXPECT_FALSE(permit_dir_miss->permits_certificate(*leaf));
    const optional<x509_cert> exclude_dir = parse_test_extensions({nc_extension({}, {nc_subtree(0xA4, org_name)})});
    ASSERT_TRUE(exclude_dir.has_value());
    EXPECT_FALSE(exclude_dir->permits_certificate(*leaf));

    const optional<x509_cert> ip_leaf = parse_leaf_with_san_entries({tlv(0x87, {192, 168, 0, 1})});
    ASSERT_TRUE(ip_leaf.has_value());
    const byte_vector ip_other = concat_der({byte_vector{10, 0, 0, 0}, byte_vector{255, 255, 255, 0}});
    const byte_vector ip_match = concat_der({byte_vector{192, 168, 0, 0}, byte_vector{255, 255, 255, 0}});
    const optional<x509_cert> permit_ip =
            parse_test_extensions({nc_extension({nc_subtree(0x87, ip_other), nc_subtree(0x87, ip_match)}, {})});
    ASSERT_TRUE(permit_ip.has_value());
    EXPECT_TRUE(permit_ip->permits_certificate(*ip_leaf));
    const optional<x509_cert> permit_ip_miss = parse_test_extensions({nc_extension({nc_subtree(0x87, ip_other)}, {})});
    ASSERT_TRUE(permit_ip_miss.has_value());
    EXPECT_FALSE(permit_ip_miss->permits_certificate(*ip_leaf));
    const optional<x509_cert> exclude_ip = parse_test_extensions({nc_extension({}, {nc_subtree(0x87, ip_match)})});
    ASSERT_TRUE(exclude_ip.has_value());
    EXPECT_FALSE(exclude_ip->permits_certificate(*ip_leaf));
    const optional<x509_cert> exclude_ip_other =
            parse_test_extensions({nc_extension({}, {nc_subtree(0x87, ip_other)})});
    ASSERT_TRUE(exclude_ip_other.has_value());
    EXPECT_TRUE(exclude_ip_other->permits_certificate(*ip_leaf));
}

TEST(X509Test, PermitsCertificateUriConstraints) {
    const optional<x509_cert> permit_dot =
            parse_test_extensions({nc_extension({nc_subtree(0x86, ascii(".example.com"))}, {})});
    ASSERT_TRUE(permit_dot.has_value());
    const optional<x509_cert> permit_exact =
            parse_test_extensions({nc_extension({nc_subtree(0x86, ascii("example.com"))}, {})});
    ASSERT_TRUE(permit_exact.has_value());

    const optional<x509_cert> match_uri = parse_leaf_with_san_entries({tlv(0x86, ascii("http://a.example.com/path"))});
    ASSERT_TRUE(match_uri.has_value());
    EXPECT_TRUE(permit_dot->permits_certificate(*match_uri));
    const optional<x509_cert> userinfo_uri =
            parse_leaf_with_san_entries({tlv(0x86, ascii("https://user@a.example.com:443/x?y"))});
    ASSERT_TRUE(userinfo_uri.has_value());
    EXPECT_TRUE(permit_dot->permits_certificate(*userinfo_uri));
    const optional<x509_cert> no_scheme_uri = parse_leaf_with_san_entries({tlv(0x86, ascii("a.example.com"))});
    ASSERT_TRUE(no_scheme_uri.has_value());
    EXPECT_TRUE(permit_dot->permits_certificate(*no_scheme_uri));
    const optional<x509_cert> no_path_uri = parse_leaf_with_san_entries({tlv(0x86, ascii("http://a.example.com"))});
    ASSERT_TRUE(no_path_uri.has_value());
    EXPECT_TRUE(permit_dot->permits_certificate(*no_path_uri));
    const optional<x509_cert> mismatch_uri = parse_leaf_with_san_entries({tlv(0x86, ascii("http://a.example.org"))});
    ASSERT_TRUE(mismatch_uri.has_value());
    EXPECT_FALSE(permit_dot->permits_certificate(*mismatch_uri));

    const optional<x509_cert> exact_uri = parse_leaf_with_san_entries({tlv(0x86, ascii("http://example.com:8080"))});
    ASSERT_TRUE(exact_uri.has_value());
    EXPECT_TRUE(permit_exact->permits_certificate(*exact_uri));
    const optional<x509_cert> exact_mismatch = parse_leaf_with_san_entries({tlv(0x86, ascii("http://other.com"))});
    ASSERT_TRUE(exact_mismatch.has_value());
    EXPECT_FALSE(permit_exact->permits_certificate(*exact_mismatch));

    const optional<x509_cert> excluded_uri =
            parse_test_extensions({nc_extension({}, {nc_subtree(0x86, ascii(".evil.com"))})});
    ASSERT_TRUE(excluded_uri.has_value());
    const optional<x509_cert> exotic_leaf = parse_leaf_with_san_entries(
            {tlv(0x86, ascii("http://[2001:db8::1]:8080/")), tlv(0x86, ascii("http://[broken")),
             tlv(0x86, ascii("x://")), tlv(0x86, ascii("a.example.com")), tlv(0x86, ascii("http://a.example.com/path")),
             tlv(0x86, ascii("https://user@a.example.com:443/x")), tlv(0x86, ascii("http://[broken]:80"))});
    ASSERT_TRUE(exotic_leaf.has_value());
    EXPECT_TRUE(excluded_uri->permits_certificate(*exotic_leaf));
    const optional<x509_cert> denied_uri = parse_leaf_with_san_entries({tlv(0x86, ascii("http://x.evil.com"))});
    ASSERT_TRUE(denied_uri.has_value());
    EXPECT_FALSE(excluded_uri->permits_certificate(*denied_uri));

    const optional<x509_cert> bracket_uri = parse_leaf_with_san_entries({tlv(0x86, ascii("http://[2001:db8::1]/"))});
    ASSERT_TRUE(bracket_uri.has_value());
    EXPECT_FALSE(permit_exact->permits_certificate(*bracket_uri));
}

TEST(X509Test, PermitsCertificateCommonNameFallback) {
    const optional<x509_cert> ca_dns =
            parse_test_extensions({nc_extension({nc_subtree(0x82, ascii("example.com"))}, {})});
    ASSERT_TRUE(ca_dns.has_value());
    const optional<x509_cert> cn_dns = parse_test_extensions({}, cn_subject_name("example.com"));
    ASSERT_TRUE(cn_dns.has_value());
    EXPECT_TRUE(ca_dns->permits_certificate(*cn_dns));
    const optional<x509_cert> cn_mismatch = parse_test_extensions({}, cn_subject_name("example.org"));
    ASSERT_TRUE(cn_mismatch.has_value());
    EXPECT_FALSE(ca_dns->permits_certificate(*cn_mismatch));
    const optional<x509_cert> cn_invalid = parse_test_extensions({}, cn_subject_name("bad..domain"));
    ASSERT_TRUE(cn_invalid.has_value());
    EXPECT_FALSE(ca_dns->permits_certificate(*cn_invalid));

    const optional<x509_cert> cn_empty = parse_test_extensions({});
    ASSERT_TRUE(cn_empty.has_value());
    EXPECT_TRUE(ca_dns->permits_certificate(*cn_empty));

    const optional<x509_cert> leaf_san_cn =
            parse_test_extensions({extension(oid_bytes("551d11"), sequence({tlv(0x82, ascii("example.com"))}), false)},
                                  cn_subject_name("ignored.example"));
    ASSERT_TRUE(leaf_san_cn.has_value());
    EXPECT_TRUE(ca_dns->permits_certificate(*leaf_san_cn));

    const optional<x509_cert> ca_leaf = parse_test_extensions(
            {extension(oid_bytes("551d13"), sequence({tlv(0x01, {0xFF})}), false)}, cn_subject_name("bad..domain"));
    ASSERT_TRUE(ca_leaf.has_value());
    EXPECT_TRUE(ca_leaf->is_ca());
    EXPECT_TRUE(ca_dns->permits_certificate(*ca_leaf));

    const optional<x509_cert> ca_email =
            parse_test_extensions({nc_extension({nc_subtree(0x81, ascii("example.com"))}, {})});
    ASSERT_TRUE(ca_email.has_value());
    const optional<x509_cert> cn_email = parse_test_extensions({}, cn_subject_name("user@example.com"));
    ASSERT_TRUE(cn_email.has_value());
    EXPECT_TRUE(ca_email->permits_certificate(*cn_email));
    const optional<x509_cert> cn_email_bad = parse_test_extensions({}, cn_subject_name("user@bad..domain"));
    ASSERT_TRUE(cn_email_bad.has_value());
    EXPECT_FALSE(ca_email->permits_certificate(*cn_email_bad));

    const optional<x509_cert> ca_uri =
            parse_test_extensions({nc_extension({nc_subtree(0x86, ascii(".example.com"))}, {})});
    ASSERT_TRUE(ca_uri.has_value());
    const optional<x509_cert> cn_uri = parse_test_extensions({}, cn_subject_name("http://host.example.com"));
    ASSERT_TRUE(cn_uri.has_value());
    EXPECT_TRUE(ca_uri->permits_certificate(*cn_uri));
}

TEST(X509Test, PermitsCertificateSmtpUtf8MailboxConstraints) {
    const optional<x509_cert> permit_dot =
            parse_test_extensions({nc_extension({nc_subtree(0x81, ascii(".example.test"))}, {})});
    ASSERT_TRUE(permit_dot.has_value());
    const optional<x509_cert> permit_exact =
            parse_test_extensions({nc_extension({nc_subtree(0x81, ascii("example.test"))}, {})});
    ASSERT_TRUE(permit_exact.has_value());
    const optional<x509_cert> permit_mailbox =
            parse_test_extensions({nc_extension({nc_subtree(0x81, ascii("alice@example.test"))}, {})});
    ASSERT_TRUE(permit_mailbox.has_value());
    const optional<x509_cert> exclude_dot =
            parse_test_extensions({nc_extension({}, {nc_subtree(0x81, ascii(".example.test"))})});
    ASSERT_TRUE(exclude_dot.has_value());
    const optional<x509_cert> exclude_mailbox =
            parse_test_extensions({nc_extension({}, {nc_subtree(0x81, ascii("alice@example.test"))})});
    ASSERT_TRUE(exclude_mailbox.has_value());
    const optional<x509_cert> exclude_test =
            parse_test_extensions({nc_extension({}, {nc_subtree(0x81, ascii(".test"))})});
    ASSERT_TRUE(exclude_test.has_value());

    const optional<x509_cert> domain_match = parse_leaf_with_eai_mailbox(ascii("user@www.example.test"));
    ASSERT_TRUE(domain_match.has_value());
    EXPECT_TRUE(permit_dot->permits_certificate(*domain_match));
    const optional<x509_cert> domain_short = parse_leaf_with_eai_mailbox(ascii("user@a.test"));
    ASSERT_TRUE(domain_short.has_value());
    EXPECT_FALSE(permit_dot->permits_certificate(*domain_short));

    const optional<x509_cert> exact_match = parse_leaf_with_eai_mailbox(ascii("user@example.test"));
    ASSERT_TRUE(exact_match.has_value());
    EXPECT_TRUE(permit_exact->permits_certificate(*exact_match));
    const optional<x509_cert> exact_mismatch = parse_leaf_with_eai_mailbox(ascii("user@other.test"));
    ASSERT_TRUE(exact_mismatch.has_value());
    EXPECT_FALSE(permit_exact->permits_certificate(*exact_mismatch));

    const optional<x509_cert> mailbox_match = parse_leaf_with_eai_mailbox(ascii("alice@example.test"));
    ASSERT_TRUE(mailbox_match.has_value());
    EXPECT_TRUE(permit_mailbox->permits_certificate(*mailbox_match));
    EXPECT_FALSE(exclude_mailbox->permits_certificate(*mailbox_match));
    const optional<x509_cert> mailbox_mismatch = parse_leaf_with_eai_mailbox(ascii("bob@example.test"));
    ASSERT_TRUE(mailbox_mismatch.has_value());
    EXPECT_FALSE(permit_mailbox->permits_certificate(*mailbox_mismatch));
    EXPECT_TRUE(exclude_mailbox->permits_certificate(*mailbox_mismatch));

    EXPECT_FALSE(exclude_dot->permits_certificate(*domain_match));
    EXPECT_TRUE(exclude_dot->permits_certificate(*domain_short));

    const byte_vector accent = {0xC3, 0xA9};
    const optional<x509_cert> unicode_dot =
            parse_leaf_with_eai_mailbox(concat_der({ascii("user@"), accent, ascii(".test")}));
    ASSERT_TRUE(unicode_dot.has_value());
    EXPECT_FALSE(exclude_test->permits_certificate(*unicode_dot));
    const optional<x509_cert> unicode_no_match =
            parse_leaf_with_eai_mailbox(concat_der({ascii("user@"), accent, ascii(".other")}));
    ASSERT_TRUE(unicode_no_match.has_value());
    EXPECT_FALSE(exclude_test->permits_certificate(*unicode_no_match));
    const optional<x509_cert> unicode_permitted =
            parse_test_extensions({nc_extension({nc_subtree(0x81, ascii(".test"))}, {})});
    ASSERT_TRUE(unicode_permitted.has_value());
    EXPECT_TRUE(unicode_permitted->permits_certificate(*unicode_dot));
    const optional<x509_cert> unicode_too_short =
            parse_leaf_with_eai_mailbox(concat_der({ascii("user@"), accent, ascii(".x")}));
    ASSERT_TRUE(unicode_too_short.has_value());
    EXPECT_FALSE(unicode_permitted->permits_certificate(*unicode_too_short));
    const optional<x509_cert> unicode_other =
            parse_test_extensions({nc_extension({nc_subtree(0x81, ascii("example.test"))}, {})});
    ASSERT_TRUE(unicode_other.has_value());
    EXPECT_FALSE(unicode_other->permits_certificate(*unicode_dot));
    const optional<x509_cert> unicode_excluded =
            parse_test_extensions({nc_extension({}, {nc_subtree(0x81, ascii(".test"))})});
    ASSERT_TRUE(unicode_excluded.has_value());
    EXPECT_FALSE(unicode_excluded->permits_certificate(*unicode_no_match));

    const optional<x509_cert> mixed_constraints = parse_test_extensions(
            {nc_extension({nc_subtree(0x82, ascii("example.test"))}, {nc_subtree(0x82, ascii(".evil.test"))})});
    ASSERT_TRUE(mixed_constraints.has_value());
    EXPECT_TRUE(mixed_constraints->permits_certificate(*exact_match));
    const optional<x509_cert> invalid_subordinate = parse_test_extensions({});
    ASSERT_TRUE(invalid_subordinate.has_value());
    const x509_cert empty_cert;
    EXPECT_FALSE(permit_exact->permits_certificate(empty_cert));
    EXPECT_FALSE(empty_cert.permits_certificate(*invalid_subordinate));
}

TEST(X509Test, PermitsCertificateDnsConstraintsWithAdditionalLeftLabels) {
    const optional<x509_cert> permit_localhost =
            parse_test_extensions({nc_extension({nc_subtree(0x82, ascii("localhost"))}, {})});
    ASSERT_TRUE(permit_localhost.has_value());
    const optional<x509_cert> exact_localhost = parse_leaf_with_san_entries({tlv(0x82, ascii("localhost"))});
    ASSERT_TRUE(exact_localhost.has_value());
    EXPECT_TRUE(permit_localhost->permits_certificate(*exact_localhost));
    const optional<x509_cert> child_localhost = parse_leaf_with_san_entries({tlv(0x82, ascii("test.localhost"))});
    ASSERT_TRUE(child_localhost.has_value());
    EXPECT_TRUE(permit_localhost->permits_certificate(*child_localhost));
    const optional<x509_cert> non_child_localhost = parse_leaf_with_san_entries({tlv(0x82, ascii("notlocalhost"))});
    ASSERT_TRUE(non_child_localhost.has_value());
    EXPECT_FALSE(permit_localhost->permits_certificate(*non_child_localhost));

    const optional<x509_cert> permit_example =
            parse_test_extensions({nc_extension({nc_subtree(0x82, ascii("example.com"))}, {})});
    ASSERT_TRUE(permit_example.has_value());
    const optional<x509_cert> exact_example = parse_leaf_with_san_entries({tlv(0x82, ascii("example.com"))});
    ASSERT_TRUE(exact_example.has_value());
    EXPECT_TRUE(permit_example->permits_certificate(*exact_example));
    const optional<x509_cert> child_example = parse_leaf_with_san_entries({tlv(0x82, ascii("www.example.com"))});
    ASSERT_TRUE(child_example.has_value());
    EXPECT_TRUE(permit_example->permits_certificate(*child_example));
    const optional<x509_cert> non_child_example = parse_leaf_with_san_entries({tlv(0x82, ascii("example1.com"))});
    ASSERT_TRUE(non_child_example.has_value());
    EXPECT_FALSE(permit_example->permits_certificate(*non_child_example));

    const optional<x509_cert> exclude_localhost =
            parse_test_extensions({nc_extension({}, {nc_subtree(0x82, ascii("localhost"))})});
    ASSERT_TRUE(exclude_localhost.has_value());
    EXPECT_FALSE(exclude_localhost->permits_certificate(*exact_localhost));
    EXPECT_FALSE(exclude_localhost->permits_certificate(*child_localhost));
    EXPECT_TRUE(exclude_localhost->permits_certificate(*non_child_localhost));

    const optional<x509_cert> permit_email =
            parse_test_extensions({nc_extension({nc_subtree(0x81, ascii("example.com"))}, {})});
    ASSERT_TRUE(permit_email.has_value());
    const optional<x509_cert> exact_email = parse_leaf_with_san_entries({tlv(0x81, ascii("user@example.com"))});
    ASSERT_TRUE(exact_email.has_value());
    const optional<x509_cert> child_email = parse_leaf_with_san_entries({tlv(0x81, ascii("user@sub.example.com"))});
    ASSERT_TRUE(child_email.has_value());
    EXPECT_TRUE(permit_email->permits_certificate(*exact_email));
    EXPECT_FALSE(permit_email->permits_certificate(*child_email));

    const optional<x509_cert> permit_uri =
            parse_test_extensions({nc_extension({nc_subtree(0x86, ascii("example.com"))}, {})});
    ASSERT_TRUE(permit_uri.has_value());
    const optional<x509_cert> exact_uri = parse_leaf_with_san_entries({tlv(0x86, ascii("http://example.com"))});
    ASSERT_TRUE(exact_uri.has_value());
    const optional<x509_cert> child_uri = parse_leaf_with_san_entries({tlv(0x86, ascii("http://sub.example.com"))});
    ASSERT_TRUE(child_uri.has_value());
    EXPECT_TRUE(permit_uri->permits_certificate(*exact_uri));
    EXPECT_FALSE(permit_uri->permits_certificate(*child_uri));
}

TEST(X509Test, PermitsCertificateSanDirectoryNameAndSubjectEmailConstraints) {
    const byte_vector org_rdn = name_rdn({name_attribute(oid_bytes("55040a"), 0x0C, ascii("Org"))});
    const byte_vector other_rdn = name_rdn({name_attribute(oid_bytes("55040a"), 0x0C, ascii("Other"))});
    const byte_vector org_name = sequence({org_rdn});
    const byte_vector other_name = sequence({other_rdn});
    const optional<x509_cert> permit_dir = parse_test_extensions({nc_extension({nc_subtree(0xA4, org_name)}, {})});
    ASSERT_TRUE(permit_dir.has_value());
    const optional<x509_cert> empty_subject = parse_test_extensions({});
    ASSERT_TRUE(empty_subject.has_value());
    EXPECT_TRUE(permit_dir->permits_certificate(*empty_subject));
    const optional<x509_cert> san_org = parse_leaf_with_san_entries({tlv(0xA4, org_name)});
    ASSERT_TRUE(san_org.has_value());
    EXPECT_TRUE(permit_dir->permits_certificate(*san_org));
    const optional<x509_cert> san_other = parse_leaf_with_san_entries({tlv(0xA4, other_name)});
    ASSERT_TRUE(san_other.has_value());
    EXPECT_FALSE(permit_dir->permits_certificate(*san_other));

    const byte_vector email_oid = oid_bytes("2a864886f70d010901");
    const byte_vector invalid_email_rdn = name_rdn({name_attribute(email_oid, 0x16, ascii("user@invalid.test"))});
    const optional<x509_cert> invalid_email_leaf = parse_test_extensions({}, sequence({invalid_email_rdn}));
    ASSERT_TRUE(invalid_email_leaf.has_value());
    const byte_vector valid_email_rdn = name_rdn({name_attribute(email_oid, 0x16, ascii("user@example.test"))});
    const optional<x509_cert> valid_email_leaf = parse_test_extensions({}, sequence({valid_email_rdn}));
    ASSERT_TRUE(valid_email_leaf.has_value());
    const optional<x509_cert> permit_email =
            parse_test_extensions({nc_extension({nc_subtree(0x81, ascii("example.test"))}, {})});
    ASSERT_TRUE(permit_email.has_value());
    EXPECT_FALSE(permit_email->permits_certificate(*invalid_email_leaf));
    EXPECT_TRUE(permit_email->permits_certificate(*valid_email_leaf));
}

TEST(X509Test, DefaultCertificateAccessorsAndInvalidSubordinate) {
    const x509_cert invalid;
    EXPECT_EQ(invalid.not_before(), system_clock::time_point());
    EXPECT_EQ(invalid.not_after(), system_clock::time_point());
    EXPECT_FALSE(invalid.subject_public_key().is_valid());
    EXPECT_TRUE(invalid.permits_purpose(x509_purpose::server_auth));
    EXPECT_TRUE(invalid.permits_purpose(x509_purpose::client_auth));
    EXPECT_FALSE(invalid.permits_certificate(x509_cert()));
    EXPECT_TRUE(invalid.uri_names().empty());
    EXPECT_TRUE(invalid.email_addresses().empty());
    EXPECT_FALSE(invalid.has_name_constraints());
    EXPECT_FALSE(invalid.has_unknown_critical_extension());
}


TEST(X509Test, PermitsCertificateIpv6Constraints) {
    const byte_vector v6_leaf_addr = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    const optional<x509_cert> leaf = parse_leaf_with_san_entries({tlv(0x87, v6_leaf_addr)});
    ASSERT_TRUE(leaf.has_value());
    const byte_vector v6_other = concat_der(
            {byte_vector{0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2}, byte_vector(16, 0xff)});
    const byte_vector v6_match = concat_der({v6_leaf_addr, byte_vector(16, 0xff)});
    const optional<x509_cert> permit = parse_test_extensions(
            {nc_extension({nc_subtree(0x87, v6_other), nc_subtree(0x87, v6_match), nc_subtree(0x87, v6_match)}, {})});
    ASSERT_TRUE(permit.has_value());
    EXPECT_TRUE(permit->permits_certificate(*leaf));
    const optional<x509_cert> permit_miss = parse_test_extensions({nc_extension({nc_subtree(0x87, v6_other)}, {})});
    ASSERT_TRUE(permit_miss.has_value());
    EXPECT_FALSE(permit_miss->permits_certificate(*leaf));
    const optional<x509_cert> exclude = parse_test_extensions({nc_extension({}, {nc_subtree(0x87, v6_match)})});
    ASSERT_TRUE(exclude.has_value());
    EXPECT_FALSE(exclude->permits_certificate(*leaf));
}

TEST(X509Test, RejectsMalformedConstraintTextsAndTruncatedStructures) {
    EXPECT_FALSE(parse_test_extensions({nc_extension({nc_subtree(0x81, ascii("user@"))}, {})}).has_value());
    const optional<x509_cert> bad_uri =
            parse_test_extensions({nc_extension({nc_subtree(0x86, ascii("bad..domain"))}, {})});
    ASSERT_TRUE(bad_uri.has_value());
    const optional<x509_cert> uri_leaf = parse_leaf_with_san_entries({tlv(0x86, ascii("http://host.example.com"))});
    ASSERT_TRUE(uri_leaf.has_value());
    EXPECT_FALSE(bad_uri->permits_certificate(*uri_leaf));
    const optional<x509_cert> dot_uri = parse_test_extensions({nc_extension({nc_subtree(0x86, ascii("."))}, {})});
    ASSERT_TRUE(dot_uri.has_value());
    EXPECT_FALSE(dot_uri->permits_certificate(*uri_leaf));

    EXPECT_FALSE(parse_test_extensions({extension(oid_bytes("551d25"), byte_vector{}, false)}).has_value());
    EXPECT_FALSE(parse_test_extensions({extension(oid_bytes("551d0f"), byte_vector{}, false)}).has_value());
    EXPECT_FALSE(parse_test_extensions({sequence({})}).has_value());

    const byte_vector algorithm = sha256_rsa_algorithm();
    const byte_vector tbs = sequence(test_tbs_parts());
    EXPECT_FALSE(parse_test_cert(sequence({tbs})).has_value());
    auto missing_validity = test_tbs_parts();
    missing_validity.resize(4);
    EXPECT_FALSE(parse_test_cert(test_certificate(missing_validity, algorithm)).has_value());

    const optional<x509_cert> plain = parse_test_cert(test_certificate(test_tbs_parts(), algorithm));
    ASSERT_TRUE(plain.has_value());
    EXPECT_FALSE(plain->verify_signature(x509_cert()));
}


TEST(X509Test, RejectsOtherNameEncodingEdgesAndExtensionTrailers) {
    const byte_vector smtp_oid = oid_bytes("2b06010505070809");
    const byte_vector value = tlv(0xA0, tlv(0x0C, ascii("user@example.com")));

    const optional<x509_cert> primitive = parse_with_san(sequence({tlv(0x80, {})}));
    ASSERT_TRUE(primitive.has_value());
    EXPECT_TRUE(primitive->email_addresses().empty());
    EXPECT_FALSE(
            parse_with_san(sequence({tlv(0xA0, concat_der({oid_tlv(smtp_oid), value, tlv(0x05, {})}))})).has_value());
    EXPECT_FALSE(parse_with_san(sequence({tlv(0xA0, concat_der({oid_tlv(smtp_oid),
                                                                tlv(0xA0, tlv(0x13, ascii("user@example.com")))}))}))
                         .has_value());

    auto validity_wrong_tag = test_tbs_parts();
    validity_wrong_tag[4] = sequence({tlv(0x05, {})});
    EXPECT_FALSE(parse_test_cert(test_certificate(validity_wrong_tag, sha256_rsa_algorithm())).has_value());
}

TEST(X509Test, RejectsNameConstraintSubtreeTrailingData) {
    const byte_vector leaf = ascii("example.com");
    const optional<x509_cert> good_leaf = parse_leaf_with_san_entries({tlv(0x82, leaf)});
    ASSERT_TRUE(good_leaf.has_value());
    const optional<x509_cert> baseline = parse_test_extensions({nc_extension({nc_subtree(0x82, leaf)}, {})});
    ASSERT_TRUE(baseline.has_value());
    EXPECT_TRUE(baseline->permits_certificate(*good_leaf));

    const byte_vector subtree_with_trailing = sequence({concat_der({tlv(0x82, leaf), tlv(0x05, {})})});
    EXPECT_FALSE(parse_test_extensions({nc_extension({subtree_with_trailing}, {})}).has_value());
}

TEST(X509Test, CoversCrossFamilyIpConstraintsAndMalformedEnvelopeBranches) {
    const optional<x509_cert> v4_leaf = parse_leaf_with_san_entries({tlv(0x87, {192, 168, 0, 1})});
    ASSERT_TRUE(v4_leaf.has_value());
    const byte_vector v6_constraint = concat_der({byte_vector(16, 0), byte_vector(16, 0xFF)});
    const optional<x509_cert> permit_v6 = parse_test_extensions({nc_extension({nc_subtree(0x87, v6_constraint)}, {})});
    ASSERT_TRUE(permit_v6.has_value());
    EXPECT_FALSE(permit_v6->permits_certificate(*v4_leaf));

    const byte_vector v6_address = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    const optional<x509_cert> v6_leaf = parse_leaf_with_san_entries({tlv(0x87, v6_address)});
    ASSERT_TRUE(v6_leaf.has_value());
    const byte_vector v4_constraint = concat_der({byte_vector{10, 0, 0, 0}, byte_vector{255, 255, 255, 0}});
    const optional<x509_cert> permit_v4 = parse_test_extensions({nc_extension({nc_subtree(0x87, v4_constraint)}, {})});
    ASSERT_TRUE(permit_v4.has_value());
    EXPECT_FALSE(permit_v4->permits_certificate(*v6_leaf));

    const byte_vector algorithm = sha256_rsa_algorithm();
    vector<byte_vector> short_parts;
    short_parts.push_back(test_tbs_parts()[0]);
    short_parts.push_back(test_tbs_parts()[1]);
    EXPECT_FALSE(parse_test_cert(test_certificate(short_parts, algorithm)).has_value());

    auto empty_extensions = test_tbs_parts();
    empty_extensions.push_back(tlv(0xA3, {}));
    EXPECT_FALSE(parse_test_cert(test_certificate(empty_extensions, algorithm)).has_value());

    auto primitive_validity = test_tbs_parts();
    primitive_validity[4] = tlv(0x10, {});
    EXPECT_FALSE(parse_test_cert(test_certificate(primitive_validity, algorithm)).has_value());

    EXPECT_FALSE(parse_test_extensions({extension(oid_bytes("551d1f"), tlv(0x04, {}), false)}).has_value());
    EXPECT_FALSE(parse_test_extensions({extension(oid_bytes("551d25"), byte_vector{}, false)}).has_value());
    const byte_vector crl_dp =
            sequence({sequence({tlv(0xA0, tlv(0xA0, tlv(0x86, ascii("http://crl.example.com/a.crl"))))})});
    const optional<x509_cert> duplicate_crl_dp = parse_test_extensions(
            {extension(oid_bytes("551d1f"), crl_dp, false), extension(oid_bytes("551d1f"), crl_dp, false)});
    ASSERT_TRUE(duplicate_crl_dp.has_value());
    EXPECT_FALSE(duplicate_crl_dp->has_unknown_critical_extension());

    const optional<x509_cert> plain = parse_test_cert(test_certificate(test_tbs_parts(), algorithm));
    ASSERT_TRUE(plain.has_value());
    const x509_cert invalid;
    EXPECT_FALSE(invalid.verify_signature(*plain));
    EXPECT_FALSE(plain->verify_signature(invalid));
}

TEST(X509Test, RejectsEmptyTbsCertificateSequence) {
    const vector<byte_vector> empty_tbs;
    EXPECT_FALSE(parse_test_cert(test_certificate(empty_tbs, sha256_rsa_algorithm())).has_value());
}
