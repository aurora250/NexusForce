#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/system/stacktrace.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    template <typename Ex>
    void verify_clone_and_rethrow(const char* type_name) {
        const Ex original("clone probe");
        unique_ptr<exception> cloned(original.clone());
        ASSERT_NE(cloned, nullptr);
        EXPECT_STREQ(cloned->type(), type_name);
        EXPECT_STREQ(cloned->what(), "clone probe");
        bool caught = false;
        try {
            cloned->rethrow();
        } catch (const Ex& error) {
            caught = true;
            EXPECT_STREQ(error.what(), "clone probe");
        }
        EXPECT_TRUE(caught);
    }
} // namespace


TEST(ExceptionTest, ThrowsExpectedType) {
    EXPECT_THROW(NEFORCE_THROW_EXCEPTION(value_exception("v")), value_exception);
}

TEST(ExceptionTest, DefaultConstruction) {
    const exception e;
    EXPECT_STREQ(e.what(), "");
    EXPECT_STREQ(e.type(), "exception");
}

TEST(ExceptionTest, CustomInfo) {
    const exception e("custom message");
    EXPECT_STREQ(e.what(), "custom message");
}

TEST(ExceptionTest, CopyPreservesInfo) {
    const exception src("copy me");
    const exception dst(src);
    EXPECT_STREQ(dst.what(), "copy me");
    exception assigned;
    assigned = src;
    EXPECT_STREQ(assigned.what(), "copy me");
}

TEST(ExceptionTest, MovePreservesInfo) {
    exception src("move me");
    const exception dst(move(src));
    EXPECT_STREQ(dst.what(), "move me");
}

TEST(ExceptionTest, LongInfoIsTruncatedTo255) {
    const string long_msg(300, 'a');
    const exception e(long_msg.data());
    EXPECT_EQ(string_length(e.what()), static_cast<size_t>(255));
    EXPECT_EQ(e.what()[254], 'a');
}

TEST(ExceptionTest, DerivedClassesViaMacros) {
    EXPECT_STREQ(memory_exception().type(), "memory_exception");
    EXPECT_STREQ(memory_exception().what(), "Memory Operation Failed.");
    EXPECT_STREQ(allocate_exception("custom alloc").type(), "allocate_exception");
    EXPECT_STREQ(allocate_exception("custom alloc").what(), "custom alloc");
    EXPECT_STREQ(iterator_exception().type(), "iterator_exception");
    EXPECT_STREQ(typecast_exception().type(), "typecast_exception");
    EXPECT_STREQ(value_exception().type(), "value_exception");
    EXPECT_STREQ(math_exception().type(), "math_exception");
    EXPECT_STREQ(thirdparty_exception().type(), "thirdparty_exception");
    EXPECT_STREQ(database_exception().type(), "database_exception");
}

TEST(ExceptionTest, DerivedHierarchy) {
    static_assert(is_base_of<exception, memory_exception>::value, "");
    static_assert(is_base_of<memory_exception, allocate_exception>::value, "");
    static_assert(is_base_of<memory_exception, iterator_exception>::value, "");
    static_assert(is_base_of<memory_exception, typecast_exception>::value, "");
    static_assert(is_base_of<value_exception, math_exception>::value, "");
    static_assert(is_base_of<thirdparty_exception, database_exception>::value, "");
}

TEST(UncaughtExceptionsTest, ZeroOutsideExceptionHandling) { EXPECT_EQ(uncaught_exceptions(), 0); }

TEST(ExceptionTest, ReportWithStackPrintsAndDoesNotThrow) {
    EXPECT_NO_THROW(report_with_stack(value_exception("report probe")));
}

TEST(ExceptionTest, ThrowWithStackPrintsAndThrowsOriginalType) {
    bool caught = false;
    try {
        neforce::throw_with_stack(value_exception("stack probe"));
    } catch (const neforce::exception& e) {
        caught = true;
        EXPECT_STREQ(e.what(), "stack probe");
    }
    EXPECT_TRUE(caught);
}

TEST(ExceptionTest, DerivedExceptionClonePreservesDynamicTypeAndInfo) {
    const value_exception original("clone me");
    unique_ptr<exception> cloned(original.clone());
    ASSERT_NE(cloned, nullptr);
    EXPECT_STREQ(cloned->type(), "value_exception");
    EXPECT_STREQ(cloned->what(), "clone me");
    bool rethrown = false;
    try {
        cloned->rethrow();
    } catch (const value_exception& e) {
        rethrown = true;
        EXPECT_STREQ(e.what(), "clone me");
    }
    EXPECT_TRUE(rethrown);
}

TEST(ExceptionTest, UncaughtExceptionsTracksNestedThrows) {
    struct uncaught_probe {
        int* observed;
        ~uncaught_probe() { *observed = uncaught_exceptions(); }
    };
    EXPECT_EQ(uncaught_exceptions(), 0);
    int during_unwind = 0;
    try {
        EXPECT_EQ(uncaught_exceptions(), 0);
        uncaught_probe probe{&during_unwind};
        throw value_exception("outer");
    } catch (...) {
        EXPECT_EQ(during_unwind, 1);
        EXPECT_EQ(uncaught_exceptions(), 0);
        int inner_unwind = 0;
        try {
            uncaught_probe probe{&inner_unwind};
            throw value_exception("inner");
        } catch (...) {
            EXPECT_EQ(inner_unwind, 1);
            EXPECT_EQ(uncaught_exceptions(), 0);
        }
    }
    EXPECT_EQ(uncaught_exceptions(), 0);
}

TEST(ExceptionTest, DerivedExceptionsCloneAndRethrowDynamicTypes) {
    verify_clone_and_rethrow<memory_exception>("memory_exception");
    verify_clone_and_rethrow<thread_exception>("thread_exception");
    verify_clone_and_rethrow<allocate_exception>("allocate_exception");
    verify_clone_and_rethrow<iterator_exception>("iterator_exception");
    verify_clone_and_rethrow<typecast_exception>("typecast_exception");
    verify_clone_and_rethrow<value_exception>("value_exception");
    verify_clone_and_rethrow<math_exception>("math_exception");
    verify_clone_and_rethrow<thirdparty_exception>("thirdparty_exception");
    verify_clone_and_rethrow<database_exception>("database_exception");
}

TEST(ExceptionTest, BaseExceptionCloneAndRethrow) {
    const exception original("base clone");
    unique_ptr<exception> cloned(original.clone());
    ASSERT_NE(cloned, nullptr);
    EXPECT_STREQ(cloned->type(), "exception");
    EXPECT_STREQ(cloned->what(), "base clone");
    bool caught = false;
    try {
        cloned->rethrow();
    } catch (const exception& error) {
        caught = true;
        EXPECT_STREQ(error.what(), "base clone");
    }
    EXPECT_TRUE(caught);
}

TEST(ExceptionTest, TraceIsCopiedAndReleasedOnAssignment) {
    const stacktrace trace = stacktrace::current();
    value_exception source("traced");
    source.set_trace(trace);
    ASSERT_NE(source.trace(), nullptr);

    const value_exception copied(source);
    ASSERT_NE(copied.trace(), nullptr);
    EXPECT_EQ(copied.trace()->to_string(), trace.to_string());

    value_exception assigned("assigned");
    assigned.set_trace(trace);
    assigned = source;
    ASSERT_NE(assigned.trace(), nullptr);
    EXPECT_EQ(assigned.trace()->to_string(), trace.to_string());

    assigned.set_trace(stacktrace(0, 0));
    ASSERT_NE(assigned.trace(), nullptr);
    assigned.clear_trace();
    EXPECT_EQ(assigned.trace(), nullptr);
    assigned.clear_trace();
    EXPECT_EQ(assigned.trace(), nullptr);

    const value_exception untraced("plain");
    assigned.set_trace(trace);
    assigned = untraced;
    EXPECT_EQ(assigned.trace(), nullptr);
}

TEST(ExceptionTest, SelfAssignmentPreservesInfoAndTrace) {
    exception copied("self copy");
    copied.set_trace(stacktrace::current());
    exception& copy_ref = copied;
    copied = copy_ref;
    EXPECT_STREQ(copied.what(), "self copy");
    ASSERT_NE(copied.trace(), nullptr);

    exception moved("self move");
    moved.set_trace(stacktrace::current());
    exception& move_ref = moved;
    moved = move(move_ref);
    EXPECT_STREQ(moved.what(), "self move");
    ASSERT_NE(moved.trace(), nullptr);
}

TEST(ExceptionTest, MoveAssignmentTransfersTraceAndClearsSource) {
    exception source("move source");
    source.set_trace(stacktrace::current());
    exception target("move target");
    target.set_trace(stacktrace::current());
    target = move(source);
    EXPECT_STREQ(target.what(), "move source");
    ASSERT_NE(target.trace(), nullptr);
    EXPECT_STREQ(source.what(), "");
    EXPECT_EQ(source.trace(), nullptr);
}
