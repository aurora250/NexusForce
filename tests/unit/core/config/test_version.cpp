#include <NeForce/core/config/version.hpp>
#include <gtest/gtest.h>

#define NF_TEST_VERSION_TEXT_IMPL(major, minor, patch) #major "." #minor "." #patch
#define NF_TEST_VERSION_TEXT(major, minor, patch) NF_TEST_VERSION_TEXT_IMPL(major, minor, patch)

TEST(CoreVersionTest, PublicComponentsReflectBuildDefinitions) {
    static_assert(NEFORCE_VERSION_MAJOR >= 0, "Major version must be nonnegative");
    static_assert(NEFORCE_VERSION_MINOR >= 0, "Minor version must be nonnegative");
    static_assert(NEFORCE_VERSION_PATCH >= 0, "Patch version must be nonnegative");
    EXPECT_EQ(NEFORCE_VERSION_MAJOR, NEXUSFORCE_VERSION_MAJOR);
    EXPECT_EQ(NEFORCE_VERSION_MINOR, NEXUSFORCE_VERSION_MINOR);
    EXPECT_EQ(NEFORCE_VERSION_PATCH, NEXUSFORCE_VERSION_PATCH);
}

TEST(CoreVersionTest, DottedVersionUsesAllThreeComponents) {
    EXPECT_STREQ(NEFORCE_VERSION,
                 NF_TEST_VERSION_TEXT(NEFORCE_VERSION_MAJOR, NEFORCE_VERSION_MINOR, NEFORCE_VERSION_PATCH));
}

#undef NF_TEST_VERSION_TEXT
#undef NF_TEST_VERSION_TEXT_IMPL
