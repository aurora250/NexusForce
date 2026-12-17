#include <NeForce/tui/component/virtual_list.hpp>
#include <NeForce/tui/dom/layout.hpp>
#include <NeForce/tui/headless.hpp>
#include <NeForce/tui/renderer.hpp>
#include <NeForce/tui/screen.hpp>
#include <gtest/gtest.h>
#include "../tui_snapshot.hpp"
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiPanelTest, PanelOccupiesItsOwnRectAndInsetsChild) {
    tui::style st;
    st.border = style::border::single;

    const element tree = element::panel(element::text("hi"), st);
    const auto layout = compute_layout(tree, 10, 5);

    ASSERT_EQ(layout.size(), 2U);
    EXPECT_EQ(layout[0].w, 10);
    EXPECT_EQ(layout[0].h, 5);
    EXPECT_EQ(layout[1].x, 1);
    EXPECT_EQ(layout[1].y, 1);
    EXPECT_EQ(layout[1].w, 2);
    EXPECT_EQ(layout[1].h, 1);

    screen scr(10, 5);
    tui::renderer r(scr, dark_theme, 10, 5);
    r.render(tree, layout, false);
    EXPECT_EQ(scr.fast_cell_at(0, 0).character, "\xe2\x94\x8c");
    EXPECT_EQ(scr.fast_cell_at(1, 1).character, "h");
}

TEST(TuiVirtualListComponentTest, AppendingFollowsBottom) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    virtual_list_option opt;
    opt.item_count = 3;
    opt.item_height = 1;
    opt.render_item = [](const size_t index) { return element::text(to_string(static_cast<int64_t>(index))); };
    opt.style.height = style::size_hint{style::size_hint::fixed, 3};

    auto view = make_unique<virtual_list_view>(opt);
    virtual_list_view* list = view.get();
    holder.add_child(move(view));

    headless app(&holder, 10, 3);
    app.render();
    EXPECT_EQ(list->viewport_rows(), 3);
    EXPECT_EQ(list->scroll_offset(), 0);

    list->set_item_count(6);
    app.tick();
    EXPECT_EQ(list->scroll_offset(), 3);
    EXPECT_TRUE(list->at_bottom());
    EXPECT_EQ(app.frame().fast_cell_at(0, 0).character, "3");
    EXPECT_EQ(app.frame().fast_cell_at(0, 1).character, "4");
    EXPECT_EQ(app.frame().fast_cell_at(0, 2).character, "5");
}

TEST(TuiVirtualListComponentTest, ManualScrollStopsFollowing) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    virtual_list_option opt;
    opt.item_count = 5;
    opt.render_item = [](const size_t index) { return element::text(to_string(static_cast<int64_t>(index))); };
    opt.style.height = style::size_hint{style::size_hint::fixed, 2};

    auto view = make_unique<virtual_list_view>(opt);
    virtual_list_view* list = view.get();
    holder.add_child(move(view));

    headless app(&holder, 10, 2);
    app.render();
    EXPECT_EQ(list->scroll_offset(), 3);

    list->scroll_to(0);
    app.tick();
    EXPECT_FALSE(list->auto_follow());

    list->set_item_count(8);
    app.tick();
    EXPECT_EQ(list->scroll_offset(), 0);

    list->scroll_to_bottom();
    app.tick();
    EXPECT_TRUE(list->auto_follow());
    EXPECT_EQ(list->scroll_offset(), 6);
}

TEST(TuiVirtualListComponentTest, KeyboardScrollsByPage) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    virtual_list_option opt;
    opt.item_count = 20;
    opt.render_item = [](const size_t index) { return element::text(to_string(static_cast<int64_t>(index))); };
    opt.style.height = style::size_hint{style::size_hint::fixed, 4};

    auto view = make_unique<virtual_list_view>(opt);
    virtual_list_view* list = view.get();
    holder.add_child(move(view));

    headless app(&holder, 10, 4);
    app.render();
    list->set_has_focus(true);

    EXPECT_TRUE(list->on_key(make_key(key_event::type::home)));
    EXPECT_EQ(list->scroll_offset(), 0);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::page_down)));
    EXPECT_EQ(list->scroll_offset(), 4);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(list->scroll_offset(), 5);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::end)));
    EXPECT_EQ(list->scroll_offset(), 16);
}

TEST(TuiVariableVirtualListTest, MeasuredHeightsDriveOffsets) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    virtual_list_option opt;
    opt.item_count = 3;
    opt.variable_height = true;
    opt.item_height = 1;
    opt.render_item = [](const size_t index) {
        elements rows;
        rows.push_back(element::text("head " + to_string(static_cast<int64_t>(index))));
        for (size_t i = 0; i < index; ++i) {
            rows.push_back(element::text("extra"));
        }
        return element::vbox(move(rows));
    };
    opt.style.height = style::size_hint{style::size_hint::fixed, 6};

    auto view = make_unique<virtual_list_view>(opt);
    virtual_list_view* list = view.get();
    holder.add_child(move(view));

    headless app(&holder, 10, 6);
    app.render();
    app.tick();
    app.tick();

    EXPECT_EQ(list->measured_height(0), 1);
    EXPECT_EQ(list->measured_height(1), 2);
    EXPECT_EQ(list->measured_height(2), 3);
    EXPECT_EQ(list->content_rows(), 6);
    EXPECT_EQ(app.frame().fast_cell_at(0, 0).character, "h");
    EXPECT_EQ(app.frame().fast_cell_at(0, 1).character, "h");
    EXPECT_EQ(app.frame().fast_cell_at(0, 3).character, "h");
}

TEST(TuiVariableVirtualListTest, WidthChangeInvalidatesMeasurements) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    virtual_list_option opt;
    opt.item_count = 2;
    opt.variable_height = true;
    opt.item_height = 1;
    opt.render_item = [](const size_t) {
        return element::text("a b c d e f g h i j", style{}, style::wrap_mode::word);
    };
    opt.style.height = style::size_hint{style::size_hint::fixed, 5};

    auto view = make_unique<virtual_list_view>(opt);
    virtual_list_view* list = view.get();
    holder.add_child(move(view));

    headless app(&holder, 20, 5);
    app.render();
    app.tick();
    const int wide = list->measured_height(0);
    EXPECT_EQ(wide, 1);

    app.resize(8, 5);
    app.tick();
    app.tick();
    EXPECT_GE(list->measured_height(0), 2);
}

TEST(TuiVirtualListComponentTest, AutoParentMeasuresEstimatedHeight) {
    const auto builder = [](const size_t index) {
        return element::text(to_string(static_cast<int64_t>(index)), style{}, style::wrap_mode::none);
    };

    elements rows;
    rows.push_back(element::text("header", style{}, style::wrap_mode::none));
    rows.push_back(element::virtual_list(5, 2, builder));
    const element tree = element::vbox(move(rows));

    const auto layout = compute_layout(tree, 20, 40);
    ASSERT_EQ(layout.size(), 2U);
    EXPECT_EQ(layout[0].h, 1);
    EXPECT_EQ(layout[1].y, 1);
    EXPECT_EQ(layout[1].h, 10);

    const element tight = element::vbox(elements{element::virtual_list(5, 2, builder)});
    const auto tight_layout = compute_layout(tight, 20, 3);
    ASSERT_EQ(tight_layout.size(), 1U);
    EXPECT_EQ(tight_layout[0].h, 3);
}

TEST(TuiPanelTest, PanelTitleAsciiBorderAndBackground) {
    tui::style st;
    st.border = style::border::ascii;
    st.borderColor = neforce::color{10, 20, 30};
    st.fg = neforce::color{200, 50, 50};
    st.bg = neforce::color{5, 6, 7};

    const element tree = element::panel(element::text("x"), "TITLE", st);
    const auto layout = compute_layout(tree, 20, 5);
    ASSERT_EQ(layout.size(), 2U);

    screen scr(20, 5);
    scr.clear();
    tui::renderer r(scr, dark_theme, 20, 5);
    r.render(tree, layout, false);

    EXPECT_EQ(scr.fast_cell_at(0, 0).character, "+");
    EXPECT_EQ(scr.fast_cell_at(1, 0).character, "-");
    EXPECT_EQ(scr.fast_cell_at(2, 0).character, " ");
    EXPECT_EQ(scr.fast_cell_at(3, 0).character, "T");
    EXPECT_EQ(scr.fast_cell_at(7, 0).character, "E");
    EXPECT_EQ(scr.fast_cell_at(8, 0).character, " ");
    EXPECT_EQ(scr.fast_cell_at(9, 0).character, "-");
    EXPECT_EQ(scr.fast_cell_at(0, 1).character, "|");
    EXPECT_EQ(scr.fast_cell_at(19, 4).character, "+");

    const auto& title = scr.fast_cell_at(3, 0);
    EXPECT_EQ(title.foreground.R(), 200);
    EXPECT_EQ(title.foreground.G(), 50);
    EXPECT_TRUE(title.bold);

    const auto& body = scr.fast_cell_at(5, 2);
    EXPECT_EQ(body.background.R(), 5);
    EXPECT_EQ(body.background.G(), 6);
    EXPECT_EQ(body.background.B(), 7);
}

TEST(TuiVirtualListTest, OnlyVisibleItemsAreBuilt) {
    size_t built = 0;
    const element tree = element::virtual_list(
            100, 1,
            [&built](const size_t index) {
                ++built;
                return element::text("item " + to_string(static_cast<int64_t>(index)));
            },
            10);

    const auto layout = compute_layout(tree, 12, 5);
    ASSERT_EQ(layout.size(), 1U);
    EXPECT_EQ(layout[0].w, 12);
    EXPECT_EQ(layout[0].h, 5);

    screen scr(12, 5);
    tui::renderer r(scr, dark_theme, 12, 5);
    r.render(tree, layout, false);

    EXPECT_LE(built, 7U);
    EXPECT_EQ(scr.to_plaintext(), "item 10\nitem 11\nitem 12\nitem 13\nitem 14");
}

TEST(TuiVirtualListTest, LargeTranscriptSnapshotsWindow) {
    fixed_root holder;
    holder.content = element::virtual_list(
            1000, 1, [](const size_t index) { return element::text("line " + to_string(static_cast<int64_t>(index))); },
            997);

    headless app(&holder, 12, 3);
    app.render();
    NEFORCE_EXPECT_SNAPSHOT("virtual_list_tail", app.plaintext().view().data());
}

TEST(TuiVirtualListComponentTest, DefaultStateBeforeAndAfterSetup) {
    virtual_list_option opt;
    opt.item_count = 4;
    opt.render_item = [](const size_t) { return element::text("x"); };
    auto owned = make_unique<virtual_list_view>(opt);
    virtual_list_view* view = owned.get();
    EXPECT_TRUE(view->focusable());
    EXPECT_EQ(view->render().kind(), element::kind::empty);
    EXPECT_EQ(view->viewport_rows(), 0);
    EXPECT_EQ(view->viewport_rect().w, 0);
    EXPECT_EQ(view->scroll_offset(), 0);
    EXPECT_TRUE(view->at_bottom());
    EXPECT_EQ(view->measured_height(0), 0);
    EXPECT_EQ(view->measured_height(99), 0);
    EXPECT_EQ(view->measured_count(), 0U);
    EXPECT_EQ(view->content_rows(), 4);
    view->scroll_to(3);
    view->scroll_by(-2);
    view->scroll_to_item(2);
    view->scroll_to_bottom();
    view->set_item_count(4);
    EXPECT_EQ(view->item_count(), 4U);
    view->set_item_height(1);
    EXPECT_EQ(view->item_height(), 1);
    view->set_item_height(0);
    EXPECT_EQ(view->item_height(), 1);
    view->set_item_height(3);
    EXPECT_EQ(view->item_height(), 3);
    EXPECT_EQ(view->content_rows(), 12);
    view->set_variable_height(true);
    EXPECT_TRUE(view->variable_height());
    view->set_variable_height(true);
    EXPECT_TRUE(view->variable_height());
    view->set_variable_height(false);
    view->set_item_renderer([](const size_t) { return element::text("y"); });
    view->set_auto_follow(false);
    EXPECT_FALSE(view->auto_follow());
    view->set_auto_follow(true);
    EXPECT_TRUE(view->auto_follow());
    EXPECT_TRUE(view->on_key(make_key(key_event::type::up)));
    EXPECT_TRUE(view->on_key(make_key(key_event::type::down)));
    EXPECT_TRUE(view->on_key(make_key(key_event::type::page_up)));
    EXPECT_TRUE(view->on_key(make_key(key_event::type::page_down)));
    EXPECT_TRUE(view->on_key(make_key(key_event::type::home)));
    EXPECT_TRUE(view->on_key(make_key(key_event::type::end)));
    EXPECT_FALSE(view->on_key(make_key(key_event::type::escape)));

    view->setup();
    EXPECT_EQ(view->scroll_state().value(), 0);
    view->scroll_to(-5);
    EXPECT_EQ(view->scroll_offset(), 0);
    view->scroll_to_item(3);
    EXPECT_EQ(view->scroll_offset(), 9);
    view->scroll_to_bottom();
    EXPECT_EQ(view->scroll_offset(), 12);
    EXPECT_TRUE(view->auto_follow());
    view->scroll_to(0);
    EXPECT_FALSE(view->auto_follow());
    view->invalidate_heights();
    EXPECT_EQ(view->measured_count(), 0U);
}

TEST(TuiVirtualListComponentTest, ItemHeightChangesAndVariableHeightInvalidation) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    virtual_list_option opt;
    opt.item_count = 3;
    opt.item_height = 1;
    opt.render_item = [](const size_t index) { return element::text(to_string(static_cast<int64_t>(index))); };
    opt.style.height = style::size_hint{style::size_hint::fixed, 4};

    auto view = make_unique<virtual_list_view>(opt);
    virtual_list_view* list = view.get();
    holder.add_child(move(view));
    headless app(&holder, 10, 4);
    app.render();
    EXPECT_EQ(list->item_height(), 1);
    EXPECT_EQ(list->content_rows(), 3);

    list->set_item_height(1);
    EXPECT_EQ(list->item_height(), 1);
    list->set_item_height(3);
    EXPECT_EQ(list->item_height(), 3);
    EXPECT_EQ(list->content_rows(), 9);
    app.tick();
    EXPECT_EQ(list->scroll_offset(), 5);

    list->set_variable_height(true);
    EXPECT_TRUE(list->variable_height());
    EXPECT_EQ(list->measured_count(), 0U);
    list->invalidate_heights();
    EXPECT_EQ(list->measured_count(), 0U);
    app.tick();
    app.tick();
    EXPECT_GE(list->measured_count(), 1U);
    list->set_variable_height(false);
    EXPECT_FALSE(list->variable_height());
}

TEST(TuiVirtualListComponentTest, UpAndPageUpKeysAndUnhandledKeys) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);
    virtual_list_option opt;
    opt.item_count = 20;
    opt.render_item = [](const size_t index) { return element::text(to_string(static_cast<int64_t>(index))); };
    opt.style.height = style::size_hint{style::size_hint::fixed, 4};
    auto view = make_unique<virtual_list_view>(opt);
    virtual_list_view* list = view.get();
    holder.add_child(move(view));
    headless app(&holder, 10, 4);
    app.render();
    list->set_has_focus(true);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::end)));
    EXPECT_EQ(list->scroll_offset(), 16);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(list->scroll_offset(), 15);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::page_up)));
    EXPECT_EQ(list->scroll_offset(), 11);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::home)));
    EXPECT_EQ(list->scroll_offset(), 0);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(list->scroll_offset(), 0);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::page_up)));
    EXPECT_EQ(list->scroll_offset(), 0);
    EXPECT_FALSE(list->on_key(make_key(key_event::type::escape)));
}
