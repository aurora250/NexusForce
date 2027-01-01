#include <NeForce/core/numeric/random/bit_generator.hpp>
#include <NeForce/core/numeric/random/lcg.hpp>
#include <NeForce/core/numeric/random/mt.hpp>
#include <NeForce/core/numeric/random/pcg.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/numeric/random/xoroshiro.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(LemireBoundedTest, ResultInRange) {
    uint64_t counter = 0;
    auto gen = [&counter]() noexcept -> uint64_t { return counter++; };
    for (uint64_t max = 2; max <= 10000; ++max) {
        for (int i = 0; i < 100; ++i) {
            uint64_t v = lemire_bounded(gen, max);
            EXPECT_LT(v, max);
        }
    }
}

TEST(LemireBoundedTest, MaxOneReturnsZero) {
    uint64_t counter = 0;
    auto gen = [&counter]() noexcept -> uint64_t { return counter++; };
    EXPECT_EQ(lemire_bounded(gen, 1), 0u);
}

TEST(LemireBoundedTest, MaxZeroReturnsZero) {
    uint64_t counter = 0;
    auto gen = [&counter]() noexcept -> uint64_t { return counter++; };
    EXPECT_EQ(lemire_bounded(gen, 0), 0u);
}


TEST(EngineWordBitsTest, UrbgWordBits) {
    EXPECT_EQ(engine_word_bits<random_lcd>(), 31u);
    EXPECT_EQ(engine_word_bits<random_mt>(), 32u);
    EXPECT_EQ(engine_word_bits<random_pcg32>(), 32u);
    EXPECT_EQ(engine_word_bits<random_pcg64>(), 64u);
    EXPECT_EQ(engine_word_bits<random_xoroshiro128<xoroshiro_scramble::PLUS_PLUS>>(), 64u);
    EXPECT_EQ(engine_word_bits<random_xoroshiro256<xoroshiro_scramble::PLUS_PLUS>>(), 64u);
    EXPECT_EQ(engine_word_bits<secret>(), 32u);

    using bit_gen_7 = bit_generator<random_mt, 7, uint32_t>;
    using bit_gen_12 = bit_generator<random_pcg64, 12, uint16_t>;
    EXPECT_EQ(engine_word_bits<bit_gen_7>(), static_cast<size_t>(7));
    EXPECT_EQ(engine_word_bits<bit_gen_12>(), static_cast<size_t>(12));
}

TEST(EngineWordBitsTest, RangeBits) {
    EXPECT_EQ(random_range_bits(0, 0x7fffffffu, 32), 31u);
    EXPECT_EQ(random_range_bits(0, 0xffffffffu, 32), 32u);
    EXPECT_EQ(random_range_bits(0, 0xffffffffffffffffULL, 64), 64u);
    EXPECT_EQ(random_range_bits(5, 68, 64), 6u);
}

TEST(LemireBoundedTest, RejectionThresholdEquality) {
    const uint64_t sequence[2] = {1ULL << 63, 1ULL};
    size_t index = 0;
    auto generator = [&index, &sequence]() noexcept -> uint64_t { return sequence[index++]; };
    EXPECT_EQ(lemire_bounded(generator, 2), 1ULL);
    EXPECT_EQ(index, 1U);
}

TEST(EngineBoundsTest, ZeroMaxDoesNotConsumeRandomness) {
    random_pcg64 left(12345);
    random_pcg64 right(12345);
    EXPECT_EQ(left.next_int<int8_t>(0), 0);
    EXPECT_EQ(left.next_int<uint8_t>(0), 0u);
    EXPECT_EQ(left.next_int<int16_t>(0), 0);
    EXPECT_EQ(left.next_int<uint16_t>(0), 0u);
    EXPECT_EQ(left.next_int<int32_t>(0), 0);
    EXPECT_EQ(left.next_int<uint32_t>(0), 0u);
    EXPECT_EQ(left.next_int<int64_t>(0), 0);
    EXPECT_EQ(left.next_int<uint64_t>(0), 0u);
    EXPECT_EQ(left.next_uint64(), right.next_uint64());
}
