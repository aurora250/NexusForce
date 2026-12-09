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
