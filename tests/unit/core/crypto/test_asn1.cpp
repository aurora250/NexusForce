#include "../../../../src/core/crypto/ct_arith.hpp"
#include "../../../../src/core/crypto/crypto_internal.hpp"
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    void expect_bytes(const byte_vector& actual, const byte_t* expected, const size_t size) {
        ASSERT_EQ(actual.size(), size);
        for (size_t i = 0; i < size; ++i) {
            EXPECT_EQ(actual[i], expected[i]) << "byte index " << i;
        }
    }

    void expect_view(const const_byte_view& actual, const byte_vector& expected) {
        ASSERT_EQ(actual.size(), expected.size());
        for (size_t i = 0; i < expected.size(); ++i) {
            EXPECT_EQ(actual[i], expected[i]) << "byte index " << i;
        }
    }

    const_byte_view view_of(const byte_vector& data) { return const_byte_view(data.data(), data.size()); }

    const_byte_view text_bytes(const char* text) {
        const string_view value(text);
        return const_byte_view(reinterpret_cast<const byte_t*>(value.data()), value.size());
    }

    void expect_byte_views(const const_byte_view actual, const const_byte_view expected) {
        ASSERT_EQ(actual.size(), expected.size());
        for (size_t i = 0; i < expected.size(); ++i) {
            EXPECT_EQ(actual[i], expected[i]) << "byte index " << i;
        }
    }

    byte_vector make_tlv(const byte_t tag, const const_byte_view content) {
        byte_vector out;
        out.push_back(tag);
        if (content.size() < 0x80) {
            out.push_back(static_cast<byte_t>(content.size()));
        } else {
            byte_t reversed[4];
            size_t count = 0;
            size_t remaining = content.size();
            while (remaining != 0) {
                reversed[count++] = static_cast<byte_t>(remaining & 0xFFU);
                remaining >>= 8;
            }
            out.push_back(static_cast<byte_t>(0x80U | count));
            for (size_t i = count; i > 0; --i) {
                out.push_back(reversed[i - 1]);
            }
        }
        out.insert(out.end(), content.begin(), content.end());
        return out;
    }

    byte_vector join_bytes(const vector<byte_vector>& parts) {
        byte_vector out;
        for (const byte_vector& part: parts) {
            out.insert(out.end(), part.begin(), part.end());
        }
        return out;
    }

    byte_vector make_constructed(const byte_t tag, const vector<byte_vector>& parts) {
        const byte_vector content = join_bytes(parts);
        return make_tlv(tag, const_byte_view(content.data(), content.size()));
    }

    byte_vector make_sequence(const vector<byte_vector>& parts) { return make_constructed(0x30, parts); }

    byte_vector make_set(const vector<byte_vector>& parts) { return make_constructed(0x31, parts); }

    byte_vector make_name_attribute(const byte_t* oid, const size_t oid_size, const byte_t value_tag,
                                    const const_byte_view value) {
        vector<byte_vector> parts;
        parts.push_back(make_tlv(0x06, const_byte_view(oid, oid_size)));
        parts.push_back(make_tlv(value_tag, value));
        return make_sequence(parts);
    }

    byte_vector make_single_rdn_name(const byte_t* oid, const size_t oid_size, const byte_t value_tag,
                                     const const_byte_view value) {
        vector<byte_vector> attributes;
        attributes.push_back(make_name_attribute(oid, oid_size, value_tag, value));
        vector<byte_vector> rdns;
        rdns.push_back(make_set(attributes));
        return make_sequence(rdns);
    }

    byte_vector make_digest_algorithm_identifier(const byte_t* oid, const size_t oid_size) {
        vector<byte_vector> parts;
        parts.push_back(make_tlv(0x06, const_byte_view(oid, oid_size)));
        parts.push_back(make_tlv(0x05, const_byte_view{}));
        return make_sequence(parts);
    }

    byte_vector make_mgf1_identifier(const byte_t* hash_oid, const size_t hash_oid_size) {
        vector<byte_vector> parts;
        parts.push_back(make_tlv(0x06, const_byte_view(inner::OID_MGF1, sizeof(inner::OID_MGF1))));
        parts.push_back(make_digest_algorithm_identifier(hash_oid, hash_oid_size));
        return make_sequence(parts);
    }

    byte_vector make_algorithm_identifier(const const_byte_view oid,
                                          const const_byte_view parameters = const_byte_view{}) {
        vector<byte_vector> parts;
        parts.push_back(make_tlv(0x06, oid));
        if (!parameters.empty()) {
            byte_vector parameter(parameters.begin(), parameters.end());
            parts.push_back(move(parameter));
        }
        return make_sequence(parts);
    }

    asn1_element first_element(const byte_vector& der) {
        der_reader reader(view_of(der));
        asn1_element element{};
        reader.next(element);
        return element;
    }

    asn1_element make_element(const asn1_tag tag, const const_byte_view value, const bool constructed = false,
                              const asn1_class tag_class = asn1_class::universal, const uint8_t tag_number = 0) {
        asn1_element element{};
        element.tag = tag;
        element.constructed = constructed;
        element.header_size = 2;
        element.value = value;
        element.raw = value;
        element.tag_class = tag_class;
        element.tag_number = tag_number;
        return element;
    }
} // namespace


TEST(DerReaderTest, ParsesSequenceAndIntegers) {
    const byte_t data[] = {0x30, 0x06, 0x02, 0x01, 0x00, 0x02, 0x01, 0x7F};
    der_reader reader{const_byte_view(data)};

    asn1_element sequence;
    ASSERT_TRUE(reader.next(sequence));
    EXPECT_EQ(sequence.tag, asn1_tag::sequence);
    EXPECT_TRUE(sequence.constructed);
    EXPECT_EQ(sequence.header_size, 2u);
    EXPECT_EQ(sequence.value.size(), 6u);
    EXPECT_EQ(sequence.raw.size(), 8u);
    EXPECT_TRUE(reader.empty());

    ASSERT_TRUE(reader.enter(sequence));
    EXPECT_FALSE(reader.empty());

    asn1_element first;
    ASSERT_TRUE(reader.next(first));
    EXPECT_EQ(first.tag, asn1_tag::integer);
    EXPECT_FALSE(first.constructed);
    ASSERT_EQ(first.value.size(), 1u);
    EXPECT_EQ(first.value[0], 0x00);

    asn1_element second;
    ASSERT_TRUE(reader.next(second));
    ASSERT_EQ(second.value.size(), 1u);
    EXPECT_EQ(second.value[0], 0x7F);
    EXPECT_TRUE(reader.empty());
    EXPECT_EQ(reader.remaining().size(), 0u);

    EXPECT_FALSE(reader.next(second));
    EXPECT_TRUE(reader.leave());
    EXPECT_TRUE(reader.empty());
    EXPECT_FALSE(reader.leave());
}

TEST(DerReaderTest, ParsesSet) {
    const byte_t data[] = {0x31, 0x03, 0x02, 0x01, 0x01};
    der_reader reader{const_byte_view(data)};

    asn1_element set_element;
    ASSERT_TRUE(reader.next(set_element));
    EXPECT_EQ(set_element.tag, asn1_tag::set);
    EXPECT_TRUE(set_element.constructed);
    ASSERT_TRUE(reader.enter(set_element));

    asn1_element integer;
    ASSERT_TRUE(reader.next(integer));
    ASSERT_EQ(integer.value.size(), 1u);
    EXPECT_EQ(integer.value[0], 0x01);
    EXPECT_TRUE(reader.leave());
}

TEST(DerReaderTest, RejectsTruncatedHeader) {
    const byte_t data[] = {0x02};
    der_reader reader{const_byte_view(data)};
    asn1_element element{};
    EXPECT_FALSE(reader.next(element));
}

TEST(DerReaderTest, RejectsTruncatedLength) {
    const byte_t data[] = {0x02, 0x81};
    der_reader reader{const_byte_view(data)};
    asn1_element element{};
    EXPECT_FALSE(reader.next(element));
}

TEST(DerReaderTest, RejectsTruncatedContent) {
    const byte_t data[] = {0x30, 0x03, 0x02, 0x01};
    der_reader reader{const_byte_view(data)};
    asn1_element element{};
    EXPECT_FALSE(reader.next(element));
}

TEST(DerReaderTest, RejectsNonMinimalLength) {
    const byte_t data[] = {0x04, 0x81, 0x05, 0x01, 0x02, 0x03, 0x04, 0x05};
    der_reader reader{const_byte_view(data)};
    asn1_element element{};
    EXPECT_FALSE(reader.next(element));
}

TEST(DerReaderTest, RejectsIndefiniteLength) {
    const byte_t data[] = {0x30, 0x80, 0x00, 0x00};
    der_reader reader{const_byte_view(data)};
    asn1_element element{};
    EXPECT_FALSE(reader.next(element));
}

TEST(DerReaderTest, ParsesEnumeratedAndStringTags) {
    const byte_t enumerated[] = {0x0A, 0x01, 0x02};
    der_reader first_reader{const_byte_view(enumerated)};
    asn1_element element{};
    ASSERT_TRUE(first_reader.next(element));
    EXPECT_EQ(element.tag, asn1_tag::enumerated);
    EXPECT_FALSE(element.constructed);
    ASSERT_EQ(element.value.size(), 1u);
    EXPECT_EQ(element.value[0], 0x02);

    const byte_t strings[] = {0x12, 0x02, 0x31, 0x32, 0x14, 0x01, 0x41, 0x1E, 0x02, 0x00, 0x41};
    der_reader second_reader{const_byte_view(strings)};
    ASSERT_TRUE(second_reader.next(element));
    EXPECT_EQ(element.tag, asn1_tag::numeric_string);
    ASSERT_TRUE(second_reader.next(element));
    EXPECT_EQ(element.tag, asn1_tag::t61_string);
    ASSERT_TRUE(second_reader.next(element));
    EXPECT_EQ(element.tag, asn1_tag::bmp_string);
    EXPECT_TRUE(second_reader.empty());
}

TEST(DerReaderTest, RejectsUnknownTag) {
    const byte_t end_of_content[] = {0x00, 0x00};
    der_reader first_reader{const_byte_view(end_of_content)};
    asn1_element element{};
    EXPECT_FALSE(first_reader.next(element));

    const byte_t high_tag[] = {0x1F, 0x01, 0x01};
    der_reader second_reader{const_byte_view(high_tag)};
    EXPECT_FALSE(second_reader.next(element));
}

TEST(DerReaderTest, EnforcesDerConstructedBit) {
    const byte_t constructed_integer[] = {0x22, 0x00};
    der_reader first_reader{const_byte_view(constructed_integer)};
    asn1_element element{};
    EXPECT_FALSE(first_reader.next(element));

    const byte_t primitive_sequence[] = {0x10, 0x00};
    der_reader second_reader{const_byte_view(primitive_sequence)};
    EXPECT_FALSE(second_reader.next(element));

    const byte_t primitive_set[] = {0x11, 0x00};
    der_reader third_reader{const_byte_view(primitive_set)};
    EXPECT_FALSE(third_reader.next(element));
}

TEST(DerReaderTest, ReadsContextSpecificTags) {
    const byte_t data[] = {0x30, 0x0C, 0xA0, 0x05, 0x06, 0x03, 0x2A, 0x03, 0x04, 0xA3, 0x03, 0x04, 0x01, 0xFF};
    der_reader reader{const_byte_view(data)};

    asn1_element sequence;
    ASSERT_TRUE(reader.next(sequence));
    ASSERT_TRUE(reader.enter(sequence));

    asn1_element first;
    ASSERT_TRUE(reader.next(first));
    EXPECT_EQ(first.tag_class, asn1_class::context);
    EXPECT_EQ(first.tag_number, 0u);
    EXPECT_TRUE(first.constructed);
    EXPECT_EQ(first.tag, static_cast<asn1_tag>(0xA0));
    ASSERT_TRUE(reader.enter(first));
    asn1_element oid_element{};
    ASSERT_TRUE(reader.next(oid_element));
    EXPECT_EQ(oid_element.tag, asn1_tag::oid);
    ASSERT_EQ(oid_element.value.size(), 3u);
    const optional<oid> parsed = oid::parse(oid_element.value);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->to_string(), "1.2.3.4");
    EXPECT_TRUE(reader.leave());

    asn1_element second;
    ASSERT_TRUE(reader.next(second));
    EXPECT_EQ(second.tag_class, asn1_class::context);
    EXPECT_EQ(second.tag_number, 3u);
    EXPECT_TRUE(second.constructed);
    EXPECT_EQ(second.tag, static_cast<asn1_tag>(0xA3));
    ASSERT_TRUE(reader.enter(second));
    asn1_element octets{};
    ASSERT_TRUE(reader.next(octets));
    ASSERT_EQ(octets.value.size(), 1u);
    EXPECT_EQ(octets.value[0], 0xFF);
    EXPECT_TRUE(reader.leave());

    EXPECT_TRUE(reader.leave());
    EXPECT_TRUE(reader.empty());
}

TEST(DerReaderTest, EntersNestedContextSpecificSequence) {
    const byte_t data[] = {0xA0, 0x04, 0x30, 0x02, 0x05, 0x00};
    der_reader reader{const_byte_view(data)};

    asn1_element outer;
    ASSERT_TRUE(reader.next(outer));
    EXPECT_EQ(outer.tag_class, asn1_class::context);
    EXPECT_EQ(outer.tag_number, 0u);
    ASSERT_TRUE(reader.enter(outer));

    asn1_element sequence;
    ASSERT_TRUE(reader.next(sequence));
    EXPECT_EQ(sequence.tag, asn1_tag::sequence);
    ASSERT_TRUE(reader.enter(sequence));

    asn1_element null_element{};
    ASSERT_TRUE(reader.next(null_element));
    EXPECT_EQ(null_element.tag, asn1_tag::null_value);
    EXPECT_TRUE(null_element.value.empty());
    EXPECT_TRUE(reader.leave());
    EXPECT_TRUE(reader.leave());
    EXPECT_TRUE(reader.empty());
}

TEST(DerReaderTest, ReadsApplicationAndPrivateClasses) {
    const byte_t data[] = {0x41, 0x01, 0xAA, 0xE0, 0x00};
    der_reader reader{const_byte_view(data)};

    asn1_element application{};
    ASSERT_TRUE(reader.next(application));
    EXPECT_EQ(application.tag_class, asn1_class::application);
    EXPECT_EQ(application.tag_number, 1u);
    EXPECT_FALSE(application.constructed);
    EXPECT_EQ(application.tag, static_cast<asn1_tag>(0x41));
    ASSERT_EQ(application.value.size(), 1u);
    EXPECT_EQ(application.value[0], 0xAA);

    asn1_element private_element{};
    ASSERT_TRUE(reader.next(private_element));
    EXPECT_EQ(private_element.tag_class, asn1_class::private_);
    EXPECT_EQ(private_element.tag_number, 0u);
    EXPECT_TRUE(private_element.constructed);
    EXPECT_TRUE(reader.enter(private_element));
    EXPECT_TRUE(reader.leave());
    EXPECT_TRUE(reader.empty());
}

TEST(DerRoundTripTest, ContextSpecificSequenceShape) {
    const byte_t expected[] = {0x30, 0x0C, 0xA0, 0x05, 0x06, 0x03, 0x2A, 0x03, 0x04, 0xA3, 0x03, 0x04, 0x01, 0xFF};
    const byte_t oid_bytes[] = {0x2A, 0x03, 0x04};
    const byte_t octet_value[] = {0xFF};

    der_writer inner_writer;
    inner_writer.write_oid(const_byte_view(oid_bytes));
    const byte_vector oid_der = inner_writer.finish();

    der_writer octet_writer;
    octet_writer.write_octet_string(const_byte_view(octet_value));
    const byte_vector octet_der = octet_writer.finish();

    byte_vector rebuilt;
    rebuilt.push_back(0x30);
    rebuilt.push_back(static_cast<byte_t>(2 + oid_der.size() + 2 + octet_der.size()));
    rebuilt.push_back(0xA0);
    rebuilt.push_back(static_cast<byte_t>(oid_der.size()));
    rebuilt.insert(rebuilt.end(), oid_der.begin(), oid_der.end());
    rebuilt.push_back(0xA3);
    rebuilt.push_back(static_cast<byte_t>(octet_der.size()));
    rebuilt.insert(rebuilt.end(), octet_der.begin(), octet_der.end());

    expect_bytes(rebuilt, expected, sizeof(expected));

    der_reader reader(rebuilt.view());
    asn1_element sequence;
    ASSERT_TRUE(reader.next(sequence));
    ASSERT_TRUE(reader.enter(sequence));

    asn1_element first;
    ASSERT_TRUE(reader.next(first));
    EXPECT_EQ(first.tag_class, asn1_class::context);
    EXPECT_EQ(first.tag_number, 0u);
    ASSERT_TRUE(reader.enter(first));
    asn1_element oid_element{};
    ASSERT_TRUE(reader.next(oid_element));
    expect_view(oid_element.raw, oid_der);
    EXPECT_TRUE(reader.leave());

    asn1_element second;
    ASSERT_TRUE(reader.next(second));
    EXPECT_EQ(second.tag_class, asn1_class::context);
    EXPECT_EQ(second.tag_number, 3u);
    ASSERT_TRUE(reader.enter(second));
    asn1_element octets{};
    ASSERT_TRUE(reader.next(octets));
    expect_view(octets.raw, octet_der);
    EXPECT_TRUE(reader.leave());

    EXPECT_TRUE(reader.leave());
}

TEST(DerReaderTest, EnterRequiresConstructedElement) {
    const byte_t data[] = {0x02, 0x01, 0x2A};
    der_reader reader{const_byte_view(data)};
    asn1_element element{};
    ASSERT_TRUE(reader.next(element));
    EXPECT_FALSE(reader.enter(element));
    EXPECT_FALSE(reader.leave());
}

TEST(DerReaderTest, RejectsChildBeyondParent) {
    const byte_t data[] = {0x30, 0x02, 0x04, 0x05};
    der_reader reader{const_byte_view(data)};

    asn1_element sequence;
    ASSERT_TRUE(reader.next(sequence));
    ASSERT_TRUE(reader.enter(sequence));

    asn1_element child{};
    EXPECT_FALSE(reader.next(child));
    EXPECT_TRUE(reader.leave());
    EXPECT_TRUE(reader.empty());
}

TEST(DerReaderTest, RejectsTooDeepNesting) {
    der_writer writer;
    for (size_t i = 0; i < 65; ++i) {
        writer.begin_sequence();
    }
    for (size_t i = 0; i < 65; ++i) {
        writer.end_sequence();
    }
    const byte_vector encoded = writer.finish();

    der_reader reader(encoded.view());
    asn1_element element{};
    size_t entered = 0;
    while (reader.next(element)) {
        if (!reader.enter(element)) {
            break;
        }
        ++entered;
    }
    EXPECT_EQ(entered, 64u);
}

TEST(DerReaderTest, AllowsSixtyFourNestingLevels) {
    der_writer writer;
    for (size_t i = 0; i < 64; ++i) {
        writer.begin_sequence();
    }
    for (size_t i = 0; i < 64; ++i) {
        writer.end_sequence();
    }
    const byte_vector encoded = writer.finish();

    der_reader reader(encoded.view());
    asn1_element element{};
    for (size_t i = 0; i < 64; ++i) {
        ASSERT_TRUE(reader.next(element));
        ASSERT_TRUE(reader.enter(element)) << "depth " << i;
    }
    EXPECT_TRUE(reader.empty());
    for (size_t i = 0; i < 64; ++i) {
        EXPECT_TRUE(reader.leave());
    }
    EXPECT_FALSE(reader.leave());
}

TEST(DerWriterTest, MinimalIntegerEncoding) {
    struct integer_case {
        uint64_t value;
        byte_t expected[11];
        size_t length;
    };

    const integer_case cases[] = {
            {0, {0x02, 0x01, 0x00}, 3},
            {127, {0x02, 0x01, 0x7F}, 3},
            {128, {0x02, 0x02, 0x00, 0x80}, 4},
            {255, {0x02, 0x02, 0x00, 0xFF}, 4},
            {256, {0x02, 0x02, 0x01, 0x00}, 4},
            {0x7FFFFFFFULL, {0x02, 0x04, 0x7F, 0xFF, 0xFF, 0xFF}, 6},
            {0x8000000000000000ULL, {0x02, 0x09, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, 11},
    };

    for (const integer_case& test_case: cases) {
        der_writer writer;
        writer.write_integer(bigint(test_case.value));
        const byte_vector encoded = writer.finish();
        expect_bytes(encoded, test_case.expected, test_case.length);
    }
}

TEST(DerWriterTest, ShortFormLengthBoundary) {
    byte_vector payload(127, static_cast<byte_t>(0x5A));
    der_writer writer;
    writer.write_octet_string(payload.view());
    const byte_vector encoded = writer.finish();

    ASSERT_EQ(encoded.size(), 129u);
    EXPECT_EQ(encoded[0], 0x04);
    EXPECT_EQ(encoded[1], 0x7F);

    der_reader reader(encoded.view());
    asn1_element element{};
    ASSERT_TRUE(reader.next(element));
    EXPECT_EQ(element.header_size, 2u);
    EXPECT_EQ(element.value.size(), 127u);
}

TEST(DerWriterTest, LongFormLengthBoundaries) {
    const size_t sizes[] = {128, 256, 65536};
    const size_t header_sizes[] = {3, 4, 5};
    const byte_t first_length_bytes[] = {0x81, 0x82, 0x83};

    for (size_t index = 0; index < 3; ++index) {
        byte_vector payload(sizes[index], static_cast<byte_t>(0xA5));
        der_writer writer;
        writer.write_octet_string(payload.view());
        const byte_vector encoded = writer.finish();

        ASSERT_EQ(encoded.size(), header_sizes[index] + sizes[index]);
        EXPECT_EQ(encoded[0], 0x04);
        EXPECT_EQ(encoded[1], first_length_bytes[index]);

        const size_t length_octets = encoded[1] & 0x7FU;
        ASSERT_EQ(length_octets, header_sizes[index] - 2);
        size_t encoded_length = 0;
        for (size_t octet = 0; octet < length_octets; ++octet) {
            encoded_length = (encoded_length << 8) | encoded[2 + octet];
        }
        EXPECT_EQ(encoded_length, sizes[index]);

        der_reader reader(encoded.view());
        asn1_element element{};
        ASSERT_TRUE(reader.next(element));
        EXPECT_EQ(element.header_size, header_sizes[index]);
        EXPECT_EQ(element.value.size(), sizes[index]);
        EXPECT_TRUE(reader.empty());
    }
}

TEST(DerWriterTest, BitStringUnusedBits) {
    const byte_t bits[] = {0xDE, 0xAD, 0xBE, 0xF0};
    der_writer writer;
    writer.write_bit_string(const_byte_view(bits), 4);
    const byte_vector encoded = writer.finish();

    ASSERT_EQ(encoded.size(), 7u);
    EXPECT_EQ(encoded[0], 0x03);
    EXPECT_EQ(encoded[1], 0x05);
    EXPECT_EQ(encoded[2], 0x04);
    EXPECT_EQ(encoded[3], 0xDE);

    der_reader reader(encoded.view());
    asn1_element element{};
    ASSERT_TRUE(reader.next(element));
    EXPECT_EQ(element.tag, asn1_tag::bit_string);
    ASSERT_EQ(element.value.size(), 5u);
    EXPECT_EQ(element.value[0], 0x04);
    EXPECT_EQ(element.value[1], 0xDE);
}

TEST(DerWriterTest, BitStringRejectsInvalidUnusedBits) {
    const byte_t bits[] = {0xFF};
    der_writer first_writer;
    EXPECT_THROW(first_writer.write_bit_string(const_byte_view(bits), 8), value_exception);

    der_writer second_writer;
    EXPECT_THROW(second_writer.write_bit_string(const_byte_view{}, 1), value_exception);
}

TEST(DerWriterTest, RejectsUnbalancedSequences) {
    der_writer open_writer;
    open_writer.begin_sequence();
    EXPECT_THROW(static_cast<void>(open_writer.finish()), value_exception);

    der_writer close_writer;
    EXPECT_THROW(close_writer.end_sequence(), value_exception);
}

TEST(DerRoundTripTest, RequiredSequenceRoundTrip) {
    const byte_t expected[] = {0x30, 0x1B, 0x02, 0x01, 0x00, 0x02, 0x01, 0x7F, 0x02, 0x02, 0x00, 0x80, 0x04, 0x00, 0x03,
                               0x02, 0x00, 0xF0, 0x06, 0x09, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B};

    const byte_t bits[] = {0xF0};
    const byte_t oid_bytes[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B};

    der_writer writer;
    writer.begin_sequence();
    writer.write_integer(bigint(0));
    writer.write_integer(bigint(127));
    writer.write_integer(bigint(128));
    writer.write_octet_string(const_byte_view{});
    writer.write_bit_string(const_byte_view(bits), 0);
    writer.write_oid(const_byte_view(oid_bytes));
    writer.end_sequence();
    const byte_vector encoded = writer.finish();

    expect_bytes(encoded, expected, sizeof(expected));

    der_reader reader(encoded.view());
    asn1_element sequence;
    ASSERT_TRUE(reader.next(sequence));
    EXPECT_EQ(sequence.tag, asn1_tag::sequence);
    EXPECT_EQ(sequence.header_size, 2u);
    ASSERT_EQ(sequence.raw.size(), sizeof(expected));
    ASSERT_TRUE(reader.enter(sequence));

    asn1_element element{};
    ASSERT_TRUE(reader.next(element));
    ASSERT_EQ(element.value.size(), 1u);
    EXPECT_EQ(element.value[0], 0x00);

    ASSERT_TRUE(reader.next(element));
    ASSERT_EQ(element.value.size(), 1u);
    EXPECT_EQ(element.value[0], 0x7F);

    ASSERT_TRUE(reader.next(element));
    ASSERT_EQ(element.value.size(), 2u);
    EXPECT_EQ(element.value[0], 0x00);
    EXPECT_EQ(element.value[1], 0x80);

    ASSERT_TRUE(reader.next(element));
    EXPECT_EQ(element.tag, asn1_tag::octet_string);
    EXPECT_TRUE(element.value.empty());
    EXPECT_EQ(element.header_size, 2u);

    ASSERT_TRUE(reader.next(element));
    EXPECT_EQ(element.tag, asn1_tag::bit_string);
    ASSERT_EQ(element.value.size(), 2u);
    EXPECT_EQ(element.value[0], 0x00);
    EXPECT_EQ(element.value[1], 0xF0);

    ASSERT_TRUE(reader.next(element));
    EXPECT_EQ(element.tag, asn1_tag::oid);
    ASSERT_EQ(element.value.size(), 9u);
    const optional<oid> parsed = oid::parse(element.value);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->to_string(), "1.2.840.113549.1.1.11");
    EXPECT_TRUE(reader.empty());

    EXPECT_TRUE(reader.leave());
    EXPECT_TRUE(reader.empty());
}

TEST(DerRoundTripTest, NestedSequenceRoundTrip) {
    const byte_t inner_bits[] = {0x01};
    der_writer writer;
    writer.begin_sequence();
    writer.begin_sequence();
    writer.write_integer(bigint(2));
    writer.end_sequence();
    writer.write_octet_string(const_byte_view(inner_bits));
    writer.end_sequence();
    const byte_vector encoded = writer.finish();

    der_reader reader(encoded.view());
    asn1_element outer;
    ASSERT_TRUE(reader.next(outer));
    ASSERT_TRUE(reader.enter(outer));

    asn1_element inner;
    ASSERT_TRUE(reader.next(inner));
    EXPECT_EQ(inner.tag, asn1_tag::sequence);
    ASSERT_TRUE(reader.enter(inner));
    asn1_element integer;
    ASSERT_TRUE(reader.next(integer));
    ASSERT_EQ(integer.value.size(), 1u);
    EXPECT_EQ(integer.value[0], 0x02);
    ASSERT_TRUE(reader.leave());

    asn1_element octets;
    ASSERT_TRUE(reader.next(octets));
    ASSERT_EQ(octets.value.size(), 1u);
    EXPECT_EQ(octets.value[0], 0x01);
    ASSERT_TRUE(reader.leave());
    EXPECT_TRUE(reader.empty());
}

TEST(OidTest, ParsesCommonOid) {
    const byte_t encoded[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B};
    const optional<oid> parsed = oid::parse(const_byte_view(encoded));
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->to_string(), "1.2.840.113549.1.1.11");
    ASSERT_EQ(parsed->encoded().size(), sizeof(encoded));
    for (size_t i = 0; i < sizeof(encoded); ++i) {
        EXPECT_EQ(parsed->encoded()[i], encoded[i]);
    }
}

TEST(OidTest, EqualityComparesEncodedBytes) {
    const byte_t first_bytes[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B};
    const byte_t second_bytes[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0C};
    const optional<oid> first = oid::parse(const_byte_view(first_bytes));
    const optional<oid> same = oid::parse(const_byte_view(first_bytes));
    const optional<oid> other = oid::parse(const_byte_view(second_bytes));
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(same.has_value());
    ASSERT_TRUE(other.has_value());
    EXPECT_TRUE(first->equals(*same));
    EXPECT_FALSE(first->equals(*other));
}

TEST(OidTest, FormatsMultiByteFirstSubidentifier) {
    const byte_t arc_two_hundred[] = {0x81, 0x34};
    const byte_t arc_one_zero[] = {0x28};
    const byte_t arc_two_forty_seven[] = {0x7F};
    const byte_t two_arcs[] = {0x2A, 0x03};

    const optional<oid> first = oid::parse(const_byte_view(arc_two_hundred));
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->to_string(), "2.100");

    const optional<oid> second = oid::parse(const_byte_view(arc_one_zero));
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->to_string(), "1.0");

    const optional<oid> third = oid::parse(const_byte_view(arc_two_forty_seven));
    ASSERT_TRUE(third.has_value());
    EXPECT_EQ(third->to_string(), "2.47");

    const optional<oid> fourth = oid::parse(const_byte_view(two_arcs));
    ASSERT_TRUE(fourth.has_value());
    EXPECT_EQ(fourth->to_string(), "1.2.3");
}

TEST(OidTest, RejectsInvalidEncodings) {
    EXPECT_FALSE(oid::parse(const_byte_view{}).has_value());

    const byte_t unterminated[] = {0x2A, 0x86};
    EXPECT_FALSE(oid::parse(const_byte_view(unterminated)).has_value());

    const byte_t redundant_zero[] = {0x80, 0x2A};
    EXPECT_FALSE(oid::parse(const_byte_view(redundant_zero)).has_value());
}

TEST(OidTest, DefaultConstructedIsEmpty) {
    const oid empty;
    EXPECT_TRUE(empty.encoded().empty());
    EXPECT_EQ(empty.to_string(), "");
    EXPECT_TRUE(empty.equals(oid()));
}

TEST(CryptoInternalTest, ScrubGuardBranches) {
    byte_t buffer[] = {1, 2, 3, 4};
    {
        inner::scrub_guard guard(buffer, sizeof(buffer));
    }
    for (size_t i = 0; i < sizeof(buffer); ++i) {
        EXPECT_EQ(buffer[i], 0);
    }

    byte_t untouched[] = {9, 9, 9, 9};
    {
        inner::scrub_guard null_guard(nullptr, sizeof(untouched));
        EXPECT_EQ(untouched[0], 9);
    }
    {
        inner::scrub_guard zero_guard(untouched, 0);
    }
    EXPECT_EQ(untouched[0], 9);
    {
        inner::scrub_guard empty_guard(nullptr, 0);
    }
    EXPECT_EQ(untouched[0], 9);
}

TEST(CryptoInternalTest, ViewAndBytesEquality) {
    const byte_t first[] = {0x01, 0x02, 0x03};
    const byte_t different[] = {0x01, 0x02, 0x04};
    const byte_t shorter[] = {0x01, 0x02};
    const const_byte_view first_view(first);
    const const_byte_view different_view(different);
    const const_byte_view shorter_view(shorter);
    const const_byte_view empty_view;

    EXPECT_TRUE(inner::view_equals(first_view, first, sizeof(first)));
    EXPECT_FALSE(inner::view_equals(shorter_view, first, sizeof(first)));
    EXPECT_FALSE(inner::view_equals(first_view, different, sizeof(first)));
    EXPECT_TRUE(inner::view_equals(empty_view, nullptr, 0));
    EXPECT_TRUE(inner::view_equals(empty_view, first, 0));

    EXPECT_TRUE(inner::bytes_equal(first_view, first_view));
    EXPECT_FALSE(inner::bytes_equal(shorter_view, first_view));
    EXPECT_FALSE(inner::bytes_equal(first_view, different_view));
    EXPECT_TRUE(inner::bytes_equal(empty_view, empty_view));

    byte_vector vector_value;
    for (size_t i = 0; i < sizeof(first); ++i) {
        vector_value.push_back(first[i]);
    }
    EXPECT_TRUE(inner::bytes_equal(vector_value, first_view));
    const byte_vector empty_vector;
    EXPECT_TRUE(inner::bytes_equal(empty_vector, empty_view));
    EXPECT_FALSE(inner::bytes_equal(empty_vector, first_view));
}

TEST(CryptoInternalTest, TrimTrailingDotCurveAndShortNames) {
    EXPECT_EQ(inner::trim_trailing_dot(string_view("")).size(), 0u);
    EXPECT_EQ(inner::trim_trailing_dot(string_view("abc")).compare("abc"), 0);
    EXPECT_EQ(inner::trim_trailing_dot(string_view("abc.")).compare("abc"), 0);
    EXPECT_EQ(inner::trim_trailing_dot(string_view(".")).size(), 0u);
    EXPECT_EQ(inner::trim_trailing_dot(string_view("a.b")).compare("a.b"), 0);

    const optional<ec_curve> p256 = inner::curve_from_oid(const_byte_view(inner::OID_P256, sizeof(inner::OID_P256)));
    const optional<ec_curve> p384 = inner::curve_from_oid(const_byte_view(inner::OID_P384, sizeof(inner::OID_P384)));
    const optional<ec_curve> p521 = inner::curve_from_oid(const_byte_view(inner::OID_P521, sizeof(inner::OID_P521)));
    ASSERT_TRUE(p256.has_value());
    ASSERT_TRUE(p384.has_value());
    ASSERT_TRUE(p521.has_value());
    EXPECT_EQ(*p256, ec_curve::secp256r1);
    EXPECT_EQ(*p384, ec_curve::secp384r1);
    EXPECT_EQ(*p521, ec_curve::secp521r1);
    const byte_t unknown_oid[] = {0x2A, 0x03};
    EXPECT_FALSE(inner::curve_from_oid(const_byte_view(unknown_oid)).has_value());
    EXPECT_FALSE(inner::curve_from_oid(const_byte_view{}).has_value());

    EXPECT_EQ(inner::short_attribute_name(string_view("2.5.4.3")).compare("CN"), 0);
    EXPECT_EQ(inner::short_attribute_name(string_view("2.5.4.6")).compare("C"), 0);
    EXPECT_EQ(inner::short_attribute_name(string_view("2.5.4.7")).compare("L"), 0);
    EXPECT_EQ(inner::short_attribute_name(string_view("2.5.4.8")).compare("ST"), 0);
    EXPECT_EQ(inner::short_attribute_name(string_view("2.5.4.10")).compare("O"), 0);
    EXPECT_EQ(inner::short_attribute_name(string_view("2.5.4.11")).compare("OU"), 0);
    EXPECT_EQ(inner::short_attribute_name(string_view("1.2.840.113549.1.9.1")).compare("emailAddress"), 0);
    EXPECT_EQ(inner::short_attribute_name(string_view("1.2.3.4")).compare("1.2.3.4"), 0);
}

TEST(CryptoInternalTest, OidTextAndSerialHex) {
    const byte_t oid_bytes[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B};
    EXPECT_EQ(inner::oid_to_text(const_byte_view(oid_bytes)).compare("1.2.840.113549.1.1.11"), 0);
    const byte_t invalid_oid[] = {0x80};
    EXPECT_TRUE(inner::oid_to_text(const_byte_view(invalid_oid)).empty());
    EXPECT_TRUE(inner::oid_to_text(const_byte_view{}).empty());

    const byte_t serial[] = {0x00, 0x00, 0x12, 0xAB};
    EXPECT_EQ(inner::serial_to_hex(const_byte_view(serial)).compare("12AB"), 0);
    const byte_t zero_serial[] = {0x00};
    EXPECT_EQ(inner::serial_to_hex(const_byte_view(zero_serial)).compare("00"), 0);
    EXPECT_TRUE(inner::serial_to_hex(const_byte_view{}).empty());
}

TEST(CryptoInternalTest, ReadSmallIntegerVariants) {
    uint32_t out = 0;
    const byte_t leading_zeros[] = {0x00, 0x00, 0x12};
    EXPECT_TRUE(inner::read_small_integer(const_byte_view(leading_zeros), out));
    EXPECT_EQ(out, 0x12U);

    const byte_t four_bytes[] = {0x12, 0x34, 0x56, 0x78};
    EXPECT_TRUE(inner::read_small_integer(const_byte_view(four_bytes), out));
    EXPECT_EQ(out, 0x12345678U);

    const byte_t too_large[] = {0x01, 0x02, 0x03, 0x04, 0x05};
    EXPECT_TRUE(inner::read_small_integer(const_byte_view(too_large), out));
    EXPECT_EQ(out, 0xFFFFFFFFU);

    EXPECT_TRUE(inner::read_small_integer(const_byte_view{}, out));
    EXPECT_EQ(out, 0U);

    const byte_t single_zero[] = {0x00};
    EXPECT_TRUE(inner::read_small_integer(const_byte_view(single_zero), out));
    EXPECT_EQ(out, 0U);

    const byte_t many_zeros[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02};
    EXPECT_TRUE(inner::read_small_integer(const_byte_view(many_zeros), out));
    EXPECT_EQ(out, 0x0102U);
}

TEST(CryptoInternalTest, AlgorithmIdentifierParsing) {
    const byte_t one_byte[] = {0x00};
    const const_byte_view sha256_rsa_oid(inner::OID_SHA256_RSA, sizeof(inner::OID_SHA256_RSA));
    const const_byte_view one_byte_view(one_byte);

    vector<byte_vector> parts;
    parts.push_back(make_tlv(0x06, sha256_rsa_oid));
    parts.push_back(make_tlv(0x05, const_byte_view{}));
    const byte_vector with_null = make_sequence(parts);

    const_byte_view oid_value;
    bool has_parameters = false;
    const_byte_view parameters;
    EXPECT_TRUE(inner::read_algorithm_oid(view_of(with_null), oid_value, has_parameters, parameters));
    EXPECT_TRUE(has_parameters);
    expect_byte_views(oid_value, sha256_rsa_oid);
    ASSERT_EQ(parameters.size(), 2u);
    EXPECT_EQ(parameters[0], 0x05);
    EXPECT_EQ(parameters[1], 0x00);

    vector<byte_vector> oid_only_parts;
    oid_only_parts.push_back(make_tlv(0x06, sha256_rsa_oid));
    const byte_vector oid_only = make_sequence(oid_only_parts);
    EXPECT_TRUE(inner::read_algorithm_oid(view_of(oid_only), oid_value, has_parameters, parameters));
    EXPECT_FALSE(has_parameters);

    const_byte_view parsed_oid;
    EXPECT_TRUE(inner::parse_algorithm_identifier_null(view_of(with_null), parsed_oid));
    expect_byte_views(parsed_oid, sha256_rsa_oid);
    EXPECT_TRUE(inner::parse_algorithm_identifier_null(view_of(oid_only), parsed_oid));

    vector<byte_vector> integer_parts;
    integer_parts.push_back(make_tlv(0x06, sha256_rsa_oid));
    integer_parts.push_back(make_tlv(0x02, const_byte_view(one_byte)));
    const byte_vector with_integer = make_sequence(integer_parts);
    EXPECT_FALSE(inner::parse_algorithm_identifier_null(view_of(with_integer), parsed_oid));

    vector<byte_vector> bad_null_parts;
    bad_null_parts.push_back(make_tlv(0x06, sha256_rsa_oid));
    bad_null_parts.push_back(make_tlv(0x05, const_byte_view(one_byte)));
    const byte_vector with_bad_null = make_sequence(bad_null_parts);
    EXPECT_FALSE(inner::parse_algorithm_identifier_null(view_of(with_bad_null), parsed_oid));

    const byte_vector not_sequence = make_tlv(0x02, const_byte_view(one_byte));
    EXPECT_FALSE(inner::read_algorithm_oid(view_of(not_sequence), oid_value, has_parameters, parameters));
    EXPECT_FALSE(inner::read_algorithm_oid(const_byte_view{}, oid_value, has_parameters, parameters));
    EXPECT_FALSE(inner::parse_algorithm_identifier_null(view_of(not_sequence), parsed_oid));
    EXPECT_FALSE(inner::parse_algorithm_identifier_null(const_byte_view{}, parsed_oid));

    vector<byte_vector> wrong_first_parts;
    wrong_first_parts.push_back(make_tlv(0x02, const_byte_view(one_byte)));
    EXPECT_FALSE(inner::read_algorithm_oid(view_of(make_sequence(wrong_first_parts)), oid_value, has_parameters,
                                           parameters));

    const byte_vector empty_sequence = make_sequence({});
    EXPECT_FALSE(inner::read_algorithm_oid(view_of(empty_sequence), oid_value, has_parameters, parameters));

    vector<byte_vector> extra_parts;
    extra_parts.push_back(make_tlv(0x06, sha256_rsa_oid));
    extra_parts.push_back(make_tlv(0x05, const_byte_view{}));
    extra_parts.push_back(make_tlv(0x05, const_byte_view{}));
    EXPECT_FALSE(inner::read_algorithm_oid(view_of(make_sequence(extra_parts)), oid_value, has_parameters, parameters));

    const byte_t truncated[] = {0x30, 0x05, 0x06, 0x01, 0x2A};
    EXPECT_FALSE(inner::read_algorithm_oid(const_byte_view(truncated), oid_value, has_parameters, parameters));
}

TEST(CryptoInternalTest, DigestOidAndHashSelection) {
    digest_algorithm digest = digest_algorithm::sha512;
    EXPECT_TRUE(inner::digest_from_oid(const_byte_view(inner::OID_SHA1, sizeof(inner::OID_SHA1)), digest));
    EXPECT_EQ(digest, digest_algorithm::sha1);
    EXPECT_TRUE(inner::digest_from_oid(const_byte_view(inner::OID_SHA256, sizeof(inner::OID_SHA256)), digest));
    EXPECT_EQ(digest, digest_algorithm::sha256);
    EXPECT_TRUE(inner::digest_from_oid(const_byte_view(inner::OID_SHA384, sizeof(inner::OID_SHA384)), digest));
    EXPECT_EQ(digest, digest_algorithm::sha384);
    EXPECT_TRUE(inner::digest_from_oid(const_byte_view(inner::OID_SHA512, sizeof(inner::OID_SHA512)), digest));
    EXPECT_EQ(digest, digest_algorithm::sha512);
    const byte_t unknown_oid[] = {0x2A, 0x03};
    EXPECT_FALSE(inner::digest_from_oid(const_byte_view(unknown_oid), digest));

    digest_algorithm parsed = digest_algorithm::sha1;
    vector<byte_vector> parts;
    parts.push_back(make_tlv(0x06, const_byte_view(inner::OID_SHA384, sizeof(inner::OID_SHA384))));
    parts.push_back(make_tlv(0x05, const_byte_view{}));
    EXPECT_TRUE(inner::parse_digest_algorithm_identifier(view_of(make_sequence(parts)), parsed));
    EXPECT_EQ(parsed, digest_algorithm::sha384);
    parts[0] = make_tlv(0x06, const_byte_view(unknown_oid));
    EXPECT_FALSE(inner::parse_digest_algorithm_identifier(view_of(make_sequence(parts)), parsed));
    EXPECT_FALSE(inner::parse_digest_algorithm_identifier(const_byte_view{}, parsed));

    const const_byte_view message = text_bytes("abc");
    EXPECT_EQ(inner::hash_digest(digest_algorithm::sha1, message).size(), 20u);
    EXPECT_EQ(inner::hash_digest(digest_algorithm::sha256, message).size(), 32u);
    EXPECT_EQ(inner::hash_digest(digest_algorithm::sha384, message).size(), 48u);
    EXPECT_EQ(inner::hash_digest(digest_algorithm::sha512, message).size(), 64u);
    EXPECT_TRUE(inner::hash_digest(static_cast<digest_algorithm>(200), message).empty());
}

TEST(CryptoInternalTest, Utf8EncodingAndStrictDecoding) {
    string encoded;
    inner::append_utf8_codepoint(encoded, 0x41);
    inner::append_utf8_codepoint(encoded, 0xE9);
    inner::append_utf8_codepoint(encoded, 0x4E2D);
    inner::append_utf8_codepoint(encoded, 0x1F600);
    EXPECT_EQ(encoded.compare("A\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x98\x80"), 0);

    string decoded;
    EXPECT_TRUE(inner::decode_utf8_strict(text_bytes("A\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x98\x80"), decoded));
    EXPECT_EQ(decoded.compare("A\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x98\x80"), 0);
    EXPECT_TRUE(inner::decode_utf8_strict(const_byte_view{}, decoded));
    EXPECT_TRUE(decoded.empty());

    const byte_t truncated_two[] = {0xC2};
    const byte_t bad_two[] = {0xC2, 0x20};
    const byte_t truncated_three[] = {0xE2, 0x82};
    const byte_t bad_three[] = {0xE2, 0x20, 0x82};
    const byte_t overlong_three[] = {0xE0, 0x80, 0x80};
    const byte_t surrogate_three[] = {0xED, 0xA0, 0x80};
    const byte_t truncated_four[] = {0xF0, 0x9F, 0x98};
    const byte_t bad_four[] = {0xF0, 0x9F, 0x98, 0x20};
    const byte_t overlong_four[] = {0xF0, 0x80, 0x80, 0x80};
    const byte_t over_max_four[] = {0xF4, 0x90, 0x80, 0x80};
    const byte_t lead_continuation[] = {0x80};
    const byte_t lead_overlong_two[] = {0xC0};
    const byte_t lead_overlong_two_b[] = {0xC1};
    const byte_t lead_too_large[] = {0xF5};
    const byte_t lead_ff[] = {0xFF};

    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(truncated_two), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(bad_two), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(truncated_three), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(bad_three), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(overlong_three), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(surrogate_three), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(truncated_four), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(bad_four), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(overlong_four), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(over_max_four), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(lead_continuation), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(lead_overlong_two), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(lead_overlong_two_b), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(lead_too_large), decoded));
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(lead_ff), decoded));
}

TEST(CryptoInternalTest, Utf16BeAndUtf32BeStrictDecoding) {
    string decoded;
    const byte_t odd[] = {0x00};
    EXPECT_FALSE(inner::decode_utf16be_strict(const_byte_view(odd), decoded));
    const byte_t ascii[] = {0x00, 0x41};
    EXPECT_TRUE(inner::decode_utf16be_strict(const_byte_view(ascii), decoded));
    EXPECT_EQ(decoded.compare("A"), 0);
    const byte_t bmp[] = {0x4E, 0x2D};
    EXPECT_TRUE(inner::decode_utf16be_strict(const_byte_view(bmp), decoded));
    EXPECT_EQ(decoded.compare("\xE4\xB8\xAD"), 0);
    const byte_t pair[] = {0xD8, 0x3D, 0xDE, 0x00};
    EXPECT_TRUE(inner::decode_utf16be_strict(const_byte_view(pair), decoded));
    EXPECT_EQ(decoded.compare("\xF0\x9F\x98\x80"), 0);
    const byte_t high_only[] = {0xD8, 0x3D};
    EXPECT_FALSE(inner::decode_utf16be_strict(const_byte_view(high_only), decoded));
    const byte_t high_not_low[] = {0xD8, 0x3D, 0x00, 0x41};
    EXPECT_FALSE(inner::decode_utf16be_strict(const_byte_view(high_not_low), decoded));
    const byte_t low_only[] = {0xDE, 0x00};
    EXPECT_FALSE(inner::decode_utf16be_strict(const_byte_view(low_only), decoded));
    EXPECT_TRUE(inner::decode_utf16be_strict(const_byte_view{}, decoded));
    EXPECT_TRUE(decoded.empty());

    const byte_t bad_length[] = {0x00, 0x00, 0x01};
    EXPECT_FALSE(inner::decode_utf32be_strict(const_byte_view(bad_length), decoded));
    const byte_t ascii32[] = {0x00, 0x00, 0x00, 0x41};
    EXPECT_TRUE(inner::decode_utf32be_strict(const_byte_view(ascii32), decoded));
    EXPECT_EQ(decoded.compare("A"), 0);
    const byte_t emoji32[] = {0x00, 0x01, 0xF6, 0x00};
    EXPECT_TRUE(inner::decode_utf32be_strict(const_byte_view(emoji32), decoded));
    EXPECT_EQ(decoded.compare("\xF0\x9F\x98\x80"), 0);
    const byte_t over_max[] = {0x00, 0x11, 0x00, 0x00};
    EXPECT_FALSE(inner::decode_utf32be_strict(const_byte_view(over_max), decoded));
    const byte_t surrogate[] = {0x00, 0x00, 0xD8, 0x00};
    EXPECT_FALSE(inner::decode_utf32be_strict(const_byte_view(surrogate), decoded));
    EXPECT_TRUE(inner::decode_utf32be_strict(const_byte_view{}, decoded));
    EXPECT_TRUE(decoded.empty());

    const byte_t latin1[] = {0x41, 0xE9, 0xFF};
    inner::decode_latin1(const_byte_view(latin1), decoded);
    EXPECT_EQ(decoded.compare("A\xC3\xA9\xC3\xBF"), 0);
}

TEST(CryptoInternalTest, CharacterClassPredicates) {
    EXPECT_TRUE(inner::is_printable_string_character('A'));
    EXPECT_TRUE(inner::is_printable_string_character('z'));
    EXPECT_TRUE(inner::is_printable_string_character('0'));
    EXPECT_TRUE(inner::is_printable_string_character(' '));
    EXPECT_TRUE(inner::is_printable_string_character('\''));
    EXPECT_TRUE(inner::is_printable_string_character('('));
    EXPECT_TRUE(inner::is_printable_string_character(')'));
    EXPECT_TRUE(inner::is_printable_string_character('+'));
    EXPECT_TRUE(inner::is_printable_string_character(','));
    EXPECT_TRUE(inner::is_printable_string_character('-'));
    EXPECT_TRUE(inner::is_printable_string_character('.'));
    EXPECT_TRUE(inner::is_printable_string_character('/'));
    EXPECT_TRUE(inner::is_printable_string_character(':'));
    EXPECT_TRUE(inner::is_printable_string_character('='));
    EXPECT_TRUE(inner::is_printable_string_character('?'));
    EXPECT_FALSE(inner::is_printable_string_character('@'));
    EXPECT_FALSE(inner::is_printable_string_character('['));
    EXPECT_FALSE(inner::is_printable_string_character('~'));
    EXPECT_FALSE(inner::is_printable_string_character(0x1F));
    EXPECT_FALSE(inner::is_printable_string_character(0x7F));
    EXPECT_FALSE(inner::is_printable_string_character(0x80));

    EXPECT_TRUE(inner::is_allowed_ia5(text_bytes("Az09 ~!")));
    EXPECT_TRUE(inner::is_allowed_ia5(const_byte_view{}));
    const byte_t non_ascii[] = {0x41, 0x80};
    EXPECT_FALSE(inner::is_allowed_ia5(const_byte_view(non_ascii)));

    EXPECT_TRUE(inner::is_allowed_numeric_string(text_bytes("012 345")));
    EXPECT_TRUE(inner::is_allowed_numeric_string(const_byte_view{}));
    EXPECT_FALSE(inner::is_allowed_numeric_string(text_bytes("12A")));
    const byte_t tab_number[] = {'1', '\t'};
    EXPECT_FALSE(inner::is_allowed_numeric_string(const_byte_view(tab_number)));

    EXPECT_TRUE(inner::is_allowed_visible_string(text_bytes(" ~Az9")));
    EXPECT_TRUE(inner::is_allowed_visible_string(const_byte_view{}));
    const byte_t control_character[] = {0x1F};
    EXPECT_FALSE(inner::is_allowed_visible_string(const_byte_view(control_character)));
    const byte_t delete_character[] = {0x7F};
    EXPECT_FALSE(inner::is_allowed_visible_string(const_byte_view(delete_character)));

    EXPECT_EQ(inner::normalize_directory_string(string_view("  Foo\t\tBar\nBaz  ")).compare("foo bar baz"), 0);
    EXPECT_EQ(inner::normalize_directory_string(string_view(" \t\n\r\f\v")).size(), 0u);
    EXPECT_EQ(inner::normalize_directory_string(string_view("A\fB\vC\rD")).compare("a b c d"), 0);
    EXPECT_EQ(inner::normalize_directory_string(string_view("Already lower 1-2_3")).compare("already lower 1-2_3"), 0);
}

TEST(CryptoInternalTest, DecodeNameValueTags) {
    string decoded;
    string canonical;
    const byte_t text[] = {'A', 'b', 'c'};

    const asn1_element context_element =
            make_element(asn1_tag::utf8_string, const_byte_view(text), false, asn1_class::context, 0);
    EXPECT_FALSE(inner::decode_name_value(context_element, decoded, canonical));
    const asn1_element constructed_element = make_element(asn1_tag::utf8_string, const_byte_view(text), true);
    EXPECT_FALSE(inner::decode_name_value(constructed_element, decoded, canonical));

    EXPECT_TRUE(
            inner::decode_name_value(make_element(asn1_tag::utf8_string, const_byte_view(text)), decoded, canonical));
    EXPECT_EQ(decoded.compare("Abc"), 0);
    EXPECT_EQ(canonical.compare("sabc"), 0);
    const byte_t bad_utf8[] = {0xC2, 0x20};
    EXPECT_FALSE(inner::decode_name_value(make_element(asn1_tag::utf8_string, const_byte_view(bad_utf8)), decoded,
                                          canonical));

    const byte_t bmp_value[] = {0x00, 0x41};
    EXPECT_TRUE(inner::decode_name_value(make_element(asn1_tag::bmp_string, const_byte_view(bmp_value)), decoded,
                                         canonical));
    EXPECT_EQ(decoded.compare("A"), 0);
    EXPECT_EQ(canonical.compare("sa"), 0);
    const byte_t bad_bmp[] = {0x00};
    EXPECT_FALSE(
            inner::decode_name_value(make_element(asn1_tag::bmp_string, const_byte_view(bad_bmp)), decoded, canonical));

    const byte_t universal_value[] = {0x00, 0x01, 0xF6, 0x00};
    EXPECT_TRUE(inner::decode_name_value(make_element(asn1_tag::universal_string, const_byte_view(universal_value)),
                                         decoded, canonical));
    EXPECT_EQ(decoded.compare("\xF0\x9F\x98\x80"), 0);
    const byte_t bad_universal[] = {0x00, 0x00, 0xD8, 0x00};
    EXPECT_FALSE(inner::decode_name_value(make_element(asn1_tag::universal_string, const_byte_view(bad_universal)),
                                          decoded, canonical));

    EXPECT_TRUE(
            inner::decode_name_value(make_element(asn1_tag::printable_string, const_byte_view{}), decoded, canonical));
    EXPECT_TRUE(decoded.empty());
    EXPECT_EQ(canonical.compare("s"), 0);
    EXPECT_TRUE(inner::decode_name_value(make_element(asn1_tag::printable_string, text_bytes("Abc 1?")), decoded,
                                         canonical));
    EXPECT_EQ(decoded.compare("Abc 1?"), 0);
    EXPECT_EQ(canonical.compare("sabc 1?"), 0);
    EXPECT_FALSE(
            inner::decode_name_value(make_element(asn1_tag::printable_string, text_bytes("Abc@")), decoded, canonical));

    EXPECT_TRUE(inner::decode_name_value(make_element(asn1_tag::ia5_string, text_bytes("a@b")), decoded, canonical));
    EXPECT_EQ(decoded.compare("a@b"), 0);
    const byte_t high[] = {0x80};
    EXPECT_FALSE(
            inner::decode_name_value(make_element(asn1_tag::ia5_string, const_byte_view(high)), decoded, canonical));

    EXPECT_TRUE(
            inner::decode_name_value(make_element(asn1_tag::numeric_string, text_bytes("123 45")), decoded, canonical));
    EXPECT_EQ(decoded.compare("123 45"), 0);
    EXPECT_EQ(canonical.compare("s123 45"), 0);
    EXPECT_FALSE(
            inner::decode_name_value(make_element(asn1_tag::numeric_string, text_bytes("12a")), decoded, canonical));
    const byte_t tab_number[] = {'1', '\t'};
    EXPECT_FALSE(inner::decode_name_value(make_element(asn1_tag::numeric_string, const_byte_view(tab_number)), decoded,
                                          canonical));

    EXPECT_TRUE(
            inner::decode_name_value(make_element(asn1_tag::visible_string, text_bytes("Az~ !")), decoded, canonical));
    EXPECT_EQ(decoded.compare("Az~ !"), 0);
    const byte_t control_character[] = {0x1F};
    EXPECT_FALSE(inner::decode_name_value(make_element(asn1_tag::visible_string, const_byte_view(control_character)),
                                          decoded, canonical));
    const byte_t delete_character[] = {0x7F};
    EXPECT_FALSE(inner::decode_name_value(make_element(asn1_tag::visible_string, const_byte_view(delete_character)),
                                          decoded, canonical));

    const byte_t latin1_value[] = {0xE9, 0x41};
    const asn1_tag latin1_tags[] = {asn1_tag::t61_string, asn1_tag::videotex_string, asn1_tag::graphic_string,
                                    asn1_tag::general_string};
    for (const asn1_tag tag: latin1_tags) {
        EXPECT_TRUE(inner::decode_name_value(make_element(tag, const_byte_view(latin1_value)), decoded, canonical));
        EXPECT_EQ(decoded.compare("\xC3\xA9"
                                  "A"),
                  0);
        EXPECT_EQ(canonical.compare("s\xC3\xA9"
                                    "a"),
                  0);
    }

    const byte_t raw_value[] = {'A', 'z'};
    const asn1_element unknown = make_element(asn1_tag::octet_string, const_byte_view(raw_value));
    EXPECT_TRUE(inner::decode_name_value(unknown, decoded, canonical));
    EXPECT_EQ(decoded.compare("Az"), 0);
    ASSERT_EQ(canonical.size(), 4u);
    EXPECT_EQ(canonical[0], 'r');
    EXPECT_EQ(canonical[1], static_cast<char>(0x04));
    EXPECT_EQ(canonical[2], 'A');
    EXPECT_EQ(canonical[3], 'z');
}

TEST(CryptoInternalTest, EscapeNameValueSpecials) {
    EXPECT_TRUE(inner::escape_name_value(const_byte_view{}).empty());
    EXPECT_EQ(inner::escape_name_value(text_bytes("abc")).compare("abc"), 0);
    EXPECT_EQ(inner::escape_name_value(text_bytes(" a ")).compare("\\ a\\ "), 0);
    EXPECT_EQ(inner::escape_name_value(text_bytes("#abc")).compare("\\#abc"), 0);
    EXPECT_EQ(inner::escape_name_value(text_bytes("a#b")).compare("a#b"), 0);
    const char specials[] = {',', '+', '"', '\\', '<', '>', ';'};
    const char expected[] = {'\\', ',', '\\', '+', '\\', '"', '\\', '\\', '\\', '<', '\\', '>', '\\', ';'};
    const string escaped =
            inner::escape_name_value(const_byte_view(reinterpret_cast<const byte_t*>(specials), sizeof(specials)));
    ASSERT_EQ(escaped.size(), sizeof(expected));
    for (size_t i = 0; i < sizeof(expected); ++i) {
        EXPECT_EQ(escaped[i], expected[i]) << "byte index " << i;
    }
}

TEST(CryptoInternalTest, FormatDistinguishedNameVariants) {
    string text;
    string common_name;
    vector<vector<string>> canonical;

    const byte_vector empty_name = make_sequence({});
    EXPECT_TRUE(inner::format_distinguished_name(view_of(empty_name), text, &common_name, &canonical));
    EXPECT_TRUE(text.empty());
    EXPECT_TRUE(canonical.empty());

    const byte_vector simple = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Alice"));
    ASSERT_TRUE(inner::format_distinguished_name(view_of(simple), text, &common_name, &canonical));
    EXPECT_EQ(text.compare("CN=Alice"), 0);
    EXPECT_EQ(common_name.compare("Alice"), 0);
    ASSERT_EQ(canonical.size(), 1u);
    ASSERT_EQ(canonical[0].size(), 1u);
    string expected_canonical("2.5.4.3");
    expected_canonical.push_back('\0');
    expected_canonical.append("salice");
    EXPECT_EQ(canonical[0][0].compare(expected_canonical), 0);

    text.clear();
    EXPECT_TRUE(inner::format_distinguished_name(view_of(simple), text, nullptr, nullptr));
    EXPECT_EQ(text.compare("CN=Alice"), 0);

    vector<byte_vector> cn_attributes;
    cn_attributes.push_back(make_name_attribute(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Test")));
    cn_attributes.push_back(make_name_attribute(inner::OID_OU, sizeof(inner::OID_OU), 0x13, text_bytes("Dev")));
    vector<byte_vector> c_attributes;
    c_attributes.push_back(make_name_attribute(inner::OID_C, sizeof(inner::OID_C), 0x13, text_bytes("US")));
    vector<byte_vector> multi_rdns;
    multi_rdns.push_back(make_set(c_attributes));
    multi_rdns.push_back(make_set(cn_attributes));
    const byte_vector multi_name = make_sequence(multi_rdns);
    common_name = "unchanged";
    canonical.clear();
    ASSERT_TRUE(inner::format_distinguished_name(view_of(multi_name), text, &common_name, &canonical));
    EXPECT_EQ(text.compare("OU=Dev,CN=Test,C=US"), 0);
    EXPECT_EQ(common_name.compare("Test"), 0);
    ASSERT_EQ(canonical.size(), 2u);
    string expected_c("2.5.4.6");
    expected_c.push_back('\0');
    expected_c.append("sus");
    EXPECT_EQ(canonical[0][0].compare(expected_c), 0);
    ASSERT_EQ(canonical[1].size(), 2u);
    string expected_ou("2.5.4.11");
    expected_ou.push_back('\0');
    expected_ou.append("sdev");
    EXPECT_EQ(canonical[1][0].compare(expected_ou), 0);
    string expected_cn("2.5.4.3");
    expected_cn.push_back('\0');
    expected_cn.append("stest");
    EXPECT_EQ(canonical[1][1].compare(expected_cn), 0);

    common_name = "keep";
    const byte_vector c_only = make_single_rdn_name(inner::OID_C, sizeof(inner::OID_C), 0x13, text_bytes("US"));
    ASSERT_TRUE(inner::format_distinguished_name(view_of(c_only), text, &common_name, nullptr));
    EXPECT_EQ(common_name.compare("keep"), 0);
    EXPECT_EQ(text.compare("C=US"), 0);

    const byte_vector escaped = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("A,B"));
    ASSERT_TRUE(inner::format_distinguished_name(view_of(escaped), text, nullptr));
    EXPECT_EQ(text.compare("CN=A\\,B"), 0);

    const byte_vector utf8_name = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x0C, text_bytes("Bob"));
    ASSERT_TRUE(inner::format_distinguished_name(view_of(utf8_name), text, nullptr));
    EXPECT_EQ(text.compare("CN=Bob"), 0);

    const byte_t unknown_oid[] = {0x2A, 0x03};
    const byte_vector unknown_name = make_single_rdn_name(unknown_oid, sizeof(unknown_oid), 0x13, text_bytes("x"));
    ASSERT_TRUE(inner::format_distinguished_name(view_of(unknown_name), text, nullptr));
    EXPECT_EQ(text.compare("1.2.3=x"), 0);

    const byte_t one_byte[] = {0x01};
    const const_byte_view one_byte_view(one_byte);
    const byte_vector not_sequence = make_tlv(0x02, one_byte_view);
    EXPECT_FALSE(inner::format_distinguished_name(view_of(not_sequence), text, nullptr));
    EXPECT_FALSE(inner::format_distinguished_name(const_byte_view{}, text, nullptr));

    vector<byte_vector> not_set_rdns;
    not_set_rdns.push_back(make_tlv(0x02, one_byte_view));
    EXPECT_FALSE(inner::format_distinguished_name(view_of(make_sequence(not_set_rdns)), text, nullptr));

    vector<byte_vector> bad_attributes;
    bad_attributes.push_back(make_tlv(0x02, one_byte_view));
    vector<byte_vector> bad_rdns;
    bad_rdns.push_back(make_set(bad_attributes));
    EXPECT_FALSE(inner::format_distinguished_name(view_of(make_sequence(bad_rdns)), text, nullptr));

    vector<byte_vector> oid_only_parts;
    oid_only_parts.push_back(make_tlv(0x06, const_byte_view(inner::OID_CN, sizeof(inner::OID_CN))));
    vector<byte_vector> oid_only_attributes;
    oid_only_attributes.push_back(make_sequence(oid_only_parts));
    vector<byte_vector> oid_only_rdns;
    oid_only_rdns.push_back(make_set(oid_only_attributes));
    EXPECT_FALSE(inner::format_distinguished_name(view_of(make_sequence(oid_only_rdns)), text, nullptr));

    vector<byte_vector> wrong_oid_parts;
    wrong_oid_parts.push_back(make_tlv(0x02, one_byte_view));
    wrong_oid_parts.push_back(make_tlv(0x13, text_bytes("x")));
    vector<byte_vector> wrong_oid_attributes;
    wrong_oid_attributes.push_back(make_sequence(wrong_oid_parts));
    vector<byte_vector> wrong_oid_rdns;
    wrong_oid_rdns.push_back(make_set(wrong_oid_attributes));
    EXPECT_FALSE(inner::format_distinguished_name(view_of(make_sequence(wrong_oid_rdns)), text, nullptr));

    const byte_t bad_utf8[] = {0xC2, 0x20};
    const byte_vector bad_value =
            make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x0C, const_byte_view(bad_utf8));
    EXPECT_FALSE(inner::format_distinguished_name(view_of(bad_value), text, nullptr));

    vector<byte_vector> trailing_parts;
    trailing_parts.push_back(make_tlv(0x06, const_byte_view(inner::OID_CN, sizeof(inner::OID_CN))));
    trailing_parts.push_back(make_tlv(0x13, text_bytes("x")));
    trailing_parts.push_back(make_tlv(0x05, const_byte_view{}));
    vector<byte_vector> trailing_attributes;
    trailing_attributes.push_back(make_sequence(trailing_parts));
    vector<byte_vector> trailing_rdns;
    trailing_rdns.push_back(make_set(trailing_attributes));
    EXPECT_FALSE(inner::format_distinguished_name(view_of(make_sequence(trailing_rdns)), text, nullptr));
}

TEST(CryptoInternalTest, DistinguishedNameEqualityAndPrefix) {
    const byte_vector name_utf8 = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x0C, text_bytes("Alice"));
    const byte_vector name_printable =
            make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes(" alice "));
    EXPECT_TRUE(inner::distinguished_name_equal(view_of(name_utf8), view_of(name_printable)));
    const byte_vector name_other = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Bob"));
    EXPECT_FALSE(inner::distinguished_name_equal(view_of(name_utf8), view_of(name_other)));

    vector<byte_vector> attributes_a;
    attributes_a.push_back(make_name_attribute(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Alice")));
    attributes_a.push_back(make_name_attribute(inner::OID_OU, sizeof(inner::OID_OU), 0x13, text_bytes("Dev")));
    vector<byte_vector> attributes_b;
    attributes_b.push_back(attributes_a[1]);
    attributes_b.push_back(attributes_a[0]);
    vector<byte_vector> rdns_a;
    rdns_a.push_back(make_set(attributes_a));
    vector<byte_vector> rdns_b;
    rdns_b.push_back(make_set(attributes_b));
    EXPECT_TRUE(inner::distinguished_name_equal(view_of(make_sequence(rdns_a)), view_of(make_sequence(rdns_b))));

    vector<byte_vector> c_attributes;
    c_attributes.push_back(make_name_attribute(inner::OID_C, sizeof(inner::OID_C), 0x13, text_bytes("US")));
    vector<byte_vector> ordered_rdns;
    ordered_rdns.push_back(make_set(c_attributes));
    ordered_rdns.push_back(make_set(attributes_a));
    vector<byte_vector> reversed_rdns;
    reversed_rdns.push_back(make_set(attributes_a));
    reversed_rdns.push_back(make_set(c_attributes));
    EXPECT_FALSE(inner::distinguished_name_equal(view_of(make_sequence(ordered_rdns)),
                                                 view_of(make_sequence(reversed_rdns))));

    const byte_t bad_der[] = {0x05, 0x00};
    const const_byte_view bad_view(bad_der);
    EXPECT_FALSE(inner::distinguished_name_equal(bad_view, view_of(name_utf8)));
    EXPECT_FALSE(inner::distinguished_name_equal(view_of(name_utf8), bad_view));

    vector<byte_vector> o_attributes;
    o_attributes.push_back(make_name_attribute(inner::OID_O, sizeof(inner::OID_O), 0x13, text_bytes("Acme")));
    vector<byte_vector> leaf_attributes;
    leaf_attributes.push_back(make_name_attribute(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Leaf")));
    vector<byte_vector> subject_rdns;
    subject_rdns.push_back(make_set(c_attributes));
    subject_rdns.push_back(make_set(o_attributes));
    subject_rdns.push_back(make_set(leaf_attributes));
    const byte_vector subject = make_sequence(subject_rdns);
    vector<byte_vector> constraint_rdns;
    constraint_rdns.push_back(subject_rdns[0]);
    constraint_rdns.push_back(subject_rdns[1]);
    const byte_vector constraint = make_sequence(constraint_rdns);
    EXPECT_TRUE(inner::distinguished_name_prefix_matches(view_of(subject), view_of(constraint)));
    vector<byte_vector> single_constraint_rdns;
    single_constraint_rdns.push_back(subject_rdns[0]);
    const byte_vector single_constraint = make_sequence(single_constraint_rdns);
    EXPECT_TRUE(inner::distinguished_name_prefix_matches(view_of(subject), view_of(single_constraint)));
    EXPECT_FALSE(inner::distinguished_name_prefix_matches(view_of(subject), view_of(make_sequence(reversed_rdns))));
    EXPECT_FALSE(inner::distinguished_name_prefix_matches(view_of(single_constraint), view_of(constraint)));
    EXPECT_FALSE(inner::distinguished_name_prefix_matches(bad_view, view_of(constraint)));
    EXPECT_FALSE(inner::distinguished_name_prefix_matches(view_of(subject), bad_view));
    EXPECT_TRUE(inner::distinguished_name_prefix_matches(view_of(subject), view_of(subject)));
}

TEST(CryptoInternalTest, DistributionPointIdentityAndNameParsing) {
    distribution_point_name lhs;
    distribution_point_name rhs;
    EXPECT_TRUE(inner::distribution_point_name_identical(lhs, rhs));
    distribution_point_name changed = rhs;
    changed.kind = distribution_point_name_kind::full_name;
    EXPECT_FALSE(inner::distribution_point_name_identical(lhs, changed));
    changed = rhs;
    changed.unsupported = true;
    EXPECT_FALSE(inner::distribution_point_name_identical(lhs, changed));
    changed = rhs;
    changed.duplicate = true;
    EXPECT_FALSE(inner::distribution_point_name_identical(lhs, changed));
    changed = rhs;
    changed.encoded.push_back(0x30);
    EXPECT_FALSE(inner::distribution_point_name_identical(lhs, changed));

    distribution_point_name name;
    EXPECT_FALSE(inner::parse_distribution_full_name(const_byte_view{}, name));

    const byte_vector uri_general_name = make_tlv(0x86, text_bytes("http://example.com/crl"));
    EXPECT_TRUE(inner::parse_distribution_full_name(view_of(uri_general_name), name));
    ASSERT_EQ(name.uris.size(), 1u);
    EXPECT_EQ(name.uris[0].compare("http://example.com/crl"), 0);
    EXPECT_FALSE(name.unsupported);
    EXPECT_FALSE(name.duplicate);

    name = distribution_point_name();
    const byte_vector universal_name = make_tlv(0x16, text_bytes("http://x"));
    EXPECT_FALSE(inner::parse_distribution_full_name(view_of(universal_name), name));
    const byte_vector constructed_uri = make_tlv(0xA6, text_bytes("http://x"));
    EXPECT_FALSE(inner::parse_distribution_full_name(view_of(constructed_uri), name));
    const byte_vector empty_uri = make_tlv(0x86, const_byte_view{});
    EXPECT_FALSE(inner::parse_distribution_full_name(view_of(empty_uri), name));
    const byte_t high_byte[] = {0x80};
    const byte_vector non_ia5_uri = make_tlv(0x86, const_byte_view(high_byte));
    EXPECT_FALSE(inner::parse_distribution_full_name(view_of(non_ia5_uri), name));

    name = distribution_point_name();
    vector<byte_vector> uri_parts;
    uri_parts.push_back(uri_general_name);
    uri_parts.push_back(uri_general_name);
    EXPECT_TRUE(inner::parse_distribution_full_name(view_of(join_bytes(uri_parts)), name));
    EXPECT_TRUE(name.duplicate);
    EXPECT_EQ(name.uris.size(), 2u);

    const byte_vector dir_name = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Dir"));
    const byte_vector dir_general_name = make_tlv(0xA4, view_of(dir_name));
    name = distribution_point_name();
    EXPECT_TRUE(inner::parse_distribution_full_name(view_of(dir_general_name), name));
    EXPECT_EQ(name.directory_names.size(), 1u);

    const byte_vector primitive_dir = make_tlv(0x84, view_of(dir_name));
    EXPECT_FALSE(inner::parse_distribution_full_name(view_of(primitive_dir), name));

    const byte_t one_byte[] = {0x01};
    vector<byte_vector> invalid_name_rdns;
    invalid_name_rdns.push_back(make_tlv(0x02, const_byte_view(one_byte)));
    const byte_vector invalid_dir = make_tlv(0xA4, view_of(make_sequence(invalid_name_rdns)));
    EXPECT_FALSE(inner::parse_distribution_full_name(view_of(invalid_dir), name));

    name = distribution_point_name();
    vector<byte_vector> dir_parts;
    dir_parts.push_back(dir_general_name);
    dir_parts.push_back(dir_general_name);
    EXPECT_TRUE(inner::parse_distribution_full_name(view_of(join_bytes(dir_parts)), name));
    EXPECT_TRUE(name.duplicate);
    EXPECT_EQ(name.directory_names.size(), 2u);

    name = distribution_point_name();
    const byte_vector other_name = make_tlv(0xA1, const_byte_view{});
    EXPECT_TRUE(inner::parse_distribution_full_name(view_of(other_name), name));
    EXPECT_TRUE(name.unsupported);
    EXPECT_TRUE(name.uris.empty());
}

TEST(CryptoInternalTest, DistributionPointNameWrapperParsing) {
    const byte_vector uri_name = make_tlv(0x86, text_bytes("http://example.com/crl"));
    const byte_vector full_name_choice = make_tlv(0xA0, view_of(uri_name));
    const byte_vector wrapper = make_tlv(0xA0, view_of(full_name_choice));
    distribution_point_name parsed;
    EXPECT_TRUE(inner::parse_distribution_point_name(first_element(wrapper), parsed));
    EXPECT_EQ(parsed.kind, distribution_point_name_kind::full_name);
    ASSERT_EQ(parsed.uris.size(), 1u);
    EXPECT_EQ(parsed.uris[0].compare("http://example.com/crl"), 0);
    EXPECT_EQ(parsed.encoded.size(), full_name_choice.size());

    const byte_vector universal_wrapper = make_tlv(0x30, const_byte_view{});
    EXPECT_FALSE(inner::parse_distribution_point_name(first_element(universal_wrapper), parsed));
    const byte_vector wrong_tag_wrapper = make_tlv(0xA1, const_byte_view{});
    EXPECT_FALSE(inner::parse_distribution_point_name(first_element(wrong_tag_wrapper), parsed));
    const byte_vector primitive_wrapper = make_tlv(0x80, const_byte_view{});
    EXPECT_FALSE(inner::parse_distribution_point_name(first_element(primitive_wrapper), parsed));

    const byte_vector empty_wrapper = make_tlv(0xA0, const_byte_view{});
    EXPECT_FALSE(inner::parse_distribution_point_name(first_element(empty_wrapper), parsed));
    vector<byte_vector> two_choice_parts;
    two_choice_parts.push_back(full_name_choice);
    two_choice_parts.push_back(full_name_choice);
    const byte_vector two_choices = make_tlv(0xA0, view_of(join_bytes(two_choice_parts)));
    EXPECT_FALSE(inner::parse_distribution_point_name(first_element(two_choices), parsed));
    const byte_vector non_context_choice = make_tlv(0xA0, view_of(make_tlv(0x05, const_byte_view{})));
    EXPECT_FALSE(inner::parse_distribution_point_name(first_element(non_context_choice), parsed));

    const byte_vector primitive_full_choice = make_tlv(0x80, const_byte_view{});
    const byte_vector primitive_full_wrapper = make_tlv(0xA0, view_of(primitive_full_choice));
    EXPECT_FALSE(inner::parse_distribution_point_name(first_element(primitive_full_wrapper), parsed));

    const byte_vector primitive_relative_choice = make_tlv(0x81, const_byte_view{});
    const byte_vector primitive_relative_wrapper = make_tlv(0xA0, view_of(primitive_relative_choice));
    EXPECT_FALSE(inner::parse_distribution_point_name(first_element(primitive_relative_wrapper), parsed));
    const byte_vector relative_choice = make_tlv(0xA1, const_byte_view{});
    const byte_vector relative_wrapper = make_tlv(0xA0, view_of(relative_choice));
    EXPECT_TRUE(inner::parse_distribution_point_name(first_element(relative_wrapper), parsed));
    EXPECT_EQ(parsed.kind, distribution_point_name_kind::relative_name);

    const byte_vector unsupported_choice = make_tlv(0xA2, const_byte_view{});
    const byte_vector unsupported_wrapper = make_tlv(0xA0, view_of(unsupported_choice));
    EXPECT_TRUE(inner::parse_distribution_point_name(first_element(unsupported_wrapper), parsed));
    EXPECT_EQ(parsed.kind, distribution_point_name_kind::unsupported);
    EXPECT_TRUE(parsed.unsupported);
}

TEST(CryptoInternalTest, CrlDistributionPointsParsing) {
    vector<distribution_point_name> points;
    bool missing = false;
    bool duplicate = false;
    bool unsupported = false;
    const byte_t one_byte[] = {0x01};
    const const_byte_view one_byte_view(one_byte);
    const byte_t reason_byte[] = {0x06};
    const byte_t bad_reason_byte[] = {0x08};

    const byte_vector full_name_choice = make_tlv(0xA0, view_of(make_tlv(0x86, text_bytes("http://a/crl"))));
    const byte_vector name_field = make_tlv(0xA0, view_of(full_name_choice));
    const byte_vector valid_dp = make_sequence({name_field});
    EXPECT_TRUE(inner::parse_crl_distribution_points(view_of(make_sequence({valid_dp})), points, missing, duplicate,
                                                     unsupported));
    ASSERT_EQ(points.size(), 1u);
    EXPECT_EQ(points[0].kind, distribution_point_name_kind::full_name);
    ASSERT_EQ(points[0].uris.size(), 1u);
    EXPECT_EQ(points[0].uris[0].compare("http://a/crl"), 0);
    EXPECT_FALSE(missing);
    EXPECT_FALSE(duplicate);
    EXPECT_FALSE(unsupported);

    EXPECT_FALSE(inner::parse_crl_distribution_points(const_byte_view{}, points, missing, duplicate, unsupported));
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_tlv(0x04, one_byte_view)), points, missing,
                                                      duplicate, unsupported));
    EXPECT_FALSE(
            inner::parse_crl_distribution_points(view_of(make_sequence({})), points, missing, duplicate, unsupported));
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({make_tlv(0x02, one_byte_view)})), points,
                                                      missing, duplicate, unsupported));

    const byte_vector non_context_dp = make_sequence({make_tlv(0x05, const_byte_view{})});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({non_context_dp})), points, missing,
                                                      duplicate, unsupported));
    const byte_vector primitive_field_dp = make_sequence({make_tlv(0x80, view_of(full_name_choice))});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({primitive_field_dp})), points, missing,
                                                      duplicate, unsupported));
    const byte_vector duplicate_fields_dp = make_sequence({name_field, name_field});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({duplicate_fields_dp})), points, missing,
                                                      duplicate, unsupported));
    const byte_vector empty_name_field = make_tlv(0xA0, const_byte_view{});
    const byte_vector invalid_inner_dp = make_sequence({empty_name_field});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({invalid_inner_dp})), points, missing,
                                                      duplicate, unsupported));

    const byte_vector reasons_field = make_tlv(0x81, const_byte_view(reason_byte));
    const byte_vector reasons_only_dp = make_sequence({reasons_field});
    EXPECT_TRUE(inner::parse_crl_distribution_points(view_of(make_sequence({reasons_only_dp})), points, missing,
                                                     duplicate, unsupported));
    EXPECT_TRUE(missing);
    ASSERT_EQ(points.size(), 1u);
    EXPECT_EQ(points[0].kind, distribution_point_name_kind::none);

    const byte_vector duplicate_reasons_dp = make_sequence({reasons_field, reasons_field});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({duplicate_reasons_dp})), points, missing,
                                                      duplicate, unsupported));
    const byte_vector constructed_reasons_dp = make_sequence({make_tlv(0xA1, const_byte_view{})});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({constructed_reasons_dp})), points, missing,
                                                      duplicate, unsupported));
    const byte_vector empty_reasons_dp = make_sequence({make_tlv(0x81, const_byte_view{})});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({empty_reasons_dp})), points, missing,
                                                      duplicate, unsupported));
    const byte_vector bad_reasons_dp = make_sequence({make_tlv(0x81, const_byte_view(bad_reason_byte))});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({bad_reasons_dp})), points, missing,
                                                      duplicate, unsupported));

    const byte_vector issuer_field = make_tlv(0xA2, const_byte_view{});
    const byte_vector issuer_dp = make_sequence({name_field, issuer_field});
    EXPECT_TRUE(inner::parse_crl_distribution_points(view_of(make_sequence({issuer_dp})), points, missing, duplicate,
                                                     unsupported));
    EXPECT_FALSE(missing);
    const byte_vector duplicate_issuer_dp = make_sequence({name_field, issuer_field, issuer_field});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({duplicate_issuer_dp})), points, missing,
                                                      duplicate, unsupported));
    const byte_vector primitive_issuer_dp = make_sequence({make_tlv(0x82, const_byte_view{})});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({primitive_issuer_dp})), points, missing,
                                                      duplicate, unsupported));
    const byte_vector unknown_field_dp = make_sequence({make_tlv(0xA3, const_byte_view{})});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({unknown_field_dp})), points, missing,
                                                      duplicate, unsupported));

    const byte_vector relative_name_field = make_tlv(0xA0, view_of(make_tlv(0xA1, const_byte_view{})));
    const byte_vector relative_dp = make_sequence({relative_name_field});
    EXPECT_TRUE(inner::parse_crl_distribution_points(view_of(make_sequence({relative_dp})), points, missing, duplicate,
                                                     unsupported));
    EXPECT_FALSE(unsupported);
    ASSERT_EQ(points.size(), 1u);
    EXPECT_EQ(points[0].kind, distribution_point_name_kind::relative_name);

    const byte_vector unsupported_dp = make_sequence({make_tlv(0xA0, view_of(make_tlv(0xA2, const_byte_view{})))});
    EXPECT_TRUE(inner::parse_crl_distribution_points(view_of(make_sequence({unsupported_dp})), points, missing,
                                                     duplicate, unsupported));
    EXPECT_TRUE(unsupported);
    ASSERT_EQ(points.size(), 1u);
    EXPECT_EQ(points[0].kind, distribution_point_name_kind::unsupported);

    EXPECT_TRUE(inner::parse_crl_distribution_points(view_of(make_sequence({valid_dp, valid_dp})), points, missing,
                                                     duplicate, unsupported));
    EXPECT_TRUE(duplicate);
    EXPECT_EQ(points.size(), 2u);

    const byte_vector mixed_dp = make_sequence({name_field, reasons_field, issuer_field});
    EXPECT_TRUE(inner::parse_crl_distribution_points(view_of(make_sequence({mixed_dp})), points, missing, duplicate,
                                                     unsupported));
    EXPECT_FALSE(missing);
    EXPECT_FALSE(duplicate);
    EXPECT_FALSE(unsupported);
}

TEST(CryptoInternalTest, DistributionPointNamesMatch) {
    distribution_point_name idp;
    distribution_point_name certificate;
    EXPECT_FALSE(inner::distribution_point_names_match(idp, certificate));

    idp.kind = distribution_point_name_kind::full_name;
    certificate.kind = distribution_point_name_kind::full_name;
    idp.uris.push_back(string("http://a/crl"));
    certificate.uris.push_back(string("http://b/crl"));
    EXPECT_FALSE(inner::distribution_point_names_match(idp, certificate));
    certificate.uris.push_back(string("http://a/crl"));
    EXPECT_TRUE(inner::distribution_point_names_match(idp, certificate));

    distribution_point_name unsupported_idp = idp;
    unsupported_idp.unsupported = true;
    EXPECT_FALSE(inner::distribution_point_names_match(unsupported_idp, certificate));
    distribution_point_name unsupported_cert = certificate;
    unsupported_cert.unsupported = true;
    EXPECT_FALSE(inner::distribution_point_names_match(idp, unsupported_cert));
    distribution_point_name duplicate_idp = idp;
    duplicate_idp.duplicate = true;
    EXPECT_FALSE(inner::distribution_point_names_match(duplicate_idp, certificate));
    distribution_point_name duplicate_cert = certificate;
    duplicate_cert.duplicate = true;
    EXPECT_FALSE(inner::distribution_point_names_match(idp, duplicate_cert));

    distribution_point_name other_kind;
    other_kind.kind = distribution_point_name_kind::relative_name;
    EXPECT_FALSE(inner::distribution_point_names_match(other_kind, certificate));
    EXPECT_FALSE(inner::distribution_point_names_match(idp, other_kind));

    distribution_point_name dir_idp;
    dir_idp.kind = distribution_point_name_kind::full_name;
    distribution_point_name dir_cert;
    dir_cert.kind = distribution_point_name_kind::full_name;
    const byte_vector name_a = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Alice"));
    const byte_vector name_b = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes(" alice "));
    const byte_vector name_c = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Bob"));
    dir_idp.directory_names.push_back(name_a);
    dir_cert.directory_names.push_back(name_b);
    EXPECT_TRUE(inner::distribution_point_names_match(dir_idp, dir_cert));
    dir_cert.directory_names.clear();
    dir_cert.directory_names.push_back(name_c);
    EXPECT_FALSE(inner::distribution_point_names_match(dir_idp, dir_cert));

    distribution_point_name uris_only;
    uris_only.kind = distribution_point_name_kind::full_name;
    uris_only.uris.push_back(string("http://only"));
    EXPECT_FALSE(inner::distribution_point_names_match(uris_only, dir_cert));
}

TEST(CryptoInternalTest, ReadDecimalAndParseTime) {
    int32_t value = 0;
    const byte_t digits[] = {'1', '2', '3'};
    EXPECT_TRUE(inner::read_decimal(const_byte_view(digits), 0, 3, value));
    EXPECT_EQ(value, 123);
    EXPECT_FALSE(inner::read_decimal(const_byte_view(digits), 1, 3, value));
    EXPECT_FALSE(inner::read_decimal(const_byte_view(digits), 0, 0, value));
    const byte_t non_digit[] = {'x', '1'};
    EXPECT_FALSE(inner::read_decimal(const_byte_view(non_digit), 0, 2, value));
    const byte_t trailing[] = {'1', '2', 'a'};
    EXPECT_FALSE(inner::read_decimal(const_byte_view(trailing), 0, 3, value));

    const byte_t one_byte[] = {0x00};
    EXPECT_FALSE(inner::parse_time(first_element(make_tlv(0x02, const_byte_view(one_byte)))).has_value());
    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, const_byte_view{})).has_value());
    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("240101000000"))).has_value());
    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("24010100000Z"))).has_value());

    const optional<system_clock::time_point> epoch =
            inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("700101000000Z")));
    ASSERT_TRUE(epoch.has_value());
    EXPECT_EQ(system_clock::to_seconds(*epoch).count(), 0);
    EXPECT_TRUE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("491231235959Z"))).has_value());
    const optional<system_clock::time_point> early =
            inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("500101000000Z")));
    ASSERT_TRUE(early.has_value());
    EXPECT_LT(system_clock::to_seconds(*early).count(), 0);
    EXPECT_TRUE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("240229120000Z"))).has_value());
    const optional<system_clock::time_point> generalized =
            inner::parse_time(make_element(asn1_tag::generalized_time, text_bytes("20240101000000Z")));
    ASSERT_TRUE(generalized.has_value());
    EXPECT_GT(system_clock::to_seconds(*generalized).count(), 0);

    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("AB0101000000Z"))).has_value());
    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("24X101000000Z"))).has_value());
    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("2401X1000000Z"))).has_value());
    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("240101X00000Z"))).has_value());
    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("24010100X000Z"))).has_value());
    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("2401010000X0Z"))).has_value());
    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("241301000000Z"))).has_value());
    EXPECT_FALSE(inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("240101250000Z"))).has_value());
    EXPECT_FALSE(
            inner::parse_time(make_element(asn1_tag::generalized_time, text_bytes("2024X101000000Z"))).has_value());
}

TEST(CryptoInternalTest, ParseTimeRejectsUnrepresentableInstants) {
    EXPECT_FALSE(
            inner::parse_time(make_element(asn1_tag::generalized_time, text_bytes("99991231235959Z"))).has_value());
    const optional<system_clock::time_point> last_representable =
            inner::parse_time(make_element(asn1_tag::generalized_time, text_bytes("22620411234716Z")));
    ASSERT_TRUE(last_representable.has_value());
    EXPECT_EQ(system_clock::to_seconds(*last_representable).count(), 9223372036);
    EXPECT_FALSE(
            inner::parse_time(make_element(asn1_tag::generalized_time, text_bytes("22620411234717Z"))).has_value());
    EXPECT_TRUE(inner::parse_time(make_element(asn1_tag::generalized_time, text_bytes("19000101000000Z"))).has_value());
}

TEST(CryptoInternalTest, ParsePssParametersVariants) {
    inner::signature_parameters result;
    const byte_t one_byte[] = {0x01};
    const const_byte_view one_byte_view(one_byte);
    const byte_t unknown_oid[] = {0x2A, 0x03};
    const const_byte_view unknown_oid_view(unknown_oid);
    const byte_vector unknown_algorithm = make_algorithm_identifier(unknown_oid_view);
    const byte_vector null_tlv = make_tlv(0x05, const_byte_view{});

    const byte_vector empty_params = make_sequence({});
    EXPECT_TRUE(inner::parse_pss_parameters(first_element(empty_params), result));
    EXPECT_EQ(result.type, inner::signature_parameters::kind::pss);
    EXPECT_EQ(result.digest, digest_algorithm::sha1);
    EXPECT_EQ(result.mgf_digest, digest_algorithm::sha1);
    EXPECT_FALSE(result.salt_present);
    EXPECT_EQ(result.salt_length, 20u);
    EXPECT_TRUE(result.valid);

    const byte_vector hash_field =
            make_tlv(0xA0, view_of(make_digest_algorithm_identifier(inner::OID_SHA256, sizeof(inner::OID_SHA256))));
    const byte_vector mgf_field =
            make_tlv(0xA1, view_of(make_mgf1_identifier(inner::OID_SHA256, sizeof(inner::OID_SHA256))));
    const byte_t salt_20[] = {0x14};
    const byte_vector salt_field = make_tlv(0xA2, view_of(make_tlv(0x02, const_byte_view(salt_20))));
    const byte_t trailer_one[] = {0x01};
    const byte_vector trailer_field = make_tlv(0xA3, view_of(make_tlv(0x02, const_byte_view(trailer_one))));
    const byte_vector full_params = make_sequence({hash_field, mgf_field, salt_field, trailer_field});

    result = inner::signature_parameters();
    EXPECT_TRUE(inner::parse_pss_parameters(first_element(full_params), result));
    EXPECT_EQ(result.type, inner::signature_parameters::kind::pss);
    EXPECT_EQ(result.digest, digest_algorithm::sha256);
    EXPECT_EQ(result.mgf_digest, digest_algorithm::sha256);
    EXPECT_TRUE(result.salt_present);
    EXPECT_EQ(result.salt_length, 20u);
    EXPECT_TRUE(result.valid);

    const byte_vector mgf_sha384 =
            make_tlv(0xA1, view_of(make_mgf1_identifier(inner::OID_SHA384, sizeof(inner::OID_SHA384))));
    result = inner::signature_parameters();
    EXPECT_TRUE(inner::parse_pss_parameters(first_element(make_sequence({hash_field, mgf_sha384})), result));
    EXPECT_EQ(result.digest, digest_algorithm::sha256);
    EXPECT_EQ(result.mgf_digest, digest_algorithm::sha384);
    EXPECT_FALSE(result.salt_present);
    EXPECT_EQ(result.salt_length, 20u);

    const byte_t salt_leading_zeros[] = {0x00, 0x00, 0x14};
    const byte_vector zero_salt_field = make_tlv(0xA2, view_of(make_tlv(0x02, const_byte_view(salt_leading_zeros))));
    result = inner::signature_parameters();
    EXPECT_TRUE(inner::parse_pss_parameters(first_element(make_sequence({zero_salt_field})), result));
    EXPECT_TRUE(result.salt_present);
    EXPECT_EQ(result.salt_length, 20u);

    const auto parse_fails = [&result](const byte_vector& der) {
        result = inner::signature_parameters();
        return !inner::parse_pss_parameters(first_element(der), result);
    };

    EXPECT_FALSE(inner::parse_pss_parameters(first_element(make_tlv(0x02, one_byte_view)), result));
    EXPECT_TRUE(parse_fails(make_sequence({null_tlv})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0x80, const_byte_view{})})));
    EXPECT_TRUE(parse_fails(make_sequence({hash_field, hash_field})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA0, const_byte_view{})})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA0, view_of(make_tlv(0x02, one_byte_view)))})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA0, view_of(unknown_algorithm))})));
    const byte_vector digest_with_extra =
            join_bytes({make_digest_algorithm_identifier(inner::OID_SHA256, sizeof(inner::OID_SHA256)), null_tlv});
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA0, view_of(digest_with_extra))})));

    const byte_vector mgf_oid = make_tlv(0x06, const_byte_view(inner::OID_MGF1, sizeof(inner::OID_MGF1)));
    const byte_vector sha256_algorithm = make_digest_algorithm_identifier(inner::OID_SHA256, sizeof(inner::OID_SHA256));
    EXPECT_TRUE(parse_fails(make_sequence({mgf_field, mgf_field})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA1, const_byte_view{})})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA1, view_of(make_sequence({})))})));
    EXPECT_TRUE(parse_fails(make_sequence(
            {make_tlv(0xA1, view_of(make_sequence({make_tlv(0x06, unknown_oid_view), sha256_algorithm})))})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA1, view_of(make_sequence({mgf_oid})))})));
    EXPECT_TRUE(parse_fails(
            make_sequence({make_tlv(0xA1, view_of(make_sequence({mgf_oid, make_tlv(0x02, one_byte_view)})))})));
    EXPECT_TRUE(parse_fails(
            make_sequence({make_tlv(0xA1, view_of(make_sequence({mgf_oid, sha256_algorithm, null_tlv})))})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA1, view_of(make_sequence({mgf_oid, unknown_algorithm})))})));

    EXPECT_TRUE(parse_fails(make_sequence({salt_field, salt_field})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA2, const_byte_view{})})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA2, view_of(null_tlv))})));
    const byte_t salt_too_large[] = {0x01, 0x00, 0x00};
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA2, view_of(make_tlv(0x02, const_byte_view(salt_too_large))))})));

    EXPECT_TRUE(parse_fails(make_sequence({trailer_field, trailer_field})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA3, const_byte_view{})})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA3, view_of(null_tlv))})));
    const byte_t trailer_zero[] = {0x00};
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA3, view_of(make_tlv(0x02, const_byte_view(trailer_zero))))})));
    const byte_t trailer_two[] = {0x02};
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA3, view_of(make_tlv(0x02, const_byte_view(trailer_two))))})));
    EXPECT_TRUE(parse_fails(make_sequence({make_tlv(0xA4, const_byte_view{})})));

    const byte_t truncated_tag[] = {0x02};
    EXPECT_TRUE(parse_fails(make_tlv(0x30, const_byte_view(truncated_tag))));

    asn1_element trailing_element = first_element(full_params);
    const byte_vector trailing_bytes = join_bytes({full_params, null_tlv});
    trailing_element.raw = view_of(trailing_bytes);
    result = inner::signature_parameters();
    EXPECT_FALSE(inner::parse_pss_parameters(trailing_element, result));
}

TEST(CryptoInternalTest, ParseSignatureAlgorithmFamilies) {
    inner::signature_parameters result;
    const byte_t one_byte[] = {0x01};
    const const_byte_view one_byte_view(one_byte);
    const byte_vector null_tlv = make_tlv(0x05, const_byte_view{});
    const byte_vector integer_tlv = make_tlv(0x02, one_byte_view);
    const byte_vector bad_null_tlv = make_tlv(0x05, one_byte_view);
    const byte_t unknown_oid[] = {0x2A, 0x03};
    const const_byte_view unknown_oid_view(unknown_oid);

    result = inner::signature_parameters();
    EXPECT_FALSE(inner::parse_signature_algorithm(const_byte_view{}, result));
    EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_tlv(0x02, one_byte_view)), result));
    EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_sequence({})), result));
    EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_sequence({make_tlv(0x02, one_byte_view)})), result));
    EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_algorithm_identifier(unknown_oid_view)), result));

    const byte_t* rsa_oids[] = {inner::OID_SHA1_RSA, inner::OID_SHA256_RSA, inner::OID_SHA384_RSA,
                                inner::OID_SHA512_RSA};
    const size_t rsa_sizes[] = {sizeof(inner::OID_SHA1_RSA), sizeof(inner::OID_SHA256_RSA),
                                sizeof(inner::OID_SHA384_RSA), sizeof(inner::OID_SHA512_RSA)};
    const digest_algorithm rsa_digests[] = {digest_algorithm::sha1, digest_algorithm::sha256, digest_algorithm::sha384,
                                            digest_algorithm::sha512};
    const signature_algorithm rsa_algorithms[] = {
            signature_algorithm::rsa_pkcs1_sha256, signature_algorithm::rsa_pkcs1_sha256,
            signature_algorithm::rsa_pkcs1_sha384, signature_algorithm::rsa_pkcs1_sha512};
    for (size_t index = 0; index < 4; ++index) {
        const const_byte_view oid(rsa_oids[index], rsa_sizes[index]);
        result = inner::signature_parameters();
        EXPECT_TRUE(
                inner::parse_signature_algorithm(view_of(make_algorithm_identifier(oid, view_of(null_tlv))), result))
                << index;
        EXPECT_TRUE(result.valid);
        EXPECT_EQ(result.type, inner::signature_parameters::kind::pkcs1);
        EXPECT_EQ(result.digest, rsa_digests[index]);
        EXPECT_EQ(result.mgf_digest, rsa_digests[index]);
        EXPECT_EQ(result.algorithm, rsa_algorithms[index]);

        result = inner::signature_parameters();
        EXPECT_TRUE(inner::parse_signature_algorithm(view_of(make_algorithm_identifier(oid)), result)) << index;
        EXPECT_TRUE(result.valid);
        EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_algorithm_identifier(oid, view_of(integer_tlv))),
                                                      result));
        EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_algorithm_identifier(oid, view_of(bad_null_tlv))),
                                                      result));
        vector<byte_vector> trailing_parts;
        trailing_parts.push_back(make_tlv(0x06, oid));
        trailing_parts.push_back(null_tlv);
        trailing_parts.push_back(null_tlv);
        EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_sequence(trailing_parts)), result));
    }

    const byte_t* ecdsa_oids[] = {inner::OID_ECDSA_SHA256, inner::OID_ECDSA_SHA384, inner::OID_ECDSA_SHA512};
    const size_t ecdsa_sizes[] = {sizeof(inner::OID_ECDSA_SHA256), sizeof(inner::OID_ECDSA_SHA384),
                                  sizeof(inner::OID_ECDSA_SHA512)};
    const digest_algorithm ecdsa_digests[] = {digest_algorithm::sha256, digest_algorithm::sha384,
                                              digest_algorithm::sha512};
    const signature_algorithm ecdsa_algorithms[] = {signature_algorithm::ecdsa_secp256r1_sha256,
                                                    signature_algorithm::ecdsa_secp384r1_sha384,
                                                    signature_algorithm::ecdsa_secp521r1_sha512};
    for (size_t index = 0; index < 3; ++index) {
        const const_byte_view oid(ecdsa_oids[index], ecdsa_sizes[index]);
        result = inner::signature_parameters();
        EXPECT_TRUE(inner::parse_signature_algorithm(view_of(make_algorithm_identifier(oid)), result)) << index;
        EXPECT_EQ(result.type, inner::signature_parameters::kind::ecdsa);
        EXPECT_EQ(result.digest, ecdsa_digests[index]);
        EXPECT_EQ(result.mgf_digest, ecdsa_digests[index]);
        EXPECT_EQ(result.algorithm, ecdsa_algorithms[index]);
        EXPECT_TRUE(result.valid);
        EXPECT_FALSE(
                inner::parse_signature_algorithm(view_of(make_algorithm_identifier(oid, view_of(null_tlv))), result));
        EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_algorithm_identifier(oid, view_of(integer_tlv))),
                                                      result));
    }

    const const_byte_view ed25519_oid(inner::OID_ED25519, sizeof(inner::OID_ED25519));
    result = inner::signature_parameters();
    EXPECT_TRUE(inner::parse_signature_algorithm(view_of(make_algorithm_identifier(ed25519_oid)), result));
    EXPECT_EQ(result.type, inner::signature_parameters::kind::ed25519);
    EXPECT_EQ(result.algorithm, signature_algorithm::ed25519);
    EXPECT_TRUE(result.valid);
    EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_algorithm_identifier(ed25519_oid, view_of(null_tlv))),
                                                  result));

    const const_byte_view pss_oid(inner::OID_RSA_PSS, sizeof(inner::OID_RSA_PSS));
    result = inner::signature_parameters();
    EXPECT_TRUE(inner::parse_signature_algorithm(view_of(make_algorithm_identifier(pss_oid)), result));
    EXPECT_EQ(result.type, inner::signature_parameters::kind::pss);
    EXPECT_EQ(result.digest, digest_algorithm::sha1);
    EXPECT_EQ(result.mgf_digest, digest_algorithm::sha1);
    EXPECT_FALSE(result.salt_present);
    EXPECT_EQ(result.salt_length, 20u);
    EXPECT_EQ(result.algorithm, signature_algorithm::rsa_pss_rsae_sha256);
    EXPECT_TRUE(result.valid);

    const byte_t salt_20[] = {0x14};
    const byte_t trailer_one[] = {0x01};
    vector<byte_vector> pss_parts;
    pss_parts.push_back(
            make_tlv(0xA0, view_of(make_digest_algorithm_identifier(inner::OID_SHA384, sizeof(inner::OID_SHA384)))));
    pss_parts.push_back(make_tlv(0xA1, view_of(make_mgf1_identifier(inner::OID_SHA384, sizeof(inner::OID_SHA384)))));
    pss_parts.push_back(make_tlv(0xA2, view_of(make_tlv(0x02, const_byte_view(salt_20)))));
    pss_parts.push_back(make_tlv(0xA3, view_of(make_tlv(0x02, const_byte_view(trailer_one)))));
    const byte_vector pss_sha384_params = make_sequence(pss_parts);
    result = inner::signature_parameters();
    EXPECT_TRUE(inner::parse_signature_algorithm(
            view_of(make_algorithm_identifier(pss_oid, view_of(pss_sha384_params))), result));
    EXPECT_EQ(result.type, inner::signature_parameters::kind::pss);
    EXPECT_EQ(result.digest, digest_algorithm::sha384);
    EXPECT_EQ(result.mgf_digest, digest_algorithm::sha384);
    EXPECT_TRUE(result.salt_present);
    EXPECT_EQ(result.salt_length, 20u);
    EXPECT_EQ(result.algorithm, signature_algorithm::rsa_pss_rsae_sha384);
    EXPECT_TRUE(result.valid);

    pss_parts[0] =
            make_tlv(0xA0, view_of(make_digest_algorithm_identifier(inner::OID_SHA512, sizeof(inner::OID_SHA512))));
    pss_parts[1] = make_tlv(0xA1, view_of(make_mgf1_identifier(inner::OID_SHA512, sizeof(inner::OID_SHA512))));
    result = inner::signature_parameters();
    EXPECT_TRUE(inner::parse_signature_algorithm(
            view_of(make_algorithm_identifier(pss_oid, view_of(make_sequence(pss_parts)))), result));
    EXPECT_EQ(result.algorithm, signature_algorithm::rsa_pss_rsae_sha512);
    EXPECT_TRUE(result.valid);

    pss_parts[0] = make_tlv(0xA0, view_of(make_digest_algorithm_identifier(inner::OID_SHA1, sizeof(inner::OID_SHA1))));
    pss_parts[1] = make_tlv(0xA1, view_of(make_mgf1_identifier(inner::OID_SHA1, sizeof(inner::OID_SHA1))));
    result = inner::signature_parameters();
    EXPECT_TRUE(inner::parse_signature_algorithm(
            view_of(make_algorithm_identifier(pss_oid, view_of(make_sequence(pss_parts)))), result));
    EXPECT_EQ(result.algorithm, signature_algorithm::rsa_pss_rsae_sha256);
    EXPECT_TRUE(result.valid);

    EXPECT_FALSE(
            inner::parse_signature_algorithm(view_of(make_algorithm_identifier(pss_oid, view_of(null_tlv))), result));
    EXPECT_FALSE(inner::parse_signature_algorithm(
            view_of(make_algorithm_identifier(pss_oid, view_of(make_sequence({null_tlv})))), result));
    vector<byte_vector> trailing_algorithm_parts;
    trailing_algorithm_parts.push_back(make_tlv(0x06, pss_oid));
    trailing_algorithm_parts.push_back(pss_sha384_params);
    trailing_algorithm_parts.push_back(null_tlv);
    EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_sequence(trailing_algorithm_parts)), result));
}

TEST(CryptoInternalTest, VerifySignedDataDispatch) {
    const byte_vector key_pem = read_file("tests/resource/test-server.key");
    const byte_vector cert_pem = read_file("tests/resource/test-server.crt");
    if (key_pem.empty() || cert_pem.empty()) {
        GTEST_SKIP() << "test-server key/cert not found";
    }
    const string_view key_text(reinterpret_cast<const char*>(key_pem.data()), key_pem.size());
    const optional<pem_block> key_block = pem_decode(key_text);
    ASSERT_TRUE(key_block.has_value());
    const optional<rsa_private_key> rsa = rsa_private_key::parse(view_of(key_block->der));
    ASSERT_TRUE(rsa.has_value());
    const optional<public_key> rsa_key = public_key::from_rsa(rsa->public_key());
    ASSERT_TRUE(rsa_key.has_value());

    const byte_t message[] = {'N', 'e', 'F', 'o', 'r', 'c', 'e'};
    const const_byte_view data(message);
    inner::signature_parameters sha1_params;
    sha1_params.valid = true;
    sha1_params.type = inner::signature_parameters::kind::pkcs1;
    sha1_params.digest = digest_algorithm::sha1;
    sha1_params.mgf_digest = digest_algorithm::sha1;
    sha1_params.algorithm = signature_algorithm::rsa_pkcs1_sha256;
    const byte_vector sha1_digest = SHA1::hash(data);
    const byte_vector sha1_signature = rsa->sign_pkcs1(digest_algorithm::sha1, sha1_digest.view());
    EXPECT_TRUE(inner::verify_signed_data(*rsa_key, sha1_params, data, sha1_signature.view()));
    const byte_t other_message[] = {'o', 't', 'h', 'e', 'r'};
    EXPECT_FALSE(
            inner::verify_signed_data(*rsa_key, sha1_params, const_byte_view(other_message), sha1_signature.view()));

    const ec_private_key ec = ec_private_key::generate(ec_curve::secp256r1);
    const optional<public_key> ec_key = public_key::from_ec(ec.public_key());
    ASSERT_TRUE(ec_key.has_value());
    EXPECT_FALSE(inner::verify_signed_data(*ec_key, sha1_params, data, sha1_signature.view()));

    inner::signature_parameters pss_params;
    pss_params.valid = true;
    pss_params.type = inner::signature_parameters::kind::pss;
    pss_params.digest = digest_algorithm::sha256;
    pss_params.mgf_digest = digest_algorithm::sha256;
    pss_params.salt_length = 20;
    pss_params.algorithm = signature_algorithm::rsa_pss_rsae_sha256;
    const byte_vector sha256_digest = SHA256::hash(data);
    const byte_vector pss_signature = rsa->sign_pss(digest_algorithm::sha256, sha256_digest.view(), 20);
    EXPECT_TRUE(inner::verify_signed_data(*rsa_key, pss_params, data, pss_signature.view()));
    EXPECT_FALSE(inner::verify_signed_data(*ec_key, pss_params, data, pss_signature.view()));
    const byte_t wrong_message[] = {'w', 'r', 'o', 'n', 'g'};
    EXPECT_FALSE(inner::verify_signed_data(*rsa_key, pss_params, const_byte_view(wrong_message), pss_signature.view()));

    inner::signature_parameters pkcs1_sha256;
    pkcs1_sha256.valid = true;
    pkcs1_sha256.type = inner::signature_parameters::kind::pkcs1;
    pkcs1_sha256.digest = digest_algorithm::sha256;
    pkcs1_sha256.mgf_digest = digest_algorithm::sha256;
    pkcs1_sha256.algorithm = signature_algorithm::rsa_pkcs1_sha256;
    const byte_vector pkcs1_signature = rsa->sign_pkcs1(digest_algorithm::sha256, sha256_digest.view());
    EXPECT_TRUE(inner::verify_signed_data(*rsa_key, pkcs1_sha256, data, pkcs1_signature.view()));
    EXPECT_FALSE(inner::verify_signed_data(*ec_key, pkcs1_sha256, data, pkcs1_signature.view()));
    EXPECT_FALSE(
            inner::verify_signed_data(*rsa_key, pkcs1_sha256, const_byte_view(wrong_message), pkcs1_signature.view()));

    const ed25519_private_key ed_private = ed25519::generate_private();
    const ed25519_public_key ed_public = ed25519::public_from_private(ed_private);
    const optional<public_key> ed_key = public_key::from_ed25519(ed_public);
    ASSERT_TRUE(ed_key.has_value());
    const array<byte_t, 64> ed_signature = ed25519::sign(ed_private, data);
    inner::signature_parameters ed_params;
    ed_params.valid = true;
    ed_params.type = inner::signature_parameters::kind::ed25519;
    ed_params.algorithm = signature_algorithm::ed25519;
    EXPECT_TRUE(inner::verify_signed_data(*ed_key, ed_params, data,
                                          const_byte_view(ed_signature.data(), ed_signature.size())));
    EXPECT_FALSE(inner::verify_signed_data(*rsa_key, ed_params, data,
                                           const_byte_view(ed_signature.data(), ed_signature.size())));
    const byte_t bad_message[] = {'b', 'a', 'd'};
    EXPECT_FALSE(inner::verify_signed_data(*ed_key, ed_params, const_byte_view(bad_message),
                                           const_byte_view(ed_signature.data(), ed_signature.size())));

    inner::signature_parameters ecdsa_params;
    ecdsa_params.valid = true;
    ecdsa_params.type = inner::signature_parameters::kind::ecdsa;
    ecdsa_params.digest = digest_algorithm::sha256;
    ecdsa_params.algorithm = signature_algorithm::ecdsa_secp256r1_sha256;
    EXPECT_FALSE(inner::verify_signed_data(*rsa_key, ecdsa_params, data, sha1_signature.view()));
    const ecdsa_signature ec_signature = ec.sign(sha256_digest.view());
    der_writer signature_writer;
    signature_writer.begin_sequence();
    signature_writer.write_integer(ec_signature.r);
    signature_writer.write_integer(ec_signature.s);
    signature_writer.end_sequence();
    const byte_vector ecdsa_der = signature_writer.finish();
    EXPECT_TRUE(inner::verify_signed_data(*ec_key, ecdsa_params, data, ecdsa_der.view()));
    EXPECT_FALSE(inner::verify_signed_data(*ec_key, ecdsa_params, const_byte_view(bad_message), ecdsa_der.view()));

    const inner::signature_parameters invalid_parameters;
    EXPECT_FALSE(inner::verify_signed_data(*rsa_key, invalid_parameters, data, sha1_signature.view()));
    const public_key invalid_key;
    EXPECT_FALSE(inner::verify_signed_data(invalid_key, sha1_params, data, sha1_signature.view()));

    inner::signature_parameters bogus = sha1_params;
    bogus.type = static_cast<inner::signature_parameters::kind>(9);
    EXPECT_FALSE(inner::verify_signed_data(*rsa_key, bogus, data, sha1_signature.view()));
}

TEST(CryptoInternalTest, SameDerCertificates) {
    const byte_vector cert_pem = read_file("tests/resource/test-server.crt");
    const byte_vector other_pem = read_file("tests/resource/crypto/ca_dir.crt");
    if (cert_pem.empty() || other_pem.empty()) {
        GTEST_SKIP() << "certificate fixtures not found";
    }
    const optional<x509_cert> cert =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(cert_pem.data()), cert_pem.size()));
    const optional<x509_cert> other =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(other_pem.data()), other_pem.size()));
    ASSERT_TRUE(cert.has_value());
    ASSERT_TRUE(other.has_value());
    const x509_cert invalid;
    EXPECT_FALSE(inner::same_der(invalid, invalid));
    EXPECT_FALSE(inner::same_der(*cert, invalid));
    EXPECT_FALSE(inner::same_der(invalid, *other));
    const x509_cert copy = *cert;
    EXPECT_TRUE(inner::same_der(*cert, copy));
    EXPECT_FALSE(inner::same_der(*cert, *other));
}

TEST(CryptoInternalTest, CtArithEdgeBranches) {
    uint32_t value[2] = {};
    const byte_t bytes[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06};
    inner::ct_from_bytes(value, 1, bytes, sizeof(bytes));
    EXPECT_EQ(value[0], 0x03040506U);
    EXPECT_EQ(value[1], 0U);

    const uint32_t source[1] = {0xAABBCCDD};
    byte_t output[6] = {};
    inner::ct_to_bytes(output, sizeof(output), source, 1);
    EXPECT_EQ(output[0], 0x00);
    EXPECT_EQ(output[1], 0x00);
    EXPECT_EQ(output[2], 0xAA);
    EXPECT_EQ(output[3], 0xBB);
    EXPECT_EQ(output[4], 0xCC);
    EXPECT_EQ(output[5], 0xDD);

    byte_t short_output[2] = {};
    inner::ct_to_bytes(short_output, sizeof(short_output), source, 1);
    EXPECT_EQ(short_output[0], 0xCC);
    EXPECT_EQ(short_output[1], 0xDD);

    inner::ct_mont_context field;
    const uint32_t modulus[1] = {17};
    inner::ct_mont_init(field, modulus, 1, 5);
    inner::ct_point first{};
    first.x[0] = 2;
    first.y[0] = 3;
    first.z[0] = 1;
    inner::ct_point second{};
    second.x[0] = 4;
    second.y[0] = 5;
    second.z[0] = 1;
    inner::ct_point result_without_flags{};
    inner::ct_point_add_general(result_without_flags, first, second, field, nullptr, nullptr);
    inner::ct_point result_with_flags{};
    uint32_t h_zero = 7;
    uint32_t r_zero = 7;
    inner::ct_point_add_general(result_with_flags, first, second, field, &h_zero, &r_zero);
    for (size_t i = 0; i < inner::ct_max_limbs; ++i) {
        EXPECT_EQ(result_without_flags.x[i], result_with_flags.x[i]);
        EXPECT_EQ(result_without_flags.y[i], result_with_flags.y[i]);
        EXPECT_EQ(result_without_flags.z[i], result_with_flags.z[i]);
    }
}

TEST(CryptoInternalTest, Utf8AndUtf16AdditionalBranches) {
    string decoded;
    const byte_t third_bad[] = {0xE2, 0x82, 0x20};
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(third_bad), decoded));
    const byte_t valid_three[] = {0xEE, 0x80, 0x80};
    EXPECT_TRUE(inner::decode_utf8_strict(const_byte_view(valid_three), decoded));
    EXPECT_EQ(decoded.compare("\xEE\x80\x80"), 0);
    const byte_t second_bad_four[] = {0xF0, 0x20, 0x98, 0x80};
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(second_bad_four), decoded));
    const byte_t third_bad_four[] = {0xF0, 0x9F, 0x20, 0x80};
    EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(third_bad_four), decoded));
    const byte_t low_too_high[] = {0xD8, 0x3D, 0xE0, 0x00};
    EXPECT_FALSE(inner::decode_utf16be_strict(const_byte_view(low_too_high), decoded));
    const byte_t unit_above_range[] = {0xE0, 0x00};
    EXPECT_TRUE(inner::decode_utf16be_strict(const_byte_view(unit_above_range), decoded));
    EXPECT_EQ(decoded.compare("\xEE\x80\x80"), 0);
}

TEST(CryptoInternalTest, NameCanonicalAndEmptyAttributeBranches) {
    const byte_vector alice = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Alice"));
    const byte_vector alice_same_length =
            make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Alicf"));
    EXPECT_FALSE(inner::distinguished_name_equal(view_of(alice), view_of(alice_same_length)));

    vector<byte_vector> c_attributes;
    c_attributes.push_back(make_name_attribute(inner::OID_C, sizeof(inner::OID_C), 0x13, text_bytes("US")));
    vector<byte_vector> c_rdns;
    c_rdns.push_back(make_set(c_attributes));
    const byte_vector c_only = make_sequence(c_rdns);
    vector<byte_vector> alice_attributes;
    alice_attributes.push_back(make_name_attribute(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Alice")));
    vector<byte_vector> two_rdns;
    two_rdns.push_back(make_set(c_attributes));
    two_rdns.push_back(make_set(alice_attributes));
    EXPECT_FALSE(inner::distinguished_name_equal(view_of(c_only), view_of(make_sequence(two_rdns))));

    vector<byte_vector> empty_attributes;
    empty_attributes.push_back(make_sequence({}));
    vector<byte_vector> empty_attribute_rdns;
    empty_attribute_rdns.push_back(make_set(empty_attributes));
    string text;
    EXPECT_FALSE(inner::format_distinguished_name(view_of(make_sequence(empty_attribute_rdns)), text, nullptr));
}

TEST(CryptoInternalTest, DistributionFullNameAdditionalBranches) {
    distribution_point_name name;
    vector<byte_vector> distinct_uris;
    distinct_uris.push_back(make_tlv(0x86, text_bytes("http://a")));
    distinct_uris.push_back(make_tlv(0x86, text_bytes("http://b")));
    EXPECT_TRUE(inner::parse_distribution_full_name(view_of(join_bytes(distinct_uris)), name));
    EXPECT_FALSE(name.duplicate);
    EXPECT_EQ(name.uris.size(), 2u);

    const byte_vector dir_a = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("A"));
    const byte_vector dir_b = make_single_rdn_name(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("B"));
    vector<byte_vector> distinct_dirs;
    distinct_dirs.push_back(make_tlv(0xA4, view_of(dir_a)));
    distinct_dirs.push_back(make_tlv(0xA4, view_of(dir_b)));
    name = distribution_point_name();
    EXPECT_TRUE(inner::parse_distribution_full_name(view_of(join_bytes(distinct_dirs)), name));
    EXPECT_FALSE(name.duplicate);
    EXPECT_EQ(name.directory_names.size(), 2u);

    byte_vector with_trailing = make_tlv(0x86, text_bytes("http://a"));
    with_trailing.push_back(0x86);
    with_trailing.push_back(0x05);
    name = distribution_point_name();
    EXPECT_FALSE(inner::parse_distribution_full_name(view_of(with_trailing), name));

    vector<distribution_point_name> points;
    bool missing = false;
    bool duplicate = false;
    bool unsupported = false;
    const byte_vector full_name_choice = make_tlv(0xA0, view_of(make_tlv(0x86, text_bytes("http://a/crl"))));
    const byte_vector name_field = make_tlv(0xA0, view_of(full_name_choice));
    const byte_vector dp_bytes = make_sequence({name_field});
    byte_vector points_with_trailing = make_sequence({dp_bytes});
    points_with_trailing.push_back(0x00);
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(points_with_trailing), points, missing, duplicate,
                                                      unsupported));

    const byte_vector unsupported_full_choice = make_tlv(0xA0, view_of(make_tlv(0xA1, const_byte_view{})));
    const byte_vector unsupported_name_field = make_tlv(0xA0, view_of(unsupported_full_choice));
    const byte_vector unsupported_flag_dp = make_sequence({unsupported_name_field});
    EXPECT_TRUE(inner::parse_crl_distribution_points(view_of(make_sequence({unsupported_flag_dp})), points, missing,
                                                     duplicate, unsupported));
    EXPECT_TRUE(unsupported);
    EXPECT_EQ(points[0].kind, distribution_point_name_kind::full_name);
}

TEST(CryptoInternalTest, MiscEdgeBranches) {
    int32_t value = 0;
    const byte_t low_char[] = {'/', '1'};
    EXPECT_FALSE(inner::read_decimal(const_byte_view(low_char), 0, 2, value));

    const const_byte_view sha256_rsa_oid(inner::OID_SHA256_RSA, sizeof(inner::OID_SHA256_RSA));
    byte_vector trailing_oid_content = make_tlv(0x06, sha256_rsa_oid);
    trailing_oid_content.push_back(0x02);
    inner::signature_parameters result;
    EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_tlv(0x30, view_of(trailing_oid_content))), result));

    const const_byte_view pss_oid(inner::OID_RSA_PSS, sizeof(inner::OID_RSA_PSS));
    byte_vector pss_trailing_content = make_tlv(0x06, pss_oid);
    pss_trailing_content.push_back(0x02);
    EXPECT_FALSE(inner::parse_signature_algorithm(view_of(make_tlv(0x30, view_of(pss_trailing_content))), result));

    const byte_t one_byte[] = {0x01};
    vector<byte_vector> wrong_mgf_parts;
    wrong_mgf_parts.push_back(make_tlv(0x02, const_byte_view(one_byte)));
    wrong_mgf_parts.push_back(make_digest_algorithm_identifier(inner::OID_SHA256, sizeof(inner::OID_SHA256)));
    const byte_vector wrong_mgf_field = make_tlv(0xA1, view_of(make_sequence(wrong_mgf_parts)));
    const byte_vector pss_params = make_sequence({wrong_mgf_field});
    EXPECT_FALSE(
            inner::parse_signature_algorithm(view_of(make_algorithm_identifier(pss_oid, view_of(pss_params))), result));
}

TEST(DerReaderTest, RemainingViewTracksUnreadBytes) {
    const byte_t data[] = {0x02, 0x01, 0x2A, 0x05, 0x00};
    der_reader reader{const_byte_view(data)};
    expect_byte_views(reader.remaining(), const_byte_view(data));
    asn1_element element{};
    ASSERT_TRUE(reader.next(element));
    expect_byte_views(reader.remaining(), const_byte_view(data + 3, 2));
    ASSERT_TRUE(reader.next(element));
    EXPECT_TRUE(reader.remaining().empty());
}

TEST(DerReaderTest, EnterRejectsValueOutsideReaderRange) {
    byte_t storage[10] = {0x30, 0x02, 0x05, 0x00, 0x05, 0x00, 0x05, 0x00, 0x05, 0x00};
    der_reader reader{const_byte_view(storage + 2, 4)};
    const asn1_element before = make_element(asn1_tag::sequence, const_byte_view(storage, 2), true);
    EXPECT_FALSE(reader.enter(before));
    const asn1_element beyond = make_element(asn1_tag::sequence, const_byte_view(storage + 2, 6), true);
    EXPECT_FALSE(reader.enter(beyond));
    EXPECT_FALSE(reader.leave());
    const asn1_element inside = make_element(asn1_tag::sequence, const_byte_view(storage + 3, 2), true);
    EXPECT_TRUE(reader.enter(inside));
    EXPECT_TRUE(reader.leave());
}

TEST(DerReaderTest, LeaveWithoutEnterMakesNoProgress) {
    const byte_t data[] = {0x05, 0x00};
    der_reader reader{const_byte_view(data)};
    EXPECT_FALSE(reader.leave());
    EXPECT_FALSE(reader.empty());
    expect_byte_views(reader.remaining(), const_byte_view(data));
}

TEST(DerWriterTest, BitStringEmptyAndLongFormBoundaries) {
    der_writer empty_writer;
    empty_writer.write_bit_string(const_byte_view(), 0);
    const byte_vector empty_encoded = empty_writer.finish();
    const byte_t empty_expected[] = {0x03, 0x01, 0x00};
    expect_bytes(empty_encoded, empty_expected, sizeof(empty_expected));

    byte_vector payload(130, 0xAA);
    der_writer long_writer;
    long_writer.write_bit_string(payload.view(), 3);
    const byte_vector long_encoded = long_writer.finish();
    ASSERT_EQ(long_encoded.size(), 134u);
    EXPECT_EQ(long_encoded[0], 0x03);
    EXPECT_EQ(long_encoded[1], 0x81);
    EXPECT_EQ(long_encoded[2], 0x83);
    EXPECT_EQ(long_encoded[3], 0x03);
    EXPECT_EQ(long_encoded[4], 0xAA);
    EXPECT_EQ(long_encoded[133], 0xAA);

    der_reader reader(long_encoded.view());
    asn1_element element{};
    ASSERT_TRUE(reader.next(element));
    EXPECT_EQ(element.header_size, 3u);
    EXPECT_EQ(element.value.size(), 131u);
    EXPECT_EQ(element.value[0], 0x03);
    EXPECT_EQ(element.value[1], 0xAA);
    EXPECT_EQ(element.value[130], 0xAA);
}

TEST(OidTest, EqualsDistinguishesEncodedLengthsAndEmptyToText) {
    const byte_t shorter[] = {0x2A};
    const byte_t longer[] = {0x2A, 0x03};
    const optional<oid> short_oid = oid::parse(const_byte_view(shorter));
    const optional<oid> long_oid = oid::parse(const_byte_view(longer));
    ASSERT_TRUE(short_oid && long_oid);
    EXPECT_FALSE(short_oid->equals(*long_oid));
    EXPECT_FALSE(long_oid->equals(*short_oid));
    const oid empty;
    EXPECT_TRUE(empty.encoded().empty());
    EXPECT_TRUE(empty.to_string().empty());
    EXPECT_FALSE(empty.equals(*short_oid));
    EXPECT_TRUE(empty.equals(oid()));
}

TEST(CryptoInternalTest, SerialAndIntegerBoundaryMutations) {
    const byte_t zero_one[] = {0x00};
    const byte_t zero_three[] = {0x00, 0x00, 0x00};
    const byte_t leading[] = {0x00, 0x00, 0x12, 0xAB};
    EXPECT_EQ(inner::serial_to_hex(const_byte_view(zero_one)).compare("00"), 0);
    EXPECT_EQ(inner::serial_to_hex(const_byte_view(zero_three)).compare("00"), 0);
    EXPECT_EQ(inner::serial_to_hex(const_byte_view(leading)).compare("12AB"), 0);

    uint32_t out = 0;
    const byte_t four_bytes[] = {0x12, 0x34, 0x56, 0x78};
    EXPECT_TRUE(inner::read_small_integer(const_byte_view(four_bytes), out));
    EXPECT_EQ(out, 0x12345678U);
    const byte_t padded_four[] = {0x00, 0x12, 0x34, 0x56, 0x78};
    EXPECT_TRUE(inner::read_small_integer(const_byte_view(padded_four), out));
    EXPECT_EQ(out, 0x12345678U);
    const byte_t five_bytes[] = {0x01, 0x02, 0x03, 0x04, 0x05};
    EXPECT_TRUE(inner::read_small_integer(const_byte_view(five_bytes), out));
    EXPECT_EQ(out, 0xFFFFFFFFU);
    const byte_t zero_bytes[] = {0x00, 0x00};
    EXPECT_TRUE(inner::read_small_integer(const_byte_view(zero_bytes), out));
    EXPECT_EQ(out, 0U);
}

TEST(CryptoInternalTest, Utf8BoundaryMutationCoverage) {
    struct append_case {
        uint32_t codepoint;
        const char* expected;
    };
    const append_case append_cases[] = {
            {0x7FU, "\x7F"},
            {0x80U, "\xC2\x80"},
            {0x7FFU, "\xDF\xBF"},
            {0x800U, "\xE0\xA0\x80"},
            {0xFFFFU, "\xEF\xBF\xBF"},
            {0x10000U, "\xF0\x90\x80\x80"},
            {0x10FFFFU, "\xF4\x8F\xBF\xBF"},
    };
    for (const append_case& test_case: append_cases) {
        string encoded;
        inner::append_utf8_codepoint(encoded, test_case.codepoint);
        EXPECT_EQ(encoded.compare(test_case.expected), 0) << test_case.codepoint;
    }

    string decoded;
    const auto accepts = [&decoded](const byte_t* bytes, const size_t size, const char* expected) {
        EXPECT_TRUE(inner::decode_utf8_strict(const_byte_view(bytes, size), decoded));
        EXPECT_EQ(decoded.compare(expected), 0);
    };
    const auto rejects = [&decoded](const byte_t* bytes, const size_t size) {
        EXPECT_FALSE(inner::decode_utf8_strict(const_byte_view(bytes, size), decoded));
    };

    const byte_t seven_f[] = {0x7F};
    const byte_t c2_80[] = {0xC2, 0x80};
    const byte_t df_bf[] = {0xDF, 0xBF};
    const byte_t e0_a0_80[] = {0xE0, 0xA0, 0x80};
    const byte_t ef_bf_bf[] = {0xEF, 0xBF, 0xBF};
    const byte_t f0_90_80_80[] = {0xF0, 0x90, 0x80, 0x80};
    const byte_t f4_8f_bf_bf[] = {0xF4, 0x8F, 0xBF, 0xBF};
    accepts(seven_f, sizeof(seven_f), "\x7F");
    accepts(c2_80, sizeof(c2_80), "\xC2\x80");
    accepts(df_bf, sizeof(df_bf), "\xDF\xBF");
    accepts(e0_a0_80, sizeof(e0_a0_80), "\xE0\xA0\x80");
    accepts(ef_bf_bf, sizeof(ef_bf_bf), "\xEF\xBF\xBF");
    accepts(f0_90_80_80, sizeof(f0_90_80_80), "\xF0\x90\x80\x80");
    accepts(f4_8f_bf_bf, sizeof(f4_8f_bf_bf), "\xF4\x8F\xBF\xBF");

    const byte_t overlong_three[] = {0xE0, 0x9F, 0xBF};
    const byte_t surrogate_high[] = {0xED, 0xBF, 0xBF};
    const byte_t overlong_four[] = {0xF0, 0x8F, 0xBF, 0xBF};
    rejects(overlong_three, sizeof(overlong_three));
    rejects(surrogate_high, sizeof(surrogate_high));
    rejects(overlong_four, sizeof(overlong_four));

    const byte_t two_byte_backing[] = {0xC2, 0x80};
    const byte_t three_byte_backing[] = {0xE0, 0xA0, 0x80};
    const byte_t four_byte_backing[] = {0xF0, 0x90, 0x80, 0x80};
    rejects(two_byte_backing, 1);
    rejects(three_byte_backing, 2);
    rejects(four_byte_backing, 3);
}

TEST(CryptoInternalTest, Utf16AndUtf32BoundaryMutationCoverage) {
    string decoded;
    const auto accepts16 = [&decoded](const byte_t* bytes, const size_t size, const char* expected) {
        EXPECT_TRUE(inner::decode_utf16be_strict(const_byte_view(bytes, size), decoded));
        EXPECT_EQ(decoded.compare(expected), 0);
    };
    const auto rejects16 = [&decoded](const byte_t* bytes, const size_t size) {
        EXPECT_FALSE(inner::decode_utf16be_strict(const_byte_view(bytes, size), decoded));
    };

    const byte_t d800_dc00[] = {0xD8, 0x00, 0xDC, 0x00};
    const byte_t d800_dfff[] = {0xD8, 0x00, 0xDF, 0xFF};
    const byte_t dbff_dfff[] = {0xDB, 0xFF, 0xDF, 0xFF};
    const byte_t lone_dfff[] = {0xDF, 0xFF};
    accepts16(d800_dc00, sizeof(d800_dc00), "\xF0\x90\x80\x80");
    accepts16(d800_dfff, sizeof(d800_dfff), "\xF0\x90\x8F\xBF");
    accepts16(dbff_dfff, sizeof(dbff_dfff), "\xF4\x8F\xBF\xBF");
    rejects16(lone_dfff, sizeof(lone_dfff));

    const byte_t pair_backing[] = {0xDB, 0xFF, 0xDF, 0xFF};
    rejects16(pair_backing, 2);

    const byte_t max_utf32[] = {0x00, 0x10, 0xFF, 0xFF};
    const byte_t surrogate_utf32[] = {0x00, 0x00, 0xDF, 0xFF};
    EXPECT_TRUE(inner::decode_utf32be_strict(const_byte_view(max_utf32), decoded));
    EXPECT_EQ(decoded.compare("\xF4\x8F\xBF\xBF"), 0);
    EXPECT_FALSE(inner::decode_utf32be_strict(const_byte_view(surrogate_utf32), decoded));
}

TEST(CryptoInternalTest, CharacterAndNormalizationBoundaryMutations) {
    const char printable_boundaries[] = {'A', 'Z', 'a', 'z', '0', '9'};
    for (const char character: printable_boundaries) {
        EXPECT_TRUE(inner::is_printable_string_character(static_cast<byte_t>(character))) << character;
    }

    const byte_t ascii_del[] = {0x7F};
    const byte_t ascii_high[] = {0x80};
    EXPECT_TRUE(inner::is_allowed_ia5(const_byte_view(ascii_del)));
    EXPECT_FALSE(inner::is_allowed_ia5(const_byte_view(ascii_high)));

    EXPECT_TRUE(inner::is_allowed_numeric_string(text_bytes("0")));
    EXPECT_TRUE(inner::is_allowed_numeric_string(text_bytes("9")));
    EXPECT_TRUE(inner::is_allowed_numeric_string(text_bytes(" 09 ")));

    EXPECT_TRUE(inner::is_allowed_visible_string(text_bytes(" ")));
    EXPECT_TRUE(inner::is_allowed_visible_string(text_bytes("~")));

    EXPECT_EQ(inner::normalize_directory_string(string_view("Z")).compare("z"), 0);
    EXPECT_EQ(inner::normalize_directory_string(string_view("AZ")).compare("az"), 0);
}

TEST(CryptoInternalTest, NamePrefixAndCrlReasonBoundaries) {
    vector<byte_vector> attributes;
    attributes.push_back(make_name_attribute(inner::OID_CN, sizeof(inner::OID_CN), 0x13, text_bytes("Alice")));
    vector<byte_vector> rdns;
    rdns.push_back(make_set(attributes));
    const byte_vector name = make_sequence(rdns);
    EXPECT_TRUE(inner::distinguished_name_prefix_matches(view_of(name), view_of(name)));
    vector<byte_vector> longer_rdns = rdns;
    longer_rdns.push_back(make_set(attributes));
    EXPECT_FALSE(inner::distinguished_name_prefix_matches(view_of(name), view_of(make_sequence(longer_rdns))));

    vector<distribution_point_name> points;
    bool missing = false;
    bool duplicate = false;
    bool unsupported = false;
    const byte_t reason_seven[] = {0x07};
    const byte_vector reasons_seven_dp = make_sequence({make_tlv(0x81, const_byte_view(reason_seven))});
    EXPECT_TRUE(inner::parse_crl_distribution_points(view_of(make_sequence({reasons_seven_dp})), points, missing,
                                                     duplicate, unsupported));
    EXPECT_TRUE(missing);
    const byte_t reason_eight[] = {0x08};
    const byte_vector reasons_eight_dp = make_sequence({make_tlv(0x81, const_byte_view(reason_eight))});
    EXPECT_FALSE(inner::parse_crl_distribution_points(view_of(make_sequence({reasons_eight_dp})), points, missing,
                                                      duplicate, unsupported));
}

TEST(CryptoInternalTest, DecimalTimeAndPssBoundaries) {
    int32_t value = 0;
    const byte_t exact_digits[] = {'1', '2', '3'};
    EXPECT_TRUE(inner::read_decimal(const_byte_view(exact_digits), 0, 3, value));
    EXPECT_EQ(value, 123);
    const byte_t nine[] = {'9'};
    EXPECT_TRUE(inner::read_decimal(const_byte_view(nine), 0, 1, value));
    EXPECT_EQ(value, 9);
    const byte_t too_short[] = {'1', '2'};
    EXPECT_FALSE(inner::read_decimal(const_byte_view(too_short), 0, 3, value));

    const optional<system_clock::time_point> year_49 =
            inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("491231235959Z")));
    const optional<system_clock::time_point> year_50 =
            inner::parse_time(make_element(asn1_tag::utc_time, text_bytes("500101000000Z")));
    ASSERT_TRUE(year_49.has_value());
    ASSERT_TRUE(year_50.has_value());
    EXPECT_GT(system_clock::to_seconds(*year_49).count(), system_clock::to_seconds(*year_50).count());
    EXPECT_LT(system_clock::to_seconds(*year_50).count(), 0);

    const byte_t salt_max[] = {0x00, 0xFF, 0xFF};
    const byte_t salt_over[] = {0x01, 0x00, 0x00};
    const byte_vector salt_max_field = make_tlv(0xA2, view_of(make_tlv(0x02, const_byte_view(salt_max))));
    const byte_vector salt_over_field = make_tlv(0xA2, view_of(make_tlv(0x02, const_byte_view(salt_over))));
    inner::signature_parameters result;
    EXPECT_TRUE(inner::parse_pss_parameters(first_element(make_sequence({salt_max_field})), result));
    EXPECT_TRUE(result.salt_present);
    EXPECT_EQ(result.salt_length, 0xFFFFU);
    EXPECT_FALSE(inner::parse_pss_parameters(first_element(make_sequence({salt_over_field})), result));
}

TEST(CryptoInternalTest, CtArithmeticLimbBoundaries) {
    uint32_t value[2] = {0x11111111U, 0x22222222U};
    const byte_t bytes[] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE};
    inner::ct_from_bytes(value, 1, bytes, sizeof(bytes));
    EXPECT_EQ(value[0], 0xBBCCDDEEU);
    EXPECT_EQ(value[1], 0x22222222U);

    const uint32_t source[2] = {0x11223344U, 0xAABBCCDD};
    byte_t output[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x5A};
    inner::ct_to_bytes(output, 5, source, 1);
    EXPECT_EQ(output[0], 0x00);
    EXPECT_EQ(output[1], 0x11);
    EXPECT_EQ(output[2], 0x22);
    EXPECT_EQ(output[3], 0x33);
    EXPECT_EQ(output[4], 0x44);
    EXPECT_EQ(output[5], 0x5A);
}

TEST(DerReaderTest, LengthEnterAndNestingBoundaries) {
    byte_vector indefinite(130, 0x00);
    indefinite[0] = 0x04;
    indefinite[1] = 0x80;
    der_reader indefinite_reader(indefinite.view());
    asn1_element element{};
    EXPECT_FALSE(indefinite_reader.next(element));

    const byte_t begin_data[] = {0x05, 0x00};
    der_reader begin_reader{const_byte_view(begin_data)};
    const asn1_element at_begin = make_element(asn1_tag::sequence, const_byte_view(begin_data), true);
    EXPECT_TRUE(begin_reader.enter(at_begin));
    EXPECT_TRUE(begin_reader.leave());

    const byte_t tag_only[] = {0x02};
    const byte_t eight_length_octets[] = {0x04, 0x88, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const byte_t length_octets_to_end[] = {0x04, 0x82, 0x01};
    der_reader tag_reader{const_byte_view(tag_only)};
    EXPECT_FALSE(tag_reader.next(element));
    der_reader eight_reader{const_byte_view(eight_length_octets)};
    EXPECT_FALSE(eight_reader.next(element));
    der_reader end_reader{const_byte_view(length_octets_to_end)};
    EXPECT_FALSE(end_reader.next(element));

    static byte_t max_buffer[16u * 1024u * 1024u + 7u] = {};
    const size_t max_content = 16u * 1024u * 1024u;
    max_buffer[0] = 0x04;
    max_buffer[1] = 0x84;
    max_buffer[2] = 0x01;
    max_buffer[3] = 0x00;
    max_buffer[4] = 0x00;
    max_buffer[5] = 0x00;
    der_reader max_reader{const_byte_view(max_buffer, max_content + 6)};
    asn1_element max_element{};
    EXPECT_TRUE(max_reader.next(max_element));
    EXPECT_EQ(max_element.value.size(), max_content);
    max_buffer[5] = 0x01;
    der_reader over_reader{const_byte_view(max_buffer, max_content + 7)};
    EXPECT_FALSE(over_reader.next(max_element));

    der_writer nested_writer;
    for (size_t i = 0; i < 65; ++i) {
        nested_writer.begin_sequence();
    }
    for (size_t i = 0; i < 65; ++i) {
        nested_writer.end_sequence();
    }
    const byte_vector nested = nested_writer.finish();
    der_reader nested_reader(nested.view());
    size_t entered = 0;
    while (nested_reader.next(element)) {
        if (!nested_reader.enter(element)) {
            break;
        }
        ++entered;
    }
    EXPECT_EQ(entered, 64u);
}

TEST(DerWriterTest, LengthAndBitStringBoundaries) {
    byte_vector payload(128, 0xA5);
    der_writer length_writer;
    length_writer.write_octet_string(payload.view());
    const byte_vector encoded = length_writer.finish();
    ASSERT_EQ(encoded.size(), 131u);
    EXPECT_EQ(encoded[1], 0x81);
    EXPECT_EQ(encoded[2], 0x80);

    const byte_t bit[] = {0xDE};
    der_writer bit_writer;
    bit_writer.write_bit_string(const_byte_view(bit), 7);
    const byte_vector bit_encoded = bit_writer.finish();
    const byte_t expected[] = {0x03, 0x02, 0x07, 0xDE};
    expect_bytes(bit_encoded, expected, sizeof(expected));
}

TEST(OidTest, FirstArcAndSubidentifierBoundaries) {
    const byte_t arc_eighty[] = {0x50};
    const optional<oid> eighty = oid::parse(const_byte_view(arc_eighty));
    ASSERT_TRUE(eighty.has_value());
    EXPECT_EQ(eighty->to_string(), "2.0");

    const byte_t guard_boundary[] = {0x81, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
    const optional<oid> guarded = oid::parse(const_byte_view(guard_boundary));
    ASSERT_TRUE(guarded.has_value());
    EXPECT_EQ(guarded->encoded().size(), sizeof(guard_boundary));
}
