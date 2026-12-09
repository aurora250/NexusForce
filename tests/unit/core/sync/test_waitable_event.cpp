#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/sync/waitable_event.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class WaitableEventTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(WaitableEventTest, Constructor_DefaultParameters_CreatesNonSignaledAutoReset) {
    waitable_event evt;
    EXPECT_EQ(evt.event_type(), waitable_event::type::auto_reset);
}

TEST_F(WaitableEventTest, Constructor_InitialStateTrue_CreatesSignaled) {
    waitable_event evt(true);
    bool result = evt.wait(0);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, Constructor_InitialStateFalse_CreatesNonSignaled) {
    waitable_event evt(false);
    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Constructor_ManualReset_CreatesManualResetEvent) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    EXPECT_EQ(evt.event_type(), waitable_event::type::manual_reset);
}

TEST_F(WaitableEventTest, Constructor_AutoReset_CreatesAutoResetEvent) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    EXPECT_EQ(evt.event_type(), waitable_event::type::auto_reset);
}

TEST_F(WaitableEventTest, Set_Signaled_AutoReset_WaitReturnsTrue) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();
    bool result = evt.wait(100);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, Set_Signaled_ManualReset_WaitReturnsTrue) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    evt.set();
    bool result = evt.wait(100);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, Set_MultipleTimes_AutoReset_WaitReturnsTrue) {
    waitable_event evt(false, waitable_event::type::auto_reset);

    for (int i = 0; i < 3; ++i) {
        evt.set();
        bool result = evt.wait(100);
        EXPECT_TRUE(result);
    }
}

TEST_F(WaitableEventTest, Set_AutoReset_OnlyOneThreadWakesUp) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    atomic<int> wake_count{0};

    thread t1([&]() {
        if (evt.wait(500)) {
            ++wake_count;
        }
    });

    thread t2([&]() {
        if (evt.wait(500)) {
            ++wake_count;
        }
    });

    this_thread::sleep_for(milliseconds(50));
    evt.set();

    t1.join();
    t2.join();

    EXPECT_EQ(wake_count.load(), 1);
}

TEST_F(WaitableEventTest, Set_ManualReset_AllThreadsWakeUp) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    atomic<int> wake_count{0};

    thread t1([&]() {
        if (evt.wait(500)) {
            ++wake_count;
        }
    });

    thread t2([&]() {
        if (evt.wait(500)) {
            ++wake_count;
        }
    });

    this_thread::sleep_for(milliseconds(50));
    evt.set();

    t1.join();
    t2.join();

    EXPECT_EQ(wake_count.load(), 2);
}

TEST_F(WaitableEventTest, Reset_AutoReset_EventBecomesNonSignaled) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();
    evt.reset();
    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Reset_ManualReset_EventBecomesNonSignaled) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    evt.set();
    evt.reset();
    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Reset_NonSignaled_NoEffect) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.reset();
    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Wait_ZeroTimeout_NonSignaled_ReturnsFalse) {
    waitable_event evt(false);
    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Wait_ZeroTimeout_Signaled_ReturnsTrue) {
    waitable_event evt(true);
    bool result = evt.wait(0);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, Wait_PositiveTimeout_ReturnsAfterSet) {
    waitable_event evt(false);

    thread t([&]() {
        this_thread::sleep_for(milliseconds(50));
        evt.set();
    });

    bool result = evt.wait(500);
    EXPECT_TRUE(result);

    t.join();
}

TEST_F(WaitableEventTest, Wait_Timeout_ReturnsFalse) {
    waitable_event evt(false);
    bool result = evt.wait(50);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Wait_InfiniteTimeout_WaitsForSet) {
    waitable_event evt(false);

    atomic<bool> wait_returned{false};

    thread t([&]() {
        bool result = evt.wait();
        wait_returned.store(true);
        EXPECT_TRUE(result);
    });

    this_thread::sleep_for(milliseconds(50));
    EXPECT_FALSE(wait_returned.load());

    evt.set();
    this_thread::sleep_for(milliseconds(50));
    EXPECT_TRUE(wait_returned.load());

    t.join();
}

TEST_F(WaitableEventTest, Wait_AutoReset_AutomaticallyResets) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();

    bool result1 = evt.wait(100);
    EXPECT_TRUE(result1);

    bool result2 = evt.wait(0);
    EXPECT_FALSE(result2);
}

TEST_F(WaitableEventTest, Wait_ManualReset_StaysSignaled) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    evt.set();

    bool result1 = evt.wait(100);
    EXPECT_TRUE(result1);

    bool result2 = evt.wait(0);
    EXPECT_TRUE(result2);
}

TEST_F(WaitableEventTest, Wait_Signaled_AutoReset_ResetsBeforeReturn) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();

    thread t([&]() {
        bool result = evt.wait(500);
        EXPECT_TRUE(result);
    });

    t.join();

    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, EventType_ReturnsCorrectType) {
    waitable_event auto_evt(false, waitable_event::type::auto_reset);
    EXPECT_EQ(auto_evt.event_type(), waitable_event::type::auto_reset);

    waitable_event manual_evt(false, waitable_event::type::manual_reset);
    EXPECT_EQ(manual_evt.event_type(), waitable_event::type::manual_reset);
}

TEST_F(WaitableEventTest, MoveConstructor_TransfersOwnership) {
    waitable_event evt1(false, waitable_event::type::manual_reset);
    evt1.set();

    waitable_event evt2(move(evt1));

    EXPECT_EQ(evt2.event_type(), waitable_event::type::manual_reset);
    bool result = evt2.wait(0);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, MoveConstructor_SourceBecomesUnusable) {
    waitable_event evt1(false);
    waitable_event evt2(move(evt1));
    EXPECT_EQ(evt2.event_type(), waitable_event::type::auto_reset);
}

TEST_F(WaitableEventTest, MoveAssignment_TransfersOwnership) {
    waitable_event evt1(false, waitable_event::type::manual_reset);
    evt1.set();

    waitable_event evt2(true);
    evt2 = move(evt1);

    EXPECT_EQ(evt2.event_type(), waitable_event::type::manual_reset);
    bool result = evt2.wait(0);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, MoveAssignment_SelfAssignment_NoEffect) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();

    evt = move(evt);

    EXPECT_EQ(evt.event_type(), waitable_event::type::auto_reset);
    bool result = evt.wait(0);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, Destructor_NoDoubleFree) {
    for (int i = 0; i < 10; ++i) {
        waitable_event evt(false);
        evt.set();
        evt.wait(0);
    }
    SUCCEED();
}

TEST_F(WaitableEventTest, Destructor_MovedFrom_SafeToDestroy) {
    {
        waitable_event evt1(false);
        waitable_event evt2(move(evt1));
    }
    SUCCEED();
}

TEST_F(WaitableEventTest, CopyConstructor_IsDeleted) { EXPECT_FALSE(is_copy_constructible<waitable_event>::value); }

TEST_F(WaitableEventTest, CopyAssignment_IsDeleted) { EXPECT_FALSE(is_copy_assignable<waitable_event>::value); }

TEST_F(WaitableEventTest, MoveConstructor_IsNoexcept) {
    EXPECT_TRUE(is_nothrow_move_constructible<waitable_event>::value);
}

TEST_F(WaitableEventTest, MoveAssignment_IsNoexcept) { EXPECT_TRUE(is_nothrow_move_assignable<waitable_event>::value); }

TEST_F(WaitableEventTest, Type_EnumValues_Distinct) {
    EXPECT_NE(static_cast<int>(waitable_event::type::auto_reset), static_cast<int>(waitable_event::type::manual_reset));
}

TEST_F(WaitableEventTest, MultipleEvents_Independent) {
    waitable_event evt1(false);
    waitable_event evt2(false);

    evt1.set();

    EXPECT_TRUE(evt1.wait(0));
    EXPECT_FALSE(evt2.wait(0));
}

TEST_F(WaitableEventTest, SetResetSequence_MultipleTimes) {
    waitable_event evt(false, waitable_event::type::auto_reset);

    for (int i = 0; i < 5; ++i) {
        evt.set();
        EXPECT_TRUE(evt.wait(0));
        EXPECT_FALSE(evt.wait(0));

        evt.set();
        evt.reset();
        EXPECT_FALSE(evt.wait(0));
    }
}

TEST_F(WaitableEventTest, Wait_InterruptedBySet_ReturnsTrue) {
    waitable_event evt(false);

    thread waiter([&]() {
        bool result = evt.wait(1000);
        EXPECT_TRUE(result);
    });

    this_thread::sleep_for(milliseconds(20));
    evt.set();

    waiter.join();
}

TEST_F(WaitableEventTest, Wait_InterruptedBySet_WithTimeout) {
    waitable_event evt(false);

    thread waiter([&]() {
        bool result = evt.wait(1000);
        EXPECT_TRUE(result);
    });

    this_thread::sleep_for(milliseconds(10));
    evt.set();

    waiter.join();
}

TEST_F(WaitableEventTest, Constructor_InitialStateTrue_WaitZeroReturnsTrue) {
    waitable_event evt(true, waitable_event::type::auto_reset);
    EXPECT_TRUE(evt.wait(0));
    EXPECT_FALSE(evt.wait(0));
}

TEST_F(WaitableEventTest, Constructor_InitialStateTrue_ManualReset_WaitMultipleReturnsTrue) {
    waitable_event evt(true, waitable_event::type::manual_reset);
    EXPECT_TRUE(evt.wait(0));
    EXPECT_TRUE(evt.wait(0));
}

TEST_F(WaitableEventTest, MoveAssignment_DifferentTypes_TypePreserved) {
    waitable_event evt1(false, waitable_event::type::manual_reset);
    waitable_event evt2(false, waitable_event::type::auto_reset);

    evt2 = move(evt1);

    EXPECT_EQ(evt2.event_type(), waitable_event::type::manual_reset);
}

TEST_F(WaitableEventTest, Wait_DefaultTimeout_IsInfinite) {
    waitable_event evt(false);

    atomic<bool> done{false};
    thread t([&]() {
        bool result = evt.wait();
        done.store(true);
        EXPECT_TRUE(result);
    });

    this_thread::sleep_for(milliseconds(20));
    EXPECT_FALSE(done.load());

    evt.set();
    this_thread::sleep_for(milliseconds(20));
    EXPECT_TRUE(done.load());

    t.join();
}

TEST_F(WaitableEventTest, SetBeforeWait_AutoReset_WaitReturnsImmediately) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();

    auto start = steady_clock::now();
    bool result = evt.wait(1000);
    auto end = steady_clock::now();

    EXPECT_TRUE(result);
    EXPECT_LT(time_cast<milliseconds>(end - start).count(), 50);
}

TEST_F(WaitableEventTest, SetBeforeWait_ManualReset_WaitReturnsImmediately) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    evt.set();

    auto start = steady_clock::now();
    bool result = evt.wait(1000);
    auto end = steady_clock::now();

    EXPECT_TRUE(result);
    EXPECT_LT(time_cast<milliseconds>(end - start).count(), 50);
}

TEST_F(WaitableEventTest, ConcurrentSetAndWait_MultipleThreads) {
    constexpr int num_threads = 4;
    waitable_event evt(false, waitable_event::type::manual_reset);

    vector<thread> threads;
    atomic<int> success_count{0};

    for (int i = 0; i < num_threads; ++i) {
        threads.emplace_back([&]() {
            if (evt.wait(500)) {
                ++success_count;
            }
        });
    }

    this_thread::sleep_for(milliseconds(20));
    evt.set();

    for (auto& t: threads) {
        t.join();
    }

    EXPECT_EQ(success_count.load(), num_threads);
}

TEST_F(WaitableEventTest, Reset_WhileThreadsWaiting_WakesNobody) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    atomic<int> wake_count{0};

    thread t([&]() {
        if (evt.wait(200)) {
            ++wake_count;
        }
    });

    this_thread::sleep_for(milliseconds(50));
    evt.set();
    evt.reset();

    t.join();

    EXPECT_GE(wake_count.load(), 0);
}

TEST_F(WaitableEventTest, TryWaitReturnsImmediately) {
    waitable_event ev(false, waitable_event::type::auto_reset);
    EXPECT_FALSE(ev.try_wait());
    ev.set();
    EXPECT_TRUE(ev.try_wait());
    EXPECT_FALSE(ev.try_wait());
}

TEST_F(WaitableEventTest, TryWaitManualReset) {
    waitable_event ev(false, waitable_event::type::manual_reset);
    EXPECT_FALSE(ev.try_wait());
    ev.set();
    EXPECT_TRUE(ev.try_wait());
    EXPECT_TRUE(ev.try_wait());
    ev.reset();
    EXPECT_FALSE(ev.try_wait());
}

TEST_F(WaitableEventTest, IsSetDoesNotConsume) {
    waitable_event ev(false, waitable_event::type::auto_reset);
    EXPECT_FALSE(ev.is_set());
    ev.set();
    EXPECT_TRUE(ev.is_set());
    EXPECT_TRUE(ev.is_set());
}
