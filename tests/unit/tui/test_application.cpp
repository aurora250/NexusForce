#include <NeForce/tui/application.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiApplicationTest, SuspendAndResumeAreSafeWithoutRunning) {
    application app;
    EXPECT_FALSE(app.suspended());
    EXPECT_NO_THROW(app.suspend());
    EXPECT_FALSE(app.suspended());
    EXPECT_NO_THROW(app.resume());
    EXPECT_FALSE(app.suspended());
}

TEST(TuiApplicationTest, RunWithoutComponentIsRejected) {
    application app;
    EXPECT_EQ(app.run(), 1);
}
