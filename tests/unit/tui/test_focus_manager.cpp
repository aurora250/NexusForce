#include <NeForce/tui/event_dispatcher.hpp>
#include <NeForce/tui/focus_manager.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

namespace {
    struct focusable_leaf : component<> {
        element render() override { return element::text("leaf"); }

        NEFORCE_NODISCARD bool focusable() const override { return true; }
    };

    struct tab_leaf : component<> {
        bool consumed = false;

        element render() override { return element::text("tab"); }

        bool on_key(const key_event& e) override {
            if (e.key == key_event::type::tab) {
                consumed = true;
                return true;
            }
            return false;
        }

        NEFORCE_NODISCARD bool focusable() const override { return true; }
    };

    struct paste_leaf : component<> {
        string received;
        bool consume = true;

        element render() override { return element::text("paste"); }

        bool on_paste(const paste_event& e) override {
            received = e.text;
            return consume;
        }
    };

    struct test_component : component<> {
        int renderCount = 0;

        element render() override {
            ++renderCount;
            return element::text("hello");
        }

        template <typename T>
        state<T>& createPublicState(serial_executor& s, reactor& c, T initial) {
            strand_ = &s;
            ctx_ = &c;
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };
} // namespace


TEST(TuiDispatcherTest, ComponentCanClaimTab) {
    focus_manager fm;
    event_dispatcher dispatcher(fm);

    tab_leaf root;
    fm.rebuild_chain(&root);
    fm.set_focus(&root);

    const key_event tab = [] {
        key_event e;
        e.key = key_event::type::tab;
        return e;
    }();

    EXPECT_TRUE(dispatcher.dispatch_key(tab, &root));
    EXPECT_TRUE(root.consumed);
}

TEST(TuiDispatcherTest, UnconsumedTabMovesFocus) {
    focus_manager fm;
    event_dispatcher dispatcher(fm);

    struct holder : component<> {
        element render() override { return element::empty(); }
        NEFORCE_NODISCARD bool focusable() const override { return false; }
    };

    holder root;
    auto* a = new focusable_leaf();
    auto* b = new focusable_leaf();
    root.add_child(unique_ptr<component_base>(a));
    root.add_child(unique_ptr<component_base>(b));

    fm.rebuild_chain(&root);
    fm.set_focus(a);

    key_event tab;
    tab.key = key_event::type::tab;
    EXPECT_TRUE(dispatcher.dispatch_key(tab, &root));
    EXPECT_EQ(fm.focused(), b);
}

TEST(TuiDispatcherTest, PasteIsRoutedToFocusedComponent) {
    focus_manager fm;
    event_dispatcher dispatcher(fm);

    struct holder : component<> {
        element render() override { return element::empty(); }
    };

    holder root;
    auto* leaf = new paste_leaf();
    root.add_child(unique_ptr<component_base>(leaf));

    fm.rebuild_chain(&root);
    fm.set_focus(leaf);

    paste_event pe;
    pe.text = "hi";
    EXPECT_TRUE(dispatcher.dispatch_paste(pe, &root));
    EXPECT_EQ(leaf->received, "hi");
}

TEST(TuiFocusManagerTest, FocusChainRebuildsAfterStructuralChange) {
    focus_manager fm;

    struct holder : component<> {
        element render() override { return element::empty(); }
        NEFORCE_NODISCARD bool focusable() const override { return false; }
    };

    holder root;
    root.add_child(unique_ptr<component_base>(new focusable_leaf()));

    fm.rebuild_chain(&root);
    EXPECT_EQ(fm.chain().size(), 1U);

    root.add_child(unique_ptr<component_base>(new focusable_leaf()));
    EXPECT_TRUE(root.structure_dirty());

    fm.mark_chain_dirty();
    fm.rebuild_chain(&root);
    EXPECT_EQ(fm.chain().size(), 2U);
}

TEST(TuiFocusManagerTest, ValidateFocusClearsRemovedComponent) {
    focus_manager fm;

    struct holder : component<> {
        element render() override { return element::empty(); }
        NEFORCE_NODISCARD bool focusable() const override { return false; }
    };

    holder root;
    auto* leaf = new focusable_leaf();
    root.add_child(unique_ptr<component_base>(leaf));
    fm.rebuild_chain(&root);
    fm.set_focus(leaf);
    ASSERT_EQ(fm.focused(), leaf);

    auto owned = root.remove_child(leaf);
    fm.mark_chain_dirty();
    fm.rebuild_chain(&root);
    fm.validate_focus();

    EXPECT_EQ(fm.focused(), nullptr);
    EXPECT_EQ(fm.chain().size(), 0U);
}

TEST(TuiFocusManagerTest, DefaultState) {
    focus_manager fm;
    EXPECT_EQ(fm.focused(), nullptr);
    EXPECT_TRUE(fm.chain().empty());
    EXPECT_TRUE(fm.is_chain_dirty());
}

TEST(TuiFocusManagerTest, SetFocus) {
    focus_manager fm;
    test_component comp;
    fm.set_focus(&comp);
    EXPECT_EQ(fm.focused(), &comp);
}

TEST(TuiFocusManagerTest, SetFocusSameNoop) {
    focus_manager fm;
    test_component comp;
    fm.set_focus(&comp);
    fm.set_focus(&comp);
    EXPECT_EQ(fm.focused(), &comp);
}

TEST(TuiFocusManagerTest, SetFocusNull) {
    focus_manager fm;
    test_component comp;
    fm.set_focus(&comp);
    fm.set_focus(nullptr);
    EXPECT_EQ(fm.focused(), nullptr);
}

TEST(TuiFocusManagerTest, MarkChainDirty) {
    focus_manager fm;
    EXPECT_TRUE(fm.is_chain_dirty());
    fm.mark_chain_dirty();
    EXPECT_TRUE(fm.is_chain_dirty());
}
