#include <NeForce/core/async/future/promise.hpp>
#include <NeForce/core/thread/scope_thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ScopeThread, DefaultConstructor) {
    scope_thread st;
    EXPECT_FALSE(st.joinable());
}

TEST(ScopeThread, ConstructorStartsThread) {
    atomic<bool> ran{false};
    {
        scope_thread st([&ran] { ran.store(true); });
        EXPECT_TRUE(st.joinable());
    }
    EXPECT_TRUE(ran.load());
}

TEST(ScopeThread, DestructorJoinsAutomatically) {
    atomic<bool> thread_finished{false};
    {
        scope_thread st([&thread_finished] {
            this_thread::sleep_for(milliseconds(20));
            thread_finished.store(true);
        });
    }
    EXPECT_TRUE(thread_finished.load());
}

TEST(ScopeThread, CancellationSlotPassedToCallable) {
    atomic<bool> slot_cancelled{false};
    {
        scope_thread st([&slot_cancelled](cancellation_slot slot) {
            while (!slot.is_cancelled()) {
                this_thread::sleep_for(milliseconds(1));
            }
            slot_cancelled.store(true);
        });
        this_thread::sleep_for(milliseconds(10));
        st.cancel();
    }
    EXPECT_TRUE(slot_cancelled.load());
}

TEST(ScopeThread, CallableWithoutCancellationSlot) {
    atomic<int> val{0};
    {
        scope_thread st([&val] { val.store(42); });
    }
    EXPECT_EQ(val.load(), 42);
}

TEST(ScopeThread, MoveConstructor) {
    atomic<bool> ran{false};
    {
        scope_thread st1([&ran] { ran.store(true); });
        scope_thread st2(move(st1));
        EXPECT_FALSE(st1.joinable());
        EXPECT_TRUE(st2.joinable());
    }
    EXPECT_TRUE(ran.load());
}

TEST(ScopeThread, MoveAssignment) {
    atomic<bool> ran{false};
    {
        scope_thread st1([&ran] { ran.store(true); });
        scope_thread st2;
        st2 = move(st1);
        EXPECT_FALSE(st1.joinable());
        EXPECT_TRUE(st2.joinable());
    }
    EXPECT_TRUE(ran.load());
}

TEST(ScopeThread, Swap) {
    atomic<bool> ran1{false}, ran2{false};
    {
        scope_thread st1([&ran1] { ran1.store(true); });
        scope_thread st2([&ran2] { ran2.store(true); });
        st1.swap(st2);
    }
    EXPECT_TRUE(ran1.load());
    EXPECT_TRUE(ran2.load());
}

TEST(ScopeThread, Detach) {
    auto done = make_shared<promise<void>>();
    auto finished = done->get_future();
    {
        scope_thread st([done] {
            this_thread::sleep_for(milliseconds(50));
            done->set_value();
        });
        st.detach();
        EXPECT_FALSE(st.joinable());
    }
    ASSERT_EQ(finished.wait_for(5000_ms), future_status::ready);
    finished.get();
}

TEST(ScopeThread, GetCancellationSource) {
    scope_thread st([] {});
    cancellation_source src = st.get_cancellation_source();
    EXPECT_TRUE(src.stop_possible());
    st.cancel();
    EXPECT_TRUE(src.is_cancelled());
}

TEST(ScopeThread, GetCancellationSlot) {
    scope_thread st([] {});
    cancellation_slot slot = st.get_cancellation_slot();
    EXPECT_TRUE(slot.has_slot());
    st.cancel();
    EXPECT_TRUE(slot.is_cancelled());
}

TEST(ScopeThread, GetId) {
    scope_thread st;
    EXPECT_EQ(st.get_id(), thread::id{});
    scope_thread st2([] {});
    EXPECT_NE(st2.get_id(), thread::id{});
    st2.join();
}

TEST(ScopeThread, NativeHandle) {
    scope_thread st([] {});
    EXPECT_TRUE(st.native_handle() != 0);
    st.join();
}

TEST(ScopeThread, CancelManually) {
    atomic<bool> stop_seen{false};
    {
        scope_thread st([&stop_seen](cancellation_slot slot) {
            while (!slot.is_cancelled()) {
                this_thread::sleep_for(milliseconds(1));
            }
            stop_seen.store(true);
        });
        st.cancel();
        st.join();
    }
    EXPECT_TRUE(stop_seen.load());
}

TEST(ScopeThread, MemberFunctionWithCancellationSlot) {
    struct worker {
        void run(cancellation_slot slot, atomic<bool>* flag) {
            while (!slot.is_cancelled()) {
                this_thread::sleep_for(milliseconds(1));
            }
            flag->store(true);
        }
    };
    atomic<bool> completed{false};
    worker w;
    {
        scope_thread st(&worker::run, &w, &completed);
        st.cancel();
    }
    EXPECT_TRUE(completed.load());
}

TEST(ScopeThread, MoveAssignmentOverActiveThreadCancelsReplacedThread) {
    atomic<bool> replaced_finished{false};
    atomic<bool> replacement_stopped{false};
    scope_thread replacement([&](cancellation_slot slot) {
        while (!slot.is_cancelled()) {
            this_thread::sleep_for(milliseconds(1));
        }
        replacement_stopped.store(true);
    });
    scope_thread target([&replaced_finished] {
        this_thread::sleep_for(milliseconds(20));
        replaced_finished.store(true);
    });
    target = move(replacement);
    EXPECT_TRUE(replaced_finished.load());
    EXPECT_TRUE(target.joinable());
    target.cancel();
    target.join();
    EXPECT_TRUE(replacement_stopped.load());
    EXPECT_FALSE(target.joinable());
}

TEST(ScopeThread, JoinableFalseAfterJoinAndSwapWithEmpty) {
    scope_thread empty;
    scope_thread worker([] {});
    const auto id = worker.get_id();
    worker.swap(empty);
    EXPECT_FALSE(worker.joinable());
    EXPECT_TRUE(empty.joinable());
    EXPECT_EQ(empty.get_id(), id);
    empty.join();
    EXPECT_FALSE(empty.joinable());
    EXPECT_EQ(empty.get_id(), id);
}
