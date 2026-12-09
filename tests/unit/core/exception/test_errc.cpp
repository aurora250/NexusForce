#include <NeForce/core/exception/error_code.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ErrcTest, SuccessIsZero) { EXPECT_EQ(static_cast<int>(errc::success), 0); }

TEST(ErrcTest, ValuesMatchPlatformErrno) {
    EXPECT_EQ(static_cast<int>(errc::permission_denied), EACCES);
    EXPECT_EQ(static_cast<int>(errc::no_such_file_or_directory), ENOENT);
    EXPECT_EQ(static_cast<int>(errc::io_error), EIO);
    EXPECT_EQ(static_cast<int>(errc::timed_out), ETIMEDOUT);
    EXPECT_EQ(static_cast<int>(errc::operation_would_block), EWOULDBLOCK);
}

TEST(ErrcTest, RoundTripThroughErrorCode) {
    const error_code ec = make_error_code(errc::operation_would_block);
    EXPECT_EQ(ec.error(), errc::operation_would_block);
    EXPECT_EQ(ec.value(), static_cast<int>(errc::operation_would_block));
}
