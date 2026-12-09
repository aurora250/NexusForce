#include <NeForce/tui/component/streaming_text.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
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
} // namespace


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
