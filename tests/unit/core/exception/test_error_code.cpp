#include <NeForce/core/container/unordered_map.hpp>
#include <NeForce/core/exception/error_code.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ErrorCodeTest, DefaultConstructsToSystemCategory) {
    const error_code ec;
    EXPECT_EQ(ec.value(), 0);
    EXPECT_FALSE(ec);
    EXPECT_EQ(&ec.category(), &system_category());
    EXPECT_STREQ(ec.category().name(), "system");
}

TEST(ErrorCodeTest, ConstructFromValueAndCategory) {
    const error_code ec(42, generic_category());
    EXPECT_EQ(ec.value(), 42);
    EXPECT_EQ(&ec.category(), &generic_category());
    EXPECT_TRUE(ec);
}

TEST(ErrorCodeTest, ConstructFromErrcImplicitly) {
    const error_code ec = errc::permission_denied;
    EXPECT_EQ(&ec.category(), &generic_category());
    EXPECT_EQ(ec.value(), static_cast<int>(errc::permission_denied));
}

TEST(ErrorCodeTest, MakeErrorCodeFromErrc) {
    const error_code ec = make_error_code(errc::timed_out);
    EXPECT_EQ(ec, error_code(static_cast<int>(errc::timed_out), generic_category()));
    EXPECT_EQ(ec, error_code(errc::timed_out));
}

TEST(ErrorCodeTest, AssignAndClear) {
    error_code ec;
    ec.assign(7, generic_category());
    EXPECT_EQ(ec.value(), 7);
    EXPECT_EQ(&ec.category(), &generic_category());
    ec.clear();
    EXPECT_EQ(ec.value(), 0);
    EXPECT_EQ(&ec.category(), &system_category());
}

TEST(ErrorCodeTest, DefaultEqualsExplicitSystemCategory) {
    const error_code implicit;
    const error_code explicit_code(0, system_category());
    EXPECT_EQ(implicit, explicit_code);
    EXPECT_FALSE(implicit.less_than(explicit_code));
    EXPECT_FALSE(explicit_code.less_than(implicit));
    EXPECT_EQ(implicit.to_hash(), explicit_code.to_hash());
}

TEST(ErrorCodeTest, BoolConversion) {
    EXPECT_FALSE(error_code());
    EXPECT_TRUE(error_code(1, generic_category()));
}

TEST(ErrorCodeTest, EqualityAndOrdering) {
    const error_code a(1, generic_category());
    const error_code b(1, generic_category());
    const error_code c(2, generic_category());
    EXPECT_EQ(a, b);
    EXPECT_NE(a, c);
    EXPECT_LT(a, c);
    EXPECT_LE(a, b);
    EXPECT_GT(c, a);
    EXPECT_GE(b, a);
}

TEST(ErrorCodeTest, SameValueDifferentCategoriesAreNotEqual) {
    const error_code a(0, generic_category());
    const error_code b(0, system_category());
    EXPECT_NE(a, b);
    EXPECT_TRUE(a.less_than(b) || b.less_than(a));
}

TEST(ErrorCodeTest, HashStableForEqualCodes) {
    const error_code a = make_error_code(errc::file_exists);
    const error_code b = make_error_code(errc::file_exists);
    EXPECT_EQ(a.to_hash(), b.to_hash());
}

TEST(ErrorCodeTest, UsableAsUnorderedMapKey) {
    unordered_map<error_code, int> m;
    m[make_error_code(errc::file_exists)] = 1;
    m[make_error_code(errc::io_error)] = 2;
    EXPECT_EQ(m[make_error_code(errc::file_exists)], 1);
    EXPECT_EQ(m[make_error_code(errc::io_error)], 2);
    EXPECT_EQ(m.size(), 2u);
}

TEST(ErrorCodeTest, EquivalentToErrorCondition) {
    const error_code ec = make_error_code(errc::file_exists);
    EXPECT_TRUE(ec == make_error_condition(errc::file_exists));
    EXPECT_FALSE(ec == make_error_condition(errc::no_such_file_or_directory));
}

TEST(ErrorCodeTest, SystemCodeMapsToGenericCondition) {
    const error_code ec(2, system_category());
    EXPECT_TRUE(ec == make_error_condition(errc::no_such_file_or_directory));
}

TEST(ErrorCodeTest, MessageIsNotEmpty) {
    EXPECT_FALSE(make_error_code(errc::permission_denied).message().empty());
    EXPECT_FALSE(error_code(999999, generic_category()).message().empty());
}

TEST(ErrorCodeTest, LastErrorReturnsSystemCategory) { EXPECT_EQ(&last_error().category(), &system_category()); }

#ifdef NEFORCE_PLATFORM_WINDOWS

TEST(ErrorCodeTest, WindowsSocketCodeMapsToGenericCondition) {
    const error_code ec(10054, system_category());
    EXPECT_TRUE(ec == make_error_condition(errc::connection_reset));
}

#else

TEST(ErrorCodeTest, LastErrorCapturesErrnoOnLinux) {
    errno = EACCES;
    EXPECT_EQ(last_error().value(), static_cast<int>(errc::permission_denied));
    errno = 0;
}

#endif
