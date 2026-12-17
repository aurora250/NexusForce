#include <NeForce/core/simd/scalar/memory.hpp>
#include "../simd_cases.hpp"
using namespace neforce;

TEST(SimdScalarMemoryTest, PartialLoadStoreAndBothOverlapDirections) {
    simd_test::memory_boundaries(simd::scalar::memory_move, simd::scalar::loadl_epi64, simd::scalar::storel_epi64);
}

TEST(SimdScalarMemoryTest, CopyCompareGuardsAndBoundaries) {
    alignas(64) byte_t src[4200]{};
    alignas(64) byte_t dst[4200]{};
    for (size_t i = 0; i < sizeof(src); ++i) {
        src[i] = static_cast<byte_t>((i * 29 + 7) & 0xFF);
    }
    EXPECT_EQ(simd::scalar::memory_copy(nullptr, src, 16), nullptr);
    EXPECT_EQ(simd::scalar::memory_copy(dst, nullptr, 16), nullptr);
    EXPECT_EQ(simd::scalar::memory_copy(dst, src, 0), static_cast<void*>(dst));
    EXPECT_EQ(simd::scalar::memory_copy_offset(nullptr, src, 16), nullptr);
    EXPECT_EQ(simd::scalar::memory_copy_offset(dst, nullptr, 16), nullptr);
    EXPECT_EQ(simd::scalar::memory_copy_offset(dst, src, 0), static_cast<void*>(dst));
    EXPECT_EQ(simd::scalar::memory_copy(nullptr, nullptr, 0), nullptr);

    const size_t counts[] = {1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129, 255, 256, 300};
    for (const size_t count: counts) {
        SCOPED_TRACE(count);
        simd::scalar::memory_set(dst, 0xAA, sizeof(dst));
        EXPECT_EQ(simd::scalar::memory_copy(dst + 1, src + 1, count), static_cast<void*>(dst + 1));
        EXPECT_EQ(dst[0], byte_t(0xAA));
        EXPECT_EQ(dst[count + 1], byte_t(0xAA));
        for (size_t i = 0; i < count; ++i) {
            ASSERT_EQ(dst[1 + i], src[1 + i]) << i;
        }
        simd::scalar::memory_set(dst, 0x55, sizeof(dst));
        EXPECT_EQ(simd::scalar::memory_copy_offset(dst + 1, src + 1, count), static_cast<void*>(dst + 1 + count));
        EXPECT_EQ(dst[0], byte_t(0x55));
        EXPECT_EQ(dst[count + 1], byte_t(0x55));
        for (size_t i = 0; i < count; ++i) {
            ASSERT_EQ(dst[1 + i], src[1 + i]) << i;
        }
    }
    simd::scalar::memory_set(dst, 0xCC, sizeof(dst));
    EXPECT_EQ(simd::scalar::memory_copy(dst, src, 4100), static_cast<void*>(dst));
    for (size_t i = 0; i < 4100; ++i) {
        ASSERT_EQ(dst[i], src[i]) << i;
    }
    EXPECT_EQ(dst[4100], byte_t(0xCC));

    EXPECT_EQ(simd::scalar::memory_compare(nullptr, nullptr, 10), 0);
    EXPECT_LT(simd::scalar::memory_compare(nullptr, src, 10), 0);
    EXPECT_GT(simd::scalar::memory_compare(src, nullptr, 10), 0);
    EXPECT_EQ(simd::scalar::memory_compare(src, dst, 0), 0);
    EXPECT_EQ(simd::scalar::memory_compare(src, src, 300), 0);

    alignas(16) byte_t lhs[512];
    alignas(16) byte_t rhs[512];
    for (size_t i = 0; i < sizeof(lhs); ++i) {
        lhs[i] = static_cast<byte_t>(i & 0xFF);
        rhs[i] = lhs[i];
    }
    const size_t diff_positions[] = {0, 1, 15, 16, 31, 32, 63, 64, 127, 128, 255, 256, 300, 511};
    for (const size_t pos: diff_positions) {
        SCOPED_TRACE(pos);
        const byte_t original = lhs[pos];
        lhs[pos] = 0x10;
        rhs[pos] = 0x20;
        EXPECT_LT(simd::scalar::memory_compare(lhs, rhs, pos + 1), 0);
        EXPECT_GT(simd::scalar::memory_compare(rhs, lhs, pos + 1), 0);
        EXPECT_EQ(simd::scalar::memory_compare(lhs, rhs, pos), 0);
        lhs[pos] = original;
        rhs[pos] = original;
    }
}

TEST(SimdScalarMemoryTest, MoveSetZeroAndLargePaths) {
    alignas(64) byte_t buffer[5200]{};
    const auto pattern = [](const size_t index) { return static_cast<byte_t>((index * 37 + 11) & 0xFF); };
    const auto reset = [&] {
        for (size_t i = 0; i < sizeof(buffer); ++i) {
            buffer[i] = pattern(i);
        }
    };
    EXPECT_EQ(simd::scalar::memory_move(nullptr, buffer, 10), nullptr);
    EXPECT_EQ(simd::scalar::memory_move(buffer, nullptr, 10), nullptr);
    EXPECT_EQ(simd::scalar::memory_move(buffer, buffer + 1, 0), static_cast<void*>(buffer));

    const size_t counts[] = {1, 3, 7, 8, 15, 16, 17, 31, 32, 33, 127, 128, 129, 1024, 2048};
    for (const size_t count: counts) {
        SCOPED_TRACE(count);
        reset();
        EXPECT_EQ(simd::scalar::memory_move(buffer + 2, buffer + 1, count), static_cast<void*>(buffer + 2));
        for (size_t j = 0; j < count; ++j) {
            ASSERT_EQ(buffer[2 + j], pattern(1 + j)) << j;
        }
        reset();
        EXPECT_EQ(simd::scalar::memory_move(buffer + 1, buffer + 2, count), static_cast<void*>(buffer + 1));
        for (size_t j = 0; j < count; ++j) {
            ASSERT_EQ(buffer[1 + j], pattern(2 + j)) << j;
        }
    }
    for (const size_t count: {size_t{4096}, size_t{4300}}) {
        reset();
        EXPECT_EQ(simd::scalar::memory_move(buffer + 1, buffer, count), static_cast<void*>(buffer + 1));
        for (size_t j = 0; j < count; ++j) {
            ASSERT_EQ(buffer[1 + j], pattern(j)) << j;
        }
        reset();
        EXPECT_EQ(simd::scalar::memory_move(buffer, buffer + 1, count), static_cast<void*>(buffer));
        for (size_t j = 0; j < count; ++j) {
            ASSERT_EQ(buffer[j], pattern(1 + j)) << j;
        }
    }
    EXPECT_EQ(simd::scalar::memory_move_large(buffer + 1, buffer, 1024), static_cast<void*>(buffer + 1));
    EXPECT_EQ(simd::scalar::memory_move_large(buffer, buffer + 1, 1024), static_cast<void*>(buffer));
    EXPECT_EQ(simd::scalar::memory_move_large(buffer + 1, buffer + 1, 1024), static_cast<void*>(buffer + 1));

    EXPECT_EQ(simd::scalar::memory_set(nullptr, 1, 10), nullptr);
    simd::scalar::memory_set(buffer, 0xAA, sizeof(buffer));
    EXPECT_EQ(simd::scalar::memory_set(buffer, 0x7E, 0), static_cast<void*>(buffer));
    const size_t set_counts[] = {1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 127, 128, 129, 300, 4096, 4200};
    for (const size_t count: set_counts) {
        SCOPED_TRACE(count);
        simd::scalar::memory_set(buffer, 0xAA, sizeof(buffer));
        EXPECT_EQ(simd::scalar::memory_set(buffer + 2, 0x5C, count), static_cast<void*>(buffer + 2));
        EXPECT_EQ(buffer[1], byte_t(0xAA));
        EXPECT_EQ(buffer[2 + count], byte_t(0xAA));
        for (size_t i = 0; i < count; ++i) {
            ASSERT_EQ(buffer[2 + i], byte_t(0x5C)) << i;
        }
    }
    simd::scalar::memory_set_large(buffer, 0x3A, 64);
    for (size_t i = 0; i < 64; ++i) {
        EXPECT_EQ(buffer[i], byte_t(0x3A)) << i;
    }
    EXPECT_NO_THROW(simd::scalar::memory_zero(nullptr, 10));
    simd::scalar::memory_set(buffer, 0xEE, sizeof(buffer));
    simd::scalar::memory_zero(buffer, 0);
    EXPECT_EQ(buffer[0], byte_t(0xEE));
    const size_t zero_counts[] = {1, 3, 7, 8, 15, 16, 17, 31, 32, 64, 127, 129, 300, 4096, 4200};
    for (const size_t count: zero_counts) {
        SCOPED_TRACE(count);
        simd::scalar::memory_set(buffer, 0xEE, sizeof(buffer));
        simd::scalar::memory_zero(buffer + 2, count);
        EXPECT_EQ(buffer[1], byte_t(0xEE));
        EXPECT_EQ(buffer[2 + count], byte_t(0xEE));
        for (size_t i = 0; i < count; ++i) {
            ASSERT_EQ(buffer[2 + i], byte_t{0}) << i;
        }
    }
}

TEST(SimdScalarMemoryTest, FindPatternAndStringBoundaries) {
    alignas(64) byte_t data[700];
    simd::scalar::memory_set(data, 0, sizeof(data));
    EXPECT_EQ(simd::scalar::memory_find(nullptr, 1, 10), nullptr);
    EXPECT_EQ(simd::scalar::memory_find(data, 1, 0), nullptr);
    for (const size_t count: {size_t{1}, size_t{5}, size_t{15}}) {
        SCOPED_TRACE(count);
        EXPECT_EQ(simd::scalar::memory_find(data, 0x77, count), nullptr);
        data[count - 1] = 0x77;
        EXPECT_EQ(simd::scalar::memory_find(data, 0x77, count), static_cast<const void*>(data + count - 1));
        data[count - 1] = 0;
        data[0] = 0x77;
        EXPECT_EQ(simd::scalar::memory_find(data, 0x77, count), static_cast<const void*>(data));
        data[0] = 0;
    }
    const size_t find_positions[] = {0, 1, 15, 16, 31, 32, 63, 64, 127, 128, 255, 256, 259, 300, 599};
    for (const size_t pos: find_positions) {
        SCOPED_TRACE(pos);
        data[pos] = 0x42;
        EXPECT_EQ(simd::scalar::memory_find(data, 0x42, sizeof(data)), static_cast<const void*>(data + pos));
        EXPECT_EQ(simd::scalar::memory_find(data + 1, 0x42, sizeof(data) - 1),
                  pos == 0 ? nullptr : static_cast<const void*>(data + pos));
        data[pos] = 0;
    }
    EXPECT_EQ(simd::scalar::memory_find(data, 0x42, sizeof(data)), nullptr);

    const char pattern[] = "ABC";
    EXPECT_EQ(simd::scalar::memory_find_pattern(nullptr, 10, pattern, 3), nullptr);
    EXPECT_EQ(simd::scalar::memory_find_pattern(data, 10, nullptr, 3), nullptr);
    EXPECT_EQ(simd::scalar::memory_find_pattern(data, 0, pattern, 3), nullptr);
    EXPECT_EQ(simd::scalar::memory_find_pattern(data, 10, pattern, 0), nullptr);
    EXPECT_EQ(simd::scalar::memory_find_pattern(data, 2, pattern, 3), nullptr);
    data[5] = 'Z';
    EXPECT_EQ(simd::scalar::memory_find_pattern(data, 100, reinterpret_cast<const char*>(&data[5]), 1),
              static_cast<const void*>(data + 5));
    EXPECT_EQ(simd::scalar::memory_find_pattern(data, 5, reinterpret_cast<const char*>(&data[5]), 1), nullptr);
    data[5] = 0;

    for (const size_t pos: {size_t{0}, size_t{4}, size_t{17}, size_t{35}, size_t{200}, size_t{300}}) {
        SCOPED_TRACE(pos);
        simd::scalar::memory_set(data, 0, sizeof(data));
        data[pos] = 'A';
        data[pos + 1] = 'B';
        data[pos + 2] = 'C';
        EXPECT_EQ(simd::scalar::memory_find_pattern(data, sizeof(data), pattern, 3),
                  static_cast<const void*>(data + pos));
    }
    simd::scalar::memory_set(data, 0, sizeof(data));
    data[0] = 'A';
    data[1] = 'X';
    data[40] = 'A';
    data[41] = 'B';
    data[42] = 'C';
    EXPECT_EQ(simd::scalar::memory_find_pattern(data, 200, pattern, 3), static_cast<const void*>(data + 40));
    simd::scalar::memory_set(data, 0, sizeof(data));
    data[199] = 'A';
    EXPECT_EQ(simd::scalar::memory_find_pattern(data, 200, pattern, 3), nullptr);
    data[198] = 'A';
    data[199] = 'B';
    EXPECT_EQ(simd::scalar::memory_find_pattern(data, 200, pattern, 3), nullptr);

    EXPECT_EQ(simd::scalar::string_length<char>(nullptr), 0U);
    EXPECT_EQ(simd::scalar::string_length<char>(""), 0U);
    EXPECT_EQ(simd::scalar::string_length<char>("abc"), 3U);
    alignas(64) char text[256];
    simd::scalar::memory_set(text, 0, sizeof(text));
    const char long_text[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    for (size_t i = 0; i < sizeof(long_text); ++i) {
        text[i] = long_text[i];
    }
    EXPECT_EQ(simd::scalar::string_length<char>(text), sizeof(long_text) - 1);
    EXPECT_EQ(simd::scalar::string_length<char>(text + 1), sizeof(long_text) - 2);
    alignas(64) char16_t text16[128]{};
    for (size_t i = 0; i < 40; ++i) {
        text16[i] = static_cast<char16_t>('a' + (i % 20));
    }
    EXPECT_EQ(simd::scalar::string_length<char16_t>(nullptr), 0U);
    EXPECT_EQ(simd::scalar::string_length<char16_t>(text16), 40U);
    alignas(64) char32_t text32[128]{};
    for (size_t i = 0; i < 40; ++i) {
        text32[i] = static_cast<char32_t>(U'a' + (i % 20));
    }
    EXPECT_EQ(simd::scalar::string_length<char32_t>(nullptr), 0U);
    EXPECT_EQ(simd::scalar::string_length<char32_t>(text32), 40U);
    EXPECT_EQ(simd::scalar::string_length<char32_t>(text32 + 1), 39U);

    EXPECT_EQ(simd::scalar::string_find<char>(nullptr, 'a'), nullptr);
    EXPECT_EQ(simd::scalar::string_find<char>(text, '5'), text + 5);
    EXPECT_EQ(simd::scalar::string_find<char>(text, 'z'), text + 35);
    EXPECT_EQ(simd::scalar::string_find<char>(text, '?'), nullptr);
    EXPECT_EQ(simd::scalar::string_find<char>(text + 1, '0'), nullptr);
    EXPECT_EQ(simd::scalar::string_find<char>(text + 1, '1'), text + 1);
    EXPECT_EQ(simd::scalar::string_find<char16_t>(text16, static_cast<char16_t>('a')), text16);
    EXPECT_EQ(simd::scalar::string_find<char16_t>(text16, static_cast<char16_t>('b')), text16 + 1);
    EXPECT_EQ(simd::scalar::string_find<char16_t>(text16, static_cast<char16_t>('?')), nullptr);
    EXPECT_EQ(simd::scalar::string_find<char32_t>(text32, static_cast<char32_t>(U'z')), nullptr);
    EXPECT_EQ(simd::scalar::string_find<char32_t>(text32, static_cast<char32_t>(U'a')), text32);

    EXPECT_EQ(simd::scalar::string_find<char>(nullptr, 'a', 5), nullptr);
    EXPECT_EQ(simd::scalar::string_find<char>(text, 'a', 0), nullptr);
    EXPECT_EQ(simd::scalar::string_find<char>(text, '0', 5), text);
    EXPECT_EQ(simd::scalar::string_find<char>(text, '9', 5), nullptr);
    EXPECT_EQ(simd::scalar::string_find<char>(text, 'z', 100), text + 35);
    EXPECT_EQ(simd::scalar::string_find<char>(text, 'Z', 100), text + 61);
    EXPECT_EQ(simd::scalar::string_find<char>(text, '?', 100), nullptr);
    alignas(64) char short_text[64];
    simd::scalar::memory_set(short_text, 0, sizeof(short_text));
    short_text[0] = 'a';
    short_text[1] = 'b';
    EXPECT_EQ(simd::scalar::string_find<char>(short_text, 'x', 32), nullptr);
    EXPECT_EQ(simd::scalar::string_find<char16_t>(text16, static_cast<char16_t>('b'), 1), nullptr);
    EXPECT_EQ(simd::scalar::string_find<char16_t>(text16, static_cast<char16_t>('a'), 100), text16);

    EXPECT_EQ(simd::scalar::string_compare<char>(nullptr, nullptr), 0);
    EXPECT_LT(simd::scalar::string_compare<char>(nullptr, "a"), 0);
    EXPECT_GT(simd::scalar::string_compare<char>("a", nullptr), 0);
    EXPECT_EQ(simd::scalar::string_compare<char>("abc", "abc"), 0);
    EXPECT_LT(simd::scalar::string_compare<char>("abc", "abd"), 0);
    EXPECT_GT(simd::scalar::string_compare<char>("abd", "abc"), 0);
    EXPECT_LT(simd::scalar::string_compare<char>("abc", "abcd"), 0);
    EXPECT_GT(simd::scalar::string_compare<char>("abcd", "abc"), 0);
    EXPECT_GT(
            simd::scalar::string_compare<char>(text, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYA"),
            0);
    EXPECT_LT(
            simd::scalar::string_compare<char>("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYA", text),
            0);
    alignas(64) char longer[256];
    simd::scalar::memory_set(longer, 0, sizeof(longer));
    for (size_t i = 0; i < sizeof(long_text); ++i) {
        longer[i] = long_text[i];
    }
    EXPECT_EQ(simd::scalar::string_compare<char>(text, longer), 0);
    longer[40] = static_cast<char>(longer[40] + 1);
    EXPECT_NE(simd::scalar::string_compare<char>(text, longer), 0);
    longer[40] = text[40];
    longer[5] = static_cast<char>(longer[5] + 1);
    EXPECT_NE(simd::scalar::string_compare<char>(text, longer), 0);
    longer[5] = text[5];
    longer[61] = static_cast<char>(longer[61] + 1);
    EXPECT_NE(simd::scalar::string_compare<char>(text, longer), 0);
    longer[61] = text[61];

    EXPECT_EQ(simd::scalar::string_compare<char>(nullptr, nullptr, 5), 0);
    EXPECT_LT(simd::scalar::string_compare<char>(nullptr, "a", 5), 0);
    EXPECT_GT(simd::scalar::string_compare<char>("a", nullptr, 5), 0);
    EXPECT_EQ(simd::scalar::string_compare<char>("abc", "xyz", 0), 0);
    EXPECT_EQ(simd::scalar::string_compare<char>("abc", "abd", 2), 0);
    EXPECT_LT(simd::scalar::string_compare<char>("abc", "abd", 3), 0);
    EXPECT_GT(simd::scalar::string_compare<char>("abd", "abc", 3), 0);
    EXPECT_EQ(simd::scalar::string_compare<char>("abc", "abc", 10), 0);
    EXPECT_EQ(simd::scalar::string_compare<char>(text, longer, 100), 0);
    longer[61] = static_cast<char>(longer[61] + 1);
    EXPECT_NE(simd::scalar::string_compare<char>(text, longer, 100), 0);
    EXPECT_EQ(simd::scalar::string_compare<char>(text, longer, 10), 0);
    EXPECT_EQ(simd::scalar::string_compare<char16_t>(text16, text16), 0);
    EXPECT_EQ(simd::scalar::string_compare<char32_t>(text32, text32), 0);
    EXPECT_NE(simd::scalar::string_compare<char16_t>(text16, text16 + 1), 0);
}
