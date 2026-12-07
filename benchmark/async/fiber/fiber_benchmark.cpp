#include <NeForce/core/async/coroutine/fiber/context.hpp>
#include <NeForce/core/async/coroutine/fiber/fiber_frame.hpp>
#include <NeForce/core/async/coroutine/fiber/stack.hpp>
#include <NeForce/core/async/coroutine/fiber/task.hpp>
#include <NeForce/core/async/coroutine/task.hpp>
#include <benchmark/benchmark.h>
using namespace neforce;

namespace {
    constexpr int switch_batch = 1000;

    void suspend_loop() {
        for (;;) {
            fiber::context::suspend();
        }
    }

    task<int> noop_child() { co_return 1; }

    task<int> await_chain() {
        int sum = 0;
        for (int i = 0; i < switch_batch; ++i) {
            sum += co_await noop_child();
        }
        co_return sum;
    }
} // namespace


static void BM_Fiber_ContextSwitch(benchmark::State& state) {
    fiber::context ctx = fiber::context::make(&suspend_loop, 64UL * 1024UL);
    for (auto _: state) {
        for (int i = 0; i < switch_batch; ++i) {
            ctx.resume();
        }
    }
    state.SetItemsProcessed(state.iterations() * switch_batch);
}

BENCHMARK(BM_Fiber_ContextSwitch)->Unit(benchmark::kNanosecond)->UseRealTime();

static void BM_Fiber_TaskRun(benchmark::State& state) {
    for (auto _: state) {
        auto task = fiber::run<int>([] { return 1; });
        benchmark::DoNotOptimize(fiber::sync_wait(move(task)));
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_Fiber_TaskRun)->Unit(benchmark::kNanosecond)->UseRealTime();

static void BM_Fiber_StackAlloc(benchmark::State& state) {
    fiber::virtual_stack_allocator allocator;
    for (auto _: state) {
        const fiber::stack_block block = allocator.allocate(256UL * 1024UL);
        allocator.release(block);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_Fiber_StackAlloc)->Unit(benchmark::kNanosecond)->UseRealTime();

static void BM_Cxx20Coroutine_AwaitSwitch(benchmark::State& state) {
    for (auto _: state) {
        auto chain = await_chain();
        benchmark::DoNotOptimize(sync_wait(move(chain)));
    }
    state.SetItemsProcessed(state.iterations() * switch_batch);
}

BENCHMARK(BM_Cxx20Coroutine_AwaitSwitch)->Unit(benchmark::kNanosecond)->UseRealTime();

static void BM_Cxx20Coroutine_TaskRun(benchmark::State& state) {
    for (auto _: state) {
        auto single = noop_child();
        benchmark::DoNotOptimize(sync_wait(move(single)));
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_Cxx20Coroutine_TaskRun)->Unit(benchmark::kNanosecond)->UseRealTime();

BENCHMARK_MAIN();
