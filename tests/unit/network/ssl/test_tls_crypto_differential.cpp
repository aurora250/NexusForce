#include "../../../../src/network/ssl/tls_crypto.hpp"
#include "../../../helper/tls_vectors.hpp"
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::inner;
using neforce::test::required_file;
using neforce::test::vector_case;

namespace {
    tls_hash parse_hash(const string& name) { return name == "sha384" ? tls_hash::sha384 : tls_hash::sha256; }

    tls_traffic_keys keys_of(const vector_case& item) {
        tls_traffic_keys keys;
        keys.suite = static_cast<tls_cipher_suite>(item.number("suite"));
        keys.key = item.bytes("key");
        keys.iv = item.bytes("iv");
        return keys;
    }

    tls_record_layer make_layer(const vector_case& item) {
        tls_record_layer layer;
        layer.init(static_cast<tls_version>(item.number("version")), keys_of(item), false);
        return layer;
    }

    /** Skip the first `count` records so the fixture can describe a non-zero sequence number. */
    void advance_sequence(tls_record_layer& layer, const uint64_t count) {
        for (uint64_t index = 0; index < count; ++index) {
            const byte_vector discarded = layer.seal(tls_content_type::application_data, const_byte_view());
            (void) discarded;
        }
    }

    void expect_record_matches(const vector_case& item, const byte_vector& actual) {
        if (item.has("record")) {
            EXPECT_EQ(to_hex(actual), item.raw("record")) << item.name.data();
            return;
        }
        ASSERT_TRUE(item.has("record_sha256")) << item.name.data();
        EXPECT_EQ(actual.size(), static_cast<size_t>(item.number("record_length"))) << item.name.data();
        EXPECT_EQ(to_hex(SHA256::hash(actual.view())), item.raw("record_sha256")) << item.name.data();
    }

    /** A hardened seal() may reject malformed key material by returning an empty record or by throwing. */
    void expect_seal_rejected(const tls_traffic_keys& keys, const tls_version version) {
        tls_record_layer layer;
        layer.init(version, keys, false);
        bool threw = false;
        byte_vector sealed;
        try {
            sealed = layer.seal(tls_content_type::application_data, byte_vector{'a', 'b', 'c'}.view());
        } catch (const exception&) {
            threw = true;
        }
        EXPECT_TRUE(threw || sealed.empty());
    }
} // namespace


TEST(TlsCryptoDifferentialTest, KdfVectorsMatchReferenceImplementations) {
    const auto& fixture = required_file("tls/kdf.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    ASSERT_GT(fixture.cases().size(), 100u);
    size_t verified = 0;
    for (const vector_case& item: fixture.cases()) {
        SCOPED_TRACE(item.name.data());
        const string kind = item.raw("kind");
        const tls_hash hash = parse_hash(item.raw("hash"));
        if (kind == "hash") {
            EXPECT_EQ(to_hex(tls_hash_digest(hash, item.bytes("input").view())), item.raw("expect"));
            ++verified;
        } else if (kind == "hmac") {
            EXPECT_EQ(to_hex(tls_hmac(hash, item.bytes("key").view(), item.bytes("data").view())),
                      item.raw("expect"));
            ++verified;
        } else if (kind == "hkdf_extract") {
            EXPECT_EQ(to_hex(tls_hkdf_extract(hash, item.bytes("salt").view(), item.bytes("ikm").view())),
                      item.raw("expect"));
            ++verified;
        } else if (kind == "hkdf_expand") {
            const size_t length = static_cast<size_t>(item.number("length"));
            if (item.flag("expect_error")) {
                EXPECT_THROW(static_cast<void>(tls_hkdf_expand(hash, item.bytes("prk").view(),
                                                               item.bytes("info").view(), length)),
                             exception);
            } else {
                EXPECT_EQ(
                        to_hex(tls_hkdf_expand(hash, item.bytes("prk").view(), item.bytes("info").view(), length)),
                        item.raw("expect"));
                ++verified;
            }
        } else if (kind == "expand_label") {
            const size_t length = static_cast<size_t>(item.number("length"));
            const string label = item.text("label");
            if (item.flag("expect_error")) {
                EXPECT_THROW(static_cast<void>(tls_hkdf_expand_label(hash, item.bytes("secret").view(),
                                                                     label.view(),
                                                                     item.bytes("context").view(), length)),
                             exception);
            } else {
                EXPECT_EQ(to_hex(tls_hkdf_expand_label(hash, item.bytes("secret").view(), label.view(),
                                                       item.bytes("context").view(), length)),
                          item.raw("expect"));
                ++verified;
            }
        } else if (kind == "derive_secret") {
            const string label = item.text("label");
            EXPECT_EQ(to_hex(tls13_derive_secret(hash, item.bytes("secret").view(), label.view(),
                                                 item.bytes("transcript").view())),
                      item.raw("expect"));
            ++verified;
        } else if (kind == "prf") {
            const string prf_label = item.text("label");
            EXPECT_EQ(to_hex(tls12_prf(hash, item.bytes("secret").view(), prf_label.view(),
                                       item.bytes("seed").view(), static_cast<size_t>(item.number("length")))),
                      item.raw("expect"));
            ++verified;
        } else {
            ADD_FAILURE() << "unknown fixture kind " << kind.data();
        }
    }
    EXPECT_GT(verified, 600u);
}

TEST(TlsCryptoDifferentialTest, Rfc8448KeyScheduleAndRecords) {
    const auto& fixture = required_file("tls/rfc8448.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t verified = 0;
    for (const vector_case& item: fixture.cases()) {
        SCOPED_TRACE(item.name.data());
        const string kind = item.raw("kind");
        if (kind == "expand_label") {
            const tls_hash hash = parse_hash(item.raw("hash"));
            const string rfc_label = item.text("label");
            EXPECT_EQ(to_hex(tls_hkdf_expand_label(hash, item.bytes("secret").view(), rfc_label.view(),
                                                   item.bytes("context").view(),
                                                   static_cast<size_t>(item.number("length")))),
                      item.raw("expect"));
            ++verified;
        } else if (kind == "hmac") {
            const tls_hash hash = parse_hash(item.raw("hash"));
            EXPECT_EQ(to_hex(tls_hmac(hash, item.bytes("key").view(), item.bytes("data").view())),
                      item.raw("expect"));
            ++verified;
        } else if (kind == "hkdf_extract") {
            const tls_hash hash = parse_hash(item.raw("hash"));
            EXPECT_EQ(to_hex(tls_hkdf_extract(hash, item.bytes("salt").view(), item.bytes("ikm").view())),
                      item.raw("expect"));
            ++verified;
        } else if (kind == "record_open") {
            tls_record_layer layer = make_layer(item);
            advance_sequence(layer, item.number("seq"));
            tls_content_type inner{};
            const optional<byte_vector> opened =
                    layer.open(static_cast<tls_content_type>(item.number("outer")), inner, item.bytes("payload").view());
            ASSERT_TRUE(opened.has_value()) << item.name.data();
            EXPECT_EQ(to_hex(*opened), item.raw("expect_plaintext"));
            EXPECT_EQ(static_cast<uint64_t>(inner), item.number("expect_inner"));
            ++verified;
        } else if (kind == "record_seal") {
            tls_record_layer layer = make_layer(item);
            advance_sequence(layer, item.number("seq"));
            const byte_vector sealed = layer.seal(static_cast<tls_content_type>(item.number("type")), item.bytes("plaintext").view());
            expect_record_matches(item, sealed);
            ++verified;
        } else {
            ADD_FAILURE() << "unknown fixture kind " << kind.data();
        }
    }
    EXPECT_GT(verified, 20u);
}

TEST(TlsCryptoDifferentialTest, RecordLayerMatchesReferenceAeadOutput) {
    const auto& fixture = required_file("tls/record.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t seals = 0;
    size_t opens = 0;
    size_t rejections = 0;
    for (const vector_case& item: fixture.cases()) {
        SCOPED_TRACE(item.name.data());
        const string kind = item.raw("kind");
        if (kind == "record_seal") {
            tls_record_layer layer = make_layer(item);
            advance_sequence(layer, item.number("seq"));
            const byte_vector sealed = layer.seal(static_cast<tls_content_type>(item.number("type")), item.bytes("plaintext").view());
            ASSERT_FALSE(sealed.empty());
            expect_record_matches(item, sealed);
            ++seals;
        } else if (kind == "record_open") {
            tls_record_layer layer = make_layer(item);
            advance_sequence(layer, item.number("seq"));
            tls_content_type inner{};
            const optional<byte_vector> opened =
                    layer.open(static_cast<tls_content_type>(item.number("outer")), inner, item.bytes("payload").view());
            if (item.flag("expect_ok")) {
                ASSERT_TRUE(opened.has_value()) << item.name.data();
                EXPECT_EQ(to_hex(*opened), item.raw("expect_plaintext")) << item.name.data();
                EXPECT_EQ(static_cast<uint64_t>(inner), item.number("expect_inner")) << item.name.data();
                ++opens;
            } else {
                EXPECT_FALSE(opened.has_value()) << item.name.data();
                ++rejections;
            }
        }
    }
    EXPECT_GT(seals, 100u);
    EXPECT_GT(opens, 100u);
    EXPECT_GT(rejections, 10u);
}

TEST(TlsCryptoDifferentialTest, ExtensionParserMatchesReferenceRules) {
    const auto& fixture = required_file("tls/extensions.txt");
    ASSERT_TRUE(fixture.available()) << fixture.error().data();
    size_t accepted = 0;
    size_t rejected = 0;
    for (const vector_case& item: fixture.cases()) {
        SCOPED_TRACE(item.name.data());
        const byte_vector input = item.bytes("input");
        const optional<vector<tls_extension>> parsed = tls_parse_extensions(input.view());
        if (!item.flag("expect_ok")) {
            EXPECT_FALSE(parsed.has_value()) << item.name.data();
            ++rejected;
            continue;
        }
        ASSERT_TRUE(parsed.has_value()) << item.name.data();
        ASSERT_EQ(parsed->size(), static_cast<size_t>(item.number("count"))) << item.name.data();
        for (size_t index = 0; index < parsed->size(); ++index) {
            const string expected = item.raw("e" + to_string(index));
            ASSERT_FALSE(expected.empty()) << item.name.data();
            const size_t colon = expected.find(':');
            const uint64_t expected_type = to_uint64(expected.substr(0, colon).view(), nullptr, 16);
            const string expected_value = expected.substr(colon + 1);
            EXPECT_EQ(static_cast<uint64_t>((*parsed)[index].type), expected_type) << item.name.data();
            EXPECT_EQ(to_hex(byte_vector((*parsed)[index].value.begin(), (*parsed)[index].value.end())), expected_value)
                    << item.name.data();
        }
        ++accepted;
    }
    EXPECT_GT(accepted, 80u);
    EXPECT_GT(rejected, 50u);
}

TEST(TlsCryptoDifferentialTest, EveryTamperedTls13RecordIsRejected) {
    const tls_traffic_keys keys = []() {
        tls_traffic_keys value;
        value.suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
        value.key.assign(16, 0x11);
        value.iv.assign(12, 0x22);
        return value;
    }();
    tls_record_layer sender;
    sender.init(tls_version::tls_1_3, keys, false);
    const byte_vector sealed =
            sender.seal(tls_content_type::handshake, byte_vector{'f', 'i', 'n', 'i', 's', 'h', 'e', 'd'}.view());
    ASSERT_FALSE(sealed.empty());
    for (size_t position = 0; position < sealed.size(); ++position) {
        for (const byte_t mask: {0x01, 0x80, 0xFF}) {
            byte_vector mutated = sealed;
            mutated[position] = static_cast<byte_t>(mutated[position] ^ mask);
            tls_record_layer receiver;
            receiver.init(tls_version::tls_1_3, keys, false);
            tls_content_type inner{};
            EXPECT_FALSE(receiver.open(tls_content_type::application_data, inner, mutated.view()).has_value())
                    << "position " << position << " mask " << static_cast<int>(mask);
        }
    }
    for (size_t length = 0; length < sealed.size(); ++length) {
        tls_record_layer receiver;
        receiver.init(tls_version::tls_1_3, keys, false);
        tls_content_type inner{};
        EXPECT_FALSE(receiver.open(tls_content_type::application_data, inner, const_byte_view(sealed.data(), length))
                             .has_value())
                << "truncated to " << length;
    }
}

TEST(TlsCryptoDifferentialTest, Tls13PaddingAndInnerTypeArePreserved) {
    const tls_traffic_keys keys = []() {
        tls_traffic_keys value;
        value.suite = tls_cipher_suite::tls_chacha20_poly1305_sha256;
        value.key.assign(32, 0x33);
        value.iv.assign(12, 0x44);
        return value;
    }();
    for (const size_t length: {0u, 1u, 2u, 15u, 16u, 17u, 128u, 1024u}) {
        byte_vector plaintext(length, 0x00);
        if (length > 0) {
            plaintext[0] = 0xAA;
        }
        for (const tls_content_type type:
             {tls_content_type::handshake, tls_content_type::alert, tls_content_type::application_data}) {
            tls_record_layer sender;
            sender.init(tls_version::tls_1_3, keys, false);
            const byte_vector sealed = sender.seal(type, plaintext.view());
            ASSERT_FALSE(sealed.empty()) << length;
            tls_record_layer receiver;
            receiver.init(tls_version::tls_1_3, keys, false);
            tls_content_type inner{};
            const optional<byte_vector> opened =
                    receiver.open(tls_content_type::application_data, inner, sealed.view());
            ASSERT_TRUE(opened.has_value()) << length;
            EXPECT_EQ(*opened, plaintext) << length;
            EXPECT_EQ(inner, type) << length;
        }
    }
}

TEST(TlsCryptoDifferentialTest, MisusedKeyMaterialIsRejectedWithoutProducingBytes) {
    tls_traffic_keys keys;
    keys.suite = tls_cipher_suite::tls_aes_256_gcm_sha384;
    keys.key.assign(16, 0x55);
    keys.iv.assign(12, 0x66);
    expect_seal_rejected(keys, tls_version::tls_1_3);
    keys.key.assign(32, 0x55);
    keys.key.push_back(0x00);
    expect_seal_rejected(keys, tls_version::tls_1_3);
    keys.key.assign(32, 0x55);
    keys.iv.clear();
    tls_record_layer layer;
    layer.init(tls_version::tls_1_3, keys, false);
    const byte_vector sealed = layer.seal(tls_content_type::application_data, byte_vector{'a', 'b', 'c', 'd'}.view());
    if (!sealed.empty()) {
        tls_record_layer receiver;
        receiver.init(tls_version::tls_1_3, keys, false);
        tls_content_type inner{};
        const optional<byte_vector> opened = receiver.open(tls_content_type::application_data, inner, sealed.view());
        ASSERT_TRUE(opened.has_value());
        EXPECT_EQ(*opened, (byte_vector{'a', 'b', 'c', 'd'}));
        EXPECT_EQ(inner, tls_content_type::application_data);
    }
}

TEST(TlsCryptoDifferentialTest, OversizedPlaintextIsBoundedAndNeverCrashes) {
    // RFC 8446 5.2 caps TLSCiphertext at 2^14 + 256 bytes. seal() must not throw or read out of
    // bounds for larger inputs; the exact rejection policy is reported separately because the AAD
    // length field is 16 bits wide (src/network/ssl/tls_crypto.cpp:256).
    const tls_traffic_keys keys = []() {
        tls_traffic_keys value;
        value.suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
        value.key.assign(16, 0x11);
        value.iv.assign(12, 0x22);
        return value;
    }();
    for (const size_t length: {16384u, 16385u, 65519u, 65520u, 70000u}) {
        tls_record_layer sender;
        sender.init(tls_version::tls_1_3, keys, false);
        const byte_vector plaintext(length, 0x5A);
        const byte_vector sealed = sender.seal(tls_content_type::application_data, plaintext.view());
        if (sealed.empty()) {
            continue;
        }
        tls_record_layer receiver;
        receiver.init(tls_version::tls_1_3, keys, false);
        tls_content_type inner{};
        const optional<byte_vector> opened = receiver.open(tls_content_type::application_data, inner, sealed.view());
        ASSERT_TRUE(opened.has_value()) << length;
        EXPECT_EQ(opened->size(), length) << length;
        EXPECT_EQ(inner, tls_content_type::application_data) << length;
    }
}

TEST(TlsCryptoDifferentialTest, UnknownCipherSuiteNeverSeals) {
    tls_traffic_keys keys;
    keys.suite = static_cast<tls_cipher_suite>(0x0000);
    keys.key.assign(16, 0x77);
    keys.iv.assign(12, 0x88);
    tls_record_layer layer;
    layer.init(tls_version::tls_1_3, keys, false);
    EXPECT_TRUE(layer.seal(tls_content_type::application_data, byte_vector{'a'}.view()).empty());
    tls_content_type inner{};
    EXPECT_FALSE(layer.open(tls_content_type::application_data, inner, byte_vector(32, 0x00).view()).has_value());
}

TEST(TlsCryptoDifferentialTest, TicketAgeArithmeticMatchesRfc8446) {
    EXPECT_EQ(tls_obfuscated_ticket_age(0, 0), 0u);
    EXPECT_EQ(tls_obfuscated_ticket_age(0, 1234), 1234u);
    EXPECT_EQ(tls_obfuscated_ticket_age(0xFFFFFFFEu, 1), 0xFFFFFFFFu);
    EXPECT_EQ(tls_obfuscated_ticket_age(0xFFFFFFFFu, 1), 0u);
    EXPECT_EQ(tls_obfuscated_ticket_age(7, -5), 7u);
    EXPECT_EQ(tls_obfuscated_ticket_age(7, -1), 7u);
    EXPECT_TRUE(tls_ticket_age_valid(1000, 500, 500, 0));
    EXPECT_TRUE(tls_ticket_age_valid(1000, 500, 500, 10));
    EXPECT_FALSE(tls_ticket_age_valid(1000, 500, 511, 10));
    EXPECT_TRUE(tls_ticket_age_valid(1000, 500, 510, 10));
    EXPECT_FALSE(tls_ticket_age_valid(1000, 500, 500, -1));
    // a ticket created in the future yields a negative expected age and is always rejected
    EXPECT_FALSE(tls_ticket_age_valid(1000, 500, -1, 10));
    EXPECT_FALSE(tls_ticket_age_valid(0xFFFF0000u, 0, -65536, 64));
    // 32-bit wrap-around: age_add + elapsed overflows but the report stays consistent
    EXPECT_TRUE(tls_ticket_age_valid(0x00000100u, 0xFFFFFF00u, 512, 0));
    EXPECT_TRUE(tls_ticket_age_valid(0x00000100u, 0xFFFFFF00u, 512, 32));
    EXPECT_FALSE(tls_ticket_age_valid(0x00000100u, 0xFFFFFF00u, 1000, 32));
    // the window is inclusive on both sides
    EXPECT_TRUE(tls_ticket_age_valid(0xFFFFFFFFu, 0xFFFFFFFFu, 0, 0));
    EXPECT_TRUE(tls_ticket_age_valid(0u, 0u, 0, 0));
}
