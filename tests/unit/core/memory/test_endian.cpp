#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/memory/weak_ptr.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    template <typename T>
    void test_host_network_round_trip(T val) {
        T net = endian::host_to_network(val);
        T host = endian::network_to_host(net);
        EXPECT_EQ(host, val);
    }
} // namespace


TEST(EndianConstantsTest, LittleAndBigAreOpposite) { EXPECT_EQ(endian::is_little_endian, !endian::is_big_endian); }

TEST(EndianConstantsTest, RuntimeMatchesCompileTime) {
    EXPECT_EQ(endian::is_little_endian_runtime(), endian::is_little_endian);
}

TEST(ByteswapTest, Uint16) {
    EXPECT_EQ(endian::byteswap16(0x1234), 0x3412);
    EXPECT_EQ(endian::byteswap16(0x0000), 0x0000);
    EXPECT_EQ(endian::byteswap16(0xFFFF), 0xFFFF);
}

TEST(ByteswapTest, Uint32) {
    EXPECT_EQ(endian::byteswap32(0x12345678), 0x78563412);
    EXPECT_EQ(endian::byteswap32(0x00000000), 0x00000000);
    EXPECT_EQ(endian::byteswap32(0xFFFFFFFF), 0xFFFFFFFF);
}

TEST(ByteswapTest, Uint64) {
    EXPECT_EQ(endian::byteswap64(0x0123456789ABCDEF), 0xEFCDAB8967452301);
    EXPECT_EQ(endian::byteswap64(0x0000000000000000), 0x0000000000000000);
    EXPECT_EQ(endian::byteswap64(0xFFFFFFFFFFFFFFFF), 0xFFFFFFFFFFFFFFFF);
}

TEST(SwapEndianTest, Uint16) {
    uint16_t val = 0xABCD;
    EXPECT_EQ(endian::swap_endian(val), endian::byteswap16(val));
}

TEST(SwapEndianTest, Uint32) {
    uint32_t val = 0x12345678;
    EXPECT_EQ(endian::swap_endian(val), endian::byteswap32(val));
}

TEST(SwapEndianTest, Uint64) {
    uint64_t val = 0x0123456789ABCDEF;
    EXPECT_EQ(endian::swap_endian(val), endian::byteswap64(val));
}

TEST(HostNetworkTest, RoundTrip) {
    test_host_network_round_trip<uint16_t>(0x1234);
    test_host_network_round_trip<uint32_t>(0x12345678);
    test_host_network_round_trip<uint64_t>(0x0123456789ABCDEF);
}

TEST(HostNetworkTest, CorrectnessAgainstSwap) {
    if (endian::is_little_endian) {
        EXPECT_EQ(endian::host_to_network<uint16_t>(0x1122), endian::byteswap16(0x1122));
        EXPECT_EQ(endian::host_to_network<uint32_t>(0x11223344), endian::byteswap32(0x11223344));
        EXPECT_EQ(endian::host_to_network<uint64_t>(0x1122334455667788), endian::byteswap64(0x1122334455667788));
    } else {
        EXPECT_EQ(endian::host_to_network<uint16_t>(0x1122), 0x1122);
        EXPECT_EQ(endian::host_to_network<uint32_t>(0x11223344), 0x11223344);
        EXPECT_EQ(endian::host_to_network<uint64_t>(0x1122334455667788), 0x1122334455667788);
    }
}

TEST(HostLETest, RoundTrip) {
    auto val16 = uint16_t(0xAABB);
    auto val32 = uint32_t(0xAABBCCDD);
    auto val64 = uint64_t(0xAABBCCDDEEFF0011);
    EXPECT_EQ(endian::le_to_host(endian::host_to_le(val16)), val16);
    EXPECT_EQ(endian::le_to_host(endian::host_to_le(val32)), val32);
    EXPECT_EQ(endian::le_to_host(endian::host_to_le(val64)), val64);
}

TEST(HostLETest, CorrectnessAgainstSwap) {
    if (endian::is_little_endian) {
        EXPECT_EQ(endian::host_to_le<uint16_t>(0x1122), 0x1122);
        EXPECT_EQ(endian::host_to_le<uint32_t>(0x11223344), 0x11223344);
        EXPECT_EQ(endian::host_to_le<uint64_t>(0x1122334455667788), 0x1122334455667788);
    } else {
        EXPECT_EQ(endian::host_to_le<uint16_t>(0x1122), endian::byteswap16(0x1122));
        EXPECT_EQ(endian::host_to_le<uint32_t>(0x11223344), endian::byteswap32(0x11223344));
        EXPECT_EQ(endian::host_to_le<uint64_t>(0x1122334455667788), endian::byteswap64(0x1122334455667788));
    }
}

TEST(HostBETest, RoundTrip) {
    auto val16 = uint16_t(0x9988);
    auto val32 = uint32_t(0x99887766);
    auto val64 = uint64_t(0x9988776655443322);
    EXPECT_EQ(endian::be_to_host(endian::host_to_be(val16)), val16);
    EXPECT_EQ(endian::be_to_host(endian::host_to_be(val32)), val32);
    EXPECT_EQ(endian::be_to_host(endian::host_to_be(val64)), val64);
}

TEST(HostBETest, CorrectnessAgainstSwap) {
    if (endian::is_big_endian) {
        EXPECT_EQ(endian::host_to_be<uint16_t>(0x1122), 0x1122);
        EXPECT_EQ(endian::host_to_be<uint32_t>(0x11223344), 0x11223344);
        EXPECT_EQ(endian::host_to_be<uint64_t>(0x1122334455667788), 0x1122334455667788);
    } else {
        EXPECT_EQ(endian::host_to_be<uint16_t>(0x1122), endian::byteswap16(0x1122));
        EXPECT_EQ(endian::host_to_be<uint32_t>(0x11223344), endian::byteswap32(0x11223344));
        EXPECT_EQ(endian::host_to_be<uint64_t>(0x1122334455667788), endian::byteswap64(0x1122334455667788));
    }
}

TEST(ReadLETest, Uint16) {
    const byte_t data[] = {0x34, 0x12};
    EXPECT_EQ(endian::read_le16(data), 0x1234);
}

TEST(ReadLETest, Uint32) {
    const byte_t data[] = {0x78, 0x56, 0x34, 0x12};
    EXPECT_EQ(endian::read_le32(data), 0x12345678);
}

TEST(ReadLETest, Uint64) {
    const byte_t data[] = {0xEF, 0xCD, 0xAB, 0x89, 0x67, 0x45, 0x23, 0x01};
    EXPECT_EQ(endian::read_le64(data), 0x0123456789ABCDEF);
}

TEST(ReadBETest, Uint16) {
    const byte_t data[] = {0x12, 0x34};
    EXPECT_EQ(endian::read_be16(data), 0x1234);
}

TEST(ReadBETest, Uint32) {
    const byte_t data[] = {0x12, 0x34, 0x56, 0x78};
    EXPECT_EQ(endian::read_be32(data), 0x12345678);
}

TEST(ReadBETest, Uint64) {
    const byte_t data[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
    EXPECT_EQ(endian::read_be64(data), 0x0123456789ABCDEF);
}

TEST(WriteLETest, Uint16) {
    byte_t dest[2] = {};
    endian::write_le16(dest, 0x1234);
    EXPECT_EQ(dest[0], 0x34);
    EXPECT_EQ(dest[1], 0x12);
}

TEST(WriteLETest, Uint32) {
    byte_t dest[4] = {};
    endian::write_le32(dest, 0x12345678);
    EXPECT_EQ(dest[0], 0x78);
    EXPECT_EQ(dest[1], 0x56);
    EXPECT_EQ(dest[2], 0x34);
    EXPECT_EQ(dest[3], 0x12);
}

TEST(WriteLETest, Uint64) {
    byte_t dest[8] = {};
    endian::write_le64(dest, 0x0123456789ABCDEF);
    EXPECT_EQ(dest[0], 0xEF);
    EXPECT_EQ(dest[1], 0xCD);
    EXPECT_EQ(dest[2], 0xAB);
    EXPECT_EQ(dest[3], 0x89);
    EXPECT_EQ(dest[4], 0x67);
    EXPECT_EQ(dest[5], 0x45);
    EXPECT_EQ(dest[6], 0x23);
    EXPECT_EQ(dest[7], 0x01);
}

TEST(WriteBETest, Uint16) {
    byte_t dest[2] = {};
    endian::write_be16(dest, 0x1234);
    EXPECT_EQ(dest[0], 0x12);
    EXPECT_EQ(dest[1], 0x34);
}

TEST(WriteBETest, Uint32) {
    byte_t dest[4] = {};
    endian::write_be32(dest, 0x12345678);
    EXPECT_EQ(dest[0], 0x12);
    EXPECT_EQ(dest[1], 0x34);
    EXPECT_EQ(dest[2], 0x56);
    EXPECT_EQ(dest[3], 0x78);
}

TEST(WriteBETest, Uint64) {
    byte_t dest[8] = {};
    endian::write_be64(dest, 0x0123456789ABCDEF);
    EXPECT_EQ(dest[0], 0x01);
    EXPECT_EQ(dest[1], 0x23);
    EXPECT_EQ(dest[2], 0x45);
    EXPECT_EQ(dest[3], 0x67);
    EXPECT_EQ(dest[4], 0x89);
    EXPECT_EQ(dest[5], 0xAB);
    EXPECT_EQ(dest[6], 0xCD);
    EXPECT_EQ(dest[7], 0xEF);
}

TEST(ReadWriteRoundTrip, LE16) {
    byte_t buf[2];
    uint16_t original = 0xCAFE;
    endian::write_le16(buf, original);
    EXPECT_EQ(endian::read_le16(buf), original);
}

TEST(ReadWriteRoundTrip, BE16) {
    byte_t buf[2];
    uint16_t original = 0xBEEF;
    endian::write_be16(buf, original);
    EXPECT_EQ(endian::read_be16(buf), original);
}

TEST(ReadWriteRoundTrip, LE32) {
    byte_t buf[4];
    uint32_t original = 0xDEADBEEF;
    endian::write_le32(buf, original);
    EXPECT_EQ(endian::read_le32(buf), original);
}

TEST(ReadWriteRoundTrip, BE32) {
    byte_t buf[4];
    uint32_t original = 0xCAFEBABE;
    endian::write_be32(buf, original);
    EXPECT_EQ(endian::read_be32(buf), original);
}

TEST(ReadWriteRoundTrip, LE64) {
    byte_t buf[8];
    uint64_t original = 0x0123456789ABCDEF;
    endian::write_le64(buf, original);
    EXPECT_EQ(endian::read_le64(buf), original);
}

TEST(ReadWriteRoundTrip, BE64) {
    byte_t buf[8];
    uint64_t original = 0xFEDCBA9876543210;
    endian::write_be64(buf, original);
    EXPECT_EQ(endian::read_be64(buf), original);
}

TEST(WriteLETest, Uint32WritesOnlyFourBytes) {
    byte_t dest[5] = {0x5A, 0x5A, 0x5A, 0x5A, 0x5A};
    endian::write_le32(dest, 0x12345678);
    EXPECT_EQ(dest[0], 0x78);
    EXPECT_EQ(dest[1], 0x56);
    EXPECT_EQ(dest[2], 0x34);
    EXPECT_EQ(dest[3], 0x12);
    EXPECT_EQ(dest[4], 0x5A);
}

TEST(WriteLETest, Uint64WritesOnlyEightBytes) {
    byte_t dest[9] = {0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A};
    endian::write_le64(dest, 0x0123456789ABCDEF);
    EXPECT_EQ(dest[0], 0xEF);
    EXPECT_EQ(dest[1], 0xCD);
    EXPECT_EQ(dest[2], 0xAB);
    EXPECT_EQ(dest[3], 0x89);
    EXPECT_EQ(dest[4], 0x67);
    EXPECT_EQ(dest[5], 0x45);
    EXPECT_EQ(dest[6], 0x23);
    EXPECT_EQ(dest[7], 0x01);
    EXPECT_EQ(dest[8], 0x5A);
}

TEST(WriteBETest, Uint32WritesOnlyFourBytes) {
    byte_t dest[5] = {0x5A, 0x5A, 0x5A, 0x5A, 0x5A};
    endian::write_be32(dest, 0x12345678);
    EXPECT_EQ(dest[0], 0x12);
    EXPECT_EQ(dest[1], 0x34);
    EXPECT_EQ(dest[2], 0x56);
    EXPECT_EQ(dest[3], 0x78);
    EXPECT_EQ(dest[4], 0x5A);
}

TEST(WriteBETest, Uint64WritesOnlyEightBytes) {
    byte_t dest[9] = {0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A};
    endian::write_be64(dest, 0x0123456789ABCDEF);
    EXPECT_EQ(dest[0], 0x01);
    EXPECT_EQ(dest[1], 0x23);
    EXPECT_EQ(dest[2], 0x45);
    EXPECT_EQ(dest[3], 0x67);
    EXPECT_EQ(dest[4], 0x89);
    EXPECT_EQ(dest[5], 0xAB);
    EXPECT_EQ(dest[6], 0xCD);
    EXPECT_EQ(dest[7], 0xEF);
    EXPECT_EQ(dest[8], 0x5A);
}
