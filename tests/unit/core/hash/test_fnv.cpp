#include <NeForce/core/hash/fnv.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(FnvHashTest, KnownVectorsAndExplicitByteCount) {
    constexpr byte_t bytes[] = {'f', 'o', 'o', 'b', 'a', 'r', 0, 0xFF};
    EXPECT_EQ(static_cast<uint64_t>(fnv_hash64(bytes, 0)), 0xCBF29CE484222325ULL);
    EXPECT_EQ(static_cast<uint64_t>(fnv_hash64(bytes, 6)), 0x85944171F73967E8ULL);
    EXPECT_EQ(static_cast<uint32_t>(fnv_hash32(bytes, 0)), 0x811C9DC5u);
    EXPECT_EQ(static_cast<uint32_t>(fnv_hash32(bytes, 6)), 0xBF9CF968u);
    EXPECT_NE(fnv_hash64(bytes, 6), fnv_hash64(bytes, 7));
    EXPECT_NE(fnv_hash64(bytes, 7), fnv_hash64(bytes, 8));
}

TEST(FnvHashTest, IntegerUsesLeastSignificantByteFirst) {
    constexpr byte_t bytes[] = {0xFF, 0x00, 0x80, 0x22};
    EXPECT_EQ(fnv_hash_integer(uint32_t{0x228000FF}), fnv_hash64(bytes, 4));
    EXPECT_EQ(fnv_hash_integer(int16_t{-1}), fnv_hash_integer(uint16_t{0xFFFF}));
}

TEST(FnvHashTest, StringVariantUsesDeclaredLength) {
    constexpr char text[] = "foobarX";
    constexpr byte_t bytes[] = {'f', 'o', 'o', 'b', 'a', 'r'};
    EXPECT_EQ(fnv_hash_string32(text, 6), fnv_hash32(bytes, 6));
    EXPECT_EQ(fnv_hash_string64(text, 6), fnv_hash64(bytes, 6));
    EXPECT_NE(fnv_hash_string32(text, 6), fnv_hash_string32(text, 7));
    EXPECT_NE(fnv_hash_string64(text, 6), fnv_hash_string64(text, 7));
}
