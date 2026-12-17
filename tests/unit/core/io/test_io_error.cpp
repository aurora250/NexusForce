#include <NeForce/core/io/io_error.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreIoErrorTest, ErrorCodesKeepTheirCategoryAndDistinctValues) {
    for (const auto condition: {io_errc::end_of_stream, io_errc::would_block, io_errc::timed_out, io_errc::no_progress,
                                io_errc::unexpected_eof}) {
        const auto code = make_error_code(condition);
        EXPECT_EQ(code.value(), static_cast<int32_t>(condition));
        EXPECT_EQ(&code.category(), &io_category());
    }
    EXPECT_NE(make_error_code(io_errc::end_of_stream), make_error_code(io_errc::unexpected_eof));
}

TEST(CoreIoErrorTest, ResultDistinguishesZeroBytesFromEndOfStream) {
    io_result<size_t> zero(size_t{0});
    ASSERT_TRUE(zero);
    EXPECT_EQ(*zero, 0u);
    io_result<size_t> eof(unexpect, make_error_code(io_errc::end_of_stream));
    ASSERT_FALSE(eof);
    EXPECT_EQ(eof.error(), make_error_code(io_errc::end_of_stream));
}

TEST(CoreIoErrorTest, UnsetPastAndFutureDeadlinesAreDistinct) {
    const auto sample = steady_clock::now();
    EXPECT_FALSE(deadline_expired());
    EXPECT_TRUE(deadline_expired(sample - seconds(100)));
    EXPECT_TRUE(deadline_expired(sample));
    EXPECT_FALSE(deadline_expired(sample + seconds(100)));
}

TEST(CoreIoErrorTest, CategoryNameAndMessagesCoverEveryCondition) {
    const auto& category = io_category();
    EXPECT_STREQ(category.name(), "io");
    EXPECT_EQ(make_error_code(io_errc::end_of_stream).message(), "end of stream");
    EXPECT_EQ(make_error_code(io_errc::would_block).message(), "operation would block");
    EXPECT_EQ(make_error_code(io_errc::interrupted).message(), "operation interrupted");
    EXPECT_EQ(make_error_code(io_errc::timed_out).message(), "operation timed out");
    EXPECT_EQ(make_error_code(io_errc::canceled).message(), "operation canceled");
    EXPECT_EQ(make_error_code(io_errc::broken_pipe).message(), "broken pipe");
    EXPECT_EQ(make_error_code(io_errc::not_open).message(), "object is not open");
    EXPECT_EQ(make_error_code(io_errc::invalid_argument).message(), "invalid argument");
    EXPECT_EQ(make_error_code(io_errc::message_too_large).message(), "message too large");
    EXPECT_EQ(make_error_code(io_errc::no_progress).message(), "operation made no progress");
    EXPECT_EQ(make_error_code(io_errc::protocol_error).message(), "protocol error");
    EXPECT_EQ(make_error_code(io_errc::unexpected_eof).message(), "unexpected end of stream");
    EXPECT_EQ(category.message(0), "unknown I/O error");
    EXPECT_EQ(category.message(999), "unknown I/O error");
}

TEST(CoreIoErrorTest, ErrorCodeAndConditionCompareThroughCategory) {
    const error_code ec = make_error_code(io_errc::broken_pipe);
    EXPECT_TRUE(ec == make_error_code(io_errc::broken_pipe));
    EXPECT_FALSE(ec == make_error_code(io_errc::timed_out));
    EXPECT_EQ(ec.message(), "broken pipe");
}
