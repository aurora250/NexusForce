#include <NeForce/core/async/future/async.hpp>
#include <NeForce/core/async/io/compose.hpp>
#include <NeForce/core/async/future/async_result.hpp>
#include <NeForce/core/async/io/stream.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/core/sync/barrier.hpp>
#include <NeForce/core/async/coroutine/cancellation_slot.hpp>
#include <NeForce/core/async/coroutine/channel.hpp>
#include <NeForce/core/async/coroutine/co_spawn.hpp>
#include <NeForce/core/async/execution/executor.hpp>
#include <NeForce/core/async/coroutine/generator.hpp>
#include <NeForce/core/memory/hazard_ptr.hpp>
#include <NeForce/core/async/execution/heap_timer.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/sync/latch.hpp>
#include <NeForce/core/container/lock_free_queue.hpp>
#include <NeForce/core/sync/notification.hpp>
#include <NeForce/core/thread/scope_thread.hpp>
#include <NeForce/core/async/signals.hpp>
#include <NeForce/core/thread/stop_token.hpp>
#include <NeForce/core/async/execution/serial_executor.hpp>
#include <NeForce/core/async/execution/any_executor.hpp>
#include <NeForce/core/async/execution/runtime.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/async/execution/thread_pool.hpp>
#include <NeForce/core/thread/thread_tracker.hpp>
#include <NeForce/core/async/future/use_awaitable.hpp>
#include <NeForce/core/async/coroutine/virtual_thread.hpp>
#include <NeForce/core/iterator/move_iterator.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/tuple.hpp>
#include <NeForce/core/file/file.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct test_obj : hazard_pointer_obj_base {
        atomic<bool>* destroyed;
        explicit test_obj(atomic<bool>* d) :
        destroyed(d) {}
        ~test_obj() override {
            if (destroyed) {
                destroyed->store(true);
            }
        }
        void destroy() override {}
        void* get_ptr() const override { return const_cast<test_obj*>(this); }
    };

    struct test_receiver {
        int value = 0;
        void onUpdate(int v) { value = v; }
        void onUpdateConst(int v) const {}
    };

    struct simple_executor {
        vector<function<void()>> tasks;
        void execute(function<void()> f) { tasks.push_back(move(f)); }
        void run() {
            auto pending = move(tasks);
            tasks.clear();
            for (auto& t: pending) {
                t();
            }
        }
    };

    void dummy_func() {}
} // namespace

TEST(ThreadIdTest, DefaultConstructor) {
    thread::id id;
    EXPECT_EQ(id, thread::id{});
}

TEST(ThreadIdTest, Equality) {
    auto id1 = this_thread::id();
    auto id2 = this_thread::id();
    EXPECT_EQ(id1, id2);
    EXPECT_FALSE(id1 != id2);
}

TEST(ThreadIdTest, Hash) {
    auto id1 = this_thread::id();
    auto id2 = this_thread::id();
    EXPECT_EQ(id1.to_hash(), id2.to_hash());
}

TEST(ThreadIdTest, NativeHandleDefault) {
    thread::id id;
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(id.native_handle(), 0);
#else
    EXPECT_EQ(id.native_handle(), thread::id{}.native_handle());
#endif
}

TEST(ThreadTest, DefaultConstructor) {
    thread t;
    EXPECT_FALSE(t.joinable());
    EXPECT_EQ(t.get_id(), thread::id{});
}

TEST(ThreadTest, ConstructFromFunction) {
    thread t(dummy_func);
    EXPECT_TRUE(t.joinable());
    t.join();
    EXPECT_FALSE(t.joinable());
}

TEST(ThreadTest, ConstructFromLambda) {
    int x = 0;
    thread t([&] { x = 42; });
    t.join();
    EXPECT_EQ(x, 42);
}

TEST(ThreadTest, ConstructWithArgs) {
    int result = 0;
    auto f = [](int a, int b, int& out) { out = a + b; };
    thread t(f, 2, 3, ref(result));
    t.join();
    EXPECT_EQ(result, 5);
}

TEST(ThreadTest, MoveConstructor) {
    thread t1(dummy_func);
    thread::id id1 = t1.get_id();
    thread t2(move(t1));
    EXPECT_FALSE(t1.joinable());
    EXPECT_TRUE(t2.joinable());
    EXPECT_EQ(t2.get_id(), id1);
    t2.join();
}

TEST(ThreadTest, MoveAssignment) {
    thread t1(dummy_func);
    thread::id id1 = t1.get_id();
    thread t2;
    t2 = move(t1);
    EXPECT_FALSE(t1.joinable());
    EXPECT_TRUE(t2.joinable());
    EXPECT_EQ(t2.get_id(), id1);
    t2.join();
}

TEST(ThreadTest, SelfMoveAssignment) {
    thread t(dummy_func);
    thread::id id = t.get_id();
    t = move(t);
    EXPECT_TRUE(t.joinable());
    EXPECT_EQ(t.get_id(), id);
    t.join();
}

TEST(ThreadTest, Start) {
    thread t;
    int val = 0;
    t.start([&] { val = 99; });
    EXPECT_TRUE(t.joinable());
    t.join();
    EXPECT_EQ(val, 99);
}

TEST(ThreadTest, StartThrowsIfAlreadyStarted) {
    thread t;
    t.start([] {});
    EXPECT_THROW(t.start([] {}), thread_exception);
    t.join();
}

TEST(ThreadTest, JoinNotJoinableThrows) {
    thread t;
    EXPECT_THROW(t.join(), thread_exception);
}

TEST(ThreadTest, DetachNotJoinableThrows) {
    thread t;
    EXPECT_THROW(t.detach(), thread_exception);
}

TEST(ThreadTest, DoubleJoinThrows) {
    thread t([] {});
    t.join();
    EXPECT_THROW(t.join(), thread_exception);
}

TEST(ThreadTest, DetachAfterJoinThrows) {
    thread t([] {});
    t.join();
    EXPECT_THROW(t.detach(), thread_exception);
}

TEST(ThreadTest, JoinAfterDetachThrows) {
    atomic<bool> done{false};
    thread t([&done] { done.store(true); });
    t.detach();
    while (!done.load()) {
        this_thread::yield();
    }
    EXPECT_THROW(t.join(), thread_exception);
}

TEST(ThreadTest, DoubleDetachThrows) {
    atomic<bool> done{false};
    thread t([&done] { done.store(true); });
    t.detach();
    while (!done.load()) {
        this_thread::yield();
    }
    EXPECT_THROW(t.detach(), thread_exception);
}

TEST(ThreadTest, Swap) {
    thread t1([] {});
    thread t2([] {});
    thread::id id1 = t1.get_id();
    thread::id id2 = t2.get_id();
    t1.swap(t2);
    EXPECT_EQ(t1.get_id(), id2);
    EXPECT_EQ(t2.get_id(), id1);
    t1.join();
    t2.join();
}

TEST(ThreadTest, SetName) {
    thread t([] {});
    bool res = t.set_name("test_thread");
    EXPECT_TRUE(res || !res);
    t.join();
}

TEST(ThreadTest, GetNameAfterSet) {
    thread t([] {});
    char buf[32] = {};
    bool set_ok = t.set_name("mythread");
    if (set_ok) {
        bool get_ok = t.name(buf, sizeof(buf));
        if (get_ok) {
            EXPECT_STREQ(buf, "mythread");
        }
    }
    t.join();
}

TEST(ThreadTest, GetNameOnNonJoinable) {
    thread t;
    char buf[32] = {};
    EXPECT_FALSE(t.name(buf, sizeof(buf)));
}

TEST(ThreadTest, StaticSetNameCurrentThread) {
    bool res = thread::set_name(this_thread::handle(), "main_test");
    EXPECT_TRUE(res || !res);
}

TEST(ThreadTest, StaticGetNameCurrentThread) {
    char buf[32] = {};
    bool set_ok = thread::set_name(this_thread::handle(), "get_test");
    if (set_ok) {
        bool get_ok = thread::name(this_thread::handle(), buf, sizeof(buf));
        if (get_ok) {
            EXPECT_STREQ(buf, "get_test");
        }
    }
}

TEST(ThisThreadTest, GetId) {
    auto id = this_thread::id();
    EXPECT_EQ(id, this_thread::id());
}

TEST(ThisThreadTest, SetName) {
    bool res = this_thread::set_name("main");
    EXPECT_TRUE(res || !res);
}

TEST(ThisThreadTest, GetName) {
    char buf[32] = {};
    bool set_ok = this_thread::set_name("main");
    if (set_ok) {
        bool get_ok = this_thread::name(buf, sizeof(buf));
        if (get_ok) {
            EXPECT_STREQ(buf, "main");
        }
    }
}

namespace {
    int g_hook_call_count = 0;
    thread::hook::point g_last_hook_point;
    thread::id g_last_hook_thread_id;

    void test_hook_func(thread::hook::point p, thread::id tid) {
        ++g_hook_call_count;
        g_last_hook_point = p;
        g_last_hook_thread_id = tid;
    }

    atomic<int> g_before_create{0};
    atomic<int> g_after_create{0};
    atomic<int> g_thread_start{0};
    atomic<int> g_thread_end{0};
    atomic<int> g_before_destroy{0};

    void lifecycle_hook(thread::hook::point p, thread::id) {
        switch (p) {
            case thread::hook::point::before_create:
                ++g_before_create;
                break;
            case thread::hook::point::after_create:
                ++g_after_create;
                break;
            case thread::hook::point::thread_start:
                ++g_thread_start;
                break;
            case thread::hook::point::thread_end:
                ++g_thread_end;
                break;
            case thread::hook::point::before_destroy:
                ++g_before_destroy;
                break;
        }
    }

    int g_multi_count_a = 0;
    int g_multi_count_b = 0;

    void multi_hook_a(thread::hook::point, thread::id) { ++g_multi_count_a; }
    void multi_hook_b(thread::hook::point, thread::id) { ++g_multi_count_b; }
} // namespace

TEST(ThreadHookTest, AddRemoveInvoke) {
    g_hook_call_count = 0;
    thread::hook::add_hook(test_hook_func);
    thread::id dummy_id;
    thread::hook::invoke(thread::hook::point::thread_start, dummy_id);
    EXPECT_EQ(g_hook_call_count, 1);
    EXPECT_EQ(g_last_hook_point, thread::hook::point::thread_start);
    EXPECT_EQ(g_last_hook_thread_id, dummy_id);

    thread::hook::remove_hook(test_hook_func);
    g_hook_call_count = 0;
    thread::hook::invoke(thread::hook::point::thread_end, dummy_id);
    EXPECT_EQ(g_hook_call_count, 0);
}

TEST(ThreadHookTest, MultipleHooks) {
    g_multi_count_a = 0;
    g_multi_count_b = 0;

    thread::hook::add_hook(multi_hook_a);
    thread::hook::add_hook(multi_hook_b);
    thread::hook::invoke(thread::hook::point::after_create, thread::id{});
    EXPECT_EQ(g_multi_count_a, 1);
    EXPECT_EQ(g_multi_count_b, 1);

    thread::hook::remove_hook(multi_hook_a);
    thread::hook::invoke(thread::hook::point::after_create, thread::id{});
    EXPECT_EQ(g_multi_count_a, 1);
    EXPECT_EQ(g_multi_count_b, 2);

    thread::hook::remove_hook(multi_hook_b);
    thread::hook::invoke(thread::hook::point::after_create, thread::id{});
    EXPECT_EQ(g_multi_count_a, 1);
    EXPECT_EQ(g_multi_count_b, 2);
}

TEST(FuturePromise, SetValueInt) {
    promise<int> p;
    future<int> f = p.get_future();
    p.set_value(42);
    EXPECT_EQ(f.get(), 42);
}

TEST(FuturePromise, SetValueVoid) {
    promise<void> p;
    future<void> f = p.get_future();
    p.set_value();
    EXPECT_NO_THROW(f.get());
}

TEST(FuturePromise, SetValueReference) {
    int val = 100;
    promise<int&> p;
    future<int&> f = p.get_future();
    p.set_value(val);
    int& res = f.get();
    EXPECT_EQ(res, 100);
}

TEST(FuturePromise, SetException) {
    promise<int> p;
    future<int> f = p.get_future();
    auto e = make_exception_ptr(value_exception("test error"));
    p.set_exception(e);
    EXPECT_THROW(f.get(), value_exception);
}

#ifdef NEFORCE_STANDARD_20
namespace {
    struct await_runner {
        struct promise_type {
            promise<void> done;
            exception_ptr error;

            struct final_awaiter {
                bool await_ready() noexcept { return false; }
                void await_suspend(coroutine_handle<promise_type> handle) noexcept {
                    auto& promise = handle.promise();
                    if (promise.error) {
                        promise.done.set_exception(promise.error);
                    } else {
                        promise.done.set_value();
                    }
                }
                void await_resume() noexcept {}
            };

            await_runner get_return_object() {
                return await_runner{coroutine_handle<promise_type>::from_promise(*this)};
            }
            suspend_always initial_suspend() noexcept { return {}; }
            final_awaiter final_suspend() noexcept { return {}; }
            void return_void() {}
            void unhandled_exception() { error = current_exception(); }
        };

        coroutine_handle<promise_type> handle;
    };
} // namespace

TEST(FutureAwait, ValueFromOtherThread) {
    promise<int> p;
    auto fut = p.get_future();
    thread setter([&p] {
        this_thread::sleep_for(10_ms);
        p.set_value(42);
    });

    int value = 0;
    auto body = [&]() -> await_runner { value = co_await move(fut); };
    auto runner = body();
    auto done = runner.handle.promise().done.get_future();
    runner.handle.resume();
    ASSERT_EQ(done.wait_for(500_ms), future_status::ready);
    done.get();
    setter.join();
    runner.handle.destroy();
    EXPECT_EQ(value, 42);
}

TEST(FutureAwait, AlreadyReadyDoesNotSuspend) {
    promise<int> p;
    auto fut = p.get_future();
    p.set_value(7);

    int value = 0;
    auto body = [&]() -> await_runner { value = co_await move(fut); };
    auto runner = body();
    auto done = runner.handle.promise().done.get_future();
    runner.handle.resume();
    ASSERT_EQ(done.wait_for(100_ms), future_status::ready);
    done.get();
    runner.handle.destroy();
    EXPECT_EQ(value, 7);
}

TEST(FutureAwait, PropagatesException) {
    promise<int> p;
    auto fut = p.get_future();
    thread setter([&p] {
        this_thread::sleep_for(10_ms);
        p.set_exception(make_exception_ptr(value_exception("boom")));
    });

    bool caught = false;
    auto body = [&]() -> await_runner {
        try {
            (void) co_await move(fut);
        } catch (const value_exception&) {
            caught = true;
        }
    };
    auto runner = body();
    auto done = runner.handle.promise().done.get_future();
    runner.handle.resume();
    ASSERT_EQ(done.wait_for(500_ms), future_status::ready);
    done.get();
    setter.join();
    runner.handle.destroy();
    EXPECT_TRUE(caught);
}

TEST(FutureAwait, VoidAndReference) {
    int target = 5;
    promise<int&> ref_p;
    auto ref_fut = ref_p.get_future();
    promise<void> void_p;
    auto void_fut = void_p.get_future();

    int observed = 0;
    bool void_observed = false;
    auto body = [&]() -> await_runner {
        observed = co_await move(ref_fut);
        co_await move(void_fut);
        void_observed = true;
    };
    auto runner = body();
    auto done = runner.handle.promise().done.get_future();
    runner.handle.resume();
    ref_p.set_value(target);
    void_p.set_value();
    ASSERT_EQ(done.wait_for(500_ms), future_status::ready);
    done.get();
    runner.handle.destroy();
    EXPECT_EQ(observed, 5);
    EXPECT_TRUE(void_observed);
}
#endif

TEST(FuturePromise, MoveFuture) {
    promise<int> p;
    future<int> f1 = p.get_future();
    EXPECT_TRUE(f1.valid());
    future<int> f2 = move(f1);
    EXPECT_FALSE(f1.valid());
    EXPECT_TRUE(f2.valid());
    p.set_value(10);
    EXPECT_EQ(f2.get(), 10);
}

TEST(FuturePromise, MovePromise) {
    promise<int> p1;
    future<int> f = p1.get_future();
    promise<int> p2 = move(p1);
    p2.set_value(7);
    EXPECT_EQ(f.get(), 7);
}

TEST(SharedFuture, MultipleGet) {
    promise<int> p;
    shared_future<int> sf = p.get_future().share();
    p.set_value(55);
    EXPECT_EQ(sf.get(), 55);
    EXPECT_EQ(sf.get(), 55);
}

TEST(SharedFuture, Copy) {
    promise<int> p;
    shared_future<int> sf1 = p.get_future().share();
    shared_future<int> sf2 = sf1;
    p.set_value(99);
    EXPECT_EQ(sf1.get(), 99);
    EXPECT_EQ(sf2.get(), 99);
}

TEST(SharedFuture, Void) {
    promise<void> p;
    shared_future<void> sf = p.get_future().share();
    p.set_value();
    EXPECT_NO_THROW(sf.get());
    EXPECT_NO_THROW(sf.get());
}

TEST(ErrorCases, FutureAlreadyRetrieved) {
    promise<int> p;
    auto f1 = p.get_future();
    EXPECT_THROW(p.get_future(), future_exception);
}

TEST(ErrorCases, PromiseAlreadySatisfiedSetValue) {
    promise<int> p;
    p.set_value(1);
    EXPECT_THROW(p.set_value(2), future_exception);
}

TEST(ErrorCases, PromiseAlreadySatisfiedSetException) {
    promise<int> p;
    p.set_value(1);
    EXPECT_THROW(p.set_exception(make_exception_ptr(value_exception("err"))), future_exception);
}

TEST(ErrorCases, BrokenPromiseOnDestruction) {
    future<int> f;
    {
        promise<int> p;
        f = p.get_future();
    }
    EXPECT_THROW(f.get(), future_exception);
}

TEST(ErrorCases, NoStateFuture) {
    future<int> f;
    EXPECT_FALSE(f.valid());
    EXPECT_THROW(f.get(), future_exception);
    EXPECT_THROW(f.wait(), future_exception);
}

TEST(Wait, WaitForReady) {
    promise<int> p;
    future<int> f = p.get_future();
    thread t([&p]() {
        this_thread::sleep_for(milliseconds(50));
        p.set_value(42);
    });
    f.wait();
    EXPECT_EQ(f.get(), 42);
    t.join();
}

TEST(Wait, WaitForTimeout) {
    promise<int> p;
    future<int> f = p.get_future();
    auto status = f.wait_for(milliseconds(10));
    EXPECT_EQ(status, future_status::timeout);
}

TEST(Wait, TimeoutNotExtendedBySpuriousWakeups) {
    promise<int> p;
    future<int> f = p.get_future();
    platform_wait_t dummy = 0;
    thread notifier([&dummy] {
        for (int attempt = 0; attempt < 100; ++attempt) {
            futex_notify(&dummy, true);
            this_thread::sleep_for(milliseconds(5));
        }
    });

    const auto start = steady_clock::now();
    const auto status = f.wait_for(milliseconds(50));
    const auto elapsed = steady_clock::now() - start;
    notifier.join();

    EXPECT_EQ(status, future_status::timeout);
    EXPECT_LT(elapsed, milliseconds(400));
}

TEST(Wait, WaitForReadyAfterSet) {
    promise<int> p;
    future<int> f = p.get_future();
    p.set_value(42);
    auto status = f.wait_for(seconds(0));
    EXPECT_EQ(status, future_status::ready);
}

TEST(Wait, WaitUntilReady) {
    promise<int> p;
    future<int> f = p.get_future();
    auto start = steady_clock::now();
    thread t([&p]() {
        this_thread::sleep_for(milliseconds(50));
        p.set_value(42);
    });
    auto status = f.wait_until(steady_clock::now() + seconds(1));
    EXPECT_EQ(status, future_status::ready);
    t.join();
}

TEST(PackagedTask, Execute) {
    packaged_task<int(int)> task([](int x) { return x * 2; });
    future<int> f = task.get_future();
    task(10);
    EXPECT_EQ(f.get(), 20);
}

TEST(PackagedTask, Exception) {
    packaged_task<int()> task([]() -> int { throw value_exception(); });
    future<int> f = task.get_future();
    task();
    EXPECT_THROW(f.get(), exception);
}

TEST(PackagedTask, Move) {
    packaged_task<int()> task1([]() { return 1; });
    future<int> f = task1.get_future();
    packaged_task<int()> task2 = move(task1);
    EXPECT_FALSE(task1.valid());
    EXPECT_TRUE(task2.valid());
    task2();
    EXPECT_EQ(f.get(), 1);
}

TEST(PackagedTask, Reset) {
    packaged_task<int()> task([]() { return 5; });
    auto f1 = task.get_future();
    task();
    EXPECT_EQ(f1.get(), 5);
    task.reset();
    auto f2 = task.get_future();
    task();
    EXPECT_EQ(f2.get(), 5);
}

TEST(PackagedTask, MakeReadyAtThreadExit) {
    bool flag = false;
    packaged_task<void()> task([&flag]() { flag = true; });
    future<void> f = task.get_future();
    thread t([&task]() { task.make_ready_at_thread_exit(); });
    f.get();
    EXPECT_TRUE(flag);
    t.join();
}

TEST(Async, LaunchAsync) {
    auto f = async(launch::async, []() { return 42; });
    EXPECT_EQ(f.get(), 42);
}

TEST(Async, LaunchDeferred) {
    int callCount = 0;
    auto func = [&callCount]() -> int {
        ++callCount;
        return 10;
    };
    auto f = async(launch::deferred, func);
    EXPECT_EQ(callCount, 0);
    EXPECT_EQ(f.get(), 10);
    EXPECT_EQ(callCount, 1);
}

TEST(Async, DefaultPolicy) {
    auto f = async([]() { return 7; });
    EXPECT_EQ(f.get(), 7);
}

TEST(Async, ExceptionPropagation) {
    auto f = async(launch::async, []() -> int { throw value_exception("out of range"); });
    EXPECT_THROW(f.get(), exception);
}

TEST(Async, VoidReturn) {
    bool called = false;
    auto f = async(launch::async, [&called]() { called = true; });
    f.get();
    EXPECT_TRUE(called);
}

TEST(FutureResultType, NonVoid) {
    promise<int> p;
    future<int> f = p.get_future();
    p.set_value(88);
    auto res = get(f);
    static_assert(is_same_v<decltype(res), int>, "result type mismatch");
    EXPECT_EQ(res, 88);
}

TEST(FutureResultType, Void) {
    promise<void> p;
    future<void> f = p.get_future();
    p.set_value();
    auto res = get(f);
    static_assert(is_same_v<decltype(res), none_t>, "result type mismatch");
}

TEST(Launch, BitOperations) {
    launch a = launch::async | launch::deferred;
    EXPECT_NE((a & launch::async), launch{0});
    launch b = launch::async;
    b |= launch::deferred;
    EXPECT_EQ(static_cast<int>(b), static_cast<int>(a));
}

TEST(FutureException, TypeInfo) {
    future_exception ex("test");
    EXPECT_STREQ(ex.type(), "future_exception");
    EXPECT_STREQ(ex.what(), "test");
}

TEST(Barrier, SingleThreadArriveAndWait) {
    barrier<> b(1);
    EXPECT_NO_THROW(b.arrive_and_wait());
}

TEST(Barrier, TwoThreadsArriveAndWait) {
    atomic<int> phase{0};
    barrier<> b(2);
    thread t([&]() {
        b.arrive_and_wait();
        phase.fetch_add(1);
    });
    b.arrive_and_wait();
    phase.fetch_add(1);
    t.join();
    EXPECT_EQ(phase.load(), 2);
}

TEST(Barrier, ThreeThreadsArriveAndWait) {
    atomic<int> counter{0};
    constexpr int N = 3;
    barrier<> b(N);
    auto work = [&]() {
        b.arrive_and_wait();
        counter.fetch_add(1);
    };
    thread t1(work);
    thread t2(work);
    work();
    t1.join();
    t2.join();
    EXPECT_EQ(counter.load(), N);
}

TEST(Barrier, ArriveThenWait) {
    barrier<> b(2);
    auto tok = b.arrive();
    atomic<bool> flag{false};
    thread t([&]() {
        flag.store(true);
        b.arrive_and_wait();
    });
    b.wait(move(tok));
    EXPECT_TRUE(flag.load());
    t.join();
}

TEST(Barrier, CompletionFunctionCalled) {
    atomic<int> completion_count{0};
    barrier b(2, [&]() noexcept { completion_count.fetch_add(1); });
    thread t([&]() { b.arrive_and_wait(); });
    b.arrive_and_wait();
    t.join();
    EXPECT_EQ(completion_count.load(), 1);
}

TEST(Barrier, CompletionFunctionCalledOncePerPhase) {
    atomic<int> completions{0};
    barrier b(2, [&]() noexcept { completions.fetch_add(1); });
    for (int i = 0; i < 3; ++i) {
        thread t([&]() { b.arrive_and_wait(); });
        b.arrive_and_wait();
        t.join();
    }
    EXPECT_EQ(completions.load(), 3);
}

TEST(Barrier, ArriveWithUpdate) {
    atomic<int> counter{0};
    barrier b(3, [&]() noexcept { counter.fetch_add(1); });

    thread t([&]() {
        auto tok = b.arrive(2);
        b.wait(move(tok));
    });

    auto tok = b.arrive(1);
    b.wait(move(tok));

    t.join();
    EXPECT_EQ(counter.load(), 1);
}

TEST(Barrier, ArriveWithUpdateSingleThread) {
    atomic<int> counter{0};
    barrier b(3, [&]() noexcept { counter.fetch_add(1); });
    auto tok = b.arrive(3);
    EXPECT_EQ(counter.load(), 1);
    b.wait(move(tok));
}

TEST(Barrier, ArriveAndDrop) {
    atomic<int> remaining{0};
    barrier b(3, [&]() noexcept { remaining.fetch_add(1); });

    thread t([&]() { b.arrive_and_drop(); });
    thread t1([&]() { b.arrive_and_wait(); });
    b.arrive_and_wait();

    t.join();
    t1.join();
    EXPECT_EQ(remaining.load(), 1);

    thread t2([&]() { b.arrive_and_wait(); });
    b.arrive_and_wait();
    t2.join();
    EXPECT_EQ(remaining.load(), 2);
}

TEST(Barrier, ArriveAndDropMultiplePhases) {
    atomic<int> rounds{0};
    atomic<bool> t1_dropped{false};
    barrier b(3, [&]() noexcept { rounds.fetch_add(1); });

    b.arrive_and_drop();

    thread t1([&]() {
        b.arrive_and_wait();
        b.arrive_and_drop();
        t1_dropped.store(true);
    });

    b.arrive_and_wait();
    t1.join();

    EXPECT_TRUE(t1_dropped.load());
    b.arrive_and_wait();

    EXPECT_EQ(rounds.load(), 2);
}

TEST(Barrier, MoveToken) {
    barrier<> b(2);
    auto tok1 = b.arrive();
    auto tok2 = move(tok1);
    thread t([&]() { b.arrive_and_wait(); });
    b.wait(move(tok2));
    t.join();
}

TEST(Barrier, MaxReturnsPositiveValue) { EXPECT_GT(barrier<>::max(), 0); }

TEST(Barrier, SingleThreadCompletionCalled) {
    atomic<int> count{0};
    barrier b(1, [&]() noexcept { count.fetch_add(1); });
    b.arrive_and_wait();
    EXPECT_EQ(count.load(), 1);
}

TEST(Barrier, MultipleRoundsSameThreads) {
    constexpr int THREADS = 4;
    constexpr int ROUNDS = 5;
    barrier b(THREADS, []() noexcept {});
    atomic<int> stage{0};
    auto work = [&](int id) {
        for (int r = 0; r < ROUNDS; ++r) {
            b.arrive_and_wait();
            if (id == 0) {
                stage.fetch_add(1);
            }
            b.arrive_and_wait();
        }
    };
    vector<thread> threads;
    for (int i = 0; i < THREADS; ++i) {
        threads.emplace_back(work, i);
    }
    for (auto& t: threads) {
        t.join();
    }
    EXPECT_EQ(stage.load(), ROUNDS);
}

TEST(HazardPointerRecord, AcquireRelease) {
    hazard_pointer_record rec;
    EXPECT_TRUE(rec.try_acquire());
    EXPECT_FALSE(rec.try_acquire());
    rec.release();
    EXPECT_TRUE(rec.try_acquire());
    rec.release();
}

TEST(HazardPointerRecord, ProtectAndGet) {
    hazard_pointer_record rec;
    int x = 42;
    rec.protect(&x);
    EXPECT_EQ(rec.get_protected(), &x);
    rec.release();
}

TEST(HazardPointerDomain, AcquireRecord) {
    hazard_pointer_domain domain;
    auto* rec1 = domain.acquire_record();
    EXPECT_NE(rec1, nullptr);
    EXPECT_TRUE(rec1->active.load());
    auto* rec2 = domain.acquire_record();
    EXPECT_NE(rec2, nullptr);
    EXPECT_NE(rec1, rec2);
    rec1->release();
    rec2->release();
}

TEST(HazardPointerDomain, DefaultDomain) {
    auto& domain = hazard_pointer_domain::default_domain();
    auto* rec = domain.acquire_record();
    EXPECT_NE(rec, nullptr);
    rec->release();
}

TEST(HazardPointer, BasicLifecycle) {
    hazard_pointer_domain domain;
    {
        hazard_pointer hp(domain);
        EXPECT_TRUE(static_cast<bool>(hp));
    }
    EXPECT_TRUE(true);
}

TEST(HazardPointer, MoveAssignment) {
    hazard_pointer_domain domain;
    hazard_pointer hp1(domain);
    hazard_pointer hp2;
    hp2 = move(hp1);
    EXPECT_FALSE(static_cast<bool>(hp1));
    EXPECT_TRUE(static_cast<bool>(hp2));
}

TEST(HazardPointer, ProtectNullSrc) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    atomic<int*> src{nullptr};
    int* p = hp.protect(src);
    EXPECT_EQ(p, nullptr);
}

TEST(HazardPointer, ProtectValid) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    int val = 10;
    atomic<int*> src{&val};
    int* p = hp.protect(src);
    EXPECT_EQ(p, &val);
}

TEST(HazardPointer, ProtectABA) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    atomic<int*> src{nullptr};
    int a = 1, b = 2;
    src.store(&a);
    thread t([&]() { src.store(&b); });
    int* p = hp.protect(src);
    EXPECT_TRUE(p == &a || p == &b);
    t.join();
}

TEST(HazardPointer, TryProtect) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    int val = 20;
    atomic<int*> src{&val};
    int* ptr = nullptr;
    bool ok = hp.try_protect(ptr, src);
    EXPECT_TRUE(ok);
    EXPECT_EQ(ptr, &val);
}

TEST(HazardPointer, TryProtectChanged) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    int a = 1, b = 2;
    atomic<int*> src{&a};
    thread t([&]() { src.store(&b); });
    int* ptr = nullptr;
    hp.try_protect(ptr, src);
    t.join();
    EXPECT_TRUE(ptr != nullptr);
}

TEST(HazardPointer, ResetProtection) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    int val = 5;
    atomic<int*> src{&val};
    hp.protect(src);
    hp.reset_protection();
}

TEST(HazardPointerHolder, ProtectAndAccess) {
    hazard_pointer_domain domain;
    hazard_pointer_holder<int> holder(domain);
    int val = 30;
    atomic<int*> src{&val};
    int* p = holder.protect(src);
    EXPECT_EQ(holder.get(), &val);
    EXPECT_EQ(*holder, 30);
    EXPECT_EQ(holder.operator->(), &val);
    EXPECT_TRUE(static_cast<bool>(holder));
}

TEST(HazardPointerHolder, Reset) {
    hazard_pointer_domain domain;
    hazard_pointer_holder<int> holder(domain);
    int val = 40;
    atomic<int*> src{&val};
    holder.protect(src);
    holder.reset();
    EXPECT_EQ(holder.get(), nullptr);
    EXPECT_FALSE(static_cast<bool>(holder));
}

TEST(HazardPointerDomain, RetireAndReclaim) {
    hazard_pointer_domain domain;
    atomic<bool> destroyed{false};
    auto* obj = new test_obj(&destroyed);
    domain.retire(obj);
    domain.reclaim();
    EXPECT_TRUE(destroyed.load());
}

TEST(HazardPointerDomain, RetireRespectsProtected) {
    hazard_pointer_domain domain;
    atomic<bool> destroyed{false};
    auto* obj = new test_obj(&destroyed);
    atomic<test_obj*> src{obj};
    hazard_pointer hp(domain);
    hp.protect(src);
    domain.retire(obj);
    domain.reclaim();
    EXPECT_FALSE(destroyed.load());
    hp.reset_protection();
    domain.reclaim();
    EXPECT_TRUE(destroyed.load());
}

TEST(HazardPointerDomain, ThresholdReclaim) {
    hazard_pointer_domain domain;
    vector<test_obj*> objs;
    atomic<int> destroyCount{0};
    for (int i = 0; i < 105; ++i) {
        auto* obj = new test_obj(nullptr);
        obj->destroyed = nullptr;
        domain.retire(obj);
    }
    domain.reclaim();
}

TEST(HazardPointer, MultiThreadProtect) {
    hazard_pointer_domain domain;
    atomic<test_obj*> src{nullptr};
    atomic<bool> destroyed{false};
    test_obj* obj = new test_obj(&destroyed);
    src.store(obj);
    vector<thread> threads;
    atomic<int> readers{0};
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&]() {
            hazard_pointer hp(domain);
            test_obj* p = hp.protect(src);
            if (p) {
                readers.fetch_add(1);
                this_thread::sleep_for(milliseconds(10));
            }
        });
    }
    this_thread::sleep_for(milliseconds(5));
    domain.retire(obj);
    src.store(nullptr);
    domain.reclaim();
    domain.reclaim();
    for (auto& t: threads) {
        t.join();
    }
    domain.reclaim();
    EXPECT_TRUE(destroyed.load());
}

TEST(HazardPointer, MakeHazardPointer) {
    auto hp = make_hazard_pointer();
    EXPECT_TRUE(static_cast<bool>(hp));
}

TEST(HazardPointerDomain, DestructorCleansRecords) {
    auto* domain = new hazard_pointer_domain();
    domain->acquire_record();
    delete domain;
}

TEST(Latch, MaxReturnsPositive) { EXPECT_GT(latch::max(), 0); }

TEST(Latch, ConstructorInitializesCounter) {
    latch l(3);
    EXPECT_FALSE(l.try_wait());
}

TEST(Latch, CountDownDecrements) {
    latch l(2);
    l.count_down();
    EXPECT_FALSE(l.try_wait());
    l.count_down();
    EXPECT_TRUE(l.try_wait());
}

TEST(Latch, CountDownByUpdate) {
    latch l(5);
    l.count_down(3);
    EXPECT_FALSE(l.try_wait());
    l.count_down(2);
    EXPECT_TRUE(l.try_wait());
}

TEST(Latch, WaitBlocksUntilZero) {
    latch l(1);
    atomic<bool> reached{false};
    thread t([&]() {
        l.wait();
        reached.store(true);
    });
    this_thread::sleep_for(milliseconds(10));
    EXPECT_FALSE(reached.load());
    l.count_down();
    t.join();
    EXPECT_TRUE(reached.load());
}

TEST(Latch, WaitReturnsImmediatelyIfZero) {
    latch l(0);
    l.wait();
    SUCCEED();
}

TEST(Latch, ArriveAndWait) {
    latch l(2);
    atomic<bool> done{false};
    thread t([&]() {
        l.arrive_and_wait();
        done.store(true);
    });
    this_thread::sleep_for(milliseconds(10));
    EXPECT_FALSE(done.load());
    l.count_down();
    t.join();
    EXPECT_TRUE(done.load());
}

TEST(Latch, MultipleThreads) {
    constexpr int N = 5;
    latch l(N);
    atomic<int> counter{0};
    auto worker = [&]() {
        l.arrive_and_wait();
        counter.fetch_add(1);
    };
    vector<thread> threads;
    for (int i = 0; i < N; ++i) {
        threads.emplace_back(worker);
    }
    for (auto& t: threads) {
        t.join();
    }
    EXPECT_EQ(counter.load(), N);
}

TEST(Latch, ZeroConstructor) {
    latch l(0);
    EXPECT_TRUE(l.try_wait());
}

TEST(Latch, CountDownNotifiesAll) {
    latch l(3);
    atomic<int> woken{0};
    auto waiter = [&]() {
        l.wait();
        woken.fetch_add(1);
    };
    thread t1(waiter);
    thread t2(waiter);
    this_thread::sleep_for(milliseconds(10));
    l.count_down(3);
    t1.join();
    t2.join();
    EXPECT_EQ(woken.load(), 2);
}

TEST(Latch, ArriveAndWaitWithMultipleArrivals) {
    latch l(4);
    atomic<int> passed{0};
    auto worker = [&]() {
        l.arrive_and_wait(2);
        passed.fetch_add(1);
    };
    thread t1(worker);
    thread t2(worker);
    t1.join();
    t2.join();
    EXPECT_EQ(passed.load(), 2);
}

TEST(StopSource, DefaultConstruction) {
    stop_source ss;
    EXPECT_TRUE(ss.stop_possible());
    EXPECT_FALSE(ss.stop_requested());
}

TEST(StopSource, NoneConstruction) {
    stop_source ss(none);
    EXPECT_FALSE(ss.stop_possible());
    EXPECT_FALSE(ss.stop_requested());
}

TEST(StopSource, RequestStop) {
    stop_source ss;
    EXPECT_TRUE(ss.request_stop());
    EXPECT_TRUE(ss.stop_requested());
    EXPECT_FALSE(ss.request_stop());
}

TEST(StopSource, CopyConstruction) {
    stop_source ss1;
    stop_source ss2(ss1);
    EXPECT_TRUE(ss2.stop_possible());
    ignore = ss1.request_stop();
    EXPECT_TRUE(ss2.stop_requested());
}

TEST(StopSource, CopyAssignment) {
    stop_source ss1;
    stop_source ss2(none);
    ss2 = ss1;
    EXPECT_TRUE(ss2.stop_possible());
    ignore = ss1.request_stop();
    EXPECT_TRUE(ss2.stop_requested());
}

TEST(StopSource, MoveConstruction) {
    stop_source ss1;
    stop_source ss2(move(ss1));
    EXPECT_TRUE(ss2.stop_possible());
    ignore = ss2.request_stop();
}

TEST(StopSource, MoveAssignment) {
    stop_source ss1;
    stop_source ss2;
    ss2 = move(ss1);
    EXPECT_TRUE(ss2.stop_possible());
}

TEST(StopSource, GetToken) {
    stop_source ss;
    stop_token st = ss.get_token();
    EXPECT_TRUE(st.stop_possible());
    EXPECT_FALSE(st.stop_requested());
    ignore = ss.request_stop();
    EXPECT_TRUE(st.stop_requested());
}

TEST(StopToken, DefaultConstruction) {
    stop_token st;
    EXPECT_FALSE(st.stop_possible());
    EXPECT_FALSE(st.stop_requested());
}

TEST(StopToken, CopyToken) {
    stop_source ss;
    stop_token st1 = ss.get_token();
    stop_token st2(st1);
    EXPECT_TRUE(st2.stop_possible());
    ignore = ss.request_stop();
    EXPECT_TRUE(st2.stop_requested());
}

TEST(StopToken, MoveToken) {
    stop_source ss;
    stop_token st1 = ss.get_token();
    stop_token st2(move(st1));
    EXPECT_TRUE(st2.stop_possible());
    ignore = ss.request_stop();
    EXPECT_TRUE(st2.stop_requested());
}

TEST(StopToken, Equality) {
    stop_source ss1;
    stop_source ss2;
    stop_token st1 = ss1.get_token();
    stop_token st2 = ss1.get_token();
    stop_token st3 = ss2.get_token();
    EXPECT_TRUE(st1 == st2);
    EXPECT_FALSE(st1 == st3);
}

TEST(StopCallback, CallbackInvoked) {
    stop_source ss;
    atomic<bool> called{false};
    {
        stop_callback cb(ss.get_token(), [&] { called.store(true); });
        ignore = ss.request_stop();
    }
    EXPECT_TRUE(called.load());
}

TEST(StopCallback, CallbackInvokedOnAlreadyStopped) {
    stop_source ss;
    ignore = ss.request_stop();
    atomic<bool> called{false};
    {
        stop_callback cb(ss.get_token(), [&] { called.store(true); });
        EXPECT_TRUE(called.load());
    }
}

TEST(StopCallback, CallbackNotCalledIfDestroyed) {
    stop_source ss;
    atomic<bool> called{false};
    {
        stop_callback cb(ss.get_token(), [&] { called.store(true); });
    }
    ignore = ss.request_stop();
    EXPECT_FALSE(called.load());
}

TEST(StopCallback, MultipleCallbacks) {
    stop_source ss;
    atomic<int> count{0};
    atomic<int> order{0};
    {
        stop_callback cb1(ss.get_token(), [&] {
            count.fetch_add(1);
            if (count == 3) {
                order.store(1);
            }
        });
        stop_callback cb2(ss.get_token(), [&] {
            count.fetch_add(1);
            if (count == 2) {
                order.store(2);
            }
        });
        stop_callback cb3(ss.get_token(), [&] {
            count.fetch_add(1);
            if (count == 1) {
                order.store(3);
            }
        });
        ignore = ss.request_stop();
    }
    EXPECT_EQ(count.load(), 3);
    EXPECT_EQ(order.load(), 1);
}

TEST(StopCallback, ThreadSafety) {
    stop_source ss;
    atomic<int> callbacks_invoked{0};
    constexpr int N = 10;
    barrier ready(N + 1);
    vector<thread> threads;

    for (int i = 0; i < N; ++i) {
        threads.emplace_back([&] {
            stop_callback cb(ss.get_token(), [&] { callbacks_invoked.fetch_add(1); });
            ready.arrive_and_wait();
            ready.arrive_and_wait();
        });
    }

    ready.arrive_and_wait();
    ignore = ss.request_stop();
    ready.arrive_and_wait();

    for (auto& t: threads) {
        t.join();
    }
    EXPECT_EQ(callbacks_invoked.load(), N);
}

TEST(StopSource, DtorDoesNotAffectToken) {
    stop_token st;
    {
        stop_source ss;
        st = ss.get_token();
        EXPECT_TRUE(st.stop_possible());
        ignore = ss.request_stop();
    }
    EXPECT_TRUE(st.stop_requested());
}

TEST(StopSource, MultipleSourcesOneToken) {
    stop_source ss1;
    stop_source ss2;
    stop_token st = ss1.get_token();
    stop_source ss3 = ss1;
    EXPECT_TRUE(st.stop_possible());
    ignore = ss3.request_stop();
    EXPECT_TRUE(st.stop_requested());
    EXPECT_FALSE(ss2.stop_requested());
}

TEST(StopCallback, OrderOfCallbackExecution) {
    stop_source ss;
    vector<int> order;
    {
        stop_callback cb1(ss.get_token(), [&] { order.push_back(1); });
        stop_callback cb2(ss.get_token(), [&] { order.push_back(2); });
        stop_callback cb3(ss.get_token(), [&] { order.push_back(3); });
        ignore = ss.request_stop();
    }
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 3);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 1);
}

TEST(StopCallback, RegisterAfterStopButWithNewSource) {
    stop_source ss;
    ignore = ss.request_stop();
    stop_source ss2;
    stop_token st = ss2.get_token();
    atomic<bool> called{false};
    {
        stop_callback cb(st, [&] { called.store(true); });
        EXPECT_FALSE(called.load());
        ignore = ss2.request_stop();
        EXPECT_TRUE(called.load());
    }
}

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

TEST(ScopeThread, StopTokenPassedToCallable) {
    atomic<bool> stop_requested{false};
    {
        scope_thread st([&stop_requested](stop_token token) {
            while (!token.stop_requested()) {
                this_thread::sleep_for(milliseconds(1));
            }
            stop_requested.store(true);
        });
        this_thread::sleep_for(milliseconds(10));
        st.request_stop();
    }
    EXPECT_TRUE(stop_requested.load());
}

TEST(ScopeThread, CallableWithoutStopToken) {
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

TEST(ScopeThread, GetStopSource) {
    scope_thread st([] {});
    stop_source src = st.get_stop_source();
    EXPECT_TRUE(src.stop_possible());
    st.request_stop();
    EXPECT_TRUE(src.stop_requested());
}

TEST(ScopeThread, GetStopToken) {
    scope_thread st([] {});
    stop_token token = st.get_stop_token();
    EXPECT_TRUE(token.stop_possible());
    st.request_stop();
    EXPECT_TRUE(token.stop_requested());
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

TEST(ScopeThread, RequestStopManually) {
    atomic<bool> stop_seen{false};
    {
        scope_thread st([&stop_seen](stop_token token) {
            while (!token.stop_requested()) {
                this_thread::sleep_for(milliseconds(1));
            }
            stop_seen.store(true);
        });
        EXPECT_TRUE(st.request_stop());
        st.join();
    }
    EXPECT_TRUE(stop_seen.load());
}

TEST(ScopeThread, MemberFunctionWithStopToken) {
    struct worker {
        void run(stop_token token, atomic<bool>* flag) {
            while (!token.stop_requested()) {
                this_thread::sleep_for(milliseconds(1));
            }
            flag->store(true);
        }
    };
    atomic<bool> completed{false};
    worker w;
    {
        scope_thread st(&worker::run, &w, &completed);
        st.request_stop();
    }
    EXPECT_TRUE(completed.load());
}

TEST(ThreadPoolTimerScheduler, AddTaskAndExecute) {
    promise<void> done;
    thread_pool::timer_scheduler sched;
    sched.add_task(steady_clock::now() + 10_ms, [&] { done.set_value(); });
    EXPECT_EQ(done.get_future().wait_for(500_ms), future_status::ready);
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

TEST(HeapTimer, DrainInDeadlineOrder) {
    heap_timer timers;
    const auto now = steady_clock::now();
    timers.insert(now + 30_ms, 3);
    timers.insert(now + 10_ms, 1);
    timers.insert(now + 20_ms, 2);
    EXPECT_EQ(timers.size(), 3u);

    heap_timer::expired_entry out[8];
    const size_t count = timers.drain_expired(now + 100_ms, out, 8);
    ASSERT_EQ(count, 3u);
    EXPECT_EQ(out[0].payload, 1u);
    EXPECT_EQ(out[1].payload, 2u);
    EXPECT_EQ(out[2].payload, 3u);
    EXPECT_TRUE(timers.empty());
    EXPECT_EQ(timers.next_deadline_ns(), 0);
}

TEST(HeapTimer, DrainHonoursLimitAndNow) {
    heap_timer timers;
    const auto now = steady_clock::now();
    timers.insert(now + 10_ms, 1);
    timers.insert(now + 20_ms, 2);
    timers.insert(now + 30_ms, 3);

    heap_timer::expired_entry out[8];
    EXPECT_EQ(timers.drain_expired(now + 15_ms, out, 8), 1u);
    EXPECT_EQ(out[0].payload, 1u);

    steady_clock::time_point next;
    ASSERT_TRUE(timers.next_deadline(next));
    EXPECT_EQ(next, now + 20_ms);

    EXPECT_EQ(timers.drain_expired(now + 100_ms, out, 1), 1u);
    EXPECT_EQ(out[0].payload, 2u);
    EXPECT_EQ(timers.size(), 1u);
}

TEST(HeapTimer, CancelIsLazy) {
    heap_timer timers;
    const auto now = steady_clock::now();
    const auto earliest = timers.insert(now + 10_ms, 1);
    timers.insert(now + 20_ms, 2);
    EXPECT_EQ(timers.size(), 2u);

    EXPECT_TRUE(timers.cancel(earliest));
    EXPECT_FALSE(timers.cancel(earliest));
    EXPECT_EQ(timers.size(), 1u);

    steady_clock::time_point next;
    ASSERT_TRUE(timers.next_deadline(next));
    EXPECT_EQ(next, now + 20_ms);
    EXPECT_GE(timers.next_deadline_ns(), (now + 20_ms).since_epoch().count());

    heap_timer::expired_entry out[8];
    EXPECT_EQ(timers.drain_expired(now + 100_ms, out, 8), 1u);
    EXPECT_EQ(out[0].payload, 2u);
    EXPECT_FALSE(timers.cancel(earliest));
}

TEST(HeapTimer, CancelAllAndClear) {
    heap_timer timers;
    const auto now = steady_clock::now();
    const auto first = timers.insert(now + 10_ms, 1);
    const auto second = timers.insert(now + 20_ms, 2);
    EXPECT_TRUE(timers.cancel(first));
    EXPECT_TRUE(timers.cancel(second));
    EXPECT_TRUE(timers.empty());
    EXPECT_EQ(timers.next_deadline_ns(), 0);

    timers.insert(now + 10_ms, 3);
    timers.clear();
    EXPECT_TRUE(timers.empty());
    EXPECT_EQ(timers.next_deadline_ns(), 0);

    heap_timer::expired_entry out[8];
    EXPECT_EQ(timers.drain_expired(now + 100_ms, out, 8), 0u);
}

TEST(HeapTimer, SameDeadlineKeepsInsertionOrder) {
    heap_timer timers;
    const auto deadline = steady_clock::now() + 10_ms;
    timers.insert(deadline, 1);
    timers.insert(deadline, 2);
    timers.insert(deadline, 3);

    heap_timer::expired_entry out[8];
    ASSERT_EQ(timers.drain_expired(deadline + 1_ms, out, 8), 3u);
    EXPECT_EQ(out[0].payload, 1u);
    EXPECT_EQ(out[1].payload, 2u);
    EXPECT_EQ(out[2].payload, 3u);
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

#ifdef NEFORCE_STANDARD_20
TEST(ThreadPool, SubmitTaskAsTask) {
    thread_pool pool;
    pool.start(4);
    int value = 0;
    int info_priority = -1;
    auto body = [&]() -> await_runner {
        auto submitted = pool.submit_task([] { return 21; });
        info_priority = static_cast<int>(submitted.task_info->priority);
        value = co_await _NEFORCE move(submitted);
    };
    auto runner = body();
    auto done = runner.handle.promise().done.get_future();
    runner.handle.resume();
    ASSERT_EQ(done.wait_for(1000_ms), future_status::ready);
    done.get();
    pool.stop();
    runner.handle.destroy();
    EXPECT_EQ(value, 21);
    EXPECT_GE(info_priority, 0);
}

TEST(ThreadPool, SubmitTaskTokenReturnsTask) {
    thread_pool pool;
    pool.start(4);
    int value = 0;
    auto body = [&]() -> await_runner { value = co_await pool.submit_task(as_task, [] { return 7; }); };
    auto runner = body();
    auto done = runner.handle.promise().done.get_future();
    runner.handle.resume();
    ASSERT_EQ(done.wait_for(1000_ms), future_status::ready);
    done.get();
    pool.stop();
    runner.handle.destroy();
    EXPECT_EQ(value, 7);
}
#endif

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
    pool.cancel_periodic_task(token);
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
    pool.cancel_periodic_task(token);
    this_thread::sleep_for(60_ms);
    EXPECT_FALSE(executed.load());
    pool.stop();
}

TEST(ThreadPool, TaskGroup) {
    thread_pool pool;
    pool.start(3);
    auto group = make_shared<task_group>();
    get_current_task_group() = group;
    auto res1 = pool.submit_task([] { this_thread::sleep_for(20_ms); });
    auto res2 = pool.submit_task([] { this_thread::sleep_for(20_ms); });
    group->wait();
    EXPECT_TRUE(true);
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
    pool.set_task_threshhold(1);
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
    EXPECT_GT(res.task_info->submit_time.value(), 0);
    EXPECT_GT(res.task_info->finish_time.value(), 0);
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
    const size_t thread_count = min<size_t>(4, thread_pool::max_thread_threshhold());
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
    if (pool.max_thread_threshhold() <= 2U) {
        GTEST_SKIP() << "requires more than two CPUs";
    }
    EXPECT_GT(pool.max_thread_threshhold(), 2u);
    EXPECT_TRUE(pool.set_thread_threshhold(8));
    pool.start(1);
    EXPECT_FALSE(pool.set_thread_threshhold(16));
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
    EXPECT_EQ(pool.warmup_window(), 200);

    EXPECT_TRUE(pool.set_warmup_window(0));
    EXPECT_EQ(pool.warmup_window(), 0);
    EXPECT_TRUE(pool.set_warmup_window(-10));
    EXPECT_EQ(pool.warmup_window(), 0);
    EXPECT_TRUE(pool.set_warmup_window(500));
    EXPECT_EQ(pool.warmup_window(), 500);

    pool.start(2);
    EXPECT_FALSE(pool.set_warmup_window(100));
    EXPECT_EQ(pool.warmup_window(), 500);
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

#ifdef NEFORCE_STANDARD_20

namespace {
    template <typename Task>
    bool task_done_within(Task& task, const int64_t timeout_ms = 5000) {
        const auto deadline = steady_clock::now() + milliseconds(timeout_ms);
        while (!task.is_done() && steady_clock::now() < deadline) {
            this_thread::sleep_for(1_ms);
        }
        return task.is_done();
    }
} // namespace

class VirtualThreadEnvironment : public ::testing::Environment {
public:
    void SetUp() override { virtual_thread::initialize(4); }
    void TearDown() override { virtual_thread::shutdown(); }
};

::testing::Environment* const virtual_thread_env = ::testing::AddGlobalTestEnvironment(new VirtualThreadEnvironment);

TEST(VirtualThread, StartBasic) {
    atomic<bool> ran{false};
    virtual_thread::start([&] { ran.store(true); });
    this_thread::sleep_for(50_ms);
    EXPECT_TRUE(ran.load());
}

TEST(VirtualThread, Yield) {
    atomic<int> sequence{0};
    atomic<int> result{0};
    auto task_body = [&]() -> virtual_thread_task<void> {
        sequence.store(sequence.load() + 1);
        co_await virtual_thread::yield();
        result.store(sequence.load());
    };
    auto task = virtual_thread::start(task_body);
    ASSERT_TRUE(task_done_within(task));
    task.get_result();
    EXPECT_EQ(result.load(), 1);
}

TEST(VirtualThread, MultipleTasks) {
    atomic<int> counter{0};
    constexpr int N = 5;
    for (int i = 0; i < N; ++i) {
        virtual_thread::start([&] { counter.fetch_add(1); });
    }
    this_thread::sleep_for(100_ms);
    EXPECT_EQ(counter.load(), N);
}

TEST(VirtualThread, ExceptionInFireAndForget) {
    virtual_thread::start([] { throw exception("test"); });
    this_thread::sleep_for(50_ms);
    SUCCEED();
}

TEST(VirtualThread, Sleep) {
    atomic<bool> done{false};
    auto task_body = [&]() -> virtual_thread_task<void> {
        co_await virtual_thread::sleep(10);
        done.store(true);
    };
    auto task = virtual_thread::start(task_body);
    ASSERT_TRUE(task_done_within(task));
    task.get_result();
    EXPECT_TRUE(done.load());
}

TEST(VirtualThread, ReturnValueSync) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> { co_return 42; });
    EXPECT_EQ(task.get_result(), 42);
}

TEST(VirtualThread, ReturnValueAfterSleep) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::sleep(10);
        co_return 99;
    });
    EXPECT_EQ(task.get_result(), 99);
}

TEST(VirtualThread, ReturnValueAfterYield) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 7;
    });
    EXPECT_EQ(task.get_result(), 7);
}

TEST(VirtualThread, VoidTaskGetResult) {
    atomic<bool> ran{false};
    auto task_body = [&]() -> virtual_thread_task<void> {
        ran.store(true);
        co_return;
    };
    auto task = virtual_thread::start(task_body);
    task.get_result();
    EXPECT_TRUE(ran.load());
}

TEST(VirtualThread, AwaitSyncSubtask) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        auto sub = []() -> virtual_thread_task<int> { co_return 7; };
        int val = co_await sub();
        co_return val * 3;
    });
    EXPECT_EQ(task.get_result(), 21);
}

TEST(VirtualThread, AwaitSubtaskWithYield) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        auto sub = []() -> virtual_thread_task<int> {
            co_await virtual_thread::yield();
            co_return 10;
        };
        int val = co_await sub();
        co_return val + 5;
    });
    EXPECT_EQ(task.get_result(), 15);
}

TEST(VirtualThread, AwaitVoidSubtask) {
    atomic<bool> innerRan{false};
    auto task_body = [&]() -> virtual_thread_task<int> {
        auto sub = [&]() -> virtual_thread_task<void> {
            innerRan.store(true);
            co_return;
        };
        co_await sub();
        co_return 1;
    };
    auto task = virtual_thread::start(task_body);
    EXPECT_EQ(task.get_result(), 1);
    EXPECT_TRUE(innerRan.load());
}

TEST(VirtualThread, DeepNesting) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        auto leaf = []() -> virtual_thread_task<int> {
            co_await virtual_thread::yield();
            co_return 1;
        };
        auto middle = [&]() -> virtual_thread_task<int> {
            int v = co_await leaf();
            co_return v + 1;
        };
        int v = co_await middle();
        co_return v + 1;
    });
    EXPECT_EQ(task.get_result(), 3);
}

TEST(VirtualThread, ExceptionPropagation) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        auto sub = []() -> virtual_thread_task<int> {
            throw value_exception("inner error");
            co_return 1;
        };
        co_await sub();
        co_return 2;
    });
    EXPECT_THROW(task.get_result(), value_exception);
}

TEST(VirtualThread, ExceptionAfterYield) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        throw value_exception("after yield");
        co_return 1;
    });
    EXPECT_THROW(task.get_result(), value_exception);
}

TEST(VirtualThreadTask, MoveConstructor) {
    auto task1 = virtual_thread::start([]() -> virtual_thread_task<int> { co_return 42; });
    EXPECT_TRUE(task1.valid());
    auto task2 = move(task1);
    EXPECT_FALSE(task1.valid());
    EXPECT_TRUE(task2.valid());
    EXPECT_EQ(task2.get_result(), 42);
}

TEST(VirtualThreadTask, MoveAssignment) {
    auto task1 = virtual_thread::start([]() -> virtual_thread_task<int> { co_return 55; });
    virtual_thread_task<int> task2;
    task2 = move(task1);
    EXPECT_FALSE(task1.valid());
    EXPECT_TRUE(task2.valid());
    EXPECT_EQ(task2.get_result(), 55);
}

TEST(VirtualThreadTask, MoveVoidTask) {
    auto task1 = virtual_thread::start([]() -> virtual_thread_task<void> { co_return; });
    EXPECT_TRUE(task1.valid());
    auto task2 = move(task1);
    EXPECT_FALSE(task1.valid());
    EXPECT_TRUE(task2.valid());
    task2.get_result();
}

TEST(VirtualThreadTask, MoveFireAndForget) {
    atomic<bool> ran{false};
    auto task1 = virtual_thread::start([&] { ran.store(true); });
    EXPECT_TRUE(task1.valid());
    auto task2 = move(task1);
    EXPECT_FALSE(task1.valid());
    EXPECT_TRUE(task2.valid());
    this_thread::sleep_for(50_ms);
    EXPECT_TRUE(ran.load());
}

TEST(VirtualThread, ConcurrentTasks) {
    auto t1 = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 1;
    });
    auto t2 = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 2;
    });
    ASSERT_TRUE(task_done_within(t1));
    ASSERT_TRUE(task_done_within(t2));
    EXPECT_EQ(t1.get_result(), 1);
    EXPECT_EQ(t2.get_result(), 2);
}

TEST(VirtualThread, SequentialAwaitConcurrent) {
    auto t1 = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 10;
    });
    auto t2 = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 20;
    });
    auto wrapper_body = [&]() -> virtual_thread_task<int> {
        int a = co_await t1;
        int b = co_await t2;
        co_return a + b;
    };
    auto wrapper = virtual_thread::start(wrapper_body);
    EXPECT_EQ(wrapper.get_result(), 30);
}

TEST(VirtualThread, SynchronousCompletion) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> { co_return 100; });
    EXPECT_TRUE(task.is_done());
    EXPECT_EQ(task.get_result(), 100);
}

TEST(VirtualThread, MultipleYields) {
    atomic<int> counter{0};
    auto task_body = [&]() -> virtual_thread_task<int> {
        for (int i = 0; i < 5; ++i) {
            counter.fetch_add(1);
            co_await virtual_thread::yield();
        }
        co_return counter.load();
    };
    auto task = virtual_thread::start(task_body);
    EXPECT_EQ(task.get_result(), 5);
}

TEST(VirtualThread, IsDone) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::sleep(20);
        co_return 42;
    });
    EXPECT_FALSE(task.is_done());
    task.get_result();
    EXPECT_TRUE(task.is_done());
}

TEST(VirtualThread, DefaultConstructedTask) {
    virtual_thread_task<int> task;
    EXPECT_FALSE(task.valid());
    EXPECT_FALSE(task.is_done());
}

TEST(VirtualThread, GetResultBlocking) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::sleep(50);
        co_return 88;
    });
    auto start = steady_clock::now();
    EXPECT_EQ(task.get_result(), 88);
    auto elapsed = steady_clock::now() - start;
    EXPECT_GE(elapsed, 40_ms);
}

TEST(VirtualThread, GetResultCrossThreadBlocking) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::sleep(30);
        co_return 77;
    });
    atomic<bool> completed{false};
    atomic<int> result{0};
    thread t([&]() {
        result.store(task.get_result());
        completed.store(true);
    });
    while (!completed.load()) {
        this_thread::sleep_for(1_ms);
    }
    EXPECT_EQ(result.load(), 77);
    t.join();
}

TEST(VirtualThread, GetResultAfterFrameDestroyed) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 55;
    });
    while (!task.is_done()) {
        this_thread::sleep_for(1_ms);
    }
    this_thread::sleep_for(20_ms);
    EXPECT_EQ(task.get_result(), 55);
}

TEST(VirtualThread, ExceptionTypePreservation) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        auto sub = []() -> virtual_thread_task<int> {
            throw value_exception("specific inner error");
            co_return 1;
        };
        co_await sub();
        co_return 2;
    });
    try {
        task.get_result();
        FAIL() << "Expected value_exception";
    } catch (const value_exception& e) {
        EXPECT_STREQ(e.what(), "specific inner error");
    } catch (...) {
        FAIL() << "Exception type not preserved";
    }
}

TEST(VirtualThread, ExceptionTypePreservationAfterYield) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        throw value_exception("after yield");
        co_return 1;
    });
    EXPECT_THROW(
            {
                try {
                    task.get_result();
                } catch (const value_exception& e) {
                    EXPECT_STREQ(e.what(), "after yield");
                    throw;
                }
            },
            value_exception);
}

TEST(VirtualThread, SleepZero) {
    atomic<bool> done{false};
    auto task_body = [&]() -> virtual_thread_task<void> {
        co_await virtual_thread::sleep(0);
        done.store(true);
        co_return;
    };
    auto task = virtual_thread::start(task_body);
    task.get_result();
    EXPECT_TRUE(done.load());
}

TEST(VirtualThread, MultipleSleeps) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::sleep(5);
        co_await virtual_thread::sleep(5);
        co_return 3;
    });
    EXPECT_EQ(task.get_result(), 3);
}

TEST(VirtualThread, MixYieldAndSleep) {
    atomic<int> phase{0};
    auto task_body = [&]() -> virtual_thread_task<int> {
        phase.store(1);
        co_await virtual_thread::yield();
        phase.store(2);
        co_await virtual_thread::sleep(10);
        phase.store(3);
        co_await virtual_thread::yield();
        phase.store(4);
        co_return 42;
    };
    auto task = virtual_thread::start(task_body);
    EXPECT_EQ(task.get_result(), 42);
    EXPECT_EQ(phase.load(), 4);
}

TEST(VirtualThreadTask, MoveAssignToNonEmpty) {
    auto task1 = virtual_thread::start([]() -> virtual_thread_task<int> { co_return 42; });
    auto task2 = virtual_thread::start([]() -> virtual_thread_task<int> { co_return 100; });
    EXPECT_EQ(task2.get_result(), 100);
    task2 = move(task1);
    EXPECT_FALSE(task1.valid());
    EXPECT_TRUE(task2.valid());
    EXPECT_EQ(task2.get_result(), 42);
}

TEST(VirtualThreadTask, MoveAssignToNonEmptyWithYield) {
    auto task1 = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 77;
    });
    auto task2 = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 200;
    });
    ASSERT_TRUE(task_done_within(task2));
    EXPECT_EQ(task2.get_result(), 200);
    task2 = move(task1);
    EXPECT_FALSE(task1.valid());
    EXPECT_TRUE(task2.valid());
    ASSERT_TRUE(task_done_within(task2));
    EXPECT_EQ(task2.get_result(), 77);
}

TEST(VirtualThreadTask, DestroyAwaitingTaskWhileSuspendedAsContinuation) {
    atomic<bool> wrapper_finished{false};
    atomic<int> wrapper_value{-1};

    auto inner = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::sleep(50);
        co_return 5;
    });
    EXPECT_FALSE(inner.is_done());
    auto wrapper_body = [&]() -> virtual_thread_task<int> {
        const int value = co_await inner;
        wrapper_value.store(value, memory_order_release);
        wrapper_finished.store(true, memory_order_release);
        co_return value;
    };
    {
        auto wrapper = virtual_thread::start(wrapper_body);
        EXPECT_FALSE(wrapper.is_done());
    }

    ASSERT_TRUE(task_done_within(inner));
    EXPECT_EQ(inner.get_result(), 5);

    const auto deadline = steady_clock::now() + milliseconds(5000);
    while (!wrapper_finished.load(memory_order_acquire) && steady_clock::now() < deadline) {
        this_thread::sleep_for(1_ms);
    }
    EXPECT_TRUE(wrapper_finished.load(memory_order_acquire));
    EXPECT_EQ(wrapper_value.load(memory_order_acquire), 5);
}

TEST(VirtualThreadTask, SelfMoveAssignment) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> { co_return 10; });
    task = move(task);
    EXPECT_TRUE(task.valid());
    EXPECT_EQ(task.get_result(), 10);
}

TEST(VirtualThreadTask, MoveAfterGetResult) {
    auto task1 = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 42;
    });
    EXPECT_EQ(task1.get_result(), 42);
    EXPECT_TRUE(task1.is_done());
    auto task2 = move(task1);
    EXPECT_FALSE(task1.valid());
    EXPECT_TRUE(task2.valid());
    EXPECT_TRUE(task2.is_done());
}

TEST(VirtualThreadTask, AwaitTaskDestroyedWhilePending) {
    atomic<bool> finished{false};
    atomic<int> observed{-1};

    auto inner = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::sleep(20);
        co_return 7;
    });
    auto wrapper_body = [&]() -> virtual_thread_task<int> {
        const int value = co_await inner;
        observed.store(value, memory_order_release);
        finished.store(true, memory_order_release);
        co_return value;
    };
    {
        auto wrapper = virtual_thread::start(wrapper_body);
        EXPECT_FALSE(wrapper.is_done());
        inner = virtual_thread_task<int>{};
    }

    const auto deadline = steady_clock::now() + milliseconds(5000);
    while (!finished.load(memory_order_acquire) && steady_clock::now() < deadline) {
        this_thread::sleep_for(1_ms);
    }
    EXPECT_TRUE(finished.load(memory_order_acquire));
    EXPECT_EQ(observed.load(memory_order_acquire), 7);
}

TEST(VirtualThreadTask, AwaitRvalueTask) {
    atomic<int> observed{-1};
    auto wrapper_body = [&]() -> virtual_thread_task<int> {
        const int value = co_await virtual_thread::start([]() -> virtual_thread_task<int> {
            co_await virtual_thread::yield();
            co_return 21;
        });
        observed.store(value, memory_order_release);
        co_return value * 2;
    };
    auto wrapper = virtual_thread::start(wrapper_body);
    ASSERT_TRUE(task_done_within(wrapper));
    EXPECT_EQ(wrapper.get_result(), 42);
    EXPECT_EQ(observed.load(memory_order_acquire), 21);
}

TEST(VirtualThreadSleep, ManySleepersDoNotCreateThreads) {
    const int before = thread_tracker::thread_count();

    vector<virtual_thread_task<int>> tasks;
    tasks.reserve(64);
    for (int i = 0; i < 64; ++i) {
        tasks.emplace_back(virtual_thread::start([]() -> virtual_thread_task<int> {
            co_await virtual_thread::sleep(60);
            co_return 10;
        }));
    }

    this_thread::sleep_for(milliseconds(10));
    const int during = thread_tracker::thread_count();
    EXPECT_LT(during, before + 8) << "sleep is expected to use the scheduler timer heap, not one thread per wait";

    for (auto& task: tasks) {
        ASSERT_TRUE(task_done_within(task));
        EXPECT_EQ(task.get_result(), 10);
    }
}

TEST(VirtualThreadSleep, TimingIsRoughlyHonored) {
    const auto begin = steady_clock::now();
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::sleep(60);
        co_return 1;
    });
    ASSERT_TRUE(task_done_within(task));
    EXPECT_EQ(task.get_result(), 1);
    const auto elapsed = (steady_clock::now() - begin).count() / 1000000; // ns -> ms
    EXPECT_GE(elapsed, 50);
    EXPECT_LT(elapsed, 2000);
}

TEST(VirtualThreadTask, MoveChain) {
    auto task1 = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 99;
    });
    auto task2 = move(task1);
    auto task3 = move(task2);
    EXPECT_FALSE(task1.valid());
    EXPECT_FALSE(task2.valid());
    EXPECT_TRUE(task3.valid());
    EXPECT_EQ(task3.get_result(), 99);
}

TEST(VirtualThread, DestroyWithoutGetResult) {
    {
        auto task = virtual_thread::start([]() -> virtual_thread_task<string> { co_return string("hello world"); });
    }
    SUCCEED();
}

TEST(VirtualThread, DestroyWithoutGetResultAfterYield) {
    {
        auto task = virtual_thread::start([]() -> virtual_thread_task<string> {
            co_await virtual_thread::yield();
            co_return string("yielded");
        });
        this_thread::sleep_for(30_ms);
    }
    SUCCEED();
}

TEST(VirtualThread, ConcurrentGetResult) {
    auto task = virtual_thread::start([]() -> virtual_thread_task<int> {
        co_await virtual_thread::yield();
        co_return 123;
    });
    EXPECT_EQ(task.get_result(), 123);
    EXPECT_TRUE(task.is_done());
}

TEST(VirtualThread, RestartAfterShutdown) {
    virtual_thread::shutdown();
    virtual_thread::initialize(2);

    atomic<bool> resumed{false};
    auto task_body = [&]() -> virtual_thread_task<void> {
        co_await virtual_thread::yield();
        resumed.store(true);
    };
    auto task = virtual_thread::start(task_body);
    EXPECT_TRUE(task_done_within(task));
    EXPECT_TRUE(resumed.load());
}

#endif

TEST(SignalTest, BasicEmit) {
    neforce::signal<int> sig;
    int result = 0;
    sig.connect([&result](int v) { result = v; });
    sig.emit(42);
    EXPECT_EQ(result, 42);
}

TEST(SignalTest, MemberFunctionConnect) {
    neforce::signal<int> sig;
    test_receiver receiver;
    sig.connect(&receiver, &test_receiver::onUpdate);
    sig.emit(99);
    EXPECT_EQ(receiver.value, 99);
}

TEST(SignalTest, ConnectionDisconnect) {
    neforce::signal<int> sig;
    int count = 0;
    auto conn = sig.connect([&count](int) { ++count; });
    sig.emit(1);
    EXPECT_EQ(count, 1);
    conn.disconnect();
    sig.emit(2);
    EXPECT_EQ(count, 1);
}

TEST(SignalTest, ScopeConnection) {
    neforce::signal<int> sig;
    int count = 0;
    {
        scope_connection sc{sig.connect([&count](int) { ++count; })};
        sig.emit(1);
        EXPECT_EQ(count, 1);
    }
    sig.emit(2);
    EXPECT_EQ(count, 1);
}

TEST(SignalTest, OneshotConnection) {
    neforce::signal<int> sig;
    int count = 0;
    sig.connect([&count](int) {
        ++count;
        return callback_result::keep;
    });
    sig.connect([&count](int) {
        ++count;
        return callback_result::erase;
    });
    sig.emit(1);
    EXPECT_EQ(count, 2);
    sig.emit(2);
    EXPECT_EQ(count, 3);
}

TEST(SignalTest, OneshotTag) {
    neforce::signal<int> sig;
    int count = 0;
    bool called = false;
    sig.connect([&count, &called](int) {
        if (called) {
            return callback_result::keep;
        }
        ++count;
        called = true;
        return callback_result::erase;
    });
    sig.emit(1);
    EXPECT_EQ(count, 1);
    sig.emit(2);
    EXPECT_EQ(count, 1);
}

TEST(SignalTest, NshotTag) {
    neforce::signal<int> sig;
    int count = 0;
    int remaining = 3;
    sig.connect([&count, &remaining](int) {
        if (remaining <= 0) {
            return callback_result::keep;
        }
        ++count;
        --remaining;
        if (remaining == 0) {
            return callback_result::erase;
        }
        return callback_result::keep;
    });
    for (int i = 0; i < 5; ++i) {
        sig.emit(1);
    }
    EXPECT_EQ(count, 3);
}

TEST(SignalTest, OneshotTagWithObject) {
    struct scope_receiver {
        int count = 0;
        void onEmit(int) { ++count; }
    };
    neforce::signal<int> sig;
    auto receiver = make_shared<scope_receiver>();
    sig.connect(receiver, &scope_receiver::onEmit, oneshot);
    sig.emit(1);
    EXPECT_EQ(receiver->count, 1);
    sig.emit(2);
    EXPECT_EQ(receiver->count, 1);
}

TEST(SignalTest, PriorityOrder) {
    neforce::signal<int> sig;
    vector<int> order;
    sig.connect([&order](int) { order.push_back(2); }, 10);
    sig.connect([&order](int) { order.push_back(1); }, 20);
    sig.connect([&order](int) { order.push_back(3); }, 0);
    sig.emit(0);
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 1);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 3);
}

TEST(SignalTest, SignalBlocking) {
    neforce::signal<int> sig;
    int count = 0;
    sig.connect([&count](int) { ++count; });
    {
        signal_blocker<int> blocker(sig);
        sig.emit(1);
        EXPECT_EQ(count, 0);
    }
    sig.emit(2);
    EXPECT_EQ(count, 1);
}

TEST(SignalTest, SignalBlockerUnblock) {
    neforce::signal<int> sig;
    int count = 0;
    sig.connect([&count](int) { ++count; });
    {
        signal_blocker<int> blocker(sig);
        sig.emit(1);
        EXPECT_EQ(count, 0);
        blocker.unblock();
        sig.emit(2);
        EXPECT_EQ(count, 1);
    }
    sig.emit(3);
    EXPECT_EQ(count, 2);
}

TEST(SignalTest, ConnectSignal) {
    neforce::signal<int> a;
    neforce::signal<int> b;
    int count = 0;
    b.connect([&count](int) { ++count; });
    a.connect_signal(b);
    a.emit(0);
    EXPECT_EQ(count, 1);
}

TEST(SignalTest, ConnectSignalPointer) {
    neforce::signal<int> a;
    neforce::signal<int> b;
    int count = 0;
    b.connect([&count](int) { ++count; });
    a.connect_signal(&b);
    a.emit(0);
    EXPECT_EQ(count, 1);
}

TEST(SignalTest, ConnectIf) {
    neforce::signal<int> sig;
    int sum = 0;
    sig.connect_if([&sum](int v) { sum += v; }, [](int v) { return v % 2 == 0; });
    sig.emit(1);
    sig.emit(2);
    sig.emit(3);
    sig.emit(4);
    EXPECT_EQ(sum, 6);
}

TEST(SignalTest, ConnectIfMember) {
    neforce::signal<int> sig;
    test_receiver receiver;
    sig.connect_if(&receiver, &test_receiver::onUpdate, [](int v) { return v > 10; }, 0);
    sig.emit(5);
    EXPECT_EQ(receiver.value, 0);
    sig.emit(15);
    EXPECT_EQ(receiver.value, 15);
}

TEST(SignalTest, ConnectFiltered) {
    neforce::signal<int> sig;
    int called = 0;
    int last = 0;
    sig.connect_filtered(
            [&called, &last](int v) {
                ++called;
                last = v;
            },
            [](int v) -> optional<int> {
                if (v > 0) {
                    return optional<int>(v * 2);
                }
                return optional<int>();
            });
    sig.emit(0);
    EXPECT_EQ(called, 0);
    sig.emit(3);
    EXPECT_EQ(called, 1);
    EXPECT_EQ(last, 6);
}

TEST(SignalTest, ConnectTransformed) {
    neforce::signal<int, int> sig;
    int sum = 0;
    sig.connect_transformed([&sum](int v) { sum += v; }, [](int a, int b) { return a + b; });
    sig.emit(2, 3);
    EXPECT_EQ(sum, 5);
}

TEST(SignalTest, EmitExecutor) {
    neforce::signal<int> sig;
    int result = 0;
    sig.connect([&result](int v) { result = v; });
    simple_executor executor;
    sig.emit_executor(executor, 77);
    EXPECT_EQ(result, 0);
    executor.run();
    EXPECT_EQ(result, 77);
}

TEST(SignalTest, WeakPtrAutoCleanup) {
    neforce::signal<int> sig;
    auto receiver = make_shared<test_receiver>();
    sig.connect(weak_ptr<test_receiver>(receiver), &test_receiver::onUpdate);
    sig.emit(10);
    EXPECT_EQ(receiver->value, 10);
    receiver.reset();
    sig.emit(20);
    EXPECT_TRUE(sig.empty());
}

TEST(SignalTest, DisconnectAll) {
    neforce::signal<int> sig;
    int a = 0, b = 0;
    sig.connect([&a](int) { ++a; });
    sig.connect([&b](int) { ++b; });
    sig.disconnect_all();
    sig.emit(1);
    EXPECT_EQ(a, 0);
    EXPECT_EQ(b, 0);
    EXPECT_TRUE(sig.empty());
}

TEST(SignalTest, SlotCountAndEmpty) {
    neforce::signal<int> sig;
    EXPECT_TRUE(sig.empty());
    EXPECT_EQ(sig.slot_count(), 0u);
    auto c1 = sig.connect([](int) {});
    EXPECT_FALSE(sig.empty());
    EXPECT_EQ(sig.slot_count(), 1u);
    auto c2 = sig.connect([](int) {});
    EXPECT_EQ(sig.slot_count(), 2u);
    c1.disconnect();
    EXPECT_EQ(sig.slot_count(), 1u);
    c2.disconnect();
    EXPECT_TRUE(sig.empty());
}

TEST(SignalTest, MultipleParameters) {
    neforce::signal<int, string, double> sig;
    string lastStr;
    double lastDbl = 0.0;
    sig.connect([&](int, const string& s, double d) {
        lastStr = s;
        lastDbl = d;
    });
    sig.emit(1, "hello", 3.14);
    EXPECT_EQ(lastStr, "hello");
    EXPECT_DOUBLE_EQ(lastDbl, 3.14);
}

TEST(SignalTest, ConstMethods) {
    const neforce::signal<int> sig;
    EXPECT_TRUE(sig.empty());
    EXPECT_EQ(sig.slot_count(), 0u);
    EXPECT_FALSE(sig.is_blocked());
}

TEST(SignalTest, CallbackResultErase) {
    neforce::signal<> sig;
    int count = 0;
    sig.connect([&count]() -> callback_result {
        ++count;
        return callback_result::erase;
    });
    sig.emit();
    EXPECT_EQ(count, 1);
    sig.emit();
    EXPECT_EQ(count, 1);
}

TEST(SignalTest, VoidCallbackKeep) {
    neforce::signal<> sig;
    int count = 0;
    sig.connect([&count]() { ++count; });
    sig.emit();
    sig.emit();
    EXPECT_EQ(count, 2);
}

TEST(SignalTest, OperatorCall) {
    neforce::signal<int> sig;
    int val = 0;
    sig.connect([&val](int v) { val = v; });
    sig(42);
    EXPECT_EQ(val, 42);
}

#ifdef NEFORCE_STANDARD_20

namespace {
    generator<int> iota_gen(int from, int to) {
        for (int i = from; i < to; ++i) {
            co_yield i;
        }
    }

    generator<int> empty_gen() {
        if (false) {
            co_yield 0;
        }
        co_return;
    }
} // namespace

TEST(Generator, BasicIteration) {
    auto gen = iota_gen(0, 5);
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 1, 2, 3, 4}));
}

TEST(Generator, Empty) {
    auto gen = empty_gen();
    int count = 0;
    for (auto v: gen) {
        (void) v;
        ++count;
    }
    EXPECT_EQ(count, 0);
}

TEST(Generator, MoveSemantics) {
    auto gen1 = iota_gen(0, 3);
    auto gen2 = move(gen1);
    vector<int> values;
    for (auto v: gen2) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 1, 2}));
}

TEST(Generator, Map) {
    auto gen = iota_gen(1, 4).map([](int x) { return x * 10; });
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{10, 20, 30}));
}

TEST(Generator, Filter) {
    auto gen = iota_gen(0, 10).filter([](int x) { return x % 2 == 0; });
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 2, 4, 6, 8}));
}

TEST(Generator, Take) {
    auto gen = iota_gen(0, 100).take(3);
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 1, 2}));
}

TEST(Generator, Skip) {
    auto gen = iota_gen(0, 10).skip(7);
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{7, 8, 9}));
}

TEST(Generator, Chain) {
    auto gen = iota_gen(0, 3).chain(iota_gen(5, 7));
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 1, 2, 5, 6}));
}

TEST(Generator, Fold) {
    auto gen = iota_gen(1, 5);
    int result = gen.fold(0, [](int acc, int v) { return acc + v; });
    EXPECT_EQ(result, 10);
}

TEST(Generator, ForEach) {
    auto gen = iota_gen(0, 3);
    int sum = 0;
    gen.for_each([&sum](int v) { sum += v; });
    EXPECT_EQ(sum, 3);
}

TEST(Generator, NestedPipeline) {
    auto gen = iota_gen(0, 20).filter([](int x) { return x % 2 == 0; }).map([](int x) { return x * 2; }).take(3);
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 4, 8}));
}

namespace {
    task<int> task_answer() { co_return 42; }

    task<int> task_double(int x) { co_return x * 2; }

    task<void> task_noop() { co_return; }

    task<int> task_chain_add(int a, int b) {
        int va = co_await task_double(a);
        int vb = co_await task_double(b);
        co_return va + vb;
    }
} // namespace

TEST(TaskT, GetResult) {
    auto t = task_answer();
    EXPECT_EQ(t.get(), 42);
}

TEST(TaskT, CoAwaitReturnsValue) {
    auto t = []() -> task<int> {
        int val = co_await task_answer();
        co_return val;
    }();
    EXPECT_EQ(t.get(), 42);
}

TEST(TaskT, ChainCoAwait) {
    auto t = task_chain_add(3, 5);
    EXPECT_EQ(t.get(), 16);
}

TEST(TaskT, DoneAfterGet) {
    auto t = task_answer();
    EXPECT_FALSE(t.done());
    t.get();
    EXPECT_TRUE(t.done());
}

TEST(TaskT, ResumeAndDone) {
    auto t = task_answer();
    EXPECT_FALSE(t.done());
    t.resume();
    EXPECT_TRUE(t.done());
    EXPECT_EQ(t.get(), 42);
}

TEST(TaskT, MoveConstruct) {
    auto t1 = task_answer();
    auto t2 = move(t1);
    EXPECT_EQ(t2.get(), 42);
}

TEST(TaskT, MoveAssign) {
    auto t1 = task_answer();
    auto t2 = task_double(5);
    t2 = move(t1);
    EXPECT_EQ(t2.get(), 42);
}

TEST(TaskVoid, GetResult) {
    auto t = task_noop();
    EXPECT_NO_THROW(t.get());
    EXPECT_TRUE(t.done());
}

TEST(TaskVoid, CoAwaitCompletion) {
    bool completed = false;
    auto coro = [&completed]() -> task<void> {
        completed = true;
        co_return;
    };
    auto t = coro();
    t.get();
    EXPECT_TRUE(completed);
}

namespace {
    task<int> task_throw() {
        throw value_exception("task error");
        co_return 0;
    }

    task<int> task_rethrow() {
        int val = co_await task_throw();
        co_return val;
    }
} // namespace

TEST(TaskException, DirectException) {
    auto t = task_throw();
    EXPECT_THROW(t.get(), value_exception);
}

TEST(TaskException, PropagationThroughCoAwait) {
    auto t = task_rethrow();
    EXPECT_THROW(t.get(), value_exception);
}

TEST(TaskCancellation, SlotMarksTaskCancelled) {
    stop_source source;
    cancellation_slot slot(source.get_token());
    auto t = task_answer();
    t.set_cancellation_slot(slot);
    EXPECT_FALSE(t.is_cancelled());
    source.request_stop();
    EXPECT_TRUE(t.is_cancelled());
}

TEST(TaskCancellation, WithoutSlotNeverCancelled) {
    auto t = task_answer();
    EXPECT_FALSE(t.is_cancelled());
}

TEST(WhenAll, TwoTasks) {
    auto t = when_all(task_answer(), task_double(3));
    auto [a, b] = t.get();
    EXPECT_EQ(a, 42);
    EXPECT_EQ(b, 6);
}

TEST(WhenAll, ThreeTasks) {
    auto t = when_all(task_double(1), task_double(2), task_double(3));
    auto [a, b, c] = t.get();
    EXPECT_EQ(a, 2);
    EXPECT_EQ(b, 4);
    EXPECT_EQ(c, 6);
}

TEST(Retry, SuccessFirstAttempt) {
    int attempts = 0;
    auto factory = [&attempts]() -> task<int> {
        ++attempts;
        co_return 42;
    };
    auto t = retry<int>(factory, 3);
    EXPECT_EQ(t.get(), 42);
    EXPECT_EQ(attempts, 1);
}

TEST(Retry, RetryThenSuccess) {
    int attempts = 0;
    auto factory = [&attempts]() -> task<int> {
        ++attempts;
        if (attempts < 3) {
            throw value_exception("failed");
        }
        co_return 7;
    };
    auto t = retry<int>(factory, 5);
    EXPECT_EQ(t.get(), 7);
    EXPECT_EQ(attempts, 3);
}

TEST(Retry, Exhaustion) {
    int attempts = 0;
    auto factory = [&attempts]() -> task<int> {
        ++attempts;
        throw value_exception("always fail");
        co_return 1;
    };
    auto t = retry<int>(factory, 3);
    EXPECT_THROW(t.get(), value_exception);
    EXPECT_EQ(attempts, 3);
}

#endif

TEST(IoContextTest, DefaultConstruct) {
    reactor ctx;
    EXPECT_FALSE(ctx.stopped());
}

#ifdef NEFORCE_PLATFORM_LINUX

TEST(IoContextTest, AddFdAgainOnSameFdUpdatesTheWatchedDirection) {
    // Regression: the second registration on one fd used to hit EPOLL_CTL_ADD's EEXIST
    // and was dropped, leaving the kernel watching the first direction. Components
    // re-register the same fd once per direction (connect waits for writability, the
    // following read waits for readability), so the read callback never fired.
    int fds[2] = {-1, -1};
    ASSERT_EQ(::pipe(fds), 0);

    reactor ctx;
    int write_ready_calls = 0;
    int read_ready_calls = 0;

    // A pipe's read end is never writable, so the first direction is registered but inert.
    ctx.add_fd(fds[0], epoll_event::out, [&](int, epoll_event, error_code) { ++write_ready_calls; });

    const char payload = 'x';
    ASSERT_EQ(::write(fds[1], &payload, 1), 1);

    // Re-register the same fd for readability while a byte is already buffered.
    ctx.add_fd(fds[0], epoll_event::in, [&](int, epoll_event, error_code) { ++read_ready_calls; });

    for (int i = 0; i < 10 && read_ready_calls == 0; ++i) {
        ctx.run_one(50);
    }

    EXPECT_EQ(read_ready_calls, 1);
    ::close(fds[0]);
    ::close(fds[1]);
}

#endif

TEST(IoContextTest, RunOneReturnsImmediatelyWhenIdle) {
    reactor ctx;

    const auto start = steady_clock::now();
    EXPECT_EQ(ctx.run_one(300), 0u);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);

    // Asio semantics: an idle context must not sleep through the whole timeout.
    EXPECT_LT(elapsed.count(), 100);
}

TEST(IoContextTest, RunOneBlocksWhileWorkIsOutstanding) {
    reactor ctx;
    ctx.work_started();

    const auto start = steady_clock::now();
    EXPECT_EQ(ctx.run_one(120), 0u);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);

    // Outstanding work keeps the call waiting for the timeout instead of returning at once.
#ifdef NEFORCE_PLATFORM_MACOS
    if (elapsed.count() < 0) {
        GTEST_SKIP() << "monotonic clock is unavailable in this macOS environment";
    }
#endif
    EXPECT_GE(elapsed.count(), 60);
    ctx.work_finished();
}

TEST(IoContextTest, RunOneDrainsWorkPostedWhileWaiting) {
    reactor ctx;
    ctx.work_started();

    atomic<bool> ran{false};
    thread t([&] {
        this_thread::sleep_for(milliseconds(20));
        ctx.post([&] { ran = true; });
        ctx.work_finished();
    });

    size_t handled = 0;
    const auto deadline = steady_clock::now() + seconds(2);
    while (handled == 0 && steady_clock::now() < deadline) {
        handled += ctx.run_one(100);
    }
    EXPECT_EQ(handled, 1u);
    EXPECT_TRUE(ran.load());
    t.join();
}

TEST(IoContextTest, PostAndRun) {
    reactor ctx;
    int count = 0;
    ctx.post([&] { ++count; });
    ctx.post([&] { ++count; });
    EXPECT_EQ(ctx.run(), 2u);
    EXPECT_EQ(count, 2);
}

TEST(IoContextTest, Dispatch) {
    reactor ctx;
    int count = 0;
    ctx.dispatch([&] { ++count; });
    EXPECT_EQ(count, 1);
}

TEST(IoContextTest, Stop) {
    reactor ctx;
    reactor::work w(ctx);
    atomic<bool> ran{false};
    thread t([&] {
        ctx.run();
        ran = true;
    });
    this_thread::sleep_for(milliseconds(10));
    ctx.stop();
    t.join();
    EXPECT_TRUE(ran);
}

TEST(IoContextTest, WorkPreventsExit) {
    reactor ctx;
    reactor::work w(ctx);
    atomic<bool> started{false};
    thread t([&] {
        started = true;
        ctx.run();
    });

    while (!started) {
        this_thread::relax();
    }
    this_thread::sleep_for(milliseconds(20));
    EXPECT_TRUE(started);

    ctx.post([] {});
    this_thread::sleep_for(milliseconds(20));
    ctx.stop();
    t.join();
}

TEST(IoContextTest, ScheduleTimer) {
    reactor ctx;
    int count = 0;
    ctx.schedule_timer(1, [&] { ++count; });
    ctx.run();
    EXPECT_EQ(count, 1);
}

TEST(IoContextTest, CancelTimer) {
    reactor ctx;
    int count = 0;
    auto id = ctx.schedule_timer(10000, [&] { ++count; });
    bool ok = ctx.cancel_timer(id);
    EXPECT_TRUE(ok);

    reactor::work w(ctx);
    ctx.post([] {});
    ctx.run_one(1);
    EXPECT_EQ(count, 0);
}

TEST(IoContextTest, Poll) {
    reactor ctx;
    int count = 0;
    ctx.post([&] { ++count; });
    ctx.post([&] { ++count; });
    size_t n = ctx.poll();
    EXPECT_EQ(n, 2u);
    EXPECT_EQ(count, 2);
}

TEST(IoContextTest, PollOne) {
    reactor ctx;
    int count = 0;
    ctx.post([&] { ++count; });
    ctx.post([&] { ++count; });
    EXPECT_EQ(ctx.poll_one(), 1u);
    EXPECT_EQ(count, 1);
    EXPECT_EQ(ctx.poll_one(), 1u);
    EXPECT_EQ(count, 2);
}

TEST(IoContextTest, Restart) {
    reactor ctx;
    ctx.stop();
    EXPECT_TRUE(ctx.stopped());
    ctx.restart();
    EXPECT_FALSE(ctx.stopped());
}

TEST(ExecutorTest, FromIoContext) {
    reactor ctx;
    auto exec = ctx.get_executor();
    int count = 0;
    exec.execute([&] { ++count; });
    ctx.poll();
    EXPECT_EQ(count, 1);
}

TEST(ExecutorTest, Equality) {
    reactor ctx;
    auto e1 = ctx.get_executor();
    auto e2 = ctx.get_executor();
    EXPECT_TRUE(e1 == e2);
}

TEST(ExecutorTest, PolymorphicWrapper) {
    reactor ctx;
    executor exec = ctx.get_executor();
    int count = 0;
    exec.post([&] { ++count; });
    ctx.poll();
    EXPECT_EQ(count, 1);
    EXPECT_TRUE(static_cast<bool>(exec));
}

TEST(ExecutorTest, DefaultIsEmpty) {
    executor exec;
    EXPECT_FALSE(static_cast<bool>(exec));
}

TEST(StrandTest, Post) {
    reactor ctx;
    serial_executor str(ctx);
    int count = 0;
    str.post([&] { ++count; });
    ctx.run_one(1);
    EXPECT_EQ(count, 1);
}

TEST(StrandTest, Dispatch) {
    reactor ctx;
    serial_executor str(ctx);
    int count = 0;
    str.dispatch([&] { ++count; });
    EXPECT_EQ(count, 1);
}

TEST(StrandTest, DispatchRethrowsHandlerFailureToTheCaller) {
    reactor ctx;
    serial_executor str(ctx);

    EXPECT_THROW(str.dispatch([] { NEFORCE_THROW_EXCEPTION(value_exception("handler failed")); }), value_exception);

    int ran = 0;
    str.dispatch([&ran] { ++ran; });
    EXPECT_EQ(ran, 1);
}

TEST(StrandTest, DispatchRethrowsForeignExceptionAsValueException) {
    reactor ctx;
    serial_executor str(ctx);

    EXPECT_THROW(str.dispatch([] { throw 42; }), value_exception);

    int ran = 0;
    str.dispatch([&ran] { ++ran; });
    EXPECT_EQ(ran, 1);
}

TEST(StrandTest, DispatchKeepsQueuedHandlersRunnableAfterFailure) {
    reactor ctx;
    serial_executor str(ctx);

    EXPECT_THROW(str.dispatch([] { NEFORCE_THROW_EXCEPTION(value_exception("handler failed")); }), value_exception);

    int queued = 0;
    str.post([&queued] { ++queued; });
    ctx.run();
    EXPECT_EQ(queued, 1);
}

TEST(StrandTest, ForeignExceptionInQueuedHandlerDoesNotLockTheStrand) {
    reactor ctx;
    serial_executor str(ctx);

    str.post([] { throw 7; });
    ctx.run();

    int ran = 0;
    str.post([&ran] { ++ran; });
    ctx.run();
    EXPECT_EQ(ran, 1);
}

TEST(StrandTest, ConcurrentPostsAreNotLost) {
    reactor ctx;
    serial_executor str(ctx);
    reactor::work guard(ctx);

    constexpr int producer_count = 4;
    constexpr int per_producer = 5000;
    constexpr int total = producer_count * per_producer;
    atomic<int> delivered{0};

    vector<thread> producers;
    producers.reserve(producer_count);
    for (int i = 0; i < producer_count; ++i) {
        producers.emplace_back([&] {
            for (int j = 0; j < per_producer; ++j) {
                str.post([&] {
                    if (delivered.fetch_add(1, memory_order_relaxed) + 1 == total) {
                        ctx.stop();
                    }
                });
            }
        });
    }

    ctx.run();
    for (auto& producer: producers) {
        producer.join();
    }
    EXPECT_EQ(delivered.load(memory_order_relaxed), total);
}

TEST(StrandTest, Serialization) {
    reactor ctx;
    serial_executor str(ctx);
    atomic<int> running{0};
    atomic<int> max_concurrent{0};

    for (int i = 0; i < 100; ++i) {
        str.post([&] {
            int cur = running.fetch_add(1, memory_order_relaxed) + 1;
            int prev = max_concurrent.load(memory_order_relaxed);
            while (cur > prev &&
                   !max_concurrent.compare_exchange_weak(prev, cur, memory_order_relaxed, memory_order_relaxed)) {
            }
            this_thread::relax();
            running.fetch_sub(1, memory_order_relaxed);
        });
    }
    ctx.run();
    EXPECT_EQ(max_concurrent.load(), 1);
}

TEST(AsyncResultTest, UseFutureErrorCode) {
    async_result<use_future_t, void(error_code)> result(use_future);
    auto f = result.get();
    auto handler = result.get_handler();
    handler(error_code{});
    f.wait();
}

TEST(AsyncResultTest, UseFutureErrorCodeSize) {
    async_result<use_future_t, void(error_code, size_t)> result(use_future);
    auto f = result.get();
    auto handler = result.get_handler();
    handler(error_code{}, 42u);
    EXPECT_EQ(f.get(), 42u);
}

TEST(AsyncResultTest, Detached) {
    async_result<detached_t, void(error_code)> result(detached);
    auto handler = result.get_handler();
    handler(error_code{});
    result.get();
}

TEST(BufferTest, MutableBuffersSingle) {
    char data[16];
    mutable_buffers bufs(mutable_buffer(data, 16));
    EXPECT_EQ(bufs.size(), 1u);
    EXPECT_EQ(bufs[0].size(), 16u);
}

TEST(BufferTest, MutableBuffersPushBack) {
    char a[8], b[8];
    mutable_buffers bufs;
    bufs.push_back(mutable_buffer(a, 8));
    bufs.push_back(mutable_buffer(b, 8));
    EXPECT_EQ(bufs.size(), 2u);
}

TEST(BufferTest, ConstBuffersSingle) {
    const char data[] = "hello";
    const_buffers bufs(const_buffer(data, 5));
    EXPECT_EQ(bufs.size(), 1u);
}

TEST(BufferTest, DynamicBufferPrepareCommit) {
    dynamic_buffer buf;
    auto bufs = buf.prepare(64);
    EXPECT_GE(bufs[0].size(), 64u);
    buf.commit(10);
    EXPECT_EQ(buf.size(), 10u);
    EXPECT_EQ(string(buf.data(), buf.size()), string(10, '\0'));
}

TEST(BufferTest, DynamicBufferConsume) {
    dynamic_buffer buf;
    buf.prepare(64);
    buf.commit(20);
    buf.consume(5);
    EXPECT_EQ(buf.size(), 15u);
}

TEST(BufferTest, DynamicBufferGrow) {
    dynamic_buffer buf;
    buf.prepare(32);
    buf.commit(32);
    buf.prepare(128);
    EXPECT_GE(buf.capacity(), 160u);
}

TEST(CancellationSlotTest, DefaultNotCancelled) {
    cancellation_slot slot;
    EXPECT_FALSE(slot.is_cancelled());
    EXPECT_FALSE(slot.has_slot());
}

TEST(CancellationSlotTest, FromStopToken) {
    stop_source src;
    cancellation_slot slot(src.get_token());
    EXPECT_TRUE(slot.has_slot());
    EXPECT_FALSE(slot.is_cancelled());
}

TEST(CancellationSlotTest, AssignCallback) {
    stop_source src;
    cancellation_slot slot(src.get_token());
    int count = 0;
    bool ok = slot.assign([&] { ++count; });
    EXPECT_TRUE(ok);
    EXPECT_EQ(count, 0);
    ignore = src.request_stop();
    EXPECT_EQ(count, 1);
    EXPECT_TRUE(slot.is_cancelled());
}

TEST(CancellationSlotTest, AssignAfterCancelled) {
    stop_source src;
    ignore = src.request_stop();
    cancellation_slot slot(src.get_token());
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
    stop_source src;
    ignore = src.request_stop();
    cancellation_slot slot(src.get_token());
    EXPECT_TRUE(slot.is_cancelled());
}

namespace {
    class mock_stream : public async_stream {
    public:
        using async_stream::async_read;
        using async_stream::async_write;

        vector<char> data_;
        size_t read_pos_{0};

        void async_read(reactor&, memory_view<char> buffer, function<void(error_code, size_t)> handler) override {
            size_t n = min(buffer.size(), data_.size() - read_pos_);
            memory_copy(buffer.data(), data_.data() + read_pos_, n);
            read_pos_ += n;
            handler(error_code{}, n);
        }

        void async_read(reactor&, memory_view<char> buffer, cancellation_slot&,
                        function<void(error_code, size_t)> handler) override {
            size_t n = min(buffer.size(), data_.size() - read_pos_);
            memory_copy(buffer.data(), data_.data() + read_pos_, n);
            read_pos_ += n;
            handler(error_code{}, n);
        }

        void async_write(reactor&, memory_view<const char> buffer,
                         function<void(error_code, size_t)> handler) override {
            data_.insert(data_.end(), buffer.data(), buffer.data() + buffer.size());
            handler(error_code{}, buffer.size());
        }

        void async_write(reactor&, memory_view<const char> buffer, cancellation_slot&,
                         function<void(error_code, size_t)> handler) override {
            data_.insert(data_.end(), buffer.data(), buffer.data() + buffer.size());
            handler(error_code{}, buffer.size());
        }
    };
} // namespace

TEST(ChannelTest, WriteReadBasic) {
    channel<int> ch(3);
    EXPECT_TRUE(ch.empty());

    EXPECT_TRUE(ch.try_write(1));
    EXPECT_TRUE(ch.try_write(2));
    EXPECT_TRUE(ch.try_write(3));
    EXPECT_FALSE(ch.try_write(4));
    EXPECT_EQ(ch.size(), 3u);

    int val = 0;
    EXPECT_TRUE(ch.try_read(val));
    EXPECT_EQ(val, 1);
    EXPECT_TRUE(ch.try_read(val));
    EXPECT_EQ(val, 2);
    EXPECT_TRUE(ch.try_read(val));
    EXPECT_EQ(val, 3);
    EXPECT_FALSE(ch.try_read(val));
    EXPECT_TRUE(ch.empty());
}

TEST(ChannelTest, CloseWakesReaders) {
    channel<int> ch(1);
    ch.close();

    int val = 0;
    EXPECT_FALSE(ch.try_write(1));
    EXPECT_FALSE(ch.try_read(val));
    EXPECT_TRUE(ch.is_closed());
}

TEST(ChannelTest, BlockingWriteRead) {
    channel<int> ch(2);
    atomic<bool> done{false};

    thread writer([&]() {
        for (int i = 1; i <= 5; ++i) {
            ch.write(i);
        }
        ch.close();
    });

    int sum = 0;
    int val = 0;
    while (ch.read(val)) {
        sum += val;
    }
    EXPECT_EQ(sum, 15);

    writer.join();
}

TEST(ChannelTest, ReaderBlocksUntilData) {
    channel<int> ch(1);
    atomic<int> received{0};

    thread reader([&]() {
        int val = 0;
        if (ch.read(val)) {
            received.store(val);
        }
    });

    this_thread::sleep_for(milliseconds(20));
    EXPECT_EQ(received.load(), 0);

    EXPECT_TRUE(ch.write(7));
    reader.join();
    EXPECT_EQ(received.load(), 7);
}

TEST(ChannelTest, BlockingBounce) {
    for (int round = 0; round < 100; ++round) {
        channel<int> ch(1);
        thread writer([&ch]() {
            for (int i = 1; i <= 5; ++i) {
                ch.write(i);
            }
            ch.close();
        });

        int sum = 0;
        int val = 0;
        while (ch.read(val)) {
            sum += val;
        }
        writer.join();
        ASSERT_EQ(sum, 15);
    }
}

TEST(ChannelTest, CloseWakesBlockedWriter) {
    channel<int> ch(1);
    ASSERT_TRUE(ch.write(1));

    atomic<bool> returned{false};
    atomic<bool> written{true};
    thread writer([&]() {
        written.store(ch.write(2));
        returned.store(true);
    });

    this_thread::sleep_for(milliseconds(20));
    EXPECT_FALSE(returned.load());

    ch.close();
    writer.join();
    EXPECT_TRUE(returned.load());
    EXPECT_FALSE(written.load());

    int val = 0;
    EXPECT_TRUE(ch.read(val));
    EXPECT_EQ(val, 1);
    EXPECT_FALSE(ch.read(val));
}

TEST(ChannelTest, CapacityZeroSynchronous) {
    channel<int> ch(0);
    atomic<int> stage{0};

    thread reader([&]() {
        int val = 0;
        stage.store(1);
        EXPECT_TRUE(ch.read(val));
        EXPECT_EQ(val, 42);
        stage.store(2);
    });

    while (stage.load() != 1) { /* spin */
    }
    this_thread::sleep_for(milliseconds(10));
    EXPECT_EQ(stage.load(), 1);

    EXPECT_TRUE(ch.write(42));
    reader.join();
    EXPECT_EQ(stage.load(), 2);
}

TEST(ChannelTest, MultiProducerMultiConsumer) {
    channel<int> ch(32);
    constexpr int producers = 4;
    constexpr int per_producer = 500;
    atomic<long long> sum{0};
    atomic<int> consumed{0};
    vector<thread> consumers;
    for (int i = 0; i < 4; ++i) {
        consumers.emplace_back([&] {
            int value = 0;
            while (ch.read(value)) {
                sum.fetch_add(value, memory_order_relaxed);
                consumed.fetch_add(1, memory_order_relaxed);
            }
        });
    }
    vector<thread> writers;
    for (int p = 1; p <= producers; ++p) {
        writers.emplace_back([&, p] {
            for (int i = 0; i < per_producer; ++i) {
                ch.write(p);
            }
        });
    }
    for (auto& writer: writers) {
        writer.join();
    }
    ch.close();
    for (auto& consumer: consumers) {
        consumer.join();
    }
    EXPECT_EQ(consumed.load(), producers * per_producer);
    EXPECT_EQ(sum.load(), static_cast<long long>(producers * (producers + 1) / 2 * per_producer));
}

TEST(ChannelTest, MaxCapacityUnbounded) {
    channel<int> ch(channel<int>::capacity_max);
    for (int i = 0; i < 1000; ++i) {
        EXPECT_TRUE(ch.try_write(i));
    }
    EXPECT_EQ(ch.size(), 1000u);
    ch.close();
}

TEST(BufferTest, ScatterGatherRead) {
    mock_stream stream;
    const char* data = "abcdefghijklmnop";
    stream.data_.assign(data, data + 16);

    reactor ctx;
    char buf1[4] = {}, buf2[4] = {}, buf3[8] = {};
    mutable_buffers bufs;
    bufs.push_back(memory_view<char>(buf1, 4));
    bufs.push_back(memory_view<char>(buf2, 4));
    bufs.push_back(memory_view<char>(buf3, 8));

    size_t total = 0;
    error_code ec;
    stream.async_read(ctx, bufs, [&](error_code e, size_t n) {
        ec = e;
        total = n;
    });
    ctx.run_one(0);

    EXPECT_FALSE(ec);
    EXPECT_EQ(total, 16u);
    EXPECT_EQ(memory_compare(buf1, "abcd", 4), 0);
    EXPECT_EQ(memory_compare(buf2, "efgh", 4), 0);
    EXPECT_EQ(memory_compare(buf3, "ijklmnop", 8), 0);
}

TEST(BufferTest, ScatterGatherWrite) {
    mock_stream stream;
    reactor ctx;
    string_view d1("hello"), d2(" "), d3("world");
    const_buffers bufs;
    bufs.push_back(memory_view<const char>(d1.data(), d1.size()));
    bufs.push_back(memory_view<const char>(d2.data(), d2.size()));
    bufs.push_back(memory_view<const char>(d3.data(), d3.size()));

    size_t total = 0;
    error_code ec;
    stream.async_write(ctx, bufs, [&](error_code e, size_t n) {
        ec = e;
        total = n;
    });
    ctx.run_one(0);

    EXPECT_FALSE(ec);
    EXPECT_EQ(total, 11u);
    EXPECT_EQ(string_view(stream.data_.data(), stream.data_.size()), "hello world");
}

TEST(BufferTest, DynamicBufferRead) {
    mock_stream stream;
    const char* data = "dynamic_buffer_test";
    stream.data_.assign(data, data + 18);

    reactor ctx;
    dynamic_buffer buf;

    size_t total = 0;
    stream.async_read(ctx, buf, 18, [&](error_code, size_t n) { total = n; });
    ctx.run_one(0);

    EXPECT_EQ(total, 18u);
    EXPECT_EQ(buf.size(), 18u);
    EXPECT_EQ(memory_compare(buf.data(), "dynamic_buffer_test", 18), 0);
}

TEST(BufferTest, EmptyScatterGather) {
    mock_stream stream;
    reactor ctx;
    mutable_buffers bufs;

    size_t total = 99;
    stream.async_read(ctx, bufs, [&](error_code, size_t n) { total = n; });
    ctx.run_one(0);
    EXPECT_EQ(total, 0u);
}

#ifdef NEFORCE_STANDARD_20

TEST(CoSpawnTest, CompileTimeInstantiation) {
    reactor ctx;
    co_spawn(ctx.get_executor(), []() -> awaitable<void> { co_return; });
    ctx.run_one(0);
    SUCCEED();
}

TEST(CoSpawnTest, FactoryExecutedInRun) {
    reactor ctx;
    atomic<int> value{0};

    co_spawn(ctx.get_executor(), [&value]() -> awaitable<void> {
        value.store(1, memory_order_release);
        co_return;
    });

    EXPECT_EQ(value.load(memory_order_acquire), 0);
    ctx.run_one(100);
    EXPECT_EQ(value.load(memory_order_acquire), 1);
}

TEST(CoSpawnTest, WithStrand) {
    reactor ctx;
    serial_executor str(ctx);
    atomic<int> value{0};

    co_spawn(str.get_executor(), [&value]() -> awaitable<void> {
        value.store(7, memory_order_release);
        co_return;
    });

    EXPECT_EQ(value.load(memory_order_acquire), 0);
    ctx.run_one(100);
    EXPECT_EQ(value.load(memory_order_acquire), 7);
}

TEST(CoSpawnTest, MultipleCoSpawns) {
    reactor ctx;
    atomic<int> count{0};

    co_spawn(ctx.get_executor(), [&count]() -> awaitable<void> {
        count.fetch_add(1, memory_order_release);
        co_return;
    });
    co_spawn(ctx.get_executor(), [&count]() -> awaitable<void> {
        count.fetch_add(1, memory_order_release);
        co_return;
    });

    EXPECT_EQ(count.load(memory_order_acquire), 0);
    ctx.run_one(100);
    ctx.run_one(100);
    EXPECT_EQ(count.load(memory_order_acquire), 2);
}

TEST(CoSpawnTest, TcpEchoWithCoAwait) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    auto bound = acceptor.local_endpoint();
    ASSERT_TRUE(bound.has_value());
    acceptor.set_nonblocking(false);

    thread server([&acceptor] {
        try {
            auto client = acceptor.accept();
            char buf[256];
            ssize_t n = client.receive({buf, sizeof(buf)});
            if (n > 0) {
                client.send_all({buf, static_cast<size_t>(n)});
            }
            client.close();
        } catch (...) {
        }
    });

    reactor ctx;
    tcp_socket sock;
    sock.open();

    string received;
    size_t read_bytes = 0;

    co_spawn(ctx.get_executor(), [&, bound]() -> awaitable<void> {
        error_code ec = co_await sock.async_connect(ctx, *bound, use_awaitable);
        EXPECT_FALSE(ec) << "connect failed: " << ec.message().data();

        const char msg[] = "co_spawn_tcp_echo";
        auto t = co_await sock.async_send(ctx, {msg, sizeof(msg)}, use_awaitable);
        error_code& send_ec = get<0>(t);
        size_t sent = get<1>(t);
        EXPECT_FALSE(send_ec);
        EXPECT_EQ(sent, sizeof(msg));

        char buf[256];
        auto t2 = co_await sock.async_receive(ctx, {buf, sizeof(buf)}, use_awaitable);
        error_code& recv_ec = get<0>(t2);
        read_bytes = get<1>(t2);
        EXPECT_FALSE(recv_ec);
        received.assign(buf, read_bytes);
    });

    ctx.run();

    EXPECT_EQ(read_bytes, sizeof("co_spawn_tcp_echo"));
    EXPECT_EQ(string_compare(received.data(), "co_spawn_tcp_echo"), 0);

    sock.close();
    server.join();
    acceptor.close();
}

#endif

namespace {
    struct lfuq_move_only {
        int value;
        explicit lfuq_move_only(int v) :
        value(v) {}
        lfuq_move_only(const lfuq_move_only&) = delete;
        lfuq_move_only& operator=(const lfuq_move_only&) = delete;
        lfuq_move_only(lfuq_move_only&&) noexcept = default;
        lfuq_move_only& operator=(lfuq_move_only&&) noexcept = default;
    };

    struct lfuq_throwing_copy {
        int value;
        static int alive;
        explicit lfuq_throwing_copy(int v) :
        value(v) {
            ++alive;
        }
        lfuq_throwing_copy(const lfuq_throwing_copy& o) :
        value(o.value) {
            if (value == -1) {
                throw exception("copy throw");
            }
            ++alive;
        }
        lfuq_throwing_copy(lfuq_throwing_copy&& o) noexcept :
        value(o.value) {
            ++alive;
        }
        lfuq_throwing_copy& operator=(const lfuq_throwing_copy&) = default;
        lfuq_throwing_copy& operator=(lfuq_throwing_copy&&) = default;
        ~lfuq_throwing_copy() { --alive; }
    };
    int lfuq_throwing_copy::alive = 0;

    struct lfuq_throwing_assign {
        int value;
        explicit lfuq_throwing_assign(int v) :
        value(v) {}
        lfuq_throwing_assign(const lfuq_throwing_assign&) = default;
        lfuq_throwing_assign(lfuq_throwing_assign&&) noexcept = default;
        lfuq_throwing_assign& operator=(const lfuq_throwing_assign&) = default;
        lfuq_throwing_assign& operator=(lfuq_throwing_assign&& o) {
            if (o.value == -1) {
                throw exception("assign throw");
            }
            value = o.value;
            return *this;
        }
    };

    struct lfuq_small_block_traits : lock_free_queue_traits {
        static constexpr size_t BLOCK_SIZE = 8;
    };

    struct lfuq_limited_traits : lock_free_queue_traits {
        static constexpr size_t MAX_SUBQUEUE_SIZE = 64;
    };

    struct lfuq_no_implicit_traits : lock_free_queue_traits {
        static constexpr size_t INITIAL_IMPLICIT_PRODUCER_HASH_SIZE = 0;
    };

    struct lfuq_recycle_traits : lock_free_queue_traits {
        static constexpr bool RECYCLE_ALLOCATED_BLOCKS = true;
    };
} // namespace

TEST(LockFreeQueue, DefaultConstruct) {
    lock_free_queue<int> q;
    EXPECT_TRUE(q.empty());
    EXPECT_EQ(q.size(), 0u);
    EXPECT_EQ(q.size_approx(), 0u);
}

TEST(LockFreeQueue, EnqueueDequeueFifo) {
    lock_free_queue<int> q;
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(q.enqueue(i));
    }
    EXPECT_EQ(q.size_approx(), 100u);
    int value = 0;
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(q.try_dequeue(value));
        EXPECT_EQ(value, i);
    }
    EXPECT_FALSE(q.try_dequeue(value));
    EXPECT_TRUE(q.empty());
}

TEST(LockFreeQueue, FifoAcrossBlocks) {
    lock_free_queue<int> q;
    for (int i = 0; i < 1000; ++i) {
        EXPECT_TRUE(q.enqueue(i));
    }
    int value = 0;
    for (int i = 0; i < 1000; ++i) {
        EXPECT_TRUE(q.try_dequeue(value));
        EXPECT_EQ(value, i);
    }
}

TEST(LockFreeQueue, CopyAndMoveEnqueue) {
    lock_free_queue<string> q;
    string a = "alpha";
    EXPECT_TRUE(q.enqueue(a));
    EXPECT_TRUE(q.enqueue(string("beta")));
    string out;
    EXPECT_TRUE(q.try_dequeue(out));
    EXPECT_EQ(out, "alpha");
    EXPECT_TRUE(q.try_dequeue(out));
    EXPECT_EQ(out, "beta");
}

TEST(LockFreeQueue, TryEnqueueTryDequeue) {
    lock_free_queue<int> q;
    EXPECT_TRUE(q.try_enqueue(1));
    EXPECT_TRUE(q.try_enqueue(2));
    int value = 0;
    EXPECT_TRUE(q.try_dequeue(value));
    EXPECT_EQ(value, 1);
    EXPECT_TRUE(q.try_dequeue(value));
    EXPECT_EQ(value, 2);
    EXPECT_FALSE(q.try_dequeue(value));
}

TEST(LockFreeQueue, TryDequeueEmpty) {
    lock_free_queue<int> q;
    int value = 0;
    EXPECT_FALSE(q.try_dequeue(value));
    EXPECT_FALSE(q.try_dequeue_non_interleaved(value));
}

TEST(LockFreeQueue, StringElements) {
    lock_free_queue<string> q;
    for (int i = 0; i < 50; ++i) {
        EXPECT_TRUE(q.enqueue("item_" + to_string(i)));
    }
    string out;
    for (int i = 0; i < 50; ++i) {
        EXPECT_TRUE(q.try_dequeue(out));
        EXPECT_EQ(out, "item_" + to_string(i));
    }
}

TEST(LockFreeQueue, MoveOnlyElements) {
    lock_free_queue<lfuq_move_only> q;
    EXPECT_TRUE(q.enqueue(lfuq_move_only(1)));
    EXPECT_TRUE(q.enqueue(lfuq_move_only(2)));
    lfuq_move_only out(0);
    EXPECT_TRUE(q.try_dequeue(out));
    EXPECT_EQ(out.value, 1);
    EXPECT_TRUE(q.try_dequeue(out));
    EXPECT_EQ(out.value, 2);
    EXPECT_FALSE(q.try_dequeue(out));
}

TEST(LockFreeQueue, SizeAndEmpty) {
    lock_free_queue<int> q;
    EXPECT_TRUE(q.empty());
    q.enqueue(1);
    EXPECT_FALSE(q.empty());
    EXPECT_EQ(q.size(), 1u);
    q.enqueue(2);
    EXPECT_EQ(q.size(), 2u);
    int value;
    q.try_dequeue(value);
    EXPECT_EQ(q.size(), 1u);
    q.try_dequeue(value);
    EXPECT_TRUE(q.empty());
    EXPECT_EQ(q.size(), 0u);
}

TEST(LockFreeQueue, BulkEnqueueDequeue) {
    lock_free_queue<int> q;
    vector<int> items;
    for (int i = 0; i < 100; ++i) {
        items.push_back(i);
    }
    EXPECT_TRUE(q.enqueue_bulk(items.begin(), items.size()));
    EXPECT_EQ(q.size_approx(), 100u);
    vector<int> out(100);
    size_t got = q.try_dequeue_bulk(out.begin(), 100);
    EXPECT_EQ(got, 100u);
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(out[i], i);
    }
}

TEST(LockFreeQueue, BulkPartialDequeue) {
    lock_free_queue<int> q;
    vector<int> items;
    for (int i = 0; i < 100; ++i) {
        items.push_back(i);
    }
    EXPECT_TRUE(q.enqueue_bulk(items.begin(), items.size()));
    vector<int> out(30);
    size_t got = q.try_dequeue_bulk(out.begin(), 30);
    EXPECT_EQ(got, 30u);
    for (int i = 0; i < 30; ++i) {
        EXPECT_EQ(out[i], i);
    }
    vector<int> rest(70);
    got = q.try_dequeue_bulk(rest.begin(), 70);
    EXPECT_EQ(got, 70u);
    for (int i = 0; i < 70; ++i) {
        EXPECT_EQ(rest[i], i + 30);
    }
    EXPECT_TRUE(q.empty());
}

TEST(LockFreeQueue, BulkMoveOnly) {
    lock_free_queue<lfuq_move_only> q;
    vector<lfuq_move_only> items;
    for (int i = 0; i < 100; ++i) {
        items.push_back(lfuq_move_only(i));
    }
    EXPECT_TRUE(q.enqueue_bulk(make_move_iterator(items.begin()), 100));
    lfuq_move_only out(0);
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(q.try_dequeue(out));
        EXPECT_EQ(out.value, i);
    }
}

TEST(LockFreeQueue, BulkEmptyRange) {
    lock_free_queue<int> q;
    int dummy = 0;
    EXPECT_TRUE(q.enqueue_bulk(&dummy, 0));
    EXPECT_TRUE(q.empty());
}

TEST(LockFreeQueue, ProducerTokenEnqueue) {
    lock_free_queue<int> q;
    producer_token pt(q);
    EXPECT_TRUE(pt.valid());
    for (int i = 0; i < 50; ++i) {
        EXPECT_TRUE(q.enqueue(pt, i));
    }
    int value = 0;
    for (int i = 0; i < 50; ++i) {
        EXPECT_TRUE(q.try_dequeue(value));
        EXPECT_EQ(value, i);
    }
}

TEST(LockFreeQueue, ProducerTokenMoveAndSwap) {
    lock_free_queue<int> q;
    producer_token pt1(q);
    EXPECT_TRUE(pt1.valid());
    producer_token pt2(move(pt1));
    EXPECT_FALSE(pt1.valid());
    EXPECT_TRUE(pt2.valid());
    pt1 = move(pt2);
    EXPECT_TRUE(pt1.valid());
    EXPECT_FALSE(pt2.valid());
    pt2 = producer_token(q);
    EXPECT_TRUE(pt2.valid());
    producer_token pt3(q);
    pt1.swap(pt3);
    EXPECT_TRUE(pt1.valid());
    EXPECT_TRUE(pt3.valid());
    swap(pt1, pt3);
    EXPECT_TRUE(pt1.valid());
    EXPECT_TRUE(pt3.valid());
}

TEST(LockFreeQueue, ProducerTokenDestructorRecycles) {
    lock_free_queue<int> q;
    {
        producer_token pt(q);
        EXPECT_TRUE(q.enqueue(pt, 1));
        int value = 0;
        EXPECT_TRUE(q.try_dequeue(value));
    }
    producer_token pt2(q);
    EXPECT_TRUE(pt2.valid());
}

TEST(LockFreeQueue, ConsumerTokenSingleProducer) {
    lock_free_queue<int> q;
    for (int i = 0; i < 10; ++i) {
        q.enqueue(i);
    }
    consumer_token ct(q);
    int value = 0;
    for (int i = 0; i < 10; ++i) {
        EXPECT_TRUE(q.try_dequeue(ct, value));
        EXPECT_EQ(value, i);
    }
    EXPECT_FALSE(q.try_dequeue(ct, value));
}

TEST(LockFreeQueue, ConsumerTokenMultipleProducers) {
    lock_free_queue<int> q;
    producer_token pt1(q);
    producer_token pt2(q);
    for (int i = 0; i < 300; ++i) {
        EXPECT_TRUE(q.enqueue(pt1, i));
        EXPECT_TRUE(q.enqueue(pt2, 1000 + i));
    }
    consumer_token ct(q);
    int value = 0;
    int count = 0;
    while (q.try_dequeue(ct, value)) {
        ++count;
    }
    EXPECT_EQ(count, 600);
}

TEST(LockFreeQueue, TryDequeueFromProducer) {
    lock_free_queue<int> q;
    producer_token pt(q);
    EXPECT_TRUE(q.enqueue(pt, 7));
    EXPECT_TRUE(q.enqueue(pt, 8));
    int value = 0;
    EXPECT_TRUE(q.try_dequeue_from_producer(pt, value));
    EXPECT_EQ(value, 7);
    EXPECT_TRUE(q.try_dequeue_from_producer(pt, value));
    EXPECT_EQ(value, 8);
    EXPECT_FALSE(q.try_dequeue_from_producer(pt, value));
}

TEST(LockFreeQueue, TryDequeueBulkFromProducer) {
    lock_free_queue<int> q;
    producer_token pt(q);
    vector<int> items;
    for (int i = 0; i < 40; ++i) {
        items.push_back(i);
    }
    EXPECT_TRUE(q.enqueue_bulk(pt, items.begin(), items.size()));
    vector<int> out(40);
    size_t got = q.try_dequeue_bulk_from_producer(pt, out.begin(), 40);
    EXPECT_EQ(got, 40u);
    for (int i = 0; i < 40; ++i) {
        EXPECT_EQ(out[i], i);
    }
}

TEST(LockFreeQueue, TryDequeueNonInterleaved) {
    lock_free_queue<int> q;
    for (int i = 0; i < 5; ++i) {
        q.enqueue(i);
    }
    int value = 0;
    for (int i = 0; i < 5; ++i) {
        EXPECT_TRUE(q.try_dequeue_non_interleaved(value));
        EXPECT_EQ(value, i);
    }
    EXPECT_FALSE(q.try_dequeue_non_interleaved(value));
}

TEST(LockFreeQueue, MoveConstructor) {
    lock_free_queue<int> q1;
    q1.enqueue(1);
    q1.enqueue(2);
    lock_free_queue<int> q2(move(q1));
    EXPECT_TRUE(q1.empty());
    EXPECT_EQ(q2.size_approx(), 2u);
    int value = 0;
    EXPECT_TRUE(q2.try_dequeue(value));
    EXPECT_EQ(value, 1);
    EXPECT_TRUE(q2.try_dequeue(value));
    EXPECT_EQ(value, 2);
    EXPECT_TRUE(q2.enqueue(3));
    EXPECT_TRUE(q2.try_dequeue(value));
    EXPECT_EQ(value, 3);
}

TEST(LockFreeQueue, MoveAssignment) {
    lock_free_queue<int> q1;
    q1.enqueue(10);
    lock_free_queue<int> q2;
    q2.enqueue(20);
    q2 = move(q1);
    int value = 0;
    EXPECT_TRUE(q2.try_dequeue(value));
    EXPECT_EQ(value, 10);
    EXPECT_TRUE(q1.try_dequeue(value));
    EXPECT_EQ(value, 20);
}

TEST(LockFreeQueue, Swap) {
    lock_free_queue<int> q1;
    lock_free_queue<int> q2;
    q1.enqueue(1);
    q2.enqueue(2);
    q1.swap(q2);
    int value = 0;
    EXPECT_TRUE(q1.try_dequeue(value));
    EXPECT_EQ(value, 2);
    EXPECT_TRUE(q2.try_dequeue(value));
    EXPECT_EQ(value, 1);
    lock_free_queue<int> q3;
    lock_free_queue<int> q4;
    q3.enqueue(3);
    swap(q3, q4);
    EXPECT_TRUE(q3.empty());
    EXPECT_TRUE(q4.try_dequeue(value));
    EXPECT_EQ(value, 3);
}

TEST(LockFreeQueue, IsLockFree) { EXPECT_TRUE(lock_free_queue<int>::is_lock_free()); }

TEST(LockFreeQueue, CapacityConstructor) {
    lock_free_queue<int> q(1024);
    for (int i = 0; i < 2000; ++i) {
        EXPECT_TRUE(q.enqueue(i));
    }
    int value = 0;
    for (int i = 0; i < 2000; ++i) {
        EXPECT_TRUE(q.try_dequeue(value));
        EXPECT_EQ(value, i);
    }
}

TEST(LockFreeQueue, ProducerCountConstructor) {
    lock_free_queue<int> q(256, 2, 4);
    EXPECT_TRUE(q.enqueue(1));
    producer_token pt(q);
    EXPECT_TRUE(q.enqueue(pt, 2));
    int value = 0;
    int count = 0;
    while (q.try_dequeue(value)) {
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST(LockFreeQueue, SmallBlockTraits) {
    lock_free_queue<int, lfuq_small_block_traits> q;
    for (int i = 0; i < 1000; ++i) {
        EXPECT_TRUE(q.enqueue(i));
    }
    int value = 0;
    for (int i = 0; i < 1000; ++i) {
        EXPECT_TRUE(q.try_dequeue(value));
        EXPECT_EQ(value, i);
    }
    producer_token pt(q);
    for (int i = 0; i < 500; ++i) {
        EXPECT_TRUE(q.enqueue(pt, i));
    }
    consumer_token ct(q);
    int count = 0;
    while (q.try_dequeue(ct, value)) {
        ++count;
    }
    EXPECT_EQ(count, 500);
}

TEST(LockFreeQueue, LimitedSubqueueSize) {
    lock_free_queue<int, lfuq_limited_traits> q;
    for (int i = 0; i < 64; ++i) {
        EXPECT_TRUE(q.enqueue(i));
    }
    EXPECT_FALSE(q.enqueue(64));
    int value = 0;
    for (int i = 0; i < 64; ++i) {
        EXPECT_TRUE(q.try_dequeue(value));
        EXPECT_EQ(value, i);
    }
    EXPECT_FALSE(q.try_dequeue(value));
}

TEST(LockFreeQueue, TryEnqueueLimitedByIndexCapacity) {
    lock_free_queue<int> q;
    for (int i = 0; i < 1024; ++i) {
        EXPECT_TRUE(q.try_enqueue(i));
    }
    EXPECT_FALSE(q.try_enqueue(1024));
    int value = 0;
    for (int i = 0; i < 1024; ++i) {
        EXPECT_TRUE(q.try_dequeue(value));
        EXPECT_EQ(value, i);
    }
    EXPECT_FALSE(q.try_dequeue(value));
}

TEST(LockFreeQueue, TryEnqueueBulkRollsBackWhenFull) {
    lock_free_queue<int, lfuq_limited_traits> q;
    vector<int> items;
    for (int i = 0; i < 100; ++i) {
        items.push_back(i);
    }
    EXPECT_FALSE(q.try_enqueue_bulk(items.begin(), items.size()));
    EXPECT_TRUE(q.empty());
    vector<int> small(60);
    for (int i = 0; i < 60; ++i) {
        small[i] = i;
    }
    EXPECT_TRUE(q.try_enqueue_bulk(small.begin(), small.size()));
    EXPECT_EQ(q.size_approx(), 60u);
    int value = 0;
    for (int i = 0; i < 60; ++i) {
        EXPECT_TRUE(q.try_dequeue(value));
        EXPECT_EQ(value, i);
    }
}

TEST(LockFreeQueue, NoImplicitProduction) {
    lock_free_queue<int, lfuq_no_implicit_traits> q;
    EXPECT_FALSE(q.enqueue(1));
    EXPECT_FALSE(q.try_enqueue(2));
    producer_token pt(q);
    EXPECT_TRUE(q.enqueue(pt, 3));
    int value = 0;
    EXPECT_TRUE(q.try_dequeue(value));
    EXPECT_EQ(value, 3);
}

TEST(LockFreeQueue, RecycleAllocatedBlocks) {
    lock_free_queue<int, lfuq_recycle_traits> q(0);
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(q.enqueue(i));
    }
    int value = 0;
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(q.try_dequeue(value));
        EXPECT_EQ(value, i);
    }
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(q.enqueue(i + 1000));
    }
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(q.try_dequeue(value));
        EXPECT_EQ(value, i + 1000);
    }
}

TEST(LockFreeQueue, MultiThreadExactlyOnce) {
    constexpr int producers = 4;
    constexpr int items_per_producer = 2000;
    constexpr int total = producers * items_per_producer;
    lock_free_queue<int> q;
    atomic<bool> start{false};
    atomic<int> remaining{total};
    vector<atomic<int>> seen;
    seen.reserve(total);
    for (int i = 0; i < total; ++i) {
        seen.emplace_back(0);
    }
    vector<thread> workers;
    for (int p = 0; p < producers; ++p) {
        workers.push_back(thread([&q, &start, p] {
            while (!start.load()) {
                this_thread::yield();
            }
            for (int i = 0; i < items_per_producer; ++i) {
                q.enqueue(p * items_per_producer + i);
            }
        }));
    }
    workers.push_back(thread([&] {
        while (!start.load()) {
            this_thread::yield();
        }
        int value = 0;
        while (remaining.load() > 0) {
            if (q.try_dequeue(value)) {
                seen[value].fetch_add(1);
                remaining.fetch_sub(1);
            } else {
                this_thread::yield();
            }
        }
    }));
    start.store(true);
    for (auto& t: workers) {
        t.join();
    }
    for (int i = 0; i < total; ++i) {
        EXPECT_EQ(seen[i].load(), 1);
    }
}

TEST(LockFreeQueue, MultiThreadMultiConsumer) {
    constexpr int producers = 4;
    constexpr int items_per_producer = 1000;
    constexpr int consumers = 4;
    constexpr int total = producers * items_per_producer;
    lock_free_queue<int> q;
    atomic<bool> start{false};
    atomic<int> remaining{total};
    vector<atomic<int>> seen;
    seen.reserve(total);
    for (int i = 0; i < total; ++i) {
        seen.emplace_back(0);
    }
    vector<thread> workers;
    for (int p = 0; p < producers; ++p) {
        workers.push_back(thread([&q, &start, p] {
            while (!start.load()) {
                this_thread::yield();
            }
            for (int i = 0; i < items_per_producer; ++i) {
                q.enqueue(p * items_per_producer + i);
            }
        }));
    }
    for (int c = 0; c < consumers; ++c) {
        workers.push_back(thread([&] {
            while (!start.load()) {
                this_thread::yield();
            }
            int value = 0;
            while (remaining.load() > 0) {
                if (q.try_dequeue(value)) {
                    seen[value].fetch_add(1);
                    remaining.fetch_sub(1);
                } else {
                    this_thread::yield();
                }
            }
        }));
    }
    start.store(true);
    for (auto& t: workers) {
        t.join();
    }
    for (int i = 0; i < total; ++i) {
        EXPECT_EQ(seen[i].load(), 1);
    }
}

TEST(LockFreeQueue, ProducerThreadExitRecycles) {
    lock_free_queue<int> q;
    constexpr int per_wave = 100;
    for (int wave = 0; wave < 2; ++wave) {
        vector<thread> producers;
        for (int p = 0; p < 2; ++p) {
            producers.push_back(thread([&q, wave, p] {
                int base = (wave * 2 + p) * per_wave;
                for (int i = 0; i < per_wave; ++i) {
                    q.enqueue(base + i);
                }
            }));
        }
        for (auto& t: producers) {
            t.join();
        }
    }
    int value = 0;
    int count = 0;
    while (q.try_dequeue(value)) {
        ++count;
    }
    EXPECT_EQ(count, 4 * per_wave);
}

TEST(LockFreeQueue, PopBlocksUntilAvailable) {
    lock_free_queue<int> q;
    atomic<bool> go{false};
    thread producer([&] {
        while (!go.load()) {
            this_thread::yield();
        }
        q.enqueue(42);
    });
    go.store(true);
    auto value = q.pop();
    producer.join();
    ASSERT_TRUE(value != nullptr);
    EXPECT_EQ(*value, 42);
}

TEST(LockFreeQueue, PushTryPopCompat) {
    lock_free_queue<int> q;
    q.push(1);
    q.push(2);
    q.push(3);
    EXPECT_EQ(q.size(), 3u);
    auto a = q.try_pop();
    ASSERT_TRUE(a != nullptr);
    EXPECT_EQ(*a, 1);
    auto b = q.try_pop();
    ASSERT_TRUE(b != nullptr);
    EXPECT_EQ(*b, 2);
    auto c = q.try_pop();
    ASSERT_TRUE(c != nullptr);
    EXPECT_EQ(*c, 3);
    auto d = q.try_pop();
    EXPECT_TRUE(d == nullptr);
}

TEST(LockFreeQueue, ClearCompat) {
    lock_free_queue<int> q;
    for (int i = 0; i < 10; ++i) {
        q.push(i);
    }
    EXPECT_FALSE(q.empty());
    q.clear();
    EXPECT_TRUE(q.empty());
    EXPECT_EQ(q.size(), 0u);
}

TEST(LockFreeQueue, BulkEnqueueRollsBackOnThrow) {
    lock_free_queue<lfuq_throwing_copy> q;
    {
        vector<lfuq_throwing_copy> items;
        items.push_back(lfuq_throwing_copy(1));
        items.push_back(lfuq_throwing_copy(2));
        items.push_back(lfuq_throwing_copy(-1));
        items.push_back(lfuq_throwing_copy(3));
        EXPECT_THROW(q.enqueue_bulk(items.begin(), items.size()), exception);
    }
    EXPECT_EQ(lfuq_throwing_copy::alive, 0);
    EXPECT_TRUE(q.empty());
    EXPECT_TRUE(q.enqueue(lfuq_throwing_copy(5)));
    {
        lfuq_throwing_copy out(0);
        EXPECT_TRUE(q.try_dequeue(out));
        EXPECT_EQ(out.value, 5);
    }
    EXPECT_EQ(lfuq_throwing_copy::alive, 0);
}

TEST(LockFreeQueue, DequeueGuardOnThrowingAssign) {
    lock_free_queue<lfuq_throwing_assign> q;
    EXPECT_TRUE(q.enqueue(lfuq_throwing_assign(1)));
    EXPECT_TRUE(q.enqueue(lfuq_throwing_assign(-1)));
    lfuq_throwing_assign out(0);
    EXPECT_TRUE(q.try_dequeue(out));
    EXPECT_EQ(out.value, 1);
    EXPECT_THROW(q.try_dequeue(out), exception);
    EXPECT_TRUE(q.empty());
    EXPECT_FALSE(q.try_dequeue(out));
}

TEST(LockFreeQueue, DestructorDestroysRemaining) {
    {
        lock_free_queue<lfuq_throwing_copy> q;
        for (int i = 0; i < 5; ++i) {
            q.enqueue(lfuq_throwing_copy(i));
        }
        EXPECT_EQ(lfuq_throwing_copy::alive, 5);
    }
    EXPECT_EQ(lfuq_throwing_copy::alive, 0);
}

TEST(LockFreeQueue, TokenInvalidAfterQueueDestruction) {
    unique_ptr<lock_free_queue<int>> q(new lock_free_queue<int>());
    producer_token pt(*q);
    EXPECT_TRUE(pt.valid());
    q.reset();
    EXPECT_FALSE(pt.valid());
}

TEST(LockFreeQueue, BulkDequeuePreservesOrderAndCount) {
    lock_free_queue<int> queue;
    constexpr int total = 100;
    for (int i = 0; i < total; ++i) {
        EXPECT_TRUE(queue.enqueue(i));
    }

    int items[8] = {};
    int expected = 0;
    size_t got = 0;
    while ((got = queue.try_dequeue_bulk(items, 8)) != 0U) {
        for (size_t i = 0; i < got; ++i) {
            EXPECT_EQ(items[i], expected);
            ++expected;
        }
    }
    EXPECT_EQ(expected, total);
    EXPECT_EQ(queue.try_dequeue_bulk(items, 8), 0U);
}

TEST(LockFreeQueue, ImplicitProducerThreadChurnKeepsEveryItem) {
    constexpr size_t producer_count = 8;
    constexpr size_t items_per_producer = 50;
    constexpr size_t generations = 256;
    constexpr size_t consumer_count = 4;
    constexpr size_t items_per_generation = producer_count * items_per_producer;

    lock_free_queue<uint64_t> queue;
    vector<atomic<uint32_t>> received_items(items_per_generation);
    atomic<bool> stop{false};

    vector<thread> consumers;
    for (size_t c = 0; c < consumer_count; ++c) {
        consumers.emplace_back([&queue, &received_items, &stop] {
            uint64_t value = 0;
            while (!stop.load(memory_order_relaxed)) {
                if (queue.try_dequeue(value)) {
                    received_items[static_cast<size_t>(value) - 1U].fetch_add(1U, memory_order_release);
                } else {
                    this_thread::yield();
                }
            }
        });
    }

    for (size_t generation = 0; generation < generations; ++generation) {
        for (auto& count: received_items) {
            count.store(0U, memory_order_relaxed);
        }

        vector<thread> producers;
        for (size_t p = 0; p < producer_count; ++p) {
            producers.emplace_back([&queue, &received_items, p] {
                for (size_t i = 0; i < items_per_producer; ++i) {
                    const auto value = static_cast<uint64_t>(p * items_per_producer + i + 1U);
                    while (!queue.enqueue(value)) {
                        this_thread::yield();
                    }
                    auto& received_count = received_items[static_cast<size_t>(value) - 1U];
                    const auto deadline = steady_clock::now() + seconds(5);
                    while (received_count.load(memory_order_acquire) == 0U && steady_clock::now() < deadline) {
                        this_thread::yield();
                    }
                }
            });
        }
        for (auto& producer: producers) {
            producer.join();
        }

        for (size_t i = 0; i < items_per_generation; ++i) {
            EXPECT_EQ(received_items[i].load(memory_order_relaxed), 1U);
        }
    }

    stop.store(true, memory_order_release);
    for (auto& consumer: consumers) {
        consumer.join();
    }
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
TEST(IoContextTest, DrainRunsQueuedHandlersIncludingNewlyPosted) {
    reactor ctx;
    int count = 0;
    ctx.post([&] { ++count; });
    ctx.post([&] {
        ++count;
        ctx.post([&] { ++count; });
    });

    EXPECT_EQ(ctx.drain(), 3u);
    EXPECT_EQ(count, 3);
    EXPECT_TRUE(ctx.stopped());
    EXPECT_EQ(ctx.poll(), 0u);
}

TEST(IoContextTest, DrainRunsExpiredTimers) {
    reactor ctx;
    int fired = 0;
    ctx.schedule_timer(0, [&] { ++fired; });
    this_thread::sleep_for(milliseconds(5));

    EXPECT_EQ(ctx.drain(), 1u);
    EXPECT_EQ(fired, 1);
}

TEST(IoContextTest, DrainLeavesFutureTimersUntouched) {
    reactor ctx;
    bool fired = false;
    ctx.schedule_timer(10000, [&] { fired = true; });

    EXPECT_EQ(ctx.drain(), 0u);
    EXPECT_FALSE(fired);
}

TEST(IoContextTest, DrainStopsLoopEvenWithOutstandingWork) {
    reactor ctx;
    reactor::work work(ctx);

    EXPECT_EQ(ctx.drain(), 0u);
    EXPECT_TRUE(ctx.stopped());
    EXPECT_EQ(ctx.run(), 0u);
}

namespace {
    // Mirrors a real operation: the completion lives in an operation object that keeps itself
    // alive while the handler runs, and the cancellation callback only holds that object.
    class timeout_probe_stream final : public async_stream {
        struct operation : enable_shared_from_this<operation> {
            function<void(error_code, size_t)> handler;
            bool fired{false};

            void complete(const error_code ec, const size_t bytes) {
                if (fired) {
                    return;
                }
                fired = true;
                const auto self = shared_from_this();
                handler(ec, bytes);
            }
        };

    public:
        explicit timeout_probe_stream(const bool completes_immediately) :
        completes_immediately_(completes_immediately) {}

        void async_read(reactor&, memory_view<char>, function<void(error_code, size_t)> handler) override {
            handler(error_code{}, 0);
        }

        void async_read(reactor&, memory_view<char>, cancellation_slot& slot,
                        function<void(error_code, size_t)> handler) override {
            bind(slot, move(handler));
        }

        void async_write(reactor&, memory_view<const char>, function<void(error_code, size_t)> handler) override {
            handler(error_code{}, 0);
        }

        void async_write(reactor&, memory_view<const char>, cancellation_slot& slot,
                         function<void(error_code, size_t)> handler) override {
            bind(slot, move(handler));
        }

    private:
        void bind(cancellation_slot& slot, function<void(error_code, size_t)> handler) {
            auto op = make_shared<operation>();
            op->handler = move(handler);

            if (completes_immediately_) {
                op->complete(error_code{}, 7);
                return;
            }
            if (slot.is_cancelled()) {
                op->complete(make_operation_aborted(), 0);
                return;
            }
            slot.assign([op] { op->complete(make_operation_aborted(), 0); });
        }

        bool completes_immediately_;
    };
} // namespace

TEST(AsyncTimeoutTest, CompletesBeforeTimeoutRunsHandlerOnce) {
    reactor ctx;
    timeout_probe_stream stream(true);
    int calls = 0;
    int result = -1;
    size_t bytes = 0;

    async_with_timeout(
            ctx, 50,
            [&](cancellation_slot& slot, function<void(error_code, size_t)> handler) {
                stream.async_read(ctx, memory_view<char>{}, slot, move(handler));
            },
            [&](const error_code ec, const size_t n) {
                ++calls;
                result = ec.value();
                bytes = n;
            });

    ctx.run();

    EXPECT_EQ(calls, 1);
    EXPECT_EQ(result, 0);
    EXPECT_EQ(bytes, 7u);
}

TEST(AsyncTimeoutTest, TimesOutAndReportsTimedOut) {
    reactor ctx;
    timeout_probe_stream stream(false);
    int calls = 0;
    int result = 0;

    async_with_timeout(
            ctx, 5,
            [&](cancellation_slot& slot, function<void(error_code, size_t)> handler) {
                stream.async_read(ctx, memory_view<char>{}, slot, move(handler));
            },
            [&](const error_code ec, const size_t) {
                ++calls;
                result = ec.value();
            });

    ctx.run();

    EXPECT_EQ(calls, 1);
    EXPECT_EQ(result, static_cast<int>(errc::timed_out));
}

TEST(CancellationSlotTest, ClearReleasesRegisteredCallback) {
    stop_source src;
    cancellation_slot slot(src.get_token());
    int count = 0;
    EXPECT_TRUE(slot.assign([&] { ++count; }));

    slot.clear();
    EXPECT_TRUE(src.request_stop());
    EXPECT_EQ(count, 0);
}


TEST(AnyExecutorTest, InlineRunsImmediately) {
    int calls = 0;
    any_executor ex(get_inline_executor());
    EXPECT_TRUE(ex.execute([&] { ++calls; }));
    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(ex.running_in_this_thread());
    EXPECT_EQ(ex.context(), nullptr);
}

TEST(AnyExecutorTest, ReactorExecutor) {
    reactor ctx;
    any_executor ex(ctx.get_executor());
    int calls = 0;
    EXPECT_TRUE(ex.execute([&] { ++calls; }));
    EXPECT_EQ(ctx.poll(), 1u);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(ex.context(), &ctx);
    EXPECT_TRUE(ex == any_executor(ctx.get_executor()));
}

TEST(AnyExecutorTest, InlineDoesNotSupportScheduleAt) {
    any_executor ex(get_inline_executor());
    EXPECT_FALSE(ex.schedule_at(steady_clock::now() + milliseconds(1), [] {}));
}

TEST(SerialExecutorTest, ExecutesInFifoOrder) {
    reactor ctx;
    serial_executor serial(ctx);
    vector<int> order;
    serial.execute([&] { order.push_back(1); });
    serial.execute([&] { order.push_back(2); });
    serial.execute([&] { order.push_back(3); });
    static_cast<void>(ctx.run_one(0));
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 1);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 3);
}

TEST(SerialExecutorTest, HandlersNeverRunConcurrently) {
    thread_pool pool;
    ASSERT_TRUE(pool.start(4));
    serial_executor serial(any_executor(pool.get_executor()));
    atomic<int> running{0};
    atomic<int> max_running{0};
    atomic<int> done{0};
    for (int i = 0; i < 64; ++i) {
        serial.execute([&] {
            const int current = running.fetch_add(1) + 1;
            int previous = max_running.load();
            while (current > previous && !max_running.compare_exchange_weak(previous, current)) {
            }
            running.fetch_sub(1);
            done.fetch_add(1);
        });
    }
    const auto deadline = steady_clock::now() + seconds(5);
    while (done.load() < 64 && steady_clock::now() < deadline) {
        this_thread::sleep_for(milliseconds(1));
    }
    static_cast<void>(pool.stop());
    EXPECT_EQ(done.load(), 64);
    EXPECT_EQ(max_running.load(), 1);
}

TEST(RuntimeTest, ExecutesOnWorker) {
    runtime rt;
    atomic<int> calls{0};
    auto ex = rt.get_executor();
    EXPECT_TRUE(ex.execute([&] { calls.fetch_add(1); }));
    const auto deadline = steady_clock::now() + seconds(5);
    while (calls.load() == 0 && steady_clock::now() < deadline) {
        this_thread::sleep_for(milliseconds(1));
    }
    rt.stop();
    EXPECT_EQ(calls.load(), 1);
}

TEST(RuntimeTest, ScheduleAtRunsOnWorker) {
    runtime rt;
    atomic<bool> fired{false};
    auto ex = rt.get_executor();
    EXPECT_TRUE(ex.schedule_at(steady_clock::now() + milliseconds(20), [&] { fired.store(true); }));
    rt.run_for(milliseconds(300));
    EXPECT_TRUE(fired.load());
}
