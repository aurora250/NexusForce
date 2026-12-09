#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/system/signal.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <Windows.h>
#else
#    include <unistd.h>
#    include <fcntl.h>
#endif
using namespace neforce;

class SignalManagerTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto& mgr = system_signal::instance();
        mgr.reset_force();
        mgr.unsubscribe(system_signal::event::custom_1);
        mgr.unsubscribe(system_signal::event::custom_2);
        mgr.unsubscribe(system_signal::event::timeout);
        mgr.unsubscribe(system_signal::signal::user1);
        mgr.unsubscribe(system_signal::signal::user2);
        mgr.set_force_exit_timeout(5000);
    }

    void TearDown() override {
        auto& mgr = system_signal::instance();
        mgr.reset_force();
        mgr.unsubscribe(system_signal::event::custom_1);
        mgr.unsubscribe(system_signal::event::custom_2);
        mgr.unsubscribe(system_signal::event::timeout);
        mgr.unsubscribe(system_signal::signal::user1);
        mgr.unsubscribe(system_signal::signal::user2);
    }
};

TEST_F(SignalManagerTest, Instance_ReturnsSameInstance) {
    EXPECT_EQ(&system_signal::instance(), &system_signal::instance());
}

TEST_F(SignalManagerTest, StartStopMonitoring_TransitionsRunningState) {
    auto& mgr = system_signal::instance();
    EXPECT_FALSE(mgr.is_running());
    mgr.start_monitoring();
    EXPECT_TRUE(mgr.is_running());
    mgr.start_monitoring();
    EXPECT_TRUE(mgr.is_running());
    mgr.stop_monitoring();
    EXPECT_FALSE(mgr.is_running());
    mgr.stop_monitoring();
    EXPECT_FALSE(mgr.is_running());
}

TEST_F(SignalManagerTest, SubscribeEvent_DispatchesNotification) {
    auto& mgr = system_signal::instance();
    atomic<bool> called{false};
    mgr.subscribe(system_signal::event::custom_1, [&called](system_signal::notification value, void*) -> bool {
        called = value.is_event() && value.event_value() == system_signal::event::custom_1;
        return true;
    });
    mgr.enqueue_event(system_signal::event::custom_1);
    mgr.start_monitoring();
    this_thread::sleep_for(150_ms);
    EXPECT_TRUE(called.load());
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, SubscribeSignal_DispatchesNotification) {
    auto& mgr = system_signal::instance();
    atomic<bool> called{false};
    mgr.subscribe(system_signal::signal::user1, [&called](system_signal::notification value, void*) -> bool {
        called = value.is_signal() && value.signal_value() == system_signal::signal::user1;
        return true;
    });
    mgr.enqueue_signal(system_signal::signal::user1);
    mgr.start_monitoring();
    this_thread::sleep_for(150_ms);
    EXPECT_TRUE(called.load());
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, Subscribe_NullHandler_ThrowsException) {
    auto& mgr = system_signal::instance();
    EXPECT_THROW(mgr.subscribe(system_signal::event::custom_1, nullptr), system_exception);
    EXPECT_THROW(mgr.subscribe(system_signal::signal::user1, nullptr), system_exception);
}

TEST_F(SignalManagerTest, SubscribeBatch_RegistersAll) {
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    auto handler = [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    };
    mgr.subscribe(vector<system_signal::event>{system_signal::event::custom_1, system_signal::event::custom_2},
                  handler);
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    mgr.enqueue_event(system_signal::event::custom_2);
    this_thread::sleep_for(150_ms);
    EXPECT_GE(count.load(), 2);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, Unsubscribe_HandlerNotCalled) {
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    auto handler = [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    };
    mgr.subscribe(system_signal::event::custom_1, handler);
    mgr.unsubscribe(system_signal::event::custom_1);
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    this_thread::sleep_for(100_ms);
    EXPECT_EQ(count.load(), 0);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, DispatchEvent_ContextIsDelivered) {
    auto& mgr = system_signal::instance();
    atomic<void*> received{nullptr};
    int value = 42;
    mgr.subscribe(system_signal::event::custom_1, [&received](system_signal::notification, void* context) -> bool {
        received.store(context, memory_order_release);
        return true;
    });
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1, &value);
    this_thread::sleep_for(150_ms);
    EXPECT_EQ(received.load(memory_order_acquire), &value);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, DispatchEvent_MultipleTimes_AllProcessed) {
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    mgr.subscribe(system_signal::event::custom_1, [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    });
    mgr.start_monitoring();
    for (int i = 0; i < 5; ++i) {
        mgr.enqueue_event(system_signal::event::custom_1);
    }
    this_thread::sleep_for(200_ms);
    EXPECT_EQ(count.load(), 5);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, HandlerReturnsFalse_DoesNotStopMonitoring) {
    auto& mgr = system_signal::instance();
    mgr.subscribe(system_signal::event::custom_1, [](system_signal::notification, void*) -> bool { return false; });
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    this_thread::sleep_for(100_ms);
    EXPECT_TRUE(mgr.is_running());
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, WaitForNotification_Event) {
    auto& mgr = system_signal::instance();
    mgr.stop_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    const auto value = mgr.wait_for_notification(100);
    ASSERT_TRUE(value.has_value());
    EXPECT_TRUE(value->is_event());
    EXPECT_EQ(value->event_value(), system_signal::event::custom_1);
}

TEST_F(SignalManagerTest, WaitForNotification_Signal) {
    auto& mgr = system_signal::instance();
    mgr.stop_monitoring();
    mgr.enqueue_signal(system_signal::signal::user1);
    const auto value = mgr.wait_for_notification(100);
    ASSERT_TRUE(value.has_value());
    EXPECT_TRUE(value->is_signal());
    EXPECT_EQ(value->signal_value(), system_signal::signal::user1);
}

TEST_F(SignalManagerTest, WaitForNotification_TimeoutReturnsNone) {
    auto& mgr = system_signal::instance();
    mgr.stop_monitoring();
    EXPECT_FALSE(mgr.wait_for_notification(0).has_value());
}

TEST_F(SignalManagerTest, ChainExistingHandler_IsCalled) {
#ifndef NEFORCE_PLATFORM_WINDOWS
    static volatile sig_atomic_t chained = 0;
    chained = 0;
    struct ::sigaction previous{};
    struct ::sigaction action{};
    action.sa_handler = [](int) { chained = 1; };
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    ASSERT_EQ(::sigaction(SIGUSR1, &action, &previous), 0);
    system_signal::set_chain_existing_handlers(true);
    auto& mgr = system_signal::instance();
    mgr.subscribe(system_signal::signal::user1, [](system_signal::notification, void*) -> bool { return true; });
    mgr.start_monitoring();
    ::raise(SIGUSR1);
    this_thread::sleep_for(120_ms);
    EXPECT_EQ(chained, 1);
    mgr.unsubscribe(system_signal::signal::user1);
    mgr.stop_monitoring();
    ::sigaction(SIGUSR1, &previous, nullptr);
#endif
}

TEST_F(SignalManagerTest, CanSend_MatchesPlatformCapability) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(system_signal::can_send(system_signal::signal::terminate));
    EXPECT_TRUE(system_signal::can_send(system_signal::signal::kill));
    EXPECT_FALSE(system_signal::can_send(system_signal::signal::user1));
#else
    EXPECT_TRUE(system_signal::can_send(system_signal::signal::terminate));
    EXPECT_TRUE(system_signal::can_send(system_signal::signal::user1));
#endif
}

TEST_F(SignalManagerTest, Notification_Name_ReflectsKind) {
    EXPECT_EQ(system_signal::notification_name(
                      system_signal::notification::from_signal(system_signal::signal::terminate)),
              "TERM");
    EXPECT_EQ(system_signal::notification_name(system_signal::notification::from_event(system_signal::event::custom_1)),
              "CUSTOM1");
}

TEST_F(SignalManagerTest, NotificationFromNative_RoundTrip) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const auto value = system_signal::notification_from_native(CTRL_C_EVENT);
    ASSERT_TRUE(value.has_value());
    ASSERT_TRUE(value->is_signal());
    EXPECT_EQ(value->signal_value(), system_signal::signal::interrupt);
    EXPECT_EQ(system_signal::notification_to_native(*value), CTRL_C_EVENT);
#else
    const auto value = system_signal::notification_from_native(SIGINT);
    ASSERT_TRUE(value.has_value());
    ASSERT_TRUE(value->is_signal());
    EXPECT_EQ(value->signal_value(), system_signal::signal::interrupt);
    EXPECT_EQ(system_signal::notification_to_native(*value), SIGINT);
#endif
}

TEST_F(SignalManagerTest, NotificationFromNative_Unknown_ReturnsNone) {
    EXPECT_FALSE(system_signal::notification_from_native(999999).has_value());
}

TEST_F(SignalManagerTest, IsNativeNotification_ClassifiesKinds) {
    EXPECT_TRUE(system_signal::is_native_notification(
            system_signal::notification::from_signal(system_signal::signal::terminate)));
    EXPECT_FALSE(system_signal::is_native_notification(
            system_signal::notification::from_event(system_signal::event::custom_1)));
}

TEST_F(SignalManagerTest, BlockUnblockSignals_ReturnsResult) {
    auto& mgr = system_signal::instance();
    const vector<system_signal::signal> signals = {system_signal::signal::user1, system_signal::signal::user2};
    EXPECT_TRUE(mgr.block_signals(signals));
    EXPECT_TRUE(mgr.unblock_signals(signals));
    EXPECT_TRUE(mgr.block_signals({}));
    EXPECT_TRUE(mgr.unblock_signals({}));
}

TEST_F(SignalManagerTest, SignalGuard_StartsAndStopsMonitoring) {
    {
        signal_guard guard;
        EXPECT_TRUE(system_signal::instance().is_running());
    }
    EXPECT_FALSE(system_signal::instance().is_running());
}

TEST_F(SignalManagerTest, SignalGuard_Nested_HandlesCorrectly) {
    auto& mgr = system_signal::instance();
    {
        signal_guard outer;
        EXPECT_TRUE(mgr.is_running());
        {
            signal_guard inner;
            EXPECT_TRUE(mgr.is_running());
        }
        EXPECT_TRUE(mgr.is_running());
    }
    EXPECT_FALSE(mgr.is_running());
}

TEST_F(SignalManagerTest, TypeTraits_AreNotCopyableOrMovable) {
    EXPECT_FALSE(is_copy_constructible<system_signal>::value);
    EXPECT_FALSE(is_copy_assignable<system_signal>::value);
    EXPECT_FALSE(is_move_constructible<system_signal>::value);
    EXPECT_FALSE(is_move_assignable<system_signal>::value);
}

TEST_F(SignalManagerTest, SignalAndEvent_AreDistinctDomains) {
    EXPECT_NE(static_cast<int>(system_signal::signal::terminate), static_cast<int>(system_signal::signal::kill));
    EXPECT_NE(static_cast<int>(system_signal::event::custom_1), static_cast<int>(system_signal::event::custom_2));
    EXPECT_NE(static_cast<int>(system_signal::event::timeout), static_cast<int>(system_signal::event::force_exit));
}

TEST_F(SignalManagerTest, LongRunningMonitoring_Success) {
    auto& mgr = system_signal::instance();
    mgr.start_monitoring();
    this_thread::sleep_for(200_ms);
    EXPECT_TRUE(mgr.is_running());
    mgr.stop_monitoring();
}
