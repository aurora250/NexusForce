#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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
