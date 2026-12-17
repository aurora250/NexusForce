#include <NeForce/tui/component/modal.hpp>
#include <helper/tui.hpp>
#include <gtest/gtest.h>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct focus_test_comp : component_base {
        element render() override { return element::text("f"); }
        bool focusable() const override { return true; }
        void collectPublicFocusable(vector<component_base*>& out) { collect_focusable(out); }
    };

    struct recording_comp : component_base {
        string label = "c";
        bool key_result = false;
        bool mouse_result = false;
        int key_calls = 0;
        int mouse_calls = 0;

        element render() override { return element::text(label); }

        bool on_key(const key_event&) override {
            ++key_calls;
            return key_result;
        }

        bool on_mouse(const mouse_event&) override {
            ++mouse_calls;
            return mouse_result;
        }
    };
} // namespace


TEST(TuiModalTest, ShowsMainWhenClosed) {
    bool show = false;
    auto main = make_unique<focus_test_comp>();
    auto overlay = make_unique<focus_test_comp>();
    auto* main_raw = main.get();
    auto* overlay_raw = overlay.get();
    auto modal = components::modal(move(main), move(overlay), &show);

    EXPECT_EQ(modal->child_count(), 2u);
    EXPECT_EQ(modal->child_at(0), main_raw);
    EXPECT_EQ(modal->child_at(1), overlay_raw);
}

TEST(TuiModalTest, RenderWithoutShowPointerShowsMainOnly) {
    auto main = make_unique<recording_comp>();
    auto overlay = make_unique<recording_comp>();
    overlay->label = "overlay";
    auto modal = components::modal(move(main), move(overlay), nullptr);
    auto el = modal->render();
    EXPECT_EQ(el.kind(), element::kind::text);
    EXPECT_EQ(el.text(), "c");
    EXPECT_TRUE(modal->focusable());
}

TEST(TuiModalTest, RenderOpenStacksMainAndOverlay) {
    bool show = false;
    auto main = make_unique<recording_comp>();
    main->label = "main";
    auto overlay = make_unique<recording_comp>();
    overlay->label = "overlay";
    auto modal = components::modal(move(main), move(overlay), &show);

    auto closed = modal->render();
    EXPECT_EQ(closed.kind(), element::kind::text);
    EXPECT_EQ(closed.text(), "main");

    show = true;
    auto open = modal->render();
    EXPECT_EQ(open.kind(), element::kind::zstack);
    ASSERT_EQ(open.children().size(), 2U);
    EXPECT_EQ(open.children()[0].text(), "main");
    EXPECT_EQ(open.children()[1].text(), "overlay");
}

TEST(TuiModalTest, KeyEventsRouteToOverlayOnlyWhenOpen) {
    bool show = false;
    auto main = make_unique<recording_comp>();
    auto overlay = make_unique<recording_comp>();
    auto* m = main.get();
    auto* o = overlay.get();
    auto modal = components::modal(move(main), move(overlay), &show);

    EXPECT_FALSE(modal->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(m->key_calls, 1);
    EXPECT_EQ(o->key_calls, 0);

    m->key_result = true;
    EXPECT_TRUE(modal->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(m->key_calls, 2);

    show = true;
    o->key_result = false;
    EXPECT_TRUE(modal->on_key(make_key(key_event::type::escape)));
    EXPECT_EQ(o->key_calls, 1);
    EXPECT_EQ(m->key_calls, 2);

    o->key_result = true;
    EXPECT_TRUE(modal->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(o->key_calls, 2);
    EXPECT_EQ(m->key_calls, 2);
}

TEST(TuiModalTest, MouseEventsRouteToOverlayOnlyWhenOpen) {
    bool show = false;
    auto main = make_unique<recording_comp>();
    auto overlay = make_unique<recording_comp>();
    auto* m = main.get();
    auto* o = overlay.get();
    auto modal = components::modal(move(main), move(overlay), &show);

    mouse_event press;
    press.action = mouse_action::press;
    EXPECT_FALSE(modal->on_mouse(press));
    EXPECT_EQ(m->mouse_calls, 1);
    EXPECT_EQ(o->mouse_calls, 0);

    m->mouse_result = true;
    EXPECT_TRUE(modal->on_mouse(press));
    EXPECT_EQ(m->mouse_calls, 2);

    show = true;
    o->mouse_result = false;
    EXPECT_TRUE(modal->on_mouse(press));
    EXPECT_EQ(o->mouse_calls, 1);
    EXPECT_EQ(m->mouse_calls, 2);

    o->mouse_result = true;
    EXPECT_TRUE(modal->on_mouse(press));
    EXPECT_EQ(o->mouse_calls, 2);
    EXPECT_EQ(m->mouse_calls, 2);
}
