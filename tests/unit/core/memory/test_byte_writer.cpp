#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ByteWriterTest, DefaultConstructedIsEmpty) {
    byte_writer writer;
    EXPECT_EQ(writer.size(), 0U);
    EXPECT_TRUE(writer.empty());
    EXPECT_TRUE(writer.buffer().empty());
    EXPECT_EQ(writer.view().size(), 0U);
}

TEST(ByteWriterTest, WritesBigEndianIntegers) {
    byte_writer writer;
    writer.write_u8(0x7F).write_be16(0x1234).write_be24(0xABCDEF).write_be32(0x01020304).write_be48(0x112233445566ULL);
    writer.write_be64(0x0102030405060708ULL);
    const byte_vector& bytes = writer.buffer();
    const byte_t expected[] = {0x7F, 0x12, 0x34, 0xAB, 0xCD, 0xEF, 0x01, 0x02, 0x03, 0x04, 0x11, 0x22,
                               0x33, 0x44, 0x55, 0x66, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    ASSERT_EQ(bytes.size(), sizeof(expected));
    for (size_t i = 0; i < sizeof(expected); ++i) {
        EXPECT_EQ(bytes[i], expected[i]) << "index " << i;
    }
}

TEST(ByteWriterTest, WritesLittleEndianIntegers) {
    byte_writer writer;
    writer.write_le16(0x1234).write_le24(0x123456).write_le32(0xAABBCCDD).write_le64(0x0102030405060708ULL);
    const byte_vector& bytes = writer.buffer();
    const byte_t expected[] = {0x34, 0x12, 0x56, 0x34, 0x12, 0xDD, 0xCC, 0xBB, 0xAA,
                               0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01};
    ASSERT_EQ(bytes.size(), sizeof(expected));
    for (size_t i = 0; i < sizeof(expected); ++i) {
        EXPECT_EQ(bytes[i], expected[i]) << "index " << i;
    }
}

TEST(ByteWriterTest, WritesBytesAndStrings) {
    const byte_t block[] = {0x01, 0x02, 0x03};
    byte_writer writer;
    writer.write_bytes(block, sizeof(block));
    writer.write_bytes(const_byte_view(block, sizeof(block)));
    writer.write_bytes(byte_vector{0x04, 0x05});
    writer.write_string("abc");
    const byte_t expected[] = {0x01, 0x02, 0x03, 0x01, 0x02, 0x03, 0x04, 0x05, 'a', 'b', 'c'};
    ASSERT_EQ(writer.size(), sizeof(expected));
    for (size_t i = 0; i < sizeof(expected); ++i) {
        EXPECT_EQ(writer.buffer()[i], expected[i]) << "index " << i;
    }
}

TEST(ByteWriterTest, AppendModeUsesExternalBuffer) {
    byte_vector target;
    target.push_back(0xFF);
    byte_writer writer(target);
    writer.write_u8(0x01).write_be16(0x0203);
    EXPECT_EQ(target.size(), 4U);
    EXPECT_EQ(target[0], static_cast<byte_t>(0xFF));
    EXPECT_EQ(target[1], static_cast<byte_t>(0x01));
    EXPECT_EQ(target[2], static_cast<byte_t>(0x02));
    EXPECT_EQ(target[3], static_cast<byte_t>(0x03));
    EXPECT_EQ(writer.size(), 4U);

    writer.clear();
    EXPECT_TRUE(target.empty());
}

TEST(ByteWriterTest, PatchWritesAtOffset) {
    byte_writer writer;
    writer.write_be32(0);
    EXPECT_FALSE(writer.patch_be16(3, 0x5678));
    EXPECT_FALSE(writer.patch_be32(1, 0));
    EXPECT_FALSE(writer.patch_be64(0, 0));
    EXPECT_TRUE(writer.patch_be32(0, 0xAABBCCDD));
    EXPECT_TRUE(writer.patch_be16(2, 0x1234));

    const byte_vector& bytes = writer.buffer();
    const byte_t expected[] = {0xAA, 0xBB, 0x12, 0x34};
    ASSERT_EQ(bytes.size(), sizeof(expected));
    for (size_t i = 0; i < sizeof(expected); ++i) {
        EXPECT_EQ(bytes[i], expected[i]) << "index " << i;
    }
}

TEST(ByteWriterTest, Patch64BitValue) {
    byte_writer writer;
    writer.write_be64(0);
    EXPECT_TRUE(writer.patch_be64(0, 0x1122334455667788ULL));
    EXPECT_EQ(writer.buffer()[0], static_cast<byte_t>(0x11));
    EXPECT_EQ(writer.buffer()[7], static_cast<byte_t>(0x88));
}

TEST(ByteIOAssociationTest, ReaderConsumesWriterView) {
    byte_writer writer;
    writer.write_be16(0x1234).write_be32(0xDEADBEEF).write_string("payload");
    byte_reader reader(writer.view());
    EXPECT_EQ(reader.read_be16(), optional<uint16_t>(0x1234));
    EXPECT_EQ(reader.read_be32(), optional<uint32_t>(0xDEADBEEF));
    const auto text = reader.read_string(7);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, string_view("payload"));
    EXPECT_TRUE(reader.exhausted());
}

TEST(ByteIOAssociationTest, WriterCopiesReaderBytes) {
    const byte_t data[] = {0x01, 0x02, 0x03, 0x04, 0x05};
    byte_reader reader(data, sizeof(data));
    ASSERT_TRUE(reader.read_u8().has_value());
    const auto block = reader.read_bytes(2);
    ASSERT_TRUE(block.has_value());

    byte_writer writer;
    writer.write_u8(0xAA);
    writer.write_bytes(*block);
    writer.write_bytes(reader.read_remaining());
    const byte_t expected[] = {0xAA, 0x02, 0x03, 0x04, 0x05};
    ASSERT_EQ(writer.size(), sizeof(expected));
    for (size_t i = 0; i < sizeof(expected); ++i) {
        EXPECT_EQ(writer.buffer()[i], expected[i]) << "index " << i;
    }
}

TEST(ByteIOAssociationTest, RoundTripAllPrimitives) {
    byte_writer writer;
    writer.write_u8(0x42);
    writer.write_be16(0x1234);
    writer.write_be24(0x56789A);
    writer.write_be32(0xBCDEF012);
    writer.write_be48(0x3456789ABCULL);
    writer.write_be64(0xDEF0123456789ABCULL);
    writer.write_le16(0x1357);
    writer.write_le24(0x2468AC);
    writer.write_le32(0x13579BDF);
    writer.write_le64(0x2468ACE0FDB97531ULL);
    writer.write_string("NeForce");

    byte_reader reader(writer.view());
    EXPECT_EQ(reader.read_u8(), optional<byte_t>(0x42));
    EXPECT_EQ(reader.read_be16(), optional<uint16_t>(0x1234));
    EXPECT_EQ(reader.read_be24(), optional<uint32_t>(0x56789A));
    EXPECT_EQ(reader.read_be32(), optional<uint32_t>(0xBCDEF012));
    EXPECT_EQ(reader.read_be48(), optional<uint64_t>(0x3456789ABCULL));
    EXPECT_EQ(reader.read_be64(), optional<uint64_t>(0xDEF0123456789ABCULL));
    EXPECT_EQ(reader.read_le16(), optional<uint16_t>(0x1357));
    EXPECT_EQ(reader.read_le24(), optional<uint32_t>(0x2468AC));
    EXPECT_EQ(reader.read_le32(), optional<uint32_t>(0x13579BDF));
    EXPECT_EQ(reader.read_le64(), optional<uint64_t>(0x2468ACE0FDB97531ULL));
    EXPECT_EQ(reader.read_string(7), optional<string_view>(string_view("NeForce")));
    EXPECT_TRUE(reader.exhausted());
}

TEST(ByteWriterTest, WritesBitsAcrossBytes) {
    byte_writer writer;
    writer.write_bits(0xABC, 12);
    EXPECT_EQ(writer.bits_pending(), 4U);
    EXPECT_EQ(writer.size(), 1U);
    EXPECT_EQ(writer.buffer()[0], static_cast<byte_t>(0xAB));
    writer.flush_bits();
    EXPECT_EQ(writer.size(), 2U);
    EXPECT_EQ(writer.buffer()[1], static_cast<byte_t>(0xC0));
    EXPECT_EQ(writer.bits_pending(), 0U);
}

TEST(ByteWriterTest, ByteWritesFlushPendingBits) {
    byte_writer writer;
    writer.write_bits(0b1, 1);
    writer.write_u8(0xAA);
    ASSERT_EQ(writer.size(), 2U);
    EXPECT_EQ(writer.buffer()[0], static_cast<byte_t>(0x80));
    EXPECT_EQ(writer.buffer()[1], static_cast<byte_t>(0xAA));
    EXPECT_EQ(writer.bits_pending(), 0U);
}

TEST(ByteIOAssociationTest, RoundTripBits) {
    byte_writer writer;
    writer.write_bits(0b110, 3);
    writer.write_bits(0b10101, 5);
    EXPECT_EQ(writer.size(), 1U);
    writer.write_bits(0xABC, 12);
    writer.flush_bits();

    byte_reader reader(writer.view());
    EXPECT_EQ(reader.read_bits(3), optional<uint64_t>(0b110));
    EXPECT_EQ(reader.read_bits(5), optional<uint64_t>(0b10101));
    EXPECT_EQ(reader.read_bits(12), optional<uint64_t>(0xABC));
}

TEST(ByteWriterTest, ReserveAndClear) {
    byte_writer writer;
    writer.reserve(64);
    EXPECT_GE(writer.buffer().capacity(), 64U);
    writer.write_be32(0x01020304);
    EXPECT_EQ(writer.size(), 4U);
    writer.clear();
    EXPECT_TRUE(writer.empty());
    EXPECT_EQ(writer.bits_pending(), 0U);
}

TEST(ByteWriterTest, PatchLastCompleteValueRejectsOverflowOffsets) {
    byte_writer writer;
    writer.write_u8(0x11).write_be64(0);
    EXPECT_TRUE(writer.patch_be64(1, 0xFEDCBA9876543210ULL));
    EXPECT_FALSE(writer.patch_be64(2, 1));
    EXPECT_FALSE(writer.patch_be16(writer.size(), 1));
    EXPECT_FALSE(writer.patch_be32(numeric_traits<size_t>::max(), 1));
    byte_reader reader(writer.view());
    EXPECT_EQ(reader.read_u8(), optional<byte_t>(0x11));
    EXPECT_EQ(reader.read_be64(), optional<uint64_t>(0xFEDCBA9876543210ULL));
    EXPECT_TRUE(reader.exhausted());
}

TEST(ByteWriterTest, ClearDropsPartialBitsAndReusesExternalStorage) {
    byte_vector storage{0xA5};
    byte_writer writer(storage);
    writer.write_bits(0xFF, 7);
    ASSERT_EQ(writer.bits_pending(), 7u);
    ASSERT_EQ(storage.size(), 1u);
    writer.clear();
    EXPECT_TRUE(storage.empty());
    EXPECT_EQ(writer.bits_pending(), 0u);
    writer.write_bits(0xA5, 0);
    writer.flush_bits();
    EXPECT_TRUE(storage.empty());
    writer.write_bits(0xFEDCBA9876543210ULL, 64);
    EXPECT_EQ(writer.bits_pending(), 0u);
    const byte_vector expected{0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10};
    EXPECT_EQ(storage, expected);
}

TEST(ByteWriterTest, CapacityConstructorReservesStorageAndAppendsInPlace) {
    byte_writer writer(8);
    EXPECT_TRUE(writer.empty());
    EXPECT_GE(writer.buffer().capacity(), 8U);
    writer.write_u8(0x11).write_u8(0x22).write_u8(0x33);
    ASSERT_EQ(writer.size(), 3U);
    EXPECT_EQ(writer.buffer()[0], static_cast<byte_t>(0x11));
    EXPECT_EQ(writer.buffer()[1], static_cast<byte_t>(0x22));
    EXPECT_EQ(writer.buffer()[2], static_cast<byte_t>(0x33));
}

TEST(ByteWriterTest, ReservedCapacityFlushesPendingBitsInPlace) {
    byte_writer writer(8);
    writer.write_bits(0b101, 3);
    EXPECT_EQ(writer.bits_pending(), 3U);
    writer.flush_bits();
    EXPECT_EQ(writer.bits_pending(), 0U);
    ASSERT_EQ(writer.size(), 1U);
    EXPECT_EQ(writer.buffer()[0], static_cast<byte_t>(0b10100000));
}

TEST(ByteWriterTest, ZeroLengthAppendsLeaveBufferUnchanged) {
    byte_writer writer;
    const byte_t block[] = {0x01, 0x02};
    writer.write_bytes(block, 0);
    writer.write_bytes(const_byte_view(block, 0));
    writer.write_bytes(byte_vector{});
    writer.write_string("");
    EXPECT_TRUE(writer.empty());
    EXPECT_EQ(writer.size(), 0U);
    EXPECT_EQ(writer.bits_pending(), 0U);
}

TEST(ByteWriterTest, PatchRejectsOffsetsBeyondBufferEnd) {
    byte_writer writer;
    writer.write_be16(0x1234);
    EXPECT_FALSE(writer.patch_be16(3, 0));
    EXPECT_FALSE(writer.patch_be32(3, 0));
    EXPECT_FALSE(writer.patch_be64(3, 0));
    EXPECT_EQ(writer.size(), 2U);
    byte_reader reader(writer.view());
    EXPECT_EQ(reader.read_be16(), optional<uint16_t>(0x1234));
    EXPECT_TRUE(reader.exhausted());
}

TEST(ByteWriterTest, WriteBitsClampsCountAboveSixtyFour) {
    byte_writer writer;
    writer.write_bits(0xFEDCBA9876543210ULL, 100);
    EXPECT_EQ(writer.bits_pending(), 0U);
    const byte_vector expected{0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10};
    EXPECT_EQ(writer.buffer(), expected);
}
