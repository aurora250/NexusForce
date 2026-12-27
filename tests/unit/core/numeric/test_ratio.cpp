#include <NeForce/core/numeric/ratio.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(RatioTest, CanonicalizesSignsAndReducesZeroAndCommonFactors) {
    using zero = ratio<0, -37>;
    using negative = ratio<48, -60>;
    using positive = ratio<-48, -60>;
    static_assert(is_ratio_v<zero> && !is_ratio_v<int>, "recognize ratio specializations");
    EXPECT_EQ(zero::num, 0);
    EXPECT_EQ(zero::den, 1);
    EXPECT_EQ(negative::num, -4);
    EXPECT_EQ(negative::den, 5);
    EXPECT_EQ(positive::num, 4);
    EXPECT_EQ(positive::den, 5);
    EXPECT_TRUE((is_same_v<positive::type, ratio<4, 5>>) );
    EXPECT_EQ(ratio<-7>::den, 1);
}

TEST(RatioTest, ComparesEquivalentFractionsAndBothNegativeOrders) {
    using third = ratio<1, 3>;
    using another_third = ratio<-4, -12>;
    using negative_half = ratio<-1, 2>;
    using negative_third = ratio<-1, 3>;
    EXPECT_TRUE((ratio_equal<third, another_third>::value));
    EXPECT_FALSE((ratio_not_equal<third, another_third>::value));
    EXPECT_FALSE((ratio_less<third, another_third>::value));
    EXPECT_TRUE((ratio_less_equal<third, another_third>::value));
    EXPECT_TRUE((ratio_greater_equal<third, another_third>::value));
    EXPECT_TRUE((ratio_not_equal<third, negative_third>::value));
    EXPECT_TRUE((ratio_less<negative_half, negative_third>::value));
    EXPECT_FALSE((ratio_less<negative_third, negative_half>::value));
    EXPECT_TRUE((ratio_greater<ratio<0>, negative_third>::value));
    EXPECT_TRUE((ratio_less<ratio<0>, third>::value));
}

TEST(RatioTest, CrossProductsMayExceedTheWidthOfIntmax) {
    constexpr auto max = numeric_traits<neforce::intmax_t>::max();
    using lower = ratio<max - 2, max - 1>;
    using upper = ratio<max - 1, max>;
    EXPECT_TRUE((ratio_less<lower, upper>::value));
    EXPECT_TRUE((ratio_greater<upper, lower>::value));
    EXPECT_TRUE((ratio_less<ratio<1 - max, max>, ratio<2 - max, max - 1>>::value));
}

TEST(RatioTest, AdditionAndSubtractionReduceAndCancel) {
    constexpr auto max = numeric_traits<neforce::intmax_t>::max();
    EXPECT_TRUE((is_same_v<ratio_add<ratio<1, 6>, ratio<1, 3>>, ratio<1, 2>>) );
    EXPECT_TRUE((is_same_v<ratio_add<ratio<-1, 6>, ratio<-1, 3>>, ratio<-1, 2>>) );
    EXPECT_TRUE((is_same_v<ratio_add<ratio<-1, 3>, ratio<1, 2>>, ratio<1, 6>>) );
    EXPECT_TRUE((is_same_v<ratio_add<ratio<1, 2>, ratio<-2, 3>>, ratio<-1, 6>>) );
    EXPECT_TRUE((is_same_v<ratio_add<ratio<1, max>, ratio<max - 1, max>>, ratio<1>>) );
    EXPECT_TRUE((is_same_v<ratio_subtract<ratio<max>, ratio<max>>, ratio<0>>) );
    EXPECT_TRUE((is_same_v<ratio_subtract<ratio<0>, ratio<4, 9>>, ratio<-4, 9>>) );
    EXPECT_TRUE((is_same_v<ratio_subtract<ratio<1, 6>, ratio<-5, 6>>, ratio<1>>) );
}

TEST(RatioTest, MultiplicationAndDivisionCancelBeforeComputingProducts) {
    constexpr auto max = numeric_traits<neforce::intmax_t>::max();
    using large = ratio<max, max - 1>;
    using inverse = ratio<max - 1, max>;
    EXPECT_TRUE((is_same_v<ratio_multiply<large, inverse>, ratio<1>>) );
    EXPECT_TRUE((is_same_v<ratio_multiply<ratio<0>, large>, ratio<0>>) );
    EXPECT_TRUE((is_same_v<ratio_multiply<ratio<4, 5>, ratio<-15, 8>>, ratio<-3, 2>>) );
    EXPECT_TRUE((is_same_v<ratio_divide<large, large>, ratio<1>>) );
    EXPECT_TRUE((is_same_v<ratio_divide<ratio<0>, large>, ratio<0>>) );
    EXPECT_TRUE((is_same_v<ratio_divide<ratio<2, 3>, ratio<-4, 9>>, ratio<-3, 2>>) );
}

TEST(RatioTest, MetricPrefixesAgreeAtExtremes) {
    EXPECT_TRUE((is_same_v<ratio_multiply<atto, exa>, ratio<1>>) );
    EXPECT_TRUE((is_same_v<ratio_multiply<femto, peta>, ratio<1>>) );
    EXPECT_TRUE((is_same_v<ratio_multiply<pico, tera>, ratio<1>>) );
    EXPECT_TRUE((is_same_v<ratio_multiply<nano, giga>, ratio<1>>) );
    EXPECT_TRUE((is_same_v<ratio_multiply<micro, mega>, ratio<1>>) );
    EXPECT_TRUE((is_same_v<ratio_multiply<milli, kilo>, ratio<1>>) );
    EXPECT_TRUE((is_same_v<ratio_multiply<centi, hecto>, ratio<1>>) );
    EXPECT_TRUE((is_same_v<ratio_multiply<deci, deca>, ratio<1>>) );
}
