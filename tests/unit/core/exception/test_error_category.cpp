#include <NeForce/core/exception/error_code.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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
