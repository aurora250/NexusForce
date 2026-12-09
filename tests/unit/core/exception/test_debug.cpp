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
