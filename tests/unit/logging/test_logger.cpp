#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/logging/file_sink.hpp>
#include <NeForce/logging/logger.hpp>
#include <gtest/gtest.h>
#include <helper/logging.hpp>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <sys/wait.h>
#    include <unistd.h>
#endif
using namespace test;
using namespace neforce;

namespace {
    atomic<bool> teardown_probe_active{false};

#pragma pack(push, 1)
    struct packed_value {
        unsigned int value;
    };
#pragma pack(pop)

    struct static_holder {
        static constexpr unsigned int port = 9980u;
    };

    struct bitfield_holder {
        unsigned int flag : 1;
        unsigned int value : 5;
    };

    struct teardown_probe {
        ~teardown_probe() {
            if (teardown_probe_active.load()) {
                auto log = logger_registry::instance().get_logger("teardown.probe");
                log->log(log_level::INFO, "teardown message", source_location{"test.cpp", "teardown_probe", 1});
                logger_registry::instance().flush_all();
            }
        }
    } teardown_probe_instance;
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
    parent->set_level(logger::inherit);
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
    ASSERT_EQ(mock_->events.size(), 1u);
    EXPECT_EQ(mock_->events[0].message, "after stop");
    log->disable_async();
    EXPECT_EQ(mock_->events.size(), 1u);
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

TEST(HierarchicalLoggerTest, PropagateSkipsExplicitGrandchild) {
    auto& registry = logger_registry::instance();
    auto top = registry.get_logger("quality.propagate_top");
    auto mid = registry.get_logger("quality.propagate_top.mid");
    auto leaf = registry.get_logger("quality.propagate_top.mid.leaf");
    leaf->set_level(log_level::TRACE);
    top->set_level(log_level::ERROR);
    EXPECT_EQ(mid->effective_level(), log_level::ERROR);
    EXPECT_EQ(leaf->effective_level(), log_level::TRACE);
    leaf->set_level(logger::inherit);
    mid->set_level(logger::inherit);
    top->set_level(logger::inherit);
}

TEST(LoggerQualityTest, BlockedProducerFallsBackToDirectWriteOnDisable) {
    auto log = make_shared<logger>("quality.block_disable");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    auto pool = make_shared<thread_pool>();
    ASSERT_TRUE(pool->start(1));
    atomic<bool> blocker_entered{false};
    atomic<bool> release_blocker{false};
    pool->submit_task([&] {
        blocker_entered.store(true);
        while (!release_blocker.load()) {
            this_thread::yield();
        }
    });
    while (!blocker_entered.load()) {
        this_thread::yield();
    }
    log->enable_async(pool, 1, overflow_policy::block);
    log->log(log_level::INFO, "first", source_location{"test.cpp", "test", 1});
    atomic<bool> producer_started{false};
    thread producer([&] {
        producer_started.store(true);
        log->log(log_level::INFO, "second", source_location{"test.cpp", "test", 1});
    });
    while (!producer_started.load()) {
        this_thread::yield();
    }
    this_thread::sleep_for(20_ms);
    thread stopper([&log] { log->disable_async(); });
    this_thread::sleep_for(20_ms);
    release_blocker.store(true);
    producer.join();
    stopper.join();
    EXPECT_FALSE(log->is_async());
    ASSERT_EQ(sink->events.size(), 2u);
    bool has_first = false;
    bool has_second = false;
    for (const auto& event: sink->events) {
        has_first = has_first || event.message == "first";
        has_second = has_second || event.message == "second";
    }
    EXPECT_TRUE(has_first);
    EXPECT_TRUE(has_second);
    pool->stop();
}

TEST(LoggerQualityTest, ParentlessLoggerInheritUsesInfo) {
    logger isolated("quality.parentless");
    isolated.set_level(logger::inherit);
    EXPECT_EQ(isolated.effective_level(), log_level::INFO);
    isolated.set_level(log_level::ERROR);
    EXPECT_EQ(isolated.effective_level(), log_level::ERROR);
}

TEST(HierarchicalLoggerTest, ExplicitChildIgnoresParentChange) {
    auto& registry = logger_registry::instance();
    auto parent = registry.get_logger("quality.explicit_parent");
    auto child = registry.get_logger("quality.explicit_parent.child");
    child->set_level(log_level::TRACE);
    parent->set_level(log_level::ERROR);
    EXPECT_EQ(child->effective_level(), log_level::TRACE);
    EXPECT_EQ(parent->effective_level(), log_level::ERROR);
    parent->set_level(logger::inherit);
    child->set_level(logger::inherit);
}

TEST(LoggerQualityTest, ZeroQueueSizeFallsBackToOne) {
    auto log = make_shared<logger>("quality.queue_zero");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    log->enable_async(nullptr, 0, overflow_policy::block);
    log->log(log_level::INFO, "zero queue", source_location{"test.cpp", "test", 1});
    log->flush();
    log->disable_async();
    ASSERT_EQ(sink->events.size(), 1u);
}

TEST(LoggerQualityTest, DirectLogBelowEffectiveLevelIsDropped) {
    auto log = make_shared<logger>("quality.direct_lower");
    log->set_level(log_level::WARN);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    log->log(log_level::INFO, "dropped", source_location{"test.cpp", "test", 1});
    EXPECT_TRUE(sink->events.empty());
    log->log(log_level::WARN, "kept", source_location{"test.cpp", "test", 1});
    ASSERT_EQ(sink->events.size(), 1u);
}

TEST(LoggerQualityTest, ShouldLogRejectsOffAndInherit) {
    logger isolated("quality.should_log");
    isolated.set_level(log_level::TRACE);
    EXPECT_TRUE(isolated.should_log(log_level::TRACE));
    EXPECT_FALSE(isolated.should_log(logger::inherit));
    EXPECT_FALSE(isolated.should_log(log_level::OFF));
    isolated.set_level(log_level::ERROR);
    EXPECT_FALSE(isolated.should_log(log_level::INFO));
}

TEST(LoggerQualityTest, DisabledAutoFlushDoesNotFlushSink) {
    auto log = make_shared<logger>("quality.auto_flush_disabled");
    auto sink = make_shared<mock_sink>();
    log->set_level(log_level::TRACE);
    log->add_sink(sink);
    log->set_auto_flush(0);
    log->log(log_level::INFO, "no auto flush", source_location{"test.cpp", "test", 1});
    EXPECT_EQ(sink->flush_count, 0u);
    ASSERT_EQ(sink->events.size(), 1u);
}

TEST(LoggerQualityTest, AutoFlushTriggersAfterMillisecondInterval) {
    auto log = make_shared<logger>("quality.auto_flush_interval");
    auto sink = make_shared<mock_sink>();
    log->set_level(log_level::TRACE);
    log->add_sink(sink);
    log->set_auto_flush(1000);
    log->log(log_level::INFO, "before interval", source_location{"test.cpp", "test", 1});
    EXPECT_EQ(sink->flush_count, 0u);
    this_thread::sleep_for(1100_ms);
    log->log(log_level::INFO, "after interval", source_location{"test.cpp", "test", 1});
    EXPECT_EQ(sink->flush_count, 1u);
    log->set_auto_flush(0);
}

TEST(LoggerQualityTest, FlushWithStoppedExternalPoolDrainsQueue) {
    auto log = make_shared<logger>("quality.flush_stopped_pool");
    log->set_level(log_level::TRACE);
    auto pool = make_shared<thread_pool>();
    ASSERT_TRUE(pool->start(1));
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    log->enable_async(pool, 8, overflow_policy::block);
    pool->stop();
    log->log(log_level::INFO, "stopped pool", source_location{"test.cpp", "test", 1});
    log->flush();
    ASSERT_EQ(sink->events.size(), 1u);
    EXPECT_EQ(sink->events[0].message, "stopped pool");
    log->disable_async();
    EXPECT_FALSE(pool->running());
}

TEST(LoggerQualityTest, DisableAsyncWaitsForExternalPoolDrain) {
    class gate_sink : public log_sink {
    public:
        atomic<bool> entered{false};
        atomic<bool> release{false};
        vector<log_event> events;

        void log(const log_event& event) override {
            entered.store(true);
            while (!release.load()) {
                this_thread::yield();
            }
            events.push_back(event);
        }

        void flush() override {}
    };

    auto log = make_shared<logger>("quality.disable_external_drain");
    log->set_level(log_level::TRACE);
    auto pool = make_shared<thread_pool>();
    ASSERT_TRUE(pool->start(2));
    auto sink = make_shared<gate_sink>();
    log->add_sink(sink);
    log->enable_async(pool, 32, overflow_policy::block);
    log->log(log_level::INFO, "drain me", source_location{"test.cpp", "test", 1});
    while (!sink->entered.load()) {
        this_thread::yield();
    }
    thread stopper([&log] { log->disable_async(); });
    this_thread::sleep_for(20_ms);
    EXPECT_FALSE(log->is_async());
    sink->release.store(true);
    stopper.join();
    EXPECT_EQ(sink->events.size(), 1u);
    pool->stop();
}

TEST(LoggerRegistryTest, LeadingDotNameUsesRootParent) {
    auto& registry = logger_registry::instance();
    auto log = registry.get_logger(".quality_leading");
    ASSERT_NE(log, nullptr);
    EXPECT_EQ(log->name(), ".quality_leading");
    EXPECT_EQ(log->parent(), registry.root_logger().get());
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
    mid->set_level(logger::inherit);
    leaf->set_level(logger::inherit);
}

TEST(LoggerQualityTest, SinkThrowingUnknownExceptionIsContained) {
    class unknown_sink : public log_sink {
    public:
        void log(const log_event&) override { throw 42; }

        void flush() override { throw 42; }
    };

    auto log = make_shared<logger>("quality.unknown_exception");
    log->set_level(log_level::TRACE);
    auto healthy = make_shared<mock_sink>();
    log->add_sink(make_shared<unknown_sink>());
    log->add_sink(healthy);
    EXPECT_NO_THROW(log->log(log_level::INFO, "sync", source_location{"test.cpp", "test", 1}));
    EXPECT_NO_THROW(log->flush());
    EXPECT_EQ(healthy->events.size(), 1u);
    EXPECT_EQ(healthy->flush_count, 1u);

    log->enable_async(nullptr, 32, overflow_policy::block);
    EXPECT_NO_THROW(log->log(log_level::INFO, "async one", source_location{"test.cpp", "test", 1}));
    EXPECT_NO_THROW(log->flush());
    EXPECT_NO_THROW(log->log(log_level::INFO, "async two", source_location{"test.cpp", "test", 1}));
    EXPECT_NO_THROW(log->flush());
    log->disable_async();
    ASSERT_EQ(healthy->events.size(), 3u);
    EXPECT_EQ(healthy->events[1].message, "async one");
    EXPECT_EQ(healthy->events[2].message, "async two");
    const auto stats = log->statistics();
    EXPECT_EQ(stats.accepted_events, 3u);
    EXPECT_GE(stats.sink_errors, 6u);
}

TEST(LoggerQualityTest, FilterThrowingUnknownExceptionIsContained) {
    auto log = make_shared<logger>("quality.filter_exception");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    log->set_filter([](const log_event&) -> bool { throw 42; });
    EXPECT_NO_THROW(log->log(log_level::INFO, "filtered", source_location{"test.cpp", "test", 1}));
    EXPECT_TRUE(sink->events.empty());
    const auto stats = log->statistics();
    EXPECT_EQ(stats.accepted_events, 0u);
    EXPECT_EQ(stats.filter_errors, 1u);
}

TEST(LoggerQualityTest, ReentrantSinkLogIsDropped) {
    class reentrant_sink : public log_sink {
    public:
        explicit reentrant_sink(shared_ptr<logger> owner) :
        owner(move(owner)) {}

        void log(const log_event& event) override {
            events.push_back(event.message);
            owner->log(log_level::INFO, "nested", source_location{"test.cpp", "test", 1});
        }

        void flush() override { owner->log(log_level::INFO, "nested flush", source_location{"test.cpp", "test", 1}); }

        shared_ptr<logger> owner;
        vector<string> events;
    };

    auto log = make_shared<logger>("quality.reentrant_sink");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<reentrant_sink>(log);
    log->add_sink(sink);
    EXPECT_NO_THROW(log->log(log_level::INFO, "outer", source_location{"test.cpp", "test", 1}));
    EXPECT_NO_THROW(log->flush());
    ASSERT_EQ(sink->events.size(), 1u);
    EXPECT_EQ(sink->events[0], "outer");
}

TEST(LoggerQualityTest, ConcurrentConfigChangesWithLogging) {
    auto log = make_shared<logger>("quality.concurrent_config");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    atomic<bool> stop{false};
    vector<thread> workers;
    for (int t = 0; t < 3; ++t) {
        workers.emplace_back([&log, &stop, t] {
            int i = 0;
            while (!stop.load() && i < 4096) {
                log->log(log_level::INFO, "c" + to_string(t) + "-" + to_string(i),
                         source_location{"test.cpp", "test", 1});
                ++i;
            }
        });
    }
    for (int i = 0; i < 50; ++i) {
        log->enable_async(nullptr, 64, overflow_policy::block);
        log->log(log_level::INFO, "async", source_location{"test.cpp", "test", 1});
        log->flush();
        log->disable_async();
        log->log(log_level::INFO, "sync", source_location{"test.cpp", "test", 1});
    }
    stop.store(true);
    for (auto& worker: workers) {
        worker.join();
    }
    log->disable_async();
    log->flush();
    EXPECT_FALSE(sink->events.empty());
    bool has_async = false;
    bool has_sync = false;
    for (const auto& event: sink->events) {
        has_async = has_async || event.message == "async";
        has_sync = has_sync || event.message == "sync";
    }
    EXPECT_TRUE(has_async);
    EXPECT_TRUE(has_sync);
}

TEST(LoggerRegistryTest, StaticDestructionProbe) {
    teardown_probe_active.store(true);
    ASSERT_NE(logger_registry::instance().root_logger(), nullptr);
}

TEST(LoggerRegistryTest, SurvivesStaticTeardown) {
    const string executable = process::get_executable_path(process::current_id());
    process child;
    child.set_capture_stdout(true).set_capture_stderr(true);
    child.start(executable, {"--gtest_filter=LoggerRegistryTest.StaticDestructionProbe"});
    EXPECT_EQ(child.wait(30000), 0) << child.stderr_output().data();
}

TEST_F(LoggerTest, FormatsBitfieldAndStaticConstexprArguments) {
    bitfield_holder b{1u, 17u};
    packed_value p{23u};
    NEFORCE_LOGF_INFO("{} {} {}", static_holder::port, b.value, p.value);
    ASSERT_EQ(mock_->events.size(), 1u);
    EXPECT_EQ(mock_->events[0].message, "9980 17 23");
}

TEST(LoggerQualityTest, RuntimeSourceLocationSurvivesAsyncQueue) {
    auto log = make_shared<logger>("quality.runtime_location");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    log->enable_async(nullptr, 64, overflow_policy::block);
    string file = "runtime_file.cpp";
    string func = "runtime_func";
    log->log(log_level::INFO, "located", source_location{file.data(), func.data(), 123});
    file.assign(256, 'x');
    func.assign(256, 'y');
    log->flush();
    ASSERT_EQ(sink->events.size(), 1u);
    EXPECT_EQ(string(sink->events[0].loc.file_name()), "runtime_file.cpp");
    EXPECT_EQ(string(sink->events[0].loc.func_name()), "runtime_func");
    EXPECT_EQ(sink->events[0].loc.line(), 123u);
    log->disable_async();
}

#ifdef NEFORCE_PLATFORM_POSIX
TEST(LoggerQualityTest, ForkChildLogsWithoutDuplicatingBuffers) {
    const path dir = filesystem::temp_directory() /
                     path("neforce_fork_log_" + to_string(steady_clock::now().since_epoch().count()));
    ASSERT_TRUE(filesystem::create_directories(dir));
    const path file_path = dir / path("fork.log");
    auto log = make_shared<logger>("quality.fork");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<file_sink>(file_path, 10_MB, false);
    sink->set_formatter(make_unique<log_formatter>("{message}"));
    log->add_sink(sink);
    log->enable_async(nullptr, 64, overflow_policy::block);

    log_event buffered;
    buffered.level = log_level::INFO;
    buffered.message = "buffered before fork";
    buffered.loc = source_location{"test.cpp", "test", 1};
    buffered.dt = datetime::now();
    sink->log(buffered);

    const ::pid_t pid = ::fork();
    ASSERT_GE(pid, 0);
    if (pid == 0) {
        try {
            log->log(log_level::INFO, "child", source_location{"test.cpp", "test", 1});
            log->flush();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            ::_exit(1);
        }
        ::_exit(0);
    }

    int status = 0;
    ASSERT_EQ(::waitpid(pid, &status, 0), pid);
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);

    const ::pid_t second_pid = ::fork();
    ASSERT_GE(second_pid, 0);
    if (second_pid == 0) {
        try {
            log->log(log_level::INFO, "child2", source_location{"test.cpp", "test", 1});
            log->flush();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            ::_exit(1);
        }
        ::_exit(0);
    }
    ASSERT_EQ(::waitpid(second_pid, &status, 0), second_pid);
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);

    log->log(log_level::INFO, "parent", source_location{"test.cpp", "test", 1});
    log->flush();
    log->disable_async();

    file in;
    ASSERT_TRUE(in.open(file_path));
    const string content = in.read();
    in.close();
    size_t buffered_count = 0;
    size_t child_count = 0;
    size_t child2_count = 0;
    size_t parent_count = 0;
    for (size_t pos = 0; pos < content.size();) {
        if (content.compare(pos, 20, "buffered before fork") == 0) {
            ++buffered_count;
            pos += 20;
        } else if (content.compare(pos, 6, "child2") == 0) {
            ++child2_count;
            pos += 6;
        } else if (content.compare(pos, 5, "child") == 0) {
            ++child_count;
            pos += 5;
        } else if (content.compare(pos, 6, "parent") == 0) {
            ++parent_count;
            pos += 6;
        } else {
            ++pos;
        }
    }
    EXPECT_EQ(buffered_count, 1u);
    EXPECT_EQ(child_count, 1u);
    EXPECT_EQ(child2_count, 1u);
    EXPECT_EQ(parent_count, 1u);
    filesystem::remove_all(dir);
}
#endif

TEST(LoggerQualityTest, StatisticsCountAcceptedAndDiscardedEvents) {
    auto pool = make_shared<thread_pool>();
    ASSERT_TRUE(pool->start(1));
    atomic<bool> blocker_entered{false};
    atomic<bool> release_blocker{false};
    pool->submit_task([&] {
        blocker_entered.store(true);
        while (!release_blocker.load()) {
            this_thread::yield();
        }
    });
    while (!blocker_entered.load()) {
        this_thread::yield();
    }

    auto log = make_shared<logger>("quality.stats.discard");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    log->enable_async(pool, 1, overflow_policy::discard);
    log->log(log_level::INFO, "first", source_location{"test.cpp", "test", 1});
    log->log(log_level::INFO, "second", source_location{"test.cpp", "test", 1});
    const auto stats = log->statistics();
    EXPECT_EQ(stats.accepted_events, 2u);
    EXPECT_EQ(stats.dropped_events, 1u);
    release_blocker.store(true);
    log->disable_async();
    ASSERT_EQ(sink->events.size(), 1u);
    EXPECT_EQ(sink->events[0].message, "first");
    pool->stop();
}

TEST(LoggerQualityTest, StatisticsCountOverrunDroppedEvents) {
    auto pool = make_shared<thread_pool>();
    ASSERT_TRUE(pool->start(1));
    atomic<bool> blocker_entered{false};
    atomic<bool> release_blocker{false};
    pool->submit_task([&] {
        blocker_entered.store(true);
        while (!release_blocker.load()) {
            this_thread::yield();
        }
    });
    while (!blocker_entered.load()) {
        this_thread::yield();
    }

    auto log = make_shared<logger>("quality.stats.overrun");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    log->enable_async(pool, 1, overflow_policy::overrun_oldest);
    log->log(log_level::INFO, "oldest", source_location{"test.cpp", "test", 1});
    log->log(log_level::INFO, "newest", source_location{"test.cpp", "test", 1});
    const auto stats = log->statistics();
    EXPECT_EQ(stats.accepted_events, 2u);
    EXPECT_EQ(stats.dropped_events, 1u);
    release_blocker.store(true);
    log->disable_async();
    ASSERT_EQ(sink->events.size(), 1u);
    EXPECT_EQ(sink->events[0].message, "newest");
    pool->stop();
}

TEST(LoggerRegistryTest, ShutdownFlushesAndDisablesAsync) {
    auto& registry = logger_registry::instance();
    auto log = registry.get_logger("quality.shutdown");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    log->enable_async(nullptr, 64, overflow_policy::block);
    log->log(log_level::INFO, "pending", source_location{"test.cpp", "test", 1});
    registry.shutdown();
    EXPECT_FALSE(log->is_async());
    ASSERT_EQ(sink->events.size(), 1u);
    EXPECT_EQ(sink->events[0].message, "pending");
    EXPECT_GE(sink->flush_count, 1u);
    log->clear_sinks();
}

TEST(LoggerQualityTest, ContextIsNullWhenNeverUsed) {
    auto log = make_shared<logger>("quality.context_never");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    log->log(log_level::INFO, "no context", source_location{"test.cpp", "test", 1});
    ASSERT_EQ(sink->events.size(), 1u);
    EXPECT_EQ(sink->events[0].context, nullptr);
}

TEST(LoggerQualityTest, MdcWorksWithoutLoggerContext) {
    auto log = make_shared<logger>("quality.mdc_only");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    mdc::put("trace", "mdc-only");
    log->log(log_level::INFO, "with mdc", source_location{"test.cpp", "test", 1});
    mdc::clear();
    ASSERT_EQ(sink->events.size(), 1u);
    ASSERT_NE(sink->events[0].context, nullptr);
    EXPECT_EQ(sink->events[0].context->at("trace"), "mdc-only");
}

TEST(LoggerQualityTest, ForkSafeSinkFastPathDeliversEvents) {
    class fast_sink final : public log_sink {
    public:
        vector<log_event> events;

        void log(const log_event& event) override { events.push_back(event); }

        void flush() override {}

        NEFORCE_NODISCARD bool is_thread_safe() const noexcept override { return true; }

        NEFORCE_NODISCARD bool is_fork_safe() const noexcept override { return true; }
    };

    auto log = make_shared<logger>("quality.fast_path");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<fast_sink>();
    log->add_sink(sink);
    log->log(log_level::INFO, "fast path", source_location{"test.cpp", "test", 1});
    ASSERT_EQ(sink->events.size(), 1u);
    EXPECT_EQ(sink->events[0].message, "fast path");
    EXPECT_EQ(log->statistics().accepted_events, 1u);
}

TEST(LoggerQualityTest, LogFormattedReusesBufferWithoutCorruption) {
    auto log = make_shared<logger>("quality.log_formatted");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    const source_location loc{"test.cpp", "test", 1};
    log->log_formatted(log_level::INFO, "first {} {}", loc, 12345, "payload value");
    log->log_formatted(log_level::INFO, "second {}", loc, 42);
    ASSERT_EQ(sink->events.size(), 2u);
    EXPECT_EQ(sink->events[0].message, "first 12345 payload value");
    EXPECT_EQ(sink->events[1].message, "second 42");
}

TEST(LoggerQualityTest, FastSinkFallsBackForContextFilterAndAsync) {
    class fast_sink final : public log_sink {
    public:
        vector<string> messages;

        void log(const log_event& event) override { messages.push_back(event.message); }

        void flush() override {}

        NEFORCE_NODISCARD bool is_thread_safe() const noexcept override { return true; }

        NEFORCE_NODISCARD bool is_fork_safe() const noexcept override { return true; }
    };

    auto log = make_shared<logger>("quality.fast_config");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<fast_sink>();
    log->add_sink(sink);
    const source_location loc{"test.cpp", "test", 1};

    log->add_context("k", "v");
    log->log(log_level::INFO, "ctx", loc);
    ASSERT_EQ(sink->messages.size(), 1u);
    EXPECT_EQ(sink->messages[0], "ctx");

    log->clear_context();
    log->set_filter([](const log_event& event) { return event.message != "drop"; });
    log->log(log_level::INFO, "drop", loc);
    log->log(log_level::INFO, "keep", loc);
    ASSERT_EQ(sink->messages.size(), 2u);
    EXPECT_EQ(sink->messages[1], "keep");

    log->set_filter({});
    log->enable_async(nullptr, 16, overflow_policy::block);
    log->log(log_level::INFO, "async", loc);
    log->disable_async();
    ASSERT_EQ(sink->messages.size(), 3u);
    EXPECT_EQ(sink->messages[2], "async");
}

TEST(LoggerQualityTest, LogsConstCharMessageAndNull) {
    auto log = make_shared<logger>("quality.const_char");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);
    const source_location loc{"test.cpp", "test", 1};
    const char* text = "const char message";
    log->log(log_level::INFO, text, loc);
    log->log(log_level::INFO, nullptr, loc);
    ASSERT_EQ(sink->events.size(), 2u);
    EXPECT_EQ(sink->events[0].message, "const char message");
    EXPECT_EQ(sink->events[1].message, "");
}

TEST(LoggerQualityTest, StatisticsExactAcrossManyThreads) {
    class counting_fast_sink final : public log_sink {
    public:
        atomic<uint64_t> count{0};

        void log(const log_event&) override { count.fetch_add(1, memory_order_relaxed); }

        void flush() override {}

        NEFORCE_NODISCARD bool is_thread_safe() const noexcept override { return true; }

        NEFORCE_NODISCARD bool is_fork_safe() const noexcept override { return true; }
    };

    auto log = make_shared<logger>("quality.stats_threads");
    log->set_level(log_level::TRACE);
    auto sink = make_shared<counting_fast_sink>();
    log->add_sink(sink);
    vector<thread> workers;
    for (int t = 0; t < 20; ++t) {
        workers.emplace_back([&log] {
            for (int i = 0; i < 25; ++i) {
                log->log(log_level::INFO, "threaded", source_location{"test.cpp", "test", 1});
            }
        });
    }
    for (auto& worker: workers) {
        worker.join();
    }
    EXPECT_EQ(log->statistics().accepted_events, 500u);
    EXPECT_EQ(sink->count.load(), 500U);
}
