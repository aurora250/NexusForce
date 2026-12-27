#include <NeForce/core/exception/error_code.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    class custom_error_category final : public error_category {
    public:
        const char* name() const noexcept override { return "custom"; }

        string message(const int32_t) const override { return "custom error"; }
    };
} // namespace


TEST(ErrorCategoryTest, GenericSingletonIdentity) {
    const error_category& g1 = generic_category();
    const error_category& g2 = generic_category();
    EXPECT_EQ(&g1, &g2);
    EXPECT_EQ(&g1, &error_category::generic());
    EXPECT_STREQ(g1.name(), "generic");
}

TEST(ErrorCategoryTest, SystemSingletonIdentity) {
    const error_category& s1 = system_category();
    const error_category& s2 = system_category();
    EXPECT_EQ(&s1, &s2);
    EXPECT_EQ(&s1, &error_category::system());
    EXPECT_STREQ(s1.name(), "system");
}

TEST(ErrorCategoryTest, GenericAndSystemAreDistinct) { EXPECT_NE(&generic_category(), &system_category()); }

TEST(ErrorCategoryTest, InheritedComparisonOperatorsOrderCategoriesByIdentity) {
    EXPECT_TRUE(generic_category() == generic_category());
    EXPECT_TRUE(system_category() == system_category());
    EXPECT_FALSE(generic_category() == system_category());
    EXPECT_TRUE(generic_category() != system_category());
    EXPECT_FALSE(generic_category() < generic_category());
    EXPECT_FALSE(system_category() < system_category());
    EXPECT_TRUE(generic_category() <= generic_category());
    EXPECT_TRUE(system_category() <= system_category());
    EXPECT_TRUE(generic_category() >= generic_category());
    EXPECT_TRUE(system_category() >= system_category());
    const bool generic_before_system = generic_category() < system_category();
    const bool system_before_generic = system_category() < generic_category();
    EXPECT_NE(generic_before_system, system_before_generic);
    EXPECT_EQ(generic_before_system, system_category() > generic_category());
    EXPECT_EQ(system_before_generic, generic_category() > system_category());
    EXPECT_EQ(generic_before_system, generic_category() <= system_category());
}

TEST(ErrorCategoryTest, CategoriesAreNonCopyable) {
    static_assert(!is_copy_constructible<error_category>::value, "error_category must be non-copyable");
    static_assert(!is_copy_assignable<error_category>::value, "error_category must be non-assignable");
}

TEST(ErrorCategoryTest, DefaultErrorConditionStaysInCategory) {
    const auto cond = generic_category().default_error_condition(static_cast<int>(errc::broken_pipe));
    EXPECT_EQ(cond, make_error_condition(errc::broken_pipe));
}

TEST(ErrorCategoryTest, EquivalentIntToCondition) {
    EXPECT_TRUE(generic_category().equivalent(static_cast<int>(errc::file_exists),
                                              make_error_condition(errc::file_exists)));
    EXPECT_FALSE(
            generic_category().equivalent(static_cast<int>(errc::file_exists), make_error_condition(errc::io_error)));
}

TEST(ErrorCategoryTest, EquivalentCodeToInt) {
    EXPECT_TRUE(generic_category().equivalent(make_error_code(errc::file_exists), static_cast<int>(errc::file_exists)));
    EXPECT_FALSE(system_category().equivalent(make_error_code(errc::file_exists), static_cast<int>(errc::file_exists)));
}

TEST(ErrorCategoryTest, MessagesAvailable) {
    EXPECT_FALSE(generic_category().message(static_cast<int>(errc::io_error)).empty());
    EXPECT_FALSE(system_category().message(2).empty());
}

TEST(ErrorCategoryTest, SystemMessageZeroIsSuccess) {
    const string msg = system_category().message(0);
    EXPECT_FALSE(msg.empty());
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(msg, "success");
#endif
}

TEST(ErrorCategoryTest, SystemMessageResolvesSystemText) {
    // ERROR_FILE_NOT_FOUND (Windows) / ENOENT (Linux): real system text, not the fallback
    const string msg = system_category().message(2);
    EXPECT_FALSE(msg.empty());
    EXPECT_EQ(msg.find("unknown system error"), string::npos);
#ifdef NEFORCE_PLATFORM_LINUX
    EXPECT_EQ(msg.find("unknown error"), string::npos);
    EXPECT_EQ(msg.find("Unknown error"), string::npos);
#endif
}

TEST(ErrorCategoryTest, SystemMessageUnknownFallsBack) {
    const string msg = system_category().message(999999);
    EXPECT_FALSE(msg.empty());
    EXPECT_TRUE(msg.find("error") != string::npos);
}

TEST(ErrorCategoryTest, BaseCategoryDefaultsUseDerivedIdentityAndMessage) {
    custom_error_category custom;
    const error_condition condition = custom.default_error_condition(7);
    EXPECT_EQ(condition.value(), 7);
    EXPECT_EQ(&condition.category(), &custom);
    EXPECT_TRUE(custom.equivalent(7, condition));
    EXPECT_FALSE(custom.equivalent(8, condition));

    const error_code code(7, custom);
    EXPECT_TRUE(custom.equivalent(code, 7));
    EXPECT_FALSE(custom.equivalent(code, 8));
    EXPECT_FALSE(generic_category().equivalent(code, 7));
    EXPECT_FALSE(custom.equal_to(generic_category()));
    EXPECT_TRUE(custom.equal_to(custom));
    EXPECT_NE(custom.less_than(custom), true);
    EXPECT_TRUE(custom.less_than(generic_category()) || generic_category().less_than(custom));
    EXPECT_EQ(custom.message(7), "custom error");
    EXPECT_STREQ(custom.name(), "custom");
}

TEST(ErrorCategoryTest, SystemDefaultConditionMapsToGenericCategory) {
    const int ev = static_cast<int>(errc::permission_denied);
    const error_condition condition = system_category().default_error_condition(ev);
#ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(condition.value(), ev);
    EXPECT_EQ(&condition.category(), &generic_category());
    EXPECT_EQ(condition, make_error_condition(errc::permission_denied));
#endif
    EXPECT_TRUE(system_category().equivalent(ev, condition));
}

TEST(ErrorCategoryTest, GenericAndSystemMessagesHandleUnknownAndZeroValues) {
    const string generic_unknown = generic_category().message(999999);
    EXPECT_FALSE(generic_unknown.empty());
    EXPECT_NE(generic_unknown.find("error"), string::npos);
    EXPECT_FALSE(generic_category().message(0).empty());
    EXPECT_FALSE(system_category().message(999999).empty());
    EXPECT_TRUE(system_category().equivalent(error_code(static_cast<int>(errc::broken_pipe), system_category()),
                                             static_cast<int>(errc::broken_pipe)));
    EXPECT_FALSE(system_category().equivalent(error_code(static_cast<int>(errc::broken_pipe), generic_category()),
                                              static_cast<int>(errc::broken_pipe)));
    EXPECT_FALSE(generic_category().equivalent(make_error_code(errc::broken_pipe), static_cast<int>(errc::io_error)));
}
