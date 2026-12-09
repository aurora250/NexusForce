#include <NeForce/core/async/future/promise.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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

#endif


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
