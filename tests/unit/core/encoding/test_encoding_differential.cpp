#include <NeForce/core/encoding/base32.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/encoding/percent.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <helper/vector_fixture.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(EncodingDifferential, ReferenceVectors) {
    const test::fixture vectors("encoding/encoding_differential.json");
    const json_value& root = vectors.root();
    const json_value& inputs = test::member_or_throw(root, "inputs");
    const json_value& cases = test::member_or_throw(root, "cases");
    ASSERT_TRUE(cases.is_array());
    ASSERT_GT(cases.as_array().size(), 120U);

    for (const json_value& c: cases.as_array()) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const string algo = test::as_text(test::member_or_throw(c, "algo"));
        const string input_id = test::as_text(test::member_or_throw(c, "in"));
        const json_value* input = inputs.as_object().get_member(input_id.view());
        ASSERT_NE(input, nullptr);
        const byte_vector data = test::bytes_of(*input);

        if (algo == "base64") {
            const string std_encoding = test::as_text(test::member_or_throw(c, "std"));
            const string url_encoding = test::as_text(test::member_or_throw(c, "url"));
            const string url_padded = test::as_text(test::member_or_throw(c, "url_pad"));
            EXPECT_EQ(base64::encode(data.view()), std_encoding);
            EXPECT_EQ(base64::encode_url(data.view(), false), url_encoding);
            EXPECT_EQ(base64::encode_url(data.view(), true), url_padded);
            test::expect_bytes(base64::decode(std_encoding.view()), data, id + " std decode");
            test::expect_bytes(base64::decode_url(url_encoding.view()), data, id + " url decode");
            test::expect_bytes(base64::decode_url(url_padded.view()), data, id + " url pad decode");
        } else if (algo == "base32") {
            const string encoding = test::as_text(test::member_or_throw(c, "std"));
            const string hex_encoding = test::as_text(test::member_or_throw(c, "hex"));
            EXPECT_EQ(base32::encode(data.view()), encoding);
            EXPECT_EQ(base32::encode_hex(data.view()), hex_encoding);
            test::expect_bytes(base32::decode(encoding.view()), data, id + " std decode");
            test::expect_bytes(base32::decode_hex(hex_encoding.view()), data, id + " hex decode");
            string unpadded = encoding;
            unpadded.trim_right_if(charset::from_char('='));
            test::expect_bytes(base32::decode(unpadded.view()), data, id + " unpadded decode");
            string lowered = encoding;
            for (char& ch: lowered) {
                ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
            }
            test::expect_bytes(base32::decode(lowered.view()), data, id + " lowercase decode");
        } else if (algo == "percent") {
            const string encoded = test::as_text(test::member_or_throw(c, "enc"));
            const string keep_slash = test::as_text(test::member_or_throw(c, "keep_slash"));
            const string form = test::as_text(test::member_or_throw(c, "form"));
            EXPECT_EQ(percent::encode(data.view(), true), encoded);
            EXPECT_EQ(percent::encode(data.view(), false), keep_slash);
            EXPECT_EQ(percent::encode_form(data.view()), form);
            test::expect_bytes(percent::decode(encoded.view()), data, id + " decode");
            const optional<byte_vector> tolerant = percent::try_decode(encoded.view());
            ASSERT_TRUE(tolerant.has_value());
            test::expect_bytes(*tolerant, data, id + " try_decode");
        } else if (algo == "hex") {
            const string lower = test::as_text(test::member_or_throw(c, "lower"));
            const string upper = test::as_text(test::member_or_throw(c, "upper"));
            EXPECT_EQ(to_hex(data.view(), hex_case::lower), lower);
            EXPECT_EQ(to_hex(data.view(), hex_case::upper), upper);
            test::expect_bytes(test::hex_bytes(lower), data, id + " from_hex lower");
            test::expect_bytes(test::hex_bytes(upper), data, id + " from_hex upper");
        } else {
            FAIL() << "unknown encoding " << algo.data();
        }
    }
}

TEST(EncodingDifferential, MalformedInputsAreRejected) {
    const test::fixture vectors("encoding/encoding_differential.json");
    const json_value& invalid = test::member_or_throw(vectors.root(), "invalid");

    for (const json_value& text: test::member_or_throw(invalid, "base64").as_array()) {
        const string value = test::as_text(text);
        SCOPED_TRACE(("base64: " + value).data());
        EXPECT_THROW(base64::decode(string_view(value.data(), value.size())), value_exception);
    }
    for (const json_value& text: test::member_or_throw(invalid, "base64url").as_array()) {
        const string value = test::as_text(text);
        SCOPED_TRACE(("base64url: " + value).data());
        EXPECT_THROW(base64::decode_url(string_view(value.data(), value.size())), value_exception);
    }
    for (const json_value& text: test::member_or_throw(invalid, "base32").as_array()) {
        const string value = test::as_text(text);
        SCOPED_TRACE(("base32: " + value).data());
        EXPECT_THROW(base32::decode(string_view(value.data(), value.size())), value_exception);
    }
    for (const json_value& text: test::member_or_throw(invalid, "base32hex").as_array()) {
        const string value = test::as_text(text);
        SCOPED_TRACE(("base32hex: " + value).data());
        EXPECT_THROW(base32::decode_hex(string_view(value.data(), value.size())), value_exception);
    }
    for (const json_value& text: test::member_or_throw(invalid, "percent").as_array()) {
        const string value = test::as_text(text);
        SCOPED_TRACE(("percent: " + value).data());
        EXPECT_THROW(percent::decode(string_view(value.data(), value.size())), value_exception);
        EXPECT_FALSE(percent::try_decode(string_view(value.data(), value.size())).has_value());
    }
    for (const json_value& text: test::member_or_throw(invalid, "hex").as_array()) {
        const string value = test::as_text(text);
        SCOPED_TRACE(("hex: " + value).data());
        EXPECT_FALSE(from_hex(string_view(value.data(), value.size())).has_value());
        byte_vector output(3, 0xEE);
        EXPECT_FALSE(from_hex(string_view(value.data(), value.size()), output));
        EXPECT_EQ(output, byte_vector(3, 0xEE));
    }
}

TEST(EncodingDifferential, WhitespaceAndAlphabetTolerance) {
    const byte_vector data = test::pattern_bytes(0x31, 300);
    const string encoded = base64::encode(data.view());
    string spaced;
    for (size_t i = 0; i < encoded.size(); ++i) {
        spaced.push_back(encoded[i]);
        if (i % 5 == 4) {
            spaced += " \t\r\n";
        }
    }
    test::expect_bytes(base64::decode(string_view(spaced.data(), spaced.size())), data, "base64 with whitespace");

    const byte_vector url_data = {0xFB, 0xFF, 0xFE, 0x00, 0x01};
    const string std_encoding = base64::encode(url_data.view());
    ASSERT_NE(std_encoding.find('+'), string::npos);
    test::expect_bytes(base64::decode(string_view(std_encoding.data(), std_encoding.size())), url_data,
                       "standard alphabet roundtrip");
    const string url_encoding = base64::encode_url(url_data.view());
    test::expect_bytes(base64::decode_url(string_view(url_encoding.data(), url_encoding.size())), url_data,
                       "urL alphabet roundtrip");

    test::expect_bytes(base64::decode_url(string_view("Zg", 2)), byte_vector{'f'}, "unpadded base64url");
    test::expect_bytes(base64::decode_url(string_view("Zg==", 4)), byte_vector{'f'}, "padded base64url");

    const string lower32 = "mzxw6ytboi";
    test::expect_bytes(base32::decode(string_view(lower32.data(), lower32.size())), test::hex_bytes("666f6f626172"),
                       "lowercase unpadded base32");
}

TEST(EncodingDifferential, PercentDecoderSemantics) {
    const string plus = "a+b";
    test::expect_bytes(percent::decode(string_view(plus.data(), plus.size())), byte_vector{'a', '+', 'b'},
                       "strict percent keeps plus");
    EXPECT_EQ(percent::decode_tolerant(string_view(plus.data(), plus.size())), "a b");

    const char* malformed[] = {"100%", "%ZZ", "a%2", "%", "%G0"};
    for (const char* text: malformed) {
        SCOPED_TRACE(text);
        EXPECT_EQ(percent::decode_tolerant(string_view(text)), string(text));
    }
    EXPECT_EQ(percent::decode_tolerant(string_view("a%20b")), "a b");
    EXPECT_EQ(percent::decode_tolerant(string_view("%41%42%43")), "ABC");
}

TEST(EncodingDifferential, EmptyInputs) {
    EXPECT_EQ(base64::encode(const_byte_view{}), "");
    EXPECT_TRUE(base64::decode(string_view{}).empty());
    EXPECT_TRUE(base64::decode_url(string_view{}).empty());
    EXPECT_EQ(base32::encode(const_byte_view{}), "");
    EXPECT_TRUE(base32::decode(string_view{}).empty());
    EXPECT_EQ(percent::encode(const_byte_view{}), "");
    EXPECT_TRUE(percent::decode(string_view{}).empty());
    EXPECT_TRUE(percent::try_decode(string_view{}).has_value());
    EXPECT_EQ(to_hex(const_byte_view{}), "");
    const optional<byte_vector> empty_hex = from_hex(string_view{});
    ASSERT_TRUE(empty_hex.has_value());
    EXPECT_TRUE(empty_hex->empty());
}
