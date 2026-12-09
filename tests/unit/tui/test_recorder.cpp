#include <NeForce/tui/component/text_area.hpp>
#include <NeForce/tui/recorder.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct fixed_root : component<> {
        element content = element::empty();

        element render() override { return content; }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };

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
} // namespace


TEST(TuiRecorderTest, RoundTripsSessionThroughJson) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string());
    text_area_option opt;
    opt.text = &text;
    auto view = make_unique<text_area_view>(opt);
    holder.add_child(move(view));

    recorder rec("session");
    rec.begin("session", 20, 4);

    headless app(&holder, 20, 4);
    app.set_recorder(&rec);
    app.render();

    // The Tab that establishes focus is itself recorded, so replay reproduces it.
    app.feed("\t");
    app.tick();
    app.feed("abc");
    app.tick();
    app.render();
    app.feed("\x7f");
    app.tick();
    app.render();

    EXPECT_GT(rec.size(), 0U);
    EXPECT_GT(rec.frame_count(), 2U);

    const string json = rec.serialize();
    EXPECT_NE(json.view().find("\"records\""_sv), string_view::npos);

    host_root holder2;
    holder2.bind(s, ctx);
    auto& text2 = holder2.make_state<string>(string());
    text_area_option opt2;
    opt2.text = &text2;
    holder2.add_child(make_unique<text_area_view>(opt2));

    headless app2(&holder2, 20, 4);
    app2.render();

    const auto report = recorder::replay(json.view(), app2);
    const auto raw = (report.mismatch_details.empty() ? string() : report.mismatch_details.front());
    EXPECT_TRUE(report.ok()) << raw.data();
    EXPECT_GT(report.frames, 2U);
    EXPECT_EQ(text2.value(), "ab");
}

TEST(TuiRecorderTest, DetectsFrameMismatch) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);
    auto& text = holder.make_state<string>(string("x"));
    text_area_option opt;
    opt.text = &text;
    holder.add_child(make_unique<text_area_view>(opt));

    headless app(&holder, 20, 4);
    app.render();

    recorder rec("bad");
    rec.begin("bad");
    rec.record_frame("this frame never existed");
    const auto report = recorder::replay(rec.serialize().view(), app);
    EXPECT_FALSE(report.ok());
    EXPECT_EQ(report.mismatches, 1U);
    EXPECT_EQ(report.mismatch_events.size(), 1U);
}

TEST(TuiRecorderTest, RejectsMalformedJson) {
    reactor ctx;
    serial_executor s{ctx};
    fixed_root holder;
    holder.content = element::text("x");

    headless app(&holder, 20, 4);
    app.render();

    const auto report = recorder::replay("{not json"_sv, app);
    EXPECT_FALSE(report.ok());
    EXPECT_EQ(report.mismatch_details.size(), 1U);
}
