#include <NeForce/tui/component/slider.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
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


TEST(TuiSliderTest, RendersLabelAndBar) {
    int value = 5;
    slider_options opt;
    opt.label = "level";
    opt.value = &value;
    opt.min_value = 0;
    opt.max_value = 10;

    auto comp = slider(opt);
    const element el = comp->render();

    ASSERT_EQ(el.kind(), element::kind::hbox);
    ASSERT_EQ(el.children().size(), 2U);
    EXPECT_EQ(el.children()[0].text(), "level ");
    EXPECT_EQ(el.children()[1].text(), "[========        ] 5");
}

TEST(TuiSliderTest, EmptyBarAtMinimum) {
    int value = 0;
    slider_options opt;
    opt.value = &value;
    opt.min_value = 0;
    opt.max_value = 10;

    const element el = slider(opt)->render();
    EXPECT_EQ(el.children()[1].text(), "[                ] 0");
}

TEST(TuiSliderTest, FullBarAtMaximum) {
    int value = 10;
    slider_options opt;
    opt.value = &value;
    opt.min_value = 0;
    opt.max_value = 10;

    const element el = slider(opt)->render();
    EXPECT_EQ(el.children()[1].text(), "[================] 10");
}

TEST(TuiSliderTest, NonZeroMinimumIsRespected) {
    int value = 15;
    slider_options opt;
    opt.value = &value;
    opt.min_value = 10;
    opt.max_value = 20;

    const element el = slider(opt)->render();
    EXPECT_EQ(el.children()[1].text(), "[========        ] 15");
}

TEST(TuiSliderTest, DegenerateRangeDoesNotDivideByZero) {
    int value = 5;
    slider_options opt;
    opt.value = &value;
    opt.min_value = 5;
    opt.max_value = 5;

    const element el = slider(opt)->render();
    EXPECT_EQ(el.children()[1].text(), "[                ] 5");
}

TEST(TuiSliderTest, NullValueRendersErrorText) {
    slider_options opt;
    opt.label = "broken";

    auto comp = slider(opt);
    const element el = comp->render();

    EXPECT_EQ(el.kind(), element::kind::text);
    EXPECT_NE(el.text().find("error"), string::npos);
}

TEST(TuiSliderTest, RightAndUpIncreaseValue) {
    int value = 5;
    slider_options opt;
    opt.value = &value;
    opt.min_value = 0;
    opt.max_value = 10;

    auto comp = slider(opt);
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::right)));
    EXPECT_EQ(value, 6);
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(value, 7);
}

TEST(TuiSliderTest, LeftAndDownDecreaseValue) {
    int value = 5;
    slider_options opt;
    opt.value = &value;
    opt.min_value = 0;
    opt.max_value = 10;

    auto comp = slider(opt);
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::left)));
    EXPECT_EQ(value, 4);
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(value, 3);
}

TEST(TuiSliderTest, IncrementIsApplied) {
    int value = 0;
    slider_options opt;
    opt.value = &value;
    opt.min_value = 0;
    opt.max_value = 100;
    opt.increment = 25;

    auto comp = slider(opt);
    comp->on_key(make_key(key_event::type::right));
    EXPECT_EQ(value, 25);
}

TEST(TuiSliderTest, ClampsAtMaximum) {
    int value = 9;
    slider_options opt;
    opt.value = &value;
    opt.min_value = 0;
    opt.max_value = 10;
    opt.increment = 5;

    auto comp = slider(opt);
    comp->on_key(make_key(key_event::type::right));
    EXPECT_EQ(value, 10);
}

TEST(TuiSliderTest, ClampsAtMinimum) {
    int value = 2;
    slider_options opt;
    opt.value = &value;
    opt.min_value = 0;
    opt.max_value = 10;
    opt.increment = 5;

    auto comp = slider(opt);
    comp->on_key(make_key(key_event::type::left));
    EXPECT_EQ(value, 0);
}

TEST(TuiSliderTest, UnrelatedKeysAreNotConsumed) {
    int value = 5;
    slider_options opt;
    opt.value = &value;
    opt.min_value = 0;
    opt.max_value = 10;

    auto comp = slider(opt);
    EXPECT_FALSE(comp->on_key(make_key(key_event::type::enter)));
    EXPECT_FALSE(comp->on_key(make_printable('a')));
    EXPECT_EQ(value, 5);
}

TEST(TuiSliderTest, NullValueRejectsKeys) {
    slider_options opt;
    auto comp = slider(opt);

    EXPECT_FALSE(comp->on_key(make_key(key_event::type::right)));
}

TEST(TuiSliderTest, IsFocusable) {
    slider_options opt;
    EXPECT_TRUE(slider(opt)->focusable());
}
