#include <NeForce/logging/logger.hpp>
#include <gtest/gtest.h>
#include <helper/logging.hpp>
using namespace test;
using namespace neforce;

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

TEST_F(LoggerTest, RemoveMissingContextIsNoOp) {
    auto log = root();
    log->set_level(log_level::INFO);
    log->add_context("keep", "yes");
    log->remove_context("absent");
    NEFORCE_LOG_INFO("context check");
    ASSERT_EQ(mock_->events.size(), 1u);
    ASSERT_NE(mock_->events[0].context, nullptr);
    EXPECT_EQ(mock_->events[0].context->size(), 1u);
    EXPECT_EQ(mock_->events[0].context->at("keep"), "yes");
}

TEST_F(LoggerTest, MdcOverridesLoggerContext) {
    auto log = root();
    log->set_level(log_level::INFO);
    log->add_context("shared", "logger");
    log->add_context("only_logger", "kept");
    mdc::put("shared", "mdc");
    mdc::put("trace", "t-1");
    NEFORCE_LOG_INFO("mdc check");
    mdc::clear();
    ASSERT_EQ(mock_->events.size(), 1u);
    ASSERT_NE(mock_->events[0].context, nullptr);
    EXPECT_EQ(mock_->events[0].context->at("shared"), "mdc");
    EXPECT_EQ(mock_->events[0].context->at("only_logger"), "kept");
    EXPECT_EQ(mock_->events[0].context->at("trace"), "t-1");
}

TEST_F(LoggerTest, ReenableAsyncReplacesPreviousMode) {
    auto log = root();
    log->set_level(log_level::INFO);
    log->enable_async(nullptr, 16, overflow_policy::block);
    NEFORCE_LOG_INFO("first async");
    log->enable_async(nullptr, 16, overflow_policy::discard);
    NEFORCE_LOG_INFO("second async");
    log->flush();
    log->disable_async();
    ASSERT_EQ(mock_->events.size(), 2u);
    EXPECT_EQ(mock_->events[0].message, "first async");
    EXPECT_EQ(mock_->events[1].message, "second async");
}

TEST_F(LoggerTest, StoppedPoolFallsBackToDirectWrite) {
    auto log = root();
    log->set_level(log_level::INFO);
    auto pool = make_shared<thread_pool>();
    ASSERT_TRUE(pool->start(1));
    log->enable_async(pool, 8, overflow_policy::block);
    pool->stop();
    NEFORCE_LOG_INFO("after stop");
    log->disable_async();
    ASSERT_EQ(mock_->events.size(), 1u);
    EXPECT_EQ(mock_->events[0].message, "after stop");
}

TEST(LoggerAsyncBlockTest, FullQueueBlocksUntilDrained) {
    auto log = root();
    log->disable_async();
    log->clear_sinks();
    log->set_level(log_level::INFO);
    log->set_filter({});
    log->clear_context();
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);

    auto pool = make_shared<thread_pool>();
    ASSERT_TRUE(pool->start(1));
    atomic<bool> blocker_entered{false};
    atomic<bool> release{false};
    pool->submit_task([&] {
        blocker_entered.store(true);
        while (!release.load()) {
            this_thread::yield();
        }
    });
    while (!blocker_entered.load()) {
        this_thread::yield();
    }
    log->enable_async(pool, 1, overflow_policy::block);
    log->log(log_level::INFO, "first", source_location{"test.cpp", "test", 1});
    atomic<bool> started{false};
    thread producer([&] {
        started.store(true);
        log->log(log_level::INFO, "second", source_location{"test.cpp", "test", 1});
    });
    while (!started.load()) {
        this_thread::yield();
    }
    this_thread::sleep_for(milliseconds(20));
    release.store(true);
    producer.join();
    log->disable_async();
    ASSERT_EQ(sink->events.size(), 2u);
    EXPECT_EQ(sink->events[0].message, "first");
    EXPECT_EQ(sink->events[1].message, "second");
    pool->stop();
    log->clear_sinks();
}

TEST(LoggerSinkErrorTest, SinkExceptionsAreContained) {
    class throwing_sink final : public log_sink {
    public:
        void log(const log_event&) override { throw value_exception("sink log failure"); }

        void flush() override { throw value_exception("sink flush failure"); }
    };

    auto log = root();
    log->disable_async();
    log->clear_sinks();
    log->set_level(log_level::TRACE);
    log->set_filter({});
    auto healthy = make_shared<mock_sink>();
    log->add_sink(healthy);
    log->add_sink(make_shared<throwing_sink>());
    EXPECT_NO_THROW(log->log(log_level::INFO, "sync", source_location{"test.cpp", "test", 1}));
    EXPECT_NO_THROW(log->flush());
    EXPECT_EQ(healthy->events.size(), 1u);
    EXPECT_EQ(healthy->flush_count, 1u);

    healthy->events.clear();
    healthy->flush_count = 0;
    log->enable_async(nullptr, 32, overflow_policy::block);
    EXPECT_NO_THROW(log->log(log_level::INFO, "async", source_location{"test.cpp", "test", 1}));
    EXPECT_NO_THROW(log->flush());
    log->disable_async();
    EXPECT_EQ(healthy->events.size(), 1u);
    EXPECT_EQ(healthy->events[0].message, "async");
    EXPECT_GE(healthy->flush_count, 1u);
    log->clear_sinks();
}

TEST(LoggerRegistryTest, EmptyAndRootNamesReturnRootLogger) {
    auto& registry = logger_registry::instance();
    EXPECT_EQ(registry.get_logger(""), registry.root_logger());
    EXPECT_EQ(registry.get_logger("root"), registry.root_logger());
}

TEST(HierarchicalLoggerTest, DeepInheritancePropagates) {
    auto& registry = logger_registry::instance();
    auto top = registry.get_logger("deep_level");
    auto mid = registry.get_logger("deep_level.mid");
    auto leaf = registry.get_logger("deep_level.mid.leaf");
    top->set_level(log_level::ERROR);
    EXPECT_EQ(mid->effective_level(), log_level::ERROR);
    EXPECT_EQ(leaf->effective_level(), log_level::ERROR);
    top->set_level(log_level::DEBUG);
    EXPECT_EQ(mid->effective_level(), log_level::DEBUG);
    EXPECT_EQ(leaf->effective_level(), log_level::DEBUG);
    mid->set_level(logger::INHERIT);
    leaf->set_level(logger::INHERIT);
}
