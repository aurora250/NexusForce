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

    struct direct_comparable : icomparable<direct_comparable> {
        int value_;

        explicit constexpr direct_comparable(int value) noexcept :
        value_(value) {}

        constexpr bool equal_to(const direct_comparable& other) const noexcept { return value_ == other.value_; }

        constexpr bool less_than(const direct_comparable& other) const noexcept { return value_ < other.value_; }
    };

    struct throwing_comparable : icomparable<throwing_comparable> {
        int value_;

        explicit constexpr throwing_comparable(int value) noexcept :
        value_(value) {}

        constexpr bool equal_to(const throwing_comparable& other) const { return value_ == other.value_; }

        constexpr bool less_than(const throwing_comparable& other) const { return value_ < other.value_; }
    };

    struct exposed_comparable : icomparable<exposed_comparable> {
        int value_;

        explicit constexpr exposed_comparable(int value) noexcept :
        value_(value) {}

        constexpr bool equal_to(const exposed_comparable& other) const noexcept { return value_ == other.value_; }

        constexpr bool less_than(const exposed_comparable& other) const noexcept { return value_ < other.value_; }

        using icomparable<exposed_comparable>::operator==;
        using icomparable<exposed_comparable>::operator!=;
        using icomparable<exposed_comparable>::operator<;
        using icomparable<exposed_comparable>::operator>;
        using icomparable<exposed_comparable>::operator<=;
        using icomparable<exposed_comparable>::operator>=;
    };

    struct direct_hashable : ihashable<direct_hashable> {
        int value_;

        explicit constexpr direct_hashable(int value) noexcept :
        value_(value) {}

        constexpr size_t to_hash() const noexcept {
            return static_cast<size_t>(value_) ^ size_t { 0x5A };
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

TEST(ICommonTest, DirectCrpInterfacesCompareAndHashCompleteDerivedTypes) {
    const direct_comparable one(1);
    const direct_comparable two(2);
    const icomparable<direct_comparable>& base = one;
    static_assert(noexcept(base == two), "equality preserves the derived noexcept contract");
    static_assert(noexcept(base != two), "inequality preserves the derived noexcept contract");
    static_assert(noexcept(base < two), "less-than preserves the derived noexcept contract");
    static_assert(noexcept(base > two), "greater-than preserves the derived noexcept contract");
    static_assert(noexcept(base <= two), "less-equal preserves the derived noexcept contract");
    static_assert(noexcept(base >= two), "greater-equal preserves the derived noexcept contract");
    EXPECT_TRUE(base == one);
    EXPECT_FALSE(base == two);
    EXPECT_TRUE(base != two);
    EXPECT_TRUE(base < two);
    EXPECT_FALSE(base > two);
    EXPECT_TRUE(base <= two);
    EXPECT_TRUE(base <= one);
    EXPECT_FALSE(base >= two);
    EXPECT_TRUE(base >= one);
    EXPECT_TRUE(two > one);
    static_assert(noexcept(direct_hashable(7).to_ihash()), "ihashable preserves the derived noexcept contract");
    const direct_hashable hashed(7);
    EXPECT_EQ(hashed.to_ihash(), size_t{7} ^ size_t{0x5A});
}

TEST(ICommonTest, CrpComparisonNoexceptReflectsPotentiallyThrowingDerivedOperations) {
    const throwing_comparable one(1);
    const throwing_comparable two(2);
    const icomparable<throwing_comparable>& base = one;
    static_assert(!noexcept(base == two), "equality must not strengthen a throwing derived equal_to");
    static_assert(!noexcept(base != two), "inequality must not strengthen a throwing derived equal_to");
    static_assert(!noexcept(base < two), "less-than must not strengthen a throwing derived less_than");
    static_assert(!noexcept(base > two), "greater-than must not strengthen a throwing derived less_than");
    static_assert(!noexcept(base <= two), "less-equal must not strengthen a throwing derived less_than");
    static_assert(!noexcept(base >= two), "greater-equal must not strengthen a throwing derived less_than");
    EXPECT_TRUE(base == one);
    EXPECT_TRUE(base < two);
    EXPECT_TRUE(two > one);
    EXPECT_TRUE(base <= two);
}

TEST(ICommonTest, ExplicitlyExposedBaseComparisonOperatorsRemainUnambiguous) {
    const exposed_comparable one(1);
    const exposed_comparable two(2);
    EXPECT_TRUE(one == exposed_comparable(1));
    EXPECT_FALSE(one != exposed_comparable(1));
    EXPECT_TRUE(one < two);
    EXPECT_FALSE(one > two);
    EXPECT_TRUE(one <= two);
    EXPECT_TRUE(two >= one);
}
