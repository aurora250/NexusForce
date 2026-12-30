#include <NeForce/core/time/scope_timer.hpp>
#include <NeForce/core/typeinfo/type_traits.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct fake_clock {
        using duration = nanoseconds;
        using rep = duration::rep;
        using period = duration::period;
        using time_point = neforce::time_point<fake_clock, duration>;

        static int64_t now_nanoseconds;

        static time_point now() noexcept { return time_point(duration(now_nanoseconds)); }
    };

    int64_t fake_clock::now_nanoseconds = 0;
} // namespace


static_assert(!is_copy_constructible_v<scope_timer>, "scoped_timer must not be copyable");
static_assert(!is_move_constructible_v<scope_timer>, "scoped_timer must not be movable");

TEST(ScopedTimerTest, RecordsElapsedOnDestruction) {
    fake_clock::now_nanoseconds = 1000;
    nanoseconds elapsed{};
    {
        basic_scope_timer<fake_clock> timer(elapsed);
        fake_clock::now_nanoseconds = 3500;
        EXPECT_EQ(timer.elapsed().count(), 2500);
    }
    EXPECT_EQ(elapsed.count(), 2500);
}

TEST(ScopedTimerTest, ResetMovesMeasurementOrigin) {
    fake_clock::now_nanoseconds = 0;
    nanoseconds elapsed{};
    {
        basic_scope_timer<fake_clock> timer(elapsed);
        fake_clock::now_nanoseconds = 100;
        timer.reset();
        fake_clock::now_nanoseconds = 400;
        EXPECT_EQ(timer.elapsed().count(), 300);
    }
    EXPECT_EQ(elapsed.count(), 300);
}

TEST(ScopedTimerTest, RecordsElapsedDuringExceptionUnwinding) {
    fake_clock::now_nanoseconds = 10;
    nanoseconds elapsed{};
    EXPECT_THROW(([&] {
                     basic_scope_timer<fake_clock> timer(elapsed);
                     fake_clock::now_nanoseconds = 60;
                     throw 1;
                 }()),
                 int);
    EXPECT_EQ(elapsed.count(), 50);
}

TEST(ScopedTimerTest, SteadyClockAliasMeasuresMonotonicElapsed) {
    nanoseconds elapsed{};
    {
        scope_timer timer(elapsed);
    }
    EXPECT_GE(elapsed.count(), 0);
}
