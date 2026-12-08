#include <NeForce/core/simd/bytes.hpp>
#include <NeForce/core/simd/memory.hpp>
#include <NeForce/core/simd/bitwise.hpp>
#include <NeForce/core/simd/arithmetic.hpp>
#include <NeForce/core/simd/compare.hpp>
#include <NeForce/core/simd/block.hpp>
#include <NeForce/core/memory/memory.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class SimdUtilTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SimdUtilTest, Vec128DefaultSizeIs16) {
    simd::vec128_t v{};
    EXPECT_EQ(sizeof(v), 16);
}

TEST_F(SimdUtilTest, Vec128fSizeIs16) { EXPECT_EQ(sizeof(simd::vec128f_t), 16); }

TEST_F(SimdUtilTest, Vec128dSizeIs16) { EXPECT_EQ(sizeof(simd::vec128d_t), 16); }

TEST_F(SimdUtilTest, Vec256SizeIs32) { EXPECT_EQ(sizeof(simd::vec256_t), 32); }

TEST_F(SimdUtilTest, Vec256fSizeIs32) { EXPECT_EQ(sizeof(simd::vec256f_t), 32); }

TEST_F(SimdUtilTest, Vec256dSizeIs32) { EXPECT_EQ(sizeof(simd::vec256d_t), 32); }

TEST_F(SimdUtilTest, Vec512SizeIs64) { EXPECT_EQ(sizeof(simd::vec512_t), 64); }

TEST_F(SimdUtilTest, Vec512fSizeIs64) { EXPECT_EQ(sizeof(simd::vec512f_t), 64); }

TEST_F(SimdUtilTest, Vec512dSizeIs64) { EXPECT_EQ(sizeof(simd::vec512d_t), 64); }

TEST_F(SimdUtilTest, FillByteAllEqual) {
    simd::vec128_t v = simd::fill_i8(0x42);
    const byte_t* bytes = reinterpret_cast<const byte_t*>(&v);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(bytes[i], 0x42);
    }
}

TEST_F(SimdUtilTest, FillByteZero) {
    simd::vec128_t v = simd::fill_i8(0);
    const byte_t* bytes = reinterpret_cast<const byte_t*>(&v);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(bytes[i], 0);
    }
}

TEST_F(SimdUtilTest, FillByteMax) {
    simd::vec128_t v = simd::fill_i8(0xFF);
    const byte_t* bytes = reinterpret_cast<const byte_t*>(&v);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(bytes[i], 0xFF);
    }
}

TEST_F(SimdUtilTest, FillByteHighBitSet) {
    simd::vec128_t v = simd::fill_i8(0x80);
    const byte_t* bytes = reinterpret_cast<const byte_t*>(&v);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(bytes[i], 0x80);
    }
}

TEST_F(SimdUtilTest, LoadUnalignedFromArray) {
    byte_t data[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_unaligned(data);
    const byte_t* bytes = reinterpret_cast<const byte_t*>(&v);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(bytes[i], i);
    }
}

TEST_F(SimdUtilTest, LoadUnalignedOffsetPointer) {
    byte_t buffer[17] = {0xFF, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_unaligned(buffer + 1);
    const byte_t* bytes = reinterpret_cast<const byte_t*>(&v);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(bytes[i], i);
    }
}

TEST_F(SimdUtilTest, MatchBytesIdenticalVectors) {
    simd::vec128_t a = simd::fill_i8(0x55);
    simd::vec128_t b = simd::fill_i8(0x55);
    simd::vec128_t result = simd::match_bytes(a, b);
    const byte_t* bytes = reinterpret_cast<const byte_t*>(&result);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(bytes[i], 0xFF);
    }
}

TEST_F(SimdUtilTest, MatchBytesDifferentVectors) {
    simd::vec128_t a = simd::fill_i8(0x55);
    simd::vec128_t b = simd::fill_i8(0xAA);
    simd::vec128_t result = simd::match_bytes(a, b);
    const byte_t* bytes = reinterpret_cast<const byte_t*>(&result);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(bytes[i], 0x00);
    }
}

TEST_F(SimdUtilTest, MatchBytesPartialMatch) {
    byte_t data_a[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    byte_t data_b[16] = {1, 2, 3, 99, 5, 6, 99, 8, 9, 10, 11, 12, 13, 14, 99, 16};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t result = simd::match_bytes(a, b);
    const byte_t* bytes = reinterpret_cast<const byte_t*>(&result);
    EXPECT_EQ(bytes[0], 0xFF);
    EXPECT_EQ(bytes[1], 0xFF);
    EXPECT_EQ(bytes[2], 0xFF);
    EXPECT_EQ(bytes[3], 0x00);
    EXPECT_EQ(bytes[4], 0xFF);
    EXPECT_EQ(bytes[5], 0xFF);
    EXPECT_EQ(bytes[6], 0x00);
    EXPECT_EQ(bytes[7], 0xFF);
    EXPECT_EQ(bytes[14], 0x00);
    EXPECT_EQ(bytes[15], 0xFF);
}

TEST_F(SimdUtilTest, ToBitmaskAllZeros) {
    simd::vec128_t v = simd::fill_i8(0x00);
    int mask = simd::to_bitmask(v);
    EXPECT_EQ(mask, 0);
}

TEST_F(SimdUtilTest, ToBitmaskAllHighBits) {
    simd::vec128_t v = simd::fill_i8(0x80);
    int mask = simd::to_bitmask(v);
    EXPECT_EQ(mask, 0xFFFF);
}

TEST_F(SimdUtilTest, ToBitmaskAlternating) {
    byte_t data[16] = {0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00};
    simd::vec128_t v = simd::load_unaligned(data);
    int mask = simd::to_bitmask(v);
    EXPECT_EQ(mask, 0x5555);
}

TEST_F(SimdUtilTest, ToBitmaskBitsSetAbove7) {
    byte_t data[16] = {0x81, 0x82, 0x80, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    simd::vec128_t v = simd::load_unaligned(data);
    int mask = simd::to_bitmask(v);
    EXPECT_EQ(mask, 0x000F);
}

TEST_F(SimdUtilTest, FillThenMatchThenToBitmask) {
    simd::vec128_t a = simd::fill_i8(0x7F);
    simd::vec128_t b = simd::fill_i8(0x7F);
    simd::vec128_t matched = simd::match_bytes(a, b);
    int mask = simd::to_bitmask(matched);
    EXPECT_EQ(mask, 0xFFFF);
}

TEST_F(SimdUtilTest, FillThenMatchDifferentThenToBitmask) {
    simd::vec128_t a = simd::fill_i8(0x42);
    simd::vec128_t b = simd::fill_i8(0x43);
    simd::vec128_t matched = simd::match_bytes(a, b);
    int mask = simd::to_bitmask(matched);
    EXPECT_EQ(mask, 0);
}

TEST_F(SimdUtilTest, LoadAndMatchAtVariousOffsets) {
    byte_t source[32];
    for (int i = 0; i < 32; ++i) {
        source[i] = static_cast<byte_t>(i);
    }
    for (int offset = 0; offset < 16; ++offset) {
        simd::vec128_t a = simd::load_unaligned(source + offset);
        const byte_t* a_bytes = reinterpret_cast<const byte_t*>(&a);
        for (int i = 0; i < 16; ++i) {
            EXPECT_EQ(a_bytes[i], offset + i);
        }
    }
}

TEST_F(SimdUtilTest, ContainsByteFound) {
    byte_t data[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x7F, 0, 0};
    const simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_TRUE(simd::contains_byte(v, 0x7F));
}

TEST_F(SimdUtilTest, ContainsByteNotFound) {
    simd::vec128_t v = simd::fill_i8(0x42);
    EXPECT_FALSE(simd::contains_byte(v, 0x00));
}

TEST_F(SimdUtilTest, ContainsByteFirstPosition) {
    byte_t data[16] = {0xAB, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_TRUE(simd::contains_byte(v, 0xAB));
}

TEST_F(SimdUtilTest, ContainsByteLastPosition) {
    byte_t data[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xCD};
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_TRUE(simd::contains_byte(v, 0xCD));
}

TEST_F(SimdUtilTest, FindFirstByteFound) {
    byte_t data[16] = {0, 0, 0, 0x5A, 0, 0x5A, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_EQ(simd::find_first_byte(v, 0x5A), 3);
}

TEST_F(SimdUtilTest, FindFirstByteAtZero) {
    byte_t data[16] = {0x5A, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_EQ(simd::find_first_byte(v, 0x5A), 0);
}

TEST_F(SimdUtilTest, FindFirstByteNotFound) {
    simd::vec128_t v = simd::fill_i8(0x42);
    EXPECT_EQ(simd::find_first_byte(v, 0x99), -1);
}

TEST_F(SimdUtilTest, FindLastByteFound) {
    byte_t data[16] = {0x5A, 0, 0, 0, 0x5A, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_EQ(simd::find_last_byte(v, 0x5A), 4);
}

TEST_F(SimdUtilTest, FindLastByteAtEnd) {
    byte_t data[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x5A};
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_EQ(simd::find_last_byte(v, 0x5A), 15);
}

TEST_F(SimdUtilTest, FindLastByteNotFound) {
    simd::vec128_t v = simd::fill_i8(0x42);
    EXPECT_EQ(simd::find_last_byte(v, 0x99), -1);
}

TEST_F(SimdUtilTest, CountByteNone) {
    simd::vec128_t v = simd::fill_i8(0x42);
    EXPECT_EQ(simd::count_byte(v, 0x00), 0);
}

TEST_F(SimdUtilTest, CountByteAll) {
    simd::vec128_t v = simd::fill_i8(0x7F);
    EXPECT_EQ(simd::count_byte(v, 0x7F), 16);
}

TEST_F(SimdUtilTest, CountBytePartial) {
    byte_t data[16] = {1, 1, 2, 1, 3, 1, 4, 1, 5, 1, 6, 1, 7, 1, 8, 1};
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_EQ(simd::count_byte(v, 1), 9);
}

TEST_F(SimdUtilTest, IsAllZeroTrue) {
    simd::vec128_t v = simd::fill_i8(0x00);
    EXPECT_TRUE(simd::is_all_zero(v));
}

TEST_F(SimdUtilTest, IsAllZeroFalse) {
    simd::vec128_t v = simd::fill_i8(0x01);
    EXPECT_FALSE(simd::is_all_zero(v));
}

TEST_F(SimdUtilTest, IsAllZeroSingleBit) {
    byte_t data[16] = {};
    data[9] = 0x01;
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_FALSE(simd::is_all_zero(v));
}

TEST_F(SimdUtilTest, HasAnyZeroTrue) {
    byte_t data[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0};
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_TRUE(simd::has_any_zero(v));
}

TEST_F(SimdUtilTest, HasAnyZeroFalse) {
    simd::vec128_t v = simd::fill_i8(0xFF);
    EXPECT_FALSE(simd::has_any_zero(v));
}

TEST_F(SimdUtilTest, HasAnyZeroAtStart) {
    byte_t data[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_TRUE(simd::has_any_zero(v));
}

TEST_F(SimdUtilTest, ReverseBytesIdentity) {
    byte_t data[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t r = simd::reverse_bytes(simd::reverse_bytes(v));
    simd::vec128_t matched = simd::match_bytes(v, r);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, ReverseBytesCorrect) {
    byte_t data[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t r = simd::reverse_bytes(v);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(rb[i], 15 - i);
    }
}

TEST_F(SimdUtilTest, ShuffleBytesIdentity) {
    byte_t data[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t indices = simd::load_unaligned(data);
    simd::vec128_t r = simd::shuffle_bytes(v, indices);
    simd::vec128_t matched = simd::match_bytes(v, r);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, ShuffleBytesReverse) {
    byte_t src[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    byte_t idx[16] = {15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};
    simd::vec128_t v = simd::load_unaligned(src);
    simd::vec128_t indices = simd::load_unaligned(idx);
    simd::vec128_t r = simd::shuffle_bytes(v, indices);
    simd::vec128_t expected = simd::reverse_bytes(v);
    simd::vec128_t matched = simd::match_bytes(r, expected);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, ShuffleBytesBroadcastFirst) {
    byte_t src[16] = {0xAA, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_unaligned(src);
    simd::vec128_t indices = simd::fill_i8(0);
    simd::vec128_t r = simd::shuffle_bytes(v, indices);
    EXPECT_TRUE(simd::contains_byte(r, 0xAA));
    EXPECT_EQ(simd::count_byte(r, 0xAA), 16);
}

TEST_F(SimdUtilTest, BlendBytesSelectA) {
    simd::vec128_t a = simd::fill_i8(0xAA);
    simd::vec128_t b = simd::fill_i8(0x55);
    simd::vec128_t mask = simd::fill_i8(0x00);
    simd::vec128_t r = simd::blend_bytes(a, b, mask);
    simd::vec128_t matched = simd::match_bytes(r, a);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, BlendBytesSelectB) {
    simd::vec128_t a = simd::fill_i8(0xAA);
    simd::vec128_t b = simd::fill_i8(0x55);
    simd::vec128_t mask = simd::fill_i8(0x80);
    simd::vec128_t r = simd::blend_bytes(a, b, mask);
    simd::vec128_t matched = simd::match_bytes(r, b);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, BlendBytesAlternating) {
    byte_t data_a[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    byte_t data_b[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    byte_t mask_data[16] = {0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00,
                            0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t mask = simd::load_unaligned(mask_data);
    simd::vec128_t r = simd::blend_bytes(a, b, mask);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(rb[i], (i % 2 == 0) ? 1 : 0);
    }
}

TEST_F(SimdUtilTest, StoreBytesNRoundTrip) {
    byte_t src[16] = {10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130, 140, 150, 160};
    simd::vec128_t v = simd::load_unaligned(src);
    byte_t dst[16] = {};
    simd::store_bytes_n(dst, v, 7);
    for (int i = 0; i < 7; ++i) {
        EXPECT_EQ(dst[i], src[i]);
    }
    for (int i = 7; i < 16; ++i) {
        EXPECT_EQ(dst[i], 0);
    }
}

TEST_F(SimdUtilTest, StoreBytesNZeroBytes) {
    simd::vec128_t v = simd::fill_i8(0xFF);
    byte_t dst[16] = {};
    simd::store_bytes_n(dst, v, 0);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(dst[i], 0);
    }
}

TEST_F(SimdUtilTest, LoadBytesNRoundTrip) {
    byte_t src[16] = {5, 10, 15, 20, 25, 30, 35, 40, 0, 0, 0, 0, 0, 0, 0, 0};
    simd::vec128_t v = simd::load_bytes_n(src, 8);
    const byte_t* vb = reinterpret_cast<const byte_t*>(&v);
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(vb[i], src[i]);
    }
    for (int i = 8; i < 16; ++i) {
        EXPECT_EQ(vb[i], 0);
    }
}

TEST_F(SimdUtilTest, LoadBytesNFull16) {
    byte_t src[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_bytes_n(src, 16);
    simd::vec128_t ref = simd::load_unaligned(src);
    simd::vec128_t matched = simd::match_bytes(v, ref);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, LoadAlignedRoundTrip) {
    alignas(16) byte_t data[16] = {10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130, 140, 150, 160};
    simd::vec128_t v = simd::load_aligned(data);
    alignas(16) byte_t dst[16] = {};
    simd::store_aligned(dst, v);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(dst[i], data[i]);
    }
}

TEST_F(SimdUtilTest, LoaduSi128RoundTrip) {
    byte_t data[16] = {1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31};
    simd::vec128_t v = simd::loadu_si128(data);
    byte_t dst[16] = {};
    simd::storeu_si128(dst, v);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(dst[i], data[i]);
    }
}

TEST_F(SimdUtilTest, LoaduSi256RoundTrip) {
    byte_t data[32];
    for (int i = 0; i < 32; ++i) {
        data[i] = static_cast<byte_t>(i * 3);
    }
    simd::vec256_t v = simd::loadu_si256(data);
    byte_t dst[32] = {};
    simd::storeu_si256(dst, v);
    for (int i = 0; i < 32; ++i) {
        EXPECT_EQ(dst[i], data[i]);
    }
}

TEST_F(SimdUtilTest, LoaduSi512RoundTrip) {
    byte_t data[64];
    for (int i = 0; i < 64; ++i) {
        data[i] = static_cast<byte_t>(i * 7 + 1);
    }
    simd::vec512_t v = simd::loadu_si512(data);
    byte_t dst[64] = {};
    simd::storeu_si512(dst, v);
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(dst[i], data[i]);
    }
}

TEST_F(SimdUtilTest, LoaduPsRoundTrip) {
    float data[4] = {1.0f, 2.5f, -3.0f, 0.0f};
    simd::vec128f_t v = simd::loadu_ps(data);
    const float* fv = reinterpret_cast<const float*>(&v);
    for (int i = 0; i < 4; ++i) {
        EXPECT_FLOAT_EQ(fv[i], data[i]);
    }
}

TEST_F(SimdUtilTest, LoaduPdRoundTrip) {
    double data[2] = {3.14159, -2.71828};
    simd::vec128d_t v = simd::loadu_pd(data);
    const double* dv = reinterpret_cast<const double*>(&v);
    for (int i = 0; i < 2; ++i) {
        EXPECT_DOUBLE_EQ(dv[i], data[i]);
    }
}

TEST_F(SimdUtilTest, StoreStreamRoundTrip) {
    alignas(16) byte_t data[16] = {0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30};
    simd::vec128_t v = simd::load_aligned(data);
    alignas(16) byte_t dst[16] = {};
    simd::store_stream(dst, v);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(dst[i], data[i]);
    }
}

TEST_F(SimdUtilTest, StoreStream256RoundTrip) {
    alignas(32) byte_t data[32];
    for (int i = 0; i < 32; ++i) {
        data[i] = static_cast<byte_t>(i + 10);
    }
    simd::vec256_t v = simd::loadu_si256(data);
    alignas(32) byte_t dst[32] = {};
    simd::store_stream256(dst, v);
    for (int i = 0; i < 32; ++i) {
        EXPECT_EQ(dst[i], data[i]);
    }
}

TEST_F(SimdUtilTest, StoreStream512RoundTrip) {
    alignas(64) byte_t data[64];
    for (int i = 0; i < 64; ++i) {
        data[i] = static_cast<byte_t>(i * 2);
    }
    simd::vec512_t v = simd::loadu_si512(data);
    alignas(64) byte_t dst[64] = {};
    simd::store_stream512(dst, v);
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(dst[i], data[i]);
    }
}

TEST_F(SimdUtilTest, LoadStreamReadsCorrectly) {
    alignas(16) byte_t data[16] = {5, 15, 25, 35, 45, 55, 65, 75, 85, 95, 105, 115, 125, 135, 145, 155};
    simd::vec128_t v = simd::load_stream(data);
    const byte_t* vb = reinterpret_cast<const byte_t*>(&v);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(vb[i], data[i]);
    }
}

TEST_F(SimdUtilTest, PrefetchDoesNotCrash) {
    byte_t buf[64] = {};
    simd::prefetch_read(buf);
    simd::prefetch_write(buf);
    simd::prefetch_l1(buf);
    simd::prefetch_l2(buf);
    simd::prefetch_nta(buf);
    SUCCEED();
}

TEST_F(SimdUtilTest, BitAnd) {
    simd::vec128_t a = simd::fill_i8(0xFF);
    simd::vec128_t b = simd::fill_i8(0x0F);
    simd::vec128_t r = simd::bit_and(a, b);
    simd::vec128_t expected = simd::fill_i8(0x0F);
    simd::vec128_t matched = simd::match_bytes(r, expected);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, BitOr) {
    simd::vec128_t a = simd::fill_i8(0xF0);
    simd::vec128_t b = simd::fill_i8(0x0F);
    simd::vec128_t r = simd::bit_or(a, b);
    simd::vec128_t expected = simd::fill_i8(0xFF);
    simd::vec128_t matched = simd::match_bytes(r, expected);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, BitXor) {
    simd::vec128_t a = simd::fill_i8(0xFF);
    simd::vec128_t b = simd::fill_i8(0xAA);
    simd::vec128_t r = simd::bit_xor(a, b);
    simd::vec128_t expected = simd::fill_i8(0x55);
    simd::vec128_t matched = simd::match_bytes(r, expected);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, BitNot) {
    simd::vec128_t v = simd::fill_i8(0x00);
    simd::vec128_t r = simd::bit_not(v);
    simd::vec128_t expected = simd::fill_i8(0xFF);
    simd::vec128_t matched = simd::match_bytes(r, expected);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, BitNotOfNot) {
    simd::vec128_t v = simd::fill_i8(0x3C);
    simd::vec128_t r = simd::bit_not(simd::bit_not(v));
    simd::vec128_t matched = simd::match_bytes(r, v);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, BitAndNot) {
    simd::vec128_t a = simd::fill_i8(0xFF);
    simd::vec128_t b = simd::fill_i8(0x0F);
    simd::vec128_t r = simd::bit_andnot(a, b);
    simd::vec128_t expected = simd::fill_i8(0xF0);
    simd::vec128_t matched = simd::match_bytes(r, expected);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, BitAnd256) {
    byte_t da[32], db[32];
    for (int i = 0; i < 32; ++i) {
        da[i] = 0xFF;
        db[i] = static_cast<byte_t>(i);
    }
    simd::vec256_t a = simd::loadu_si256(da);
    simd::vec256_t b = simd::loadu_si256(db);
    simd::vec256_t r = simd::bit_and(a, b);
    byte_t dst[32];
    simd::storeu_si256(dst, r);
    for (int i = 0; i < 32; ++i) {
        EXPECT_EQ(dst[i], db[i]);
    }
}

TEST_F(SimdUtilTest, BitOr256) {
    byte_t da[32], db[32];
    for (int i = 0; i < 32; ++i) {
        da[i] = 0xF0;
        db[i] = 0x0F;
    }
    simd::vec256_t a = simd::loadu_si256(da);
    simd::vec256_t b = simd::loadu_si256(db);
    simd::vec256_t r = simd::bit_or(a, b);
    byte_t dst[32];
    simd::storeu_si256(dst, r);
    for (int i = 0; i < 32; ++i) {
        EXPECT_EQ(dst[i], 0xFF);
    }
}

TEST_F(SimdUtilTest, BitXor256) {
    byte_t da[32], db[32];
    for (int i = 0; i < 32; ++i) {
        da[i] = 0xFF;
        db[i] = 0xAA;
    }
    simd::vec256_t a = simd::loadu_si256(da);
    simd::vec256_t b = simd::loadu_si256(db);
    simd::vec256_t r = simd::bit_xor(a, b);
    byte_t dst[32];
    simd::storeu_si256(dst, r);
    for (int i = 0; i < 32; ++i) {
        EXPECT_EQ(dst[i], 0x55);
    }
}

TEST_F(SimdUtilTest, BitAnd512) {
    byte_t da[64], db[64];
    for (int i = 0; i < 64; ++i) {
        da[i] = 0xFF;
        db[i] = static_cast<byte_t>(i & 0x0F);
    }
    simd::vec512_t a = simd::loadu_si512(da);
    simd::vec512_t b = simd::loadu_si512(db);
    simd::vec512_t r = simd::bit_and(a, b);
    byte_t dst[64];
    simd::storeu_si512(dst, r);
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(dst[i], db[i]);
    }
}

TEST_F(SimdUtilTest, ShiftLeftBytesZero) {
    byte_t data[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t r = simd::shift_left_bytes<0>(v);
    simd::vec128_t matched = simd::match_bytes(v, r);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, ShiftLeftBytes4) {
    byte_t data[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t r = simd::shift_left_bytes<4>(v);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(rb[i], 0);
    }
    for (int i = 4; i < 16; ++i) {
        EXPECT_EQ(rb[i], data[i - 4]);
    }
}

TEST_F(SimdUtilTest, ShiftRightBytes4) {
    byte_t data[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t r = simd::shift_right_bytes<4>(v);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 12; ++i) {
        EXPECT_EQ(rb[i], data[i + 4]);
    }
    for (int i = 12; i < 16; ++i) {
        EXPECT_EQ(rb[i], 0);
    }
}

TEST_F(SimdUtilTest, ShiftLeftRightByteRoundTrip) {
    byte_t data[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t shifted = simd::shift_left_bytes<3>(v);
    simd::vec128_t r = simd::shift_right_bytes<3>(shifted);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 13; ++i) {
        EXPECT_EQ(rb[i], data[i]);
    }
    for (int i = 13; i < 16; ++i) {
        EXPECT_EQ(rb[i], 0);
    }
}

TEST_F(SimdUtilTest, PopcountAllZeros) {
    simd::vec128_t v = simd::fill_i8(0x00);
    EXPECT_EQ(simd::popcount(v), 0);
}

TEST_F(SimdUtilTest, PopcountAllOnes) {
    simd::vec128_t v = simd::fill_i8(0xFF);
    EXPECT_EQ(simd::popcount(v), 128);
}

TEST_F(SimdUtilTest, PopcountAlternating) {
    simd::vec128_t v = simd::fill_i8(0xAA);
    EXPECT_EQ(simd::popcount(v), 64);
}

TEST_F(SimdUtilTest, PopcountSingleBitEach) {
    byte_t data[16] = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
    simd::vec128_t v = simd::load_unaligned(data);
    EXPECT_EQ(simd::popcount(v), 16);
}

TEST_F(SimdUtilTest, AddI8) {
    simd::vec128_t a = simd::fill_i8(1);
    simd::vec128_t b = simd::fill_i8(2);
    simd::vec128_t r = simd::add_i8(a, b);
    simd::vec128_t expected = simd::fill_i8(3);
    simd::vec128_t matched = simd::match_bytes(r, expected);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, AddI8OverflowWraps) {
    simd::vec128_t a = simd::fill_i8(static_cast<byte_t>(127));
    simd::vec128_t b = simd::fill_i8(1);
    simd::vec128_t r = simd::add_i8(a, b);
    const auto* sb = reinterpret_cast<const int8_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(sb[i], -128);
    }
}

TEST_F(SimdUtilTest, AddI16) {
    byte_t da[16], db[16];
    auto* sa = reinterpret_cast<int16_t*>(da);
    auto* sb = reinterpret_cast<int16_t*>(db);
    for (int i = 0; i < 8; ++i) {
        sa[i] = 100;
        sb[i] = 200;
    }
    simd::vec128_t a = simd::load_unaligned(da);
    simd::vec128_t b = simd::load_unaligned(db);
    simd::vec128_t r = simd::add_i16(a, b);
    const auto* sr = reinterpret_cast<const int16_t*>(&r);
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(sr[i], 300);
    }
}

TEST_F(SimdUtilTest, AddI32) {
    int32_t data_a[4] = {1000, 2000, -3000, INT32_MAX};
    int32_t data_b[4] = {500, -100, 1000, 1};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::add_i32(a, b);
    const auto* sr = reinterpret_cast<const int32_t*>(&r);
    EXPECT_EQ(sr[0], 1500);
    EXPECT_EQ(sr[1], 1900);
    EXPECT_EQ(sr[2], -2000);
    EXPECT_EQ(sr[3], INT32_MIN);
}

TEST_F(SimdUtilTest, AddI64) {
    int64_t data_a[2] = {1LL << 60, -(1LL << 60)};
    int64_t data_b[2] = {1LL << 60, 1};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::add_i64(a, b);
    const auto* sr = reinterpret_cast<const int64_t*>(&r);
    EXPECT_EQ(sr[0], 2LL << 60);
    EXPECT_EQ(sr[1], -(1LL << 60) + 1);
}

TEST_F(SimdUtilTest, SubI8) {
    simd::vec128_t a = simd::fill_i8(10);
    simd::vec128_t b = simd::fill_i8(3);
    simd::vec128_t r = simd::sub_i8(a, b);
    simd::vec128_t expected = simd::fill_i8(7);
    simd::vec128_t matched = simd::match_bytes(r, expected);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, SubI16) {
    byte_t da[16], db[16];
    auto* sa = reinterpret_cast<int16_t*>(da);
    auto* sb = reinterpret_cast<int16_t*>(db);
    for (int i = 0; i < 8; ++i) {
        sa[i] = 500;
        sb[i] = 200;
    }
    simd::vec128_t a = simd::load_unaligned(da);
    simd::vec128_t b = simd::load_unaligned(db);
    simd::vec128_t r = simd::sub_i16(a, b);
    const auto* sr = reinterpret_cast<const int16_t*>(&r);
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(sr[i], 300);
    }
}

TEST_F(SimdUtilTest, SubI32) {
    int32_t data_a[4] = {5000, 0, -5000, INT32_MAX};
    int32_t data_b[4] = {1000, 1, -2000, -1};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::sub_i32(a, b);
    const auto* sr = reinterpret_cast<const int32_t*>(&r);
    EXPECT_EQ(sr[0], 4000);
    EXPECT_EQ(sr[1], -1);
    EXPECT_EQ(sr[2], -3000);
    EXPECT_EQ(sr[3], INT32_MIN);
}

TEST_F(SimdUtilTest, SubI64) {
    int64_t data_a[2] = {10000000000LL, -10000000000LL};
    int64_t data_b[2] = {1, -1};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::sub_i64(a, b);
    const auto* sr = reinterpret_cast<const int64_t*>(&r);
    EXPECT_EQ(sr[0], 9999999999LL);
    EXPECT_EQ(sr[1], -9999999999LL);
}

TEST_F(SimdUtilTest, MulloI16) {
    int16_t data_a[8] = {3, -5, 100, 0, 32767, -32768, 7, 11};
    int16_t data_b[8] = {4, 2, 3, -1, 1, 1, 0, -2};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::mullo_i16(a, b);
    const auto* sr = reinterpret_cast<const int16_t*>(&r);
    EXPECT_EQ(sr[0], 12);
    EXPECT_EQ(sr[1], -10);
    EXPECT_EQ(sr[2], 300);
    EXPECT_EQ(sr[3], 0);
    EXPECT_EQ(sr[4], 32767);
    EXPECT_EQ(sr[5], -32768);
    EXPECT_EQ(sr[6], 0);
    EXPECT_EQ(sr[7], -22);
}

TEST_F(SimdUtilTest, MulloI32) {
    int32_t data_a[4] = {1000, -500, 0, 0x10000};
    int32_t data_b[4] = {2000, 10, -1, 0x10000};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::mullo_i32(a, b);
    const auto* sr = reinterpret_cast<const int32_t*>(&r);
    EXPECT_EQ(sr[0], 2000000);
    EXPECT_EQ(sr[1], -5000);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], 0);
}

TEST_F(SimdUtilTest, MulhiI16) {
    int16_t data_a[8] = {1000, 2000, -1000, -2000, 32767, -32768, 1, 0};
    int16_t data_b[8] = {1000, 1000, 1000, 1000, 2, -1, 0, 0};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::mulhi_i16(a, b);
    const auto* sr = reinterpret_cast<const int16_t*>(&r);
    EXPECT_EQ(sr[0], static_cast<int16_t>((1000 * 1000) >> 16));
    EXPECT_EQ(sr[1], static_cast<int16_t>((2000 * 1000) >> 16));
    EXPECT_EQ(sr[2], static_cast<int16_t>((-1000 * 1000) >> 16));
    EXPECT_EQ(sr[7], 0);
}

TEST_F(SimdUtilTest, MaddsI8x16) {
    int8_t data_a[16] = {1, 2, 3, 4, 5, 6, 7, 8, -1, -1, -1, -1, 0, 0, 0, 0};
    int8_t data_b[16] = {10, 10, 10, 10, 1, 1, 1, 1, 2, 3, 4, 5, 0, 0, 0, 0};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::madds_i8x16(a, b);
    const auto* sr = reinterpret_cast<const int16_t*>(&r);
    EXPECT_EQ(sr[0], 1 * 10 + 2 * 10);
    EXPECT_EQ(sr[1], 3 * 10 + 4 * 10);
    EXPECT_EQ(sr[2], 5 * 1 + 6 * 1);
    EXPECT_EQ(sr[3], 7 * 1 + 8 * 1);
    EXPECT_EQ(sr[4], (-1) * 2 + (-1) * 3);
    EXPECT_EQ(sr[5], (-1) * 4 + (-1) * 5);
    EXPECT_EQ(sr[6], 0);
    EXPECT_EQ(sr[7], 0);
}

TEST_F(SimdUtilTest, SaturatedAddI8) {
    simd::vec128_t a = simd::fill_i8(static_cast<byte_t>(100));
    simd::vec128_t b = simd::fill_i8(static_cast<byte_t>(50));
    simd::vec128_t r = simd::saturated_add_i8(a, b);
    const auto* sb = reinterpret_cast<const int8_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(sb[i], 127);
    }
}

TEST_F(SimdUtilTest, SaturatedAddI8NoOverflow) {
    simd::vec128_t a = simd::fill_i8(static_cast<byte_t>(10));
    simd::vec128_t b = simd::fill_i8(static_cast<byte_t>(20));
    simd::vec128_t r = simd::saturated_add_i8(a, b);
    const auto* sb = reinterpret_cast<const int8_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(sb[i], 30);
    }
}

TEST_F(SimdUtilTest, SaturatedAddI8Negative) {
    simd::vec128_t a = simd::fill_i8(static_cast<byte_t>(-100));
    simd::vec128_t b = simd::fill_i8(static_cast<byte_t>(-50));
    simd::vec128_t r = simd::saturated_add_i8(a, b);
    const auto* sb = reinterpret_cast<const int8_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(sb[i], -128);
    }
}

TEST_F(SimdUtilTest, SaturatedAddI16) {
    int16_t data_a[8] = {20000, 30000, -20000, -30000, 0, 1, -1, 100};
    int16_t data_b[8] = {20000, 10000, -20000, -10000, 0, 0, 0, 32700};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::saturated_add_i16(a, b);
    const auto* sr = reinterpret_cast<const int16_t*>(&r);
    EXPECT_EQ(sr[0], 32767);
    EXPECT_EQ(sr[1], 32767);
    EXPECT_EQ(sr[2], -32768);
    EXPECT_EQ(sr[3], -32768);
    EXPECT_EQ(sr[4], 0);
    EXPECT_EQ(sr[7], 32767);
}

TEST_F(SimdUtilTest, SaturatedAddU8) {
    simd::vec128_t a = simd::fill_i8(200);
    simd::vec128_t b = simd::fill_i8(100);
    simd::vec128_t r = simd::saturated_add_u8(a, b);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(rb[i], 255);
    }
}

TEST_F(SimdUtilTest, SaturatedAddU8NoOverflow) {
    simd::vec128_t a = simd::fill_i8(30);
    simd::vec128_t b = simd::fill_i8(40);
    simd::vec128_t r = simd::saturated_add_u8(a, b);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(rb[i], 70);
    }
}

TEST_F(SimdUtilTest, SaturatedAddU16) {
    uint16_t data_a[8] = {60000, 50000, 0, 1, 65535, 100, 200, 300};
    uint16_t data_b[8] = {10000, 20000, 0, 0, 1, 65435, 65335, 65235};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::saturated_add_u16(a, b);
    const auto* sr = reinterpret_cast<const uint16_t*>(&r);
    EXPECT_EQ(sr[0], 65535);
    EXPECT_EQ(sr[1], 65535);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], 1);
    EXPECT_EQ(sr[4], 65535);
}

TEST_F(SimdUtilTest, SaturatedSubI8) {
    simd::vec128_t a = simd::fill_i8(static_cast<byte_t>(-100));
    simd::vec128_t b = simd::fill_i8(static_cast<byte_t>(50));
    simd::vec128_t r = simd::saturated_sub_i8(a, b);
    const auto* sb = reinterpret_cast<const int8_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(sb[i], -128);
    }
}

TEST_F(SimdUtilTest, SaturatedSubI16) {
    int16_t data_a[8] = {-30000, -30000, 30000, 0};
    int16_t data_b[8] = {10000, -1, -10000, 0};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::saturated_sub_i16(a, b);
    const auto* sr = reinterpret_cast<const int16_t*>(&r);
    EXPECT_EQ(sr[0], -32768);
    EXPECT_EQ(sr[1], -29999);
    EXPECT_EQ(sr[2], 32767);
    EXPECT_EQ(sr[3], 0);
}

TEST_F(SimdUtilTest, SaturatedSubU8) {
    simd::vec128_t a = simd::fill_i8(50);
    simd::vec128_t b = simd::fill_i8(100);
    simd::vec128_t r = simd::saturated_sub_u8(a, b);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(rb[i], 0);
    }
}

TEST_F(SimdUtilTest, SaturatedSubU8Normal) {
    simd::vec128_t a = simd::fill_i8(100);
    simd::vec128_t b = simd::fill_i8(30);
    simd::vec128_t r = simd::saturated_sub_u8(a, b);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(rb[i], 70);
    }
}

TEST_F(SimdUtilTest, SaturatedSubU16) {
    uint16_t data_a[8] = {100, 200, 50000, 0};
    uint16_t data_b[8] = {200, 100, 60000, 1};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::saturated_sub_u16(a, b);
    const auto* sr = reinterpret_cast<const uint16_t*>(&r);
    EXPECT_EQ(sr[0], 0);
    EXPECT_EQ(sr[1], 100);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], 0);
}

TEST_F(SimdUtilTest, AbsI8) {
    int8_t data[16] = {-5, -1, 0, 1, 5, -128, 127, -127, 2, -2, 3, -3, 4, -4, 6, -6};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t r = simd::abs_i8(v);
    const auto* sb = reinterpret_cast<const int8_t*>(&r);
    EXPECT_EQ(sb[0], 5);
    EXPECT_EQ(sb[1], 1);
    EXPECT_EQ(sb[2], 0);
    EXPECT_EQ(sb[3], 1);
    EXPECT_EQ(sb[4], 5);
    EXPECT_EQ(sb[5], -128);
    EXPECT_EQ(sb[6], 127);
    EXPECT_EQ(sb[7], 127);
}

TEST_F(SimdUtilTest, AbsI16) {
    int16_t data[8] = {-100, -1, 0, 1, 100, -32768, 32767, -32767};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t r = simd::abs_i16(v);
    const auto* sr = reinterpret_cast<const int16_t*>(&r);
    EXPECT_EQ(sr[0], 100);
    EXPECT_EQ(sr[1], 1);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], 1);
    EXPECT_EQ(sr[4], 100);
    EXPECT_EQ(sr[5], -32768);
    EXPECT_EQ(sr[6], 32767);
}

TEST_F(SimdUtilTest, AbsI32) {
    int32_t data[4] = {-1000, -1, 0, 1};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t r = simd::abs_i32(v);
    const auto* sr = reinterpret_cast<const int32_t*>(&r);
    EXPECT_EQ(sr[0], 1000);
    EXPECT_EQ(sr[1], 1);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], 1);
}

TEST_F(SimdUtilTest, AbsI32IntMin) {
    int32_t data[4] = {INT32_MIN, INT32_MAX, 0, -1};
    simd::vec128_t v = simd::load_unaligned(data);
    simd::vec128_t r = simd::abs_i32(v);
    const auto* sr = reinterpret_cast<const int32_t*>(&r);
    EXPECT_EQ(sr[0], INT32_MIN);
    EXPECT_EQ(sr[1], INT32_MAX);
}

TEST_F(SimdUtilTest, MinI8) {
    int8_t data_a[16] = {5, -5, 0, 10, -10, 127, -128, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    int8_t data_b[16] = {3, 3, 0, 5, 5, 0, 0, -1, 1, 4, 3, 6, 5, 8, 7, 10};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::min_i8(a, b);
    const auto* sr = reinterpret_cast<const int8_t*>(&r);
    EXPECT_EQ(sr[0], 3);
    EXPECT_EQ(sr[1], -5);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], 5);
    EXPECT_EQ(sr[4], -10);
    EXPECT_EQ(sr[5], 0);
    EXPECT_EQ(sr[6], -128);
    EXPECT_EQ(sr[7], -1);
}

TEST_F(SimdUtilTest, MinI16) {
    int16_t data_a[8] = {100, -100, 0, 32767, -32768, 500, -500, 1};
    int16_t data_b[8] = {50, 50, 0, 0, 0, 1000, 0, -1};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::min_i16(a, b);
    const auto* sr = reinterpret_cast<const int16_t*>(&r);
    EXPECT_EQ(sr[0], 50);
    EXPECT_EQ(sr[1], -100);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], 0);
    EXPECT_EQ(sr[4], -32768);
    EXPECT_EQ(sr[5], 500);
    EXPECT_EQ(sr[6], -500);
    EXPECT_EQ(sr[7], -1);
}

TEST_F(SimdUtilTest, MinI32) {
    int32_t data_a[4] = {1000, -1000, 0, INT32_MAX};
    int32_t data_b[4] = {500, 500, 0, INT32_MIN};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::min_i32(a, b);
    const auto* sr = reinterpret_cast<const int32_t*>(&r);
    EXPECT_EQ(sr[0], 500);
    EXPECT_EQ(sr[1], -1000);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], INT32_MIN);
}

TEST_F(SimdUtilTest, MinU8) {
    simd::vec128_t a = simd::fill_i8(100);
    simd::vec128_t b = simd::fill_i8(200);
    simd::vec128_t r = simd::min_u8(a, b);
    simd::vec128_t expected = simd::fill_i8(100);
    simd::vec128_t matched = simd::match_bytes(r, expected);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, MinU16) {
    uint16_t data_a[8] = {100, 200, 300, 400, 1000, 2000, 3000, 4000};
    uint16_t data_b[8] = {50, 250, 250, 500, 2000, 1000, 4000, 3000};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::min_u16(a, b);
    const auto* sr = reinterpret_cast<const uint16_t*>(&r);
    EXPECT_EQ(sr[0], 50);
    EXPECT_EQ(sr[1], 200);
    EXPECT_EQ(sr[2], 250);
    EXPECT_EQ(sr[3], 400);
}

TEST_F(SimdUtilTest, MinU32) {
    uint32_t data_a[4] = {100, 0xFFFFFFFF, 500, 0};
    uint32_t data_b[4] = {200, 0, 1000, 1};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::min_u32(a, b);
    const auto* sr = reinterpret_cast<const uint32_t*>(&r);
    EXPECT_EQ(sr[0], 100u);
    EXPECT_EQ(sr[1], 0u);
    EXPECT_EQ(sr[2], 500u);
    EXPECT_EQ(sr[3], 0u);
}

TEST_F(SimdUtilTest, MaxI8) {
    int8_t data_a[16] = {5, -5, 0, 10, -10, 127, -128, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    int8_t data_b[16] = {3, 3, 0, 5, 5, 0, 0, -1, 1, 4, 3, 6, 5, 8, 7, 10};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::max_i8(a, b);
    const auto* sr = reinterpret_cast<const int8_t*>(&r);
    EXPECT_EQ(sr[0], 5);
    EXPECT_EQ(sr[1], 3);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], 10);
    EXPECT_EQ(sr[4], 5);
    EXPECT_EQ(sr[5], 127);
    EXPECT_EQ(sr[6], 0);
    EXPECT_EQ(sr[7], 1);
}

TEST_F(SimdUtilTest, MaxI16) {
    int16_t data_a[8] = {100, -100, 0, 32767, -32768, 500, -500, 1};
    int16_t data_b[8] = {50, 50, 0, 0, 0, 1000, 0, -1};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::max_i16(a, b);
    const auto* sr = reinterpret_cast<const int16_t*>(&r);
    EXPECT_EQ(sr[0], 100);
    EXPECT_EQ(sr[1], 50);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], 32767);
    EXPECT_EQ(sr[4], 0);
    EXPECT_EQ(sr[5], 1000);
    EXPECT_EQ(sr[6], 0);
    EXPECT_EQ(sr[7], 1);
}

TEST_F(SimdUtilTest, MaxI32) {
    int32_t data_a[4] = {1000, -1000, 0, INT32_MIN};
    int32_t data_b[4] = {500, 500, 0, INT32_MAX};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::max_i32(a, b);
    const auto* sr = reinterpret_cast<const int32_t*>(&r);
    EXPECT_EQ(sr[0], 1000);
    EXPECT_EQ(sr[1], 500);
    EXPECT_EQ(sr[2], 0);
    EXPECT_EQ(sr[3], INT32_MAX);
}

TEST_F(SimdUtilTest, MaxU8) {
    simd::vec128_t a = simd::fill_i8(100);
    simd::vec128_t b = simd::fill_i8(200);
    simd::vec128_t r = simd::max_u8(a, b);
    simd::vec128_t expected = simd::fill_i8(200);
    simd::vec128_t matched = simd::match_bytes(r, expected);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, MaxU16) {
    uint16_t data_a[8] = {100, 200, 300, 400, 1000, 2000, 3000, 4000};
    uint16_t data_b[8] = {50, 250, 250, 500, 2000, 1000, 4000, 3000};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::max_u16(a, b);
    const auto* sr = reinterpret_cast<const uint16_t*>(&r);
    EXPECT_EQ(sr[0], 100);
    EXPECT_EQ(sr[1], 250);
    EXPECT_EQ(sr[2], 300);
    EXPECT_EQ(sr[3], 500);
}

TEST_F(SimdUtilTest, MaxU32) {
    uint32_t data_a[4] = {100, 0xFFFFFFFF, 500, 0};
    uint32_t data_b[4] = {200, 0, 1000, 1};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::max_u32(a, b);
    const auto* sr = reinterpret_cast<const uint32_t*>(&r);
    EXPECT_EQ(sr[0], 200u);
    EXPECT_EQ(sr[1], 0xFFFFFFFFu);
    EXPECT_EQ(sr[2], 1000u);
    EXPECT_EQ(sr[3], 1u);
}

TEST_F(SimdUtilTest, AvgU8) {
    simd::vec128_t a = simd::fill_i8(100);
    simd::vec128_t b = simd::fill_i8(200);
    simd::vec128_t r = simd::avg_u8(a, b);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(rb[i], 150);
    }
}

TEST_F(SimdUtilTest, AvgU8OddSum) {
    simd::vec128_t a = simd::fill_i8(10);
    simd::vec128_t b = simd::fill_i8(11);
    simd::vec128_t r = simd::avg_u8(a, b);
    const byte_t* rb = reinterpret_cast<const byte_t*>(&r);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(rb[i], 11);
    }
}

TEST_F(SimdUtilTest, AvgU16) {
    uint16_t data_a[8] = {100, 200, 300, 400, 0, 65535, 1000, 2000};
    uint16_t data_b[8] = {200, 100, 400, 300, 0, 0, 2000, 1000};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::avg_u16(a, b);
    const auto* sr = reinterpret_cast<const uint16_t*>(&r);
    EXPECT_EQ(sr[0], 150);
    EXPECT_EQ(sr[1], 150);
    EXPECT_EQ(sr[2], 350);
    EXPECT_EQ(sr[3], 350);
    EXPECT_EQ(sr[4], 0);
    EXPECT_EQ(sr[5], 32768);
}

TEST_F(SimdUtilTest, CmpeqI8) {
    simd::vec128_t a = simd::fill_i8(0x55);
    simd::vec128_t b = simd::fill_i8(0x55);
    simd::vec128_t r = simd::cmpeq_i8(a, b);
    EXPECT_EQ(simd::to_bitmask(r), 0xFFFF);
}

TEST_F(SimdUtilTest, CmpeqI8False) {
    simd::vec128_t a = simd::fill_i8(0x55);
    simd::vec128_t b = simd::fill_i8(0xAA);
    simd::vec128_t r = simd::cmpeq_i8(a, b);
    EXPECT_EQ(simd::to_bitmask(r), 0);
}

TEST_F(SimdUtilTest, CmpeqI16) {
    int16_t data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    simd::vec128_t a = simd::load_unaligned(data);
    simd::vec128_t b = simd::load_unaligned(data);
    simd::vec128_t r = simd::cmpeq_i16(a, b);
    EXPECT_EQ(simd::to_bitmask(r), 0xFFFF);
}

TEST_F(SimdUtilTest, CmpeqI16Mixed) {
    int16_t data_a[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    int16_t data_b[8] = {1, 99, 3, 99, 5, 99, 7, 99};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::cmpeq_i16(a, b);
    EXPECT_EQ(simd::to_bitmask(r), 0x3333);
}

TEST_F(SimdUtilTest, CmpeqI32) {
    int32_t data[4] = {10, -20, 30, 0};
    simd::vec128_t a = simd::load_unaligned(data);
    simd::vec128_t b = simd::load_unaligned(data);
    simd::vec128_t r = simd::cmpeq_i32(a, b);
    EXPECT_EQ(simd::to_bitmask(r), 0xFFFF);
}

TEST_F(SimdUtilTest, CmpeqI64) {
    int64_t data[2] = {1LL << 40, -(1LL << 40)};
    simd::vec128_t a = simd::load_unaligned(data);
    simd::vec128_t b = simd::load_unaligned(data);
    simd::vec128_t r = simd::cmpeq_i64(a, b);
    EXPECT_EQ(simd::to_bitmask(r), 0xFFFF);
}

TEST_F(SimdUtilTest, CmpeqI64NotEqual) {
    int64_t data_a[2] = {100, 200};
    int64_t data_b[2] = {100, 201};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::cmpeq_i64(a, b);
    EXPECT_EQ(simd::to_bitmask(r), 0x00FF);
}

TEST_F(SimdUtilTest, CmpgtI8) {
    int8_t data_a[16] = {10, 5, 0, -5, -10, 127, -128, 0, 1, 2, 3, 4, 5, 6, 7, 8};
    int8_t data_b[16] = {5, 5, 0, 5, 5, 0, 0, 1, 0, 1, 4, 3, 6, 5, 8, 7};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::cmpgt_i8(a, b);
    const int mask = simd::to_bitmask(r);
    EXPECT_NE(mask & (1 << 0), 0);
    EXPECT_EQ(mask & (1 << 1), 0);
    EXPECT_EQ(mask & (1 << 2), 0);
    EXPECT_EQ(mask & (1 << 3), 0);
    EXPECT_EQ(mask & (1 << 4), 0);
    EXPECT_NE(mask & (1 << 5), 0);
    EXPECT_NE(mask & (1 << 8), 0);
    EXPECT_NE(mask & (1 << 9), 0);
    EXPECT_NE(mask & (1 << 11), 0);
    EXPECT_NE(mask & (1 << 13), 0);
    EXPECT_NE(mask & (1 << 15), 0);
}

TEST_F(SimdUtilTest, CmpgtI16) {
    int16_t data_a[8] = {100, 0, -100, 32767, -32768, 500, 0, 10};
    int16_t data_b[8] = {50, 0, 50, 0, 0, 1000, -1, 10};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::cmpgt_i16(a, b);
    const int mask = simd::to_bitmask(r);
    EXPECT_NE(mask & ((1 << 0) | (1 << 1)), 0);
    EXPECT_EQ(mask & ((1 << 2) | (1 << 3)), 0);
    EXPECT_EQ(mask & ((1 << 4) | (1 << 5)), 0);
    EXPECT_NE(mask & ((1 << 6) | (1 << 7)), 0);
    EXPECT_EQ(mask & ((1 << 8) | (1 << 9)), 0);
    EXPECT_EQ(mask & ((1 << 10) | (1 << 11)), 0);
    EXPECT_NE(mask & ((1 << 12) | (1 << 13)), 0);
    EXPECT_EQ(mask & ((1 << 14) | (1 << 15)), 0);
}

TEST_F(SimdUtilTest, CmpgtI32) {
    int32_t data_a[4] = {1000, 0, -1000, INT32_MAX};
    int32_t data_b[4] = {500, 0, 500, INT32_MIN};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::cmpgt_i32(a, b);
    const int mask = simd::to_bitmask(r);
    EXPECT_NE(mask & 0x000F, 0);
    EXPECT_EQ(mask & 0x00F0, 0);
    EXPECT_EQ(mask & 0x0F00, 0);
    EXPECT_NE(mask & 0xF000, 0);
}

TEST_F(SimdUtilTest, CmpgtI64) {
    int64_t data_a[2] = {1000, -5000};
    int64_t data_b[2] = {500, 0};
    simd::vec128_t a = simd::load_unaligned(data_a);
    simd::vec128_t b = simd::load_unaligned(data_b);
    simd::vec128_t r = simd::cmpgt_i64(a, b);
    const int mask = simd::to_bitmask(r);
    EXPECT_EQ(mask, 0x00FF);
}

TEST_F(SimdUtilTest, CmpeqF32AllEqual) {
    float data[4] = {1.5f, -2.0f, 0.0f, 3.14f};
    simd::vec128f_t a = simd::loadu_ps(data);
    simd::vec128f_t b = simd::loadu_ps(data);
    simd::vec128f_t r = simd::cmpeq_f32(a, b);
    const auto* ri = reinterpret_cast<const uint32_t*>(&r);
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(ri[i], 0xFFFFFFFF);
    }
}

TEST_F(SimdUtilTest, CmpeqF32NotEqual) {
    float data_a[4] = {1.0f, 2.0f, 3.0f, 4.0f};
    float data_b[4] = {1.0f, 99.0f, 3.0f, 99.0f};
    simd::vec128f_t a = simd::loadu_ps(data_a);
    simd::vec128f_t b = simd::loadu_ps(data_b);
    simd::vec128f_t r = simd::cmpeq_f32(a, b);
    const auto* ri = reinterpret_cast<const uint32_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFF);
    EXPECT_EQ(ri[1], 0u);
    EXPECT_EQ(ri[2], 0xFFFFFFFF);
    EXPECT_EQ(ri[3], 0u);
}

TEST_F(SimdUtilTest, CmpgtF32) {
    float data_a[4] = {5.0f, 2.0f, -1.0f, 0.0f};
    float data_b[4] = {2.0f, 5.0f, -2.0f, 0.0f};
    simd::vec128f_t a = simd::loadu_ps(data_a);
    simd::vec128f_t b = simd::loadu_ps(data_b);
    simd::vec128f_t r = simd::cmpgt_f32(a, b);
    const auto* ri = reinterpret_cast<const uint32_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFF);
    EXPECT_EQ(ri[1], 0u);
    EXPECT_EQ(ri[2], 0xFFFFFFFF);
    EXPECT_EQ(ri[3], 0u);
}

TEST_F(SimdUtilTest, CmpgeF32) {
    float data_a[4] = {5.0f, 5.0f, -1.0f, 0.0f};
    float data_b[4] = {2.0f, 5.0f, -2.0f, 0.0f};
    simd::vec128f_t a = simd::loadu_ps(data_a);
    simd::vec128f_t b = simd::loadu_ps(data_b);
    simd::vec128f_t r = simd::cmpge_f32(a, b);
    const auto* ri = reinterpret_cast<const uint32_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFF);
    EXPECT_EQ(ri[1], 0xFFFFFFFF);
    EXPECT_EQ(ri[2], 0xFFFFFFFF);
    EXPECT_EQ(ri[3], 0xFFFFFFFF);
}

TEST_F(SimdUtilTest, CmpltF32) {
    float data_a[4] = {2.0f, 5.0f, -2.0f, 0.0f};
    float data_b[4] = {5.0f, 2.0f, -1.0f, 0.0f};
    simd::vec128f_t a = simd::loadu_ps(data_a);
    simd::vec128f_t b = simd::loadu_ps(data_b);
    simd::vec128f_t r = simd::cmplt_f32(a, b);
    const auto* ri = reinterpret_cast<const uint32_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFF);
    EXPECT_EQ(ri[1], 0u);
    EXPECT_EQ(ri[2], 0xFFFFFFFF);
    EXPECT_EQ(ri[3], 0u);
}

TEST_F(SimdUtilTest, CmpleF32) {
    float data_a[4] = {2.0f, 5.0f, -2.0f, 0.0f};
    float data_b[4] = {5.0f, 5.0f, -1.0f, 0.0f};
    simd::vec128f_t a = simd::loadu_ps(data_a);
    simd::vec128f_t b = simd::loadu_ps(data_b);
    simd::vec128f_t r = simd::cmple_f32(a, b);
    const auto* ri = reinterpret_cast<const uint32_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFF);
    EXPECT_EQ(ri[1], 0xFFFFFFFF);
    EXPECT_EQ(ri[2], 0xFFFFFFFF);
    EXPECT_EQ(ri[3], 0xFFFFFFFF);
}

TEST_F(SimdUtilTest, CmpeqF64) {
    double data[2] = {3.14159, -2.71828};
    simd::vec128d_t a = simd::loadu_pd(data);
    simd::vec128d_t b = simd::loadu_pd(data);
    simd::vec128d_t r = simd::cmpeq_f64(a, b);
    const auto* ri = reinterpret_cast<const uint64_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(ri[1], 0xFFFFFFFFFFFFFFFFULL);
}

TEST_F(SimdUtilTest, CmpeqF64NotEqual) {
    double data_a[2] = {1.0, 2.0};
    double data_b[2] = {1.0, 99.0};
    simd::vec128d_t a = simd::loadu_pd(data_a);
    simd::vec128d_t b = simd::loadu_pd(data_b);
    simd::vec128d_t r = simd::cmpeq_f64(a, b);
    const auto* ri = reinterpret_cast<const uint64_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(ri[1], 0u);
}

TEST_F(SimdUtilTest, CmpgtF64) {
    double data_a[2] = {5.0, 2.0};
    double data_b[2] = {2.0, 5.0};
    simd::vec128d_t a = simd::loadu_pd(data_a);
    simd::vec128d_t b = simd::loadu_pd(data_b);
    simd::vec128d_t r = simd::cmpgt_f64(a, b);
    const auto* ri = reinterpret_cast<const uint64_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(ri[1], 0u);
}

TEST_F(SimdUtilTest, CmpgeF64) {
    double data_a[2] = {5.0, 5.0};
    double data_b[2] = {2.0, 5.0};
    simd::vec128d_t a = simd::loadu_pd(data_a);
    simd::vec128d_t b = simd::loadu_pd(data_b);
    simd::vec128d_t r = simd::cmpge_f64(a, b);
    const auto* ri = reinterpret_cast<const uint64_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(ri[1], 0xFFFFFFFFFFFFFFFFULL);
}

TEST_F(SimdUtilTest, CmpltF64) {
    double data_a[2] = {2.0, 5.0};
    double data_b[2] = {5.0, 2.0};
    simd::vec128d_t a = simd::loadu_pd(data_a);
    simd::vec128d_t b = simd::loadu_pd(data_b);
    simd::vec128d_t r = simd::cmplt_f64(a, b);
    const auto* ri = reinterpret_cast<const uint64_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(ri[1], 0u);
}

TEST_F(SimdUtilTest, CmpleF64) {
    double data_a[2] = {2.0, 5.0};
    double data_b[2] = {5.0, 5.0};
    simd::vec128d_t a = simd::loadu_pd(data_a);
    simd::vec128d_t b = simd::loadu_pd(data_b);
    simd::vec128d_t r = simd::cmple_f64(a, b);
    const auto* ri = reinterpret_cast<const uint64_t*>(&r);
    EXPECT_EQ(ri[0], 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(ri[1], 0xFFFFFFFFFFFFFFFFULL);
}

#ifdef NEFORCE_SIMD_SSE2

TEST_F(SimdUtilTest, Sse2Vec128MatchesM128i) { EXPECT_EQ(sizeof(simd::vec128_t), sizeof(::__m128i)); }

TEST_F(SimdUtilTest, Sse2FillByteMatchesIntrinsic) {
    simd::vec128_t v = simd::fill_i8(0x5A);
    ::__m128i ref = ::_mm_set1_epi8(0x5A);
    simd::vec128_t matched = simd::match_bytes(v, simd::load_unaligned(&ref));
    int mask = simd::to_bitmask(matched);
    EXPECT_EQ(mask, 0xFFFF);
}

TEST_F(SimdUtilTest, Sse2ToBitmaskMatchesIntrinsic) {
    ::__m128i v = ::_mm_set1_epi8(static_cast<char>(0x81));
    simd::vec128_t sv = simd::load_unaligned(&v);
    int simd_mask = simd::to_bitmask(sv);
    int ref_mask = ::_mm_movemask_epi8(v);
    EXPECT_EQ(simd_mask, ref_mask);
}

TEST_F(SimdUtilTest, Sse2AddI8MatchesIntrinsic) {
    ::__m128i a = ::_mm_set1_epi8(10);
    ::__m128i b = ::_mm_set1_epi8(20);
    ::__m128i ref = ::_mm_add_epi8(a, b);
    simd::vec128_t sa = simd::load_unaligned(&a);
    simd::vec128_t sb = simd::load_unaligned(&b);
    simd::vec128_t sr = simd::add_i8(sa, sb);
    simd::vec128_t matched = simd::match_bytes(sr, simd::load_unaligned(&ref));
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, Sse2MinU8MatchesIntrinsic) {
    ::__m128i a = ::_mm_set1_epi8(50);
    ::__m128i b = ::_mm_set1_epi8(100);
    ::__m128i ref = ::_mm_min_epu8(a, b);
    simd::vec128_t sa = simd::load_unaligned(&a);
    simd::vec128_t sb = simd::load_unaligned(&b);
    simd::vec128_t sr = simd::min_u8(sa, sb);
    simd::vec128_t matched = simd::match_bytes(sr, simd::load_unaligned(&ref));
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, Sse2AvgU8MatchesIntrinsic) {
    ::__m128i a = ::_mm_set1_epi8(10);
    ::__m128i b = ::_mm_set1_epi8(20);
    ::__m128i ref = ::_mm_avg_epu8(a, b);
    simd::vec128_t sa = simd::load_unaligned(&a);
    simd::vec128_t sb = simd::load_unaligned(&b);
    simd::vec128_t sr = simd::avg_u8(sa, sb);
    simd::vec128_t matched = simd::match_bytes(sr, simd::load_unaligned(&ref));
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, Sse2CmpeqI32MatchesIntrinsic) {
    ::__m128i a = ::_mm_setr_epi32(1, 2, 3, 4);
    ::__m128i b = ::_mm_setr_epi32(1, 99, 3, 99);
    ::__m128i ref = ::_mm_cmpeq_epi32(a, b);
    simd::vec128_t sa = simd::load_unaligned(&a);
    simd::vec128_t sb = simd::load_unaligned(&b);
    simd::vec128_t sr = simd::cmpeq_i32(sa, sb);
    simd::vec128_t matched = simd::match_bytes(sr, simd::load_unaligned(&ref));
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, Sse2BitAndNotMatchesIntrinsic) {
    ::__m128i a = ::_mm_set1_epi8(0xFF);
    ::__m128i b = ::_mm_set1_epi8(0x0F);
    ::__m128i ref = ::_mm_andnot_si128(b, a);
    simd::vec128_t sa = simd::load_unaligned(&a);
    simd::vec128_t sb = simd::load_unaligned(&b);
    simd::vec128_t sr = simd::bit_andnot(sa, sb);
    simd::vec128_t matched = simd::match_bytes(sr, simd::load_unaligned(&ref));
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

#endif

#ifdef NEFORCE_SIMD_NEON

TEST_F(SimdUtilTest, NeonFillByteMatchesIntrinsic) {
    simd::vec128_t v = simd::fill_i8(0x5A);
    uint8x16_t ref = vdupq_n_u8(0x5A);
    simd::vec128_t matched = simd::match_bytes(v, ref);
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

TEST_F(SimdUtilTest, NeonAddI8MatchesIntrinsic) {
    int8x16_t a = vdupq_n_s8(10);
    int8x16_t b = vdupq_n_s8(20);
    int8x16_t ref = vaddq_s8(a, b);
    simd::vec128_t sa = vreinterpretq_u8_s8(a);
    simd::vec128_t sb = vreinterpretq_u8_s8(b);
    simd::vec128_t sr = simd::add_i8(sa, sb);
    simd::vec128_t matched = simd::match_bytes(sr, vreinterpretq_u8_s8(ref));
    EXPECT_EQ(simd::to_bitmask(matched), 0xFFFF);
}

#endif


#if defined(NEFORCE_PLATFORM_LINUX) && !defined(NEFORCE_SANITIZED_SCAN)

#    include <NeForce/core/string/string.hpp>
#    include <NeForce/core/system/sysinfo.hpp>
#    include <sys/mman.h>

namespace {
    // A NUL-terminated string that ends flush against an unmapped page. Any block
    // read that starts at the string origin and steps by 16 bytes will run off the
    // mapped page as soon as the terminator sits in the last 15 bytes, which is
    // exactly the case the aligned scan has to survive.
    class guard_page_string {
    public:
        explicit guard_page_string(const size_t length) {
            page_size_ = static_cast<size_t>(sysinfo::instance().get_system_info().page_size);
            const size_t total = page_size_ * 2;
            mapping_ = ::mmap(nullptr, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (mapping_ == MAP_FAILED) {
                mapping_ = nullptr;
                return;
            }

            auto* bytes = static_cast<char*>(mapping_);
            memory_set(bytes, 'a', total);
            if (::mprotect(bytes + page_size_, page_size_, PROT_NONE) != 0) {
                ::munmap(mapping_, total);
                mapping_ = nullptr;
                return;
            }

            // Terminator is the final byte of the mapped page.
            start_ = bytes + page_size_ - length - 1;
            start_[length] = '\0';
            length_ = length;
        }

        ~guard_page_string() {
            if (mapping_ != nullptr) {
                ::munmap(mapping_, page_size_ * 2);
            }
        }

        guard_page_string(const guard_page_string&) = delete;
        guard_page_string& operator=(const guard_page_string&) = delete;

        NEFORCE_NODISCARD bool valid() const noexcept { return mapping_ != nullptr; }
        NEFORCE_NODISCARD const char* data() const noexcept { return start_; }
        NEFORCE_NODISCARD size_t length() const noexcept { return length_; }

    private:
        void* mapping_ = nullptr;
        char* start_ = nullptr;
        size_t length_ = 0;
        size_t page_size_ = 0;
    };

    class SimdGuardPageTest : public ::testing::Test {
    protected:
        static void expect_length_within(const size_t length) {
            const guard_page_string guarded(length);
            if (!guarded.valid()) {
                GTEST_SKIP() << "mmap/mprotect unavailable";
            }
            EXPECT_EQ(string_length(guarded.data()), length);
        }
    };
} // namespace

TEST_F(SimdGuardPageTest, StringLengthAcrossShortGuardStrings) {
    for (size_t length = 1; length <= 20; ++length) {
        expect_length_within(length);
    }
}

TEST_F(SimdGuardPageTest, StringFindHitsLastCharacterBeforeTheGuardPage) {
    const guard_page_string guarded(9);
    if (!guarded.valid()) {
        GTEST_SKIP() << "mmap/mprotect unavailable";
    }

    EXPECT_EQ(simd::string_find(guarded.data(), 'a'), guarded.data());
    EXPECT_EQ(simd::string_find(guarded.data(), 'b'), nullptr);
}

TEST_F(SimdGuardPageTest, StringFindAcrossGuardStrings) {
    for (size_t length = 1; length <= 20; ++length) {
        const guard_page_string guarded(length);
        if (!guarded.valid()) {
            GTEST_SKIP() << "mmap/mprotect unavailable";
        }
        ASSERT_EQ(simd::string_find(guarded.data(), 'a'), guarded.data()) << "length " << length;
        ASSERT_EQ(simd::string_find(guarded.data(), 'z'), nullptr) << "length " << length;
    }
}

TEST_F(SimdGuardPageTest, StringCompareAcrossGuardStrings) {
    for (size_t length = 1; length <= 20; ++length) {
        const guard_page_string guarded(length);
        if (!guarded.valid()) {
            GTEST_SKIP() << "mmap/mprotect unavailable";
        }

        const string reference(length, 'a');
        ASSERT_EQ(simd::string_compare(guarded.data(), reference.data()), 0) << "length " << length;
        ASSERT_LT(simd::string_compare(guarded.data(), "b"), 0) << "length " << length;
        ASSERT_GT(simd::string_compare(guarded.data(), string(length - 1, 'a').data()), 0) << "length " << length;
    }
}

TEST_F(SimdGuardPageTest, BoundedPrimitivesAcrossGuardStrings) {
    for (size_t length = 1; length <= 20; ++length) {
        const guard_page_string guarded(length);
        if (!guarded.valid()) {
            GTEST_SKIP() << "mmap/mprotect unavailable";
        }

        EXPECT_EQ(simd::string_find(guarded.data(), 'a', length), guarded.data()) << "length " << length;
        EXPECT_EQ(simd::string_find(guarded.data(), 'z', length), nullptr) << "length " << length;
        EXPECT_EQ(simd::string_compare(guarded.data(), guarded.data(), length), 0) << "length " << length;
        EXPECT_EQ(simd::memory_find(guarded.data(), static_cast<byte_t>('a'), length), guarded.data())
                << "length " << length;
    }
}

#endif

TEST(SimdScalarBackendTest, ScalarNamespaceMatchesActiveBackend) {
    char lhs[96];
    char rhs[96];
    simd::memory_set(lhs, 'x', sizeof(lhs));
    simd::scalar::memory_set(rhs, 'x', sizeof(rhs));
    EXPECT_EQ(0, simd::memory_compare(lhs, rhs, sizeof(lhs)));
    EXPECT_EQ(0, simd::scalar::memory_compare(lhs, rhs, sizeof(lhs)));

    lhs[37] = 'q';
    rhs[37] = 'q';
    EXPECT_EQ(static_cast<const void*>(lhs + 37), simd::memory_find(lhs, 'q', sizeof(lhs)));
    EXPECT_EQ(static_cast<const void*>(rhs + 37), simd::scalar::memory_find(rhs, 'q', sizeof(rhs)));

    char text[32];
    simd::memory_set(text, 'a', sizeof(text) - 1);
    text[31] = '\0';
    EXPECT_EQ(31u, simd::string_length(text));
    EXPECT_EQ(31u, simd::scalar::string_length(text));
}

TEST(SimdBackendTest, VectorTypesAreNaturallyAligned) {
    static_assert(alignof(simd::vec128_t) == 16, "vec128_t must be 16-byte aligned");
    static_assert(alignof(simd::vec128f_t) == 16, "vec128f_t must be 16-byte aligned");
    static_assert(alignof(simd::vec128d_t) == 16, "vec128d_t must be 16-byte aligned");
    static_assert(alignof(simd::vec256_t) == 32, "vec256_t must be 32-byte aligned");
    static_assert(alignof(simd::vec256f_t) == 32, "vec256f_t must be 32-byte aligned");
    static_assert(alignof(simd::vec256d_t) == 32, "vec256d_t must be 32-byte aligned");
    static_assert(alignof(simd::vec512_t) == 64, "vec512_t must be 64-byte aligned");
    static_assert(alignof(simd::vec512f_t) == 64, "vec512f_t must be 64-byte aligned");
    static_assert(alignof(simd::vec512d_t) == 64, "vec512d_t must be 64-byte aligned");
    EXPECT_EQ(sizeof(simd::vec128_t), 16u);
    EXPECT_EQ(sizeof(simd::vec256_t), 32u);
    EXPECT_EQ(sizeof(simd::vec512_t), 64u);
}

TEST_F(SimdUtilTest, StreamLoadStoreAcceptsUnalignedPointers) {
    alignas(64) byte_t source[96];
    alignas(64) byte_t target[128];
    for (int i = 0; i < 96; ++i) {
        source[i] = static_cast<byte_t>((i * 29) + 3);
    }
    simd::vec128_t v128 = simd::loadu_si128(source);
    simd::vec256_t v256 = simd::loadu_si256(source);
    simd::vec512_t v512 = simd::loadu_si512(source);

    simd::store_stream(target + 1, v128);
    EXPECT_EQ(simd::memory_compare(target + 1, source, 16), 0);
    simd::store_stream256(target + 17, v256);
    EXPECT_EQ(simd::memory_compare(target + 17, source, 32), 0);
    simd::store_stream512(target + 33, v512);
    EXPECT_EQ(simd::memory_compare(target + 33, source, 64), 0);

    simd::vec128_t reloaded = simd::load_stream(source + 5);
    EXPECT_EQ(simd::to_bitmask(simd::match_bytes(reloaded, simd::loadu_si128(source + 5))), 0xFFFF);
}

TEST(SimdScalarBackendTest, LaneGetSetRoundTrip) {
    simd::vec128_t v;
    for (int i = 0; i < 8; ++i) {
        simd::scalar::lane_set<int16_t>(v, static_cast<size_t>(i), static_cast<int16_t>((i * 3) - 7));
    }
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(simd::scalar::lane_get<int16_t>(v, static_cast<size_t>(i)), static_cast<int16_t>((i * 3) - 7));
    }
    for (int i = 0; i < 2; ++i) {
        simd::scalar::lane_set<int64_t>(v, static_cast<size_t>(i), static_cast<int64_t>(i) - 0x0123456789ABCDEFLL);
    }
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(simd::scalar::lane_get<int64_t>(v, static_cast<size_t>(i)),
                  static_cast<int64_t>(i) - 0x0123456789ABCDEFLL);
    }
    const simd::vec128_t bytes = simd::fill_i8(0x5A);
    EXPECT_EQ(simd::scalar::lane_get<uint8_t>(bytes, 5), 0x5Au);
    EXPECT_EQ(simd::scalar::lane_get<byte_t>(bytes, 15), 0x5Au);
}

TEST(SimdScalarBackendTest, FloatCompareMasksMatchLanePredicates) {
    float lhs[4] = {1.0F, 2.0F, 3.0F, 4.0F};
    float rhs[4] = {4.0F, 3.0F, 2.0F, 1.0F};
    simd::vec128f_t a;
    simd::vec128f_t b;
    neforce::memory_copy(&a, lhs, sizeof(lhs));
    neforce::memory_copy(&b, rhs, sizeof(rhs));

    uint32_t lanes[4];
    simd::vec128f_t r = simd::scalar::cmpeq_f32(a, b);
    neforce::memory_copy(lanes, &r, sizeof(lanes));
    EXPECT_EQ(lanes[0], 0u);
    EXPECT_EQ(lanes[1], 0u);
    EXPECT_EQ(lanes[2], 0u);
    EXPECT_EQ(lanes[3], 0u);

    r = simd::scalar::cmpgt_f32(a, b);
    neforce::memory_copy(lanes, &r, sizeof(lanes));
    EXPECT_EQ(lanes[0], 0u);
    EXPECT_EQ(lanes[1], 0u);
    EXPECT_EQ(lanes[2], 0xFFFFFFFFu);
    EXPECT_EQ(lanes[3], 0xFFFFFFFFu);

    r = simd::scalar::cmpge_f32(a, b);
    neforce::memory_copy(lanes, &r, sizeof(lanes));
    EXPECT_EQ(lanes[0], 0u);
    EXPECT_EQ(lanes[1], 0u);
    EXPECT_EQ(lanes[2], 0xFFFFFFFFu);
    EXPECT_EQ(lanes[3], 0xFFFFFFFFu);

    r = simd::scalar::cmplt_f32(a, b);
    neforce::memory_copy(lanes, &r, sizeof(lanes));
    EXPECT_EQ(lanes[0], 0xFFFFFFFFu);
    EXPECT_EQ(lanes[1], 0xFFFFFFFFu);
    EXPECT_EQ(lanes[2], 0u);
    EXPECT_EQ(lanes[3], 0u);

    r = simd::scalar::cmple_f32(a, b);
    neforce::memory_copy(lanes, &r, sizeof(lanes));
    EXPECT_EQ(lanes[0], 0xFFFFFFFFu);
    EXPECT_EQ(lanes[1], 0xFFFFFFFFu);
    EXPECT_EQ(lanes[2], 0u);
    EXPECT_EQ(lanes[3], 0u);

    double wide_lhs[2] = {1.0, 2.0};
    double wide_rhs[2] = {4.0, 3.0};
    simd::vec128d_t da;
    simd::vec128d_t db;
    neforce::memory_copy(&da, wide_lhs, sizeof(wide_lhs));
    neforce::memory_copy(&db, wide_rhs, sizeof(wide_rhs));

    uint64_t wide_lanes[2];
    simd::vec128d_t dr = simd::scalar::cmpeq_f64(da, db);
    neforce::memory_copy(wide_lanes, &dr, sizeof(wide_lanes));
    EXPECT_EQ(wide_lanes[0], 0u);
    EXPECT_EQ(wide_lanes[1], 0u);

    dr = simd::scalar::cmpgt_f64(da, db);
    neforce::memory_copy(wide_lanes, &dr, sizeof(wide_lanes));
    EXPECT_EQ(wide_lanes[0], 0u);
    EXPECT_EQ(wide_lanes[1], 0u);

    dr = simd::scalar::cmpge_f64(da, db);
    neforce::memory_copy(wide_lanes, &dr, sizeof(wide_lanes));
    EXPECT_EQ(wide_lanes[0], 0u);
    EXPECT_EQ(wide_lanes[1], 0u);

    dr = simd::scalar::cmplt_f64(da, db);
    neforce::memory_copy(wide_lanes, &dr, sizeof(wide_lanes));
    EXPECT_EQ(wide_lanes[0], 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(wide_lanes[1], 0xFFFFFFFFFFFFFFFFULL);

    dr = simd::scalar::cmple_f64(da, db);
    neforce::memory_copy(wide_lanes, &dr, sizeof(wide_lanes));
    EXPECT_EQ(wide_lanes[0], 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(wide_lanes[1], 0xFFFFFFFFFFFFFFFFULL);
}

TEST_F(SimdUtilTest, ShiftBytesByFullWidthYieldsZero) {
    byte_t raw[16];
    for (int i = 0; i < 16; ++i) {
        raw[i] = static_cast<byte_t>((i * 37) + 1);
    }
    simd::vec128_t v = simd::load_unaligned(raw);
    simd::vec128_t shifted_left = simd::shift_left_bytes<16>(v);
    simd::vec128_t shifted_right = simd::shift_right_bytes<16>(v);
    EXPECT_TRUE(simd::is_all_zero(shifted_left));
    EXPECT_TRUE(simd::is_all_zero(shifted_right));
    EXPECT_EQ(simd::to_bitmask(simd::match_bytes(shifted_left, simd::scalar::shift_left_bytes<16>(v))), 0xFFFF);
    EXPECT_EQ(simd::to_bitmask(simd::match_bytes(shifted_right, simd::scalar::shift_right_bytes<16>(v))), 0xFFFF);
}

TEST(SimdBackendDifferentialTest, ElementWiseKernelsMatchScalarBackend) {
    uint32_t state = 0x9e3779b9U;
    auto next = [&state]() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    };

    for (int iter = 0; iter < 512; ++iter) {
        alignas(16) byte_t raw_a[16];
        alignas(16) byte_t raw_b[16];
        for (int i = 0; i < 16; ++i) {
            raw_a[i] = static_cast<byte_t>(next());
            raw_b[i] = static_cast<byte_t>(next());
        }
        simd::vec128_t a;
        simd::vec128_t b;
        simd::memory_copy(&a, raw_a, 16);
        simd::memory_copy(&b, raw_b, 16);

        alignas(16) byte_t raw_indices[16];
        for (int i = 0; i < 16; ++i) {
            raw_indices[i] = static_cast<byte_t>(next() & 0x0FU);
        }
        simd::vec128_t indices;
        simd::memory_copy(&indices, raw_indices, 16);

        auto same = [](simd::vec128_t lhs, simd::vec128_t rhs) {
            byte_t l[16];
            byte_t r[16];
            neforce::memory_copy(l, &lhs, 16);
            neforce::memory_copy(r, &rhs, 16);
            return neforce::memory_compare(l, r, 16) == 0;
        };

        EXPECT_TRUE(same(simd::add_i8(a, b), simd::scalar::add_i8(a, b)));
        EXPECT_TRUE(same(simd::sub_i8(a, b), simd::scalar::sub_i8(a, b)));
        EXPECT_TRUE(same(simd::add_i16(a, b), simd::scalar::add_i16(a, b)));
        EXPECT_TRUE(same(simd::sub_i16(a, b), simd::scalar::sub_i16(a, b)));
        EXPECT_TRUE(same(simd::add_i32(a, b), simd::scalar::add_i32(a, b)));
        EXPECT_TRUE(same(simd::sub_i32(a, b), simd::scalar::sub_i32(a, b)));
        EXPECT_TRUE(same(simd::mullo_i16(a, b), simd::scalar::mullo_i16(a, b)));
        EXPECT_TRUE(same(simd::mullo_i32(a, b), simd::scalar::mullo_i32(a, b)));
        EXPECT_TRUE(same(simd::mulhi_i16(a, b), simd::scalar::mulhi_i16(a, b)));
        EXPECT_TRUE(same(simd::madds_i8x16(a, b), simd::scalar::madds_i8x16(a, b)));
        EXPECT_TRUE(same(simd::abs_i8(a), simd::scalar::abs_i8(a)));
        EXPECT_TRUE(same(simd::abs_i16(a), simd::scalar::abs_i16(a)));
        EXPECT_TRUE(same(simd::min_i8(a, b), simd::scalar::min_i8(a, b)));
        EXPECT_TRUE(same(simd::max_i8(a, b), simd::scalar::max_i8(a, b)));
        EXPECT_TRUE(same(simd::min_u16(a, b), simd::scalar::min_u16(a, b)));
        EXPECT_TRUE(same(simd::max_u16(a, b), simd::scalar::max_u16(a, b)));
        EXPECT_TRUE(same(simd::avg_u8(a, b), simd::scalar::avg_u8(a, b)));
        EXPECT_TRUE(same(simd::avg_u16(a, b), simd::scalar::avg_u16(a, b)));
        EXPECT_TRUE(same(simd::saturated_add_i8(a, b), simd::scalar::saturated_add_i8(a, b)));
        EXPECT_TRUE(same(simd::saturated_sub_i8(a, b), simd::scalar::saturated_sub_i8(a, b)));
        EXPECT_TRUE(same(simd::saturated_add_u8(a, b), simd::scalar::saturated_add_u8(a, b)));
        EXPECT_TRUE(same(simd::saturated_sub_u8(a, b), simd::scalar::saturated_sub_u8(a, b)));
        EXPECT_TRUE(same(simd::bit_and(a, b), simd::scalar::bit_and(a, b)));
        EXPECT_TRUE(same(simd::bit_or(a, b), simd::scalar::bit_or(a, b)));
        EXPECT_TRUE(same(simd::bit_xor(a, b), simd::scalar::bit_xor(a, b)));
        EXPECT_TRUE(same(simd::bit_not(a), simd::scalar::bit_not(a)));
        EXPECT_TRUE(same(simd::bit_andnot(a, b), simd::scalar::bit_andnot(a, b)));
        EXPECT_TRUE(same(simd::cmpeq_i8(a, b), simd::scalar::cmpeq_i8(a, b)));
        EXPECT_TRUE(same(simd::cmpgt_i8(a, b), simd::scalar::cmpgt_i8(a, b)));
        EXPECT_TRUE(same(simd::cmpeq_i16(a, b), simd::scalar::cmpeq_i16(a, b)));
        EXPECT_TRUE(same(simd::cmpgt_i16(a, b), simd::scalar::cmpgt_i16(a, b)));
        EXPECT_TRUE(same(simd::cmpeq_i32(a, b), simd::scalar::cmpeq_i32(a, b)));
        EXPECT_TRUE(same(simd::cmpgt_i32(a, b), simd::scalar::cmpgt_i32(a, b)));
        EXPECT_TRUE(same(simd::match_bytes(a, b), simd::scalar::match_bytes(a, b)));
        EXPECT_TRUE(same(simd::fill_i8(raw_a[0]), simd::scalar::fill_i8(raw_a[0])));
        EXPECT_TRUE(same(simd::load_unaligned(raw_a), simd::scalar::load_unaligned(raw_a)));
        EXPECT_EQ(simd::to_bitmask(a), simd::scalar::to_bitmask(a));
        EXPECT_EQ(simd::contains_byte(a, raw_b[3]), simd::scalar::contains_byte(a, raw_b[3]));
        EXPECT_EQ(simd::find_first_byte(a, raw_b[5]), simd::scalar::find_first_byte(a, raw_b[5]));
        EXPECT_EQ(simd::is_all_zero(a), simd::scalar::is_all_zero(a));
        EXPECT_EQ(simd::has_any_zero(a), simd::scalar::has_any_zero(a));
        EXPECT_TRUE(same(simd::blend_bytes(a, b, indices), simd::scalar::blend_bytes(a, b, indices)));
        EXPECT_TRUE(same(simd::shuffle_bytes(a, indices), simd::scalar::shuffle_bytes(a, indices)));
        EXPECT_TRUE(same(simd::reverse_bytes(a), simd::scalar::reverse_bytes(a)));
        EXPECT_TRUE(same(simd::shift_left_bytes<8>(a), simd::scalar::shift_left_bytes<8>(a)));
        EXPECT_TRUE(same(simd::shift_right_bytes<8>(a), simd::scalar::shift_right_bytes<8>(a)));
        EXPECT_TRUE(same(simd::shift_left_bytes<16>(a), simd::scalar::shift_left_bytes<16>(a)));
        EXPECT_TRUE(same(simd::shift_right_bytes<16>(a), simd::scalar::shift_right_bytes<16>(a)));
        EXPECT_EQ(simd::popcount(a), simd::scalar::popcount(a));
        EXPECT_EQ(simd::count_byte(a, raw_b[3]), simd::scalar::count_byte(a, raw_b[3]));
        EXPECT_EQ(simd::find_last_byte(a, raw_a[9]), simd::scalar::find_last_byte(a, raw_a[9]));
    }
}

namespace {

    template <typename RefFn>
    void reference_block_binary(byte_t* want, const byte_t* lhs, const byte_t* rhs, size_t elems, size_t elem_bytes,
                                RefFn ref) {
        const size_t lanes = 16 / elem_bytes;
        alignas(16) byte_t left[16];
        alignas(16) byte_t right[16];
        for (size_t i = 0; i < elems; ++i) {
            const size_t lane = i % lanes;
            const size_t base = (i - lane) * elem_bytes;
            neforce::memory_set(left, 0, sizeof(left));
            neforce::memory_set(right, 0, sizeof(right));
            neforce::memory_copy(left, lhs + base, 16);
            neforce::memory_copy(right, rhs + base, 16);
            const simd::vec128_t out = ref(simd::loadu_si128(left), simd::loadu_si128(right));
            byte_t lanes_bytes[16];
            simd::storeu_si128(lanes_bytes, out);
            neforce::memory_copy(want + (i * elem_bytes), lanes_bytes + (lane * elem_bytes), elem_bytes);
        }
    }

    template <typename RefFn>
    void reference_block_unary(byte_t* want, const byte_t* src, size_t elems, size_t elem_bytes, RefFn ref) {
        const size_t lanes = 16 / elem_bytes;
        alignas(16) byte_t input[16];
        for (size_t i = 0; i < elems; ++i) {
            const size_t lane = i % lanes;
            const size_t base = (i - lane) * elem_bytes;
            neforce::memory_set(input, 0, sizeof(input));
            neforce::memory_copy(input, src + base, 16);
            const simd::vec128_t out = ref(simd::loadu_si128(input));
            byte_t lanes_bytes[16];
            simd::storeu_si128(lanes_bytes, out);
            neforce::memory_copy(want + (i * elem_bytes), lanes_bytes + (lane * elem_bytes), elem_bytes);
        }
    }

    void check_block_binary(const char* name, void (*block)(void*, const void*, const void*, size_t),
                            simd::vec128_t (*ref)(simd::vec128_t, simd::vec128_t), size_t elem_bytes) {
        static const size_t sizes[] = {0, 1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 33, 48};
        byte_t lhs[512];
        byte_t rhs[512];
        byte_t got[512];
        byte_t want[512];
        for (size_t i = 0; i < sizeof(lhs); ++i) {
            lhs[i] = static_cast<byte_t>((i * 37) + 11);
            rhs[i] = static_cast<byte_t>((i * 53) + 7);
        }
        for (size_t size: sizes) {
            const size_t bytes = size * elem_bytes;
            neforce::memory_set(got, 0xCD, sizeof(got));
            neforce::memory_set(want, 0xCD, sizeof(want));
            block(got, lhs, rhs, size);
            reference_block_binary(want, lhs, rhs, size, elem_bytes, ref);
            EXPECT_EQ(neforce::memory_compare(got, want, bytes), 0) << name << " size=" << size;
            EXPECT_EQ(got[bytes], static_cast<byte_t>(0xCD)) << name << " overflow size=" << size;
        }
        block(got, lhs, rhs, 0);
        block(nullptr, lhs, rhs, 8);
        block(got, nullptr, rhs, 8);
        block(got, lhs, nullptr, 8);
    }

    void check_block_unary(const char* name, void (*block)(void*, const void*, size_t),
                           simd::vec128_t (*ref)(simd::vec128_t), size_t elem_bytes) {
        static const size_t sizes[] = {0, 1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 33, 48};
        byte_t src[512];
        byte_t got[512];
        byte_t want[512];
        for (size_t i = 0; i < sizeof(src); ++i) {
            src[i] = static_cast<byte_t>((i * 29) + 5);
        }
        for (size_t size: sizes) {
            const size_t bytes = size * elem_bytes;
            neforce::memory_set(got, 0xCD, sizeof(got));
            neforce::memory_set(want, 0xCD, sizeof(want));
            block(got, src, size);
            reference_block_unary(want, src, size, elem_bytes, ref);
            EXPECT_EQ(neforce::memory_compare(got, want, bytes), 0) << name << " size=" << size;
            EXPECT_EQ(got[bytes], static_cast<byte_t>(0xCD)) << name << " overflow size=" << size;
        }
        block(got, src, 0);
        block(nullptr, src, 8);
        block(got, nullptr, 8);
    }

} // namespace

TEST(SimdBlockTest, KernelsMatchElementWiseScalar) {
    check_block_binary("add_i8_block", simd::add_i8_block, simd::scalar::add_i8, 1);
    check_block_binary("add_i16_block", simd::add_i16_block, simd::scalar::add_i16, 2);
    check_block_binary("add_i32_block", simd::add_i32_block, simd::scalar::add_i32, 4);
    check_block_binary("add_i64_block", simd::add_i64_block, simd::scalar::add_i64, 8);
    check_block_binary("sub_i8_block", simd::sub_i8_block, simd::scalar::sub_i8, 1);
    check_block_binary("sub_i16_block", simd::sub_i16_block, simd::scalar::sub_i16, 2);
    check_block_binary("sub_i32_block", simd::sub_i32_block, simd::scalar::sub_i32, 4);
    check_block_binary("sub_i64_block", simd::sub_i64_block, simd::scalar::sub_i64, 8);
    check_block_binary("mullo_i16_block", simd::mullo_i16_block, simd::scalar::mullo_i16, 2);
    check_block_binary("mullo_i32_block", simd::mullo_i32_block, simd::scalar::mullo_i32, 4);
    check_block_binary("mulhi_i16_block", simd::mulhi_i16_block, simd::scalar::mulhi_i16, 2);
    check_block_binary("madds_i8x16_block", simd::madds_i8x16_block, simd::scalar::madds_i8x16, 2);
    check_block_binary("saturated_add_i8_block", simd::saturated_add_i8_block, simd::scalar::saturated_add_i8, 1);
    check_block_binary("saturated_add_i16_block", simd::saturated_add_i16_block, simd::scalar::saturated_add_i16, 2);
    check_block_binary("saturated_add_u8_block", simd::saturated_add_u8_block, simd::scalar::saturated_add_u8, 1);
    check_block_binary("saturated_add_u16_block", simd::saturated_add_u16_block, simd::scalar::saturated_add_u16, 2);
    check_block_binary("saturated_sub_i8_block", simd::saturated_sub_i8_block, simd::scalar::saturated_sub_i8, 1);
    check_block_binary("saturated_sub_i16_block", simd::saturated_sub_i16_block, simd::scalar::saturated_sub_i16, 2);
    check_block_binary("saturated_sub_u8_block", simd::saturated_sub_u8_block, simd::scalar::saturated_sub_u8, 1);
    check_block_binary("saturated_sub_u16_block", simd::saturated_sub_u16_block, simd::scalar::saturated_sub_u16, 2);
    check_block_unary("abs_i8_block", simd::abs_i8_block, simd::scalar::abs_i8, 1);
    check_block_unary("abs_i16_block", simd::abs_i16_block, simd::scalar::abs_i16, 2);
    check_block_unary("abs_i32_block", simd::abs_i32_block, simd::scalar::abs_i32, 4);
    check_block_binary("min_i8_block", simd::min_i8_block, simd::scalar::min_i8, 1);
    check_block_binary("min_i16_block", simd::min_i16_block, simd::scalar::min_i16, 2);
    check_block_binary("min_i32_block", simd::min_i32_block, simd::scalar::min_i32, 4);
    check_block_binary("min_u8_block", simd::min_u8_block, simd::scalar::min_u8, 1);
    check_block_binary("min_u16_block", simd::min_u16_block, simd::scalar::min_u16, 2);
    check_block_binary("min_u32_block", simd::min_u32_block, simd::scalar::min_u32, 4);
    check_block_binary("max_i8_block", simd::max_i8_block, simd::scalar::max_i8, 1);
    check_block_binary("max_i16_block", simd::max_i16_block, simd::scalar::max_i16, 2);
    check_block_binary("max_i32_block", simd::max_i32_block, simd::scalar::max_i32, 4);
    check_block_binary("max_u8_block", simd::max_u8_block, simd::scalar::max_u8, 1);
    check_block_binary("max_u16_block", simd::max_u16_block, simd::scalar::max_u16, 2);
    check_block_binary("max_u32_block", simd::max_u32_block, simd::scalar::max_u32, 4);
    check_block_binary("avg_u8_block", simd::avg_u8_block, simd::scalar::avg_u8, 1);
    check_block_binary("avg_u16_block", simd::avg_u16_block, simd::scalar::avg_u16, 2);
    check_block_binary("bit_and_block", simd::bit_and_block, simd::scalar::bit_and, 1);
    check_block_binary("bit_or_block", simd::bit_or_block, simd::scalar::bit_or, 1);
    check_block_binary("bit_xor_block", simd::bit_xor_block, simd::scalar::bit_xor, 1);
    check_block_binary("bit_andnot_block", simd::bit_andnot_block, simd::scalar::bit_andnot, 1);
    check_block_unary("bit_not_block", simd::bit_not_block, simd::scalar::bit_not, 1);
    check_block_binary("cmpeq_i8_block", simd::cmpeq_i8_block, simd::scalar::cmpeq_i8, 1);
    check_block_binary("cmpeq_i16_block", simd::cmpeq_i16_block, simd::scalar::cmpeq_i16, 2);
    check_block_binary("cmpeq_i32_block", simd::cmpeq_i32_block, simd::scalar::cmpeq_i32, 4);
    check_block_binary("cmpeq_i64_block", simd::cmpeq_i64_block, simd::scalar::cmpeq_i64, 8);
    check_block_binary("cmpgt_i8_block", simd::cmpgt_i8_block, simd::scalar::cmpgt_i8, 1);
    check_block_binary("cmpgt_i16_block", simd::cmpgt_i16_block, simd::scalar::cmpgt_i16, 2);
    check_block_binary("cmpgt_i32_block", simd::cmpgt_i32_block, simd::scalar::cmpgt_i32, 4);
    check_block_binary("cmpgt_i64_block", simd::cmpgt_i64_block, simd::scalar::cmpgt_i64, 8);
    check_block_binary(
            "cmpeq_f32_block", simd::cmpeq_f32_block,
            [](simd::vec128_t a, simd::vec128_t b) {
                simd::vec128f_t fa;
                simd::vec128f_t fb;
                neforce::memory_copy(&fa, &a, 16);
                neforce::memory_copy(&fb, &b, 16);
                const simd::vec128f_t r = simd::scalar::cmpeq_f32(fa, fb);
                simd::vec128_t out;
                neforce::memory_copy(&out, &r, 16);
                return out;
            },
            4);
    check_block_binary(
            "cmpgt_f32_block", simd::cmpgt_f32_block,
            [](simd::vec128_t a, simd::vec128_t b) {
                simd::vec128f_t fa;
                simd::vec128f_t fb;
                neforce::memory_copy(&fa, &a, 16);
                neforce::memory_copy(&fb, &b, 16);
                const simd::vec128f_t r = simd::scalar::cmpgt_f32(fa, fb);
                simd::vec128_t out;
                neforce::memory_copy(&out, &r, 16);
                return out;
            },
            4);
    check_block_binary(
            "cmpge_f32_block", simd::cmpge_f32_block,
            [](simd::vec128_t a, simd::vec128_t b) {
                simd::vec128f_t fa;
                simd::vec128f_t fb;
                neforce::memory_copy(&fa, &a, 16);
                neforce::memory_copy(&fb, &b, 16);
                const simd::vec128f_t r = simd::scalar::cmpge_f32(fa, fb);
                simd::vec128_t out;
                neforce::memory_copy(&out, &r, 16);
                return out;
            },
            4);
    check_block_binary(
            "cmplt_f32_block", simd::cmplt_f32_block,
            [](simd::vec128_t a, simd::vec128_t b) {
                simd::vec128f_t fa;
                simd::vec128f_t fb;
                neforce::memory_copy(&fa, &a, 16);
                neforce::memory_copy(&fb, &b, 16);
                const simd::vec128f_t r = simd::scalar::cmplt_f32(fa, fb);
                simd::vec128_t out;
                neforce::memory_copy(&out, &r, 16);
                return out;
            },
            4);
    check_block_binary(
            "cmple_f32_block", simd::cmple_f32_block,
            [](simd::vec128_t a, simd::vec128_t b) {
                simd::vec128f_t fa;
                simd::vec128f_t fb;
                neforce::memory_copy(&fa, &a, 16);
                neforce::memory_copy(&fb, &b, 16);
                const simd::vec128f_t r = simd::scalar::cmple_f32(fa, fb);
                simd::vec128_t out;
                neforce::memory_copy(&out, &r, 16);
                return out;
            },
            4);
    check_block_binary(
            "cmpeq_f64_block", simd::cmpeq_f64_block,
            [](simd::vec128_t a, simd::vec128_t b) {
                simd::vec128d_t fa;
                simd::vec128d_t fb;
                neforce::memory_copy(&fa, &a, 16);
                neforce::memory_copy(&fb, &b, 16);
                const simd::vec128d_t r = simd::scalar::cmpeq_f64(fa, fb);
                simd::vec128_t out;
                neforce::memory_copy(&out, &r, 16);
                return out;
            },
            8);
    check_block_binary(
            "cmpgt_f64_block", simd::cmpgt_f64_block,
            [](simd::vec128_t a, simd::vec128_t b) {
                simd::vec128d_t fa;
                simd::vec128d_t fb;
                neforce::memory_copy(&fa, &a, 16);
                neforce::memory_copy(&fb, &b, 16);
                const simd::vec128d_t r = simd::scalar::cmpgt_f64(fa, fb);
                simd::vec128_t out;
                neforce::memory_copy(&out, &r, 16);
                return out;
            },
            8);
    check_block_binary(
            "cmpge_f64_block", simd::cmpge_f64_block,
            [](simd::vec128_t a, simd::vec128_t b) {
                simd::vec128d_t fa;
                simd::vec128d_t fb;
                neforce::memory_copy(&fa, &a, 16);
                neforce::memory_copy(&fb, &b, 16);
                const simd::vec128d_t r = simd::scalar::cmpge_f64(fa, fb);
                simd::vec128_t out;
                neforce::memory_copy(&out, &r, 16);
                return out;
            },
            8);
    check_block_binary(
            "cmplt_f64_block", simd::cmplt_f64_block,
            [](simd::vec128_t a, simd::vec128_t b) {
                simd::vec128d_t fa;
                simd::vec128d_t fb;
                neforce::memory_copy(&fa, &a, 16);
                neforce::memory_copy(&fb, &b, 16);
                const simd::vec128d_t r = simd::scalar::cmplt_f64(fa, fb);
                simd::vec128_t out;
                neforce::memory_copy(&out, &r, 16);
                return out;
            },
            8);
    check_block_binary(
            "cmple_f64_block", simd::cmple_f64_block,
            [](simd::vec128_t a, simd::vec128_t b) {
                simd::vec128d_t fa;
                simd::vec128d_t fb;
                neforce::memory_copy(&fa, &a, 16);
                neforce::memory_copy(&fb, &b, 16);
                const simd::vec128d_t r = simd::scalar::cmple_f64(fa, fb);
                simd::vec128_t out;
                neforce::memory_copy(&out, &r, 16);
                return out;
            },
            8);
}
