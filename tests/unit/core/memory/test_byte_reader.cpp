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

TEST(ByteReaderTest, DataExposesUnderlyingBuffer) {
    const byte_t data[] = {0x11, 0x22, 0x33};
    byte_reader reader(data, sizeof(data));
    EXPECT_EQ(reader.data(), data);
    EXPECT_EQ(reader.size(), 3U);
    EXPECT_FALSE(reader.empty());
}

TEST(ByteReaderTest, PeekByteAtEndReturnsNoneWithoutAdvancing) {
    const byte_t data[] = {0x7A, 0x6B, 0x5C};
    byte_reader reader(data, 2);
    ASSERT_TRUE(reader.seek(2));
    EXPECT_FALSE(reader.peek_byte().has_value());
    EXPECT_EQ(reader.position(), 2U);
    EXPECT_EQ(reader.remaining(), 0U);
    EXPECT_TRUE(reader.exhausted());
}

TEST(ByteReaderTest, BigEndianReadsAtExactWidthBoundary) {
    const byte_t b16[] = {0x12, 0x34};
    byte_reader r16(b16, sizeof(b16));
    EXPECT_EQ(r16.read_be16(), optional<uint16_t>(0x1234));
    EXPECT_EQ(r16.position(), 2U);
    EXPECT_TRUE(r16.exhausted());

    const byte_t b24[] = {0x12, 0x34, 0x56};
    byte_reader r24(b24, sizeof(b24));
    EXPECT_EQ(r24.read_be24(), optional<uint32_t>(0x123456));
    EXPECT_EQ(r24.position(), 3U);
    EXPECT_TRUE(r24.exhausted());

    const byte_t b32[] = {0x12, 0x34, 0x56, 0x78};
    byte_reader r32(b32, sizeof(b32));
    EXPECT_EQ(r32.read_be32(), optional<uint32_t>(0x12345678));
    EXPECT_EQ(r32.position(), 4U);
    EXPECT_TRUE(r32.exhausted());

    const byte_t b64[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
    byte_reader r64(b64, sizeof(b64));
    EXPECT_EQ(r64.read_be64(), optional<uint64_t>(0x0123456789ABCDEFULL));
    EXPECT_EQ(r64.position(), 8U);
    EXPECT_TRUE(r64.exhausted());
}

TEST(ByteReaderTest, LittleEndianReadsAtExactWidthBoundary) {
    const byte_t b16[] = {0x34, 0x12};
    byte_reader r16(b16, sizeof(b16));
    EXPECT_EQ(r16.read_le16(), optional<uint16_t>(0x1234));
    EXPECT_EQ(r16.position(), 2U);
    EXPECT_TRUE(r16.exhausted());

    const byte_t b24[] = {0x56, 0x34, 0x12};
    byte_reader r24(b24, sizeof(b24));
    EXPECT_EQ(r24.read_le24(), optional<uint32_t>(0x123456));
    EXPECT_EQ(r24.position(), 3U);
    EXPECT_TRUE(r24.exhausted());

    const byte_t b32[] = {0x78, 0x56, 0x34, 0x12};
    byte_reader r32(b32, sizeof(b32));
    EXPECT_EQ(r32.read_le32(), optional<uint32_t>(0x12345678));
    EXPECT_EQ(r32.position(), 4U);
    EXPECT_TRUE(r32.exhausted());

    const byte_t b64[] = {0xEF, 0xCD, 0xAB, 0x89, 0x67, 0x45, 0x23, 0x01};
    byte_reader r64(b64, sizeof(b64));
    EXPECT_EQ(r64.read_le64(), optional<uint64_t>(0x0123456789ABCDEFULL));
    EXPECT_EQ(r64.position(), 8U);
    EXPECT_TRUE(r64.exhausted());
}

TEST(ByteReaderTest, ShortReadsReturnNoneWithoutAdvancing) {
    const byte_t data[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07};

    byte_reader be16(data, 1);
    EXPECT_FALSE(be16.read_be16().has_value());
    EXPECT_EQ(be16.position(), 0U);
    EXPECT_EQ(be16.remaining(), 1U);

    byte_reader be24(data, 2);
    EXPECT_FALSE(be24.read_be24().has_value());
    EXPECT_EQ(be24.position(), 0U);
    EXPECT_EQ(be24.remaining(), 2U);

    byte_reader be32(data, 3);
    EXPECT_FALSE(be32.read_be32().has_value());
    EXPECT_EQ(be32.position(), 0U);
    EXPECT_EQ(be32.remaining(), 3U);

    byte_reader be64(data, 7);
    EXPECT_FALSE(be64.read_be64().has_value());
    EXPECT_EQ(be64.position(), 0U);
    EXPECT_EQ(be64.remaining(), 7U);

    byte_reader le16(data, 1);
    EXPECT_FALSE(le16.read_le16().has_value());
    EXPECT_EQ(le16.position(), 0U);
    EXPECT_EQ(le16.remaining(), 1U);

    byte_reader le24(data, 2);
    EXPECT_FALSE(le24.read_le24().has_value());
    EXPECT_EQ(le24.position(), 0U);
    EXPECT_EQ(le24.remaining(), 2U);

    byte_reader le32(data, 3);
    EXPECT_FALSE(le32.read_le32().has_value());
    EXPECT_EQ(le32.position(), 0U);
    EXPECT_EQ(le32.remaining(), 3U);
}

TEST(ByteReaderTest, ReadStringReturnsNoneWhenCountExceedsRemaining) {
    const byte_t data[] = {'a', 'b', 'c'};
    byte_reader reader(data, sizeof(data));
    EXPECT_FALSE(reader.read_string(4).has_value());
    EXPECT_EQ(reader.position(), 0U);
    EXPECT_EQ(reader.remaining(), 3U);
    EXPECT_EQ(reader.read_string(3), optional<string_view>(string_view("abc")));
    EXPECT_TRUE(reader.exhausted());
}

TEST(ByteReaderTest, SkipExactlyRemainingConsumesAll) {
    const byte_t data[] = {0x0A, 0x0B, 0x0C};
    byte_reader reader(data, sizeof(data));
    EXPECT_TRUE(reader.skip(3));
    EXPECT_EQ(reader.position(), 3U);
    EXPECT_TRUE(reader.exhausted());
    EXPECT_FALSE(reader.skip(1));
    EXPECT_EQ(reader.position(), 3U);
}

TEST(ByteReaderTest, PeekBitsRejectsOverwideAndInsufficientRequests) {
    const byte_t data[] = {0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    byte_reader reader(data, sizeof(data));
    for (int i = 0; i < 8; ++i) {
        ASSERT_TRUE(reader.refill_bits());
    }
    EXPECT_EQ(reader.bits_remaining(), 64U);
    EXPECT_EQ(reader.peek_bits(64), optional<uint64_t>(0x8000000000000000ULL));
    EXPECT_FALSE(reader.peek_bits(65).has_value());

    byte_reader short_reader(data, 1);
    ASSERT_TRUE(short_reader.refill_bits());
    EXPECT_EQ(short_reader.peek_bits(8), optional<uint64_t>(0x80));
    EXPECT_FALSE(short_reader.peek_bits(9).has_value());
}

TEST(ByteReaderTest, SkipBitsExactAndBeyondRemaining) {
    const byte_t data[] = {0xF0, 0x0F};
    byte_reader reader(data, sizeof(data));
    ASSERT_TRUE(reader.refill_bits());
    EXPECT_EQ(reader.bits_remaining(), 8U);
    reader.skip_bits(8);
    EXPECT_EQ(reader.bits_remaining(), 0U);
    ASSERT_TRUE(reader.refill_bits());
    EXPECT_EQ(reader.bits_remaining(), 8U);
    reader.skip_bits(9);
    EXPECT_EQ(reader.bits_remaining(), 0U);
    EXPECT_FALSE(reader.read_bits(1).has_value());
}
