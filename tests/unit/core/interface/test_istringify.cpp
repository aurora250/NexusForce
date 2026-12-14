#include <NeForce/core/interface/istringify.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct text_value : istringify<text_value> {
        string value_;
        explicit text_value(string value) :
        value_(move(value)) {}
        string to_string() const { return value_; }
    };
} // namespace


TEST(IStringifyTest, BaseDispatchAndFreeFunctionPreserveBinaryStringContent) {
    const text_value value(string("A\0B", 3));
    const istringify<text_value>& base = value;
    const auto actual = base.to_string();
    ASSERT_EQ(actual.size(), 3u);
    EXPECT_EQ(actual[0], 'A');
    EXPECT_EQ(actual[1], '\0');
    EXPECT_EQ(actual[2], 'B');
    EXPECT_EQ(to_string(value), actual);
}

TEST(IStringifyTest, EachConversionReturnsAnIndependentString) {
    const text_value value(string{});
    auto result = to_string(value);
    EXPECT_TRUE(result.empty());
    result.append("changed");
    EXPECT_TRUE(to_string(value).empty());
}
