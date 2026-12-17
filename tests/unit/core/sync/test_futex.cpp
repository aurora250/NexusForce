#include <NeForce/core/sync/futex.hpp>
#include <gtest/gtest.h>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/thread/thread.hpp>
using namespace neforce;

TEST(CoreFutexTest, DifferentValueAndNotifyWithoutWaiterPreserveMemory) {
    platform_wait_t word = 7;
    futex_wait(&word, 6);
    EXPECT_TRUE(futex_wait_until(&word, 6, false, 0, 0));
    futex_notify(&word, false);
    futex_notify(&word, true);
    EXPECT_EQ(word, 7);
}

TEST(CoreFutexTest, TimeoutAndMismatchedValuesReportExpectedResults) {
    platform_wait_t word = 3;
    EXPECT_TRUE(futex_wait_until(&word, 2, true, 0, 0, false));
    EXPECT_FALSE(futex_wait_until(&word, 3, true, 0, 0, false));
    const auto deadline = system_clock::now() + milliseconds(10);
    const auto sec = system_clock::to_seconds(deadline).count();
    const auto ns = deadline.since_epoch().count() - sec * 1000000000LL;
    EXPECT_FALSE(futex_wait_until(&word, 3, true, sec, ns, false));
    EXPECT_EQ(word, 3);
}

TEST(CoreFutexTest, WaiterIsWokenByValueChangeAndNotify) {
    platform_wait_t word = 0;
    int woken = 0;
    thread waiter([&word, &woken] {
        futex_wait(&word, 0);
        woken = 1;
    });
    thread second_waiter([&word] { futex_wait(&word, 0); });
    word = 1;
    futex_notify(&word, true);
    waiter.join();
    second_waiter.join();
    EXPECT_EQ(woken, 1);

    platform_wait_t single_word = 0;
    int single_woken = 0;
    thread single_waiter([&single_word, &single_woken] {
        futex_wait(&single_word, 0);
        single_woken = 1;
    });
    single_word = 2;
    futex_notify(&single_word, false);
    single_waiter.join();
    EXPECT_EQ(single_woken, 1);
    EXPECT_EQ(single_word, 2);
}

#ifdef NEFORCE_PLATFORM_LINUX
TEST(CoreFutexTest, LinuxFutexPrimitivesCoverSuccessAndErrorPaths) {
    alignas(8) int word = 0;
    EXPECT_EQ(futex(&word, futex_wait_flags::wake, 0, nullptr, 0, 0), 0);
    EXPECT_LT(futex(&word, static_cast<futex_wait_flags>(0x7f), 0, nullptr, 0, 0), 0);

    alignas(8) int source = 0;
    alignas(8) int destination = 0;
    EXPECT_EQ(futex_requeue(&source, 0, &destination, 0), 0);
    EXPECT_LT(futex_wake_op(nullptr, 0, nullptr, 0, 0, 0, 0), 0);

    alignas(8) int pi_word = 0;
    EXPECT_EQ(futex_lock_pi(&pi_word), 0);
    EXPECT_NE(futex_trylock_pi(&pi_word), 0);
    EXPECT_EQ(futex_unlock_pi(&pi_word), 0);
    EXPECT_EQ(futex_trylock_pi(&pi_word), 0);
    EXPECT_EQ(futex_unlock_pi(&pi_word), 0);
    EXPECT_LT(futex_unlock_pi(&pi_word), 0);

    alignas(8) int wait_word = 5;
    alignas(8) int requeue_word = 0;
    EXPECT_LT(futex_wait_requeue_pi(&wait_word, 4, &requeue_word), 0);
}
#endif
