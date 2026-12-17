#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/plugin/plugin_manager.hpp>
#include <gtest/gtest.h>
using namespace neforce;

#ifndef NEFORCE_TEST_PLUGIN_PATH
#    error "NEFORCE_TEST_PLUGIN_PATH must be defined by the build system"
#endif

namespace {
    constexpr string_view plugin_name = "neforce_test_plugin";
} // namespace


class PluginManagerTest : public ::testing::Test {
protected:
    void TearDown() override { plugin_manager::instance().shutdown_all(); }

    static const string& plugin_path() {
        static const string value = [] {
            const string override_path = environment::get("NEFORCE_TEST_PLUGIN_PATH");
            return override_path.empty() ? string{NEFORCE_TEST_PLUGIN_PATH} : override_path;
        }();
        return value;
    }
};

TEST_F(PluginManagerTest, InstanceIsASingleton) { EXPECT_EQ(&plugin_manager::instance(), &plugin_manager::instance()); }

TEST_F(PluginManagerTest, GetPluginReturnsNullForUnknownName) {
    EXPECT_EQ(plugin_manager::instance().get_plugin("no_such_plugin_xyz"), nullptr);
}

TEST_F(PluginManagerTest, UnloadUnknownPluginReturnsFalse) {
    EXPECT_FALSE(plugin_manager::instance().unload_plugin("no_such_plugin_xyz"));
}

TEST_F(PluginManagerTest, LoadPluginRegistersInstance) {
    auto& manager = plugin_manager::instance();
    manager.load_plugin(plugin_path().view());

    iplugin* plugin = manager.get_plugin(plugin_name);
    ASSERT_NE(plugin, nullptr);
    EXPECT_EQ(plugin->get_info().name, plugin_name);
    EXPECT_EQ(plugin->get_info().version, "1.0.0");
}

TEST_F(PluginManagerTest, LoadedPluginAppearsInListing) {
    auto& manager = plugin_manager::instance();
    manager.load_plugin(plugin_path().view());

    const vector<string> names = manager.list_plugins();
    bool found = false;
    for (const auto& name: names) {
        if (name == plugin_name) {
            found = true;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(PluginManagerTest, LoadingSamePathTwiceThrows) {
    auto& manager = plugin_manager::instance();
    manager.load_plugin(plugin_path().view());

    EXPECT_THROW(manager.load_plugin(plugin_path().view()), system_exception);
}

TEST_F(PluginManagerTest, UnloadPluginRemovesInstance) {
    auto& manager = plugin_manager::instance();
    manager.load_plugin(plugin_path().view());

    EXPECT_TRUE(manager.unload_plugin(plugin_name));
    EXPECT_EQ(manager.get_plugin(plugin_name), nullptr);
    EXPECT_FALSE(manager.unload_plugin(plugin_name));
}

TEST_F(PluginManagerTest, PluginCanBeReloadedAfterUnload) {
    auto& manager = plugin_manager::instance();

    manager.load_plugin(plugin_path().view());
    ASSERT_TRUE(manager.unload_plugin(plugin_name));

    manager.load_plugin(plugin_path().view());
    EXPECT_NE(manager.get_plugin(plugin_name), nullptr);
}

TEST_F(PluginManagerTest, InitializeAndShutdownAllAreSafeWithoutPlugins) {
    auto& manager = plugin_manager::instance();
    manager.shutdown_all();

    EXPECT_NO_THROW(manager.initialize_all());
    EXPECT_NO_THROW(manager.shutdown_all());
    EXPECT_TRUE(manager.list_plugins().empty());
}

TEST_F(PluginManagerTest, InitializeAndShutdownAllDriveLoadedPlugins) {
    auto& manager = plugin_manager::instance();
    manager.load_plugin(plugin_path().view());

    EXPECT_NO_THROW(manager.initialize_all());
    EXPECT_NO_THROW(manager.shutdown_all());
    EXPECT_EQ(manager.get_plugin(plugin_name), nullptr);
}

TEST_F(PluginManagerTest, ShutdownAllIsIdempotent) {
    auto& manager = plugin_manager::instance();
    manager.load_plugin(plugin_path().view());

    manager.shutdown_all();
    EXPECT_NO_THROW(manager.shutdown_all());
    EXPECT_TRUE(manager.list_plugins().empty());
}

TEST_F(PluginManagerTest, LoadPluginWithMissingFileThrows) {
    EXPECT_THROW(plugin_manager::instance().load_plugin("no_such_library_xyz_12345.so"), system_exception);
}

TEST_F(PluginManagerTest, LoadPluginsRejectsMissingDirectory) {
    EXPECT_THROW(plugin_manager::instance().load_plugins("no_such_directory_xyz_12345"), value_exception);
}

TEST_F(PluginManagerTest, LoadPluginsRejectsRegularFile) {
    EXPECT_THROW(plugin_manager::instance().load_plugins(plugin_path()), value_exception);
}

TEST_F(PluginManagerTest, LoadPluginsOnEmptyDirectoryLoadsNothing) {
    const path dir = path::temp_directory_path() / path("neforce_plugin_empty_dir");
    filesystem::remove_all(dir);
    ASSERT_TRUE(filesystem::create_directories(dir));

    EXPECT_EQ(plugin_manager::instance().load_plugins(dir.to_string()), 0U);

    filesystem::remove_all(dir);
}

TEST_F(PluginManagerTest, LoadPluginsIgnoresNonLibraryFiles) {
    const path dir = path::temp_directory_path() / path("neforce_plugin_skip_dir");
    filesystem::remove_all(dir);
    ASSERT_TRUE(filesystem::create_directories(dir));

    ASSERT_TRUE(filesystem::copy(path(plugin_path().view()), dir / path("not_a_plugin.txt")));

    EXPECT_EQ(plugin_manager::instance().load_plugins(dir.to_string()), 0U);

    filesystem::remove_all(dir);
}

TEST_F(PluginManagerTest, LoadPluginsLoadsEveryLibraryInDirectory) {
    if (environment::get("NEFORCE_DARLING") == "1") {
        GTEST_SKIP() << "copied modules cannot resolve their @rpath dependencies under Darling";
    }
    const path dir = path::temp_directory_path() / path("neforce_plugin_load_dir");
    filesystem::remove_all(dir);
    ASSERT_TRUE(filesystem::create_directories(dir));

    const path source(plugin_path().view());
    const path target = dir / source.filename();
    ASSERT_TRUE(filesystem::copy(source, target));

    EXPECT_EQ(plugin_manager::instance().load_plugins(dir.to_string()), 1U);
    EXPECT_NE(plugin_manager::instance().get_plugin(plugin_name), nullptr);

    plugin_manager::instance().shutdown_all();
    filesystem::remove_all(dir);
}

TEST_F(PluginManagerTest, LoadPluginsSkipsSubdirectoryNamedLikeLibrary) {
    const path dir = path::temp_directory_path() / path("neforce_plugin_subdir_dir");
    filesystem::remove_all(dir);
    ASSERT_TRUE(filesystem::create_directories(dir));
    ASSERT_TRUE(filesystem::create_directories(dir / path("nested.so")));

    EXPECT_EQ(plugin_manager::instance().load_plugins(dir.to_string()), 0U);

    filesystem::remove_all(dir);
}

TEST_F(PluginManagerTest, LoadingSamePluginNameFromDifferentPathThrows) {
    if (environment::get("NEFORCE_DARLING") == "1") {
        GTEST_SKIP() << "copied modules cannot resolve their @rpath dependencies under Darling";
    }
    const path dir = path::temp_directory_path() / path("neforce_plugin_dup_dir");
    filesystem::remove_all(dir);
    ASSERT_TRUE(filesystem::create_directories(dir));

    const path source(plugin_path().view());
    const path duplicate = dir / source.filename();
    ASSERT_TRUE(filesystem::copy(source, duplicate));

    auto& manager = plugin_manager::instance();
    manager.load_plugin(plugin_path().view());
    EXPECT_THROW(manager.load_plugin(duplicate.to_string().view()), system_exception);
    EXPECT_NE(manager.get_plugin(plugin_name), nullptr);
    EXPECT_EQ(manager.list_plugins().size(), 1U);

    manager.shutdown_all();
    filesystem::remove_all(dir);
}
