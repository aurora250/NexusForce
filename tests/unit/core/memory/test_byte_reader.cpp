#include <NeForce/core/memory/byte_reader.hpp>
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

TEST(ByteReaderTest, ReadsUnalignedSixtyFourBitsAndRetainsTrailingBits) {
    const byte_t bytes[] = {0xE1, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF, 0xA5};
    byte_reader reader(bytes, sizeof(bytes));
    ASSERT_EQ(reader.read_bits(4), optional<uint64_t>(0xE));
    EXPECT_EQ(reader.read_bits(64), optional<uint64_t>(0x123456789ABCDEFAULL));
    EXPECT_EQ(reader.bits_remaining(), 4u);
    EXPECT_EQ(reader.position(), 9u);
    EXPECT_EQ(reader.read_bits(4), optional<uint64_t>(5));
}

TEST(ByteReaderTest, OverwideAndTruncatedReadsPreserveBothCursors) {
    const byte_t bytes[] = {0xFF, 0x42};
    byte_reader reader(bytes, sizeof(bytes));
    ASSERT_EQ(reader.read_bits(1), optional<uint64_t>(1));
    EXPECT_FALSE(reader.read_bits(65));
    EXPECT_FALSE(reader.read_bits(16));
    EXPECT_EQ(reader.position(), 1u);
    EXPECT_EQ(reader.bits_remaining(), 7u);
    EXPECT_EQ(reader.read_bits(0), optional<uint64_t>(0));
    EXPECT_EQ(reader.read_bits(15), optional<uint64_t>(0x7F42));
}

TEST(ByteReaderTest, RefillDeclinesToOverwriteFullCache) {
    const byte_t bytes[] = {0x80, 0, 0, 0, 0, 0, 0, 0, 0x02};
    byte_reader reader(bytes, sizeof(bytes));
    for (int i = 0; i < 8; ++i) {
        ASSERT_TRUE(reader.refill_bits());
    }
    EXPECT_FALSE(reader.refill_bits());
    EXPECT_EQ(reader.position(), 8u);
    EXPECT_EQ(reader.peek_bits(0), optional<uint64_t>(0));
    EXPECT_EQ(reader.peek_bits(64), optional<uint64_t>(0x8000000000000000ULL));
    EXPECT_EQ(reader.read_bits(64), optional<uint64_t>(0x8000000000000000ULL));
    EXPECT_EQ(reader.read_u8(), optional<byte_t>(2));
}
