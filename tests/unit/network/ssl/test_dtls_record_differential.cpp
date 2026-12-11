#include "../../../../src/network/ssl/dtls_record.hpp"
#include "../../../helper/tls_vectors.hpp"
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::inner;
using neforce::test::required_file;
using neforce::test::vector_case;

namespace {
    dtls_traffic_keys keys_of(const vector_case& item) {
        dtls_traffic_keys keys;
        keys.suite = static_cast<tls_cipher_suite>(item.number("suite"));
        keys.key = item.bytes("key");
        keys.iv = item.bytes("iv");
        return keys;
    }

    dtls_record_layer make_layer(const vector_case& item) {
        dtls_record_layer layer;
        const uint16_t epoch = static_cast<uint16_t>(item.number("epoch"));
        if (epoch == 0) {
            layer.init_plaintext(epoch);
        } else {
            layer.init(epoch, keys_of(item));
        }
        return layer;
    }

    void advance_sequence(dtls_record_layer& layer, const uint64_t count) {
        for (uint64_t index = 0; index < count; ++index) {
            const byte_vector discarded = layer.seal(tls_content_type::application_data, const_byte_view());
            (void) discarded;
        }
    }
} // namespace


TEST(DtlsRecordDifferentialTest, HeaderParsingAndBuildingMatchReference) {
    const auto& fixture = required_file("dtls/record.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t parsed = 0;
    size_t built = 0;
    for (const vector_case& item: fixture.cases()) {
        SCOPED_TRACE(item.name.data());
        const string kind = item.raw("kind");
        if (kind == "header") {
            const byte_vector record = item.bytes("record");
            const optional<dtls_record_header> header = dtls_parse_record_header(record.view());
            if (!item.flag("expect_ok")) {
                EXPECT_FALSE(header.has_value()) << item.name.data();
                continue;
            }
            ASSERT_TRUE(header.has_value()) << item.name.data();
            EXPECT_EQ(static_cast<uint64_t>(header->type), item.number("type")) << item.name.data();
            EXPECT_EQ(static_cast<uint64_t>(header->version), item.number("version")) << item.name.data();
            EXPECT_EQ(static_cast<uint64_t>(header->epoch), item.number("epoch")) << item.name.data();
            EXPECT_EQ(header->sequence, item.number("seq")) << item.name.data();
            EXPECT_EQ(static_cast<uint64_t>(header->length), item.number("length")) << item.name.data();
            EXPECT_EQ(to_hex(dtls_build_record_header(*header)),
                      to_hex(byte_vector(record.begin(), record.begin() + dtls_record_header_size)))
                    << item.name.data();
            ++parsed;
        } else if (kind == "build_header") {
            dtls_record_header header;
            header.type = static_cast<tls_content_type>(item.number("type"));
            header.version = static_cast<uint16_t>(item.number("version"));
            header.epoch = static_cast<uint16_t>(item.number("epoch"));
            header.sequence = item.number("seq");
            header.length = static_cast<uint16_t>(item.number("length"));
            EXPECT_EQ(to_hex(dtls_build_record_header(header)), item.raw("expect")) << item.name.data();
            ++built;
        }
    }
    EXPECT_GT(parsed, 4u);
    EXPECT_GT(built, 30u);
}

TEST(DtlsRecordDifferentialTest, AeadSealMatchesReferenceOutput) {
    const auto& fixture = required_file("dtls/record.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t verified = 0;
    for (const vector_case& item: fixture.cases()) {
        if (item.raw("kind") != "seal") {
            continue;
        }
        SCOPED_TRACE(item.name.data());
        dtls_record_layer layer = make_layer(item);
        advance_sequence(layer, item.number("seq"));
        const byte_vector sealed =
                layer.seal(static_cast<tls_content_type>(item.number("type")), item.bytes("plaintext").view());
        ASSERT_FALSE(sealed.empty()) << item.name.data();
        if (item.has("record")) {
            EXPECT_EQ(to_hex(sealed), item.raw("record")) << item.name.data();
        } else {
            ASSERT_TRUE(item.has("record_sha256")) << item.name.data();
            EXPECT_EQ(sealed.size(), static_cast<size_t>(item.number("record_length"))) << item.name.data();
            EXPECT_EQ(to_hex(SHA256::hash(sealed.view())), item.raw("record_sha256")) << item.name.data();
        }
        ++verified;
    }
    EXPECT_GT(verified, 90u);
}

TEST(DtlsRecordDifferentialTest, OpenAcceptsAndRejectsExactlyAsReference) {
    const auto& fixture = required_file("dtls/record.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t accepted = 0;
    size_t rejected = 0;
    for (const vector_case& item: fixture.cases()) {
        if (item.raw("kind") != "open") {
            continue;
        }
        SCOPED_TRACE(item.name.data());
        dtls_record_layer layer = make_layer(item);
        const byte_vector header_bytes = item.bytes("header");
        const byte_vector record = item.bytes("record");
        ASSERT_EQ(header_bytes.size(), dtls_record_header_size) << item.name.data();
        const optional<dtls_record_header> header = dtls_parse_record_header(header_bytes.view());
        ASSERT_TRUE(header.has_value()) << item.name.data();
        tls_content_type type{};
        const optional<byte_vector> opened = layer.open(*header, record.view(), type);
        if (!item.flag("expect_ok")) {
            EXPECT_FALSE(opened.has_value()) << item.name.data();
            ++rejected;
            continue;
        }
        ASSERT_TRUE(opened.has_value()) << item.name.data();
        EXPECT_EQ(to_hex(*opened), item.raw("expect_plaintext")) << item.name.data();
        EXPECT_EQ(static_cast<uint64_t>(type), item.number("expect_type")) << item.name.data();
        ++accepted;
    }
    EXPECT_GT(accepted, 90u);
    EXPECT_GT(rejected, 20u);
}

TEST(DtlsRecordDifferentialTest, ReplayWindowMatchesReferenceModel) {
    const auto& fixture = required_file("dtls/traces.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t traces = 0;
    for (const vector_case& item: fixture.cases()) {
        if (item.raw("kind") != "replay_trace") {
            continue;
        }
        SCOPED_TRACE(item.name.data());
        dtls_replay_window window;
        const size_t steps = static_cast<size_t>(item.number("steps"));
        for (size_t step = 0; step < steps; ++step) {
            const string op = item.raw("op" + to_string(step));
            const string expected = item.raw("exp" + to_string(step));
            const string argument = op.size() > 2 ? op.substr(2) : string();
            const uint64_t sequence = argument.empty() ? 0 : to_uint64(argument.view(), nullptr, 16);
            if (op[0] == 'a') {
                EXPECT_EQ(window.accepts(sequence) ? "1" : "0", expected) << item.name.data() << " step " << step;
            } else if (op[0] == 'f') {
                EXPECT_EQ(window.is_fresh(sequence) ? "1" : "0", expected) << item.name.data() << " step " << step;
            } else if (op[0] == 'm') {
                window.mark(sequence);
            } else {
                window.reset();
            }
        }
        ++traces;
    }
    EXPECT_GT(traces, 5u);
}

TEST(DtlsRecordDifferentialTest, ReassemblerMatchesReferenceModel) {
    const auto& fixture = required_file("dtls/traces.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t traces = 0;
    for (const vector_case& item: fixture.cases()) {
        if (item.raw("kind") != "reassemble_trace") {
            continue;
        }
        SCOPED_TRACE(item.name.data());
        dtls_handshake_reassembler reassembler;
        const size_t steps = static_cast<size_t>(item.number("steps"));
        for (size_t step = 0; step < steps; ++step) {
            const byte_vector fragment = item.bytes("frag" + to_string(step));
            const string expected_feed = item.raw("feed" + to_string(step));
            const string expected_out = item.raw("out" + to_string(step));
            const dtls_handshake_reassembler::feed_result result = reassembler.feed(fragment.view());
            const char* actual_feed = result == dtls_handshake_reassembler::feed_result::accepted    ? "accepted"
                                      : result == dtls_handshake_reassembler::feed_result::duplicate ? "duplicate"
                                                                                                     : "invalid";
            EXPECT_EQ(expected_feed, actual_feed) << item.name.data() << " step " << step;
            const optional<dtls_handshake_message> message = reassembler.next();
            if (expected_out == "none") {
                EXPECT_FALSE(message.has_value()) << item.name.data() << " step " << step;
            } else {
                ASSERT_TRUE(message.has_value()) << item.name.data() << " step " << step;
                const size_t first = expected_out.find(':');
                const size_t second = expected_out.find(':', first + 1);
                EXPECT_EQ(static_cast<uint64_t>(message->type), to_uint64(expected_out.view(0, first), nullptr, 16))
                        << item.name.data() << " step " << step;
                EXPECT_EQ(static_cast<uint64_t>(message->sequence),
                          to_uint64(expected_out.view(first + 1, second - first - 1), nullptr, 16))
                        << item.name.data() << " step " << step;
                EXPECT_EQ(to_hex(message->body), expected_out.substr(second + 1))
                        << item.name.data() << " step " << step;
            }
        }
        ++traces;
    }
    EXPECT_GT(traces, 5u);
}

TEST(DtlsRecordDifferentialTest, ReplayAndEpochBoundariesRejectWithoutAdvancingState) {
    dtls_traffic_keys keys;
    keys.suite = tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256;
    keys.key.assign(16, 0x11);
    keys.iv.assign(4, 0x22);
    dtls_record_layer sender;
    sender.init(1, keys);
    const byte_vector first = sender.seal(tls_content_type::application_data, byte_vector{'a', 'b'}.view());
    const byte_vector second = sender.seal(tls_content_type::application_data, byte_vector{'c', 'd'}.view());
    ASSERT_FALSE(first.empty());
    ASSERT_FALSE(second.empty());
    dtls_record_layer receiver;
    receiver.init(1, keys);
    const optional<dtls_record_header> first_header = dtls_parse_record_header(first.view());
    const optional<dtls_record_header> second_header = dtls_parse_record_header(second.view());
    ASSERT_TRUE(first_header.has_value());
    ASSERT_TRUE(second_header.has_value());
    tls_content_type type{};
    const_byte_view first_body(first.data() + dtls_record_header_size, first.size() - dtls_record_header_size);
    const_byte_view second_body(second.data() + dtls_record_header_size, second.size() - dtls_record_header_size);
    ASSERT_TRUE(receiver.open(*first_header, first_body, type).has_value());
    // a replayed record and a forged high sequence number must both be rejected and leave the window untouched
    EXPECT_FALSE(receiver.open(*first_header, first_body, type).has_value());
    dtls_record_header forged = *second_header;
    forged.sequence = 0xFFFFFFFFFFFFULL;
    EXPECT_FALSE(receiver.open(forged, second_body, type).has_value());
    EXPECT_TRUE(receiver.open(*second_header, second_body, type).has_value());
    // open() authenticates against header.sequence and never advances the sender counter
    EXPECT_EQ(receiver.next_sequence(), 0u);
    EXPECT_TRUE(receiver.secure());
    EXPECT_EQ(receiver.epoch(), 1u);
    EXPECT_EQ(receiver.record_overhead(), 24u);
}

TEST(DtlsRecordDifferentialTest, OversizedAndEmptyRecordsAreBounded) {
    dtls_traffic_keys keys;
    keys.suite = tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384;
    keys.key.assign(32, 0x33);
    keys.iv.assign(4, 0x44);
    dtls_record_layer layer;
    layer.init(1, keys);
    const byte_vector oversized(dtls_max_record_size + 1, 0x55);
    EXPECT_TRUE(layer.seal(tls_content_type::application_data, oversized.view()).empty());
    const byte_vector at_limit(dtls_max_record_size, 0x66);
    const byte_vector sealed = layer.seal(tls_content_type::application_data, at_limit.view());
    ASSERT_FALSE(sealed.empty());
    EXPECT_EQ(sealed.size(), dtls_record_header_size + 8 + 16 + at_limit.size());
}
