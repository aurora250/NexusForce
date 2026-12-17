#include <NeForce/tui/component/animation.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiAnimationTest, LinearEasing) {
    auto fn = easing::linear();
    EXPECT_FLOAT_EQ(fn(0.0f), 0.0f);
    EXPECT_FLOAT_EQ(fn(1.0f), 1.0f);
    EXPECT_FLOAT_EQ(fn(0.5f), 0.5f);
}

TEST(TuiAnimationTest, QuadraticOutEasing) {
    auto fn = easing::quadratic_out();
    EXPECT_FLOAT_EQ(fn(0.0f), 0.0f);
    EXPECT_FLOAT_EQ(fn(1.0f), 1.0f);
}

TEST(TuiAnimationTest, SineInOutEasing) {
    auto fn = easing::sine_in_out();
    EXPECT_NEAR(fn(0.5f), 0.5f, 0.01f);
}

TEST(TuiAnimationTest, AnimatorReachesTarget) {
    float value = 0.0f;
    animator anim(&value, 100.0f, 100_ms);
    EXPECT_FALSE(anim.is_done());

    anim.on_animation(100_ms);
    EXPECT_TRUE(anim.is_done());
    EXPECT_FLOAT_EQ(value, 100.0f);
}

TEST(TuiAnimationTest, AnimatorRespectsDelay) {
    float value = 0.0f;
    animator anim(&value, 100.0f, 100_ms, easing::linear(), 50_ms);

    anim.on_animation(30_ms);
    EXPECT_FLOAT_EQ(value, 0.0f);
    EXPECT_FALSE(anim.is_done());
}

TEST(TuiAnimationTest, AnimatorReset) {
    float value = 0.0f;
    animator anim(&value, 50.0f, 100_ms);
    anim.on_animation(100_ms);
    anim.reset(100.0f, 200_ms);
    EXPECT_EQ(anim.to(), 100.0f);
    EXPECT_FALSE(anim.is_done());
}

TEST(TuiAnimationTest, NullValueAnimatorCompletesAndStaysDone) {
    animator anim(nullptr, 10.0F, 100_ms);
    EXPECT_FALSE(anim.is_done());
    EXPECT_FALSE(anim.on_animation(10_ms));
    EXPECT_TRUE(anim.is_done());
    EXPECT_FALSE(anim.on_animation(10_ms));
    anim.reset(5.0F, 20_ms);
    EXPECT_FALSE(anim.is_done());
    EXPECT_FALSE(anim.on_animation(5_ms));
    EXPECT_TRUE(anim.is_done());
}

TEST(TuiAnimationTest, DoneAnimatorIgnoresFurtherFrames) {
    float value = 0.0F;
    animator anim(&value, 50.0F, 100_ms, easing::linear());
    EXPECT_TRUE(anim.on_animation(50_ms));
    EXPECT_FLOAT_EQ(value, 25.0F);
    EXPECT_FALSE(anim.on_animation(50_ms));
    EXPECT_FLOAT_EQ(value, 50.0F);
    EXPECT_TRUE(anim.is_done());
    EXPECT_FALSE(anim.on_animation(10_ms));
    EXPECT_FLOAT_EQ(value, 50.0F);
}

TEST(TuiAnimationTest, NegativeDeltaExtendsDelay) {
    float value = 5.0F;
    animator anim(&value, 15.0F, 100_ms, easing::linear(), 0_ms);
    EXPECT_TRUE(anim.on_animation(-20_ms));
    EXPECT_FLOAT_EQ(value, 5.0F);
    EXPECT_TRUE(anim.on_animation(30_ms));
    EXPECT_NEAR(value, 8.0F, 0.001F);
    EXPECT_FALSE(anim.on_animation(100_ms));
    EXPECT_FLOAT_EQ(value, 15.0F);
}

TEST(TuiAnimationTest, ResetStartsFromCurrentValue) {
    float value = 10.0F;
    animator anim(&value, 20.0F, 100_ms, easing::linear());
    EXPECT_TRUE(anim.on_animation(50_ms));
    EXPECT_FLOAT_EQ(value, 15.0F);
    anim.reset(100.0F, 200_ms);
    EXPECT_FLOAT_EQ(anim.to(), 100.0F);
    EXPECT_TRUE(anim.on_animation(100_ms));
    EXPECT_NEAR(value, 57.5F, 0.001F);
    EXPECT_FALSE(anim.is_done());
    EXPECT_FALSE(anim.on_animation(100_ms));
    EXPECT_FLOAT_EQ(value, 100.0F);
}

TEST(TuiAnimationTest, AdditionalEasingsStayBounded) {
    const auto quad_in_out = easing::quadratic_in_out();
    EXPECT_FLOAT_EQ(quad_in_out(0.25F), 0.125F);
    EXPECT_FLOAT_EQ(quad_in_out(0.75F), 0.875F);
    const auto cubic_in = easing::cubic_in();
    EXPECT_FLOAT_EQ(cubic_in(0.5F), 0.125F);
    const auto cubic_out = easing::cubic_out();
    EXPECT_FLOAT_EQ(cubic_out(0.5F), 0.875F);
    const auto cubic_in_out = easing::cubic_in_out();
    EXPECT_FLOAT_EQ(cubic_in_out(0.5F), 0.5F);
    EXPECT_FLOAT_EQ(cubic_in_out(0.25F), 4.0F * 0.25F * 0.25F * 0.25F);
    const auto sine_in = easing::sine_in();
    EXPECT_NEAR(sine_in(0.5F), 0.2929F, 0.01F);
    const auto sine_out = easing::sine_out();
    EXPECT_NEAR(sine_out(0.5F), 0.7071F, 0.01F);
    const auto elastic = easing::elastic_out();
    EXPECT_FLOAT_EQ(elastic(0.0F), 0.0F);
    EXPECT_FLOAT_EQ(elastic(1.0F), 1.0F);
    const auto bounce = easing::bounce_out();
    EXPECT_FLOAT_EQ(bounce(0.0F), 0.0F);
    EXPECT_NEAR(bounce(1.0F), 1.0F, 0.001F);
    EXPECT_GT(bounce(0.3F), 0.0F);
    EXPECT_GT(bounce(0.6F), 0.0F);
    EXPECT_GT(bounce(0.8F), 0.0F);
}
