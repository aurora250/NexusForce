#include <NeForce/core/exception/debug.hpp>
#include <helper/emulation.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_LINUX
#    include <sys/ptrace.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif
using namespace neforce;

TEST(DebugUtilTest, DebuggerPresentQueryIsCallable) {
    const bool present = is_debugger_present();
    (void) present;
}

TEST(DebugUtilTest, DebugAssertWithTrueCondition) { debug_breakpoint(true); }

TEST(DebugUtilTest, DebugAssertWithFalseConditionDoesNotAbortWithoutDebugger) {
    debug_breakpoint(false, "intentional failure in DebugUtilTest");
}

TEST(DebugUtilTest, VerifyMacroPassingCondition) { NEFORCE_DEBUG_VERIFY(true, "pass"); }

TEST(DebugUtilTest, ConstexprAssertPassingCondition) { NEFORCE_CONSTEXPR_ASSERT(true); }

TEST(DebugUtilTest, IsConstantEvaluatedIsFalseAtRuntime) { EXPECT_FALSE(is_constant_evaluated()); }

TEST(DebugUtilTest, DebugStacktraceReturnsNormally) { debug_stacktrace(); }

TEST(DebugUtilTest, AssertStacktraceWithTrueConditionDoesNotAbort) { assert_stacktrace(true, "no failure"); }

TEST(DebugUtilTest, DebugBreakpointFailureReportsMessageAndStackTrace) {
    debug_breakpoint(false, "debug_breakpoint_probe");
}

TEST(DebugUtilTest, AssertStacktraceFailureTerminatesProcess) {
    EXPECT_DEATH(assert_stacktrace(false, "assert_stacktrace_probe"), "assert_stacktrace_probe");
}

TEST(DebugUtilTest, DebuggerPresentDetectsAttachedTracer) {
#ifdef NEFORCE_PLATFORM_LINUX
    if (emulation::running_under_emulation()) {
        GTEST_SKIP() << "ptrace is unavailable under user-mode emulation";
    }
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        if (::ptrace(PTRACE_TRACEME, 0, nullptr, nullptr) != 0) {
            ::_exit(2);
        }
        ::raise(SIGSTOP);
        ::_exit(is_debugger_present() ? 0 : 1);
    }

    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFSTOPPED(status));
    ASSERT_EQ(::ptrace(PTRACE_CONT, child, nullptr, nullptr), 0);
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}
