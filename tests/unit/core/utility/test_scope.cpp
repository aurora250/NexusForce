#include <NeForce/core/utility/scope.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ScopeExitTest, InvokeOnDestruction) {
    int counter = 0;
    auto lambda = [&] { ++counter; };
    {
        scope_exit guard(lambda);
        EXPECT_EQ(counter, 0);
    }
    EXPECT_EQ(counter, 1);
}

TEST(ScopeExitTest, ReleasePreventsInvocation) {
    int counter = 0;
    {
        auto guard = scope_exit([&] { ++counter; });
        guard.release();
    }
    EXPECT_EQ(counter, 0);
}

TEST(ScopeExitTest, MoveConstructorTransfersOwnership) {
    int counter = 0;
    {
        auto guard1 = scope_exit([&] { ++counter; });
        auto guard2 = move(guard1);
    }
    EXPECT_EQ(counter, 1);
}

TEST(ScopeExitTest, MoveConstructorSourceReleased) {
    int counter = 0;
    auto guard1 = scope_exit([&] { ++counter; });
    auto guard2 = move(guard1);
    guard2.release();
    EXPECT_EQ(counter, 0);
}

TEST(ScopeExitTest, DoubleReleaseSafe) {
    int counter = 0;
    {
        auto guard = scope_exit([&] { ++counter; });
        guard.release();
        guard.release();
    }
    EXPECT_EQ(counter, 0);
}

TEST(ScopeExitTest, ExceptionDuringConstructionCallsFunc) {
    struct throwing_functor {
        throwing_functor() = default;
        explicit throwing_functor(int) { throw exception("construct failed"); }
        void operator()() { FAIL() << "Should not be called"; }
    };
    bool called = false;
    throwing_functor func;
    try {
        scope_exit<throwing_functor> guard(throwing_functor{0});
    } catch (...) {
    }
}

TEST(ScopeExitTest, ExceptionDuringConstructionCallsPassedFunction) {
    struct create_throws {
        bool* p;
        explicit create_throws(bool* ptr) :
        p(ptr) {
            if (p) {
                throw exception("fail");
            }
        }
        void operator()() { *p = true; }
    };
    bool called = false;
    try {
        scope_exit<create_throws> guard(create_throws{&called});
    } catch (...) {
    }
}


TEST(ScopeFailTest, NoExceptionDoesNotInvoke) {
    int counter = 0;
    {
        auto guard = scope_fail([&] { ++counter; });
    }
    EXPECT_EQ(counter, 0);
}

TEST(ScopeFailTest, ExceptionInvokesGuard) {
    int counter = 0;
    try {
        auto guard = scope_fail([&] { ++counter; });
        throw exception("error");
    } catch (...) {
        EXPECT_EQ(counter, 1);
    }
}

TEST(ScopeFailTest, ReleasePreventsInvocation) {
    int counter = 0;
    try {
        auto guard = scope_fail([&] { ++counter; });
        guard.release();
        throw exception("error");
    } catch (...) {
    }
    EXPECT_EQ(counter, 0);
}

TEST(ScopeFailTest, MoveConstructorTransfers) {
    int counter = 0;
    try {
        auto guard1 = scope_fail([&] { ++counter; });
        auto guard2 = move(guard1);
        throw exception("error");
    } catch (...) {
    }
    EXPECT_EQ(counter, 1);
}

TEST(ScopeFailTest, MovedFromDoesNotFire) {
    int counter = 0;
    try {
        auto guard1 = scope_fail([&] { ++counter; });
        auto guard2 = move(guard1);
        throw exception("error");
    } catch (...) {
    }
    EXPECT_EQ(counter, 1);
}

TEST(ScopeFailTest, MultipleExceptions) {
    int counter = 0;
    try {
        auto guard = scope_fail([&] { ++counter; });
        try {
            throw 1;
        } catch (int) {
        }
        throw exception("outer");
    } catch (...) {
        EXPECT_EQ(counter, 1);
    }
}

TEST(ScopeFailTest, FiresWhenUncaughtExceptionsIncreases) {
    int counter = 0;
    auto outer = [&] {
        scope_fail guard([&] { ++counter; });
        throw 42;
    };
    try {
        outer();
    } catch (int) {
    }
    EXPECT_EQ(counter, 1);
}

TEST(ScopeSuccessTest, NormalExitInvokes) {
    int counter = 0;
    {
        auto guard = scope_success([&] { ++counter; });
    }
    EXPECT_EQ(counter, 1);
}

TEST(ScopeSuccessTest, ExceptionDoesNotInvoke) {
    int counter = 0;
    try {
        auto guard = scope_success([&] { ++counter; });
        throw exception("err");
    } catch (...) {
        EXPECT_EQ(counter, 0);
    }
}

TEST(ScopeSuccessTest, ReleasePreventsInvocation) {
    int counter = 0;
    {
        auto guard = scope_success([&] { ++counter; });
        guard.release();
    }
    EXPECT_EQ(counter, 0);
}

TEST(ScopeSuccessTest, MoveConstructorTransfers) {
    int counter = 0;
    {
        auto guard1 = scope_success([&] { ++counter; });
        auto guard2 = move(guard1);
    }
    EXPECT_EQ(counter, 1);
}

TEST(ScopeSuccessTest, MovedFromDoesNotFire) {
    int counter = 0;
    {
        auto guard1 = scope_success([&] { ++counter; });
        auto guard2 = move(guard1);
    }
    EXPECT_EQ(counter, 1);
}

TEST(ScopeSuccessTest, SuccessWhenExceptionCaughtInside) {
    int counter = 0;
    try {
        auto guard = scope_success([&] { ++counter; });
        try {
            throw 1;
        } catch (int) {
        }
    } catch (...) {
    }
    EXPECT_EQ(counter, 1);
}

TEST(ScopeFailExceptionTest, ConstructorThrowsCallsFunc) {
    struct throws_on_copy {
        bool* flag;
        throws_on_copy(bool* f) :
        flag(f) {}
        throws_on_copy(const throws_on_copy&) { throw exception("copy"); }
        void operator()() { *flag = true; }
    };
    bool called = false;
    throws_on_copy func(&called);
    try {
        scope_fail<throws_on_copy> guard(func);
    } catch (...) {
    }
    EXPECT_TRUE(called);
}

TEST(ScopeSuccessExceptionTest, ConstructorThrowsCallsFunc) {
    struct throws_on_copy {
        bool* flag;
        throws_on_copy(bool* f) :
        flag(f) {}
        throws_on_copy(const throws_on_copy&) { throw exception("copy"); }
        void operator()() { *flag = true; }
    };
    bool called = false;
    throws_on_copy func(&called);
    try {
        scope_success<throws_on_copy> guard(func);
    } catch (...) {
    }
    EXPECT_TRUE(called);
}

static_assert(!is_copy_assignable_v<scope_fail<void (*)()>>, "");
static_assert(!is_move_assignable_v<scope_fail<void (*)()>>, "");

static_assert(!is_copy_assignable_v<scope_success<void (*)()>>, "");
static_assert(!is_move_assignable_v<scope_success<void (*)()>>, "");

TEST(ScopeExitTest, ReleaseAfterMove) {
    int counter = 0;
    auto guard1 = scope_exit([&] { ++counter; });
    auto guard2 = move(guard1);
    guard1.release();
    EXPECT_EQ(counter, 0);
}

TEST(ScopeFailTest, CalledExactlyOnce) {
    int counter = 0;
    try {
        auto guard = scope_fail([&] { ++counter; });
        throw 1;
    } catch (int) {
    }
    EXPECT_EQ(counter, 1);
}

TEST(ScopeExitTest, DestructorSwallowsNeForceException) {
    bool called = false;
    {
        auto guard = scope_exit([&called] {
            called = true;
            NEFORCE_THROW_EXCEPTION(value_exception("scope exit failure"));
        });
    }
    EXPECT_TRUE(called);
}

TEST(ScopeGuardConstructionExceptionBranches, FailAndSuccessRunFunctionWhenFuncCopyThrows) {
    struct throwing_copy {
        bool* called;
        explicit throwing_copy(bool* ptr) :
        called(ptr) {}
        throwing_copy(const throwing_copy&) { throw value_exception("copy failed"); }
        throwing_copy(throwing_copy&&) noexcept = default;
        void operator()() { *called = true; }
    };
    bool fail_called = false;
    throwing_copy fail_func(&fail_called);
    bool fail_threw = false;
    try {
        scope_fail<throwing_copy> guard(fail_func);
    } catch (...) {
        fail_threw = true;
    }
    EXPECT_TRUE(fail_threw);
    EXPECT_TRUE(fail_called);

    bool success_called = false;
    throwing_copy success_func(&success_called);
    bool success_threw = false;
    try {
        scope_success<throwing_copy> guard(success_func);
    } catch (...) {
        success_threw = true;
    }
    EXPECT_TRUE(success_threw);
    EXPECT_TRUE(success_called);
}

TEST(ScopeConstructionTest, NonNothrowFunctorConstructionCoversTryConstructorPaths) {
    struct maybe_throwing_copy {
        bool* called;
        explicit maybe_throwing_copy(bool* pointer) :
        called(pointer) {}
        maybe_throwing_copy(const maybe_throwing_copy& other) :
        called(other.called) {}
        void operator()() { *called = true; }
    };

    bool exit_called = false;
    maybe_throwing_copy exit_func(&exit_called);
    {
        auto guard = scope_exit(exit_func);
    }
    EXPECT_TRUE(exit_called);

    bool fail_called = false;
    maybe_throwing_copy fail_func(&fail_called);
    {
        auto guard = scope_fail(fail_func);
    }
    EXPECT_FALSE(fail_called);

    bool success_called = false;
    maybe_throwing_copy success_func(&success_called);
    {
        auto guard = scope_success(success_func);
    }
    EXPECT_TRUE(success_called);
}

TEST(ScopeConditionalTest, ConditionalThrowingFunctorCoversNormalAndExceptionalPaths) {
    struct conditional_throw {
        bool throw_copy;
        bool throw_call;
        bool* called;
        conditional_throw(bool copy_flag, bool call_flag, bool* flag) :
        throw_copy(copy_flag),
        throw_call(call_flag),
        called(flag) {}
        conditional_throw(const conditional_throw& other) :
        throw_copy(other.throw_copy),
        throw_call(other.throw_call),
        called(other.called) {
            if (throw_copy) {
                throw value_exception("copy failed");
            }
        }
        conditional_throw(conditional_throw&& other) noexcept = default;
        void operator()() {
            if (throw_call) {
                throw value_exception("call failed");
            }
            if (called != nullptr) {
                *called = true;
            }
        }
    };

    bool exit_called = false;
    conditional_throw exit_normal(false, false, &exit_called);
    {
        auto guard = scope_exit(exit_normal);
    }
    EXPECT_TRUE(exit_called);

    bool exit_throw_called = false;
    conditional_throw exit_throw(false, true, &exit_throw_called);
    {
        auto guard = scope_exit(exit_throw);
    }
    EXPECT_FALSE(exit_throw_called);

    bool fail_called = false;
    conditional_throw fail_normal(false, false, &fail_called);
    {
        auto guard = scope_fail(fail_normal);
    }
    EXPECT_FALSE(fail_called);

    bool fail_throw_called = false;
    conditional_throw fail_copy_throw(true, false, &fail_throw_called);
    bool fail_threw = false;
    try {
        auto guard = scope_fail(fail_copy_throw);
    } catch (...) {
        fail_threw = true;
    }
    EXPECT_TRUE(fail_threw);
    EXPECT_TRUE(fail_throw_called);

    bool success_called = false;
    conditional_throw success_normal(false, false, &success_called);
    {
        auto guard = scope_success(success_normal);
    }
    EXPECT_TRUE(success_called);

    bool success_throw_called = false;
    conditional_throw success_copy_throw(true, false, &success_throw_called);
    bool success_threw = false;
    try {
        auto guard = scope_success(success_copy_throw);
    } catch (...) {
        success_threw = true;
    }
    EXPECT_TRUE(success_threw);
    EXPECT_TRUE(success_throw_called);
    bool exit_copy_called = false;
    conditional_throw exit_copy_throw(true, false, &exit_copy_called);
    bool exit_copy_threw = false;
    try {
        auto guard = scope_exit(exit_copy_throw);
    } catch (...) {
        exit_copy_threw = true;
    }
    EXPECT_TRUE(exit_copy_threw);
    EXPECT_TRUE(exit_copy_called);

    bool fail_active_called = false;
    conditional_throw fail_active(false, false, &fail_active_called);
    try {
        auto guard = scope_fail(fail_active);
        throw value_exception("unwind");
    } catch (...) {
    }
    EXPECT_TRUE(fail_active_called);

    bool fail_throwing_called = false;
    conditional_throw fail_throwing(false, true, &fail_throwing_called);
    bool fail_destructor_caught = false;
    try {
        auto guard = scope_fail(fail_throwing);
        throw value_exception("unwind");
    } catch (const value_exception&) {
        fail_destructor_caught = true;
    }
    EXPECT_TRUE(fail_destructor_caught);

    bool success_throwing_called = false;
    conditional_throw success_throwing(false, true, &success_throwing_called);
    EXPECT_NO_THROW({
        auto guard = scope_success(success_throwing);
    });

}
