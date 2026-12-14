#include <NeForce/core/file/file_info.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/temp_file.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreFileInfoTest, SizeObservesChangesOnTheSameHandle) {
    temp_file temporary;
    auto& opened = temporary.file();
    ASSERT_TRUE(opened.is_opened());
    file_info info(opened.native_handle());
    EXPECT_EQ(info.size64(), 0u);
    const string data("a\0b", 3);
    ASSERT_EQ(opened.write(data), 3u);
    ASSERT_TRUE(opened.flush());
    file_info::size_type size = 99;
    ASSERT_TRUE(info.size(size));
    EXPECT_EQ(size, 3u);
    EXPECT_EQ(info.size64(), 3u);
    file_info moved(neforce::move(info));
    EXPECT_EQ(moved.size(), 3u);
}
