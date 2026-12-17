#include <NeForce/tui/component/text_area.hpp>
#include <NeForce/tui/recorder.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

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

TEST(TuiRecorderTest, MarkClearAndEmptyInputHandling) {
    recorder rec("session");
    rec.begin("session", 12, 3);
    rec.record_input(""_sv);
    EXPECT_EQ(rec.input_count(), 0U);
    rec.record_input("x"_sv);
    EXPECT_EQ(rec.input_count(), 1U);
    rec.record_frame("frame\n");
    rec.mark("checkpoint");
    EXPECT_EQ(rec.size(), 4U);
    EXPECT_EQ(rec.name(), "session");
    const string json = rec.serialize();
    EXPECT_NE(json.view().find("\"mark\""_sv), string_view::npos);
    EXPECT_NE(json.view().find("checkpoint"_sv), string_view::npos);
    EXPECT_NE(json.view().find("\"begin\""_sv), string_view::npos);

    rec.clear();
    EXPECT_EQ(rec.size(), 0U);
    EXPECT_EQ(rec.frame_count(), 0U);
    EXPECT_EQ(rec.input_count(), 0U);
    const string empty = rec.serialize();
    EXPECT_EQ(empty.view().find("checkpoint"_sv), string_view::npos);
    EXPECT_EQ(empty.view().find("\"begin\""_sv), string_view::npos);
}

TEST(TuiRecorderTest, ReplayNormalizesTrailingNewlinesAndSkipsMarks) {
    reactor ctx;
    serial_executor s{ctx};
    fixed_root holder;
    holder.content = element::text("x");
    headless app(&holder, 10, 2);
    app.render();

    recorder rec("ok");
    rec.begin("ok", 10, 2);
    rec.mark("checkpoint");
    rec.record_input(""_sv);
    string expected = app.plaintext();
    expected += "\n\n";
    rec.record_frame(expected.view());
    const auto report = recorder::replay(rec.serialize().view(), app);
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(report.events, 3U);
    EXPECT_EQ(report.inputs, 0U);
    EXPECT_EQ(report.frames, 1U);
}

TEST(TuiRecorderTest, ReplayValidatesShapeAndSkipsMalformedEntries) {
    reactor ctx;
    serial_executor s{ctx};
    fixed_root holder;
    holder.content = element::text("x");
    headless app(&holder, 10, 2);
    app.render();

    recorder rec("shape");
    rec.begin("shape");
    rec.clear();
    const auto empty_records = recorder::replay(rec.serialize().view(), app);
    EXPECT_FALSE(empty_records.ok());
    EXPECT_EQ(empty_records.mismatches, 1U);
    EXPECT_EQ(empty_records.mismatch_details.size(), 1U);

    const auto empty_object = recorder::replay("{}"_sv, app);
    EXPECT_FALSE(empty_object.ok());
    EXPECT_EQ(empty_object.mismatches, 1U);

    const auto sparse = recorder::replay(
            "{\"records\":[1,{\"t\":\"in\",\"v\":\"a\"},{\"t\":2,\"v\":\"bad\"}],\"name\":\"x\"}"_sv, app);
    EXPECT_TRUE(sparse.ok());
    EXPECT_EQ(sparse.events, 2U);
    EXPECT_EQ(sparse.inputs, 1U);
    EXPECT_EQ(sparse.frames, 0U);
}
