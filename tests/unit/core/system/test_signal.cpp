#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/system/daemon.hpp>
#include <NeForce/core/system/signal.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <Windows.h>
#else
#    include <cstdlib>
#    include <signal.h>
#    include <unistd.h>
#    include <fcntl.h>
#    include <sys/wait.h>
#endif
using namespace neforce;

class SignalManagerTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto& mgr = system_signal::instance();
        mgr.reset_force();
        mgr.unsubscribe(system_signal::event::ctrl_break);
        mgr.unsubscribe(system_signal::event::close);
        mgr.unsubscribe(system_signal::event::logoff);
        mgr.unsubscribe(system_signal::event::shutdown);
        mgr.unsubscribe(system_signal::event::custom_1);
        mgr.unsubscribe(system_signal::event::custom_2);
        mgr.unsubscribe(system_signal::event::timeout);
        mgr.unsubscribe(system_signal::event::force_exit);
        mgr.unsubscribe(system_signal::signal::terminate);
        mgr.unsubscribe(system_signal::signal::interrupt);
        mgr.unsubscribe(system_signal::signal::hangup);
        mgr.unsubscribe(system_signal::signal::user1);
        mgr.unsubscribe(system_signal::signal::user2);
        mgr.unsubscribe(system_signal::signal::kill);
        mgr.unsubscribe(system_signal::signal::stop);
        mgr.unsubscribe(system_signal::signal::alarm);
        mgr.unsubscribe(system_signal::signal::quit);
        mgr.unsubscribe(system_signal::signal::window_change);
        while (mgr.wait_for_notification(0).has_value()) {
        }
        mgr.set_force_exit_timeout(5000);
    }

    void TearDown() override {
        auto& mgr = system_signal::instance();
        mgr.reset_force();
        mgr.unsubscribe(system_signal::event::ctrl_break);
        mgr.unsubscribe(system_signal::event::close);
        mgr.unsubscribe(system_signal::event::logoff);
        mgr.unsubscribe(system_signal::event::shutdown);
        mgr.unsubscribe(system_signal::event::custom_1);
        mgr.unsubscribe(system_signal::event::custom_2);
        mgr.unsubscribe(system_signal::event::timeout);
        mgr.unsubscribe(system_signal::event::force_exit);
        mgr.unsubscribe(system_signal::signal::terminate);
        mgr.unsubscribe(system_signal::signal::interrupt);
        mgr.unsubscribe(system_signal::signal::hangup);
        mgr.unsubscribe(system_signal::signal::user1);
        mgr.unsubscribe(system_signal::signal::user2);
        mgr.unsubscribe(system_signal::signal::kill);
        mgr.unsubscribe(system_signal::signal::stop);
        mgr.unsubscribe(system_signal::signal::alarm);
        mgr.unsubscribe(system_signal::signal::quit);
        mgr.unsubscribe(system_signal::signal::window_change);
        while (mgr.wait_for_notification(0).has_value()) {
        }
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

TEST_F(SignalManagerTest, StaticMappingCoversEverySignalAndUnknownValues) {
    const vector<system_signal::signal> signals = {system_signal::signal::terminate,
                                                   system_signal::signal::kill,
                                                   system_signal::signal::interrupt,
                                                   system_signal::signal::quit,
                                                   system_signal::signal::hangup,
                                                   system_signal::signal::stop,
                                                   system_signal::signal::resume,
                                                   system_signal::signal::user1,
                                                   system_signal::signal::user2,
                                                   system_signal::signal::abort,
                                                   system_signal::signal::illegal_instr,
                                                   system_signal::signal::floating_point,
                                                   system_signal::signal::segment_fault,
                                                   system_signal::signal::bus_error,
                                                   system_signal::signal::pipe_broken,
                                                   system_signal::signal::alarm,
                                                   system_signal::signal::trap,
                                                   system_signal::signal::child,
                                                   system_signal::signal::terminal_stop,
                                                   system_signal::signal::terminal_input,
                                                   system_signal::signal::terminal_output,
                                                   system_signal::signal::urgent,
                                                   system_signal::signal::cpu_limit,
                                                   system_signal::signal::file_limit,
                                                   system_signal::signal::virtual_alarm,
                                                   system_signal::signal::profiling,
                                                   system_signal::signal::window_change,
                                                   system_signal::signal::io,
                                                   system_signal::signal::power,
                                                   system_signal::signal::bad_syscall};
    for (const auto sig: signals) {
        const string_view name = system_signal::signal_name(sig);
        EXPECT_FALSE(name.empty());
        EXPECT_NE(name, "UNKNOWN");
        const int number = system_signal::signal_number(sig);
        EXPECT_EQ(system_signal::can_send(sig), number > 0);
        if (number > 0) {
            const auto round_trip = system_signal::signal_from_number(number);
            ASSERT_TRUE(round_trip.has_value());
            EXPECT_EQ(*round_trip, sig);
            const auto native = system_signal::notification::from_signal(sig);
            EXPECT_TRUE(system_signal::is_native_notification(native));
            EXPECT_EQ(system_signal::notification_to_native(native), number);
            const auto from_native = system_signal::notification_from_native(number);
            ASSERT_TRUE(from_native.has_value());
            EXPECT_TRUE(from_native->is_signal());
            EXPECT_EQ(from_native->signal_value(), sig);
        }
    }
    EXPECT_EQ(system_signal::signal_name(static_cast<system_signal::signal>(9999)), "UNKNOWN");
    EXPECT_EQ(system_signal::signal_number(static_cast<system_signal::signal>(9999)), 0);
    EXPECT_FALSE(system_signal::signal_from_number(-1).has_value());
    EXPECT_FALSE(system_signal::signal_from_number(9999).has_value());
    EXPECT_FALSE(system_signal::notification_from_native(9999).has_value());
    EXPECT_FALSE(system_signal::can_send(static_cast<system_signal::signal>(9999)));
}

TEST_F(SignalManagerTest, StaticMappingCoversEveryEventAndNotificationAccessors) {
    const vector<system_signal::event> events = {system_signal::event::ctrl_break, system_signal::event::close,
                                                 system_signal::event::logoff,     system_signal::event::shutdown,
                                                 system_signal::event::timeout,    system_signal::event::custom_1,
                                                 system_signal::event::custom_2,   system_signal::event::force_exit};
    const vector<string_view> names = {"BREAK",   "CLOSE",   "LOGOFF",  "SHUTDOWN",
                                       "TIMEOUT", "CUSTOM1", "CUSTOM2", "FORCE"};
    for (size_t i = 0; i < events.size(); ++i) {
        EXPECT_EQ(system_signal::event_name(events[i]), names[i]);
        const auto value = system_signal::notification::from_event(events[i]);
        EXPECT_TRUE(value.is_event());
        EXPECT_FALSE(value.is_signal());
        EXPECT_EQ(value.event_value(), events[i]);
        EXPECT_EQ(system_signal::notification_name(value), names[i]);
#ifdef NEFORCE_PLATFORM_WINDOWS
        if (events[i] == system_signal::event::ctrl_break || events[i] == system_signal::event::close ||
            events[i] == system_signal::event::logoff || events[i] == system_signal::event::shutdown) {
            EXPECT_GT(system_signal::notification_to_native(value), 0);
        } else {
            EXPECT_EQ(system_signal::notification_to_native(value), -1);
        }
#else
        EXPECT_EQ(system_signal::notification_to_native(value), -1);
        EXPECT_FALSE(system_signal::is_native_notification(value));
#endif
    }
    EXPECT_EQ(system_signal::event_name(static_cast<system_signal::event>(12345)), "UNKNOWN");
    const system_signal::notification default_value;
    EXPECT_TRUE(default_value.is_signal());
    EXPECT_EQ(default_value.signal_value(), system_signal::signal::terminate);
    EXPECT_EQ(default_value, system_signal::notification::from_signal(system_signal::signal::terminate));
    EXPECT_NE(default_value, system_signal::notification::from_signal(system_signal::signal::interrupt));
    EXPECT_NE(system_signal::notification::from_signal(system_signal::signal::user2),
              system_signal::notification::from_event(system_signal::event::custom_1));
}

TEST_F(SignalManagerTest, SendAndChainHelpersValidateInputs) {
    EXPECT_FALSE(system_signal::send_to_process(-1, system_signal::signal::terminate));
    EXPECT_FALSE(system_signal::send_to_process(0, system_signal::signal::terminate));
    EXPECT_FALSE(system_signal::send_to_process(123, static_cast<system_signal::signal>(9999)));
    EXPECT_FALSE(system_signal::send_native(-1, 1));
    EXPECT_FALSE(system_signal::send_native(1, 0));
    EXPECT_FALSE(system_signal::send_native(1, -5));

    const bool original = system_signal::chain_existing_handlers();
    system_signal::set_chain_existing_handlers(false);
    EXPECT_FALSE(system_signal::chain_existing_handlers());
    system_signal::set_chain_existing_handlers(true);
    EXPECT_TRUE(system_signal::chain_existing_handlers());
    system_signal::set_chain_existing_handlers(original);
    EXPECT_EQ(system_signal::chain_existing_handlers(), original);
}

TEST_F(SignalManagerTest, BlockAndUnblockSignalsIgnoreInvalidNumbers) {
    auto& mgr = system_signal::instance();
    const vector<system_signal::signal> mixed = {static_cast<system_signal::signal>(-1), system_signal::signal::user1,
                                                 static_cast<system_signal::signal>(9999)};
    EXPECT_TRUE(mgr.block_signals(mixed));
    EXPECT_TRUE(mgr.unblock_signals(mixed));
}

TEST_F(SignalManagerTest, BatchSubscribeSignals_DispatchesAllAndRejectsNull) {
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    auto handler = [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    };
    mgr.subscribe(vector<system_signal::signal>{system_signal::signal::user1, system_signal::signal::user2}, handler);
    mgr.subscribe(system_signal::signal::user1, handler);
    const system_signal::notification_handler empty;
    EXPECT_THROW(mgr.subscribe(vector<system_signal::signal>{system_signal::signal::user1}, empty), system_exception);
    EXPECT_THROW(mgr.subscribe(vector<system_signal::event>{system_signal::event::custom_1}, empty), system_exception);
    mgr.start_monitoring();
    mgr.enqueue_signal(system_signal::signal::user1);
    mgr.enqueue_signal(system_signal::signal::user2);
    for (int i = 0; i < 100 && count.load() < 2; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_EQ(count.load(), 2);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, TimeoutEvent_HandlerInvokedWhenMonitoringIdle) {
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    mgr.subscribe(system_signal::event::timeout, [&count](system_signal::notification value, void*) -> bool {
        if (value.is_event() && value.event_value() == system_signal::event::timeout) {
            ++count;
        }
        return true;
    });
    mgr.start_monitoring();
    for (int i = 0; i < 100 && count.load() == 0; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_GT(count.load(), 0);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, SignalGuard_BlocksStopWhileActive) {
    auto& mgr = system_signal::instance();
    {
        signal_guard guard;
        EXPECT_TRUE(mgr.is_running());
        mgr.stop_monitoring();
        EXPECT_TRUE(mgr.is_running());
    }
    EXPECT_FALSE(mgr.is_running());
}

TEST_F(SignalManagerTest, SelectTimeout_KeepsSignalThreadAlive) {
    auto& mgr = system_signal::instance();
    mgr.start_monitoring();
    this_thread::sleep_for(milliseconds(200));
    ASSERT_TRUE(mgr.is_running());
    atomic<int> count{0};
    mgr.subscribe(system_signal::event::custom_1, [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    });
    mgr.enqueue_event(system_signal::event::custom_1);
    for (int i = 0; i < 100 && count.load() == 0; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_EQ(count.load(), 1);
    EXPECT_TRUE(mgr.is_running());
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, WaitForNotificationZero_ReturnsWhileRunning) {
    auto& mgr = system_signal::instance();
    mgr.start_monitoring();
    atomic<bool> returned{false};
    thread waiter([&mgr, &returned] {
        const auto value = mgr.wait_for_notification(0);
        returned.store(!value.has_value());
    });
    for (int i = 0; i < 50 && !returned.load(); ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    const bool finished = returned.load();
    mgr.stop_monitoring();
    waiter.join();
    EXPECT_TRUE(finished);
}

TEST_F(SignalManagerTest, WaitForNotification_InfiniteTimeoutWithStoppedManager) {
    auto& mgr = system_signal::instance();
    mgr.stop_monitoring();
    EXPECT_FALSE(mgr.wait_for_notification(-1).has_value());
    mgr.enqueue_event(system_signal::event::custom_1);
    const auto value = mgr.wait_for_notification(-1);
    ASSERT_TRUE(value.has_value());
    EXPECT_TRUE(value->is_event());
    EXPECT_EQ(value->event_value(), system_signal::event::custom_1);
}

TEST_F(SignalManagerTest, InvalidSignalNotification_IsNotNative) {
    const auto value = system_signal::notification::from_signal(static_cast<system_signal::signal>(9999));
    EXPECT_FALSE(system_signal::is_native_notification(value));
    EXPECT_EQ(system_signal::notification_to_native(value), 0);
}

TEST_F(SignalManagerTest, UnhandledNotifications_OnlyTerminationStopsMonitoring) {
    auto& mgr = system_signal::instance();
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::timeout);
    mgr.enqueue_event(system_signal::event::custom_1);
    mgr.enqueue_event(system_signal::event::custom_2);
    mgr.enqueue_signal(system_signal::signal::alarm);
    mgr.enqueue_signal(system_signal::signal::user1);
    mgr.enqueue_signal(system_signal::signal::user2);
    mgr.enqueue_signal(system_signal::signal::pipe_broken);
    mgr.enqueue_signal(system_signal::signal::quit);
    this_thread::sleep_for(milliseconds(200));
    EXPECT_TRUE(mgr.is_running());
    mgr.enqueue_event(system_signal::event::close);
    for (int i = 0; i < 100 && mgr.is_running(); ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_FALSE(mgr.is_running());
}

TEST_F(SignalManagerTest, TerminateSignal_StopsAndRestartReusesThreads) {
    auto& mgr = system_signal::instance();
    mgr.start_monitoring();
    mgr.enqueue_signal(system_signal::signal::terminate);
    for (int i = 0; i < 100 && mgr.is_running(); ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    ASSERT_FALSE(mgr.is_running());
    mgr.start_monitoring();
    EXPECT_TRUE(mgr.is_running());
    mgr.enqueue_signal(system_signal::signal::terminate);
    for (int i = 0; i < 100 && mgr.is_running(); ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_FALSE(mgr.is_running());
    mgr.stop_monitoring();
    EXPECT_FALSE(mgr.is_running());
}

TEST_F(SignalManagerTest, ResetForce_ClearsKnownEventsButKeepsOthers) {
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    auto handler = [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    };
    mgr.subscribe(system_signal::event::close, handler);
    mgr.subscribe(system_signal::event::shutdown, handler);
    mgr.subscribe(system_signal::event::custom_1, handler);
    mgr.subscribe(system_signal::event::custom_2, handler);
    mgr.subscribe(system_signal::event::force_exit, handler);
    mgr.reset_force();
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    mgr.enqueue_event(system_signal::event::custom_2);
    mgr.enqueue_event(system_signal::event::close);
    mgr.enqueue_event(system_signal::event::shutdown);
    for (int i = 0; i < 100 && count.load() < 2; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    this_thread::sleep_for(milliseconds(100));
    EXPECT_EQ(count.load(), 2);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, TimeoutMonitor_PurgesStalePendingNotifications) {
    auto& mgr = system_signal::instance();
    mgr.set_force_exit_timeout(1);
    atomic<bool> blocked{false};
    atomic<int> stale_calls{0};
    mgr.subscribe(system_signal::event::custom_1, [&blocked](system_signal::notification, void*) -> bool {
        blocked.store(true);
        this_thread::sleep_for(milliseconds(450));
        return true;
    });
    mgr.subscribe(system_signal::event::custom_2, [&stale_calls](system_signal::notification, void*) -> bool {
        ++stale_calls;
        return true;
    });
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    for (int i = 0; i < 100 && !blocked.load(); ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    ASSERT_TRUE(blocked.load());
    for (int i = 0; i < 5; ++i) {
        mgr.enqueue_event(system_signal::event::custom_2);
    }
    this_thread::sleep_for(milliseconds(300));
    this_thread::sleep_for(milliseconds(300));
    EXPECT_EQ(stale_calls.load(), 0);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, SubscribeNonInstallableSignals_DoesNotInstallHandlers) {
    auto& mgr = system_signal::instance();
    auto handler = [](system_signal::notification, void*) -> bool { return true; };
    mgr.subscribe(system_signal::signal::kill, handler);
    mgr.subscribe(system_signal::signal::stop, handler);
    mgr.subscribe(static_cast<system_signal::signal>(9999), handler);
    mgr.unsubscribe(system_signal::signal::kill);
    mgr.unsubscribe(system_signal::signal::stop);
    mgr.unsubscribe(static_cast<system_signal::signal>(9999));
    EXPECT_FALSE(system_signal::instance().is_running());
}

TEST_F(SignalManagerTest, ForceExitEvent_HandlerReturningTrueStopsDispatchThread) {
    auto& mgr = system_signal::instance();
    atomic<bool> forced{false};
    atomic<int> custom_calls{0};
    mgr.subscribe(system_signal::event::force_exit, [&forced](system_signal::notification value, void*) -> bool {
        forced.store(value.is_event() && value.event_value() == system_signal::event::force_exit);
        return true;
    });
    mgr.subscribe(system_signal::event::custom_1, [&custom_calls](system_signal::notification, void*) -> bool {
        ++custom_calls;
        return true;
    });
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::force_exit);
    for (int i = 0; i < 100 && !forced.load(); ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_TRUE(forced.load());
    mgr.enqueue_event(system_signal::event::custom_1);
    this_thread::sleep_for(milliseconds(150));
    EXPECT_EQ(custom_calls.load(), 0);
    EXPECT_TRUE(mgr.is_running());
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, SignalHandlerReturningFalse_DoesNotTerminate) {
    auto& mgr = system_signal::instance();
    atomic<int> calls{0};
    mgr.subscribe(system_signal::signal::user2, [&calls](system_signal::notification, void*) -> bool {
        ++calls;
        return false;
    });
    mgr.start_monitoring();
    mgr.enqueue_signal(system_signal::signal::user2);
    for (int i = 0; i < 100 && calls.load() == 0; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_EQ(calls.load(), 1);
    EXPECT_TRUE(mgr.is_running());
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, UnknownEventNotification_IgnoredWithoutStopping) {
    auto& mgr = system_signal::instance();
    mgr.start_monitoring();
    mgr.enqueue_event(static_cast<system_signal::event>(12345));
    this_thread::sleep_for(milliseconds(150));
    EXPECT_TRUE(mgr.is_running());
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, TimeoutMonitor_KeepsFreshPendingNotifications) {
    auto& mgr = system_signal::instance();
    mgr.set_force_exit_timeout(60000);
    atomic<bool> blocked{false};
    atomic<int> fresh_calls{0};
    mgr.subscribe(system_signal::event::custom_1, [&blocked](system_signal::notification, void*) -> bool {
        blocked.store(true);
        this_thread::sleep_for(milliseconds(350));
        return true;
    });
    mgr.subscribe(system_signal::event::custom_2, [&fresh_calls](system_signal::notification, void*) -> bool {
        ++fresh_calls;
        return true;
    });
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    for (int i = 0; i < 100 && !blocked.load(); ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    ASSERT_TRUE(blocked.load());
    for (int i = 0; i < 5; ++i) {
        mgr.enqueue_event(system_signal::event::custom_2);
    }
    for (int i = 0; i < 200 && fresh_calls.load() < 5; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_EQ(fresh_calls.load(), 5);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, WaitForNotification_BlocksUntilMonitoringStops) {
    auto& mgr = system_signal::instance();
    mgr.start_monitoring();
    thread stopper([&mgr] {
        this_thread::sleep_for(milliseconds(200));
        mgr.stop_monitoring();
    });
    const auto value = mgr.wait_for_notification(-1);
    stopper.join();
    EXPECT_FALSE(value.has_value());
    EXPECT_FALSE(mgr.is_running());
}

TEST_F(SignalManagerTest, SignalGuard_ResetForceStopsMonitoring) {
    auto& mgr = system_signal::instance();
    {
        signal_guard guard;
        EXPECT_TRUE(mgr.is_running());
        mgr.reset_force();
        EXPECT_FALSE(mgr.is_running());
    }
    EXPECT_FALSE(mgr.is_running());
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(SignalManagerTest, SendNative_PosixBoundaries) {
    const int self = static_cast<int>(::getpid());
    EXPECT_FALSE(system_signal::send_native(self, 0));
    EXPECT_FALSE(system_signal::send_native(self, 9999));
    struct ::sigaction previous{};
    struct ::sigaction ignore{};
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);
    ignore.sa_flags = 0;
    ASSERT_EQ(::sigaction(SIGUSR1, &ignore, &previous), 0);
    EXPECT_TRUE(system_signal::send_native(self, SIGUSR1));
    EXPECT_TRUE(system_signal::send_to_process(self, system_signal::signal::user1));
    ::sigaction(SIGUSR1, &previous, nullptr);
}

TEST_F(SignalManagerTest, IgnoredPreviousSignal_DoesNotDispatchOrChain) {
    struct ::sigaction previous{};
    struct ::sigaction ignore{};
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);
    ignore.sa_flags = 0;
    ASSERT_EQ(::sigaction(SIGUSR2, &ignore, &previous), 0);
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    mgr.subscribe(system_signal::signal::user2, [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    });
    mgr.start_monitoring();
    ASSERT_EQ(::raise(SIGUSR2), 0);
    this_thread::sleep_for(milliseconds(150));
    EXPECT_EQ(count.load(), 0);
    mgr.unsubscribe(system_signal::signal::user2);
    mgr.stop_monitoring();
    ::sigaction(SIGUSR2, &previous, nullptr);
}

TEST_F(SignalManagerTest, ChainExistingHandlersDisabled_DispatchesWithoutPrevious) {
    static volatile sig_atomic_t previous_called = 0;
    previous_called = 0;
    struct ::sigaction previous{};
    struct ::sigaction action{};
    action.sa_handler = [](int) { previous_called = 1; };
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    ASSERT_EQ(::sigaction(SIGUSR1, &action, &previous), 0);
    const bool original_chain = system_signal::chain_existing_handlers();
    system_signal::set_chain_existing_handlers(false);
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    mgr.subscribe(system_signal::signal::user1, [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    });
    mgr.start_monitoring();
    ASSERT_EQ(::raise(SIGUSR1), 0);
    for (int i = 0; i < 100 && count.load() == 0; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_EQ(previous_called, 0);
    EXPECT_EQ(count.load(), 1);
    mgr.unsubscribe(system_signal::signal::user1);
    mgr.stop_monitoring();
    system_signal::set_chain_existing_handlers(original_chain);
    ::sigaction(SIGUSR1, &previous, nullptr);
}

TEST_F(SignalManagerTest, ChainExistingHandlers_SigInfoHandlerInvoked) {
    static volatile sig_atomic_t siginfo_called = 0;
    siginfo_called = 0;
    struct ::sigaction previous{};
    struct ::sigaction action{};
    action.sa_sigaction = [](int, ::siginfo_t*, void*) { siginfo_called = 1; };
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_SIGINFO | SA_RESTART;
    ASSERT_EQ(::sigaction(SIGUSR2, &action, &previous), 0);
    const bool original_chain = system_signal::chain_existing_handlers();
    system_signal::set_chain_existing_handlers(true);
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    mgr.subscribe(system_signal::signal::user2, [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    });
    mgr.start_monitoring();
    ASSERT_EQ(::raise(SIGUSR2), 0);
    for (int i = 0; i < 100 && count.load() == 0; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_EQ(siginfo_called, 1);
    EXPECT_EQ(count.load(), 1);
    mgr.unsubscribe(system_signal::signal::user2);
    mgr.stop_monitoring();
    system_signal::set_chain_existing_handlers(original_chain);
    ::sigaction(SIGUSR2, &previous, nullptr);
}

TEST_F(SignalManagerTest, SendNative_ClosesLowestDescriptor) {
    const int saved = ::fcntl(0, F_DUPFD, 10);
    ::close(0);
    struct ::sigaction previous{};
    struct ::sigaction ignore{};
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);
    ignore.sa_flags = 0;
    const int install_result = ::sigaction(SIGUSR1, &ignore, &previous);
    const int self = static_cast<int>(::getpid());
    const bool sent = install_result == 0 && system_signal::send_native(self, SIGUSR1);
    const bool descriptor_closed = ::fcntl(0, F_GETFD) == -1;
    ::close(0);
    if (saved >= 0) {
        ::dup2(saved, 0);
        ::close(saved);
    }
    if (install_result == 0) {
        ::sigaction(SIGUSR1, &previous, nullptr);
    }
    EXPECT_EQ(install_result, 0);
    EXPECT_TRUE(sent);
    EXPECT_TRUE(descriptor_closed);
}

TEST_F(SignalManagerTest, DefaultPreviousSignal_DispatchesWithoutChain) {
    struct ::sigaction previous{};
    struct ::sigaction action{};
    action.sa_handler = SIG_DFL;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    ASSERT_EQ(::sigaction(SIGUSR2, &action, &previous), 0);
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    mgr.subscribe(system_signal::signal::user2, [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    });
    mgr.start_monitoring();
    ASSERT_EQ(::raise(SIGUSR2), 0);
    for (int i = 0; i < 100 && count.load() == 0; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_EQ(count.load(), 1);
    mgr.unsubscribe(system_signal::signal::user2);
    mgr.stop_monitoring();
    ::sigaction(SIGUSR2, &previous, nullptr);
}

TEST_F(SignalManagerTest, SigInfoDefaultPrevious_DoesNotChainButDispatches) {
    struct ::sigaction previous{};
    struct ::sigaction action{};
    action.sa_handler = SIG_DFL;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_SIGINFO;
    if (::sigaction(SIGUSR2, &action, &previous) != 0) {
        GTEST_SKIP() << "SA_SIGINFO default action not supported";
    }
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    mgr.subscribe(system_signal::signal::user2, [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    });
    mgr.start_monitoring();
    ASSERT_EQ(::raise(SIGUSR2), 0);
    for (int i = 0; i < 100 && count.load() == 0; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_EQ(count.load(), 1);
    mgr.unsubscribe(system_signal::signal::user2);
    mgr.stop_monitoring();
    ::sigaction(SIGUSR2, &previous, nullptr);
}

TEST_F(SignalManagerTest, ProcessExitWithSubscription_RestoresHandlersCleanly) {
    const ::pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        auto& mgr = system_signal::instance();
        mgr.subscribe(system_signal::signal::user2, [](system_signal::notification, void*) -> bool { return true; });
        ::exit(0);
    }
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    EXPECT_TRUE(WIFEXITED(status));
    if (WIFEXITED(status)) {
        EXPECT_EQ(WEXITSTATUS(status), 0);
    }
}

TEST_F(SignalManagerTest, ResubscribeAfterUnsubscribe_ChainsPreviousAgain) {
    static volatile sig_atomic_t previous_called = 0;
    previous_called = 0;
    struct ::sigaction previous{};
    struct ::sigaction action{};
    action.sa_handler = [](int) { previous_called = previous_called + 1; };
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    ASSERT_EQ(::sigaction(SIGUSR1, &action, &previous), 0);
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    mgr.subscribe(system_signal::signal::user1, [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    });
    mgr.start_monitoring();
    ASSERT_EQ(::raise(SIGUSR1), 0);
    for (int i = 0; i < 100 && count.load() == 0; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    ASSERT_EQ(count.load(), 1);
    ASSERT_EQ(previous_called, 1);
    mgr.unsubscribe(system_signal::signal::user1);
    ASSERT_EQ(::raise(SIGUSR1), 0);
    EXPECT_EQ(previous_called, 2);
    EXPECT_EQ(count.load(), 1);
    mgr.subscribe(system_signal::signal::user1, [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    });
    ASSERT_EQ(::raise(SIGUSR1), 0);
    for (int i = 0; i < 100 && count.load() < 2; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_EQ(count.load(), 2);
    EXPECT_EQ(previous_called, 3);
    mgr.unsubscribe(system_signal::signal::user1);
    mgr.stop_monitoring();
    ::sigaction(SIGUSR1, &previous, nullptr);
}

TEST_F(SignalManagerTest, NestedOwnedSubscriptions_RestoreOuterHandler) {
    struct ::sigaction previous{};
    struct ::sigaction raw{};
    raw.sa_handler = [](int) {};
    sigemptyset(&raw.sa_mask);
    raw.sa_flags = SA_RESTART;
    ASSERT_EQ(::sigaction(SIGTERM, &raw, &previous), 0);
    auto& mgr = system_signal::instance();
    atomic<int> external_calls{0};
    mgr.subscribe(system_signal::signal::terminate, [&external_calls](system_signal::notification, void*) -> bool {
        external_calls.fetch_add(1);
        return true;
    });
    neforce::daemon outer;
    int outer_result = -1;
    thread outer_thread([&] { outer_result = outer.run(); });
    bool running = false;
    for (int i = 0; i < 300 && !running; ++i) {
        running = outer.state() == neforce::daemon::state::running;
        if (!running) {
            this_thread::sleep_for(milliseconds(10));
        }
    }
    if (running) {
        neforce::daemon inner;
        inner.on_start([&inner] { inner.request_shutdown(); });
        EXPECT_EQ(inner.run(), 0);
    }
    outer.request_shutdown();
    outer_thread.join();
    EXPECT_TRUE(running);
    EXPECT_EQ(outer_result, 0);
    struct ::sigaction current{};
    ASSERT_EQ(::sigaction(SIGTERM, nullptr, &current), 0);
    const bool active =
            current.sa_handler != SIG_DFL && current.sa_handler != SIG_IGN && (current.sa_flags & SA_SIGINFO) != 0;
    EXPECT_TRUE(active);
    if (active) {
        mgr.start_monitoring();
        EXPECT_EQ(::raise(SIGTERM), 0);
        for (int i = 0; i < 100 && external_calls.load() == 0; ++i) {
            this_thread::sleep_for(milliseconds(10));
        }
        mgr.stop_monitoring();
        EXPECT_EQ(external_calls.load(), 1);
    }
    mgr.unsubscribe(system_signal::signal::terminate);
    ::sigaction(SIGTERM, &previous, nullptr);
}

TEST_F(SignalManagerTest, UnsubscribeLastSignal_RestoresPreviousHandler) {
    static volatile sig_atomic_t previous_called = 0;
    previous_called = 0;
    struct ::sigaction previous{};
    struct ::sigaction action{};
    action.sa_handler = [](int) { previous_called = 1; };
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    ASSERT_EQ(::sigaction(SIGUSR1, &action, &previous), 0);
    auto& mgr = system_signal::instance();
    mgr.subscribe(system_signal::signal::user1, [](system_signal::notification, void*) -> bool { return true; });
    mgr.unsubscribe(system_signal::signal::user1);
    ASSERT_EQ(::raise(SIGUSR1), 0);
    EXPECT_EQ(previous_called, 1);
    ::sigaction(SIGUSR1, &previous, nullptr);
}
#endif
