#include <NeForce/tui/component/status_indicator.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
#include "../tui_snapshot.hpp"
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct component_host : component<> {
        element render() override {
            if (child_count() == 0) {
                return element::empty();
            }
            return child_at(0)->render();
        }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };
} // namespace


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
    opt.frame_interval_ms = 100;

    auto view = make_unique<status_indicator_view>(opt);
    status_indicator_view* status = view.get();

    const string first = status->render().spans()[0].content;
    for (int i = 0; i < 5; ++i) {
        status->on_animation(100);
    }
    const string later = status->render().spans()[0].content;

    EXPECT_NE(first, later);
    EXPECT_EQ(status->elapsed_ms(), 500);

    status->restart();
    EXPECT_EQ(status->elapsed_ms(), 0);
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
