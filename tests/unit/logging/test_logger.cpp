#include <NeForce/logging/logger.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    class mock_sink : public log_sink {
    public:
        vector<log_event> events;
        size_t flush_count = 0;

        void log(const log_event& event) override { events.push_back(event); }

        void flush() override { ++flush_count; }
    };

    class relay_sink : public log_sink {
    public:
        void log(const log_event& event) override {
            if (event.message == "relay trigger") {
                logger_registry::instance()
                        .get_logger("flush.target")
                        ->log(log_level::INFO, "relayed", source_location{"test.cpp", "test", 1});
            }
        }

        void flush() override {}
    };

    auto root() { return logger_registry::instance().root_logger(); }
} // namespace


class LoggerTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto log = root();
        log->set_level(log_level::TRACE);
        log->clear_context();
        log->set_filter({});
        log->disable_async();

        mock_ = make_shared<mock_sink>();
        log->add_sink(mock_);
    }

    void TearDown() override {
        auto log = root();
        log->set_level(log_level::TRACE);
        log->clear_context();
        log->set_filter({});
        log->disable_async();
        log->clear_sinks();
    }

    shared_ptr<mock_sink> mock_;
};

TEST_F(LoggerTest, RegistrySingleton) {
    auto& reg1 = logger_registry::instance();
    auto& reg2 = logger_registry::instance();
    EXPECT_EQ(&reg1, &reg2);
}

TEST_F(LoggerTest, RootLoggerExists) {
    auto r = logger_registry::instance().root_logger();
    EXPECT_NE(r, nullptr);
    EXPECT_EQ(r->name(), "root");
}

TEST_F(LoggerTest, LevelFilter) {
    auto log = root();
    log->set_level(log_level::WARN);
    NEFORCE_LOG_INFO("dropped");
    NEFORCE_LOG_WARN("appears");
    this_thread::sleep_for(50_ms);
    EXPECT_EQ(mock_->events.size(), 1u);
    if (!mock_->events.empty()) {
        EXPECT_EQ(mock_->events[0].message, "appears");
    }
}

TEST_F(LoggerTest, ContextPropagation) {
    auto log = root();
    log->set_level(log_level::INFO);
    log->add_context("request_id", "12345");
    NEFORCE_LOG_INFO("context test");
    this_thread::sleep_for(50_ms);
    ASSERT_GE(mock_->events.size(), 1u);
    const auto& ctx = mock_->events[0].context;
    EXPECT_EQ(ctx->at("request_id"), "12345");
}

TEST_F(LoggerTest, FilterBlocks) {
    auto log = root();
    log->set_level(log_level::INFO);
    log->set_filter([](const log_event& ev) { return ev.message != "skip"; });
    NEFORCE_LOG_INFO("skip");
    NEFORCE_LOG_INFO("keep");
    this_thread::sleep_for(50_ms);
    ASSERT_EQ(mock_->events.size(), 1u);
    EXPECT_EQ(mock_->events[0].message, "keep");
}

TEST_F(LoggerTest, AsyncModeDelivery) {
    auto log = root();
    log->set_level(log_level::INFO);
    log->set_filter({});
    log->enable_async(nullptr, 1024, overflow_policy::block);
    NEFORCE_LOG_INFO("async msg");
    log->flush();
    EXPECT_FALSE(mock_->events.empty());
    if (!mock_->events.empty()) {
        EXPECT_EQ(mock_->events[0].message, "async msg");
    }
    log->disable_async();
}

TEST_F(LoggerTest, FlushInSyncMode) {
    auto log = root();
    log->set_level(log_level::INFO);
    log->disable_async();
    NEFORCE_LOG_INFO("sync msg");
    EXPECT_FALSE(mock_->events.empty());
    log->flush();
}

TEST_F(LoggerTest, ToggleAsyncFlushesQueue) {
    auto log = root();
    log->set_level(log_level::INFO);
    log->set_filter({});
    log->enable_async(nullptr, 1024, overflow_policy::block);
    NEFORCE_LOG_INFO("before toggle");
    this_thread::sleep_for(50_ms);
    log->disable_async();
    EXPECT_FALSE(mock_->events.empty());
    if (!mock_->events.empty()) {
        EXPECT_EQ(mock_->events[0].message, "before toggle");
    }
}

TEST_F(LoggerTest, RemoveContext) {
    auto log = root();
    log->add_context("key", "value");
    log->remove_context("key");
    NEFORCE_LOG_INFO("msg");
    this_thread::sleep_for(50_ms);
    ASSERT_GE(mock_->events.size(), 1u);
    EXPECT_EQ(mock_->events[0].context->count("key"), 0u);
}

TEST_F(LoggerTest, ClearContext) {
    auto log = root();
    log->add_context("a", "1");
    log->add_context("b", "2");
    log->clear_context();
    NEFORCE_LOG_INFO("msg");
    this_thread::sleep_for(50_ms);
    ASSERT_GE(mock_->events.size(), 1u);
    EXPECT_TRUE(mock_->events[0].context->empty());
}

TEST_F(LoggerTest, MultipleSinks) {
    auto log = root();
    log->set_level(log_level::INFO);
    auto sink2 = make_shared<mock_sink>();
    log->add_sink(sink2);
    NEFORCE_LOG_INFO("multi");
    this_thread::sleep_for(50_ms);
    EXPECT_GE(mock_->events.size(), 1u);
    EXPECT_GE(sink2->events.size(), 1u);
}

TEST_F(LoggerTest, SourceLocation) {
    auto log = root();
    log->set_level(log_level::INFO);
    NEFORCE_LOG_INFO("srcloc test");
    this_thread::sleep_for(50_ms);
    ASSERT_GE(mock_->events.size(), 1u);
    EXPECT_NE(mock_->events[0].loc.file_name(), "");
    EXPECT_NE(mock_->events[0].loc.func_name(), "");
    EXPECT_GT(mock_->events[0].loc.line(), 0);
}

TEST_F(LoggerTest, CompileTimeFilteringDisabled) {
    NEFORCE_LOG_TRACE("compile time test");
    this_thread::sleep_for(50_ms);
    SUCCEED();
}


TEST(HierarchicalLoggerTest, CreateNamedLogger) {
    auto app = logger_registry::instance().get_logger("app");
    EXPECT_NE(app, nullptr);
    EXPECT_EQ(app->name(), "app");
    EXPECT_EQ(app->parent(), logger_registry::instance().root_logger().get());
}

TEST(HierarchicalLoggerTest, NestedLogger) {
    auto db = logger_registry::instance().get_logger("app.db");
    EXPECT_EQ(db->name(), "app.db");
    EXPECT_NE(db->parent(), nullptr);
    EXPECT_EQ(db->parent()->name(), "app");
}

TEST(HierarchicalLoggerTest, InheritLevelFromParent) {
    auto parent = logger_registry::instance().get_logger("parent_test");
    auto child = logger_registry::instance().get_logger("parent_test.child");
    parent->set_level(log_level::WARN);
    EXPECT_EQ(child->effective_level(), log_level::WARN);
}

TEST(HierarchicalLoggerTest, OverrideLevel) {
    auto parent = logger_registry::instance().get_logger("override_test");
    auto child = logger_registry::instance().get_logger("override_test.child");
    parent->set_level(log_level::WARN);
    child->set_level(log_level::TRACE);
    EXPECT_EQ(child->effective_level(), log_level::TRACE);
    EXPECT_EQ(parent->effective_level(), log_level::WARN);
}

class ConditionalLogTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto log = root();
        log->set_level(log_level::INFO);
        log->disable_async();
        sink_ = make_shared<mock_sink>();
        log->add_sink(sink_);
    }

    void TearDown() override {
        auto log = root();
        log->clear_sinks();
    }

    shared_ptr<mock_sink> sink_;
};

TEST_F(ConditionalLogTest, LogIf) {
    NEFORCE_LOG_INFO_IF(true, "should appear");
    this_thread::sleep_for(50_ms);
    EXPECT_GE(sink_->events.size(), 1u);
    EXPECT_EQ(sink_->events[0].message, "should appear");
}

TEST_F(ConditionalLogTest, LogIfFalse) {
    NEFORCE_LOG_INFO_IF(false, "skipped");
    this_thread::sleep_for(50_ms);
    for (auto& ev: sink_->events) {
        EXPECT_NE(ev.message, "skipped");
    }
}

TEST_F(ConditionalLogTest, LogEveryN) {
    for (int i = 0; i < 5; ++i) {
        NEFORCE_LOG_INFO_EVERY_N(2, "every_2");
    }
    this_thread::sleep_for(50_ms);
    EXPECT_EQ(sink_->events.size(), 3u);
}

TEST_F(ConditionalLogTest, LogFirstN) {
    for (int i = 0; i < 10; ++i) {
        NEFORCE_LOG_INFO_FIRST_N(3, "first_3");
    }
    this_thread::sleep_for(50_ms);
    EXPECT_EQ(sink_->events.size(), 3u);
}

TEST(AutoFlushTest, SetInterval) {
    auto log = root();
    log->set_auto_flush(5000);
    SUCCEED();
    log->set_auto_flush(0);
}

TEST(CompileTimeFilterTest, ActiveLevelDefined) {
    int level = NEFORCE_ACTIVE_LOG_LEVEL;
    EXPECT_GE(level, NEFORCE_LOG_LEVEL_TRACE);
    EXPECT_LE(level, NEFORCE_LOG_LEVEL_OFF);
}

TEST(CompileTimeFilterTest, DebugMacroCompiles) {
    NEFORCE_LOG_DEBUG("debug compile test");
    NEFORCE_LOGF_DEBUG("debug format {}", 42);
    SUCCEED();
}

TEST(HierarchicalLoggerTest, NewChildInheritsCurrentLevel) {
    auto parent = logger_registry::instance().get_logger("late_parent");
    parent->set_level(log_level::ERROR);
    auto child = logger_registry::instance().get_logger("late_parent.child");
    EXPECT_EQ(child->effective_level(), log_level::ERROR);
    parent->set_level(logger::INHERIT);
}

TEST(LoggerRegistryTest, SameNameReturnsSameInstance) {
    auto first = logger_registry::instance().get_logger("same.name");
    auto second = logger_registry::instance().get_logger("same.name");
    EXPECT_EQ(first, second);
}

TEST(LoggerRegistryTest, ConcurrentCreationIsStable) {
    auto& registry = logger_registry::instance();
    constexpr size_t count = 8;
    vector<shared_ptr<logger>> created(count);
    vector<thread> workers;

    for (size_t i = 0; i < count; ++i) {
        workers.emplace_back(
                [&registry, &created, i] { created[i] = registry.get_logger("concurrent" + to_string(i) + ".child"); });
    }
    for (auto& worker: workers) {
        worker.join();
    }

    for (size_t i = 0; i < count; ++i) {
        ASSERT_NE(created[i], nullptr);
        EXPECT_EQ(created[i]->name(), "concurrent" + to_string(i) + ".child");
        ASSERT_NE(created[i]->parent(), nullptr);
        EXPECT_EQ(created[i]->parent()->name(), "concurrent" + to_string(i));
        EXPECT_EQ(registry.get_logger("concurrent" + to_string(i) + ".child"), created[i]);
    }
}

TEST(LoggerRegistryTest, FlushAllWithCrossLoggerSink) {
    auto& registry = logger_registry::instance();
    auto source = registry.get_logger("flush.source");
    auto target = registry.get_logger("flush.target");

    auto sink = make_shared<mock_sink>();
    target->add_sink(sink);
    source->add_sink(make_shared<relay_sink>());

    source->log(log_level::INFO, "relay trigger", source_location{"test.cpp", "test", 1});
    registry.flush_all();

    ASSERT_EQ(sink->events.size(), 1u);
    EXPECT_EQ(sink->events[0].message, "relayed");

    source->clear_sinks();
    target->clear_sinks();
}
