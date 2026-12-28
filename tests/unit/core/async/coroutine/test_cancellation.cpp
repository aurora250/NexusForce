#include <NeForce/core/async/coroutine/cancellation.hpp>
#include <NeForce/core/sync/barrier.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CancellationSource, DefaultConstruction) {
    cancellation_source src;
    EXPECT_TRUE(src.stop_possible());
    EXPECT_FALSE(src.is_cancelled());
    EXPECT_FALSE(src.reason());
}

TEST(CancellationSource, NoneConstruction) {
    cancellation_source src(none);
    EXPECT_FALSE(src.stop_possible());
    EXPECT_FALSE(src.is_cancelled());
    EXPECT_FALSE(static_cast<bool>(src.signal()));
}

TEST(CancellationSource, CancelOnce) {
    cancellation_source src;
    EXPECT_TRUE(static_cast<bool>(src.signal()));
    src.cancel();
    EXPECT_TRUE(src.is_cancelled());
    src.cancel(error_code(static_cast<int>(errc::timed_out), generic_category()));
    EXPECT_EQ(src.reason(), errc::operation_canceled);
}

TEST(CancellationSource, ReasonIsPreserved) {
    cancellation_source src;
    src.cancel(error_code(static_cast<int>(errc::timed_out), generic_category()));
    EXPECT_TRUE(src.is_cancelled());
    EXPECT_EQ(src.reason(), errc::timed_out);
}

TEST(CancellationSource, CopySharesState) {
    cancellation_source src1;
    cancellation_source src2(src1);
    EXPECT_TRUE(src1 == src2);
    src1.cancel();
    EXPECT_TRUE(src2.is_cancelled());
}

TEST(CancellationSource, DifferentSourcesAreIndependent) {
    cancellation_source src1;
    cancellation_source src2;
    EXPECT_TRUE(src1 != src2);
    src1.cancel();
    EXPECT_FALSE(src2.is_cancelled());
}

TEST(CancellationSignal, SlotPerCall) {
    cancellation_source src;
    auto signal = src.signal();
    auto slot1 = signal.slot();
    auto slot2 = signal.slot();
    EXPECT_TRUE(slot1.has_slot());
    EXPECT_TRUE(slot2.has_slot());
    EXPECT_TRUE(slot1 != slot2);

    atomic<int> called{0};
    slot1.assign([&called] { called.fetch_add(1); });
    slot2.assign([&called] { called.fetch_add(1); });
    signal.emit();
    EXPECT_EQ(called.load(), 2);
    EXPECT_TRUE(signal.is_cancelled());
}

TEST(CancellationSignal, DefaultSignalHasNoSlot) {
    cancellation_signal signal;
    EXPECT_FALSE(static_cast<bool>(signal));
    auto slot = signal.slot();
    EXPECT_FALSE(slot.has_slot());
    EXPECT_FALSE(slot.assign([] {}));
    signal.emit();
    EXPECT_FALSE(signal.is_cancelled());
}

TEST(CancellationSlot, EmptySlot) {
    cancellation_slot slot;
    EXPECT_FALSE(slot.has_slot());
    EXPECT_FALSE(slot.is_cancelled());
    EXPECT_FALSE(slot.assign([] {}));
}

TEST(CancellationSlot, AssignInvokedOnCancel) {
    cancellation_source src;
    cancellation_slot slot(src.signal());
    atomic<bool> called{false};
    EXPECT_TRUE(slot.assign([&called] { called.store(true); }));
    EXPECT_FALSE(called.load());
    src.cancel();
    EXPECT_TRUE(called.load());
    EXPECT_TRUE(slot.is_cancelled());
    EXPECT_EQ(slot.reason(), errc::operation_canceled);
}

TEST(CancellationSlot, AssignAfterCancelInvokesImmediately) {
    cancellation_source src;
    src.cancel();
    cancellation_slot slot(src.signal());
    EXPECT_TRUE(slot.is_cancelled());
    atomic<bool> called{false};
    EXPECT_FALSE(slot.assign([&called] { called.store(true); }));
    EXPECT_TRUE(called.load());
}

TEST(CancellationSlot, ClearPreventsCallback) {
    cancellation_source src;
    cancellation_slot slot(src.signal());
    atomic<bool> called{false};
    slot.assign([&called] { called.store(true); });
    slot.clear();
    src.cancel();
    EXPECT_FALSE(called.load());
}

TEST(CancellationSlot, AssignReplacesHandler) {
    cancellation_source src;
    cancellation_slot slot(src.signal());
    atomic<int> first{0};
    atomic<int> second{0};
    slot.assign([&first] { first.fetch_add(1); });
    slot.assign([&second] { second.fetch_add(1); });
    src.cancel();
    EXPECT_EQ(first.load(), 0);
    EXPECT_EQ(second.load(), 1);
}

TEST(CancellationSlot, CopySharesHandler) {
    cancellation_source src;
    auto signal = src.signal();
    auto slot = signal.slot();
    auto copy = slot;
    atomic<int> called{0};
    copy.assign([&called] { called.fetch_add(1); });
    src.cancel();
    EXPECT_EQ(called.load(), 1);
}

TEST(CancellationSlot, DestroyingCopyKeepsHandler) {
    cancellation_source src;
    cancellation_slot slot(src.signal());
    atomic<int> called{0};
    slot.assign([&called] { called.fetch_add(1); });
    {
        auto copy = slot;
        EXPECT_TRUE(copy == slot);
    }
    src.cancel();
    EXPECT_EQ(called.load(), 1);
}

TEST(CancellationSlot, DestroyedSlotDoesNotFire) {
    cancellation_source src;
    auto signal = src.signal();
    atomic<bool> called{false};
    {
        auto slot = signal.slot();
        slot.assign([&called] { called.store(true); });
    }
    src.cancel();
    EXPECT_FALSE(called.load());
}

TEST(CancellationSlot, ConcurrentSlots) {
    cancellation_source src;
    auto signal = src.signal();
    atomic<int> invoked{0};
    constexpr int N = 10;
    barrier ready(N + 1);
    vector<thread> threads;

    for (int i = 0; i < N; ++i) {
        threads.emplace_back([&] {
            auto slot = signal.slot();
            slot.assign([&invoked] { invoked.fetch_add(1); });
            ready.arrive_and_wait();
            ready.arrive_and_wait();
        });
    }

    ready.arrive_and_wait();
    src.cancel();
    ready.arrive_and_wait();

    for (auto& t: threads) {
        t.join();
    }
    EXPECT_EQ(invoked.load(), N);
}

TEST(CancellationSlot, CancellationHandlerMayCancelAgain) {
    cancellation_source src;
    cancellation_source other;
    auto slot = src.signal().slot();
    slot.assign([&other] { other.cancel(); });
    src.cancel();
    EXPECT_TRUE(other.is_cancelled());
}

TEST(CancellationState, PropagatesToChildSlot) {
    cancellation_source src;
    cancellation_state state;
    state.bind(src.signal().slot());
    EXPECT_FALSE(state.is_cancelled());

    auto child = state.signal().slot();
    atomic<int> called{0};
    child.assign([&called] { called.fetch_add(1); });

    src.cancel(error_code(static_cast<int>(errc::timed_out), generic_category()));
    EXPECT_TRUE(state.is_cancelled());
    EXPECT_TRUE(child.is_cancelled());
    EXPECT_EQ(called.load(), 1);
    EXPECT_EQ(child.reason(), errc::timed_out);
}

TEST(CancellationState, ChainPropagatesThroughMultipleLevels) {
    cancellation_source root;
    cancellation_state level1;
    level1.bind(root.signal().slot());
    cancellation_state level2;
    level2.bind(level1.signal().slot());

    auto leaf = level2.signal().slot();
    atomic<bool> called{false};
    leaf.assign([&called] { called.store(true); });

    root.cancel();
    EXPECT_TRUE(level1.is_cancelled());
    EXPECT_TRUE(level2.is_cancelled());
    EXPECT_TRUE(leaf.is_cancelled());
    EXPECT_TRUE(called.load());
}

TEST(CancellationState, BoundToAlreadyCancelledSource) {
    cancellation_source root;
    root.cancel();
    cancellation_state state;
    state.bind(root.signal().slot());
    EXPECT_TRUE(state.is_cancelled());

    auto leaf = state.signal().slot();
    atomic<bool> called{false};
    EXPECT_FALSE(leaf.assign([&called] { called.store(true); }));
    EXPECT_TRUE(called.load());
}

TEST(CancellationState, SourceCancelIsObserved) {
    cancellation_state state;
    state.source().cancel(error_code(static_cast<int>(errc::timed_out), generic_category()));
    EXPECT_TRUE(state.is_cancelled());
    EXPECT_EQ(state.reason(), errc::timed_out);
}

TEST(CancellationSlotTest, DefaultNotCancelled) {
    cancellation_slot slot;
    EXPECT_FALSE(slot.is_cancelled());
    EXPECT_FALSE(slot.has_slot());
}

TEST(CancellationSlotTest, FromSignal) {
    cancellation_source src;
    cancellation_slot slot(src.signal());
    EXPECT_TRUE(slot.has_slot());
    EXPECT_FALSE(slot.is_cancelled());
}

TEST(CancellationSlotTest, AssignCallback) {
    cancellation_source src;
    cancellation_slot slot(src.signal());
    int count = 0;
    bool ok = slot.assign([&] { ++count; });
    EXPECT_TRUE(ok);
    EXPECT_EQ(count, 0);
    src.cancel();
    EXPECT_EQ(count, 1);
    EXPECT_TRUE(slot.is_cancelled());
}

TEST(CancellationSlotTest, AssignAfterCancelled) {
    cancellation_source src;
    src.cancel();
    cancellation_slot slot(src.signal());
    int count = 0;
    bool ok = slot.assign([&] { ++count; });
    EXPECT_FALSE(ok);
    EXPECT_EQ(count, 1);
}

TEST(CancellationSlotTest, MakeOperationAborted) {
    error_code ec = make_operation_aborted();
    EXPECT_TRUE(ec);
    EXPECT_EQ(ec.value(), static_cast<int>(errc::operation_canceled));
    EXPECT_EQ(ec, errc::operation_canceled);
    EXPECT_EQ(ec.category(), error_category::generic());
}

TEST(CancellationSlotTest, CancellationBeforeAsyncOp) {
    cancellation_source src;
    src.cancel();
    cancellation_slot slot(src.signal());
    EXPECT_TRUE(slot.is_cancelled());
}

TEST(CancellationSlotTest, ClearReleasesRegisteredCallback) {
    cancellation_source src;
    cancellation_slot slot(src.signal());
    int count = 0;
    EXPECT_TRUE(slot.assign([&] { ++count; }));

    slot.clear();
    src.cancel();
    EXPECT_TRUE(src.is_cancelled());
    EXPECT_EQ(count, 0);
}
