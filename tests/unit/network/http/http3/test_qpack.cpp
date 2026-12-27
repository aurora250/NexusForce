#include <NeForce/network/http/http3/qpack.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::bytes;
using neforce::test::concat;
using neforce::test::text_bytes;
using namespace neforce::http;

namespace {
    void append_text(byte_vector& output, string_view text) {
        for (size_t i = 0; i < text.size(); ++i) {
            output.push_back(static_cast<byte_t>(text[i]));
        }
    }

    qpack_field make_field(const char* name, const char* value, bool never_index = false) {
        qpack_field field;
        field.name = name;
        field.value = value;
        field.never_index = never_index;
        return field;
    }

    byte_vector encoder_insert(string_view name, string_view value) {
        byte_vector output;
        qpack_encode_integer(name.size(), 5, 0x40, output);
        append_text(output, name);
        qpack_encode_integer(value.size(), 7, 0x00, output);
        append_text(output, value);
        return output;
    }

    byte_vector encoder_set_capacity(uint64_t capacity) {
        byte_vector output;
        qpack_encode_integer(capacity, 5, 0x20, output);
        return output;
    }

    void expect_field(const qpack_field& field, string_view name, string_view value) {
        EXPECT_EQ(field.name.compare(name), 0);
        EXPECT_EQ(field.value.compare(value), 0);
    }
} // namespace


TEST(qpack_standard, static_table_matches_rfc9204_appendix_a) {
    const auto& table = qpack_static_entry::static_table();
    ASSERT_EQ(table.size(), 99U);

    EXPECT_EQ(table[0].name.compare(":authority"), 0);
    EXPECT_EQ(table[0].value.size(), 0U);
    EXPECT_EQ(table[1].name.compare(":path"), 0);
    EXPECT_EQ(table[1].value.compare("/"), 0);
    EXPECT_EQ(table[4].name.compare("content-length"), 0);
    EXPECT_EQ(table[4].value.compare("0"), 0);
    EXPECT_EQ(table[17].name.compare(":method"), 0);
    EXPECT_EQ(table[17].value.compare("GET"), 0);
    EXPECT_EQ(table[25].value.compare("200"), 0);
    EXPECT_EQ(table[29].value.compare("*/*"), 0);
    EXPECT_EQ(table[41].value.compare("public, max-age=31536000"), 0);
    EXPECT_EQ(table[58].value.compare("max-age=31536000; includesubdomains; preload"), 0);
    EXPECT_EQ(table[73].value.compare("FALSE"), 0);
    EXPECT_EQ(table[74].value.compare("TRUE"), 0);
    EXPECT_EQ(table[85].value.compare("script-src 'none'; object-src 'none'; base-uri 'none'"), 0);
    EXPECT_EQ(table[98].value.compare("sameorigin"), 0);

    EXPECT_EQ(qpack_static_entry::static_find(":method", "GET"), 17);
    EXPECT_EQ(qpack_static_entry::static_find("content-type", "application/json"), 46);
    EXPECT_EQ(qpack_static_entry::static_find("x-frame-options", "sameorigin"), 98);
    EXPECT_EQ(qpack_static_entry::static_find("x-frame-options", "missing"), -1);
    EXPECT_EQ(qpack_static_entry::static_find_name("content-type"), 44);
    EXPECT_EQ(qpack_static_entry::static_find_name("x-not-exist"), -1);
}

TEST(qpack_standard, prefixed_integer_roundtrip) {
    const uint64_t values[] = {0,
                               1,
                               30,
                               31,
                               32,
                               62,
                               63,
                               64,
                               127,
                               128,
                               255,
                               256,
                               65535,
                               65536,
                               (1ULL << 32) - 1,
                               (1ULL << 32),
                               (1ULL << 62) - 1};
    const uint8_t prefix_bits[] = {3, 5, 6, 7, 8};

    for (const auto bits: prefix_bits) {
        for (const auto value: values) {
            byte_vector encoded;
            qpack_encode_integer(value, bits, 0x00, encoded);
            ASSERT_FALSE(encoded.empty());

            byte_reader cursor(encoded.data(), encoded.size());
            uint64_t decoded = 0;
            qpack_error error = qpack_error::none;
            ASSERT_TRUE(qpack_decode_integer(cursor, bits, decoded, error));
            EXPECT_EQ(error, qpack_error::none);
            EXPECT_EQ(decoded, value);
            EXPECT_EQ(cursor.position(), encoded.size());
        }
    }

    byte_vector encoded;
    qpack_encode_integer(10, 5, 0x20, encoded);
    ASSERT_EQ(encoded.size(), 1U);
    EXPECT_EQ(encoded[0], 0x2A);

    encoded.clear();
    qpack_encode_integer(0, 8, 0x00, encoded);
    ASSERT_EQ(encoded.size(), 1U);
    EXPECT_EQ(encoded[0], 0x00);
}

TEST(qpack_standard, prefixed_integer_rejects_overflow_and_truncation) {
    byte_vector overflow = bytes({0x1F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF});
    byte_reader overflow_cursor(overflow.data(), overflow.size());
    uint64_t value = 0;
    qpack_error error = qpack_error::none;
    EXPECT_FALSE(qpack_decode_integer(overflow_cursor, 5, value, error));
    EXPECT_EQ(error, qpack_error::integer_overflow);

    byte_vector truncated = bytes({0x1F, 0x80});
    byte_reader truncated_cursor(truncated.data(), truncated.size());
    error = qpack_error::none;
    EXPECT_FALSE(qpack_decode_integer(truncated_cursor, 5, value, error));
    EXPECT_EQ(error, qpack_error::truncated);
}

TEST(qpack_standard, static_and_literal_field_section_roundtrip) {
    qpack_encoder encoder(0_B, 0);
    const vector<qpack_field> fields = {
            make_field(":method", "GET"),
            make_field(":path", "/"),
            make_field("content-type", "application/json"),
            make_field("x-test", "value"),
    };

    const auto encoded = encoder.encode(fields, 0);
    EXPECT_TRUE(encoded.encoder_stream.empty());
    ASSERT_GE(encoded.field_section.size(), 2U);
    EXPECT_EQ(encoded.field_section[0], 0x00);
    EXPECT_EQ(encoded.field_section[1], 0x00);
    EXPECT_EQ(encoded.field_section[2], 0xD1);
    EXPECT_EQ(encoded.field_section[3], 0xC1);
    EXPECT_EQ(encoded.field_section[4], 0xEE);

    qpack_decoder decoder(0_B, 0);
    qpack_error error = qpack_error::none;
    vector<qpack_field> decoded;
    ASSERT_TRUE(decoder.decode_field_section(0, encoded.field_section.data(), encoded.field_section.size(), decoded,
                                             error));
    ASSERT_EQ(decoded.size(), fields.size());
    expect_field(decoded[0], ":method", "GET");
    expect_field(decoded[1], ":path", "/");
    expect_field(decoded[2], "content-type", "application/json");
    expect_field(decoded[3], "x-test", "value");
    EXPECT_TRUE(decoder.take_decoder_output().empty());
}

TEST(qpack_standard, never_indexed_literal_preserves_n_bit) {
    qpack_encoder encoder(0_B, 0);
    const vector<qpack_field> fields = {make_field("authorization", "secret", true)};
    const auto encoded = encoder.encode(fields, 0);
    ASSERT_GE(encoded.field_section.size(), 3U);
    EXPECT_EQ(encoded.field_section[2] & 0x80, 0x00);
    EXPECT_EQ(encoded.field_section[2] & 0x20, 0x20);

    qpack_decoder decoder(0_B, 0);
    qpack_error error = qpack_error::none;
    vector<qpack_field> decoded;
    ASSERT_TRUE(decoder.decode_field_section(0, encoded.field_section.data(), encoded.field_section.size(), decoded,
                                             error));
    ASSERT_EQ(decoded.size(), 1U);
    expect_field(decoded[0], "authorization", "secret");
    EXPECT_TRUE(decoded[0].never_index);
}

TEST(qpack_standard, rfc9204_b1_literal_with_name_reference) {
    const byte_vector section =
            bytes({0x00, 0x00, 0x51, 0x0B, 0x2F, 0x69, 0x6E, 0x64, 0x65, 0x78, 0x2E, 0x68, 0x74, 0x6D, 0x6C});
    qpack_decoder decoder(0_B, 0);
    qpack_error error = qpack_error::none;
    vector<qpack_field> decoded;
    ASSERT_TRUE(decoder.decode_field_section(0, section.data(), section.size(), decoded, error));
    ASSERT_EQ(decoded.size(), 1U);
    expect_field(decoded[0], ":path", "/index.html");
}

TEST(qpack_standard, rfc9204_b2_dynamic_table_and_section_acknowledgment) {
    const byte_vector encoder_stream =
            concat(concat(concat(concat(bytes({0x3F, 0xBD, 0x01}), bytes({0xC0, 0x0F})), text_bytes("www.example.com")),
                          bytes({0xC1, 0x0C})),
                   text_bytes("/sample/path"));

    qpack_decoder decoder(220_B, 16);
    qpack_error error = qpack_error::none;
    ASSERT_TRUE(decoder.feed_encoder_stream(encoder_stream.data(), encoder_stream.size(), error));
    EXPECT_EQ(error, qpack_error::none);
    EXPECT_EQ(decoder.table_capacity(), 220_B);
    EXPECT_EQ(decoder.insert_count(), 2U);
    EXPECT_EQ(decoder.table_size(), 2U);
    EXPECT_EQ(decoder.table_bytes(), 106_B);

    const byte_vector section = bytes({0x03, 0x81, 0x10, 0x11});
    vector<qpack_field> decoded;
    ASSERT_TRUE(decoder.decode_field_section(4, section.data(), section.size(), decoded, error));
    ASSERT_EQ(decoded.size(), 2U);
    expect_field(decoded[0], ":authority", "www.example.com");
    expect_field(decoded[1], ":path", "/sample/path");
    EXPECT_EQ(decoder.known_received_count(), 2U);

    const auto output = decoder.take_decoder_output();
    ASSERT_EQ(output.size(), 1U);
    EXPECT_EQ(output[0], 0x84);

    decoder.cancel_stream(4);
    EXPECT_TRUE(decoder.take_decoder_output().empty());
}

TEST(qpack_standard, rfc9204_b3_b4_b5_duplicate_cancel_and_eviction) {
    byte_vector encoder_stream =
            concat(concat(concat(concat(bytes({0x3F, 0xBD, 0x01}), bytes({0xC0, 0x0F})), text_bytes("www.example.com")),
                          bytes({0xC1, 0x0C})),
                   text_bytes("/sample/path"));
    encoder_stream = concat(encoder_stream, bytes({0x4A}));
    encoder_stream = concat(encoder_stream, text_bytes("custom-key"));
    encoder_stream = concat(encoder_stream, bytes({0x0C}));
    encoder_stream = concat(encoder_stream, text_bytes("custom-value"));
    encoder_stream = concat(encoder_stream, bytes({0x02}));

    qpack_decoder decoder(220_B, 16);
    qpack_error error = qpack_error::none;
    ASSERT_TRUE(decoder.feed_encoder_stream(encoder_stream.data(), encoder_stream.size(), error));
    EXPECT_EQ(decoder.insert_count(), 4U);
    EXPECT_EQ(decoder.table_size(), 4U);

    const byte_vector section = bytes({0x05, 0x00, 0x80, 0xC1, 0x81});
    vector<qpack_field> decoded;
    ASSERT_TRUE(decoder.decode_field_section(8, section.data(), section.size(), decoded, error));
    ASSERT_EQ(decoded.size(), 3U);
    expect_field(decoded[0], ":authority", "www.example.com");
    expect_field(decoded[1], ":path", "/");
    expect_field(decoded[2], "custom-key", "custom-value");

    const auto output = decoder.take_decoder_output();
    ASSERT_EQ(output.size(), 1U);
    EXPECT_EQ(output[0], 0x88);
    const auto cancellation = decoder.cancel_stream(8);
    ASSERT_EQ(cancellation.size(), 1U);
    EXPECT_EQ(cancellation[0], 0x48);

    const byte_vector insert = concat(bytes({0x81, 0x0D}), text_bytes("custom-value2"));
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
    EXPECT_EQ(decoder.insert_count(), 5U);
    EXPECT_EQ(decoder.table_size(), 4U);
    EXPECT_EQ(decoder.table_bytes(), 215_B);
}

TEST(qpack_standard, encoder_emits_rfc9204_instruction_vectors) {
    qpack_encoder encoder(220_B, 16);
    encoder.set_huffman_enabled(false);
    qpack_error error = qpack_error::none;

    EXPECT_TRUE(encoder.set_dynamic_table_capacity(220_B).equal_to(bytes({0x3F, 0xBD, 0x01})));

    auto instruction = encoder.insert_with_static_name(0, "www.example.com");
    ASSERT_EQ(instruction.size(), 17U);
    EXPECT_EQ(instruction[0], 0xC0);
    EXPECT_EQ(instruction[1], 0x0F);

    instruction = encoder.insert_with_static_name(1, "/sample/path");
    ASSERT_EQ(instruction.size(), 14U);
    EXPECT_EQ(instruction[0], 0xC1);
    EXPECT_EQ(instruction[1], 0x0C);

    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x02}).data(), 1, error));
    EXPECT_EQ(encoder.known_received_count(), 2U);

    instruction = encoder.insert("custom-key", "custom-value");
    ASSERT_EQ(instruction.size(), 24U);
    EXPECT_EQ(instruction[0], 0x4A);
    EXPECT_EQ(instruction[10], 'y');
    EXPECT_EQ(instruction[11], 0x0C);
    EXPECT_EQ(instruction[12], 'c');

    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x01}).data(), 1, error));
    EXPECT_EQ(encoder.known_received_count(), 3U);

    EXPECT_TRUE(encoder.duplicate(2).equal_to(bytes({0x02})));
    EXPECT_EQ(encoder.insert_count(), 4U);

    instruction = encoder.insert_with_dynamic_name(1, "custom-value2");
    ASSERT_EQ(instruction.size(), 15U);
    EXPECT_EQ(instruction[0], 0x81);
    EXPECT_EQ(instruction[1], 0x0D);
    EXPECT_EQ(encoder.insert_count(), 5U);
    EXPECT_EQ(encoder.table_size(), 4U);
    EXPECT_EQ(encoder.table_bytes(), 215_B);
}

TEST(qpack_standard, encoder_and_decoder_roundtrip_multiple_dynamic_fields) {
    qpack_encoder encoder(4_KB, 16);
    qpack_error error = qpack_error::none;
    const auto capacity = encoder.set_dynamic_table_capacity(4_KB);

    const vector<qpack_field> fields = {
            make_field("x-a", "1"),
            make_field("x-b", "2"),
            make_field("x-a", "1"),
            make_field(":method", "POST"),
    };
    const auto encoded = encoder.encode(fields, 12);
    EXPECT_FALSE(encoded.encoder_stream.empty());

    qpack_decoder decoder(4_KB, 16);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    ASSERT_TRUE(decoder.feed_encoder_stream(encoded.encoder_stream.data(), encoded.encoder_stream.size(), error))
            << "error=" << static_cast<int>(error);
    vector<qpack_field> decoded;
    ASSERT_TRUE(decoder.decode_field_section(12, encoded.field_section.data(), encoded.field_section.size(), decoded,
                                             error));
    ASSERT_EQ(decoded.size(), fields.size());
    for (size_t i = 0; i < fields.size(); ++i) {
        expect_field(decoded[i], string_view(fields[i].name.data(), fields[i].name.size()),
                     string_view(fields[i].value.data(), fields[i].value.size()));
    }
    EXPECT_EQ(decoder.table_size(), 2U);

    const auto output = decoder.take_decoder_output();
    ASSERT_EQ(output.size(), 1U);
    EXPECT_EQ(output[0], 0x8C);
}

TEST(qpack_standard, decoder_blocked_stream_and_limit) {
    const byte_vector blocked_section = bytes({0x02, 0x80, 0x10});
    qpack_decoder decoder(220_B, 1);
    qpack_error error = qpack_error::none;
    vector<qpack_field> decoded;
    const auto capacity = encoder_set_capacity(220);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));

    EXPECT_FALSE(decoder.decode_field_section(4, blocked_section.data(), blocked_section.size(), decoded, error));
    EXPECT_EQ(error, qpack_error::blocked);
    EXPECT_EQ(decoder.blocked_stream_count(), 1U);
    EXPECT_TRUE(decoder.is_stream_blocked(4));

    error = qpack_error::none;
    EXPECT_FALSE(decoder.decode_field_section(8, blocked_section.data(), blocked_section.size(), decoded, error));
    EXPECT_EQ(error, qpack_error::blocked_stream_limit);
    EXPECT_EQ(decoder.blocked_stream_count(), 1U);

    const byte_vector insert =
            concat(concat(bytes({0x4A}), text_bytes("custom-key")), concat(bytes({0x0C}), text_bytes("custom-value")));
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
    EXPECT_EQ(decoder.insert_count(), 1U);

    error = qpack_error::none;
    ASSERT_TRUE(decoder.decode_field_section(4, blocked_section.data(), blocked_section.size(), decoded, error));
    ASSERT_EQ(decoded.size(), 1U);
    expect_field(decoded[0], "custom-key", "custom-value");
    EXPECT_EQ(decoder.blocked_stream_count(), 0U);
    EXPECT_FALSE(decoder.is_stream_blocked(4));
    EXPECT_EQ(decoder.take_decoder_output().size(), 1U);
}

TEST(qpack_standard, encoder_respects_blocked_stream_limit) {
    qpack_encoder encoder(220_B, 1);
    qpack_error error = qpack_error::none;
    encoder.set_dynamic_table_capacity(220_B);
    const auto insert = encoder.insert("custom-key", "custom-value");
    (void) insert;

    const vector<qpack_field> fields = {make_field("custom-key", "custom-value")};
    const auto blocking = encoder.encode(fields, 4);
    ASSERT_GE(blocking.field_section.size(), 3U);
    EXPECT_EQ(blocking.field_section[0], 0x02);
    EXPECT_EQ(blocking.field_section[1], 0x00);
    EXPECT_EQ(blocking.field_section[2], 0x80);
    EXPECT_EQ(encoder.blocked_stream_count(), 1U);

    const auto non_blocking = encoder.encode(fields, 8);
    ASSERT_GE(non_blocking.field_section.size(), 2U);
    EXPECT_EQ(non_blocking.field_section[0], 0x00);
    EXPECT_EQ(non_blocking.field_section[1], 0x00);
    EXPECT_TRUE(non_blocking.encoder_stream.empty());
    EXPECT_EQ(encoder.blocked_stream_count(), 1U);

    qpack_decoder decoder(220_B, 16);
    vector<qpack_field> decoded;
    ASSERT_TRUE(decoder.decode_field_section(8, non_blocking.field_section.data(), non_blocking.field_section.size(),
                                             decoded, error));
    ASSERT_EQ(decoded.size(), 1U);
    expect_field(decoded[0], "custom-key", "custom-value");
    EXPECT_EQ(decoder.insert_count(), 0U);

    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x84}).data(), 1, error));
    EXPECT_EQ(encoder.known_received_count(), 1U);
    EXPECT_EQ(encoder.blocked_stream_count(), 0U);
    EXPECT_EQ(encoder.outstanding_sections(4), 0U);
}

TEST(qpack_standard, encoder_decoder_instruction_state_machine) {
    qpack_encoder encoder(220_B, 16);
    qpack_error error = qpack_error::none;
    encoder.set_dynamic_table_capacity(220_B);
    encoder.insert("a", "1");
    encoder.encode({make_field("a", "1")}, 4);
    ASSERT_EQ(encoder.outstanding_sections(4), 1U);

    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x84}).data(), 1, error));
    EXPECT_EQ(encoder.known_received_count(), 1U);
    EXPECT_EQ(encoder.outstanding_sections(4), 0U);

    EXPECT_FALSE(encoder.feed_decoder_stream(bytes({0x84}).data(), 1, error));
    EXPECT_EQ(error, qpack_error::invalid_decoder_instruction);

    error = qpack_error::none;
    EXPECT_FALSE(encoder.feed_decoder_stream(bytes({0x00}).data(), 1, error));
    EXPECT_EQ(error, qpack_error::invalid_insert_count_increment);

    error = qpack_error::none;
    EXPECT_FALSE(encoder.feed_decoder_stream(bytes({0x05}).data(), 1, error));
    EXPECT_EQ(error, qpack_error::invalid_insert_count_increment);

    encoder.insert("b", "2");
    encoder.encode({make_field("b", "2")}, 8);
    ASSERT_EQ(encoder.outstanding_sections(8), 1U);
    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x48}).data(), 1, error));
    EXPECT_EQ(encoder.outstanding_sections(8), 0U);
}

TEST(qpack_standard, encoder_buffers_partial_decoder_instruction) {
    qpack_encoder encoder(220_B, 16);
    qpack_error error = qpack_error::none;
    encoder.set_dynamic_table_capacity(220_B);
    encoder.insert("x", "y");
    encoder.encode({make_field("x", "y")}, 128);
    ASSERT_EQ(encoder.outstanding_sections(128), 1U);

    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0xFF}).data(), 1, error));
    EXPECT_EQ(encoder.buffered_decoder_bytes(), 1U);
    EXPECT_EQ(encoder.known_received_count(), 0U);
    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x01}).data(), 1, error));
    EXPECT_EQ(encoder.buffered_decoder_bytes(), 0U);
    EXPECT_EQ(encoder.known_received_count(), 1U);
    EXPECT_EQ(encoder.outstanding_sections(128), 0U);
}

TEST(qpack_standard, decoder_generates_insert_count_increment) {
    qpack_decoder decoder(220_B, 16);
    qpack_error error = qpack_error::none;
    const auto capacity = encoder_set_capacity(220);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));

    auto insert = encoder_insert("a", "1");
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
    insert = encoder_insert("b", "2");
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
    EXPECT_EQ(decoder.insert_count(), 2U);
    EXPECT_EQ(decoder.known_received_count(), 0U);

    auto increment = decoder.insert_count_increment();
    ASSERT_EQ(increment.size(), 1U);
    EXPECT_EQ(increment[0], 0x02);
    EXPECT_EQ(decoder.known_received_count(), 2U);
    EXPECT_TRUE(decoder.insert_count_increment().empty());
}

TEST(qpack_standard, decoder_rejects_invalid_field_references) {
    {
        qpack_decoder decoder(0_B, 0);
        const byte_vector section = bytes({0x00, 0x00, 0xFF, 0x24});
        qpack_error error = qpack_error::none;
        vector<qpack_field> decoded;
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), decoded, error));
        EXPECT_EQ(error, qpack_error::invalid_static_index);
    }

    {
        qpack_decoder decoder(0_B, 0);
        const byte_vector section = bytes({0x00, 0x00, 0x80});
        qpack_error error = qpack_error::none;
        vector<qpack_field> decoded;
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), decoded, error));
        EXPECT_EQ(error, qpack_error::invalid_dynamic_index);
    }

    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        const auto capacity = encoder_set_capacity(220);
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
        auto insert = encoder_insert("a", "1");
        ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));

        const byte_vector section = bytes({0x02, 0x80});
        vector<qpack_field> decoded;
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), decoded, error));
        EXPECT_EQ(error, qpack_error::invalid_required_insert_count);
    }

    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        const auto capacity = encoder_set_capacity(220);
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
        auto insert = encoder_insert("a", "1");
        ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
        insert = encoder_insert("b", "2");
        ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));

        const byte_vector section = bytes({0x02, 0x00, 0x11});
        vector<qpack_field> decoded;
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), decoded, error));
        EXPECT_EQ(error, qpack_error::invalid_dynamic_index);
    }
}

TEST(qpack_standard, decoder_rejects_evicted_dynamic_entry) {
    qpack_decoder decoder(220_B, 16);
    qpack_error error = qpack_error::none;
    const auto capacity = encoder_set_capacity(220);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    auto insert = encoder_insert("a", "1");
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));

    const auto clear = encoder_set_capacity(0);
    ASSERT_TRUE(decoder.feed_encoder_stream(clear.data(), clear.size(), error));
    EXPECT_EQ(decoder.table_size(), 0U);
    EXPECT_EQ(decoder.insert_count(), 1U);

    const byte_vector section = bytes({0x02, 0x00, 0x80});
    vector<qpack_field> decoded;
    EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), decoded, error));
    EXPECT_EQ(error, qpack_error::invalid_dynamic_index);
}

TEST(qpack_standard, decoder_enforces_capacity_and_entry_size) {
    {
        qpack_decoder decoder(64_B, 0);
        const auto capacity = encoder_set_capacity(65);
        qpack_error error = qpack_error::none;
        EXPECT_FALSE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
        EXPECT_EQ(error, qpack_error::capacity_exceeded);
    }

    {
        qpack_decoder decoder(220_B, 0);
        qpack_error error = qpack_error::none;
        const auto capacity = encoder_set_capacity(64);
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));

        const string long_name(40, 'a');
        const auto insert = encoder_insert(string_view(long_name.data(), long_name.size()), "");
        EXPECT_FALSE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
        EXPECT_EQ(error, qpack_error::entry_too_large);
    }

    {
        qpack_decoder decoder(128_B, 0);
        qpack_error error = qpack_error::none;
        const auto capacity = encoder_set_capacity(128);
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));

        for (const char* name: {"a", "b", "c"}) {
            const auto insert = encoder_insert(name, "123");
            ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
        }
        EXPECT_EQ(decoder.table_size(), 3U);
        EXPECT_EQ(decoder.table_bytes(), 108_B);

        const auto insert = encoder_insert("d", "4");
        ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
        EXPECT_EQ(decoder.insert_count(), 4U);
        EXPECT_EQ(decoder.table_size(), 3U);
        EXPECT_EQ(decoder.table_bytes(), 106_B);
    }
}

TEST(qpack_standard, encoder_enforces_capacity_and_evictability) {
    {
        qpack_encoder encoder(64_B, 0);
        EXPECT_THROW(encoder.set_dynamic_table_capacity(65_B), qpack_exception);
        EXPECT_THROW(encoder.insert("a", "1"), qpack_exception);
    }

    {
        qpack_encoder encoder(220_B, 16);
        encoder.set_dynamic_table_capacity(220_B);
        encoder.insert("a", "1");
        EXPECT_THROW(encoder.set_dynamic_table_capacity(0_B), qpack_exception);
    }
}

TEST(qpack_standard, decoder_huffman_string_literal) {
    const byte_vector section =
            bytes({0x00, 0x00, 0x50, 0x8C, 0xF1, 0xE3, 0xC2, 0xE5, 0xF2, 0x3A, 0x6B, 0xA0, 0xAB, 0x90, 0xF4, 0xFF});
    qpack_decoder decoder(0_B, 0);
    qpack_error error = qpack_error::none;
    vector<qpack_field> decoded;
    ASSERT_TRUE(decoder.decode_field_section(0, section.data(), section.size(), decoded, error));
    ASSERT_EQ(decoded.size(), 1U);
    expect_field(decoded[0], ":authority", "www.example.com");

    const byte_vector invalid_padding = bytes({0x00, 0x00, 0x50, 0x81, 0x00});
    decoded.clear();
    EXPECT_FALSE(decoder.decode_field_section(0, invalid_padding.data(), invalid_padding.size(), decoded, error));
    EXPECT_EQ(error, qpack_error::huffman_padding);
}

TEST(qpack_standard, encoder_stream_buffers_partial_instruction) {
    qpack_decoder decoder(220_B, 16);
    qpack_error error = qpack_error::none;
    const auto capacity = encoder_set_capacity(220);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));

    auto insert = encoder_insert("partial", "value");
    ASSERT_GE(insert.size(), 4U);
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), 2, error));
    EXPECT_EQ(decoder.buffered_encoder_bytes(), 2U);
    EXPECT_EQ(decoder.insert_count(), 0U);
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data() + 2, insert.size() - 2, error));
    EXPECT_EQ(decoder.buffered_encoder_bytes(), 0U);
    EXPECT_EQ(decoder.insert_count(), 1U);
}

TEST(qpack_standard, huffman_encoder_roundtrip_and_shrinks) {
    qpack_encoder encoder(0_B, 0);
    qpack_decoder decoder(0_B, 0);
    encoder.set_huffman_enabled(true);

    const string long_value(128, 'a');
    const auto encoded = encoder.encode({{":method", "GET"}, {"x-long", long_value}}, 0);
    EXPECT_LT(encoded.field_section.size(), long_value.size());

    vector<qpack_field> fields;
    qpack_error error = qpack_error::none;
    ASSERT_TRUE(
            decoder.decode_field_section(0, encoded.field_section.data(), encoded.field_section.size(), fields, error));
    ASSERT_EQ(fields.size(), 2u);
    EXPECT_EQ(fields[1].name, "x-long");
    EXPECT_EQ(fields[1].value, long_value);
}

TEST(qpack_standard, rejects_encoded_required_insert_count_one_without_inserts) {
    {
        qpack_decoder decoder(0_B, 0);
        qpack_error error = qpack_error::none;
        vector<qpack_field> fields;
        const byte_vector section = bytes({0x01, 0x00});
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
        EXPECT_EQ(error, qpack_error::invalid_required_insert_count);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        vector<qpack_field> fields;
        const byte_vector section = bytes({0x01, 0x00});
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
        EXPECT_EQ(error, qpack_error::invalid_required_insert_count);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        vector<qpack_field> fields;
        const byte_vector section = bytes({0x00, 0x00});
        EXPECT_TRUE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
        EXPECT_TRUE(fields.empty());
    }
}

TEST(qpack_standard, integer_error_paths) {
    byte_vector out;
    EXPECT_THROW(qpack_encode_integer(0, 0, 0, out), qpack_exception);
    EXPECT_THROW(qpack_encode_integer(0, 9, 0, out), qpack_exception);
    const byte_t empty[] = {0};
    byte_reader none_cursor(empty, 0);
    uint64_t value = 0;
    qpack_error error = qpack_error::none;
    EXPECT_FALSE(qpack_decode_integer(none_cursor, 4, value, error));
    EXPECT_EQ(error, qpack_error::truncated);
    byte_reader bad_prefix_cursor(empty, 0);
    EXPECT_FALSE(qpack_decode_integer(bad_prefix_cursor, 0, value, error));
    EXPECT_EQ(error, qpack_error::integer_overflow);
    const byte_t huge[] = {0x1f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f};
    byte_reader huge_cursor(huge, sizeof(huge));
    error = qpack_error::none;
    EXPECT_FALSE(qpack_decode_integer(huge_cursor, 5, value, error));
    EXPECT_EQ(error, qpack_error::integer_overflow);
}

TEST(qpack_standard, encoder_capacity_and_index_errors) {
    qpack_encoder empty_encoder(byte_size(0), 0);
    EXPECT_TRUE(empty_encoder.set_dynamic_table_capacity(byte_size(0)).empty());
    EXPECT_THROW(empty_encoder.set_dynamic_table_capacity(byte_size(1)), qpack_exception);
    EXPECT_THROW(empty_encoder.insert("a", "b"), qpack_exception);
    EXPECT_THROW(empty_encoder.insert_with_static_name(99, "v"), qpack_exception);
    EXPECT_THROW(empty_encoder.insert_with_dynamic_name(0, "v"), qpack_exception);
    EXPECT_THROW(empty_encoder.duplicate(0), qpack_exception);
    EXPECT_FALSE(empty_encoder.can_insert(1, 1));

    qpack_encoder small(byte_size(64), 0);
    EXPECT_THROW(small.insert_with_static_name(0, "value-too-large-for-table"), qpack_exception);
    EXPECT_THROW(small.insert_with_dynamic_name(0, "v"), qpack_exception);
    EXPECT_THROW(small.duplicate(0), qpack_exception);
}

TEST(qpack_standard, encoder_without_blocking_roundtrips_literals) {
    qpack_encoder encoder(byte_size(4096), 0);
    encoder.set_huffman_enabled(false);
    const auto section = encoder.encode({make_field("content-type", "text/plain"), make_field("x-custom", "value")}, 1);
    qpack_decoder decoder;
    qpack_error error = qpack_error::none;
    EXPECT_TRUE(decoder.feed_encoder_stream(section.encoder_stream.data(), section.encoder_stream.size(), error));
    EXPECT_EQ(error, qpack_error::none);
    vector<qpack_field> fields;
    ASSERT_TRUE(
            decoder.decode_field_section(1, section.field_section.data(), section.field_section.size(), fields, error));
    ASSERT_EQ(fields.size(), 2U);
    expect_field(fields[0], "content-type", "text/plain");
    expect_field(fields[1], "x-custom", "value");
    EXPECT_FALSE(fields[0].never_index);

    const auto never_section =
            encoder.encode({make_field(":path", "/", true), make_field("content-type", "application/json", true)}, 2);
    ASSERT_TRUE(decoder.feed_encoder_stream(never_section.encoder_stream.data(), never_section.encoder_stream.size(),
                                            error));
    vector<qpack_field> never_fields;
    ASSERT_TRUE(decoder.decode_field_section(2, never_section.field_section.data(), never_section.field_section.size(),
                                             never_fields, error));
    ASSERT_EQ(never_fields.size(), 2U);
    expect_field(never_fields[0], ":path", "/");
    expect_field(never_fields[1], "content-type", "application/json");
    EXPECT_TRUE(never_fields[0].never_index);
    EXPECT_TRUE(never_fields[1].never_index);
}

TEST(qpack_standard, decoder_instruction_and_field_section_errors) {
    qpack_decoder decoder;
    qpack_error error = qpack_error::none;
    EXPECT_TRUE(decoder.feed_encoder_stream(nullptr, 0, error));
    EXPECT_EQ(error, qpack_error::none);

    byte_vector static_bad;
    qpack_encode_integer(99, 6, 0xC0, static_bad);
    static_bad.push_back(0x00);
    EXPECT_FALSE(decoder.feed_encoder_stream(static_bad.data(), static_bad.size(), error));
    EXPECT_EQ(error, qpack_error::invalid_static_index);
    EXPECT_TRUE(decoder.has_error());
    EXPECT_EQ(decoder.error(), qpack_error::invalid_static_index);
    decoder.reset_error();
    EXPECT_FALSE(decoder.has_error());

    byte_vector dynamic_bad;
    qpack_encode_integer(0, 6, 0x80, dynamic_bad);
    dynamic_bad.push_back(0x00);
    EXPECT_FALSE(decoder.feed_encoder_stream(dynamic_bad.data(), dynamic_bad.size(), error));
    EXPECT_EQ(error, qpack_error::invalid_dynamic_index);

    byte_vector capacity_bad;
    qpack_encode_integer(5000, 5, 0x20, capacity_bad);
    EXPECT_FALSE(decoder.feed_encoder_stream(capacity_bad.data(), capacity_bad.size(), error));
    EXPECT_EQ(error, qpack_error::capacity_exceeded);

    vector<qpack_field> fields;
    EXPECT_FALSE(decoder.decode_field_section(1, nullptr, 1, fields, error));
    EXPECT_EQ(error, qpack_error::truncated);
    const byte_t empty_section[] = {0};
    EXPECT_FALSE(decoder.decode_field_section(1, empty_section, 1, fields, error));
    EXPECT_EQ(error, qpack_error::truncated);

    byte_vector bad_field;
    bad_field.push_back(0);
    bad_field.push_back(0);
    qpack_encode_integer(99, 6, 0xC0, bad_field);
    EXPECT_FALSE(decoder.decode_field_section(1, bad_field.data(), bad_field.size(), fields, error));
    EXPECT_EQ(error, qpack_error::invalid_static_index);
    EXPECT_TRUE(decoder.insert_count_increment().empty());
}

TEST(qpack_standard, encoder_decoder_stream_errors_and_buffering) {
    qpack_encoder encoder;
    qpack_error error = qpack_error::none;
    byte_vector unknown_stream;
    qpack_encode_integer(5, 7, 0x80, unknown_stream);
    EXPECT_FALSE(encoder.feed_decoder_stream(unknown_stream.data(), unknown_stream.size(), error));
    EXPECT_EQ(error, qpack_error::invalid_decoder_instruction);

    byte_vector zero_increment;
    qpack_encode_integer(0, 6, 0x00, zero_increment);
    EXPECT_FALSE(encoder.feed_decoder_stream(zero_increment.data(), zero_increment.size(), error));
    EXPECT_EQ(error, qpack_error::invalid_insert_count_increment);

    byte_vector cancel;
    qpack_encode_integer(7, 6, 0x40, cancel);
    EXPECT_TRUE(encoder.feed_decoder_stream(cancel.data(), cancel.size(), error));
    EXPECT_EQ(error, qpack_error::none);

    const byte_t partial_ack = 0xFF;
    EXPECT_TRUE(encoder.feed_decoder_stream(&partial_ack, 1, error));
    EXPECT_EQ(error, qpack_error::none);
    EXPECT_GT(encoder.buffered_decoder_bytes(), 0U);
    EXPECT_TRUE(encoder.feed_decoder_stream(nullptr, 0, error));
    EXPECT_GT(encoder.buffered_decoder_bytes(), 0U);
}

TEST(qpack_standard, decoder_reports_huffman_eos_for_literal_name) {
    qpack_decoder decoder(0_B, 0);
    qpack_error error = qpack_error::none;
    vector<qpack_field> fields;
    const byte_vector section = bytes({0x00, 0x00, 0x2C, 0xFF, 0xFF, 0xFF, 0xFC});
    EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
    EXPECT_EQ(error, qpack_error::huffman_eos);
}

TEST(qpack_standard, encoder_huffman_setting_is_observable) {
    qpack_encoder encoder;
    EXPECT_TRUE(encoder.huffman_enabled());
    encoder.set_huffman_enabled(false);
    EXPECT_FALSE(encoder.huffman_enabled());
}

TEST(qpack_standard, encoder_evicts_acknowledged_entries_when_capacity_shrinks) {
    qpack_encoder encoder(220_B, 16);
    encoder.set_dynamic_table_capacity(220_B);
    encoder.insert("a", "1");
    const auto section = encoder.encode({make_field("a", "1")}, 4);
    ASSERT_FALSE(section.field_section.empty());

    qpack_error error = qpack_error::none;
    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x84}).data(), 1, error));
    EXPECT_EQ(encoder.known_received_count(), 1U);
    EXPECT_EQ(encoder.outstanding_sections(4), 0U);
    EXPECT_EQ(encoder.table_size(), 1U);

    const auto instruction = encoder.set_dynamic_table_capacity(32_B);
    EXPECT_EQ(encoder.table_size(), 0U);
    EXPECT_EQ(encoder.table_bytes(), 0_B);
    EXPECT_EQ(encoder.table_capacity(), 32_B);
    ASSERT_EQ(instruction.size(), 2U);
    EXPECT_EQ(instruction[0], 0x3F);
    EXPECT_EQ(instruction[1], 0x01);
}

TEST(qpack_standard, encoder_rejects_insert_and_duplicate_when_entry_is_referenced) {
    qpack_encoder encoder(64_B, 16);
    encoder.set_dynamic_table_capacity(64_B);
    encoder.insert("a", "1");
    const auto section = encoder.encode({make_field("a", "1")}, 4);
    ASSERT_FALSE(section.field_section.empty());

    EXPECT_THROW(static_cast<void>(encoder.insert_with_dynamic_name(0, "value-too-large")), qpack_exception);
    EXPECT_THROW(static_cast<void>(encoder.duplicate(0)), qpack_exception);
    EXPECT_EQ(encoder.table_size(), 1U);
    EXPECT_EQ(encoder.insert_count(), 1U);
}

TEST(qpack_standard, encoder_emits_literal_fields_with_static_and_dynamic_names) {
    qpack_encoder encoder(4096_B, 16);
    encoder.set_huffman_enabled(false);
    const auto capacity = encoder.set_dynamic_table_capacity(4096_B);
    const auto seed = encoder.insert("x-dynamic", "1");
    const auto encoded =
            encoder.encode({make_field("content-type", "text/custom", true), make_field("x-dynamic", "2", true)}, 4);
    EXPECT_TRUE(encoded.encoder_stream.empty());

    qpack_decoder decoder(4096_B, 16);
    qpack_error error = qpack_error::none;
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    ASSERT_TRUE(decoder.feed_encoder_stream(seed.data(), seed.size(), error));
    vector<qpack_field> fields;
    ASSERT_TRUE(
            decoder.decode_field_section(4, encoded.field_section.data(), encoded.field_section.size(), fields, error));
    ASSERT_EQ(fields.size(), 2U);
    expect_field(fields[0], "content-type", "text/custom");
    EXPECT_TRUE(fields[0].never_index);
    expect_field(fields[1], "x-dynamic", "2");
    EXPECT_TRUE(fields[1].never_index);
}

TEST(qpack_standard, encoder_inserts_fields_using_static_and_dynamic_names) {
    qpack_encoder encoder(4096_B, 16);
    encoder.set_huffman_enabled(false);
    const auto capacity = encoder.set_dynamic_table_capacity(4096_B);
    const auto seed = encoder.insert("x-dynamic", "1");
    const auto encoded = encoder.encode({make_field("content-type", "text/custom"), make_field("x-dynamic", "2")}, 4);
    ASSERT_FALSE(encoded.encoder_stream.empty());

    qpack_decoder decoder(4096_B, 16);
    qpack_error error = qpack_error::none;
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    ASSERT_TRUE(decoder.feed_encoder_stream(seed.data(), seed.size(), error));
    ASSERT_TRUE(decoder.feed_encoder_stream(encoded.encoder_stream.data(), encoded.encoder_stream.size(), error));
    vector<qpack_field> fields;
    ASSERT_TRUE(
            decoder.decode_field_section(4, encoded.field_section.data(), encoded.field_section.size(), fields, error));
    ASSERT_EQ(fields.size(), 2U);
    expect_field(fields[0], "content-type", "text/custom");
    EXPECT_FALSE(fields[0].never_index);
    expect_field(fields[1], "x-dynamic", "2");
    EXPECT_FALSE(fields[1].never_index);
    EXPECT_EQ(encoder.insert_count(), 3U);
    EXPECT_EQ(encoder.table_size(), 3U);
}

TEST(qpack_standard, decoder_reports_truncated_and_invalid_field_sections) {
    qpack_decoder decoder(0_B, 0);
    qpack_error error = qpack_error::none;
    vector<qpack_field> fields;
    const auto expect_error = [&](const byte_vector& section, const qpack_error expected) {
        error = qpack_error::none;
        fields.clear();
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
        EXPECT_EQ(error, expected);
        decoder.reset_error();
    };

    expect_error(bytes({0xFF}), qpack_error::truncated);
    expect_error(bytes({0x00, 0x7F}), qpack_error::truncated);
    expect_error(bytes({0x00, 0x80}), qpack_error::invalid_base);
    expect_error(bytes({0x00, 0x00, 0xFF}), qpack_error::truncated);
    expect_error(bytes({0x00, 0x00, 0x7F}), qpack_error::truncated);
    expect_error(bytes({0x00, 0x00, 0x23}), qpack_error::truncated);
    expect_error(bytes({0x00, 0x00, 0x20, 0x03}), qpack_error::truncated);
    expect_error(bytes({0x00, 0x00, 0x1F}), qpack_error::truncated);
    expect_error(bytes({0x00, 0x00, 0x0F}), qpack_error::truncated);
    expect_error(bytes({0x00, 0x00, 0x10}), qpack_error::invalid_dynamic_index);
    expect_error(bytes({0x00, 0x00, 0x08}), qpack_error::invalid_dynamic_index);

    byte_vector static_literal = bytes({0x00, 0x00});
    qpack_encode_integer(99, 4, 0x50, static_literal);
    static_literal.push_back(0x00);
    expect_error(static_literal, qpack_error::invalid_static_index);
}

TEST(qpack_standard, decoder_validates_post_base_references_and_required_count) {
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        const auto capacity = encoder_set_capacity(220);
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
        const auto insert = encoder_insert("a", "5");
        ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));

        vector<qpack_field> fields;
        const byte_vector section = bytes({0x02, 0x80, 0x00, 0x00});
        ASSERT_TRUE(decoder.decode_field_section(4, section.data(), section.size(), fields, error));
        ASSERT_EQ(fields.size(), 1U);
        expect_field(fields[0], "a", "");
        EXPECT_FALSE(fields[0].never_index);
        const auto output = decoder.take_decoder_output();
        ASSERT_EQ(output.size(), 1U);
        EXPECT_EQ(output[0], 0x84);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        const auto capacity = encoder_set_capacity(220);
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
        const auto first = encoder_insert("a", "1");
        ASSERT_TRUE(decoder.feed_encoder_stream(first.data(), first.size(), error));
        const auto second = encoder_insert("b", "2");
        ASSERT_TRUE(decoder.feed_encoder_stream(second.data(), second.size(), error));

        vector<qpack_field> fields;
        const byte_vector section = bytes({0x03, 0x80, 0x80});
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
        EXPECT_EQ(error, qpack_error::invalid_required_insert_count);
    }
}

TEST(qpack_standard, decoder_tracks_repeated_blocks_and_unblocks_other_streams) {
    qpack_decoder decoder(220_B, 16);
    qpack_error error = qpack_error::none;
    const auto capacity = encoder_set_capacity(220);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    vector<qpack_field> fields;
    const byte_vector blocked = bytes({0x02, 0x80, 0x10});
    EXPECT_FALSE(decoder.decode_field_section(4, blocked.data(), blocked.size(), fields, error));
    EXPECT_EQ(error, qpack_error::blocked);
    error = qpack_error::none;
    EXPECT_FALSE(decoder.decode_field_section(4, blocked.data(), blocked.size(), fields, error));
    EXPECT_EQ(error, qpack_error::blocked);
    EXPECT_EQ(decoder.blocked_stream_count(), 1U);

    const byte_vector empty = bytes({0x00, 0x00});
    ASSERT_TRUE(decoder.decode_field_section(8, empty.data(), empty.size(), fields, error));
    EXPECT_EQ(decoder.blocked_stream_count(), 1U);
    EXPECT_TRUE(decoder.is_stream_blocked(4));
    EXPECT_FALSE(decoder.is_stream_blocked(8));
}

TEST(qpack_standard, encoder_stream_progress_is_kept_before_error) {
    qpack_encoder encoder(220_B, 16);
    qpack_error error = qpack_error::none;
    encoder.set_dynamic_table_capacity(220_B);
    encoder.insert("a", "1");
    encoder.encode({make_field("a", "1")}, 4);
    ASSERT_EQ(encoder.outstanding_sections(4), 1U);

    const byte_vector instructions = bytes({0x84, 0x84});
    EXPECT_FALSE(encoder.feed_decoder_stream(instructions.data(), instructions.size(), error));
    EXPECT_EQ(error, qpack_error::invalid_decoder_instruction);
    EXPECT_EQ(encoder.outstanding_sections(4), 0U);
    EXPECT_EQ(encoder.known_received_count(), 1U);
    EXPECT_EQ(encoder.buffered_decoder_bytes(), 0U);
}

TEST(qpack_standard, encoder_buffers_truncated_increment_instruction) {
    qpack_encoder encoder(220_B, 16);
    qpack_error error = qpack_error::none;
    const byte_t prefix = 0x3F;
    EXPECT_TRUE(encoder.feed_decoder_stream(&prefix, 1, error));
    EXPECT_EQ(error, qpack_error::none);
    EXPECT_EQ(encoder.buffered_decoder_bytes(), 1U);
}

TEST(qpack_standard, decoder_stream_progress_is_kept_before_error) {
    qpack_decoder decoder(220_B, 16);
    qpack_error error = qpack_error::none;
    const auto capacity = encoder_set_capacity(220);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    byte_vector instructions = encoder_insert("a", "1");
    qpack_encode_integer(5, 6, 0x80, instructions);
    instructions.push_back(0x00);

    EXPECT_FALSE(decoder.feed_encoder_stream(instructions.data(), instructions.size(), error));
    EXPECT_EQ(error, qpack_error::invalid_dynamic_index);
    EXPECT_TRUE(decoder.has_error());
    EXPECT_EQ(decoder.buffered_encoder_bytes(), 0U);
    EXPECT_EQ(decoder.insert_count(), 1U);
}

TEST(qpack_standard, integer_accumulation_overflow_and_prefix_checks) {
    byte_vector out;
    EXPECT_THROW(qpack_encode_integer(0, 9, 0, out), qpack_exception);
    const byte_t empty[] = {0};
    byte_reader none_cursor(empty, 0);
    uint64_t value = 0;
    qpack_error error = qpack_error::none;
    EXPECT_FALSE(qpack_decode_integer(none_cursor, 9, value, error));
    EXPECT_EQ(error, qpack_error::integer_overflow);

    const byte_vector overflow = bytes({0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x3F});
    byte_reader cursor(overflow.data(), overflow.size());
    error = qpack_error::none;
    EXPECT_FALSE(qpack_decode_integer(cursor, 8, value, error));
    EXPECT_EQ(error, qpack_error::integer_overflow);

    const byte_vector long_shift = bytes({0xFF, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80});
    byte_reader shift_cursor(long_shift.data(), long_shift.size());
    error = qpack_error::none;
    EXPECT_FALSE(qpack_decode_integer(shift_cursor, 8, value, error));
    EXPECT_EQ(error, qpack_error::integer_overflow);
}

TEST(qpack_standard, decoder_encoder_stream_reports_truncated_and_invalid_instructions) {
    byte_vector capacity = encoder_set_capacity(220);
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
        EXPECT_TRUE(decoder.feed_encoder_stream(bytes({0xC0}).data(), 1, error));
        EXPECT_EQ(error, qpack_error::none);
        EXPECT_EQ(decoder.buffered_encoder_bytes(), 1U);
        EXPECT_EQ(decoder.insert_count(), 0U);
        ASSERT_TRUE(decoder.feed_encoder_stream(bytes({0x00}).data(), 1, error));
        EXPECT_EQ(decoder.buffered_encoder_bytes(), 0U);
        EXPECT_EQ(decoder.insert_count(), 1U);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        EXPECT_TRUE(decoder.feed_encoder_stream(bytes({0xC0, 0xFF}).data(), 2, error));
        EXPECT_EQ(error, qpack_error::none);
        EXPECT_EQ(decoder.buffered_encoder_bytes(), 2U);
        EXPECT_EQ(decoder.insert_count(), 0U);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        EXPECT_TRUE(decoder.feed_encoder_stream(bytes({0x41, 0x61}).data(), 2, error));
        EXPECT_EQ(error, qpack_error::none);
        EXPECT_EQ(decoder.buffered_encoder_bytes(), 2U);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        EXPECT_TRUE(decoder.feed_encoder_stream(bytes({0x3F}).data(), 1, error));
        EXPECT_EQ(error, qpack_error::none);
        EXPECT_EQ(decoder.buffered_encoder_bytes(), 1U);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        EXPECT_TRUE(decoder.feed_encoder_stream(bytes({0x1F}).data(), 1, error));
        EXPECT_EQ(error, qpack_error::none);
        EXPECT_EQ(decoder.buffered_encoder_bytes(), 1U);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        EXPECT_FALSE(decoder.feed_encoder_stream(bytes({0x00}).data(), 1, error));
        EXPECT_EQ(error, qpack_error::invalid_dynamic_index);
        EXPECT_TRUE(decoder.has_error());
        decoder.reset_error();
        EXPECT_FALSE(decoder.has_error());
    }
}

TEST(qpack_standard, encoder_acknowledges_sections_and_removes_streams) {
    qpack_encoder encoder(220_B, 16);
    qpack_error error = qpack_error::none;
    encoder.set_dynamic_table_capacity(220_B);
    encoder.insert("a", "1");
    encoder.insert("b", "2");
    const auto first = encoder.encode({make_field("a", "1")}, 4);
    const auto second = encoder.encode({make_field("b", "2")}, 8);
    EXPECT_FALSE(first.field_section.empty());
    EXPECT_FALSE(second.field_section.empty());
    EXPECT_EQ(encoder.blocked_stream_count(), 2U);

    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x88}).data(), 1, error));
    EXPECT_EQ(encoder.known_received_count(), 2U);
    EXPECT_EQ(encoder.outstanding_sections(8), 0U);
    EXPECT_EQ(encoder.outstanding_sections(4), 1U);
    EXPECT_EQ(encoder.blocked_stream_count(), 0U);

    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x84}).data(), 1, error));
    EXPECT_EQ(encoder.known_received_count(), 2U);
    EXPECT_EQ(encoder.outstanding_sections(4), 0U);
    EXPECT_EQ(encoder.blocked_stream_count(), 0U);
}

TEST(qpack_standard, encoder_cancels_sections_for_matching_streams) {
    qpack_encoder encoder(220_B, 16);
    qpack_error error = qpack_error::none;
    encoder.set_dynamic_table_capacity(220_B);
    encoder.insert("a", "1");
    encoder.insert("b", "2");
    encoder.encode({make_field("a", "1")}, 4);
    encoder.encode({make_field("b", "2")}, 8);
    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x48}).data(), 1, error));
    EXPECT_EQ(encoder.outstanding_sections(8), 0U);
    EXPECT_EQ(encoder.outstanding_sections(4), 1U);
    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x44}).data(), 1, error));
    EXPECT_EQ(encoder.outstanding_sections(4), 0U);
}

TEST(qpack_standard, encoder_reuses_blocked_stream_section_state) {
    qpack_encoder encoder(220_B, 16);
    qpack_error error = qpack_error::none;
    encoder.set_dynamic_table_capacity(220_B);
    encoder.insert("a", "1");
    const auto first = encoder.encode({make_field("a", "1")}, 4);
    EXPECT_FALSE(first.field_section.empty());
    EXPECT_EQ(encoder.outstanding_sections(4), 1U);
    EXPECT_EQ(encoder.blocked_stream_count(), 1U);

    const auto second = encoder.encode({make_field("a", "1")}, 4);
    EXPECT_FALSE(second.field_section.empty());
    EXPECT_EQ(encoder.outstanding_sections(4), 2U);
    EXPECT_EQ(encoder.blocked_stream_count(), 1U);

    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x84}).data(), 1, error));
    EXPECT_EQ(encoder.known_received_count(), 1U);
    EXPECT_EQ(encoder.outstanding_sections(4), 1U);
    EXPECT_EQ(encoder.blocked_stream_count(), 0U);

    const auto third = encoder.encode({make_field("a", "1")}, 4);
    EXPECT_FALSE(third.field_section.empty());
    EXPECT_EQ(encoder.outstanding_sections(4), 2U);
    EXPECT_EQ(encoder.blocked_stream_count(), 0U);

    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x84}).data(), 1, error));
    EXPECT_EQ(encoder.outstanding_sections(4), 1U);
    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x84}).data(), 1, error));
    EXPECT_EQ(encoder.outstanding_sections(4), 0U);
}

TEST(qpack_standard, encoder_emits_literal_names_when_table_cannot_hold_entry) {
    qpack_encoder encoder(64_B, 16);
    encoder.set_huffman_enabled(false);
    const auto capacity = encoder.set_dynamic_table_capacity(64_B);
    EXPECT_EQ(encoder.max_table_capacity(), 64_B);
    EXPECT_EQ(encoder.table_capacity(), 64_B);
    const string long_value(40, 'v');
    const auto static_name_section = encoder.encode({make_field("content-type", long_value.data())}, 4);
    EXPECT_TRUE(static_name_section.encoder_stream.empty());
    EXPECT_EQ(encoder.table_size(), 0U);

    qpack_decoder decoder(64_B, 16);
    qpack_error error = qpack_error::none;
    EXPECT_EQ(decoder.max_table_capacity(), 64_B);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    vector<qpack_field> fields;
    ASSERT_TRUE(decoder.decode_field_section(4, static_name_section.field_section.data(),
                                             static_name_section.field_section.size(), fields, error));
    ASSERT_EQ(fields.size(), 1U);
    expect_field(fields[0], "content-type", string_view(long_value.data(), long_value.size()));
    EXPECT_FALSE(fields[0].never_index);

    const auto unknown_name_section = encoder.encode({make_field("x-unknown", "value", true)}, 4);
    EXPECT_TRUE(unknown_name_section.encoder_stream.empty());
    EXPECT_EQ(unknown_name_section.field_section.size(), 19U);
    EXPECT_EQ(encoder.table_size(), 0U);
}

TEST(qpack_standard, encoder_shrinks_capacity_with_remaining_entries) {
    qpack_encoder encoder(220_B, 16);
    qpack_error error = qpack_error::none;
    encoder.set_dynamic_table_capacity(220_B);
    encoder.insert("a", "1");
    encoder.insert("b", "2");
    encoder.encode({make_field("a", "1")}, 4);
    encoder.encode({make_field("b", "2")}, 8);
    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x84}).data(), 1, error));
    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x88}).data(), 1, error));
    EXPECT_EQ(encoder.known_received_count(), 2U);
    const auto instruction = encoder.set_dynamic_table_capacity(40_B);
    EXPECT_FALSE(instruction.empty());
    EXPECT_EQ(encoder.table_capacity(), 40_B);
    EXPECT_EQ(encoder.table_size(), 1U);
    EXPECT_EQ(encoder.table_bytes(), 34_B);
}

TEST(qpack_standard, decoder_unblocks_stream_after_each_required_count) {
    qpack_decoder decoder(220_B, 1);
    qpack_error error = qpack_error::none;
    vector<qpack_field> fields;
    const auto capacity = encoder_set_capacity(220);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    const byte_vector blocked = bytes({0x02, 0x80, 0x10});
    EXPECT_FALSE(decoder.decode_field_section(4, blocked.data(), blocked.size(), fields, error));
    EXPECT_EQ(error, qpack_error::blocked);
    EXPECT_FALSE(decoder.decode_field_section(4, blocked.data(), blocked.size(), fields, error));
    EXPECT_EQ(error, qpack_error::blocked);
    EXPECT_EQ(decoder.blocked_stream_count(), 1U);

    auto first = encoder_insert("a", "1");
    ASSERT_TRUE(decoder.feed_encoder_stream(first.data(), first.size(), error));
    auto second = encoder_insert("b", "2");
    ASSERT_TRUE(decoder.feed_encoder_stream(second.data(), second.size(), error));
    EXPECT_EQ(decoder.insert_count(), 2U);

    ASSERT_TRUE(decoder.decode_field_section(4, blocked.data(), blocked.size(), fields, error));
    EXPECT_EQ(decoder.blocked_stream_count(), 1U);
    EXPECT_TRUE(decoder.is_stream_blocked(4));
    ASSERT_TRUE(decoder.decode_field_section(4, blocked.data(), blocked.size(), fields, error));
    EXPECT_EQ(decoder.blocked_stream_count(), 0U);
    EXPECT_FALSE(decoder.is_stream_blocked(4));
}

TEST(qpack_standard, decoder_rejects_invalid_dynamic_literal_references) {
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        vector<qpack_field> fields;
        const byte_vector section = bytes({0x00, 0x00, 0x40});
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
        EXPECT_EQ(error, qpack_error::invalid_dynamic_index);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        const auto capacity = encoder_set_capacity(220);
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
        auto insert = encoder_insert("a", "1");
        ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
        const auto clear = encoder_set_capacity(0);
        ASSERT_TRUE(decoder.feed_encoder_stream(clear.data(), clear.size(), error));
        EXPECT_EQ(decoder.table_size(), 0U);
        vector<qpack_field> fields;
        const byte_vector section = bytes({0x02, 0x00, 0x40});
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
        EXPECT_EQ(error, qpack_error::invalid_dynamic_index);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        const auto capacity = encoder_set_capacity(220);
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
        auto insert = encoder_insert("a", "1");
        ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
        insert = encoder_insert("b", "2");
        ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
        vector<qpack_field> fields;
        const byte_vector section = bytes({0x03, 0x81, 0x00});
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
        EXPECT_EQ(error, qpack_error::truncated);
    }
}

TEST(qpack_standard, decoder_enforces_required_insert_count_wrap) {
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        vector<qpack_field> fields;
        const byte_vector section = bytes({0x08, 0x00});
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
        EXPECT_EQ(error, qpack_error::invalid_required_insert_count);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        vector<qpack_field> fields;
        const byte_vector section = bytes({0x0D, 0x00});
        EXPECT_FALSE(decoder.decode_field_section(0, section.data(), section.size(), fields, error));
        EXPECT_EQ(error, qpack_error::invalid_required_insert_count);
    }
    {
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        const auto capacity = encoder_set_capacity(220);
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
        for (size_t i = 0; i < 20; ++i) {
            const auto insert = encoder_insert("a", "1");
            ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
        }
        EXPECT_EQ(decoder.insert_count(), 20U);
        vector<qpack_field> fields;
        const byte_vector section = bytes({0x0C, 0x00});
        EXPECT_FALSE(decoder.decode_field_section(4, section.data(), section.size(), fields, error));
        EXPECT_EQ(error, qpack_error::blocked);
        EXPECT_EQ(decoder.blocked_stream_count(), 1U);
        EXPECT_TRUE(decoder.is_stream_blocked(4));
    }
}

TEST(qpack_standard, stream_feeds_and_sections_accept_empty_inputs) {
    qpack_decoder decoder(0_B, 0);
    qpack_error error = qpack_error::invalid_dynamic_index;
    ASSERT_TRUE(decoder.feed_encoder_stream(nullptr, 0, error));
    EXPECT_EQ(error, qpack_error::none);
    const byte_t byte = 0x20;
    ASSERT_TRUE(decoder.feed_encoder_stream(&byte, 0, error));
    EXPECT_EQ(error, qpack_error::none);
    ASSERT_TRUE(decoder.feed_encoder_stream(&byte, 1, error));
    EXPECT_EQ(error, qpack_error::none);
    ASSERT_TRUE(decoder.feed_encoder_stream(nullptr, 1, error));
    EXPECT_EQ(error, qpack_error::none);

    vector<qpack_field> fields;
    EXPECT_FALSE(decoder.decode_field_section(0, nullptr, 0, fields, error));
    EXPECT_EQ(error, qpack_error::truncated);
    EXPECT_FALSE(decoder.decode_field_section(0, &byte, 0, fields, error));
    EXPECT_EQ(error, qpack_error::truncated);

    qpack_encoder encoder(220_B, 16);
    error = qpack_error::invalid_decoder_instruction;
    ASSERT_TRUE(encoder.feed_decoder_stream(nullptr, 0, error));
    EXPECT_EQ(error, qpack_error::none);
    const byte_t decoder_byte = 0x00;
    ASSERT_TRUE(encoder.feed_decoder_stream(&decoder_byte, 0, error));
    EXPECT_EQ(error, qpack_error::none);
    ASSERT_TRUE(encoder.feed_decoder_stream(nullptr, 1, error));
    EXPECT_EQ(error, qpack_error::none);
    EXPECT_EQ(encoder.buffered_decoder_bytes(), 0U);
}

TEST(qpack_standard, insert_with_static_name_rejects_static_table_count) {
    qpack_encoder encoder(220_B, 16);
    encoder.set_dynamic_table_capacity(220_B);
    bool thrown = false;
    try {
        static_cast<void>(encoder.insert_with_static_name(qpack_static_table_count, "v"));
    } catch (const qpack_exception& error) {
        thrown = true;
        EXPECT_STREQ(error.what(), "QPACK static table index out of range");
    }
    EXPECT_TRUE(thrown);
    EXPECT_EQ(encoder.insert_count(), 0U);
    EXPECT_EQ(encoder.table_size(), 0U);
}

TEST(qpack_standard, huffman_equal_length_value_uses_raw_encoding) {
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode({make_field("x-test", "a")}, 0);
    ASSERT_GE(section.field_section.size(), 11U);
    EXPECT_EQ(section.field_section[0], 0x00);
    EXPECT_EQ(section.field_section[1], 0x00);
    EXPECT_EQ(section.field_section[9], 0x01);
}

TEST(qpack_standard, prefix_one_bit_integer_boundary) {
    byte_vector encoded;
    qpack_encode_integer(0, 1, 0, encoded);
    ASSERT_EQ(encoded.size(), 1U);
    EXPECT_EQ(encoded[0], 0x00);
    byte_reader cursor(encoded.data(), encoded.size());
    uint64_t value = 0;
    qpack_error error = qpack_error::none;
    ASSERT_TRUE(qpack_decode_integer(cursor, 1, value, error));
    EXPECT_EQ(error, qpack_error::none);
    EXPECT_EQ(value, 0U);
    EXPECT_EQ(cursor.position(), 1U);

    encoded.clear();
    qpack_encode_integer(1, 1, 0, encoded);
    ASSERT_EQ(encoded.size(), 2U);
    byte_reader multi_cursor(encoded.data(), encoded.size());
    value = 0;
    error = qpack_error::none;
    ASSERT_TRUE(qpack_decode_integer(multi_cursor, 1, value, error));
    EXPECT_EQ(value, 1U);
    EXPECT_EQ(multi_cursor.position(), encoded.size());
}

TEST(qpack_standard, encoder_handles_static_table_index_zero_boundaries) {
    {
        qpack_encoder encoder(220_B, 16);
        const auto section = encoder.encode({make_field(":authority", "x", true)}, 4);
        qpack_decoder decoder(0_B, 0);
        qpack_error error = qpack_error::none;
        vector<qpack_field> fields;
        ASSERT_TRUE(decoder.decode_field_section(4, section.field_section.data(), section.field_section.size(), fields,
                                                 error));
        ASSERT_EQ(fields.size(), 1U);
        expect_field(fields[0], ":authority", "x");
        EXPECT_TRUE(fields[0].never_index);
    }
    {
        qpack_encoder encoder(0_B, 0);
        const auto section = encoder.encode({make_field(":authority", "")}, 0);
        EXPECT_TRUE(section.encoder_stream.empty());
        EXPECT_TRUE(section.field_section.equal_to(bytes({0x00, 0x00, 0xC0})));
    }
    {
        qpack_encoder encoder(220_B, 16);
        encoder.set_huffman_enabled(false);
        encoder.set_dynamic_table_capacity(220_B);
        const auto section = encoder.encode({make_field(":authority", "x")}, 4);
        ASSERT_FALSE(section.encoder_stream.empty());
        EXPECT_EQ(section.encoder_stream[0], 0xC0);
    }
}

TEST(qpack_standard, encoder_treats_equal_required_count_as_unblocked) {
    qpack_encoder encoder(220_B, 1);
    qpack_error error = qpack_error::none;
    encoder.set_dynamic_table_capacity(220_B);
    encoder.insert("a", "1");
    encoder.encode({make_field("a", "1")}, 4);
    encoder.encode({make_field("a", "1")}, 4);
    ASSERT_TRUE(encoder.feed_decoder_stream(bytes({0x84}).data(), 1, error));
    EXPECT_EQ(encoder.known_received_count(), 1U);
    EXPECT_EQ(encoder.outstanding_sections(4), 1U);

    encoder.insert("b", "2");
    encoder.encode({make_field("b", "2")}, 8);
    EXPECT_EQ(encoder.blocked_stream_count(), 1U);

    const auto observed = encoder.encode({make_field("x-new", "v")}, 4);
    EXPECT_TRUE(observed.encoder_stream.empty());
    EXPECT_EQ(encoder.insert_count(), 2U);
    EXPECT_EQ(encoder.table_size(), 2U);
}

TEST(qpack_standard, decoder_set_capacity_equal_to_table_bytes_keeps_entries) {
    qpack_decoder decoder(220_B, 16);
    qpack_error error = qpack_error::none;
    const auto capacity = encoder_set_capacity(220);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    auto insert = encoder_insert("a", "1");
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
    insert = encoder_insert("b", "2");
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
    EXPECT_EQ(decoder.table_size(), 2U);
    EXPECT_EQ(decoder.table_bytes(), 68_B);

    const auto at_limit = encoder_set_capacity(68);
    ASSERT_TRUE(decoder.feed_encoder_stream(at_limit.data(), at_limit.size(), error));
    EXPECT_EQ(error, qpack_error::none);
    EXPECT_EQ(decoder.table_capacity(), 68_B);
    EXPECT_EQ(decoder.table_size(), 2U);
    EXPECT_EQ(decoder.table_bytes(), 68_B);
}

TEST(qpack_standard, decoder_required_insert_count_equal_max_value_blocks) {
    qpack_decoder decoder(220_B, 16);
    qpack_error error = qpack_error::none;
    const auto capacity = encoder_set_capacity(220);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    for (size_t i = 0; i < 6; ++i) {
        const auto insert = encoder_insert("a", "1");
        ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
    }
    EXPECT_EQ(decoder.insert_count(), 6U);

    vector<qpack_field> fields;
    const byte_vector section = bytes({0x01, 0x00});
    EXPECT_FALSE(decoder.decode_field_section(4, section.data(), section.size(), fields, error));
    EXPECT_EQ(error, qpack_error::blocked);
    EXPECT_EQ(decoder.blocked_stream_count(), 1U);
    EXPECT_TRUE(decoder.is_stream_blocked(4));
}

TEST(qpack_standard, decoder_rejects_reference_at_required_insert_count) {
    qpack_decoder decoder(220_B, 16);
    qpack_error error = qpack_error::none;
    const auto capacity = encoder_set_capacity(220);
    ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
    auto insert = encoder_insert("a", "1");
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
    insert = encoder_insert("b", "2");
    ASSERT_TRUE(decoder.feed_encoder_stream(insert.data(), insert.size(), error));
    EXPECT_EQ(decoder.insert_count(), 2U);

    vector<qpack_field> fields;
    const byte_vector section = bytes({0x02, 0x80, 0x11});
    EXPECT_FALSE(decoder.decode_field_section(4, section.data(), section.size(), fields, error));
    EXPECT_EQ(error, qpack_error::invalid_dynamic_index);
    EXPECT_TRUE(decoder.take_decoder_output().empty());
}

TEST(qpack_standard, encoder_resolves_dynamic_name_at_base_boundary) {
    {
        qpack_encoder encoder(220_B, 16);
        encoder.set_huffman_enabled(false);
        const auto capacity = encoder.set_dynamic_table_capacity(220_B);
        const auto section = encoder.encode({make_field("x-pad", "v1"), make_field("x-pad", "v2", true)}, 4);
        ASSERT_FALSE(section.encoder_stream.empty());
        qpack_decoder decoder(220_B, 16);
        qpack_error error = qpack_error::none;
        ASSERT_TRUE(decoder.feed_encoder_stream(capacity.data(), capacity.size(), error));
        ASSERT_TRUE(decoder.feed_encoder_stream(section.encoder_stream.data(), section.encoder_stream.size(), error));
        vector<qpack_field> fields;
        ASSERT_TRUE(decoder.decode_field_section(4, section.field_section.data(), section.field_section.size(), fields,
                                                 error));
        ASSERT_EQ(fields.size(), 2U);
        expect_field(fields[0], "x-pad", "v1");
        EXPECT_FALSE(fields[0].never_index);
        expect_field(fields[1], "x-pad", "v2");
        EXPECT_TRUE(fields[1].never_index);
    }
    {
        qpack_encoder encoder(220_B, 16);
        encoder.set_huffman_enabled(false);
        encoder.set_dynamic_table_capacity(220_B);
        const auto section = encoder.encode({make_field("x-pad", "v1"), make_field("x-pad", "v2")}, 4);
        ASSERT_EQ(section.encoder_stream.size(), 13U);
        EXPECT_EQ(section.encoder_stream[0], 0x45);
        EXPECT_EQ(section.encoder_stream[9], 0x80);
        EXPECT_EQ(encoder.insert_count(), 2U);
        EXPECT_EQ(encoder.table_size(), 2U);
    }
}

TEST(qpack_standard, decoder_rejects_oversized_decoded_field_list) {
    qpack_encoder encoder(0_B, 0);
    encoder.set_huffman_enabled(false);
    char big[201];
    for (size_t i = 0; i < 200; ++i) {
        big[i] = 'v';
    }
    big[200] = '\0';
    const auto section = encoder.encode({make_field("x-big", big)}, 4);
    qpack_decoder decoder(0_B, 0, 64_B, 64_B);
    qpack_error error = qpack_error::none;
    vector<qpack_field> fields;
    EXPECT_FALSE(
            decoder.decode_field_section(4, section.field_section.data(), section.field_section.size(), fields, error));
    EXPECT_EQ(error, qpack_error::field_list_too_large);
    EXPECT_TRUE(fields.empty());
}

TEST(qpack_standard, decoder_bounds_partial_encoder_stream_buffer) {
    byte_vector partial;
    qpack_encode_integer(100, 5, 0x40, partial);
    for (int i = 0; i < 20; ++i) {
        partial.push_back(static_cast<byte_t>('a'));
    }
    qpack_decoder decoder(0_B, 0, 64_KB, 8_B);
    qpack_error error = qpack_error::none;
    EXPECT_FALSE(decoder.feed_encoder_stream(partial.data(), partial.size(), error));
    EXPECT_EQ(error, qpack_error::encoder_stream_overflow);
}

TEST(qpack_standard, empty_stream_feeds_and_prefix_two_boundaries) {
    qpack_error error = qpack_error::none;
    qpack_encoder encoder;
    qpack_decoder decoder;

    EXPECT_TRUE(encoder.feed_decoder_stream(nullptr, 0, error));
    EXPECT_EQ(error, qpack_error::none);
    EXPECT_TRUE(decoder.feed_encoder_stream(nullptr, 0, error));
    EXPECT_EQ(error, qpack_error::none);

    for (const uint64_t value: {0ULL, 1ULL, 2ULL, 3ULL, 7ULL, 255ULL, 65535ULL}) {
        byte_vector output;
        qpack_encode_integer(value, 2, 0x00, output);
        ASSERT_FALSE(output.empty());
        byte_reader cursor(output.data(), output.size());
        uint64_t decoded = 0;
        error = qpack_error::none;
        ASSERT_TRUE(qpack_decode_integer(cursor, 2, decoded, error));
        EXPECT_EQ(error, qpack_error::none);
        EXPECT_EQ(decoded, value);
    }
    {
        byte_vector output;
        qpack_encode_integer(1, 1, 0x00, output);
        ASSERT_FALSE(output.empty());
        byte_reader cursor(output.data(), output.size());
        uint64_t decoded = 0;
        error = qpack_error::none;
        ASSERT_TRUE(qpack_decode_integer(cursor, 1, decoded, error));
        EXPECT_EQ(decoded, 1ULL);
    }
}
