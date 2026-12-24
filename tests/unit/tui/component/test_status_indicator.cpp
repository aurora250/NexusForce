#include <NeForce/tui/component/status_indicator.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
#include "../tui_snapshot.hpp"
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiStatusIndicatorTest, InactiveRendersNothing) {
    status_indicator_option opt;
    opt.label = "thinking";
    opt.active = false;

    auto view = make_unique<status_indicator_view>(opt);
    EXPECT_EQ(view->render().kind(), element::kind::empty);
}

TEST(TuiStatusIndicatorTest, AnimationAdvancesFrameAndElapsed) {
    status_indicator_option opt;
    opt.label = "thinking";
    opt.frame_interval = 100;

    auto view = make_unique<status_indicator_view>(opt);
    status_indicator_view* status = view.get();

    const string first = status->render().spans()[0].content;
    for (int i = 0; i < 5; ++i) {
        status->on_animation(100);
    }
    const string later = status->render().spans()[0].content;

    EXPECT_NE(first, later);
    EXPECT_EQ(status->elapsed().count(), 500);

    status->restart();
    EXPECT_EQ(status->elapsed().count(), 0);
}

TEST(TuiStatusIndicatorTest, RendersLabelAndElapsedTime) {
    status_indicator_option opt;
    opt.label = "thinking";
    opt.show_elapsed = true;

    auto view = make_unique<status_indicator_view>(opt);
    status_indicator_view* status = view.get();
    status->on_animation(1500);

    const element el = status->render();
    ASSERT_EQ(el.kind(), element::kind::rich_text);
    EXPECT_GE(el.spans().size(), 2U);
    EXPECT_EQ(el.spans()[1].content, " thinking");
    EXPECT_EQ(el.spans()[2].content, " 1.5s");
}

TEST(TuiStatusIndicatorSnapshotTest, RendersSpinnerLabelAndTimer) {
    component_host host;

    status_indicator_option opt;
    opt.label = "Thinking";
    opt.charset = 3;

    auto owned = make_unique<status_indicator_view>(opt);
    status_indicator_view* indicator = owned.get();
    host.add_child(move(owned));
    indicator->on_animation(1000);

    headless app(&host, 24, 1);
    app.render();
    NEFORCE_EXPECT_SNAPSHOT("status_indicator", app.plaintext());
}

TEST(TuiStatusIndicatorTest, DefaultSettersAndVisibilityTransitions) {
    status_indicator_option opt;
    opt.label = "work";
    status_indicator_view view(opt);
    EXPECT_EQ(view.label(), "work");
    EXPECT_TRUE(view.active());
    view.set_label("next");
    EXPECT_EQ(view.label(), "next");

    view.on_animation(100);
    EXPECT_EQ(view.elapsed().count(), 100);
    view.set_active(true);
    EXPECT_EQ(view.elapsed().count(), 100);
    view.set_active(false);
    EXPECT_FALSE(view.active());
    EXPECT_EQ(view.render().kind(), element::kind::empty);
    view.set_keep_visible(true);
    EXPECT_EQ(view.render().kind(), element::kind::rich_text);
    view.set_active(true);
    EXPECT_TRUE(view.active());
    EXPECT_EQ(view.elapsed().count(), 0);
    view.set_active(false);
    view.on_animation(50);
    EXPECT_EQ(view.elapsed().count(), 0);
    EXPECT_EQ(view.render().kind(), element::kind::rich_text);
}

TEST(TuiStatusIndicatorTest, AnimationIgnoresNonPositiveDeltasAndClampsInterval) {
    status_indicator_option opt;
    opt.charset = 0;
    opt.frame_interval = 0;
    status_indicator_view view(opt);
    const string initial = view.render().spans()[0].content;
    view.on_animation(0);
    view.on_animation(-25);
    EXPECT_EQ(view.elapsed().count(), 0);
    EXPECT_EQ(view.render().spans()[0].content, initial);

    view.on_animation(15);
    EXPECT_EQ(view.elapsed().count(), 15);
    EXPECT_EQ(view.render().spans()[0].content, initial);
    view.on_animation(1);
    EXPECT_EQ(view.elapsed().count(), 16);
    EXPECT_NE(view.render().spans()[0].content, initial);

    status_indicator_option slow;
    slow.charset = 0;
    slow.frame_interval = 100;
    slow.show_elapsed = false;
    slow.label.clear();
    status_indicator_view slow_view(slow);
    const string slow_initial = slow_view.render().spans()[0].content;
    slow_view.on_animation(250);
    EXPECT_EQ(slow_view.elapsed().count(), 250);
    const string after_big = slow_view.render().spans()[0].content;
    EXPECT_NE(after_big, slow_initial);
    slow_view.on_animation(40);
    EXPECT_EQ(slow_view.render().spans()[0].content, after_big);
    slow_view.on_animation(60);
    EXPECT_NE(slow_view.render().spans()[0].content, after_big);
}

TEST(TuiStatusIndicatorTest, ElapsedTimeFormatsSecondsAndTenths) {
    status_indicator_option opt;
    opt.label.clear();
    opt.show_elapsed = true;
    status_indicator_view view(opt);
    EXPECT_EQ(view.render().spans().size(), 2U);
    view.on_animation(1570);
    const element el = view.render();
    ASSERT_EQ(el.spans().size(), 2U);
    EXPECT_EQ(el.spans()[1].content, " 1.5s");
    view.restart();
    EXPECT_EQ(view.render().spans()[1].content, " 0.0s");
}

TEST(TuiStatusIndicatorTest, FactoryCreatesViewComponent) {
    status_indicator_option opt;
    opt.label = "factory";
    auto owned = status_indicator(opt);
    ASSERT_NE(owned, nullptr);
    auto* view = static_cast<status_indicator_view*>(owned.get());
    EXPECT_EQ(view->label(), "factory");
    EXPECT_TRUE(view->active());
    view->set_active(false);
    EXPECT_FALSE(owned->active());
}
