#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ByteReaderTest, DefaultConstructedIsExhausted) {
    byte_reader reader;
    EXPECT_EQ(reader.size(), 0U);
    EXPECT_EQ(reader.remaining(), 0U);
    EXPECT_TRUE(reader.empty());
    EXPECT_TRUE(reader.exhausted());
    EXPECT_FALSE(reader.read_u8().has_value());
}

TEST(ByteReaderTest, ReadsBigEndianIntegers) {
    const byte_t data[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                           0xFF, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA, 0x99, 0x88};
    byte_reader reader(data, sizeof(data));
    EXPECT_EQ(reader.read_be16(), optional<uint16_t>(0x0102));
    EXPECT_EQ(reader.read_be24(), optional<uint32_t>(0x030405));
    EXPECT_EQ(reader.read_be32(), optional<uint32_t>(0x060708FF));
    EXPECT_EQ(reader.read_be32(), optional<uint32_t>(0xEEDDCCBB));
    EXPECT_EQ(reader.read_be16(), optional<uint16_t>(0xAA99));
    EXPECT_EQ(reader.read_u8(), optional<byte_t>(0x88));
    EXPECT_TRUE(reader.exhausted());
}

TEST(ByteReaderTest, ReadsLittleEndianIntegers) {
    const byte_t data[] = {0x34, 0x12, 0x56, 0x34, 0x12, 0xDD, 0xCC, 0xBB, 0xAA,
                           0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11};
    byte_reader reader(data, sizeof(data));
    EXPECT_EQ(reader.read_le16(), optional<uint16_t>(0x1234));
    EXPECT_EQ(reader.read_le24(), optional<uint32_t>(0x123456));
    EXPECT_EQ(reader.read_le32(), optional<uint32_t>(0xAABBCCDD));
    EXPECT_EQ(reader.read_le64(), optional<uint64_t>(0x1122334455667788ULL));
    EXPECT_TRUE(reader.exhausted());
}

TEST(ByteReaderTest, Reads48BitIntegers) {
    const byte_t be_data[] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC};
    byte_reader be_reader(be_data, sizeof(be_data));
    EXPECT_EQ(be_reader.read_be48(), optional<uint64_t>(0x123456789ABCULL));

    const byte_t le_data[] = {0xBC, 0x9A, 0x78, 0x56, 0x34, 0x12};
    byte_reader le_reader(le_data, sizeof(le_data));
    EXPECT_EQ(le_reader.read_be48(), optional<uint64_t>(0xBC9A78563412ULL));
}

TEST(ByteReaderTest, TruncatedReadReturnsNoneWithoutAdvancing) {
    const byte_t data[] = {0x01, 0x02, 0x03};
    byte_reader reader(data, sizeof(data));
    EXPECT_FALSE(reader.read_be32().has_value());
    EXPECT_EQ(reader.position(), 0U);
    EXPECT_EQ(reader.remaining(), 3U);
    EXPECT_FALSE(reader.read_le64().has_value());
    EXPECT_EQ(reader.position(), 0U);
    EXPECT_FALSE(reader.read_be48().has_value());
    EXPECT_EQ(reader.position(), 0U);
}

TEST(ByteReaderTest, ReadsBytesAndStrings) {
    const byte_t data[] = {'a', 'b', 'c', 'd', 'e'};
    byte_reader reader(data, sizeof(data));
    const auto block = reader.read_bytes(3);
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->size(), 3U);
    EXPECT_EQ(block->data()[0], static_cast<byte_t>('a'));
    const auto text = reader.read_string(2);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, string_view("de"));
    EXPECT_TRUE(reader.exhausted());

    byte_reader short_reader(data, sizeof(data));
    EXPECT_FALSE(short_reader.read_bytes(6).has_value());
    EXPECT_EQ(short_reader.remaining(), 5U);
}

TEST(ByteReaderTest, ReadsRemainingBytes) {
    const byte_t data[] = {0x01, 0x02, 0x03, 0x04};
    byte_reader reader(data, sizeof(data));
    ASSERT_TRUE(reader.read_u8().has_value());
    const auto rest = reader.read_remaining();
    EXPECT_EQ(rest.size(), 3U);
    EXPECT_TRUE(reader.exhausted());
    EXPECT_TRUE(reader.read_remaining().empty());
}

TEST(ByteReaderTest, PeekSkipAndSeek) {
    const byte_t data[] = {0x10, 0x20, 0x30, 0x40};
    byte_reader reader(data, sizeof(data));
    EXPECT_EQ(reader.peek_byte(), optional<byte_t>(0x10));
    EXPECT_EQ(reader.position(), 0U);
    EXPECT_TRUE(reader.skip(2));
    EXPECT_EQ(reader.position(), 2U);
    EXPECT_FALSE(reader.skip(3));
    EXPECT_EQ(reader.position(), 2U);
    EXPECT_TRUE(reader.seek(0));
    EXPECT_EQ(reader.read_u8(), optional<byte_t>(0x10));
    EXPECT_FALSE(reader.seek(5));
    EXPECT_TRUE(reader.seek(4));
    EXPECT_TRUE(reader.exhausted());
}

TEST(ByteReaderTest, ResetReusesReader) {
    const byte_t first[] = {0x01, 0x02};
    const byte_t second[] = {0xFF, 0xFE, 0xFD};
    byte_reader reader(first, sizeof(first));
    ASSERT_TRUE(reader.read_u8().has_value());
    reader.reset(second, sizeof(second));
    EXPECT_EQ(reader.remaining(), 3U);
    EXPECT_EQ(reader.read_u8(), optional<byte_t>(0xFF));

    reader.reset(const_byte_view(second, sizeof(second)));
    EXPECT_EQ(reader.position(), 0U);
    EXPECT_EQ(reader.read_u8(), optional<byte_t>(0xFF));
}

TEST(ByteReaderTest, RemainingViewTracksPosition) {
    const byte_t data[] = {0x01, 0x02, 0x03};
    byte_reader reader(data, sizeof(data));
    EXPECT_EQ(reader.view().size(), 3U);
    ASSERT_TRUE(reader.read_u8().has_value());
    const auto rest = reader.remaining_view();
    EXPECT_EQ(rest.size(), 2U);
    EXPECT_EQ(rest.data()[0], static_cast<byte_t>(0x02));
}

TEST(ByteReaderTest, ReadsBits) {
    const byte_t data[] = {0xD5, 0x37};
    byte_reader reader(data, sizeof(data));
    EXPECT_EQ(reader.read_bits(3), optional<uint64_t>(0b110));
    EXPECT_EQ(reader.bits_remaining(), 5U);
    EXPECT_EQ(reader.read_bits(7), optional<uint64_t>(0b1010100));
    EXPECT_EQ(reader.bits_remaining(), 6U);
    EXPECT_EQ(reader.read_bits(6), optional<uint64_t>(0b110111));
    EXPECT_TRUE(reader.exhausted());
    EXPECT_FALSE(reader.read_bits(1).has_value());
}

TEST(ByteReaderTest, PeekAndSkipBits) {
    const byte_t data[] = {0b10110000};
    byte_reader reader(data, sizeof(data));
    EXPECT_EQ(reader.read_bits(2), optional<uint64_t>(0b10));
    EXPECT_EQ(reader.peek_bits(3), optional<uint64_t>(0b110));
    EXPECT_EQ(reader.bits_remaining(), 6U);
    reader.skip_bits(3);
    EXPECT_EQ(reader.bits_remaining(), 3U);
    EXPECT_EQ(reader.read_bits(3), optional<uint64_t>(0b000));
    EXPECT_FALSE(reader.peek_bits(1).has_value());
}

TEST(ByteReaderTest, RefillBitsConsumesBytes) {
    const byte_t data[] = {0xAB, 0xCD};
    byte_reader reader(data, sizeof(data));
    EXPECT_TRUE(reader.refill_bits());
    EXPECT_EQ(reader.position(), 1U);
    EXPECT_EQ(reader.bits_remaining(), 8U);
    EXPECT_EQ(reader.read_bits(8), optional<uint64_t>(0xAB));
    EXPECT_TRUE(reader.refill_bits());
    EXPECT_EQ(reader.read_bits(8), optional<uint64_t>(0xCD));
    EXPECT_FALSE(reader.refill_bits());
}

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
