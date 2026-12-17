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

TEST(DynamicLibraryImportTest, FallbackReturnValueIsPreserved) {
    dynamic_library unopened;
    const auto fallback = +[]() { return 7; };
    NEFORCE_DLL_IMPORT_OR(decltype(fallback), value, unopened, "missing_unit_test_symbol", fallback);
    EXPECT_EQ(value(), 7);
    EXPECT_FALSE(unopened.has_symbol("missing_unit_test_symbol"));
}

TEST(DynamicLibraryImportTest, DirectImportOnUnopenedLibraryThrows) {
    dynamic_library unopened;
    using function_type = int (*)();
    EXPECT_THROW(NEFORCE_DLL_IMPORT(function_type, imported, unopened, "missing_unit_test_symbol"),
                 dynamic_library_exception);
}
