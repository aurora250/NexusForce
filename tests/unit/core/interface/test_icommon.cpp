#include <NeForce/core/interface/icommon.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct comparable_value : icommon<comparable_value> {
        int value_;

        explicit constexpr comparable_value(int value) noexcept :
        value_(value) {}

        constexpr bool equal_to(const comparable_value& other) const noexcept { return value_ == other.value_; }

        constexpr bool less_than(const comparable_value& other) const noexcept { return value_ < other.value_; }

        constexpr size_t to_hash() const noexcept {
            return static_cast<size_t>(value_) ^ size_t { 0xA5 };
        }
    };
} // namespace


TEST(ICommonTest, GeneratedOrderingCoversLessEqualAndGreaterCases) {
    const comparable_value negative(-1);
    const comparable_value zero(0);
    const icomparable<comparable_value>& base = zero;
    EXPECT_TRUE(base == comparable_value(0));
    EXPECT_FALSE(base != comparable_value(0));
    EXPECT_TRUE(base > negative);
    EXPECT_FALSE(base <= negative);
    EXPECT_TRUE(negative < zero);
    EXPECT_TRUE(negative <= zero);
    EXPECT_FALSE(negative >= zero);
    EXPECT_TRUE(zero <= zero);
    EXPECT_TRUE(zero >= zero);
}

TEST(ICommonTest, GenericHashAndInterfaceDispatchToUserDefinedHash) {
    constexpr comparable_value first(0);
    constexpr comparable_value second(3);
    static_assert(noexcept(first.to_ihash()), "hash preserves the derived noexcept contract");
    EXPECT_EQ(first.to_ihash(), 0xA5u);
    EXPECT_EQ(hash<comparable_value>{}(first), first.to_ihash());
    EXPECT_EQ(hash<comparable_value>{}(second), 0xA6u);
}
