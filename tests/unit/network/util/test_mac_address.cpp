#include <NeForce/network/util/mac_address.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class MacAddressTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(MacAddressTest, DefaultConstructor) {
    mac_address mac;
    const auto& bytes = mac.bytes();
    for (size_t i = 0; i < mac_address::mac_len; ++i) {
        EXPECT_EQ(bytes[i], byte_t(0));
    }
}

TEST_F(MacAddressTest, ConstructorFromPointer) {
    byte_t data[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    mac_address mac(data);
    const auto& bytes = mac.bytes();
    for (size_t i = 0; i < 6; ++i) {
        EXPECT_EQ(bytes[i], data[i]);
    }
}

TEST_F(MacAddressTest, ConstructorFromArray) {
    mac_address::bytes_type data;
    data[0] = byte_t(0xAA);
    data[1] = byte_t(0xBB);
    data[2] = byte_t(0xCC);
    data[3] = byte_t(0xDD);
    data[4] = byte_t(0xEE);
    data[5] = byte_t(0xFF);
    mac_address mac(data);
    const auto& bytes = mac.bytes();
    for (size_t i = 0; i < 6; ++i) {
        EXPECT_EQ(bytes[i], data[i]);
    }
}

TEST_F(MacAddressTest, BytesAccessor) {
    byte_t data[6] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06};
    mac_address mac(data);
    const auto& bytes = mac.bytes();
    EXPECT_EQ(bytes.size(), 6u);
    EXPECT_EQ(bytes[0], byte_t(0x01));
    EXPECT_EQ(bytes[1], byte_t(0x02));
    EXPECT_EQ(bytes[2], byte_t(0x03));
    EXPECT_EQ(bytes[3], byte_t(0x04));
    EXPECT_EQ(bytes[4], byte_t(0x05));
    EXPECT_EQ(bytes[5], byte_t(0x06));
}

TEST_F(MacAddressTest, MacLenConstant) { EXPECT_EQ(mac_address::mac_len, 6u); }

TEST_F(MacAddressTest, ParseValidColonSeparated) {
    auto result = mac_address::parse("00:11:22:33:44:55");
    EXPECT_TRUE(result.has_value());
    const auto& bytes = result->bytes();
    EXPECT_EQ(bytes[0], byte_t(0x00));
    EXPECT_EQ(bytes[1], byte_t(0x11));
    EXPECT_EQ(bytes[2], byte_t(0x22));
    EXPECT_EQ(bytes[3], byte_t(0x33));
    EXPECT_EQ(bytes[4], byte_t(0x44));
    EXPECT_EQ(bytes[5], byte_t(0x55));
}

TEST_F(MacAddressTest, ParseValidDashSeparated) {
    auto result = mac_address::parse("AA-BB-CC-DD-EE-FF");
    EXPECT_TRUE(result.has_value());
    const auto& bytes = result->bytes();
    EXPECT_EQ(bytes[0], byte_t(0xAA));
    EXPECT_EQ(bytes[1], byte_t(0xBB));
    EXPECT_EQ(bytes[2], byte_t(0xCC));
    EXPECT_EQ(bytes[3], byte_t(0xDD));
    EXPECT_EQ(bytes[4], byte_t(0xEE));
    EXPECT_EQ(bytes[5], byte_t(0xFF));
}

TEST_F(MacAddressTest, ParseValidMixedCase) {
    auto result = mac_address::parse("a1:B2:c3:D4:e5:F6");
    EXPECT_TRUE(result.has_value());
    const auto& bytes = result->bytes();
    EXPECT_EQ(bytes[0], byte_t(0xA1));
    EXPECT_EQ(bytes[1], byte_t(0xB2));
    EXPECT_EQ(bytes[2], byte_t(0xC3));
    EXPECT_EQ(bytes[3], byte_t(0xD4));
    EXPECT_EQ(bytes[4], byte_t(0xE5));
    EXPECT_EQ(bytes[5], byte_t(0xF6));
}

TEST_F(MacAddressTest, ParseAllZeros) {
    auto result = mac_address::parse("00:00:00:00:00:00");
    EXPECT_TRUE(result.has_value());
    const auto& bytes = result->bytes();
    for (size_t i = 0; i < 6; ++i) {
        EXPECT_EQ(bytes[i], byte_t(0x00));
    }
}

TEST_F(MacAddressTest, ParseAllOnes) {
    auto result = mac_address::parse("FF:FF:FF:FF:FF:FF");
    EXPECT_TRUE(result.has_value());
    const auto& bytes = result->bytes();
    for (size_t i = 0; i < 6; ++i) {
        EXPECT_EQ(bytes[i], byte_t(0xFF));
    }
}

TEST_F(MacAddressTest, ParseTooShort) {
    auto result = mac_address::parse("00:11:22:33:44");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ParseTooLong) {
    auto result = mac_address::parse("00:11:22:33:44:55:66");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ParseEmptyString) {
    auto result = mac_address::parse("");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ParseInvalidSeparator) {
    auto result = mac_address::parse("00/11/22/33/44/55");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ParseMixedSeparators) {
    auto result = mac_address::parse("00:11-22:33-44:55");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ParseInvalidHexCharacter) {
    auto result = mac_address::parse("0G:11:22:33:44:55");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ParseInvalidLowerHexCharacter) {
    auto result = mac_address::parse("0g:11:22:33:44:55");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ParseInvalidSecondDigit) {
    auto result = mac_address::parse("00:1Z:22:33:44:55");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ParseInvalidSingleOctet) {
    auto result = mac_address::parse("0:11:22:33:44:55");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ParseInvalidThreeOctets) {
    auto result = mac_address::parse("000:11:22:33:44:55");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ParseNoSeparators) {
    auto result = mac_address::parse("001122334455");
    EXPECT_TRUE(result.has_value());
    const auto& bytes = result->bytes();
    EXPECT_EQ(bytes[0], byte_t(0x00));
    EXPECT_EQ(bytes[1], byte_t(0x11));
    EXPECT_EQ(bytes[2], byte_t(0x22));
    EXPECT_EQ(bytes[3], byte_t(0x33));
    EXPECT_EQ(bytes[4], byte_t(0x44));
    EXPECT_EQ(bytes[5], byte_t(0x55));
}

TEST_F(MacAddressTest, ParseDotSeparated) {
    auto result = mac_address::parse("00.11.22.33.44.55");
    EXPECT_TRUE(result.has_value());
    const auto& bytes = result->bytes();
    EXPECT_EQ(bytes[0], byte_t(0x00));
    EXPECT_EQ(bytes[1], byte_t(0x11));
    EXPECT_EQ(bytes[2], byte_t(0x22));
    EXPECT_EQ(bytes[3], byte_t(0x33));
    EXPECT_EQ(bytes[4], byte_t(0x44));
    EXPECT_EQ(bytes[5], byte_t(0x55));
}

TEST_F(MacAddressTest, ParseNoSeparatorsInvalidLength) {
    EXPECT_FALSE(mac_address::parse("00112233445").has_value());
    EXPECT_FALSE(mac_address::parse("0011223344556").has_value());
}

TEST_F(MacAddressTest, ParseNoSeparatorsInvalidHex) { EXPECT_FALSE(mac_address::parse("0G1122334455").has_value()); }

TEST_F(MacAddressTest, ParseNoSeparatorsMixedCase) {
    auto result = mac_address::parse("a1B2c3D4e5F6");
    EXPECT_TRUE(result.has_value());
    const auto& bytes = result->bytes();
    EXPECT_EQ(bytes[0], byte_t(0xA1));
    EXPECT_EQ(bytes[1], byte_t(0xB2));
    EXPECT_EQ(bytes[2], byte_t(0xC3));
    EXPECT_EQ(bytes[3], byte_t(0xD4));
    EXPECT_EQ(bytes[4], byte_t(0xE5));
    EXPECT_EQ(bytes[5], byte_t(0xF6));
}

TEST_F(MacAddressTest, ParseNonHexCharacters) {
    auto result = mac_address::parse("hello world test!!");
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, ToStringLowercaseInput) {
    auto result = mac_address::parse("0a:1b:2c:3d:4e:5f");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(result->to_string(), "0A:1B:2C:3D:4E:5F");
}

TEST_F(MacAddressTest, ToStringUppercaseInput) {
    auto result = mac_address::parse("0A:1B:2C:3D:4E:5F");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(result->to_string(), "0A:1B:2C:3D:4E:5F");
}

TEST_F(MacAddressTest, ToStringAllZeros) {
    auto result = mac_address::parse("00:00:00:00:00:00");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(result->to_string(), "00:00:00:00:00:00");
}

TEST_F(MacAddressTest, ToStringAllOnes) {
    auto result = mac_address::parse("FF:FF:FF:FF:FF:FF");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(result->to_string(), "FF:FF:FF:FF:FF:FF");
}

TEST_F(MacAddressTest, ToStringFromDefaultConstructor) {
    mac_address mac;
    EXPECT_EQ(mac.to_string(), "00:00:00:00:00:00");
}

TEST_F(MacAddressTest, ToStringFromPointerConstructor) {
    byte_t data[6] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC};
    mac_address mac(data);
    EXPECT_EQ(mac.to_string(), "12:34:56:78:9A:BC");
}

TEST_F(MacAddressTest, EqualitySameAddress) {
    auto mac1 = mac_address::parse("00:11:22:33:44:55");
    auto mac2 = mac_address::parse("00:11:22:33:44:55");
    EXPECT_TRUE(mac1.has_value());
    EXPECT_TRUE(mac2.has_value());
    EXPECT_TRUE(*mac1 == *mac2);
    EXPECT_FALSE(*mac1 != *mac2);
}

TEST_F(MacAddressTest, EqualityDifferentAddress) {
    auto mac1 = mac_address::parse("00:11:22:33:44:55");
    auto mac2 = mac_address::parse("AA:BB:CC:DD:EE:FF");
    EXPECT_TRUE(mac1.has_value());
    EXPECT_TRUE(mac2.has_value());
    EXPECT_FALSE(*mac1 == *mac2);
    EXPECT_TRUE(*mac1 != *mac2);
}

TEST_F(MacAddressTest, EqualityOneByteDifferent) {
    auto mac1 = mac_address::parse("00:11:22:33:44:55");
    auto mac2 = mac_address::parse("00:11:22:33:44:56");
    EXPECT_TRUE(mac1.has_value());
    EXPECT_TRUE(mac2.has_value());
    EXPECT_FALSE(*mac1 == *mac2);
    EXPECT_TRUE(*mac1 != *mac2);
}

TEST_F(MacAddressTest, EqualityDefaultConstructed) {
    mac_address mac1;
    mac_address mac2;
    EXPECT_TRUE(mac1 == mac2);
    EXPECT_FALSE(mac1 != mac2);
}

TEST_F(MacAddressTest, EqualitySamePointerConstructed) {
    byte_t data[6] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06};
    mac_address mac1(data);
    mac_address mac2(data);
    EXPECT_TRUE(mac1 == mac2);
}

TEST_F(MacAddressTest, EqualityDifferentCaseParsed) {
    auto mac1 = mac_address::parse("aa:bb:cc:dd:ee:ff");
    auto mac2 = mac_address::parse("AA:BB:CC:DD:EE:FF");
    EXPECT_TRUE(mac1.has_value());
    EXPECT_TRUE(mac2.has_value());
    EXPECT_TRUE(*mac1 == *mac2);
}

TEST_F(MacAddressTest, InequalityOperator) {
    auto mac1 = mac_address::parse("00:11:22:33:44:55");
    auto mac2 = mac_address::parse("FF:EE:DD:CC:BB:AA");
    EXPECT_TRUE(mac1.has_value());
    EXPECT_TRUE(mac2.has_value());
    EXPECT_TRUE(*mac1 != *mac2);
    EXPECT_FALSE(*mac1 == *mac2);
}

TEST_F(MacAddressTest, RoundtripParseAndToString) {
    string_view original = "01:23:45:67:89:AB";
    auto result = mac_address::parse(original);
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(result->to_string(), original);
}

TEST_F(MacAddressTest, RoundtripDashSeparator) {
    string_view original = "01-23-45-67-89-AB";
    auto result = mac_address::parse(original);
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(result->to_string(), "01:23:45:67:89:AB");
}

TEST_F(MacAddressTest, ParseBroadcastAddress) {
    auto result = mac_address::parse("ff:ff:ff:ff:ff:ff");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(result->to_string(), "FF:FF:FF:FF:FF:FF");
}

TEST_F(MacAddressTest, ParseMulticastAddress) {
    auto result = mac_address::parse("01:00:5E:00:00:01");
    EXPECT_TRUE(result.has_value());
    const auto& bytes = result->bytes();
    EXPECT_EQ(bytes[0], byte_t(0x01));
    EXPECT_EQ(bytes[1], byte_t(0x00));
    EXPECT_EQ(bytes[2], byte_t(0x5E));
}

TEST_F(MacAddressTest, ParseLeadingZeros) {
    auto result = mac_address::parse("00:01:02:03:04:05");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(result->to_string(), "00:01:02:03:04:05");
}

TEST_F(MacAddressTest, InvalidIpAddressForArpParse) {
    ip_address ip;
    auto result = mac_address::parse(ip);
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, InvalidIpv6AddressForArpParse) {
    auto ip = ip_address::parse("::1", ports::undef);
    EXPECT_TRUE(ip.has_value());
    auto result = mac_address::parse(*ip);
    EXPECT_FALSE(result.has_value());
}

TEST_F(MacAddressTest, CopyAssignment) {
    auto mac1 = mac_address::parse("00:11:22:33:44:55");
    EXPECT_TRUE(mac1.has_value());
    mac_address mac2 = *mac1;
    EXPECT_TRUE(*mac1 == mac2);
}

TEST_F(MacAddressTest, MoveConstructor) {
    auto mac1 = mac_address::parse("00:11:22:33:44:55");
    EXPECT_TRUE(mac1.has_value());
    mac_address mac2(move(*mac1));
    EXPECT_EQ(mac2.to_string(), "00:11:22:33:44:55");
}

TEST_F(MacAddressTest, MoveAssignment) {
    auto mac1 = mac_address::parse("AA:BB:CC:DD:EE:FF");
    EXPECT_TRUE(mac1.has_value());
    mac_address mac2;
    mac2 = move(*mac1);
    EXPECT_EQ(mac2.to_string(), "AA:BB:CC:DD:EE:FF");
}
