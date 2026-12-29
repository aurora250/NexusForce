#include <NeForce/core/container/unordered_map.hpp>
#include <NeForce/core/exception/error_code.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    class mapping_error_category final : public error_category {
    public:
        const char* name() const noexcept override { return "mapping"; }
        string message(const int32_t) const override { return "mapping error"; }
        error_condition default_error_condition(const int32_t ev) const noexcept override {
            return {ev == 5 ? 6 : ev, *this};
        }
    };
} // namespace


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

TEST(ErrorCodeTest, WindowsSocketCodeMapsToGenericCondition) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const error_code ec(10054, system_category());
    EXPECT_TRUE(ec == make_error_condition(errc::connection_reset));
#else
    GTEST_SKIP() << "skip in non-Windows platform";
#endif
}

TEST(ErrorCodeTest, LastErrorCapturesErrnoOnLinux) {
#ifdef NEFORCE_PLATFORM_POSIX
    errno = EACCES;
    EXPECT_EQ(last_error().value(), static_cast<int>(errc::permission_denied));
    errno = 0;
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST(ErrorCodeTest, ErrcComparisonOperators) {
    const error_code exists = make_error_code(errc::file_exists);
    const error_code io = make_error_code(errc::io_error);
    EXPECT_TRUE(exists == errc::file_exists);
    EXPECT_FALSE(exists != errc::file_exists);
    EXPECT_FALSE(io == errc::file_exists);
    EXPECT_TRUE(io != errc::file_exists);
    EXPECT_TRUE(errc::file_exists == exists);
    EXPECT_FALSE(errc::file_exists != exists);
    EXPECT_FALSE(errc::file_exists == io);
    EXPECT_TRUE(errc::file_exists != io);
}

TEST(ErrorCodeTest, LessThanCoversCategoryOrderingAndValues) {
    mapping_error_category first;
    mapping_error_category second;
    const bool first_before_second = addressof(first) < addressof(second);
    const error_code low(1, first);
    const error_code high(2, first);
    EXPECT_TRUE(low.less_than(high));
    EXPECT_FALSE(high.less_than(low));
    EXPECT_FALSE(low.less_than(low));
    EXPECT_EQ(low.less_than(error_code(1, second)), first_before_second);
    EXPECT_EQ(error_code(1, second).less_than(low), !first_before_second);
}

TEST(ErrorCodeTest, ConditionFallbackEquivalentPathIsUsed) {
    mapping_error_category category;
    const error_code code(5, category);
    const error_condition mismatched(5, category);
    EXPECT_FALSE(category.equivalent(5, mismatched));
    EXPECT_TRUE(code == mismatched);
    EXPECT_FALSE(code != mismatched);
}
