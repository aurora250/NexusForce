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

    class fast_stream final : public stream {
    public:
        task<result<size_t>> async_read_some(memory_view<char>, cancellation_slot /*unused*/ = {}) override {
            ++async_read_calls;
            co_return 0;
        }

        task<result<size_t>> async_write_some(memory_view<const char>, cancellation_slot /*unused*/ = {}) override {
            ++async_write_calls;
            co_return 0;
        }

        result<size_t> try_read_some(memory_view<char> buffer) override {
            ++try_read_calls;
            const size_t count = buffer.size() < 4 ? buffer.size() : 4;
            for (size_t i = 0; i < count; ++i) {
                buffer[i] = 'r';
            }
            return count;
        }

        result<size_t> try_write_some(memory_view<const char> buffer) override {
            ++try_write_calls;
            return buffer.size() < 4 ? buffer.size() : 4;
        }

        int try_read_calls{0};
        int try_write_calls{0};
        int async_read_calls{0};
        int async_write_calls{0};
    };

    class partial_stream final : public stream {
    public:
        task<result<size_t>> async_read_some(memory_view<char>, cancellation_slot /*unused*/ = {}) override {
            co_return 0;
        }

        task<result<size_t>> async_write_some(memory_view<const char> buffer,
                                              cancellation_slot /*unused*/ = {}) override {
            ++async_write_calls;
            co_return buffer.size() < 4 ? buffer.size() : 4;
        }

        result<size_t> try_write_some(memory_view<const char> buffer) override {
            if (try_write_calls++ == 0) {
                return buffer.size() < 4 ? buffer.size() : 4;
            }
            return neforce::unexpected(make_error_code(errc::operation_would_block));
        }

        int try_write_calls{0};
        int async_write_calls{0};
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

TEST(AsyncStreamApi, WriteAllAcrossPartialWrites) {
    reactor ctx;
    instant_stream stream;
    char data[14]{};
    const auto result = test::run(ctx, async_write(stream, memory_view<const char>(data, sizeof(data))));
    ASSERT_TRUE(result);
    ASSERT_TRUE(*result);
    EXPECT_EQ(*result, sizeof(data));
}

TEST(AsyncStreamApi, ReadAllAcrossPartialReads) {
    reactor ctx;
    instant_stream stream;
    char data[14]{};
    const auto result = test::run(ctx, async_read(stream, memory_view<char>(data, sizeof(data))));
    ASSERT_TRUE(result);
    ASSERT_TRUE(*result);
    EXPECT_EQ(*result, sizeof(data));
}

TEST(AsyncTimeoutTest, TwoArgWritePropagatesCancel) {
    reactor ctx;
    stalled_stream stream;
    char data[14]{};
    const auto result =
            test::run(ctx, timeout(async_write(stream, memory_view<const char>(data, sizeof(data))), milliseconds(5)));
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), errc::timed_out);
}

TEST(AsyncStreamApi, FastPathAvoidsAsyncSome) {
    reactor ctx;
    fast_stream stream;
    char data[14]{};
    const auto written = test::run(ctx, async_write(stream, memory_view<const char>(data, sizeof(data))));
    ASSERT_TRUE(written);
    ASSERT_TRUE(*written);
    EXPECT_EQ(*written, sizeof(data));
    EXPECT_EQ(stream.try_write_calls, 4);
    EXPECT_EQ(stream.async_write_calls, 0);

    const auto read = test::run(ctx, async_read(stream, memory_view<char>(data, sizeof(data))));
    ASSERT_TRUE(read);
    ASSERT_TRUE(*read);
    EXPECT_EQ(*read, sizeof(data));
    EXPECT_EQ(stream.try_read_calls, 4);
    EXPECT_EQ(stream.async_read_calls, 0);
}

TEST(AsyncStreamApi, FastPathFallsBackOnWouldBlock) {
    reactor ctx;
    partial_stream stream;
    char data[8]{};
    const auto written = test::run(ctx, async_write(stream, memory_view<const char>(data, sizeof(data))));
    ASSERT_TRUE(written);
    ASSERT_TRUE(*written);
    EXPECT_EQ(*written, sizeof(data));
    EXPECT_EQ(stream.try_write_calls, 2);
    EXPECT_EQ(stream.async_write_calls, 1);
}
