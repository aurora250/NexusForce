#include <NeForce/core/file/file_constants.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(FileConstantsTest, SharedFlagsComposeAndIntersect) {
    constexpr auto read_write = file_shared::share_read | file_shared::share_write;
    static_assert(read_write == file_shared::share_read_write);
    EXPECT_EQ(read_write & file_shared::share_read, file_shared::share_read);
    EXPECT_EQ(read_write & file_shared::share_write, file_shared::share_write);
    EXPECT_EQ(file_shared::share_read & file_shared::share_write, static_cast<file_shared>(0));
}

TEST(FileConstantsTest, AttributesPreserveBitsForIndependentFlags) {
    constexpr auto both = file_attri::readonly | file_attri::write_through;
    EXPECT_EQ(both & file_attri::readonly, file_attri::readonly);
    EXPECT_EQ(both & file_attri::write_through, file_attri::write_through);
    EXPECT_EQ(file_attri::readonly | file_attri::readonly, file_attri::readonly);
}
