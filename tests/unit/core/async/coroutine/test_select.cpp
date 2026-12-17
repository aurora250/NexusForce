#include <NeForce/core/async/coroutine/select.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreSelectTest, ClosedBranchReportsItsErrorAndPreservesReadyLoser) {
    channel<int> closed(1);
    channel<int> ready(1);
    closed.close();
    ASSERT_TRUE(ready.try_write(10));
    auto choose = [&]() -> task<size_t> {
        auto selected = co_await select(closed.async_read(), ready.async_read());
        EXPECT_FALSE(selected.cancelled());
        EXPECT_EQ(selected.index(), 0u);
        if (selected.index() == 0) {
            EXPECT_FALSE(selected.get<0>());
        }
        co_return selected.index();
    };
    EXPECT_EQ(sync_wait(choose()), 0u);
    int remaining = 0;
    ASSERT_TRUE(ready.try_read(remaining));
    EXPECT_EQ(remaining, 10);
}

TEST(CoreSelectTest, EmptySelectResultHasNoWinner) {
    channel<int> source(1);
    select_result<decltype(source.async_read())> selected;
    EXPECT_TRUE(selected.cancelled());
    EXPECT_EQ(selected.index(), static_cast<size_t>(-1));
    EXPECT_FALSE(selected.at<0>());
}

TEST(CoreSelectTest, EarlyReadyBranchSkipsLaterRegistrations) {
    channel<int> first(1);
    channel<int> second(1);
    ASSERT_TRUE(first.try_write(11));
    auto two_channels = [&]() -> task<int> {
        auto selected = co_await select(first.async_read(), second.async_read());
        if (selected.cancelled() || selected.index() != 0) {
            co_return -1;
        }
        auto outcome = selected.get<0>();
        co_return outcome ? *outcome : -2;
    };
    EXPECT_EQ(sync_wait(two_channels()), 11);
    int value = 0;
    EXPECT_FALSE(first.try_read(value));
    EXPECT_FALSE(second.try_read(value));

    ASSERT_TRUE(second.try_write(22));
    auto with_timer = [&]() -> task<int> {
        auto selected = co_await select(second.async_read(), sleep_for(milliseconds(50)));
        if (selected.cancelled() || selected.index() != 0) {
            co_return -1;
        }
        auto outcome = selected.get<0>();
        co_return outcome ? *outcome : -2;
    };
    EXPECT_EQ(sync_wait(with_timer()), 22);
    EXPECT_FALSE(second.try_read(value));
}

TEST(CoreSelectTest, PreCancelledTaskProducesCancelledResult) {
    channel<int> source(1);
    channel<int> other(1);
    cancellation_source cancellation;
    auto body = [&]() -> task<int> {
        auto selected = co_await select(source.async_read(), other.async_read());
        co_return selected.cancelled() ? -1 : static_cast<int>(selected.index());
    };
    auto cold = body();
    cancellation.cancel();
    cold.set_cancellation_slot(cancellation.signal().slot());
    EXPECT_EQ(sync_wait(_NEFORCE move(cold)), -1);
}

TEST(CoreSelectTest, TimerStateFireGuards) {
    inner::timer_select_state empty_state;
    empty_state.fire();

    inner::select_control control;
    optional<unit> slot;
    inner::timer_select_state state;
    state.control_ = &control;
    state.index_ = 1;
    state.slot_ = &slot;
    state.fire();
    EXPECT_EQ(control.winner_.load(), 1);
    EXPECT_EQ(control.phase_.load(), 2);
    EXPECT_TRUE(slot.has_value());

    inner::timer_select_state abandoned;
    abandoned.control_ = &control;
    abandoned.slot_ = &slot;
    abandoned.abandon();
    abandoned.fire();

    inner::select_control busy;
    busy.winner_.store(3);
    optional<unit> busy_slot;
    inner::timer_select_state late;
    late.control_ = &busy;
    late.index_ = 0;
    late.slot_ = &busy_slot;
    late.fire();
    EXPECT_EQ(busy.winner_.load(), 3);
    EXPECT_FALSE(busy_slot.has_value());
}

TEST(CoreSelectTest, TimerRegistrationFallsBackWithoutExecutor) {
    inner::select_control control;
    control.executor_ = any_executor{};
    optional<unit> slot;
    inner::select_registration<sleep_awaiter, false> registration;
    registration.control_ = &control;
    registration.index_ = 0;
    registration.slot_ = &slot;
    registration.when_ = time_point<steady_clock>{};
    registration.start();
    ASSERT_NE(registration.state_, nullptr);
    EXPECT_EQ(control.winner_.load(), 0);
    EXPECT_TRUE(slot.has_value());
    registration.unregister();

    inner::select_control decided;
    decided.winner_.store(2);
    inner::select_registration<sleep_awaiter, false> skipped;
    skipped.control_ = &decided;
    skipped.index_ = 1;
    skipped.slot_ = &slot;
    skipped.start();
    EXPECT_EQ(skipped.state_, nullptr);
}

TEST(CoreSelectTest, ChannelRegistrationClaimAndQueueBranches) {
    channel<int> ready(1);
    ASSERT_TRUE(ready.try_write(7));
    auto ready_awaiter = ready.async_read();
    inner::select_control ready_control;
    optional<channel<int>::read_awaiter::value_type> ready_slot;
    inner::select_registration<channel<int>::read_awaiter> ready_reg;
    ready_reg.control_ = &ready_control;
    ready_reg.index_ = 0;
    ready_reg.slot_ = &ready_slot;
    ready_reg.awaiter_ = &ready_awaiter;
    ready_reg.owner_ = &ready;
    ready_reg.start();
    EXPECT_EQ(ready_control.winner_.load(), 0);
    ASSERT_TRUE(ready_slot.has_value());
    auto outcome = *ready_slot;
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 7);

    channel<int> pending(1);
    auto pending_awaiter = pending.async_read();
    inner::select_control pending_control;
    optional<channel<int>::read_awaiter::value_type> pending_slot;
    inner::select_registration<channel<int>::read_awaiter> pending_reg;
    pending_reg.control_ = &pending_control;
    pending_reg.index_ = 0;
    pending_reg.slot_ = &pending_slot;
    pending_reg.awaiter_ = &pending_awaiter;
    pending_reg.owner_ = &pending;
    pending_reg.start();
    EXPECT_TRUE(pending_reg.queued_);
    pending_reg.unregister();
    EXPECT_FALSE(pending_reg.queued_);

    EXPECT_TRUE(pending_reg.claim());
    EXPECT_TRUE(pending_reg.claimed());
    EXPECT_FALSE(pending_reg.claim());
    pending_reg.set_error(make_error_code(errc::operation_canceled));
    ASSERT_TRUE(pending_slot.has_value());
    auto failed = *pending_slot;
    EXPECT_FALSE(failed);
    pending_reg.wake();

    pending_control.winner_.store(5);
    inner::select_registration<channel<int>::read_awaiter> late_read;
    late_read.control_ = &pending_control;
    late_read.index_ = 1;
    late_read.owner_ = &pending;
    late_read.awaiter_ = &pending_awaiter;
    late_read.slot_ = &pending_slot;
    EXPECT_FALSE(late_read.claim());
    late_read.start();
    EXPECT_FALSE(late_read.queued_);

    channel<int> output(1);
    auto writer = output.async_write(9);
    inner::select_control write_control;
    optional<channel<int>::write_awaiter::value_type> write_slot;
    inner::select_registration<channel<int>::write_awaiter> write_reg;
    write_reg.control_ = &write_control;
    write_reg.index_ = 0;
    write_reg.owner_ = &output;
    write_reg.awaiter_ = &writer;
    write_reg.slot_ = &write_slot;
    write_reg.start();
    EXPECT_TRUE(write_reg.claimed_);
    write_slot.reset();
    write_reg.wake();
    ASSERT_TRUE(write_slot.has_value());
    EXPECT_TRUE(*write_slot);

    channel<int> fresh(1);
    auto fresh_writer = fresh.async_write(13);
    inner::select_control fresh_control;
    optional<channel<int>::write_awaiter::value_type> fresh_slot;
    inner::select_registration<channel<int>::write_awaiter> fresh_reg;
    fresh_reg.control_ = &fresh_control;
    fresh_reg.index_ = 0;
    fresh_reg.owner_ = &fresh;
    fresh_reg.awaiter_ = &fresh_writer;
    fresh_reg.slot_ = &fresh_slot;
    int taken = 0;
    EXPECT_TRUE(fresh_reg.take_value(taken));
    EXPECT_EQ(taken, 13);

    channel<int> full(1);
    ASSERT_TRUE(full.try_write(1));
    auto blocked_writer = full.async_write(2);
    inner::select_control blocked_control;
    optional<channel<int>::write_awaiter::value_type> blocked_slot;
    inner::select_registration<channel<int>::write_awaiter> blocked_reg;
    blocked_reg.control_ = &blocked_control;
    blocked_reg.index_ = 0;
    blocked_reg.owner_ = &full;
    blocked_reg.awaiter_ = &blocked_writer;
    blocked_reg.slot_ = &blocked_slot;
    blocked_reg.start();
    EXPECT_TRUE(blocked_reg.queued_);
    blocked_reg.unregister();
    EXPECT_FALSE(blocked_reg.queued_);

    inner::select_control write_decided;
    write_decided.winner_.store(4);
    inner::select_registration<channel<int>::write_awaiter> late_write;
    late_write.control_ = &write_decided;
    late_write.index_ = 1;
    late_write.owner_ = &output;
    late_write.awaiter_ = &writer;
    late_write.slot_ = &write_slot;
    EXPECT_FALSE(late_write.claim());
    late_write.start();
    EXPECT_FALSE(late_write.queued_);
}
