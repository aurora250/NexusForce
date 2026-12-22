#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/logging/log_sink.hpp>
#include <NeForce/logging/log_event.hpp>
#include <NeForce/logging/logger.hpp>
#include <gtest/gtest.h>
#include <helper/logging.hpp>
using namespace test;
using namespace neforce;

TEST(LogLevelTest, ToStringAllValues) {
    EXPECT_EQ(to_string(log_level::TRACE), "TRACE");
    EXPECT_EQ(to_string(log_level::DEBUG), "DEBUG");
    EXPECT_EQ(to_string(log_level::INFO), "INFO");
    EXPECT_EQ(to_string(log_level::WARN), "WARN");
    EXPECT_EQ(to_string(log_level::ERROR), "ERROR");
    EXPECT_EQ(to_string(log_level::FATAL), "FATAL");
    EXPECT_EQ(to_string(log_level::OFF), "OFF");
}

TEST(MDCTest, PutAndGet) {
    mdc::put("trace_id", "abc123");
    EXPECT_EQ(mdc::get("trace_id"), "abc123");
    mdc::clear();
}

TEST(MDCTest, Remove) {
    mdc::put("key", "value");
    mdc::remove("key");
    EXPECT_EQ(mdc::get("key"), "");
    mdc::clear();
}

TEST(MDCTest, Empty) {
    mdc::clear();
    EXPECT_TRUE(mdc::empty());
    mdc::put("x", "y");
    EXPECT_FALSE(mdc::empty());
    mdc::clear();
}

TEST(MDCTest, Snapshot) {
    mdc::clear();
    mdc::put("a", "1");
    mdc::put("b", "2");
    auto snap = mdc::snapshot();
    EXPECT_EQ(snap["a"], "1");
    EXPECT_EQ(snap["b"], "2");
    mdc::clear();
}

TEST(MDCTest, OverwriteRemoveMissingAndSnapshotIsolation) {
    mdc::clear();
    mdc::put("key", "first");
    mdc::put("key", "second");
    EXPECT_EQ(mdc::get("key"), "second");
    auto snapshot = mdc::snapshot();
    mdc::put("key", "third");
    EXPECT_EQ(snapshot["key"], "second");
    EXPECT_EQ(mdc::get("key"), "third");
    mdc::remove("missing");
    EXPECT_EQ(mdc::get("missing"), "");
    mdc::clear();
    EXPECT_TRUE(mdc::empty());
}

class OverflowPolicyTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto log = root();
        log->disable_async();
        log->set_level(log_level::TRACE);
        log->clear_context();
        log->set_filter({});
        log->set_auto_flush(0);
        log->clear_sinks();
    }

    void TearDown() override {
        auto log = root();
        log->disable_async();
        log->set_level(log_level::TRACE);
        log->clear_context();
        log->set_filter({});
        log->set_auto_flush(0);
        log->clear_sinks();
    }
};

TEST_F(OverflowPolicyTest, DiscardPolicy) {
    auto log = root();
    log->enable_async(nullptr, 4, overflow_policy::discard);

    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);

    for (int i = 0; i < 100; ++i) {
        NEFORCE_LOG_INFO("overflow test " + to_string(i));
    }
    log->flush();
    EXPECT_FALSE(sink->events.empty());
    log->disable_async();
}

TEST_F(OverflowPolicyTest, OverrunOldestPolicy) {
    auto log = root();
    log->enable_async(nullptr, 4, overflow_policy::overrun_oldest);

    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);

    for (int i = 0; i < 100; ++i) {
        NEFORCE_LOG_INFO("overrun test " + to_string(i));
    }
    log->flush();
    EXPECT_FALSE(sink->events.empty());
    log->disable_async();
}

TEST_F(OverflowPolicyTest, DiscardPolicyRepeatedCycle) {
    auto log = root();
    for (int cycle = 0; cycle < 100; ++cycle) {
        auto sink = make_shared<mock_sink>();
        log->add_sink(sink);
        log->enable_async(nullptr, 4, overflow_policy::discard);
        for (int i = 0; i < 50; ++i) {
            NEFORCE_LOG_INFO("cycle test " + to_string(i));
        }
        log->flush();
        log->disable_async();
        EXPECT_FALSE(sink->events.empty());
        log->clear_sinks();
    }
}

TEST_F(OverflowPolicyTest, DisableDeliversQueuedEventsInOrder) {
    auto log = root();
    log->enable_async(nullptr, 256, overflow_policy::block);

    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);

    for (int i = 0; i < 100; ++i) {
        NEFORCE_LOG_INFO("queued " + to_string(i));
    }
    log->disable_async();

    ASSERT_EQ(sink->events.size(), 100u);
    for (size_t i = 0; i < sink->events.size(); ++i) {
        EXPECT_EQ(sink->events[i].message, "queued " + to_string(i));
    }
}

TEST_F(OverflowPolicyTest, FlushDeliversQueuedEventsInOrder) {
    auto log = root();
    log->enable_async(nullptr, 1024, overflow_policy::block);

    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);

    for (int i = 0; i < 200; ++i) {
        NEFORCE_LOG_INFO("flushed " + to_string(i));
        if (i % 20 == 0) {
            log->flush();
        }
    }
    log->flush();

    ASSERT_EQ(sink->events.size(), 200u);
    for (size_t i = 0; i < sink->events.size(); ++i) {
        EXPECT_EQ(sink->events[i].message, "flushed " + to_string(i));
    }
    log->disable_async();
}

TEST_F(OverflowPolicyTest, ReenableAfterDisable) {
    auto log = root();
    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);

    log->enable_async(nullptr, 8, overflow_policy::discard);
    NEFORCE_LOG_INFO("first pass");
    log->disable_async();

    log->enable_async(nullptr, 8, overflow_policy::discard);
    NEFORCE_LOG_INFO("second pass");
    log->disable_async();

    ASSERT_EQ(sink->events.size(), 2u);
    EXPECT_EQ(sink->events[0].message, "first pass");
    EXPECT_EQ(sink->events[1].message, "second pass");
}

TEST_F(OverflowPolicyTest, ExternalPoolStaysRunning) {
    auto pool = make_shared<thread_pool>();
    ASSERT_TRUE(pool->start(1));

    auto log = root();
    log->enable_async(pool, 64, overflow_policy::block);

    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);

    NEFORCE_LOG_INFO("external pool");
    log->flush();
    log->disable_async();

    EXPECT_TRUE(pool->running());
    EXPECT_FALSE(sink->events.empty());
    EXPECT_FALSE(log->is_async());
    pool->stop();
}

TEST_F(OverflowPolicyTest, AutoFlushIntervalTriggersSinkFlush) {
    auto log = root();
    log->enable_async(nullptr, 64, overflow_policy::block);

    auto sink = make_shared<mock_sink>();
    log->add_sink(sink);

    log->set_auto_flush(1);
    NEFORCE_LOG_INFO("auto flush one");
    this_thread::sleep_for(5_ms);
    NEFORCE_LOG_INFO("auto flush two");

    log->set_auto_flush(0);
    log->flush();

    EXPECT_GE(sink->flush_count, 1u);
    EXPECT_FALSE(sink->events.empty());
    log->disable_async();
}

TEST(LogEventTest, DefaultConstructionInitializesLevel) {
    log_event ev;
    EXPECT_EQ(ev.level, log_level::INFO);
    EXPECT_EQ(ev.context, nullptr);
    EXPECT_TRUE(ev.message.empty());
    EXPECT_EQ(ev.loc.line(), 0u);
}
