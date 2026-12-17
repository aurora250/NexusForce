#include <NeForce/compress/zstd_compress.hpp>
#include <gtest/gtest.h>
using namespace neforce;

#ifdef NEFORCE_SUPPORT_ZSTD

TEST(ZstdCompressor, CompressAndDecompressString) {
    const string original{"Hello, Zstandard! repeated repeated repeated repeated."};
    const auto compressed = zstd_compressor::compress(original.view());
    ASSERT_FALSE(compressed.empty());
    const auto decompressed = zstd_compressor::decompress(const_byte_view(compressed.data(), compressed.size()));
    EXPECT_EQ(string_view(reinterpret_cast<const char*>(decompressed.data()), decompressed.size()), original.view());
}

TEST(ZstdCompressor, PrefixRecoveryKeepsCompleteLines) {
    const string original{"first\nsecond\nthird\n"};
    auto compressed = zstd_compressor::compress(original.view());
    compressed.resize(compressed.size() - 3);
    string recovered;
    bool torn = false;
    EXPECT_TRUE(zstd_compressor::decompress_prefix(
            string_view(reinterpret_cast<const char*>(compressed.data()), compressed.size()), recovered, &torn));
    EXPECT_TRUE(torn);
    EXPECT_FALSE(recovered.empty());
    EXPECT_EQ(recovered.view().back(), '\n');
}

TEST(ZstdCompressor, CorruptFrameThrows) {
    const byte_vector corrupt{1, 2, 3, 4};
    EXPECT_THROW((void) zstd_compressor::decompress(const_byte_view(corrupt.data(), corrupt.size())), zstd_exception);
}

TEST(ZstdCompressor, EmptyInputAndLevelRange) {
    const auto empty_compressed = zstd_compressor::compress(string_view{});
    ASSERT_FALSE(empty_compressed.empty());
    const auto empty_plain =
            zstd_compressor::decompress(const_byte_view(empty_compressed.data(), empty_compressed.size()));
    EXPECT_TRUE(empty_plain.empty());

    const string original{"compressible compressible compressible data 0123456789"};
    for (const int level: {-100, -5, 0, 3, 22, 100}) {
        const auto compressed = zstd_compressor::compress(original.view(), level);
        ASSERT_FALSE(compressed.empty());
        const auto restored =
                zstd_compressor::decompress(const_byte_view(compressed.data(), compressed.size()), original.size());
        ASSERT_EQ(restored.size(), original.size());
        EXPECT_EQ(string_view(reinterpret_cast<const char*>(restored.data()), restored.size()), original.view());
    }

    byte_vector input;
    for (int i = 0; i < 64; ++i) {
        input.push_back(static_cast<byte_t>('a' + (i % 7)));
    }
    const auto by_vector = zstd_compressor::compress(input);
    const auto by_iterator = zstd_compressor::compress(input.begin(), input.end());
    EXPECT_EQ(by_vector, by_iterator);
}

TEST(ZstdCompressor, MultiFrameAndPrefixRecovery) {
    const string first{"first-frame\n"};
    const string second{"second-frame\n"};
    const auto first_frame = zstd_compressor::compress(first.view());
    const auto second_frame = zstd_compressor::compress(second.view());
    byte_vector combined = first_frame;
    combined.insert(combined.end(), second_frame.begin(), second_frame.end());
    EXPECT_EQ(
            zstd_compressor::frame_count(string_view(reinterpret_cast<const char*>(combined.data()), combined.size())),
            2U);
    const auto restored = zstd_compressor::decompress(const_byte_view(combined.data(), combined.size()));
    EXPECT_EQ(string_view(reinterpret_cast<const char*>(restored.data()), restored.size()),
              "first-frame\nsecond-frame\n");

    EXPECT_EQ(zstd_compressor::frame_count(string_view{}), 0U);
    const auto truncated = zstd_compressor::compress(string_view{"truncated-frame"});
    EXPECT_EQ(zstd_compressor::frame_count(
                      string_view(reinterpret_cast<const char*>(truncated.data()), truncated.size() / 2)),
              0U);

    byte_vector torn_combined = combined;
    torn_combined.insert(torn_combined.end(), truncated.begin(),
                         truncated.begin() + static_cast<ptrdiff_t>(truncated.size() / 2));
    EXPECT_EQ(zstd_compressor::frame_count(
                      string_view(reinterpret_cast<const char*>(torn_combined.data()), torn_combined.size())),
              2U);
    EXPECT_THROW((void) zstd_compressor::decompress(const_byte_view(torn_combined.data(), torn_combined.size())),
                 zstd_exception);

    string recovered;
    bool torn = false;
    EXPECT_TRUE(zstd_compressor::decompress_prefix(
            string_view(reinterpret_cast<const char*>(torn_combined.data()), torn_combined.size()), recovered, &torn));
    EXPECT_TRUE(torn);
    EXPECT_TRUE(recovered.starts_with("first-frame\n"));
    EXPECT_TRUE(recovered.contains("second-frame\n"));

    string complete;
    bool complete_torn = true;
    EXPECT_TRUE(zstd_compressor::decompress_prefix(
            string_view(reinterpret_cast<const char*>(combined.data()), combined.size()), complete, &complete_torn));
    EXPECT_FALSE(complete_torn);
    EXPECT_EQ(complete, "first-frame\nsecond-frame\n");

    const string_view first_frame_view(reinterpret_cast<const char*>(first_frame.data()), first_frame.size());
    string quiet;
    EXPECT_TRUE(zstd_compressor::decompress_prefix(first_frame_view, quiet, nullptr));
    EXPECT_EQ(quiet, first);

    EXPECT_TRUE(zstd_compressor::decompress_prefix(first_frame_view, quiet));
    EXPECT_EQ(quiet, first);

    string empty_out{"stale"};
    EXPECT_TRUE(zstd_compressor::decompress_prefix(string_view{}, empty_out, nullptr));
    EXPECT_TRUE(empty_out.empty());
}

TEST(ZstdCompressor, TruncatedFrameThrows) {
    const string original{"truncated zstd payload with repeated repeated repeated bytes"};
    auto compressed = zstd_compressor::compress(original.view());
    ASSERT_GT(compressed.size(), 4U);
    compressed.resize(compressed.size() - 2);
    EXPECT_THROW((void) zstd_compressor::decompress(const_byte_view(compressed.data(), compressed.size())),
                 zstd_exception);
}

#endif
