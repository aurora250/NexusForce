#include <NeForce/core/hash/murmur.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(MurmurHash32Test, KnownVectorsForEmptyTailAndBlocks) {
    constexpr char input[] = "hello";
    EXPECT_EQ(murmur_hash32(input, 0, 0), 0u);
    EXPECT_EQ(murmur_hash32(input, 0, 1), 0x514E28B7u);
    EXPECT_EQ(murmur_hash32(input, 3, 0), 4121571398u);
    EXPECT_EQ(murmur_hash32(input, 5, 0), 0x248BFA47u);
}

TEST(MurmurHash32Test, UnalignedEquivalentInputAndSeed) {
    alignas(8) const byte_t prefix[] = {8, 0, 0x80, 0xFF, 12, 37, 42, 18};
    alignas(8) const byte_t data[] = {0, 0x80, 0xFF, 12, 37, 42, 18};
    for (size_t size = 1; size <= sizeof(data); ++size) {
        EXPECT_EQ(murmur_hash32(prefix + 1, size, 9), murmur_hash32(data, size, 9));
    }
    EXPECT_NE(murmur_hash32(data, sizeof(data), 9), murmur_hash32(data, sizeof(data), 0));
}
