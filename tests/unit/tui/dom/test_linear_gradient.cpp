#include <NeForce/tui/dom/linear_gradient.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiLinearGradientTest, DefaultGradientRunsTransparentToBlack) {
    const linear_gradient gradient;

    EXPECT_TRUE(gradient.sample(0.0F).is_transparent());

    const neforce::color end = gradient.sample(1.0F);
    EXPECT_EQ(end.R(), 0);
    EXPECT_EQ(end.G(), 0);
    EXPECT_EQ(end.B(), 0);
}

TEST(TuiLinearGradientTest, EndpointsMatchConfiguredColors) {
    const linear_gradient gradient(neforce::color(10, 20, 30), neforce::color(200, 100, 50));

    const neforce::color begin = gradient.sample(0.0F);
    EXPECT_EQ(begin.R(), 10);
    EXPECT_EQ(begin.G(), 20);
    EXPECT_EQ(begin.B(), 30);

    const neforce::color end = gradient.sample(1.0F);
    EXPECT_EQ(end.R(), 200);
    EXPECT_EQ(end.G(), 100);
    EXPECT_EQ(end.B(), 50);
}

TEST(TuiLinearGradientTest, MidpointIsInterpolated) {
    const linear_gradient gradient(neforce::color(0, 0, 0), neforce::color(100, 200, 50));

    const neforce::color mid = gradient.sample(0.5F);
    EXPECT_EQ(mid.R(), 50);
    EXPECT_EQ(mid.G(), 100);
    EXPECT_EQ(mid.B(), 25);
}

TEST(TuiLinearGradientTest, SampleBelowRangeClampsToStart) {
    const linear_gradient gradient(neforce::color(10, 20, 30), neforce::color(200, 100, 50));

    const neforce::color below = gradient.sample(-1.0F);
    EXPECT_EQ(below.R(), 10);
    EXPECT_EQ(below.G(), 20);
    EXPECT_EQ(below.B(), 30);
}

TEST(TuiLinearGradientTest, SampleAboveRangeClampsToEnd) {
    const linear_gradient gradient(neforce::color(10, 20, 30), neforce::color(200, 100, 50));

    const neforce::color above = gradient.sample(2.0F);
    EXPECT_EQ(above.R(), 200);
    EXPECT_EQ(above.G(), 100);
    EXPECT_EQ(above.B(), 50);
}

TEST(TuiLinearGradientTest, AngleIsChainable) {
    linear_gradient gradient;
    linear_gradient& returned = gradient.angle(45.0F);

    EXPECT_EQ(&returned, &gradient);
}

TEST(TuiLinearGradientTest, AddStopIsChainable) {
    linear_gradient gradient;
    linear_gradient& returned = gradient.add_stop(neforce::color(1, 2, 3), 0.5F);

    EXPECT_EQ(&returned, &gradient);
}

TEST(TuiLinearGradientTest, TwoStopGradientInterpolatesAcrossTheWholeRange) {
    linear_gradient gradient(neforce::color(0, 0, 0), neforce::color(255, 255, 255));

    const neforce::color quarter = gradient.sample(0.25F);
    EXPECT_EQ(quarter.R(), 64);
    EXPECT_EQ(quarter.G(), 64);
    EXPECT_EQ(quarter.B(), 64);

    const neforce::color three_quarters = gradient.sample(0.75F);
    EXPECT_EQ(three_quarters.R(), 191);
}

TEST(TuiLinearGradientTest, MidGradientStopIsReached) {
    linear_gradient gradient(neforce::color(0, 0, 0), neforce::color(255, 255, 255));
    gradient.add_stop(neforce::color(255, 0, 0), 0.5F);

    const neforce::color at_stop = gradient.sample(0.5F);
    EXPECT_EQ(at_stop.R(), 255);
    EXPECT_EQ(at_stop.G(), 0);
    EXPECT_EQ(at_stop.B(), 0);
}

TEST(TuiLinearGradientTest, MidGradientStopRescalesBothSegments) {
    linear_gradient gradient(neforce::color(0, 0, 0), neforce::color(255, 255, 255));
    gradient.add_stop(neforce::color(255, 0, 0), 0.5F);

    const neforce::color quarter = gradient.sample(0.25F);
    EXPECT_EQ(quarter.R(), 128);
    EXPECT_EQ(quarter.G(), 0);
    EXPECT_EQ(quarter.B(), 0);

    const neforce::color three_quarters = gradient.sample(0.75F);
    EXPECT_EQ(three_quarters.R(), 255);
    EXPECT_EQ(three_quarters.G(), 128);
    EXPECT_EQ(three_quarters.B(), 128);
}

TEST(TuiLinearGradientTest, StopsAreInsertedInAscendingPositionOrder) {
    linear_gradient gradient(neforce::color(0, 0, 0), neforce::color(255, 255, 255));
    gradient.add_stop(neforce::color(0, 255, 0), 0.75F);
    gradient.add_stop(neforce::color(255, 0, 0), 0.25F);

    // Inserted out of order: red at 0.25 first, green at 0.75 second,
    // so the resulting sequence must be black, red, green, white.
    const neforce::color at_quarter = gradient.sample(0.25F);
    EXPECT_EQ(at_quarter.R(), 255);
    EXPECT_EQ(at_quarter.G(), 0);

    const neforce::color at_three_quarters = gradient.sample(0.75F);
    EXPECT_EQ(at_three_quarters.R(), 0);
    EXPECT_EQ(at_three_quarters.G(), 255);
}

TEST(TuiLinearGradientTest, UnpositionedStopTakesThePreviousPosition) {
    linear_gradient gradient(neforce::color(0, 0, 0), neforce::color(255, 255, 255));
    gradient.add_stop(neforce::color(255, 0, 0));

    EXPECT_EQ(gradient.sample(1.0F).R(), 255);
    EXPECT_EQ(gradient.sample(1.0F).G(), 0);
    EXPECT_EQ(gradient.sample(1.0F).B(), 0);

    EXPECT_EQ(gradient.sample(0.5F).R(), 128);
    EXPECT_EQ(gradient.sample(0.5F).G(), 128);
}

TEST(TuiLinearGradientTest, ZeroLengthSegmentPrefersTheLaterStop) {
    linear_gradient gradient(neforce::color(0, 0, 0), neforce::color(255, 255, 255));
    gradient.add_stop(neforce::color(0, 255, 0), 0.0F);

    const neforce::color at_zero = gradient.sample(0.0F);
    EXPECT_EQ(at_zero.R(), 0);
    EXPECT_EQ(at_zero.G(), 255);
}
