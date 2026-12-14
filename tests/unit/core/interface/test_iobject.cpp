#include <NeForce/core/interface/iobject.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(IObjectTest, TryParseUpdatesOnSuccessAndPreservesValueOnFailure) {
    boolean value(false);
    iobject<boolean>& object = value;
    ASSERT_TRUE(object.try_parse("true"));
    EXPECT_TRUE(value.value());
    for (const string_view invalid: {"", "trueX", "not-a-bool"}) {
        EXPECT_FALSE(object.try_parse(invalid));
        EXPECT_TRUE(value.value());
    }
    EXPECT_TRUE(object.try_parse("  NO  "));
    EXPECT_FALSE(value.value());
}

TEST(IObjectTest, StaticAndStringInterfaceDispatchToDerivedType) {
    const auto value = iobject<boolean>::parse("true");
    const iobject<boolean>& object = value;
    EXPECT_EQ(object.to_string(), "true");
    EXPECT_EQ(iobject<boolean>::parse("false").to_string(), "false");
    EXPECT_THROW((void) iobject<boolean>::parse("unknown"), typecast_exception);
}
