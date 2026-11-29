#include <NeForce/core/async/coroutine/task.hpp>
#include <NeForce/core/async/coroutine/timer.hpp>
#include <NeForce/core/async/execution/thread_pool.hpp>
#include <benchmark/benchmark.h>
using namespace neforce;

namespace {
    task<int> noop_child() { co_return 1; }

    task<int> noop_chain() {
        int sum = 0;
        for (int i = 0; i < 1000; ++i) {
            sum += co_await noop_child();
        }
        co_return sum;
    }

    task<int> yield_chain() {
        for (int i = 0; i < 100; ++i) {
            co_await yield();
        }
        co_return 1;
    }
} // namespace

static void BM_Coroutine_NoopTask(benchmark::State& state) {
    for (auto _: state) {
        auto task = noop_chain();
        benchmark::DoNotOptimize(sync_wait(_NEFORCE move(task)));
    }
    state.SetItemsProcessed(state.iterations() * 1000);
}
BENCHMARK(BM_Coroutine_NoopTask)->Unit(benchmark::kNanosecond)->UseRealTime();

static void BM_Coroutine_YieldRoundTrip(benchmark::State& state) {
    thread_pool pool;
    if (!pool.start(1)) {
        state.SkipWithError("thread_pool start failed");
        return;
    }
    const auto executor = any_executor(pool.get_executor());
    for (auto _: state) {
        auto task = spawn(executor, yield_chain());
        benchmark::DoNotOptimize(sync_wait(_NEFORCE move(task)));
    }
    static_cast<void>(pool.stop());
    state.SetItemsProcessed(state.iterations() * 100);
}
BENCHMARK(BM_Coroutine_YieldRoundTrip)->Unit(benchmark::kNanosecond)->UseRealTime();

BENCHMARK_MAIN();
