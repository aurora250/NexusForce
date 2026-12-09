#include <NeForce/tui/component/resizable_split.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct leaf_component : component<> {
        string label = "leaf";
        int key_calls = 0;
        int mouse_calls = 0;
        bool consume_keys = false;
        bool leaf_focusable = true;
        key_event::type last_key = key_event::type::unknown;
        int last_mouse_x = -1;

        element render() override { return element::text(label); }

        bool on_key(const key_event& e) override {
            ++key_calls;
            last_key = e.key;
            return consume_keys;
        }

        bool on_mouse(const mouse_event& e) override {
            ++mouse_calls;
            last_mouse_x = e.x;
            return true;
        }

        NEFORCE_NODISCARD bool focusable() const override { return leaf_focusable; }

        void bind(serial_executor& s, reactor& c) {
            strand_ = &s;
            ctx_ = &c;
        }

        component_base* adopt(unique_ptr<component_base> child) {
            component_base* raw = child.get();
            add_child(move(child));
            return raw;
        }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };

    key_event make_key(const key_event::type t, const key_modifier mods = key_modifier::none) {
        key_event e;
        e.key = t;
        e.mods = mods;
        return e;
    }

    key_event make_printable(const char ch) {
        key_event e;
        e.key = key_event::type::printable;
        e.cp = codepoint(static_cast<uint32_t>(ch));
        return e;
    }
} // namespace


TEST(TuiResizableSplitTest, HorizontalSplitRendersHboxWithSeparator) {
    int main_size = 10;
    auto comp = resizable_split_left(make_unique<leaf_component>(), make_unique<leaf_component>(), &main_size);

    const element el = comp->render();
    ASSERT_EQ(el.kind(), element::kind::hbox);
    ASSERT_EQ(el.children().size(), 3U);
    EXPECT_EQ(el.children()[1].text(), "│");
}

TEST(TuiResizableSplitTest, VerticalSplitRendersVboxWithSeparator) {
    int main_size = 10;
    auto comp = resizable_split_top(make_unique<leaf_component>(), make_unique<leaf_component>(), &main_size);

    const element el = comp->render();
    ASSERT_EQ(el.kind(), element::kind::vbox);
    EXPECT_EQ(el.children()[1].text(), "─");
}

TEST(TuiResizableSplitTest, LeftPutsMainFirst) {
    int main_size = 10;
    auto* main = new leaf_component();
    main->label = "main";
    auto* back = new leaf_component();
    back->label = "back";

    auto comp = resizable_split_left(unique_ptr<component_base>(main), unique_ptr<component_base>(back), &main_size);
    const element el = comp->render();

    EXPECT_EQ(el.children()[0].text(), "main");
    EXPECT_EQ(el.children()[2].text(), "back");
}

TEST(TuiResizableSplitTest, RightPutsMainLast) {
    int main_size = 10;
    auto* main = new leaf_component();
    main->label = "main";
    auto* back = new leaf_component();
    back->label = "back";

    auto comp = resizable_split_right(unique_ptr<component_base>(main), unique_ptr<component_base>(back), &main_size);
    const element el = comp->render();

    EXPECT_EQ(el.children()[0].text(), "back");
    EXPECT_EQ(el.children()[2].text(), "main");
}

TEST(TuiResizableSplitTest, TopPutsMainFirstAndBottomPutsMainLast) {
    int main_size = 10;
    auto* main_top = new leaf_component();
    main_top->label = "main";
    auto* back_bottom = new leaf_component();
    back_bottom->label = "back";
    auto top = resizable_split_top(unique_ptr<component_base>(main_top), unique_ptr<component_base>(back_bottom),
                                   &main_size);
    EXPECT_EQ(top->render().children()[0].text(), "main");

    auto* main_bottom = new leaf_component();
    main_bottom->label = "main2";
    auto* back_top = new leaf_component();
    back_top->label = "back2";
    auto bottom = resizable_split_bottom(unique_ptr<component_base>(main_bottom), unique_ptr<component_base>(back_top),
                                         &main_size);
    EXPECT_EQ(bottom->render().children()[2].text(), "main2");
}

TEST(TuiResizableSplitTest, TabCyclesActiveChild) {
    int main_size = 10;
    auto comp = resizable_split_left(make_unique<leaf_component>(), make_unique<leaf_component>(), &main_size);

    component_base* first = comp->active_child();
    ASSERT_NE(first, nullptr);

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::tab)));
    EXPECT_NE(comp->active_child(), first);

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::tab)));
    EXPECT_EQ(comp->active_child(), first);
}

TEST(TuiResizableSplitTest, F6CyclesActiveChild) {
    int main_size = 10;
    auto comp = resizable_split_left(make_unique<leaf_component>(), make_unique<leaf_component>(), &main_size);

    component_base* first = comp->active_child();
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::F6)));
    EXPECT_NE(comp->active_child(), first);
}

TEST(TuiResizableSplitTest, CtrlArrowAdjustsHorizontalSplit) {
    int main_size = 10;
    auto comp = resizable_split_left(make_unique<leaf_component>(), make_unique<leaf_component>(), &main_size);

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::right, key_modifier::ctrl)));
    EXPECT_EQ(main_size, 11);

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::left, key_modifier::ctrl)));
    EXPECT_EQ(main_size, 10);
}

TEST(TuiResizableSplitTest, CtrlArrowAdjustsVerticalSplit) {
    int main_size = 10;
    auto comp = resizable_split_top(make_unique<leaf_component>(), make_unique<leaf_component>(), &main_size);

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::down, key_modifier::ctrl)));
    EXPECT_EQ(main_size, 11);

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::up, key_modifier::ctrl)));
    EXPECT_EQ(main_size, 10);
}

TEST(TuiResizableSplitTest, MainSizeNeverDropsBelowOne) {
    int main_size = 1;
    auto comp = resizable_split_left(make_unique<leaf_component>(), make_unique<leaf_component>(), &main_size);

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::left, key_modifier::ctrl)));
    EXPECT_EQ(main_size, 1);
}

TEST(TuiResizableSplitTest, IgnoresWrongAxisCtrlArrow) {
    int main_size = 10;
    auto comp = resizable_split_left(make_unique<leaf_component>(), make_unique<leaf_component>(), &main_size);

    EXPECT_FALSE(comp->on_key(make_key(key_event::type::up, key_modifier::ctrl)));
    EXPECT_EQ(main_size, 10);
}

TEST(TuiResizableSplitTest, ForwardsUnhandledKeysToActiveChild) {
    int main_size = 10;
    auto* main = new leaf_component();
    auto comp = resizable_split_left(unique_ptr<component_base>(main), make_unique<leaf_component>(), &main_size);

    EXPECT_FALSE(comp->on_key(make_printable('q')));
    EXPECT_EQ(main->key_calls, 1);
}

TEST(TuiResizableSplitTest, IsFocusable) {
    int main_size = 10;
    EXPECT_TRUE(resizable_split_left(make_unique<leaf_component>(), make_unique<leaf_component>(), &main_size)
                        ->focusable());
}
