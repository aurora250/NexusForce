#include <NeForce/core/system/environment.hpp>
#include <NeForce/plugin/iplugin.hpp>
#include <NeForce/plugin/plugin_manager.hpp>
#include <gtest/gtest.h>
using namespace neforce;

#ifndef NEFORCE_TEST_PLUGIN_PATH
#    error "NEFORCE_TEST_PLUGIN_PATH must be defined by the build system"
#endif

namespace {
    int delete_calls = 0;
    iplugin* last_deleted = nullptr;

    void counting_deleter(iplugin* p) {
        ++delete_calls;
        last_deleted = p;
        delete p;
    }

    struct mock_plugin : iplugin {
        plugin_info info_{"mock", "0.0.1", "tests", "in-process mock plugin", ""};

        int initialize_calls = 0;
        int execute_calls = 0;
        int shutdown_calls = 0;

        NEFORCE_NODISCARD const plugin_info& get_info() const override { return info_; }

        void initialize() override { ++initialize_calls; }

        void execute() override { ++execute_calls; }

        void shutdown() override { ++shutdown_calls; }
    };
} // namespace


TEST(PluginInfoTest, DefaultConstructedFieldsAreEmpty) {
    plugin_info info;
    EXPECT_TRUE(info.name.empty());
    EXPECT_TRUE(info.version.empty());
    EXPECT_TRUE(info.author.empty());
    EXPECT_TRUE(info.description.empty());
    EXPECT_TRUE(info.library_path.empty());
}

TEST(PluginInfoTest, FieldsAreAssignable) {
    plugin_info info;
    info.name = "sample";
    info.version = "2.1.0";
    info.author = "author";
    info.description = "description";
    info.library_path = "/tmp/sample.so";

    EXPECT_EQ(info.name, "sample");
    EXPECT_EQ(info.version, "2.1.0");
    EXPECT_EQ(info.author, "author");
    EXPECT_EQ(info.description, "description");
    EXPECT_EQ(info.library_path, "/tmp/sample.so");
}

TEST(IPluginTest, VirtualCallbacksDispatch) {
    mock_plugin plugin;

    EXPECT_EQ(plugin.initialize_calls, 0);
    EXPECT_EQ(plugin.execute_calls, 0);
    EXPECT_EQ(plugin.shutdown_calls, 0);

    iplugin& base = plugin;
    base.initialize();
    base.execute();
    base.execute();
    base.shutdown();

    EXPECT_EQ(plugin.initialize_calls, 1);
    EXPECT_EQ(plugin.execute_calls, 2);
    EXPECT_EQ(plugin.shutdown_calls, 1);
}

TEST(IPluginTest, GetInfoReturnsStableReference) {
    mock_plugin plugin;
    const plugin_info& first = plugin.get_info();
    EXPECT_EQ(&first, &plugin.get_info());
    EXPECT_EQ(first.name, "mock");
}


TEST(PluginDeleterTest, DefaultConstructedDeleterIgnoresNullPlugin) {
    plugin_deleter deleter;
    EXPECT_NO_THROW(deleter(nullptr));
}

TEST(PluginDeleterTest, InvokesStoredFunction) {
    delete_calls = 0;
    last_deleted = nullptr;

    auto* plugin = new mock_plugin();
    plugin_deleter deleter(&counting_deleter);
    deleter(plugin);

    EXPECT_EQ(delete_calls, 1);
    EXPECT_EQ(last_deleted, plugin);
}

TEST(PluginDeleterTest, MoveConstructionTransfersFunction) {
    delete_calls = 0;

    auto* plugin = new mock_plugin();
    plugin_deleter source(&counting_deleter);
    plugin_deleter target(_NEFORCE move(source));
    target(plugin);

    EXPECT_EQ(delete_calls, 1);
}

TEST(PluginDeleterTest, MoveAssignmentTransfersFunction) {
    delete_calls = 0;

    auto* plugin = new mock_plugin();
    plugin_deleter source(&counting_deleter);
    plugin_deleter target;
    target = _NEFORCE move(source);
    target(plugin);

    EXPECT_EQ(delete_calls, 1);
}

TEST(PluginDeleterTest, RebindReturnsWorkingDeleter) {
    delete_calls = 0;

    auto* plugin = new mock_plugin();
    plugin_deleter rebounded = plugin_deleter(&counting_deleter).rebind();
    rebounded(plugin);

    EXPECT_EQ(delete_calls, 1);
}

TEST(PluginDeleterTest, DestructorDoesNotDelete) {
    delete_calls = 0;
    auto* plugin = new mock_plugin();

    {
        plugin_deleter deleter(&counting_deleter);
    }

    EXPECT_EQ(delete_calls, 0);
    delete plugin;
}


TEST(PluginPtrTest, DestructionInvokesCustomDeleter) {
    delete_calls = 0;

    {
        plugin_ptr owned(new mock_plugin(), plugin_deleter(&counting_deleter));
        ASSERT_NE(owned.get(), nullptr);
        EXPECT_EQ(delete_calls, 0);
    }

    EXPECT_EQ(delete_calls, 1);
}

TEST(PluginPtrTest, AccessorsExposeThePlugin) {
    plugin_ptr owned(new mock_plugin(), plugin_deleter(&counting_deleter));

    EXPECT_TRUE(static_cast<bool>(owned));
    EXPECT_EQ(owned->get_info().name, "mock");
    EXPECT_EQ((*owned).get_info().name, "mock");
    EXPECT_EQ(owned.get()->get_info().version, "0.0.1");
}

TEST(PluginPtrTest, ReleaseSkipsTheDeleter) {
    delete_calls = 0;

    iplugin* raw = nullptr;
    {
        plugin_ptr owned(new mock_plugin(), plugin_deleter(&counting_deleter));
        raw = owned.release();
        EXPECT_EQ(owned.get(), nullptr);
    }

    EXPECT_EQ(delete_calls, 0);
    delete raw;
}

TEST(PluginPtrTest, ResetInvokesTheDeleter) {
    delete_calls = 0;

    plugin_ptr owned(new mock_plugin(), plugin_deleter(&counting_deleter));
    auto* replacement = new mock_plugin();
    owned.reset(replacement);

    EXPECT_EQ(delete_calls, 1);
    EXPECT_EQ(owned.get(), replacement);

    owned.reset();
    EXPECT_EQ(delete_calls, 2);
    EXPECT_EQ(owned.get(), nullptr);
}

TEST(PluginPtrTest, MoveAssignmentPreservesTheDeleter) {
    delete_calls = 0;

    plugin_ptr target;
    {
        plugin_ptr source(new mock_plugin(), plugin_deleter(&counting_deleter));
        target = _NEFORCE move(source);
    }

    EXPECT_EQ(delete_calls, 0);
    ASSERT_NE(target.get(), nullptr);

    target.reset();
    EXPECT_EQ(delete_calls, 1);
}

TEST(PluginPtrTest, NullPointerDoesNotInvokeTheDeleter) {
    delete_calls = 0;

    plugin_ptr owned(static_cast<iplugin*>(nullptr), plugin_deleter(&counting_deleter));
    owned.reset();

    EXPECT_EQ(delete_calls, 0);
    EXPECT_FALSE(static_cast<bool>(owned));
}

TEST(PluginDeleterTest, NullPluginSkipsConfiguredFunction) {
    delete_calls = 0;
    plugin_deleter deleter(&counting_deleter);
    EXPECT_NO_THROW(deleter(nullptr));
    EXPECT_EQ(delete_calls, 0);
}

TEST(PluginDeleterTest, RebindMovesFunctionOutOfSource) {
    delete_calls = 0;
    auto* plugin = new mock_plugin();
    plugin_deleter source(&counting_deleter);
    plugin_deleter target = _NEFORCE move(source).rebind();
    target(plugin);
    EXPECT_EQ(delete_calls, 1);
    delete_calls = 0;
    source(nullptr);
    EXPECT_EQ(delete_calls, 0);
}

TEST(PluginInfoTest, CopyAndMovePreserveMetadata) {
    plugin_info original{"name", "1.2.3", "author", "description", "/tmp/lib.so"};
    plugin_info copied{original};
    EXPECT_EQ(copied.name, "name");
    EXPECT_EQ(copied.version, "1.2.3");
    EXPECT_EQ(copied.library_path, "/tmp/lib.so");
    plugin_info moved{_NEFORCE move(copied)};
    EXPECT_EQ(moved.author, "author");
    EXPECT_EQ(moved.description, "description");
    plugin_info assigned;
    assigned = original;
    EXPECT_EQ(assigned.name, "name");
}
