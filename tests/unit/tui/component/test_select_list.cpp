#include <NeForce/tui/component/select_list.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
#include "../tui_snapshot.hpp"
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct host_root : component<> {
        element render() override {
            if (child_count() == 0) {
                return element::empty();
            }
            elements parts;
            for (size_t i = 0; i < child_count(); ++i) {
                parts.push_back(child_at(i)->render());
            }
            return element::vbox(move(parts));
        }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }

        void bind(serial_executor& s, reactor& c) {
            strand_ = &s;
            ctx_ = &c;
        }
    };

    key_event make_key(const key_event::type type, const key_modifier mods = key_modifier::none) {
        key_event e;
        e.key = type;
        e.mods = mods;
        return e;
    }

    key_event make_char(const char32_t ch, const key_modifier mods = key_modifier::none) {
        key_event e;
        e.key = key_event::type::printable;
        e.cp = codepoint{ch};
        e.mods = mods;
        return e;
    }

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


TEST(TuiSelectListTest, FilterNarrowsMatches) {
    select_list_option opt;
    opt.items = {"alpha", "beta", "gamma"};
    opt.filterable = true;

    auto view = make_unique<select_list_view>(opt);
    select_list_view* list = view.get();

    EXPECT_EQ(list->matches().size(), 3U);

    EXPECT_TRUE(list->on_key(make_char(U'a')));
    EXPECT_EQ(list->filter(), "a");
    EXPECT_EQ(list->matches().size(), 3U);

    EXPECT_TRUE(list->on_key(make_char(U'm')));
    EXPECT_EQ(list->matches().size(), 1U);
    EXPECT_EQ(list->matches()[0], "gamma");
    EXPECT_EQ(list->selected_index(), 2);
}

TEST(TuiSelectListTest, MoveAndConfirmReportOriginalIndex) {
    select_list_option opt;
    opt.items = {"alpha", "beta", "gamma"};
    int picked = -1;
    opt.on_select = [&picked](const int index) { picked = index; };

    auto view = make_unique<select_list_view>(opt);
    select_list_view* list = view.get();

    EXPECT_TRUE(list->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(list->selected_position(), 1);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(picked, 1);

    EXPECT_TRUE(list->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(list->selected_position(), 0);
    EXPECT_TRUE(list->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(list->selected_position(), 2);
}

TEST(TuiSelectListTest, EscapeClearsFilterBeforeCancelling) {
    select_list_option opt;
    opt.items = {"alpha", "beta"};
    bool cancelled = false;
    opt.on_cancel = [&cancelled] { cancelled = true; };

    auto view = make_unique<select_list_view>(opt);
    select_list_view* list = view.get();

    list->on_key(make_char(U'b'));
    EXPECT_EQ(list->filter(), "b");

    EXPECT_TRUE(list->on_key(make_key(key_event::type::escape)));
    EXPECT_EQ(list->filter(), "");
    EXPECT_FALSE(cancelled);

    EXPECT_TRUE(list->on_key(make_key(key_event::type::escape)));
    EXPECT_TRUE(cancelled);
}

TEST(TuiSelectListTest, RendersSelectedRow) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    select_list_option opt;
    opt.items = {"one", "two"};
    opt.visible_rows = 2;
    opt.filterable = false;

    auto view = make_unique<select_list_view>(opt);
    holder.add_child(move(view));

    headless app(&holder, 8, 4);
    app.render();

    ASSERT_EQ(app.frame().fast_cell_at(0, 0).character, "o");
    EXPECT_TRUE(app.frame().fast_cell_at(0, 0).inverted);
    EXPECT_FALSE(app.frame().fast_cell_at(0, 1).inverted);
}

TEST(TuiSelectListTest, SelectionStaysVisibleWhenMovingBeyondViewport) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    select_list_option opt;
    opt.items = {"i0", "i1", "i2", "i3", "i4", "i5"};
    opt.visible_rows = 2;
    opt.filterable = false;

    auto view = make_unique<select_list_view>(opt);
    select_list_view* list = view.get();
    holder.add_child(move(view));

    headless app(&holder, 8, 2);
    app.render();
    EXPECT_EQ(app.frame().fast_cell_at(0, 0).character, "i");

    list->on_key(make_key(key_event::type::end));
    app.tick();
    EXPECT_EQ(list->selected_position(), 5);
    EXPECT_EQ(app.frame().fast_cell_at(0, 0).character, "i");
    EXPECT_EQ(app.frame().fast_cell_at(1, 0).character, "4");
    EXPECT_EQ(app.frame().fast_cell_at(0, 1).character, "i");
    EXPECT_EQ(app.frame().fast_cell_at(1, 1).character, "5");
    EXPECT_TRUE(app.frame().fast_cell_at(0, 1).inverted);
}

TEST(TuiSelectListTest, EmptyMatchShowsPlaceholder) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    select_list_option opt;
    opt.items = {"alpha"};
    opt.filterable = true;
    opt.empty_text = "none";

    auto view = make_unique<select_list_view>(opt);
    select_list_view* list = view.get();
    holder.add_child(move(view));

    headless app(&holder, 12, 3);
    app.render();
    list->on_key(make_char(U'z'));
    app.tick();

    EXPECT_TRUE(app.plaintext().view().find("none"_sv) != string_view::npos);
}

TEST(TuiSelectListSnapshotTest, RendersFilterAndSelection) {
    component_host holder;

    select_list_option opt;
    opt.items = {"/help", "/clear", "/compact", "/model", "/review"};
    opt.visible_rows = 4;
    opt.on_change = nullptr;

    auto view = make_unique<select_list_view>(opt);
    select_list_view* list = view.get();
    holder.add_child(move(view));

    headless app(&holder, 18, 5);
    app.render();
    list->on_key(key_event{key_event::type::printable, codepoint{static_cast<char32_t>('c')}, key_modifier::none});
    app.tick();

    NEFORCE_EXPECT_SNAPSHOT("select_list_filtered", app.plaintext());
}
