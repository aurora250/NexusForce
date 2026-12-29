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

TEST(CoreFileInfoTest, AttributesCanBeQueriedAndChangedOnOpenHandle) {
    temp_file temporary;
    auto& opened = temporary.file();
    ASSERT_TRUE(opened.is_opened());
    file_info info(opened.native_handle());
    const auto initial = info.attributes();
    EXPECT_NE(static_cast<native_id_type>(initial), 0);
    EXPECT_TRUE(info.set_attributes(file_attri::readonly));
    const auto readonly_attr = static_cast<native_id_type>(info.attributes());
    EXPECT_TRUE(info.set_attributes(file_attri::normal));
    const auto normal_attr = static_cast<native_id_type>(info.attributes());
#ifdef NEFORCE_PLATFORM_WINDOWS
    constexpr auto readonly_flag = static_cast<native_id_type>(file_attri::readonly);
    EXPECT_EQ(readonly_attr & readonly_flag, readonly_flag);
    EXPECT_EQ(normal_attr & readonly_flag, 0u);
#else
    EXPECT_EQ(readonly_attr & 0777, 0444);
    EXPECT_NE(normal_attr & 0200, 0);
#endif
}

TEST(CoreFileInfoTest, AccessAndWriteTimesRoundTripThroughOpenHandle) {
    temp_file temporary;
    auto& opened = temporary.file();
    ASSERT_TRUE(opened.is_opened());
    file_info info(opened.native_handle());
    const auto before_write = info.last_write_time();
    const datetime access_time(2021, 5, 6, 7, 8, 9);
    const datetime write_time(2022, 6, 7, 8, 9, 10);
    EXPECT_TRUE(info.set_last_access_time(access_time));
    EXPECT_EQ(timestamp(info.last_access_time()).value(), timestamp(access_time).value());
    EXPECT_TRUE(info.set_last_write_time(write_time));
    EXPECT_EQ(timestamp(info.last_write_time()).value(), timestamp(write_time).value());
    EXPECT_EQ(timestamp(info.last_access_time()).to_datetime().year(), 2021);
    EXPECT_NE(timestamp(info.last_write_time()).value(), timestamp(before_write).value());
    const datetime access_time2(2023, 1, 2, 3, 4, 5);
    const datetime write_time2(2024, 2, 3, 4, 5, 6);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(info.set_all_times(access_time2, access_time2, write_time2));
#else
    EXPECT_TRUE(info.set_all_times(access_time2, write_time2));
#endif
    EXPECT_EQ(timestamp(info.last_access_time()).value(), timestamp(access_time2).value());
    EXPECT_EQ(timestamp(info.last_write_time()).value(), timestamp(write_time2).value());
}

TEST(CoreFileInfoTest, InvalidHandleReportsDefaultFailures) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    file_info invalid(nullptr);
#else
    file_info invalid(static_cast<file_info::native_handle_type>(-1));
#endif
    EXPECT_EQ(invalid.attributes(), file_attri::others);
    EXPECT_FALSE(invalid.set_attributes(file_attri::normal));
    EXPECT_EQ(invalid.size64(), 0u);
    EXPECT_EQ(invalid.size(), 0u);
    file_info::size_type out = 99;
    EXPECT_FALSE(invalid.size(out));
    EXPECT_EQ(out, 0u);
    EXPECT_EQ(invalid.last_access_time().to_UTC(), datetime::epoch().to_UTC());
    EXPECT_EQ(invalid.last_write_time().to_UTC(), datetime::epoch().to_UTC());
    const datetime target(2020, 1, 1, 0, 0, 0);
    EXPECT_FALSE(invalid.set_last_access_time(target));
    EXPECT_FALSE(invalid.set_last_write_time(target));
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(invalid.set_all_times(target, target, target));
#else
    EXPECT_FALSE(invalid.set_all_times(target, target));
#endif
}

TEST(CoreFileInfoTest, TimeSettersPreserveUnrelatedTimestamp) {
    temp_file temporary;
    auto& opened = temporary.file();
    ASSERT_TRUE(opened.is_opened());
    file_info info(opened.native_handle());
    const datetime access_time(2020, 1, 2, 3, 4, 5);
    const datetime write_time(2021, 2, 3, 4, 5, 6);
    const datetime next_access_time(2022, 3, 4, 5, 6, 7);
    const datetime next_write_time(2023, 4, 5, 6, 7, 8);
    ASSERT_TRUE(info.set_last_access_time(access_time));
    ASSERT_TRUE(info.set_last_write_time(write_time));
    ASSERT_TRUE(info.set_last_access_time(next_access_time));
    EXPECT_EQ(timestamp(info.last_access_time()).value(), timestamp(next_access_time).value());
    EXPECT_EQ(timestamp(info.last_write_time()).value(), timestamp(write_time).value());
    ASSERT_TRUE(info.set_last_write_time(next_write_time));
    EXPECT_EQ(timestamp(info.last_access_time()).value(), timestamp(next_access_time).value());
    EXPECT_EQ(timestamp(info.last_write_time()).value(), timestamp(next_write_time).value());
}

TEST(CoreFileInfoTest, SetAllTimesAppliesBothTimestampsTogether) {
    temp_file temporary;
    auto& opened = temporary.file();
    ASSERT_TRUE(opened.is_opened());
    file_info info(opened.native_handle());
    const datetime access_time(2019, 7, 8, 9, 10, 11);
    const datetime write_time(2020, 8, 9, 10, 11, 12);
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(info.set_all_times(access_time, access_time, write_time));
#else
    ASSERT_TRUE(info.set_all_times(access_time, write_time));
#endif
    EXPECT_EQ(timestamp(info.last_access_time()).value(), timestamp(access_time).value());
    EXPECT_EQ(timestamp(info.last_write_time()).value(), timestamp(write_time).value());
}

TEST(CoreFileInfoTest, SizeByRefLeavesOutputAtZeroOnInvalidHandle) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    file_info invalid(nullptr);
#else
    file_info invalid(static_cast<file_info::native_handle_type>(-1));
#endif
    file_info::size_type size = 123;
    EXPECT_FALSE(invalid.size(size));
    EXPECT_EQ(size, 0u);
    EXPECT_EQ(invalid.size64(), 0u);
    EXPECT_EQ(invalid.attributes(), file_attri::others);
}

TEST(CoreFileInfoTest, SizeHandlesFileBeyondFourGiB) {
    temp_file temporary;
    auto& opened = temporary.file();
    ASSERT_TRUE(opened.is_opened());
    constexpr uint64_t big = (uint64_t{1} << 32) + 4096;
    ASSERT_TRUE(opened.truncate(static_cast<file::difference_type>(big)));
    file_info info(opened.native_handle());
    file_info::size_type size = 123;
#if defined(NEFORCE_ARCH_BITS_64) && !defined(NEFORCE_PLATFORM_WINDOWS)
    EXPECT_TRUE(info.size(size));
    EXPECT_EQ(size, static_cast<file_info::size_type>(big));
#else
    EXPECT_FALSE(info.size(size));
    EXPECT_EQ(size, 0u);
#endif
    EXPECT_EQ(info.size64(), big);
}
