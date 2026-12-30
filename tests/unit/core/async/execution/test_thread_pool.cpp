#include <NeForce/core/async/execution/thread_pool.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ThreadPoolTimerScheduler, AddTaskAndExecute) {
    promise<void> done;
    thread_pool::timer_scheduler sched;
    sched.add_task(steady_clock::now() + milliseconds{10}, [&] { done.set_value(); });
    EXPECT_EQ(done.get_future().wait_for(milliseconds{500}), future_status::ready);
}

TEST(ThreadPoolTimerScheduler, AddMultipleTasksExecuteInOrder) {
    vector<int> order;
    promise<void> done;
    thread_pool::timer_scheduler sched;
    auto now = steady_clock::now();
    sched.add_task(now + 5_ms, [&] { order.push_back(1); });
    sched.add_task(now + 3_ms, [&] { order.push_back(0); });
    sched.add_task(now + 10_ms, [&] {
        order.push_back(2);
        done.set_value();
    });
    ignore = done.get_future().wait_for(500_ms);
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 0);
    EXPECT_EQ(order[1], 1);
    EXPECT_EQ(order[2], 2);
}

TEST(ThreadPoolTimerScheduler, CancelTask) {
    atomic<bool> called{false};
    thread_pool::timer_scheduler sched;
    auto id = sched.add_task(steady_clock::now() + 50_ms, [&] { called = true; });
    bool canceled = sched.cancel(id);
    EXPECT_TRUE(canceled);
    this_thread::sleep_for(100_ms);
    EXPECT_FALSE(called.load());
}

TEST(ThreadPoolTimerScheduler, CancelAll) {
    atomic<int> count{0};
    thread_pool::timer_scheduler sched;
    auto now = steady_clock::now();
    sched.add_task(now + 5_ms, [&] { count.fetch_add(1); });
    sched.add_task(now + 10_ms, [&] { count.fetch_add(1); });
    sched.add_task(now + 15_ms, [&] { count.fetch_add(1); });
    sched.cancel_all();
    this_thread::sleep_for(50_ms);
    EXPECT_EQ(count.load(), 0);
}

TEST(ThreadPoolTimerScheduler, Size) {
    thread_pool::timer_scheduler sched;
    EXPECT_EQ(sched.size(), 0u);
    auto now = steady_clock::now();
    auto id1 = sched.add_task(now + 5_ms, [] {});
    EXPECT_EQ(sched.size(), 1u);
    auto id2 = sched.add_task(now + 10_ms, [] {});
    EXPECT_EQ(sched.size(), 2u);
    sched.cancel(id1);
    EXPECT_EQ(sched.size(), 1u);
    sched.cancel(id2);
    EXPECT_EQ(sched.size(), 0u);
}

TEST(ThreadPoolTimerScheduler, ImmediateTask) {
    promise<void> done;
    thread_pool::timer_scheduler sched;
    sched.add_task(steady_clock::now() - 1_h, [&] { done.set_value(); });
    EXPECT_EQ(done.get_future().wait_for(500_ms), future_status::ready);
}

TEST(ThreadPoolTimerScheduler, DestructorStopsThread) {
    atomic<bool> finished{false};
    thread stopper([&finished] {
        thread_pool::timer_scheduler sched;
        sched.add_task(steady_clock::now() + 1_h, [] {});
        finished.store(true);
    });

    const auto deadline = steady_clock::now() + 5_s;
    while (!finished.load(memory_order_acquire) && steady_clock::now() < deadline) {
        this_thread::sleep_for(10_ms);
    }

    EXPECT_TRUE(finished.load(memory_order_acquire));
    if (finished.load(memory_order_acquire)) {
        stopper.join();
    } else {
        stopper.detach();
    }
}


TEST(TaskGroup, IncrementDecrement) {
    task_group group;
    group.increment();
    group.increment();
    group.decrement();
    group.decrement();
    group.wait();
    SUCCEED();
}

TEST(TaskGroup, WaitBlocks) {
    task_group group;
    group.increment();
    atomic<bool> finished{false};
    thread t([&] {
        group.wait();
        finished.store(true);
    });
    this_thread::sleep_for(10_ms);
    EXPECT_FALSE(finished.load());
    group.decrement();
    t.join();
    EXPECT_TRUE(finished.load());
}

TEST(LocalQueue, PushAndPop) {
    local_queue q;
    int val = 0;
    q.push_back([&val] { val = 42; });
    auto task = q.try_pop();
    ASSERT_TRUE(task.has_value());
    (*task)();
    EXPECT_EQ(val, 42);
}

TEST(LocalQueue, Empty) {
    local_queue q;
    EXPECT_TRUE(q.empty());
    EXPECT_EQ(q.size(), 0u);
    q.push_back([] {});
    EXPECT_FALSE(q.empty());
    EXPECT_EQ(q.size(), 1u);
    q.try_pop();
    EXPECT_TRUE(q.empty());
}

TEST(LocalQueue, StealHalf) {
    local_queue src, dst;
    int sum = 0;
    src.push_back([&sum] { sum += 1; });
    src.push_back([&sum] { sum += 2; });
    auto stolen = src.be_stolen_by(dst);
    ASSERT_TRUE(stolen.has_value());
    (*stolen)();
    EXPECT_GE(sum, 1);
    auto remaining = src.try_pop();
    if (remaining) {
        (*remaining)();
    }
    EXPECT_EQ(sum, 3);
}

TEST(LocalQueue, RemainSize) {
    local_queue q;
    EXPECT_GT(q.remain_size(), 0u);
    q.push_back([] {});
    EXPECT_EQ(q.remain_size(), q.capacity() - 1);
}

TEST(WorkerContext, MoveConstructor) {
    worker_context ctx;
    ctx.id = 5;
    worker_context moved(move(ctx));
    EXPECT_EQ(moved.id, 5u);
}

TEST(ThreadPool, StartStop) {
    thread_pool pool;
    EXPECT_FALSE(pool.running());
    pool.start(2);
    EXPECT_TRUE(pool.running());
    auto stats = pool.stop();
    EXPECT_FALSE(pool.running());
    EXPECT_GT(stats.total_threads, 0u);
}

TEST(ThreadPool, SubmitTaskReturnsValue) {
    thread_pool pool;
    pool.start(1);
    auto res = pool.submit_task([] { return 42; });
    EXPECT_EQ(res.future.get(), 42);
    pool.stop();
}

TEST(ThreadPool, SubmitTaskVoid) {
    thread_pool pool;
    pool.start(1);
    atomic<bool> flag{false};
    auto res = pool.submit_task([&flag] { flag.store(true); });
    res.future.get();
    EXPECT_TRUE(flag.load());
    pool.stop();
}

TEST(ThreadPool, SubmitTaskWithPriority) {
    thread_pool pool;
    pool.start(2);
    atomic<int> order{0};
    auto res1 = pool.submit_task(static_cast<thread_pool::priority_type>(1), [&order] {
        this_thread::sleep_for(20_ms);
        order.store(1);
    });
    auto res2 = pool.submit_task(static_cast<thread_pool::priority_type>(10), [&order] { order.store(2); });
    res1.future.get();
    res2.future.get();
    EXPECT_NE(order.load(), 0);
    pool.stop();
}

TEST(ThreadPool, SubmitTaskReturnsFuture) {
    thread_pool pool;
    pool.start(4);
    auto submitted = pool.submit_task([] { return 21; });
    const int info_priority = static_cast<int>(submitted.task_info->priority);
    EXPECT_EQ(submitted.future.get(), 21);
    pool.stop();
    EXPECT_GE(info_priority, 0);
}

TEST(ThreadPool, SubmitAfter) {
    thread_pool pool;
    pool.start(1);
    auto start = steady_clock::now();
    auto res = pool.submit_after(50, [] { return 1; });
    int val = res.future.get();
    auto elapsed = steady_clock::now() - start;
    EXPECT_EQ(val, 1);
    EXPECT_GE(elapsed, 40_ms);
    pool.stop();
}

TEST(ThreadPool, SubmitEvery) {
    thread_pool pool;
    pool.start(2);
    atomic<int> count{0};
    auto token = pool.submit_every(30, [&count] { count.fetch_add(1); });
    for (int attempt = 0; attempt < 100 && count.load() == 0; ++attempt) {
        this_thread::sleep_for(10_ms);
    }
    token.emit();
    this_thread::sleep_for(40_ms);
    int final_count = count.load();
    EXPECT_GE(final_count, 1);
    EXPECT_LE(final_count, 5);
    pool.stop();
}

TEST(ThreadPool, CancelPeriodicTask) {
    thread_pool pool;
    pool.start(1);
    atomic<bool> executed{false};
    auto token = pool.submit_every(20, [&executed] { executed.store(true); });
    token.emit();
    this_thread::sleep_for(60_ms);
    EXPECT_FALSE(executed.load());
    pool.stop();
}

TEST(ThreadPool, TaskGroup) {
    thread_pool pool;
    pool.start(3);
    auto group = make_shared<task_group>();
    get_current_task_group() = group;
    atomic<int> completed{0};
    auto res1 = pool.submit_task([&] { completed.fetch_add(1); });
    auto res2 = pool.submit_task([&] { completed.fetch_add(1); });
    group->wait();
    EXPECT_EQ(completed.load(), 2);
    EXPECT_EQ(group->running_count.load(), 0U);
    res1.future.get();
    res2.future.get();
    get_current_task_group().reset();
    pool.stop();
}

TEST(ThreadPool, Exception) {
    thread_pool pool;
    pool.start(1);
    auto res = pool.submit_task([]() -> int { throw value_exception("test"); });
    EXPECT_THROW(res.future.get(), exception);
    EXPECT_EQ(res.task_info->status.load(), task_info::status::failed);
    pool.stop();
}

TEST(ThreadPool, CancelQueuedTaskSkipsExecution) {
    thread_pool pool;
    ASSERT_TRUE(pool.start(1));

    mutex gate_mutex;
    condition_variable gate;
    bool started = false;
    bool release = false;
    auto first = pool.submit_task([&] {
        {
            lock<mutex> guard{gate_mutex};
            started = true;
        }
        gate.notify_all();
        unique_lock<mutex> guard{gate_mutex};
        gate.wait(guard, [&] { return release; });
        return 1;
    });
    {
        unique_lock<mutex> guard{gate_mutex};
        gate.wait(guard, [&] { return started; });
    }

    atomic<bool> ran{false};
    auto queued = pool.submit_task([&] {
        ran.store(true);
        return 2;
    });
    ASSERT_TRUE(queued);
    thread_pool::cancel_task(queued.task_info);
    {
        lock<mutex> guard{gate_mutex};
        release = true;
    }
    gate.notify_all();

    EXPECT_THROW(queued.future.get(), exception);
    EXPECT_FALSE(ran.load());
    EXPECT_EQ(first.future.get(), 1);
    EXPECT_EQ(queued.task_info->status.load(), task_info::status::cancelled);
    pool.stop();
}

TEST(ThreadPool, Statistics) {
    thread_pool pool;
    pool.start(2);
    auto res = pool.submit_task([] { return 0; });
    res.future.get();
    auto stats = pool.stop();
    EXPECT_GT(stats.total_threads, 0u);
    EXPECT_GT(stats.total_completed, 0u);
}

TEST(ThreadPool, ModeFixed) {
    thread_pool pool;
    EXPECT_TRUE(pool.set_mode(thread_pool::pool_mode::fixed));
    pool.start(2);
    EXPECT_EQ(pool.mode(), thread_pool::pool_mode::fixed);
    pool.stop();
}

TEST(ThreadPool, ModeCached) {
    thread_pool pool;
    EXPECT_TRUE(pool.set_mode(thread_pool::pool_mode::cached));
    pool.start(1);
    EXPECT_EQ(pool.mode(), thread_pool::pool_mode::cached);
    pool.stop();
}

TEST(ThreadPool, SetStealStrategy) {
    thread_pool pool;
    EXPECT_TRUE(pool.set_steal_mode(local_queue::steal_strategy::single, 1));
    pool.start(2);
    auto res = pool.submit_task([] { return 1; });
    EXPECT_EQ(res.future.get(), 1);
    pool.stop();
}

TEST(ThreadPool, TaskThresholdRejection) {
    thread_pool pool;
    pool.set_task_threshold(1);
    pool.start(1);
    atomic<bool> started{false};
    auto res1 = pool.submit_task([&] {
        started.store(true);
        this_thread::sleep_for(2000_ms);
    });
    while (!started.load()) {
        this_thread::yield();
    }
    auto res2 = pool.submit_task([] { return 2; });
    auto res3 = pool.submit_task([] { return 3; });
    EXPECT_TRUE(res3.task_info && res3.task_info->is_finished());
    EXPECT_EQ(res3.task_info->status.load(), task_info::status::failed);
    res1.future.get();
    EXPECT_EQ(res2.future.get(), 2);
    pool.stop();
}

TEST(ThreadPool, WaitMultipleFutures) {
    thread_pool pool;
    pool.start(2);
    auto f1 = pool.submit_task([] { return 10; });
    auto f2 = pool.submit_task([] { return 20; });
    auto results = thread_pool::wait(move(f1.future), move(f2.future));
    EXPECT_EQ(get<0>(results), 10);
    EXPECT_EQ(get<1>(results), 20);
    pool.stop();
}

namespace {
    bool wait_until_true(const function<bool()>& predicate, const int64_t timeout_ms = 5000) {
        const auto deadline = steady_clock::now() + milliseconds(timeout_ms);
        while (steady_clock::now() < deadline) {
            if (predicate()) {
                return true;
            }
            this_thread::sleep_for(1_ms);
        }
        return predicate();
    }
} // namespace

TEST(ThreadPool, PostTaskRunsWithoutFuture) {
    thread_pool pool;
    pool.start(2);

    atomic<int> counter{0};
    for (int i = 0; i < 64; ++i) {
        pool.post_task([&counter] { counter.fetch_add(1); });
    }

    EXPECT_TRUE(wait_until_true([&counter] { return counter.load() == 64; }));
    EXPECT_EQ(counter.load(), 64);
    pool.stop();
}

TEST(ThreadPool, PostTaskWithPriorityRunsBothClasses) {
    thread_pool pool;
    pool.start(2);

    atomic<int> low{0};
    atomic<int> high{0};
    for (int i = 0; i < 16; ++i) {
        pool.post_task(static_cast<thread_pool::priority_type>(0), [&low] { low.fetch_add(1); });
        pool.post_task(static_cast<thread_pool::priority_type>(1), [&high] { high.fetch_add(1); });
    }

    EXPECT_TRUE(wait_until_true([&] { return low.load() == 16 && high.load() == 16; }));
    EXPECT_EQ(low.load(), 16);
    EXPECT_EQ(high.load(), 16);
    pool.stop();
}

TEST(ThreadPool, PostTaskFromWorkerRunsNestedTask) {
    thread_pool pool;
    pool.start(2);

    atomic<bool> nested_ran{false};
    auto outer = pool.submit_task([&pool, &nested_ran] { pool.post_task([&nested_ran] { nested_ran.store(true); }); });
    outer.future.get();

    EXPECT_TRUE(wait_until_true([&nested_ran] { return nested_ran.load(); }));
    pool.stop();
}

TEST(ThreadPool, PostTaskBeforeStartIsIgnored) {
    thread_pool pool;
    atomic<int> counter{0};
    pool.post_task([&counter] { counter.fetch_add(1); });
    EXPECT_EQ(counter.load(), 0);
}

TEST(ThreadPool, SubmitBeforeStartFailsGracefully) {
    thread_pool pool;
    auto res = pool.submit_task([] { return 1; });
    ASSERT_TRUE(res.task_info != nullptr);
    EXPECT_TRUE(res.task_info->is_finished());
    EXPECT_EQ(res.task_info->status.load(), task_info::status::failed);
}

TEST(ThreadPool, SubmitAfterStopThenRestartWorks) {
    thread_pool pool;
    pool.start(2);

    auto res = pool.submit_after(10, [] { return 7; });
    EXPECT_EQ(res.future.get(), 7);
    pool.stop();

    EXPECT_TRUE(pool.start(2));
    auto again = pool.submit_after(10, [] { return 8; });
    EXPECT_EQ(again.future.get(), 8);
    pool.stop();
}

TEST(ThreadPool, TaskInfoTracksCompletion) {
    thread_pool pool;
    pool.start(1);

    auto res = pool.submit_task([] { return 42; });
    EXPECT_EQ(res.future.get(), 42);
    ASSERT_TRUE(res.task_info != nullptr);
    EXPECT_TRUE(res.task_info->is_finished());
    EXPECT_EQ(res.task_info->status.load(), task_info::status::completed);
    EXPECT_GT(res.task_info->submit_time.to_int64(), 0);
    EXPECT_GT(res.task_info->finish_time.to_int64(), 0);
    EXPECT_EQ(res.task_info->id, 0u);
    pool.stop();
}

TEST(ThreadPool, TaskTrackingDisabledStillRunsTasks) {
    thread_pool pool;
    EXPECT_TRUE(pool.task_tracking());
    pool.set_task_tracking(false);
    EXPECT_FALSE(pool.task_tracking());
    pool.start(2);

    auto res = pool.submit_task([] { return 5; });
    EXPECT_EQ(res.future.get(), 5);
    EXPECT_TRUE(res.task_info != nullptr);
    EXPECT_FALSE(res.task_info->is_finished());
    pool.stop();
}

TEST(ThreadPool, TaskTrackingCanBeToggledWhileRunning) {
    thread_pool pool;
    pool.start(2);

    auto first = pool.submit_task([] { return 1; });
    EXPECT_EQ(first.future.get(), 1);

    pool.set_task_tracking(false);
    auto second = pool.submit_task([] { return 2; });
    EXPECT_EQ(second.future.get(), 2);

    pool.set_task_tracking(true);
    auto third = pool.submit_task([] { return 3; });
    EXPECT_EQ(third.future.get(), 3);
    EXPECT_TRUE(third.task_info->is_finished());

    pool.stop();
}

TEST(ThreadPool, StatisticsCountsAllCompletedTasks) {
    thread_pool pool;
    pool.start(4);

    vector<future<void>> futures;
    futures.reserve(512);
    for (int i = 0; i < 512; ++i) {
        auto res = pool.submit_task([] {});
        futures.push_back(move(res.future));
    }
    for (auto& f: futures) {
        f.get();
    }

    EXPECT_TRUE(wait_until_true([&pool] { return pool.statistics().total_completed >= 512U; }, 1000));
    const auto stats = pool.statistics();
    EXPECT_GE(stats.total_completed, 512u);
    EXPECT_EQ(stats.total_submitted, 512u);
    EXPECT_EQ(stats.queue_size, 0u);
    pool.stop();
}

TEST(ThreadPool, WorkerSurvivesTaskException) {
    thread_pool pool;
    pool.start(2);

    auto failing = pool.submit_task([]() -> int { throw value_exception("boom"); });
    EXPECT_THROW(failing.future.get(), exception);
    EXPECT_EQ(failing.task_info->status.load(), task_info::status::failed);

    auto ok = pool.submit_task([] { return 3; });
    EXPECT_EQ(ok.future.get(), 3);

    pool.stop();
}

TEST(ThreadPool, IdlePoolPicksUpWorkAfterWorkersPark) {
    thread_pool pool;
    pool.start(4);

    this_thread::sleep_for(200_ms);

    for (int round = 0; round < 4; ++round) {
        auto res = pool.submit_task([] { return 9; });
        EXPECT_EQ(res.future.get(), 9);
        this_thread::sleep_for(50_ms);
    }

    pool.stop();
}

TEST(ThreadPool, HighPriorityRunsBeforeLowPriority) {
    const size_t thread_count = min<size_t>(4, thread_pool::max_thread_threshold());
    constexpr int64_t high_count = 100;
    constexpr int64_t low_count = 100;

    thread_pool pool;
    pool.start(thread_count);

    atomic<bool> gate{false};
    atomic<int64_t> gate_engaged{0};
    vector<future<void>> futures;

    for (size_t i = 0; i < thread_count; ++i) {
        auto res = pool.submit_task([&gate, &gate_engaged] {
            gate_engaged.fetch_add(1, memory_order_release);
            while (!gate.load(memory_order_acquire)) {
                this_thread::yield();
            }
        });
        futures.push_back(move(res.future));
    }

    EXPECT_TRUE(wait_until_true(
            [&gate_engaged, thread_count] { return gate_engaged.load() == static_cast<int64_t>(thread_count); }));

    atomic<int64_t> high_done{0};
    atomic<int64_t> low_before_high{0};

    for (int64_t i = 0; i < high_count; ++i) {
        auto res = pool.submit_task(static_cast<thread_pool::priority_type>(1),
                                    [&high_done] { high_done.fetch_add(1, memory_order_acq_rel); });
        futures.push_back(move(res.future));
    }
    for (int64_t i = 0; i < low_count; ++i) {
        auto res = pool.submit_task([&high_done, &low_before_high] {
            if (high_done.load(memory_order_acquire) < high_count) {
                low_before_high.fetch_add(1, memory_order_relaxed);
            }
        });
        futures.push_back(move(res.future));
    }

    gate.store(true, memory_order_release);
    for (auto& f: futures) {
        f.get();
    }

    EXPECT_EQ(gate_engaged.load(), static_cast<int64_t>(thread_count));
    EXPECT_EQ(high_done.load(), high_count);
    EXPECT_LE(low_before_high.load(), static_cast<int64_t>(thread_count));
    pool.stop();
}

TEST(ThreadPool, CachedModeScalesWithBacklog) {
    thread_pool pool;
    pool.set_mode(thread_pool::pool_mode::cached);
    if (pool.max_thread_threshold() <= 2U) {
        GTEST_SKIP() << "requires more than two CPUs";
    }
    EXPECT_GT(pool.max_thread_threshold(), 2u);
    EXPECT_TRUE(pool.set_thread_threshold(8));
    pool.start(1);
    EXPECT_FALSE(pool.set_thread_threshold(16));
    EXPECT_EQ(pool.mode(), thread_pool::pool_mode::cached);

    vector<future<void>> futures;
    futures.reserve(64);
    for (int i = 0; i < 64; ++i) {
        auto res = pool.submit_task([] { this_thread::sleep_for(10_ms); });
        futures.push_back(move(res.future));
    }

    bool scaled = wait_until_true([&pool] { return pool.statistics().total_threads > 1; }, 2000);
    for (auto& f: futures) {
        f.get();
    }
    EXPECT_TRUE(scaled);
    pool.stop();
}

TEST(ThreadPool, WarmupWindowConfiguration) {
    thread_pool pool;
    EXPECT_EQ(pool.warmup_window().count(), 200);

    EXPECT_TRUE(pool.set_warmup_window(0));
    EXPECT_EQ(pool.warmup_window().count(), 0);
    EXPECT_TRUE(pool.set_warmup_window(-10));
    EXPECT_EQ(pool.warmup_window().count(), 0);
    EXPECT_TRUE(pool.set_warmup_window(500));
    EXPECT_EQ(pool.warmup_window().count(), 500);

    pool.start(2);
    EXPECT_FALSE(pool.set_warmup_window(100));
    EXPECT_EQ(pool.warmup_window().count(), 500);
    pool.stop();
}

TEST(ThreadPool, CpuAffinityConfiguration) {
    thread_pool pool;
    EXPECT_FALSE(pool.cpu_affinity());
    EXPECT_TRUE(pool.set_cpu_affinity(true));
    EXPECT_TRUE(pool.cpu_affinity());

    pool.start(2);
    EXPECT_FALSE(pool.set_cpu_affinity(false));
    EXPECT_TRUE(pool.cpu_affinity());

    auto res = pool.submit_task([] { return 4; });
    EXPECT_EQ(res.future.get(), 4);
    pool.stop();

    EXPECT_TRUE(pool.set_cpu_affinity(false));
    EXPECT_FALSE(pool.cpu_affinity());
}

TEST(ThreadPool, StealModeRejectedWhileRunning) {
    thread_pool pool;
    EXPECT_TRUE(pool.set_steal_mode(local_queue::steal_strategy::adaptive, 4));
    pool.start(2);
    EXPECT_FALSE(pool.set_steal_mode(local_queue::steal_strategy::single, 1));
    pool.stop();
}

TEST(ThreadPool, DelayAccuracyStaysBoundedWithWarmup) {
    thread_pool pool;
    EXPECT_TRUE(pool.set_warmup_window(200));
    pool.start(4);

    auto warmup = pool.submit_after(5, [] { return 0; });
    EXPECT_EQ(warmup.future.get(), 0);

    constexpr int64_t delay_ms = 20;
    const auto start = steady_clock::now();
    auto res = pool.submit_after(delay_ms, [] { return 1; });
    EXPECT_EQ(res.future.get(), 1);
    const auto elapsed = time_cast<microseconds>(steady_clock::now() - start).count();

    EXPECT_GE(elapsed, delay_ms * 1000 - 1000);
    EXPECT_LE(elapsed, delay_ms * 1000 + 250000);
    pool.stop();
}

TEST(ThreadPool, NestedFanOutCompletesAllChildren) {
    thread_pool pool;
    pool.start(4);

    constexpr int64_t root_count = 8;
    constexpr int64_t children = 16;
    atomic<int64_t> children_done{0};

    vector<vector<future<void>>> child_futures(root_count);
    for (auto& slot: child_futures) {
        slot.reserve(children);
    }

    vector<future<void>> root_futures;
    root_futures.reserve(root_count);
    for (int64_t r = 0; r < root_count; ++r) {
        auto& slot = child_futures[static_cast<size_t>(r)];
        auto res = pool.submit_task([&pool, &slot, &children_done] {
            for (int64_t c = 0; c < children; ++c) {
                auto child = pool.submit_task([&children_done] { children_done.fetch_add(1, memory_order_relaxed); });
                slot.push_back(move(child.future));
            }
        });
        root_futures.push_back(move(res.future));
    }

    for (auto& f: root_futures) {
        f.get();
    }
    for (auto& slot: child_futures) {
        for (auto& f: slot) {
            f.get();
        }
    }

    EXPECT_EQ(children_done.load(), root_count * children);
    EXPECT_TRUE(wait_until_true(
            [&pool, root_count, children] {
                return pool.statistics().total_completed >= static_cast<size_t>(root_count * children);
            },
            1000));
    const auto stats = pool.statistics();
    EXPECT_GE(stats.total_completed, static_cast<size_t>(root_count * children));
    pool.stop();
}

TEST(WorkerContext, ResetClearsAllState) {
    worker_context ctx;
    ctx.id = 7;
    ctx.consecutive_idle_count = 9;
    ctx.cpu_core = 3;
    ctx.numa_node = 1;
    ctx.attached.store(true);
    ctx.published_size.store(5);
    ctx.retire.store(true);
    ctx.completed.store(11);
    ctx.stolen.store(2);
    ctx.failed.store(1);
    ctx.steal_signalled = true;
    ctx.spin_budget = 256;
    ctx.idle_counted = true;

    ctx.reset();

    EXPECT_EQ(ctx.id, 0u);
    EXPECT_EQ(ctx.consecutive_idle_count, 0u);
    EXPECT_EQ(ctx.cpu_core, 0u);
    EXPECT_EQ(ctx.numa_node, 0u);
    EXPECT_FALSE(ctx.attached.load());
    EXPECT_EQ(ctx.published_size.load(), 0u);
    EXPECT_FALSE(ctx.retire.load());
    EXPECT_EQ(ctx.completed.load(), 0u);
    EXPECT_EQ(ctx.stolen.load(), 0u);
    EXPECT_EQ(ctx.failed.load(), 0u);
    EXPECT_FALSE(ctx.steal_signalled);
    EXPECT_EQ(ctx.spin_budget, 64u);
    EXPECT_FALSE(ctx.idle_counted);
}

TEST(ThreadPoolTimerScheduler, SpinWindowConfiguration) {
    thread_pool::timer_scheduler timer;
    EXPECT_EQ(time_cast<microseconds>(timer.spin_window()).count(), 100);

    timer.set_spin_window(microseconds(0));
    EXPECT_EQ(timer.spin_window().count(), 0);

    timer.set_spin_window(microseconds(500));
    EXPECT_EQ(time_cast<microseconds>(timer.spin_window()).count(), 500);

    atomic<bool> fired{false};
    promise<void> done;
    auto fut = done.get_future();
    const auto start = steady_clock::now();
    timer.add_task(steady_clock::now() + 5_ms, [&fired, &done] {
        fired.store(true);
        done.set_value();
    });
    fut.get();

    EXPECT_TRUE(fired.load());
    const auto elapsed = time_cast<microseconds>(steady_clock::now() - start).count();
    EXPECT_GE(elapsed, 4000);
    EXPECT_LE(elapsed, 50000);
}

TEST(ThreadPool, WaitForReturnsTaskValue) {
    thread_pool pool;
    pool.start(2);
    auto result = pool.submit_task([] { return 21 * 2; });
    EXPECT_EQ(pool.wait_for(result.future), 42);
    pool.stop();
}

TEST(ThreadPool, WaitForFromNonWorkerThreadWaitsNormally) {
    thread_pool pool;
    pool.start(2);
    auto result = pool.submit_task([] { return 7; });
    EXPECT_EQ(pool.wait_for(result.future), 7);
    auto second = pool.submit_task([] { return 9; });
    EXPECT_EQ(pool.wait_for(second.future), 9);
    pool.stop();
}

TEST(ThreadPool, WaitForAllAssistsWhileWaitingForChildren) {
    constexpr int64_t root_count = 8;
    constexpr int64_t children_per_root = 4;

    thread_pool pool;
    pool.start(4);

    atomic<int64_t> children_done{0};
    vector<future<void>> roots;
    for (int64_t r = 0; r < root_count; ++r) {
        auto root = pool.submit_task([&pool, &children_done] {
            vector<future<void>> children;
            for (int64_t c = 0; c < children_per_root; ++c) {
                children.push_back(pool.submit_task([&children_done] {
                                           children_done.fetch_add(1, memory_order_acq_rel);
                                       }).future);
            }
            pool.wait_for_all(children.begin(), children.end());
        });
        roots.push_back(move(root.future));
    }

    const auto deadline = steady_clock::now() + seconds(10);
    while (children_done.load(memory_order_acquire) != root_count * children_per_root &&
           steady_clock::now() < deadline) {
        this_thread::yield();
    }
    EXPECT_EQ(children_done.load(memory_order_acquire), root_count * children_per_root);

    for (auto& f: roots) {
        f.get();
    }
    pool.stop();
}
