#include <NeForce/core/async/future/adapters.hpp>
#include <gtest/gtest.h>
using namespace neforce;
#ifdef NEFORCE_STANDARD_20

TEST(Adapters, AsFutureMapsValue) {
    auto operation = make_task([]() -> task<int> { co_return 5; });
    auto result = as_future(move(operation));
    EXPECT_EQ(result.get(), 5);
}

TEST(Adapters, AsFutureMapsResultErrorToException) {
    auto operation = make_task([]() -> task<result<int>> { co_return neforce::unexpected(errc::invalid_argument); });
    auto result = as_future(move(operation));
    EXPECT_THROW(static_cast<void>(result.get()), system_exception);
}

TEST(Adapters, FromFutureProducesTask) {
    promise<int> source;
    auto result = source.get_future();
    source.set_value(9);
    auto operation = from_future(move(result));
    EXPECT_EQ(sync_wait(move(operation)), 9);
}

TEST(Adapters, FromFutureCompletesAsynchronously) {
    promise<int> source;
    auto result = source.get_future();
    auto operation = from_future(move(result));

    thread producer([&source] {
        this_thread::sleep_for(milliseconds(10));
        source.set_value(17);
    });
    EXPECT_EQ(sync_wait(move(operation)), 17);
    producer.join();
}

TEST(Adapters, AsCallbackDeliversValue) {
    int value = 0;
    error_code error{};
    auto operation = make_task([]() -> task<int> { co_return 11; });
    as_callback(move(operation), function<void(error_code, int)>{[&](error_code ec, int result) {
                    error = ec;
                    value = result;
                }});
    EXPECT_FALSE(error);
    EXPECT_EQ(value, 11);
}

TEST(Adapters, AsCallbackDeliversResultError) {
    error_code error{};
    auto operation = make_task([]() -> task<result<int>> { co_return neforce::unexpected(errc::timed_out); });
    as_callback(move(operation), function<void(error_code, int)>{[&](error_code ec, int /*unused*/) { error = ec; }});
    EXPECT_EQ(error, errc::timed_out);
}

TEST(Adapters, AsCallbackVoidCompletes) {
    bool called = false;
    error_code error{};
    auto operation = make_task([]() -> task<void> { co_return; });
    as_callback(move(operation), function<void(error_code)>{[&](error_code ec) {
                    error = ec;
                    called = true;
                }});
    EXPECT_TRUE(called);
    EXPECT_FALSE(error);
}

#endif
