#include <NeForce/tui/component/streaming_text.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiStreamingTextTest, AppendIsCoalescedUntilCommit) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto view = make_unique<streaming_text_view>();
    streaming_text_view* stream = view.get();
    holder.add_child(move(view));

    stream->append("hello"_sv);
    EXPECT_TRUE(stream->pending());
    EXPECT_EQ(stream->text(), "");

    stream->append(" world"_sv);
    stream->commit();
    EXPECT_FALSE(stream->pending());
    EXPECT_EQ(stream->text(), "hello world");
}

TEST(TuiStreamingTextTest, AnimationCommitsPendingChunks) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto view = make_unique<streaming_text_view>();
    streaming_text_view* stream = view.get();
    holder.add_child(move(view));

    stream->append("tok"_sv);
    stream->on_animation(16);
    EXPECT_EQ(stream->text(), "tok");

    stream->clear();
    EXPECT_EQ(stream->text(), "");
}

TEST(TuiStreamingTextTest, RenderShowsCommittedText) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto view = make_unique<streaming_text_view>();
    streaming_text_view* stream = view.get();
    holder.add_child(move(view));

    headless app(&holder, 12, 2);
    stream->append("abc"_sv);
    stream->commit();
    app.tick();

    EXPECT_EQ(app.plaintext(), "abc");
}

TEST(TuiStreamingTextTest, UnmountedViewIsSafeBeforeSetup) {
    streaming_text_option opt;
    opt.max_bytes = 4;
    auto view = streaming_text(opt);
    auto* stream = static_cast<streaming_text_view*>(view.get());
    EXPECT_EQ(stream->text(), "");
    EXPECT_EQ(stream->render().kind(), element::kind::empty);
    stream->append("abc"_sv);
    EXPECT_TRUE(stream->pending());
    stream->commit();
    EXPECT_EQ(stream->text(), "");
    EXPECT_TRUE(stream->pending());
    stream->clear();
    EXPECT_FALSE(stream->pending());
    EXPECT_EQ(stream->text(), "");
}

TEST(TuiStreamingTextTest, TruncatesPendingAndCommittedTextToMaxBytes) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);
    streaming_text_option opt;
    opt.max_bytes = 4;
    auto view = make_unique<streaming_text_view>(opt);
    streaming_text_view* stream = view.get();
    holder.add_child(move(view));

    stream->append(""_sv);
    EXPECT_FALSE(stream->pending());
    stream->append("abcdef"_sv);
    stream->commit();
    EXPECT_EQ(stream->text(), "cdef");
    stream->append("ghij"_sv);
    stream->commit();
    EXPECT_EQ(stream->text(), "ghij");

    streaming_text_option single;
    single.max_bytes = 0;
    auto tiny_view = make_unique<streaming_text_view>(single);
    streaming_text_view* tiny = tiny_view.get();
    host_root holder2;
    holder2.bind(s, ctx);
    holder2.add_child(move(tiny_view));
    tiny->append("xyz"_sv);
    tiny->commit();
    EXPECT_EQ(tiny->text(), "z");
}

TEST(TuiStreamingTextTest, RenderSetsOwnerAndStyleWrap) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);
    streaming_text_option opt;
    opt.wrap = style::wrap_mode::none;
    auto view = make_unique<streaming_text_view>(opt);
    streaming_text_view* stream = view.get();
    holder.add_child(move(view));
    stream->append("hello"_sv);
    stream->commit();
    const element el = stream->render();
    EXPECT_EQ(el.kind(), element::kind::text);
    EXPECT_EQ(el.text(), "hello");
    EXPECT_EQ(el.owner(), stream);
    EXPECT_EQ(el.wrap_mode(), style::wrap_mode::none);
    EXPECT_EQ(stream->text_state().value(), "hello");
}
