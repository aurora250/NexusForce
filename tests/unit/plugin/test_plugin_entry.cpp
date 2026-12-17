#include <NeForce/plugin/plugin_entry.hpp>
#include <gtest/gtest.h>
using namespace neforce;

#ifndef NEFORCE_TEST_PLUGIN_PATH
#    error "NEFORCE_TEST_PLUGIN_PATH must be defined by the build system"
#endif

TEST(PluginEntryTest, EntryPointNamesAreStable) {
    EXPECT_STREQ(NEFORCE_PLUGIN_CREATE_FUNC, "create_plugin");
    EXPECT_STREQ(NEFORCE_PLUGIN_DESTROY_FUNC, "destroy_plugin");
}

TEST(PluginEntryTest, PluginInfoFieldsAreIndependentPerInstance) {
    plugin_info first;
    first.name = "first";
    first.version = "1.0";
    first.author = "a";
    first.description = "d";
    first.library_path = "/a.so";
    plugin_info second{first};
    second.name = "second";
    second.library_path = "/b.so";
    EXPECT_EQ(first.name, "first");
    EXPECT_EQ(first.library_path, "/a.so");
    EXPECT_EQ(second.name, "second");
    EXPECT_EQ(second.library_path, "/b.so");
    EXPECT_NE(&first.name, &second.name);
}
