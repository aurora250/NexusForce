#include <NeForce/core/exception/source_location.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SourceLocationTest, DefaultConstructIsEmpty) {
    constexpr source_location loc;
    EXPECT_STREQ(loc.file_name(), "");
    EXPECT_STREQ(loc.func_name(), "");
    EXPECT_EQ(loc.line(), 0u);
    EXPECT_EQ(loc.column(), 0u);
}

TEST(SourceLocationTest, ExplicitConstruction) {
    constexpr source_location loc("file.cpp", "func", 42, 7);
    EXPECT_STREQ(loc.file_name(), "file.cpp");
    EXPECT_STREQ(loc.func_name(), "func");
    EXPECT_EQ(loc.line(), 42u);
    EXPECT_EQ(loc.column(), 7u);
}

TEST(SourceLocationTest, CurrentProvidesPosition) {
    constexpr source_location loc = source_location::current();
    EXPECT_STRNE(loc.file_name(), "");
    EXPECT_STRNE(loc.func_name(), "");
    EXPECT_NE(loc.line(), 0u);
    EXPECT_TRUE(string(loc.file_name()).find("test_source_location") != string::npos);
    EXPECT_EQ(string(loc.func_name()).find("source_location"), string::npos);
}
