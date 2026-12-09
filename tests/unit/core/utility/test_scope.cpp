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
