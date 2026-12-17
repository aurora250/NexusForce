#include <NeForce/tui/component/component.hpp>
#include <NeForce/tui/component/containers.hpp>
#include <NeForce/tui/component/log_view.hpp>
#include <NeForce/tui/component/motion.hpp>
#include <NeForce/tui/component/tool_runner.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
#include <helper/common.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct focus_test_component : component_base {
        element render() override { return element::text("f"); }
        bool focusable() const override { return true; }
        void collectPublicFocusable(vector<component_base*>& out) { collect_focusable(out); }
    };
} // namespace


TEST(TuiComponentBaseTest, AddChildRegistersChild) {
    leaf_component parent;
    parent.add_child(make_unique<leaf_component>());

    EXPECT_EQ(parent.child_count(), 1U);
    EXPECT_NE(parent.child_at(0), nullptr);
    EXPECT_EQ(parent.child_at(0)->parent(), &parent);
}

TEST(TuiComponentBaseTest, AddChildClaimsActiveChildWhenUnset) {
    leaf_component parent;
    parent.add_child(make_unique<leaf_component>());

    ASSERT_NE(parent.active_child(), nullptr);
    EXPECT_EQ(parent.active_child(), parent.child_at(0));
}

TEST(TuiComponentBaseTest, AddChildDoesNotStealExistingActiveChild) {
    leaf_component parent;
    parent.add_child(make_unique<leaf_component>());
    component_base* first = parent.active_child();
    ASSERT_NE(first, nullptr);

    parent.add_child(make_unique<leaf_component>());

    EXPECT_EQ(parent.active_child(), first);
    EXPECT_EQ(parent.child_count(), 2U);
}

TEST(TuiComponentBaseTest, AddChildIgnoresNullChild) {
    leaf_component parent;
    parent.add_child(nullptr);

    EXPECT_EQ(parent.child_count(), 0U);
    EXPECT_EQ(parent.active_child(), nullptr);
}

TEST(TuiComponentBaseTest, SetActiveChildOverridesSelection) {
    leaf_component parent;
    parent.add_child(make_unique<leaf_component>());
    parent.add_child(make_unique<leaf_component>());

    parent.set_active_child(parent.child_at(1));

    EXPECT_EQ(parent.active_child(), parent.child_at(1));
}

TEST(TuiComponentBaseTest, DetachAllChildrenClearsSelection) {
    leaf_component parent;
    parent.add_child(make_unique<leaf_component>());
    parent.add_child(make_unique<leaf_component>());

    parent.detach_all_children();

    EXPECT_EQ(parent.child_count(), 0U);
}

TEST(TuiComponentLifetimeTest, TreeReleasedBeforeEventLoopDies) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    host_root holder;
    auto app = make_unique<headless>(&holder, 40, 8);

    tool_runner_option opt;
    auto owned = make_unique<tool_runner>(app->context(), app->executor(), opt);
    tool_runner* runner = owned.get();
    holder.add_child(move(owned));
    app->render();

    ASSERT_TRUE(runner->start(shell_short_echo_command()));
    for (int i = 0; i < 400 && runner->running(); ++i) {
        app->tick();
        this_thread::sleep_for(milliseconds(2));
    }
    EXPECT_FALSE(runner->running());
    EXPECT_EQ(runner->exit_code(), 0);

    ASSERT_TRUE(runner->start(shell_long_running_command()));
    app->tick();
    EXPECT_TRUE(runner->running());

    app.reset();
    EXPECT_FALSE(runner->running());

    holder.detach_all_children();
}

TEST(TuiFocusDispatchTest, FocusChangeReachesComponentsAndPausesClock) {
    reactor ctx;
    serial_executor s{ctx};
    fixed_root root;
    root.content = element::text("hello");
    headless app(&root, 10, 2);
    app.render();

    frame_clock::instance().reset();
    frame_clock::instance().set_paused(false);

    focus_event lost;
    lost.focused = false;
    app.pipeline().dispatch_focus(lost);
    EXPECT_TRUE(frame_clock::instance().paused());
    EXPECT_FALSE(app.pipeline().focused());

    focus_event gained;
    gained.focused = true;
    app.pipeline().dispatch_focus(gained);
    EXPECT_FALSE(frame_clock::instance().paused());
    EXPECT_TRUE(app.pipeline().focused());
}

TEST(TuiComponentTest, EmptyPropsDefault) {
    test_component comp;
    EXPECT_EQ(comp.parent(), nullptr);
}

TEST(TuiComponentTest, OnKeyReturnsFalseByDefault) {
    test_component comp;
    tui::key_event e;
    EXPECT_FALSE(comp.on_key(e));
}

TEST(TuiComponentTest, OnMouseReturnsFalseByDefault) {
    test_component comp;
    tui::mouse_event e;
    EXPECT_FALSE(comp.on_mouse(e));
}

TEST(TuiComponentTest, RenderCreatesElement) {
    test_component comp;
    auto el = comp.render();
    EXPECT_EQ(el.kind(), element::kind::text);
    EXPECT_EQ(el.text(), "hello");
}

TEST(TuiComponentTest, BaseComponentCreatesState) {
    struct core_component : component_base {
        element render() override { return element::text("core"); }

        void init() { counter_ = &create_state<int>(3); }

        int count() const { return counter_->value(); }

        void bump() { *counter_ = counter_->value() + 1; }

    private:
        state<int>* counter_ = nullptr;
    };

    core_component comp;
    comp.init();
    EXPECT_EQ(comp.count(), 3);
    comp.bump();
    EXPECT_EQ(comp.count(), 4);
}

TEST(TuiComponentBoundaryTest, LibraryComponentsStayOffTheComponentTemplate) {
    static_assert(is_base_of<component_base, components::log_view>::value,
                  "library components derive from component_base");
    static_assert(!is_base_of<component<>, components::log_view>::value,
                  "library components must not instantiate component<P>: the DLL would export the "
                  "template members and every consumer that instantiates them fails with LNK2005");
    static_assert(is_base_of<component_base, component<>>::value, "component<P> derives from component_base");
}

TEST(TuiFocusTest, RootActiveChildNullByDefault) {
    auto root = make_unique<focus_test_component>();
    EXPECT_EQ(root->active_child(), nullptr);
}

TEST(TuiFocusTest, AddChildOwnership) {
    auto parent = make_unique<focus_test_component>();
    auto child = make_unique<focus_test_component>();
    auto* raw_child = child.get();
    parent->add_child(move(child));
    EXPECT_EQ(parent->child_count(), 1u);
    EXPECT_EQ(parent->child_at(0), raw_child);
    EXPECT_EQ(raw_child->parent(), parent.get());
}

TEST(TuiFocusTest, FocusedTrueForRoot) {
    auto root = make_unique<focus_test_component>();
    EXPECT_TRUE(root->focused());
}

TEST(TuiFocusTest, ActiveAfterSetActiveChild) {
    auto parent = make_unique<focus_test_component>();
    auto child = make_unique<focus_test_component>();
    auto* raw = child.get();
    parent->add_child(move(child));
    parent->set_active_child(raw);
    EXPECT_EQ(parent->active_child(), raw);
    EXPECT_TRUE(raw->active());
}

TEST(TuiFocusTest, TakeFocusWalksUp) {
    auto grandparent = make_unique<focus_test_component>();
    auto parent = make_unique<focus_test_component>();
    auto child = make_unique<focus_test_component>();
    auto* raw_parent = parent.get();
    auto* raw_child = child.get();

    parent->add_child(move(child));
    grandparent->add_child(move(parent));

    raw_child->take_focus();
    EXPECT_EQ(raw_parent->active_child(), raw_child);
    EXPECT_EQ(grandparent->active_child(), raw_parent);
}

TEST(TuiFocusTest, FocusedChildAfterTakeFocus) {
    auto parent = make_unique<focus_test_component>();
    auto child = make_unique<focus_test_component>();
    auto* raw_child = child.get();
    parent->add_child(move(child));
    raw_child->take_focus();
    EXPECT_TRUE(raw_child->focused());
}

TEST(TuiFocusTest, RemoveChildReturnsOwnership) {
    auto parent = make_unique<focus_test_component>();
    auto child = make_unique<focus_test_component>();
    auto* raw_child = child.get();
    parent->add_child(move(child));

    auto returned = parent->remove_child(raw_child);
    EXPECT_EQ(returned.get(), raw_child);
    EXPECT_EQ(parent->child_count(), 0u);
    EXPECT_EQ(raw_child->parent(), nullptr);
}

TEST(TuiFocusTest, DetachReturnsSelf) {
    auto parent = make_unique<focus_test_component>();
    auto child = make_unique<focus_test_component>();
    auto* raw_child = child.get();
    parent->add_child(move(child));

    auto detached = raw_child->detach();
    EXPECT_EQ(detached.get(), raw_child);
    EXPECT_EQ(parent->child_count(), 0u);
}

TEST(TuiFocusTest, DetachAllChildren) {
    auto parent = make_unique<focus_test_component>();
    parent->add_child(make_unique<focus_test_component>());
    parent->add_child(make_unique<focus_test_component>());
    parent->detach_all_children();
    EXPECT_EQ(parent->child_count(), 0u);
}

TEST(TuiFocusTest, NonFocusableComponent) {
    struct NonFocusable : component_base {
        element render() override { return element::text("nf"); }
    };
    auto comp = make_unique<NonFocusable>();
    EXPECT_FALSE(comp->focusable());
}

TEST(TuiFocusTest, CollectFocusableSkipsNonFocusable) {
    auto parent = make_unique<focus_test_component>();
    struct NonFocusable : component_base {
        element render() override { return element::text("nf"); }
    };
    auto nf = make_unique<NonFocusable>();
    auto* raw_nf = nf.get();
    parent->add_child(move(nf));

    vector<component_base*> chain;
    parent->collectPublicFocusable(chain);
    EXPECT_EQ(chain.size(), 1u);
    EXPECT_EQ(chain[0], parent.get());
    (void) raw_nf;
}

TEST(TuiFocusTest, IndexInParent) {
    auto parent = make_unique<focus_test_component>();
    auto c0 = make_unique<focus_test_component>();
    auto c1 = make_unique<focus_test_component>();
    auto* raw0 = c0.get();
    auto* raw1 = c1.get();
    parent->add_child(move(c0));
    parent->add_child(move(c1));
    EXPECT_EQ(raw0->index(), 0);
    EXPECT_EQ(raw1->index(), 1);
}

TEST(TuiContainerComponentTest, FactoriesRenderExpectedLayoutKinds) {
    enum element::kind kinds[4] = {element::kind::vbox, element::kind::hbox, element::kind::hbox,
                                   element::kind::zstack};
    for (int index = 0; index < 4; ++index) {
        vector<unique_ptr<component_base>> children;
        auto first = make_unique<leaf_component>();
        first->label = "one";
        children.push_back(move(first));
        int selected = 9;
        unique_ptr<component_base> box;
        switch (index) {
            case 0:
                box = container::vertical(move(children), &selected);
                break;
            case 1:
                box = container::horizontal(move(children), &selected);
                break;
            case 2:
                box = container::tab(move(children), &selected);
                break;
            default:
                box = container::stacked(move(children), &selected);
                break;
        }
        EXPECT_TRUE(box->focusable());
        EXPECT_EQ(box->child_count(), 1U);
        EXPECT_EQ(selected, 0);
        EXPECT_EQ(box->active_child(), box->child_at(0));
        auto el = box->render();
        EXPECT_EQ(el.kind(), kinds[index]);
        ASSERT_EQ(el.children().size(), 1U);
        EXPECT_EQ(el.children()[0].text(), "one");
    }
}

TEST(TuiContainerComponentTest, EmptyContainerKeepsSelectedAndIgnoresKeys) {
    int selected = 7;
    auto vertical = container::vertical({}, &selected);
    EXPECT_EQ(vertical->active_child(), nullptr);
    EXPECT_EQ(selected, 7);
    EXPECT_EQ(vertical->render().children().size(), 0U);
    EXPECT_FALSE(vertical->on_key(make_key(key_event::type::down)));
    EXPECT_FALSE(vertical->on_key(make_key(key_event::type::up)));
    EXPECT_FALSE(vertical->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(selected, 7);

    auto horizontal = container::horizontal({});
    EXPECT_FALSE(horizontal->on_key(make_key(key_event::type::right)));
    auto stacked = container::stacked({});
    EXPECT_FALSE(stacked->on_key(make_key(key_event::type::down)));
    int tab_sel = 2;
    auto tab = container::tab({}, &tab_sel);
    EXPECT_EQ(tab_sel, 2);
}

TEST(TuiContainerComponentTest, VerticalNavigationWrapsAndUpdatesSelected) {
    vector<unique_ptr<component_base>> children;
    for (int i = 0; i < 3; ++i) {
        auto leaf = make_unique<leaf_component>();
        children.push_back(move(leaf));
    }
    int selected = 0;
    auto box = container::vertical(move(children), &selected);

    EXPECT_TRUE(box->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(selected, 1);
    EXPECT_EQ(box->active_child(), box->child_at(1));
    EXPECT_TRUE(box->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(selected, 2);
    EXPECT_TRUE(box->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(selected, 0);
    EXPECT_EQ(box->active_child(), box->child_at(0));
    EXPECT_TRUE(box->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(selected, 2);
    EXPECT_FALSE(box->on_key(make_key(key_event::type::right)));
    EXPECT_FALSE(box->on_key(make_key(key_event::type::left)));
    EXPECT_EQ(selected, 2);
}

TEST(TuiContainerComponentTest, HorizontalAndTabNavigationWraps) {
    for (int mode = 0; mode < 2; ++mode) {
        vector<unique_ptr<component_base>> children;
        for (int i = 0; i < 3; ++i) {
            children.push_back(make_unique<leaf_component>());
        }
        int selected = 0;
        auto box = mode == 0 ? container::horizontal(move(children), &selected)
                             : container::tab(move(children), &selected);
        EXPECT_TRUE(box->on_key(make_key(key_event::type::right)));
        EXPECT_EQ(selected, 1);
        EXPECT_TRUE(box->on_key(make_key(key_event::type::right)));
        EXPECT_EQ(selected, 2);
        EXPECT_TRUE(box->on_key(make_key(key_event::type::right)));
        EXPECT_EQ(selected, 0);
        EXPECT_TRUE(box->on_key(make_key(key_event::type::left)));
        EXPECT_EQ(selected, 2);
        EXPECT_FALSE(box->on_key(make_key(key_event::type::down)));
        EXPECT_FALSE(box->on_key(make_key(key_event::type::up)));
        EXPECT_EQ(selected, 2);
    }
}

TEST(TuiContainerComponentTest, StackedNavigationAcceptsBothAxes) {
    vector<unique_ptr<component_base>> children;
    for (int i = 0; i < 2; ++i) {
        children.push_back(make_unique<leaf_component>());
    }
    int selected = 0;
    auto box = container::stacked(move(children), &selected);
    EXPECT_TRUE(box->on_key(make_key(key_event::type::right)));
    EXPECT_EQ(selected, 1);
    EXPECT_TRUE(box->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(selected, 0);
    EXPECT_TRUE(box->on_key(make_key(key_event::type::left)));
    EXPECT_EQ(selected, 1);
    EXPECT_TRUE(box->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(selected, 0);
    EXPECT_FALSE(box->on_key(make_key(key_event::type::enter)));
}

TEST(TuiContainerComponentTest, ActiveChildConsumingKeyPreventsNavigation) {
    auto consumer = make_unique<leaf_component>();
    consumer->consume_keys = true;
    auto* raw = consumer.get();
    vector<unique_ptr<component_base>> children;
    children.push_back(move(consumer));
    children.push_back(make_unique<leaf_component>());
    int selected = 0;
    auto box = container::vertical(move(children), &selected);
    EXPECT_TRUE(box->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(raw->key_calls, 1);
    EXPECT_EQ(selected, 0);
    EXPECT_EQ(box->active_child(), raw);
}

TEST(TuiContainerComponentTest, ContainerWorksWithoutExternalSelectedPointer) {
    vector<unique_ptr<component_base>> children;
    children.push_back(make_unique<leaf_component>());
    children.push_back(make_unique<leaf_component>());
    auto box = container::vertical(move(children));
    EXPECT_TRUE(box->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(box->active_child(), box->child_at(1));
    EXPECT_EQ(box->render().children().size(), 2U);
}
