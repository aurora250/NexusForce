#include <NeForce/core/crypto/asn1.hpp>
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
