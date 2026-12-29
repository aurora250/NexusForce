#include <NeForce/core/exception/terminate.hpp>
#include <NeForce/core/system/console.hpp>
#include <gtest/gtest.h>
#include <csignal>
using namespace neforce;

TEST(TerminateTest, AbortTerminatesWithCode1) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EXIT({ neforce::abort(); }, ::testing::ExitedWithCode(3), ".*");
#else
    EXPECT_EXIT({ neforce::abort(); }, ::testing::KilledBySignal(SIGABRT), ".*");
#endif
}

TEST(TerminateTest, ExitWithStatus0) {
    EXPECT_EXIT({ neforce::exit(0); }, ::testing::ExitedWithCode(0), ".*");
}

TEST(TerminateTest, ExitWithStatus42) {
    EXPECT_EXIT({ neforce::exit(42); }, ::testing::ExitedWithCode(42), ".*");
}

TEST(TerminateTest, ImmediateExitStatus) {
    EXPECT_EXIT({ immediate_exit(7); }, ::testing::ExitedWithCode(7), ".*");
}

TEST(TerminateTest, QuickExitStatus) {
    EXPECT_EXIT({ neforce::quick_exit(99); }, ::testing::ExitedWithCode(99), ".*");
}

TEST(TerminateTest, TerminateCallsHandlerAndAborts) {
    const auto previous = neforce::get_terminate();
    neforce::set_terminate([]() { eprint("custom_terminate"); });
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EXIT({ neforce::terminate(); }, ::testing::ExitedWithCode(3), "custom_terminate");
#else
    EXPECT_EXIT({ neforce::terminate(); }, ::testing::KilledBySignal(SIGABRT), "custom_terminate");
#endif
    neforce::set_terminate(previous);
}

TEST(TerminateTest, GetTerminateReturnsInstalledHandler) {
    const auto previous = get_terminate();
    neforce::set_terminate([]() {});
    EXPECT_NE(get_terminate(), nullptr);
    neforce::set_terminate(previous);
    EXPECT_EQ(get_terminate(), previous);
}

TEST(TerminateTest, ExitHandlersCalledInReverseOrder) {
    EXPECT_EXIT(
            {
                neforce::set_exit([]() { eprint("A"); });
                neforce::set_exit([]() { eprint("B"); });
                neforce::set_exit([]() { eprint("C"); });
                neforce::exit(0);
            },
            ::testing::ExitedWithCode(0), "CBA");
}

TEST(TerminateTest, QuickExitHandlersCalledInReverseOrder) {
    EXPECT_EXIT(
            {
                neforce::set_quick_exit([]() { eprint("1"); });
                neforce::set_quick_exit([]() { eprint("2"); });
                neforce::quick_exit(0);
            },
            ::testing::ExitedWithCode(0), "21");
}

TEST(TerminateTest, ImmediateExitDoesNotCallExitHandlers) {
    EXPECT_EXIT(
            {
                neforce::set_exit([]() { print("should_not_appear"); });
                neforce::immediate_exit(5);
            },
            ::testing::ExitedWithCode(5), "");
}

TEST(TerminateTest, QuickExitDoesNotCallExitHandlers) {
    EXPECT_EXIT(
            {
                neforce::set_exit([]() { print("should_not_appear"); });
                neforce::quick_exit(8);
            },
            ::testing::ExitedWithCode(8), "");
}

TEST(TerminateTest, ExitHandlerRegistrationRejectsNullAndOverflow) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    constexpr int kAbortExit = 3;
#else
    constexpr int kAbortExit = 0;
#endif
    (void) kAbortExit;
    EXPECT_EXIT(
            {
                if (neforce::set_exit(nullptr) != -1) {
                    neforce::immediate_exit(11);
                }
                for (int i = 0; i < 32; ++i) {
                    const auto handler = []() {};
                    if (neforce::set_exit(handler) != 0) {
                        neforce::immediate_exit(12);
                    }
                }
                if (neforce::set_exit([]() {}) != -1) {
                    neforce::immediate_exit(13);
                }
                neforce::exit(5);
            },
            ::testing::ExitedWithCode(5), "");
}

TEST(TerminateTest, QuickExitHandlerRegistrationRejectsNullAndOverflow) {
    EXPECT_EXIT(
            {
                if (neforce::set_quick_exit(nullptr) != -1) {
                    neforce::immediate_exit(11);
                }
                for (int i = 0; i < 32; ++i) {
                    const auto handler = []() {};
                    if (neforce::set_quick_exit(handler) != 0) {
                        neforce::immediate_exit(12);
                    }
                }
                if (neforce::set_quick_exit([]() {}) != -1) {
                    neforce::immediate_exit(13);
                }
                neforce::quick_exit(6);
            },
            ::testing::ExitedWithCode(6), "");
}

TEST(TerminateTest, QuickExitRegistrationSeesReleasedSlotDuringDispatch) {
    EXPECT_EXIT(
            {
                for (int i = 0; i < 32; ++i) {
                    if (i == 30) {
                        neforce::set_quick_exit([]() {
                            const int code = neforce::set_quick_exit([]() {});
                            neforce::immediate_exit(code == 0 ? 1 : 0);
                        });
                    } else {
                        neforce::set_quick_exit([]() {});
                    }
                }
                neforce::quick_exit(0);
            },
            ::testing::ExitedWithCode(0), "");
}

TEST(TerminateTest, ThrowingExitHandlerIsReportedAndExitStatusPreserved) {
    EXPECT_EXIT(
            {
                neforce::set_exit([]() { NEFORCE_THROW_EXCEPTION(value_exception("exit handler failure")); });
                neforce::exit(9);
            },
            ::testing::ExitedWithCode(9), ".*");
}

TEST(TerminateTest, ThrowingQuickExitHandlerIsReportedAndExitStatusPreserved) {
    EXPECT_EXIT(
            {
                neforce::set_quick_exit(
                        []() { NEFORCE_THROW_EXCEPTION(value_exception("quick exit handler failure")); });
                neforce::quick_exit(10);
            },
            ::testing::ExitedWithCode(10), ".*");
}

TEST(TerminateTest, TerminateWithoutHandlerAborts) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EXIT(
            {
                neforce::set_terminate(nullptr);
                neforce::terminate();
            },
            ::testing::ExitedWithCode(3), ".*");
#else
    EXPECT_EXIT(
            {
                neforce::set_terminate(nullptr);
                neforce::terminate();
            },
            ::testing::KilledBySignal(SIGABRT), ".*");
#endif
}

TEST(TerminateTest, ThrowingTerminateHandlerStillAborts) {
    const auto handler = []() { NEFORCE_THROW_EXCEPTION(value_exception("terminate handler failure")); };
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EXIT(
            {
                neforce::set_terminate(handler);
                neforce::terminate();
            },
            ::testing::ExitedWithCode(3), ".*");
#else
    EXPECT_EXIT(
            {
                neforce::set_terminate(handler);
                neforce::terminate();
            },
            ::testing::KilledBySignal(SIGABRT), ".*");
#endif
}
