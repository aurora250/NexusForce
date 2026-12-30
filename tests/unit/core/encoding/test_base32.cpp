#include <NeForce/core/encoding/base32.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(Base32Test, EncodeRfc4648Vectors) {
    EXPECT_EQ(base32::encode(const_byte_view{}), string(""));
    EXPECT_EQ(base32::encode(const_byte_view{reinterpret_cast<const byte_t*>("f"), 1}), string("MY======"));
    EXPECT_EQ(base32::encode(const_byte_view{reinterpret_cast<const byte_t*>("fo"), 2}), string("MZXQ===="));
    EXPECT_EQ(base32::encode(const_byte_view{reinterpret_cast<const byte_t*>("foo"), 3}), string("MZXW6==="));
    EXPECT_EQ(base32::encode(const_byte_view{reinterpret_cast<const byte_t*>("foob"), 4}), string("MZXW6YQ="));
    EXPECT_EQ(base32::encode(const_byte_view{reinterpret_cast<const byte_t*>("fooba"), 5}), string("MZXW6YTB"));
    EXPECT_EQ(base32::encode(const_byte_view{reinterpret_cast<const byte_t*>("foobar"), 6}),
              string("MZXW6YTBOI======"));
}

TEST(Base32Test, DecodeRfc4648Vectors) {
    EXPECT_EQ(base32_decode(string_view{"MY======"}), string("f"));
    EXPECT_EQ(base32_decode(string_view{"MZXQ===="}), string("fo"));
    EXPECT_EQ(base32_decode(string_view{"MZXW6==="}), string("foo"));
    EXPECT_EQ(base32_decode(string_view{"MZXW6YQ="}), string("foob"));
    EXPECT_EQ(base32_decode(string_view{"MZXW6YTB"}), string("fooba"));
    EXPECT_EQ(base32_decode(string_view{"MZXW6YTBOI======"}), string("foobar"));
}

TEST(Base32Test, RoundTripAllLengths) {
    for (size_t len = 0; len < 40; ++len) {
        byte_vector input;
        for (size_t i = 0; i < len; ++i) {
            input.push_back(static_cast<byte_t>(i * 37 + 11));
        }
        const string encoded = base32_encode(input);
        EXPECT_EQ(base32::decode(encoded.view()), input);
    }
}

TEST(Base32Test, DecodeIsCaseInsensitive) {
    EXPECT_EQ(base32_decode(string_view{"mzxw6ytboi======"}), string("foobar"));
    EXPECT_EQ(base32_decode(string_view{"MzXw6YtBoI======"}), string("foobar"));
}

TEST(Base32Test, DecodeIgnoresWhitespace) {
    EXPECT_EQ(base32_decode(string_view{"MZXW 6YTB OI==\n===="}), string("foobar"));
}

TEST(Base32Test, DecodeAcceptsMissingPadding) {
    EXPECT_EQ(base32_decode(string_view{"MY"}), string("f"));
    EXPECT_EQ(base32_decode(string_view{"MZXQ"}), string("fo"));
    EXPECT_EQ(base32_decode(string_view{"MZXW6"}), string("foo"));
    EXPECT_EQ(base32_decode(string_view{"MZXW6YQ"}), string("foob"));
    EXPECT_EQ(base32_decode(string_view{"MZXW6YTBOI"}), string("foobar"));
}

TEST(Base32Test, DecodeInvalidCharacterThrows) {
    EXPECT_THROW(base32_decode(string_view{"MZXW6YT!"}), value_exception);
    EXPECT_THROW(base32_decode(string_view{"MZXW6YT0"}), value_exception);
}

TEST(Base32Test, DecodeInvalidLengthThrows) {
    EXPECT_THROW(base32_decode(string_view{"M"}), value_exception);
    EXPECT_THROW(base32_decode(string_view{"MZX"}), value_exception);
    EXPECT_THROW(base32_decode(string_view{"MZXW6Y"}), value_exception);
}

TEST(Base32Test, DecodeInvalidPaddingThrows) {
    EXPECT_THROW(base32_decode(string_view{"MY=====A"}), value_exception);
    EXPECT_THROW(base32_decode(string_view{"MY====="}), value_exception);
    EXPECT_THROW(base32_decode(string_view{"MY======="}), value_exception);
}

TEST(Base32Test, HexEncodeRfc4648Vectors) {
    EXPECT_EQ(base32::encode_hex(const_byte_view{}), string(""));
    EXPECT_EQ(base32::encode_hex(const_byte_view{reinterpret_cast<const byte_t*>("f"), 1}), string("CO======"));
    EXPECT_EQ(base32::encode_hex(const_byte_view{reinterpret_cast<const byte_t*>("fo"), 2}), string("CPNG===="));
    EXPECT_EQ(base32::encode_hex(const_byte_view{reinterpret_cast<const byte_t*>("foo"), 3}), string("CPNMU==="));
    EXPECT_EQ(base32::encode_hex(const_byte_view{reinterpret_cast<const byte_t*>("foob"), 4}), string("CPNMUOG="));
    EXPECT_EQ(base32::encode_hex(const_byte_view{reinterpret_cast<const byte_t*>("fooba"), 5}), string("CPNMUOJ1"));
    EXPECT_EQ(base32::encode_hex(const_byte_view{reinterpret_cast<const byte_t*>("foobar"), 6}),
              string("CPNMUOJ1E8======"));
}

TEST(Base32Test, HexDecodeRoundTrip) {
    const byte_t data[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    const const_byte_view view{data, sizeof(data)};
    const byte_vector expected{data, sizeof(data)};
    EXPECT_EQ(base32::decode_hex(base32::encode_hex(view).view()), expected);
}

TEST(Base32Test, HexDecodeRejectsStandardAlphabet) {
    EXPECT_THROW(base32_hex_decode(string_view{"MZXW6YTBOI======"}), value_exception);
}

TEST(Base32Test, HexDecodesMixedCaseUnpaddedBytesAndRejectsInternalPadding) {
    const byte_vector expected{'f', 'o', 'o', 'b', 'a', 'r'};
    EXPECT_EQ(base32::decode_hex("cPnMuOj1 e8\r\n"), expected);
    EXPECT_THROW(base32::decode_hex("CPNM=OJ1E8======"), value_exception);
    EXPECT_THROW(base32::decode_hex("CPNMUOJ1E8====="), value_exception);
}

TEST(Base32Test, RejectsPaddingAfterCompleteGroupAndDataAfterPaddedGroup) {
    EXPECT_THROW(base32_decode("MZXW6YTB========"), value_exception);
    EXPECT_THROW(base32_decode("MY======MZXW6YTB"), value_exception);
    EXPECT_EQ(base32_decode(" \t\r\n"), "");
}

TEST(Base32Test, ConvenienceWrappersCoverAllInputTypes) {
    const byte_vector data{static_cast<byte_t>('f'), static_cast<byte_t>('o'), static_cast<byte_t>('o')};
    EXPECT_EQ(base32_encode(data), "MZXW6===");
    EXPECT_EQ(base32_encode(string_view("foo")), "MZXW6===");
    EXPECT_EQ(base32_encode(string("foo")), "MZXW6===");
    EXPECT_EQ(base32_encode(const_byte_view()), "");
    EXPECT_EQ(base32_encode(byte_vector{}), "");
    EXPECT_EQ(base32_decode("MZXW6==="), "foo");
    EXPECT_EQ(base32_decode(""), "");
    EXPECT_EQ(base32_hex_encode(data.view()), "CPNMU===");
    EXPECT_EQ(base32_hex_decode("CPNMU==="), data);
    EXPECT_EQ(base32_hex_decode(""), byte_vector{});
    EXPECT_THROW(static_cast<void>(base32_decode("!!!!")), value_exception);
    EXPECT_THROW(static_cast<void>(base32_hex_decode("MZXW6===")), value_exception);
}

TEST(Base32Test, RejectsCharactersBetweenAlphabetRanges) {
    for (const char c: {'1', '8', ':', '~', '@', '['}) {
        string encoded("MZXW6YT");
        encoded.push_back(c);
        EXPECT_THROW(base32_decode(encoded.view()), value_exception) << c;
    }
    for (const char c: {'!', ':', 'W', 'w', '~', '@', '['}) {
        string encoded("CPNMUOJ");
        encoded.push_back(c);
        EXPECT_THROW(base32_hex_decode(encoded.view()), value_exception) << c;
    }
}

TEST(Base32Test, RejectsAllPaddingInput) {
    EXPECT_THROW(base32_decode(string_view{"========"}), value_exception);
    EXPECT_THROW(base32_hex_decode(string_view{"========"}), value_exception);
}

TEST(Base32Test, HexDecodeAcceptsLowercaseAlphabetBoundaries) {
    const char upper[] = "0123456789ABCDEFGHIJKLMNOPQRSTUV";
    const char lower[] = "0123456789abcdefghijklmnopqrstuv";
    const string_view upper_view{upper, 32};
    const string_view lower_view{lower, 32};
    const byte_vector expected = base32::decode_hex(upper_view);
    EXPECT_EQ(expected.size(), static_cast<size_t>(20));
    EXPECT_EQ(base32::decode_hex(lower_view), expected);
}
