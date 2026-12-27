#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    void expect_bytes(const byte_vector& actual, const byte_t* expected, const size_t size) {
        ASSERT_EQ(actual.size(), size);
        for (size_t i = 0; i < size; ++i) {
            EXPECT_EQ(actual[i], expected[i]) << "byte index " << i;
        }
    }

    constexpr string_view sample_certificate_pem = "-----BEGIN CERTIFICATE-----\n"
                                                   "MAMCASo=\n"
                                                   "-----END CERTIFICATE-----\n";

    constexpr byte_t sample_certificate_der[] = {0x30, 0x03, 0x02, 0x01, 0x2A};

    constexpr string_view test_server_certificate_pem =
            "-----BEGIN CERTIFICATE-----\n"
            "MIIDJTCCAg2gAwIBAgIUGiJo9w3/on8FOc5fMW6MyeBZLqkwDQYJKoZIhvcNAQEL\n"
            "BQAwFDESMBAGA1UEAwwJbG9jYWxob3N0MB4XDTI2MTEzMDIyMTkwNFoXDTM2MTEy\n"
            "NzIyMTkwNFowFDESMBAGA1UEAwwJbG9jYWxob3N0MIIBIjANBgkqhkiG9w0BAQEF\n"
            "AAOCAQ8AMIIBCgKCAQEAkankPv/nU33xIbRoL5CaY64rvpNiSxE8Q1ZohALfA3vc\n"
            "zT7tyElF/nCH6xXQvj0G2TAnJ6cFCyc0iA+GDPr5h2QLBZyMEAK44V7YB16aqlQh\n"
            "2kqFxPeatoA9Rpi7BSOLCs0ZYwe8K3Pxd8mHbbgNo/nXZ9hFmoS/tUI+ujT3Ot3s\n"
            "lTcuuy3S79OCug3OUQKsNpb5i7sRfxj+p+oND9BChU+Qy18/lvZtEO9cHSzhszkw\n"
            "rjSUu2gmg/957LM/AiOw2iR8FuU6VCeBoBUHgsq/lMYJDFWyVUsmUFjtSY/QvUOw\n"
            "STMoCYMfjR4WdjDPxpCEOgVc6hP1bPbRl8Danc5vWQIDAQABo28wbTAdBgNVHQ4E\n"
            "FgQUWFiYwxfoKeAJ4Bfi3NO+QMxCY+swHwYDVR0jBBgwFoAUWFiYwxfoKeAJ4Bfi\n"
            "3NO+QMxCY+swDwYDVR0TAQH/BAUwAwEB/zAaBgNVHREEEzARgglsb2NhbGhvc3SH\n"
            "BH8AAAEwDQYJKoZIhvcNAQELBQADggEBAAwFkZMdNdKl3l8vLAyyUn+lv8qD3k7W\n"
            "615TEn1/jnpatda6L+Cv8/p2R3Z/+iBpNZVAf/4CsGtfFf3NaedzhSJTgfJHHzhH\n"
            "q/J3OZkhiihuDkCXtHWjFDwZTUJc4TZTboq98mvGcTLnShx8EBpL7nFosC5guUjV\n"
            "sfxEr4QSPpdTi9/v/IhNhTnGhq3AaNH/3Z7NrD6/i/zPnB8Mw2UOeCGkgI/veGxX\n"
            "ycl7TL0vzUNGcEqppp4UjZOQpckJvfw8LF1CrgKWTGT+dy5QBNkcM9pPzwPKMqw3\n"
            "SnZBt3QEJwTUF/mscSYxnY1FD0IWRZjJixbUuwBHJjib7EyRukWFN8c=\n"
            "-----END CERTIFICATE-----\n";
} // namespace


TEST(PemTest, DecodesSingleBlock) {
    const optional<pem_block> block = pem_decode(string_view(sample_certificate_pem));
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, "CERTIFICATE");
    expect_bytes(block->der, sample_certificate_der, sizeof(sample_certificate_der));
}

TEST(PemTest, RoundTripsRepositoryCertificate) {
    const optional<pem_block> block = pem_decode(string_view(test_server_certificate_pem));
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, "CERTIFICATE");
    ASSERT_FALSE(block->der.empty());
    EXPECT_EQ(block->der[0], 0x30);

    const string reencoded = pem_encode(block->label.view(), block->der.view());
    EXPECT_EQ(reencoded, test_server_certificate_pem);

    der_reader reader(block->der.view());
    asn1_element certificate;
    ASSERT_TRUE(reader.next(certificate));
    EXPECT_EQ(certificate.tag, asn1_tag::sequence);
    EXPECT_EQ(certificate.header_size, 4u);
    ASSERT_TRUE(reader.enter(certificate));

    asn1_element tbs_certificate;
    ASSERT_TRUE(reader.next(tbs_certificate));
    EXPECT_EQ(tbs_certificate.tag, asn1_tag::sequence);
    ASSERT_TRUE(reader.enter(tbs_certificate));

    asn1_element version;
    ASSERT_TRUE(reader.next(version));
    EXPECT_EQ(version.tag_class, asn1_class::context);
    EXPECT_EQ(version.tag_number, 0u);
    EXPECT_TRUE(version.constructed);
    ASSERT_TRUE(reader.enter(version));
    asn1_element version_integer;
    ASSERT_TRUE(reader.next(version_integer));
    EXPECT_EQ(version_integer.tag, asn1_tag::integer);
    ASSERT_EQ(version_integer.value.size(), 1u);
    EXPECT_EQ(version_integer.value[0], 0x02);
    EXPECT_TRUE(reader.leave());

    asn1_element serial;
    ASSERT_TRUE(reader.next(serial));
    EXPECT_EQ(serial.tag, asn1_tag::integer);

    EXPECT_TRUE(reader.leave());
    EXPECT_TRUE(reader.leave());
    EXPECT_TRUE(reader.empty());
}

TEST(PemTest, EncodeRoundTripMatchesExpectedText) {
    const string encoded = pem_encode("CERTIFICATE", const_byte_view(sample_certificate_der));
    EXPECT_EQ(encoded, sample_certificate_pem);

    const optional<pem_block> block = pem_decode(encoded.view());
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, "CERTIFICATE");
    expect_bytes(block->der, sample_certificate_der, sizeof(sample_certificate_der));
}

TEST(PemTest, EncodeWrapsAtSixtyFourChars) {
    byte_vector payload;
    for (size_t i = 0; i < 100; ++i) {
        payload.push_back(static_cast<byte_t>(i));
    }

    const string encoded = pem_encode("EC PRIVATE KEY", payload.view());
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[encoded.size() - 1], '\n');

    size_t line_start = 0;
    size_t body_lines = 0;
    for (size_t i = 0; i <= encoded.size(); ++i) {
        if (i == encoded.size() || encoded[i] == '\n') {
            const size_t line_length = i - line_start;
            if (line_length > 0 && encoded[line_start] != '-') {
                ++body_lines;
                EXPECT_LE(line_length, 64u);
            }
            line_start = i + 1;
        }
    }
    EXPECT_EQ(body_lines, 3u);

    const optional<pem_block> block = pem_decode(encoded.view());
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, "EC PRIVATE KEY");
    ASSERT_EQ(block->der.size(), payload.size());
    for (size_t i = 0; i < payload.size(); ++i) {
        EXPECT_EQ(block->der[i], payload[i]);
    }
}

TEST(PemTest, DecodeNextAdvancesCursor) {
    const byte_t second_der[] = {0x02, 0x01, 0x2A};
    string text = pem_encode("CERTIFICATE", const_byte_view(sample_certificate_der));
    text.append(pem_encode("PRIVATE KEY", const_byte_view(second_der)));

    string_view cursor = text.view();
    const optional<pem_block> first = pem_decode_next(cursor);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->label, "CERTIFICATE");

    const optional<pem_block> second = pem_decode_next(cursor);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->label, "PRIVATE KEY");
    expect_bytes(second->der, second_der, sizeof(second_der));

    EXPECT_FALSE(pem_decode_next(cursor).has_value());
    EXPECT_TRUE(cursor.empty());
}

TEST(PemTest, SupportsHyphenInLabel) {
    const string encoded = pem_encode("X-509-TEST", const_byte_view(sample_certificate_der));
    const optional<pem_block> block = pem_decode(encoded.view());
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, "X-509-TEST");
    expect_bytes(block->der, sample_certificate_der, sizeof(sample_certificate_der));
}

TEST(PemTest, DecodesWithLeadingTextAndCrlf) {
    const string text = "Bag Attributes\r\n    friendlyName: test\r\n"
                        "-----BEGIN CERTIFICATE-----\r\n"
                        "MAMCASo=\r\n"
                        "-----END CERTIFICATE-----\r\n";
    const optional<pem_block> block = pem_decode(text.view());
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, "CERTIFICATE");
    expect_bytes(block->der, sample_certificate_der, sizeof(sample_certificate_der));
}

TEST(PemTest, RejectsBadBase64) {
    const string text = "-----BEGIN CERTIFICATE-----\n!!!!\n-----END CERTIFICATE-----\n";
    EXPECT_FALSE(pem_decode(text.view()).has_value());
}

TEST(PemTest, RejectsMissingEnd) {
    const string text = "-----BEGIN CERTIFICATE-----\nMAMCASo=\n";
    EXPECT_FALSE(pem_decode(text.view()).has_value());
}

TEST(PemTest, RejectsMismatchedLabel) {
    const string text = "-----BEGIN CERTIFICATE-----\nMAMCASo=\n-----END PRIVATE KEY-----\n";
    EXPECT_FALSE(pem_decode(text.view()).has_value());
}

TEST(PemTest, RejectsInvalidDecodeLabel) {
    const string text = "-----BEGIN certificate-----\nMAMCASo=\n-----END certificate-----\n";
    EXPECT_FALSE(pem_decode(text.view()).has_value());
}

TEST(PemTest, EncodeRejectsInvalidLabel) {
    EXPECT_THROW(static_cast<void>(pem_encode("", const_byte_view(sample_certificate_der))), value_exception);
    EXPECT_THROW(static_cast<void>(pem_encode("bad!", const_byte_view(sample_certificate_der))), value_exception);
}

TEST(PemTest, DecodeWithoutAnyBlockReturnsNull) {
    EXPECT_FALSE(pem_decode("").has_value());
    EXPECT_FALSE(pem_decode("no pem data here").has_value());
}

TEST(PemTest, DecodeNextSkipsMalformedBlock) {
    string text = "-----BEGIN CERTIFICATE-----\n!!!!\n-----END CERTIFICATE-----\n";
    text.append(pem_encode("CERTIFICATE", const_byte_view(sample_certificate_der)));
    string_view cursor = text.view();
    EXPECT_FALSE(pem_decode_next(cursor).has_value());
    ASSERT_FALSE(cursor.empty());
    const optional<pem_block> block = pem_decode_next(cursor);
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, "CERTIFICATE");
    expect_bytes(block->der, sample_certificate_der, sizeof(sample_certificate_der));
}

TEST(PemTest, DecodeNextSkipsMismatchedLabelBlock) {
    string text = "-----BEGIN CERTIFICATE-----\nMAMCASo=\n-----END PRIVATE KEY-----\n";
    text.append(pem_encode("CERTIFICATE", const_byte_view(sample_certificate_der)));
    string_view cursor = text.view();
    EXPECT_FALSE(pem_decode_next(cursor).has_value());
    ASSERT_FALSE(cursor.empty());
    const optional<pem_block> block = pem_decode_next(cursor);
    ASSERT_TRUE(block.has_value());
    expect_bytes(block->der, sample_certificate_der, sizeof(sample_certificate_der));
}

TEST(PemTest, AcceptsUppercaseZBoundaryInLabel) {
    const string encoded = pem_encode("X-Z", const_byte_view(sample_certificate_der));
    const optional<pem_block> block = pem_decode(encoded.view());
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, "X-Z");
    expect_bytes(block->der, sample_certificate_der, sizeof(sample_certificate_der));
}

TEST(PemTest, DecodeIgnoresCarriageReturnOutsideView) {
    string text = pem_encode("CERTIFICATE", const_byte_view(sample_certificate_der));
    text.back() = '\r';
    string_view cursor(text.data(), text.size() - 1);
    const optional<pem_block> block = pem_decode_next(cursor);
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, "CERTIFICATE");
    EXPECT_TRUE(cursor.empty());
}

TEST(PemTest, DecodeIgnoresNewlineOutsideView) {
    const string text = pem_encode("CERTIFICATE", const_byte_view(sample_certificate_der));
    string_view cursor(text.data(), text.size() - 1);
    const optional<pem_block> block = pem_decode_next(cursor);
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->label, "CERTIFICATE");
    EXPECT_TRUE(cursor.empty());
}
