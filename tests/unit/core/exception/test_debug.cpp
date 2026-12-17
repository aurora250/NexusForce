#include <NeForce/core/exception/debug.hpp>
#include <gtest/gtest.h>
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
