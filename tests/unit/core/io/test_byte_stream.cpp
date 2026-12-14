#include <NeForce/core/io/byte_stream.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct short_source : byte_source {
        const_byte_view input_;
        size_t count_ = 0;
        size_t calls_ = 0;
        bool fail_ = false;
        io_deadline last_deadline_;

        explicit short_source(const_byte_view input) :
        input_(input) {}

        io_result<size_t> read_some(byte_view dst, io_deadline deadline) override {
            ++calls_;
            last_deadline_ = deadline;
            if (count_ == input_.size()) {
                if (fail_) {
                    return neforce::unexpected<error_code>(make_error_code(io_errc::interrupted));
                }
                return size_t{0};
            }
            dst[0] = input_[count_++];
            return size_t{1};
        }
    };

    struct short_sink : byte_sink {
        byte_view output_;
        size_t count_ = 0;
        size_t calls_ = 0;

        explicit short_sink(byte_view output) :
        output_(output) {}

        io_result<size_t> write_some(const_byte_view src, io_deadline) override {
            ++calls_;
            if (count_ == output_.size()) {
                return size_t{0};
            }
            output_[count_++] = src[0];
            return size_t{1};
        }
    };
} // namespace


TEST(ByteStreamTest, ShortReadsAdvanceBufferAndForwardDeadline) {
    const byte_t input[] = {0, 0xFF, 0x80};
    byte_t output[] = {9, 9, 9, 9};
    short_source source({input, 3});
    const auto deadline = steady_clock::now() + seconds(60);
    auto result = read_exact(source, {output, 3}, deadline);
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, 3u);
    EXPECT_EQ(source.calls_, 3u);
    EXPECT_TRUE(source.last_deadline_ == deadline);
    EXPECT_EQ(output[0], 0);
    EXPECT_EQ(output[1], 0xFF);
    EXPECT_EQ(output[2], 0x80);
    EXPECT_EQ(output[3], 9);
}

TEST(ByteStreamTest, PartialReadDistinguishesUnderlyingErrorFromUnexpectedEof) {
    const byte_t input[] = {42};
    for (bool fail: {false, true}) {
        byte_t output[] = {0, 99};
        short_source source({input, 1});
        source.fail_ = fail;
        const auto result = read_exact(source, {output, 2});
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error(), make_error_code(fail ? io_errc::interrupted : io_errc::unexpected_eof));
        EXPECT_EQ(source.calls_, 2u);
        EXPECT_EQ(output[0], 42);
        EXPECT_EQ(output[1], 99);
    }
}

TEST(ByteStreamTest, ShortWritesAdvanceInputAndZeroProgressStops) {
    const byte_t input[] = {0, 0xFF, 0x80};
    byte_t output[4]{};
    short_sink enough({output, 4});
    const auto complete = write_all(enough, {input, 3});
    ASSERT_TRUE(complete);
    EXPECT_EQ(*complete, 3u);
    EXPECT_EQ(enough.calls_, 3u);
    EXPECT_EQ(output[1], 0xFF);
    EXPECT_EQ(output[2], 0x80);
    EXPECT_EQ(output[3], 0);

    short_sink limited({output, 2});
    const auto stalled = write_all(limited, {input, 3});
    ASSERT_FALSE(stalled);
    EXPECT_EQ(stalled.error(), make_error_code(io_errc::no_progress));
    EXPECT_EQ(limited.count_, 2u);
    EXPECT_EQ(limited.calls_, 3u);
}

TEST(ByteStreamTest, EmptyAndExpiredTransfersDoNotCallAdapters) {
    byte_t byte = 0;
    short_source source({&byte, 1});
    short_sink sink({&byte, 1});
    const auto deadline = steady_clock::now() - seconds(1);
    const auto empty_read = read_exact(source, {}, deadline);
    const auto empty_write = write_all(sink, {}, deadline);
    ASSERT_TRUE(empty_read);
    ASSERT_TRUE(empty_write);
    EXPECT_EQ(*empty_read, 0u);
    EXPECT_EQ(*empty_write, 0u);
    const auto late_read = read_exact(source, {&byte, 1}, deadline);
    const auto late_write = write_all(sink, {&byte, 1}, deadline);
    ASSERT_FALSE(late_read);
    ASSERT_FALSE(late_write);
    EXPECT_EQ(late_read.error(), make_error_code(io_errc::timed_out));
    EXPECT_EQ(late_write.error(), make_error_code(io_errc::timed_out));
    EXPECT_EQ(source.calls_, 0u);
    EXPECT_EQ(sink.calls_, 0u);
}
