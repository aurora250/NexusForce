#include <NeForce/compress/zlib_compress.hpp>
#include <NeForce/core/algorithm/type_erase.hpp>
#include <gtest/gtest.h>
using namespace neforce;
#ifdef NEFORCE_SUPPORT_ZLIB

namespace {
    constexpr uint8_t zlib_sample_data[] = "Hello, Zlib! This is a test string for compression and decompression.";
    constexpr size_t zlib_sample_size = sizeof(zlib_sample_data) - 1;

    byte_vector make_zlib_sample_vector() { return {begin(zlib_sample_data), end(zlib_sample_data) - 1}; }

    string make_zlib_sample_string() { return {reinterpret_cast<const char*>(zlib_sample_data), zlib_sample_size}; }
} // namespace


TEST(ZlibCompressor, CompressDecompressIterators) {
    auto original = make_zlib_sample_vector();
    auto compressed = zlib_compressor::compress(original.begin(), original.end());
    ASSERT_FALSE(compressed.empty());
    auto decompressed = zlib_compressor::decompress(compressed.begin(), compressed.end());
    EXPECT_EQ(decompressed, original);
}

TEST(ZlibCompressor, CompressDecompressStringView) {
    auto original = make_zlib_sample_string();
    auto compressed = zlib_compressor::compress(original.view());
    auto decompressed = zlib_compressor::decompress(compressed.view());
    EXPECT_EQ(string_view(reinterpret_cast<const char*>(decompressed.data()), decompressed.size()), original);
}

TEST(ZlibCompressor, CompressDecompressByteVector) {
    auto original = make_zlib_sample_vector();
    auto compressed = zlib_compressor::compress(original);
    auto decompressed = zlib_compressor::decompress(compressed.view());
    EXPECT_EQ(decompressed, original);
}

TEST(ZlibCompressor, CompressDecompressFormats) {
    auto original = make_zlib_sample_vector();
    for (auto fmt: {compress_format::zlib, compress_format::gzip, compress_format::deflate}) {
        auto compressed = zlib_compressor::compress(original.begin(), original.end(), compress_level::default_level,
                                                    compress_strategy::default_strategy, fmt);
        ASSERT_FALSE(compressed.empty()) << "format=" << static_cast<int>(fmt);
        auto decompressed = zlib_compressor::decompress(compressed.begin(), compressed.end(), 0, fmt);
        EXPECT_EQ(decompressed, original) << "format=" << static_cast<int>(fmt);
    }
}

TEST(ZlibCompressor, CompressDecompressLevels) {
    auto original = make_zlib_sample_vector();
    for (auto lvl: {compress_level::none, compress_level::best_speed, compress_level::default_level,
                    compress_level::best_compression}) {
        auto compressed = zlib_compressor::compress(original.begin(), original.end(), lvl);
        ASSERT_FALSE(compressed.empty());
        auto decompressed = zlib_compressor::decompress(compressed.begin(), compressed.end());
        EXPECT_EQ(decompressed, original);
    }
}

TEST(ZlibCompressor, CompressDecompressStrategies) {
    auto original = make_zlib_sample_vector();
    for (auto strat: {compress_strategy::default_strategy, compress_strategy::filtered, compress_strategy::huffman_only,
                      compress_strategy::rle, compress_strategy::fixed}) {
        auto compressed =
                zlib_compressor::compress(original.begin(), original.end(), compress_level::default_level, strat);
        ASSERT_FALSE(compressed.empty());
        auto decompressed = zlib_compressor::decompress(compressed.begin(), compressed.end());
        EXPECT_EQ(decompressed, original);
    }
}

TEST(ZlibCompressor, DecompressWithEstimatedSize) {
    auto original = make_zlib_sample_vector();
    auto compressed = zlib_compressor::compress(original.begin(), original.end());
    auto decompressed = zlib_compressor::decompress(compressed.begin(), compressed.end(), original.size());
    EXPECT_EQ(decompressed, original);
}

TEST(ZlibCompressor, DecompressZeroEstimateUsesDefault) {
    auto original = make_zlib_sample_vector();
    auto compressed = zlib_compressor::compress(original.begin(), original.end());
    auto decompressed = zlib_compressor::decompress(compressed.begin(), compressed.end(), 0);
    EXPECT_EQ(decompressed, original);
}

TEST(ZlibCompressor, DecompressCorruptedDataThrows) {
    byte_vector corrupted = {0x00, 0x01, 0x02, 0x03};
    EXPECT_THROW((void) zlib_compressor::decompress(corrupted.begin(), corrupted.end()), zlib_exception);
}

class ZlibStreamCompressorTest : public ::testing::Test {
protected:
    byte_vector original_;
    void SetUp() override { original_ = make_zlib_sample_vector(); }
};

TEST_F(ZlibStreamCompressorTest, CompressDecompressRoundTrip) {
    zlib_compressor::stream_compressor sc;
    auto part1 = sc.compress(const_byte_view(original_.data(), 10));
    auto part2 = sc.compress(const_byte_view(original_.data() + 10, original_.size() - 10), true);

    zlib_compressor::stream_decompressor sd;
    auto dec1 = sd.decompress(part1.view());
    auto dec2 = sd.decompress(part2.view(), true);

    byte_vector result;
    result.insert(result.end(), dec1.begin(), dec1.end());
    result.insert(result.end(), dec2.begin(), dec2.end());
    EXPECT_EQ(result, original_);
}

TEST_F(ZlibStreamCompressorTest, SingleBlockAndFinish) {
    zlib_compressor::stream_compressor sc;
    auto compressed = sc.compress(const_byte_view(original_.data(), original_.size()), true);
    zlib_compressor::stream_decompressor sd;
    auto decompressed = sd.decompress(compressed.view(), true);
    EXPECT_EQ(decompressed, original_);
}

TEST_F(ZlibStreamCompressorTest, MultipleBlocks) {
    zlib_compressor::stream_compressor sc;
    byte_vector acc_compressed;
    for (size_t i = 0; i < original_.size(); i += 16) {
        size_t len = min(static_cast<size_t>(16), original_.size() - i);
        auto block = sc.compress(const_byte_view(original_.data() + i, len), (i + len) >= original_.size());
        acc_compressed.insert(acc_compressed.end(), block.begin(), block.end());
    }

    zlib_compressor::stream_decompressor sd;
    byte_vector acc_decompressed;
    size_t offset = 0;
    while (offset < acc_compressed.size()) {
        size_t chunk = min(static_cast<size_t>(32), acc_compressed.size() - offset);
        bool finish = (offset + chunk) >= acc_compressed.size();
        auto dec = sd.decompress(acc_compressed.view(offset, chunk), finish);
        acc_decompressed.insert(acc_decompressed.end(), dec.begin(), dec.end());
        offset += chunk;
    }
    EXPECT_EQ(acc_decompressed, original_);
}

TEST_F(ZlibStreamCompressorTest, UninitializedCompressorThrows) {
    zlib_compressor::stream_compressor sc;
    zlib_compressor::stream_compressor moved(move(sc));
    EXPECT_THROW(sc.compress(const_byte_view(original_.data(), 1)), zlib_exception);
}

TEST_F(ZlibStreamCompressorTest, MoveConstructorTransfersState) {
    zlib_compressor::stream_compressor sc1;
    sc1.compress(const_byte_view(original_.data(), 5));
    auto input_before = sc1.bytes_input();

    zlib_compressor::stream_compressor sc2(move(sc1));
    EXPECT_EQ(sc2.bytes_input(), input_before);
    EXPECT_THROW(sc1.compress(const_byte_view(original_.data(), 1)), zlib_exception);
}

TEST_F(ZlibStreamCompressorTest, MoveAssignment) {
    zlib_compressor::stream_compressor sc1;
    sc1.compress(const_byte_view(original_.data(), 5));
    auto input_before = sc1.bytes_input();

    zlib_compressor::stream_compressor sc2;
    sc2 = move(sc1);
    EXPECT_EQ(sc2.bytes_input(), input_before);
    EXPECT_THROW(sc1.compress(const_byte_view(original_.data(), 1)), zlib_exception);
}

TEST_F(ZlibStreamCompressorTest, SelfMoveAssignment) {
    zlib_compressor::stream_compressor sc;
    sc.compress(const_byte_view(original_.data(), 5));
    sc = move(sc);
    auto block = sc.compress(const_byte_view(original_.data() + 5, original_.size() - 5), true);
    EXPECT_FALSE(block.empty());
}

TEST_F(ZlibStreamCompressorTest, ResetAfterUse) {
    zlib_compressor::stream_compressor sc(compress_level::best_compression);
    sc.compress(const_byte_view(original_.data(), 10));
    sc.reset(compress_level::best_speed);
    auto block = sc.compress(const_byte_view(original_.data(), 20), true);
    zlib_compressor::stream_decompressor sd;
    auto dec = sd.decompress(block.view(), true);
    EXPECT_EQ(dec, byte_vector(original_.begin(), original_.begin() + 20));
}

TEST_F(ZlibStreamCompressorTest, Statistics) {
    zlib_compressor::stream_compressor sc;
    auto block = sc.compress(const_byte_view(original_.data(), original_.size()), true);
    EXPECT_EQ(sc.bytes_input(), original_.size());
    EXPECT_EQ(sc.bytes_output(), block.size());
    if (original_.size() > 0) {
        EXPECT_NEAR(sc.compression_ratio(), static_cast<double>(block.size()) / original_.size(), 1e-9);
    } else {
        EXPECT_DOUBLE_EQ(sc.compression_ratio(), 0.0);
    }
}

TEST_F(ZlibStreamCompressorTest, StringViewOverload) {
    string s = make_zlib_sample_string();
    zlib_compressor::stream_compressor sc;
    auto block = sc.compress(s.view(), true);
    ASSERT_FALSE(block.empty());
    zlib_compressor::stream_decompressor sd;
    auto dec = sd.decompress(block.view(), true);
    string result(reinterpret_cast<const char*>(dec.data()), dec.size());
    EXPECT_EQ(result, s);
}

TEST_F(ZlibStreamCompressorTest, FormatAndStrategyRoundTrip) {
    for (auto fmt: {compress_format::zlib, compress_format::gzip, compress_format::deflate}) {
        zlib_compressor::stream_compressor sc(compress_level::default_level, compress_strategy::default_strategy, fmt);
        auto compressed = sc.compress(const_byte_view(original_.data(), original_.size()), true);
        zlib_compressor::stream_decompressor sd(fmt);
        auto decompressed = sd.decompress(compressed.view(), true);
        EXPECT_EQ(decompressed, original_) << "format=" << static_cast<int>(fmt);
    }
}

class ZlibStreamDecompressorTest : public ::testing::Test {
protected:
    byte_vector original_;
    byte_vector compressed_;
    void SetUp() override {
        original_ = make_zlib_sample_vector();
        zlib_compressor::stream_compressor sc;
        compressed_ = sc.compress(const_byte_view(original_.data(), original_.size()), true);
    }
};

TEST_F(ZlibStreamDecompressorTest, SingleDecompressCall) {
    zlib_compressor::stream_decompressor sd;
    auto result = sd.decompress(compressed_.view(), true);
    EXPECT_EQ(result, original_);
}

TEST_F(ZlibStreamDecompressorTest, UninitializedDecompressorThrows) {
    zlib_compressor::stream_decompressor sd;
    zlib_compressor::stream_decompressor moved(move(sd));
    EXPECT_THROW(sd.decompress(compressed_.view(0, 5)), zlib_exception);
}

TEST_F(ZlibStreamDecompressorTest, MoveConstructor) {
    zlib_compressor::stream_decompressor sd1;
    sd1.decompress(compressed_.view(0, compressed_.size() / 2));
    auto input_before = sd1.bytes_input();

    zlib_compressor::stream_decompressor sd2(move(sd1));
    EXPECT_EQ(sd2.bytes_input(), input_before);
    EXPECT_THROW(sd1.decompress(compressed_.view(0, 5)), zlib_exception);
}

TEST_F(ZlibStreamDecompressorTest, MoveAssignment) {
    zlib_compressor::stream_decompressor sd1;
    sd1.decompress(compressed_.view(0, compressed_.size() / 2));
    auto input_before = sd1.bytes_input();

    zlib_compressor::stream_decompressor sd2;
    sd2 = move(sd1);
    EXPECT_EQ(sd2.bytes_input(), input_before);
    EXPECT_THROW(sd1.decompress(compressed_.view(0, 5)), zlib_exception);
}

TEST_F(ZlibStreamDecompressorTest, SelfMoveAssignment) {
    zlib_compressor::stream_decompressor sd;
    sd.decompress(compressed_.view(0, 5));
    sd = move(sd);
    auto rest = sd.decompress(compressed_.view(5, compressed_.size() - 5), true);
    EXPECT_FALSE(rest.empty());
}

TEST_F(ZlibStreamDecompressorTest, Reset) {
    zlib_compressor::stream_decompressor sd;
    sd.decompress(compressed_.view(0, compressed_.size() / 2));
    sd.reset();
    auto result = sd.decompress(compressed_.view(), true);
    EXPECT_EQ(result, original_);
}

TEST_F(ZlibStreamDecompressorTest, CorruptedDataThrows) {
    byte_vector fake = {0x00, 0x01};
    zlib_compressor::stream_decompressor sd;
    EXPECT_THROW(sd.decompress(fake.view()), zlib_exception);
}

TEST_F(ZlibStreamDecompressorTest, Statistics) {
    zlib_compressor::stream_decompressor sd;
    auto result = sd.decompress(compressed_.view(), true);
    EXPECT_EQ(sd.bytes_input(), compressed_.size());
    EXPECT_EQ(sd.bytes_output(), result.size());
    EXPECT_NEAR(sd.expansion_ratio(), static_cast<double>(result.size()) / compressed_.size(), 1e-9);
}

TEST(ZlibCompressor, EmptyInputAndTruncatedStream) {
    auto empty_compressed = zlib_compressor::compress(string_view{});
    ASSERT_FALSE(empty_compressed.empty());
    const auto empty_plain = zlib_compressor::decompress(empty_compressed.view());
    EXPECT_TRUE(empty_plain.empty());

    const string original{"truncated zlib stream content content content"};
    auto compressed = zlib_compressor::compress(original.view());
    ASSERT_GT(compressed.size(), 4U);
    EXPECT_THROW((void) zlib_compressor::decompress(compressed.view(0, compressed.size() / 2)), zlib_exception);
}

TEST_F(ZlibStreamCompressorTest, FinishAndSoftReset) {
    {
        zlib_compressor::stream_compressor sc;
        auto part = sc.compress(const_byte_view(original_.data(), 10));
        auto tail = sc.finish();
        byte_vector all = part;
        all.insert(all.end(), tail.begin(), tail.end());
        zlib_compressor::stream_decompressor sd;
        const auto dec = sd.decompress(all.view(), true);
        EXPECT_EQ(dec, byte_vector(original_.begin(), original_.begin() + 10));
    }
    {
        zlib_compressor::stream_compressor sc;
        auto first_block = sc.compress(const_byte_view(original_.data(), original_.size()), true);
        EXPECT_EQ(sc.bytes_input(), original_.size());
        sc.soft_reset();
        EXPECT_EQ(sc.bytes_input(), 0U);
        EXPECT_EQ(sc.bytes_output(), 0U);
        auto second_block = sc.compress(const_byte_view(original_.data(), 10), true);

        zlib_compressor::stream_decompressor sd;
        const auto first_dec = sd.decompress(first_block.view(), true);
        EXPECT_EQ(first_dec, original_);
        sd.soft_reset();
        EXPECT_EQ(sd.bytes_input(), 0U);
        EXPECT_EQ(sd.bytes_output(), 0U);
        const auto second_dec = sd.decompress(second_block.view(), true);
        EXPECT_EQ(second_dec, byte_vector(original_.begin(), original_.begin() + 10));
    }
    {
        zlib_compressor::stream_compressor sc;
        zlib_compressor::stream_compressor moved(move(sc));
        EXPECT_NO_THROW(sc.soft_reset());
        EXPECT_THROW(sc.compress(const_byte_view(original_.data(), 1)), zlib_exception);
        zlib_compressor::stream_decompressor sd;
        zlib_compressor::stream_decompressor moved_decompressor(move(sd));
        EXPECT_NO_THROW(sd.soft_reset());
        EXPECT_THROW(sd.decompress(byte_view{}), zlib_exception);
    }
}

TEST_F(ZlibStreamDecompressorTest, FinishAndFormatReset) {
    {
        zlib_compressor::stream_decompressor sd;
        const auto dec = sd.decompress(compressed_.view());
        const auto tail = sd.finish();
        byte_vector result = dec;
        result.insert(result.end(), tail.begin(), tail.end());
        EXPECT_EQ(result, original_);
    }
    for (const auto fmt: {compress_format::zlib, compress_format::gzip, compress_format::deflate}) {
        auto compressed = zlib_compressor::compress(original_, compress_level::default_level,
                                                    compress_strategy::default_strategy, fmt);
        zlib_compressor::stream_decompressor sd(fmt);
        const auto dec = sd.decompress(compressed.view(), true);
        EXPECT_EQ(dec, original_);
        sd.reset(fmt);
        const auto again = sd.decompress(compressed.view(), true);
        EXPECT_EQ(again, original_);
    }
}

#endif
