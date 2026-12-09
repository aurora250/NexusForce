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
