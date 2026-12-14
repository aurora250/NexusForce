#include <NeForce/core/system/dynamic_library_import.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(DynamicLibraryImportTest, MissingSymbolKeepsFallbackCallable) {
    dynamic_library unopened;
    const auto fallback = +[]() { return 41; };
    NEFORCE_DLL_IMPORT_OR(decltype(fallback), actual, unopened, "missing_unit_test_symbol", fallback);
    EXPECT_EQ(actual, fallback);
    EXPECT_EQ(actual(), 41);
}
