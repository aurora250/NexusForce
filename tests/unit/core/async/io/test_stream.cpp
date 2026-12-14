#include <NeForce/core/async/coroutine/compose.hpp>
#include <NeForce/core/async/io/stream.hpp>
#include <helper/async.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    class instant_stream final : public stream {
    public:
        task<result<size_t>> async_read_some(memory_view<char>, cancellation_slot /*unused*/ = {}) override {
            co_return 7;
        }

        task<result<size_t>> async_write_some(memory_view<const char>, cancellation_slot /*unused*/ = {}) override {
            co_return 7;
        }
    };

    class stalled_stream final : public stream {
    public:
        task<result<size_t>> async_read_some(memory_view<char>, cancellation_slot /*unused*/ = {}) override {
            co_await sleep_for(seconds(30));
            sleep_resumed_ = true;
            co_return 0;
        }

        NEFORCE_NODISCARD bool sleep_resumed() const noexcept { return sleep_resumed_; }

        task<result<size_t>> async_write_some(memory_view<const char>, cancellation_slot /*unused*/ = {}) override {
            co_await sleep_for(seconds(30));
            co_return 0;
        }

    private:
        bool sleep_resumed_{false};
    };
} // namespace


TEST(AsyncTimeoutTest, CompletesBeforeTimeoutRunsHandlerOnce) {
    reactor ctx;
    instant_stream stream;

    const auto outcome = test::run(ctx, timeout(stream.async_read_some(memory_view<char>{}), milliseconds(50)));
    ASSERT_TRUE(outcome);
    ASSERT_TRUE(*outcome);
    EXPECT_EQ(**outcome, 7u);
}

TEST(AsyncTimeoutTest, TimesOutAndReportsTimedOut) {
    reactor ctx;
    stalled_stream stream;

    const auto outcome = test::run(ctx, timeout(stream.async_read_some(memory_view<char>{}), milliseconds(5)));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error(), errc::timed_out);
    EXPECT_TRUE(stream.sleep_resumed());
}

TEST(AsyncTimeoutTest, ImmediateWriteCompletesWithValue) {
    reactor ctx;
    instant_stream stream;
    const auto result = test::run(ctx, timeout(stream.async_write_some(memory_view<const char>{}), milliseconds(50)));
    ASSERT_TRUE(result);
    ASSERT_TRUE(*result);
    EXPECT_EQ(**result, 7u);
}
