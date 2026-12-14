#include <NeForce/core/config/c++config.hpp>
#include <gtest/gtest.h>

#if defined(NEFORCE_ARCH_BITS_64) == defined(NEFORCE_ARCH_BITS_32)
#    error Exactly one architecture width must be selected
#endif

#if defined(NEFORCE_PLATFORM_WINDOWS) == defined(NEFORCE_PLATFORM_POSIX)
#    error Exactly one platform family must be selected
#endif

TEST(CoreConfigTest, ArchitectureMatchesPointerWidth) {
#ifdef NEFORCE_ARCH_BITS_64
    static_assert(sizeof(void*) == 8, "Architecture and pointer widths differ");
    EXPECT_EQ(sizeof(void*), 8U);
#else
    static_assert(sizeof(void*) == 4, "Architecture and pointer widths differ");
    EXPECT_EQ(sizeof(void*), 4U);
#endif
}

TEST(CoreConfigTest, LanguageMacrosMatchCompilerMode) {
#if defined(_MSVC_LANG) && _MSVC_LANG > __cplusplus
    constexpr long language = _MSVC_LANG;
#else
    constexpr long language = __cplusplus;
#endif
#ifdef NEFORCE_STANDARD_20
    EXPECT_GE(language, 202002L);
#else
    EXPECT_LT(language, 202002L);
#endif
#ifdef NEFORCE_STANDARD_17
    EXPECT_GE(language, 201703L);
#else
    EXPECT_LT(language, 201703L);
#endif
    EXPECT_GE(language, 201402L);
}

#define NF_TEST_SUFFIX 19
TEST(CoreConfigTest, TokenConcatenationExpandsArguments) {
    constexpr int value_19 = 27;
    static_assert(NEFORCE_CONCAT(value_, NF_TEST_SUFFIX) == 27, "concatenation must expand macro arguments");
    EXPECT_EQ(NEFORCE_CONCAT(value_, NF_TEST_SUFFIX), 27);
}
#undef NF_TEST_SUFFIX
