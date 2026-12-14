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
