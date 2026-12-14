#include <NeForce/core/hash/djb2.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(Djb2HashTest, EmptyAndKnownAsciiInputs) {
    EXPECT_EQ(DJB2_hash(nullptr, 0), 5381u);
    EXPECT_EQ(DJB2_hash("a", 1), 177670u);
    EXPECT_EQ(DJB2_hash("abc", 3), 193485963u);
    EXPECT_EQ(DJB2_hash("abcd", 3), 193485963u);
}

TEST(Djb2HashTest, ProcessesEmbeddedZeroAndHighBitAsBytes) {
    constexpr char bytes[] = {'a', '\0', static_cast<char>(0xFF)};
    EXPECT_EQ(DJB2_hash(bytes, 2), 5863110u);
    EXPECT_EQ(DJB2_hash(bytes, 3), 193482885u);
}
