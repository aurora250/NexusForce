#include <NeForce/tui/component/approve_prompt.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
#include "../tui_snapshot.hpp"
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiApprovePromptTest, DefaultHighlightIsApproveAndEnterConfirms) {
    approve_prompt_option opt;
    opt.title = "Run command?";
    opt.message = "rm -rf build";

    auto view = make_unique<approve_prompt_view>(opt);
    approve_prompt_view* prompt = view.get();

    EXPECT_EQ(prompt->highlighted(), 0);
    EXPECT_TRUE(prompt->on_key(make_key(key_event::type::right)));
    EXPECT_EQ(prompt->highlighted(), 1);
    EXPECT_TRUE(prompt->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(prompt->result(), approve_result::rejected);
}

TEST(TuiApprovePromptTest, DigitKeysDecideDirectly) {
    approve_prompt_option opt;
    opt.always_label = "Always";

    auto view = make_unique<approve_prompt_view>(opt);
    approve_prompt_view* prompt = view.get();

    EXPECT_TRUE(prompt->on_key(make_char(U'3')));
    EXPECT_EQ(prompt->result(), approve_result::approved_always);

    EXPECT_TRUE(prompt->on_key(make_char(U'1')));
    EXPECT_EQ(prompt->result(), approve_result::approved);
}

TEST(TuiApprovePromptTest, EscapeRejectsAndResultStateUpdates) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);
    auto& result = holder.make_state<approve_result>(approve_result::pending);

    approve_prompt_option opt;
    opt.result = &result;

    auto view = make_unique<approve_prompt_view>(opt);
    approve_prompt_view* prompt = view.get();

    EXPECT_TRUE(prompt->on_key(make_key(key_event::type::escape)));
    EXPECT_EQ(result.value(), approve_result::rejected);
}

TEST(TuiApprovePromptTest, RendersPanelWithChoices) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    approve_prompt_option opt;
    opt.title = "Deploy?";
    opt.message = "production";
    opt.width = 24;

    holder.add_child(make_unique<approve_prompt_view>(opt));

    headless app(&holder, 24, 8);
    app.render();

    const string plain = app.plaintext();
    EXPECT_TRUE(plain.view().find("Deploy?"_sv) != string_view::npos);
    EXPECT_TRUE(plain.view().find("Allow"_sv) != string_view::npos);
    EXPECT_TRUE(plain.view().find("Deny"_sv) != string_view::npos);
}

TEST(TuiApprovePromptSnapshotTest, RendersDialogChoices) {
    component_host holder;

    approve_prompt_option opt;
    opt.title = "Run tool: bash";
    opt.message = "This command writes to disk.";
    opt.always_label = "Always";
    opt.width = 36;

    holder.add_child(make_unique<approve_prompt_view>(opt));

    headless app(&holder, 36, 8);
    app.render();
    NEFORCE_EXPECT_SNAPSHOT("approve_prompt", app.plaintext());
}

TEST(TuiApprovePromptTest, RejectDefaultAndNavigationWrap) {
    approve_prompt_option opt;
    opt.default_approve = false;
    approve_prompt_view view(opt);
    EXPECT_EQ(view.highlighted(), 1);
    EXPECT_TRUE(view.on_key(make_key(key_event::type::right)));
    EXPECT_EQ(view.highlighted(), 0);
    EXPECT_TRUE(view.on_key(make_key(key_event::type::left)));
    EXPECT_EQ(view.highlighted(), 1);
    EXPECT_TRUE(view.on_key(make_key(key_event::type::tab)));
    EXPECT_EQ(view.highlighted(), 0);
    EXPECT_TRUE(view.on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(view.result(), approve_result::approved);

    approve_prompt_option three;
    three.always_label = "Always";
    approve_prompt_view view3(three);
    EXPECT_EQ(view3.highlighted(), 0);
    EXPECT_TRUE(view3.on_key(make_key(key_event::type::left)));
    EXPECT_EQ(view3.highlighted(), 2);
    EXPECT_TRUE(view3.on_key(make_key(key_event::type::right)));
    EXPECT_EQ(view3.highlighted(), 0);
    EXPECT_TRUE(view3.on_key(make_key(key_event::type::tab)));
    EXPECT_EQ(view3.highlighted(), 1);
    EXPECT_TRUE(view3.on_key(make_key(key_event::type::tab)));
    EXPECT_EQ(view3.highlighted(), 2);
    EXPECT_TRUE(view3.on_key(make_key(key_event::type::tab)));
    EXPECT_EQ(view3.highlighted(), 0);
}

TEST(TuiApprovePromptTest, PrintableKeyValidationAndModifierGuard) {
    approve_prompt_option opt;
    opt.always_label = "Always";
    approve_prompt_view view(opt);
    EXPECT_FALSE(view.on_key(make_char(U'1', key_modifier::ctrl)));
    EXPECT_EQ(view.result(), approve_result::pending);
    EXPECT_FALSE(view.on_key(make_char(U'0')));
    EXPECT_FALSE(view.on_key(make_char(U'4')));
    EXPECT_FALSE(view.on_key(make_char(U'x')));
    EXPECT_FALSE(view.on_key(make_key(key_event::type::F1)));
    EXPECT_EQ(view.result(), approve_result::pending);
    EXPECT_TRUE(view.on_key(make_char(U'2')));
    EXPECT_EQ(view.result(), approve_result::rejected);
    EXPECT_EQ(view.highlighted(), 1);
    EXPECT_TRUE(view.on_key(make_char(U'3')));
    EXPECT_EQ(view.result(), approve_result::approved_always);
    EXPECT_EQ(view.highlighted(), 2);
}

TEST(TuiApprovePromptTest, MousePressCyclesHighlightAndIgnoresOtherActions) {
    approve_prompt_option opt;
    opt.always_label = "Always";
    approve_prompt_view view(opt);
    mouse_event move;
    move.action = mouse_action::move;
    EXPECT_FALSE(view.on_mouse(move));
    mouse_event press;
    press.action = mouse_action::press;
    press.y = -1;
    EXPECT_FALSE(view.on_mouse(press));
    press.y = 2;
    EXPECT_TRUE(view.on_mouse(press));
    EXPECT_EQ(view.highlighted(), 1);
    EXPECT_TRUE(view.on_mouse(press));
    EXPECT_EQ(view.highlighted(), 2);
    EXPECT_TRUE(view.on_mouse(press));
    EXPECT_EQ(view.highlighted(), 0);
}

TEST(TuiApprovePromptTest, RendersMessageChoicesAndCustomPanelStyle) {
    approve_prompt_option opt;
    opt.title = "Run?";
    opt.message = "details";
    opt.always_label = "Always";
    opt.style.border = style::border::ascii;
    opt.style.width = style::size_hint{style::size_hint::fixed, 15};
    using padding_t = struct style::padding;
    opt.style.padding = padding_t{2, 1, 2, 1};
    opt.default_approve = false;
    approve_prompt_view view(opt);
    EXPECT_TRUE(view.focusable());
    const element el = view.render();
    EXPECT_EQ(el.kind(), element::kind::panel);
    EXPECT_EQ(el.style().border.value(), style::border::ascii);
    EXPECT_EQ(el.style().width.value().value, 15);
    EXPECT_EQ(el.style().padding.value().top, 2);
    ASSERT_EQ(el.children().size(), 1U);
    const element& body = el.children()[0];
    EXPECT_EQ(body.kind(), element::kind::vbox);
    ASSERT_EQ(body.children().size(), 3U);
    EXPECT_EQ(body.children()[0].text(), "Run?");
    EXPECT_TRUE(body.children()[0].style().bold.value_or(false));
    EXPECT_EQ(body.children()[1].kind(), element::kind::rich_text);
    ASSERT_EQ(body.children()[1].spans().size(), 1U);
    EXPECT_EQ(body.children()[1].spans()[0].content, "details");
    const element& choices = body.children()[2];
    EXPECT_EQ(choices.kind(), element::kind::hbox);
    ASSERT_EQ(choices.children().size(), 3U);
    EXPECT_EQ(choices.children()[0].text(), "  Allow  ");
    EXPECT_TRUE(choices.children()[0].style().dim.value_or(false));
    EXPECT_EQ(choices.children()[1].text(), "  Deny  ");
    EXPECT_TRUE(choices.children()[1].style().reverse.value_or(false));
    EXPECT_TRUE(choices.children()[1].style().bold.value_or(false));
    EXPECT_EQ(choices.children()[2].text(), "  Always  ");
    view.set_message("");
    const element el2 = view.render();
    ASSERT_EQ(el2.children().size(), 1U);
    ASSERT_EQ(el2.children()[0].children().size(), 2U);
    const element defaults = approve_prompt_view(approve_prompt_option{}).render();
    EXPECT_EQ(defaults.style().border.value(), style::border::rounded);
    EXPECT_EQ(defaults.style().width.value().mode, style::size_hint::fixed);
    EXPECT_EQ(defaults.style().padding.value().left, 1);
}

TEST(TuiApprovePromptTest, DecideNotifiesCallbackAndFactoryReturnsView) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);
    auto& state = holder.make_state<approve_result>(approve_result::pending);
    approve_prompt_option opt;
    opt.result = &state;
    int decided = 0;
    approve_result last = approve_result::pending;
    opt.on_decide = [&](const approve_result value) {
        ++decided;
        last = value;
    };
    approve_prompt_view view(opt);
    view.decide(approve_result::approved_always);
    EXPECT_EQ(state.value(), approve_result::approved_always);
    EXPECT_EQ(view.result(), approve_result::approved_always);
    EXPECT_EQ(decided, 1);
    EXPECT_EQ(last, approve_result::approved_always);

    approve_prompt_option own_opt;
    approve_prompt_view own(own_opt);
    EXPECT_EQ(own.result(), approve_result::pending);
    own.decide(approve_result::rejected);
    EXPECT_EQ(own.result(), approve_result::rejected);
    auto created = approve_prompt(own_opt);
    ASSERT_NE(created, nullptr);
    EXPECT_TRUE(created->focusable());
}
