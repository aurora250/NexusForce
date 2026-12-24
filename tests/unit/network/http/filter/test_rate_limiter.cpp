#include <NeForce/network/http/filter/rate_limiter.hpp>
#include <NeForce/network/http/filter/redis_rate_limiter.hpp>
#include <gtest/gtest.h>
#include "../../../../helper/http_helpers.hpp"
using namespace neforce;
using namespace neforce::http;
using neforce::test::make_request;

namespace {
    class scripted_rate_transport final : public redis_transport {
    public:
        explicit scripted_rate_transport(redis_endpoint endpoint) :
        endpoint_(move(endpoint)) {}

        NEFORCE_NODISCARD const redis_endpoint& endpoint() const noexcept override { return endpoint_; }
        bool connect(string& /*error*/) override {
            ++connect_attempts;
            if (connect_fails) {
                return false;
            }
            connected_ = true;
            return true;
        }
        void disconnect() noexcept override { connected_ = false; }
        NEFORCE_NODISCARD bool connected() const noexcept override { return connected_; }
        redis_reply execute(const vector<string>& args) override {
            last_args = args;
            return reply;
        }

        redis_reply reply;

    private:
        redis_endpoint endpoint_;
        bool connected_ = false;

    public:
        vector<string> last_args;
        int connect_attempts = 0;
        bool connect_fails = false;
    };
} // namespace


class TokenBucketTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TokenBucketTest, InitialTokensEqualBurst) {
    token_bucket bucket(10.0, 20.0);
    EXPECT_DOUBLE_EQ(bucket.tokens, 20.0);
}

TEST_F(TokenBucketTest, ConsumeExhaustsTokens) {
    token_bucket bucket(10.0, 5.0);
    uint64_t now = 1000000;
    for (int i = 0; i < 5; ++i) {
        EXPECT_TRUE(bucket.try_consume(now));
    }
    EXPECT_FALSE(bucket.try_consume(now));
}

TEST_F(TokenBucketTest, TryConsumeFailsWhenBelowThreshold) {
    token_bucket bucket(10.0, 0.5);
    uint64_t now = 1000000;
    EXPECT_FALSE(bucket.try_consume(now));
}

TEST_F(TokenBucketTest, RefillAddsTokensOverTime) {
    token_bucket bucket(10.0, 1.0);
    bucket.last_refill = 1000000;
    uint64_t now = 1000000;

    EXPECT_TRUE(bucket.try_consume(now));
    EXPECT_FALSE(bucket.try_consume(now));

    uint64_t later = now + 100;
    EXPECT_TRUE(bucket.try_consume(later));
    EXPECT_FALSE(bucket.try_consume(later));
}

TEST_F(TokenBucketTest, RefillCappedAtCapacity) {
    token_bucket bucket(1000.0, 5.0);
    uint64_t now = 1000000;
    uint64_t later = now + 1000;
    EXPECT_TRUE(bucket.try_consume(later));
    int consumed = 1;
    while (bucket.try_consume(later)) {
        ++consumed;
    }
    EXPECT_LE(consumed, 5);
}

TEST_F(TokenBucketTest, SameTimeRefillIsNoop) {
    token_bucket bucket(10.0, 2.0);
    uint64_t now = 1000000;
    EXPECT_TRUE(bucket.try_consume(now));
    EXPECT_TRUE(bucket.try_consume(now));
    EXPECT_FALSE(bucket.try_consume(now));
}

class TokenBucketLimiterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TokenBucketLimiterTest, AllowCreatesBucket) {
    token_bucket_limiter limiter;
    limiter.set_default_rate(10.0);
    limiter.set_default_burst(20.0);

    EXPECT_EQ(limiter.size(), 0u);
    EXPECT_TRUE(limiter.allow("192.168.1.1"));
    EXPECT_EQ(limiter.size(), 1u);
}

TEST_F(TokenBucketLimiterTest, IndependentKeys) {
    token_bucket_limiter limiter;
    limiter.set_default_rate(1.0);
    limiter.set_default_burst(1.0);

    EXPECT_TRUE(limiter.allow("192.168.1.1"));
    EXPECT_TRUE(limiter.allow("192.168.1.2"));
    EXPECT_EQ(limiter.size(), 2u);

    EXPECT_FALSE(limiter.allow("192.168.1.1"));
    EXPECT_FALSE(limiter.allow("192.168.1.2"));
}

TEST_F(TokenBucketLimiterTest, DefaultRateUsedWhenRateZero) {
    token_bucket_limiter limiter;
    limiter.set_default_rate(100.0);
    limiter.set_default_burst(100.0);

    EXPECT_TRUE(limiter.allow("test", 0.0, 0.0));
}

TEST_F(TokenBucketLimiterTest, CustomRateOverridesDefault) {
    token_bucket_limiter limiter;
    limiter.set_default_rate(100.0);
    limiter.set_default_burst(100.0);

    EXPECT_TRUE(limiter.allow("test", 1.0, 1.0));
    EXPECT_FALSE(limiter.allow("test", 1.0, 1.0));
}

TEST_F(TokenBucketLimiterTest, CleanupExpiredRemovesOldBuckets) {
    token_bucket_limiter limiter;
    limiter.set_default_rate(10.0);
    limiter.set_default_burst(10.0);

    limiter.allow("key1");
    limiter.allow("key2");
    EXPECT_EQ(limiter.size(), 2u);

    this_thread::sleep_for(milliseconds{1});

    limiter.cleanup_expired(seconds{0});
    EXPECT_EQ(limiter.size(), 0u);
}

TEST_F(TokenBucketLimiterTest, BucketExhaustionRejects) {
    token_bucket_limiter limiter;
    limiter.set_default_rate(1.0);
    limiter.set_default_burst(1.0);

    EXPECT_TRUE(limiter.allow("key1"));
    EXPECT_FALSE(limiter.allow("key1"));
}

class TokenBucketFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TokenBucketFilterTest, DisabledFilterBypasses) {
    token_bucket_filter filter;
    filter.enabled = false;

    http_request req;
    http_response resp;

    EXPECT_TRUE(filter.pre_filter(req, resp));
    EXPECT_NE(static_cast<uint16_t>(resp.status), 429u);
}

TEST_F(TokenBucketFilterTest, EmptyClientIpBypasses) {
    token_bucket_filter filter;
    filter.enabled = true;
    filter.default_rate = 1.0;
    filter.default_burst = 1.0;

    http_request req;
    http_response resp;

    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST_F(TokenBucketFilterTest, RateLimitedRequestReturns429) {
    token_bucket_filter filter;
    filter.enabled = true;
    filter.default_rate = 1.0;
    filter.default_burst = 1.0;

    http_request req;
    req.set_header("X-Real-IP", "10.0.0.1");
    http_response resp;

    EXPECT_TRUE(filter.pre_filter(req, resp));

    http_response resp2;
    EXPECT_FALSE(filter.pre_filter(req, resp2));
    EXPECT_EQ(static_cast<uint16_t>(resp2.status), 429u);
    EXPECT_EQ(resp2.status_message, "Too Many Requests");
    EXPECT_FALSE(resp2.body.empty());
}

TEST_F(TokenBucketFilterTest, PerRouteKeyIncludesPath) {
    token_bucket_filter filter;
    filter.enabled = true;
    filter.per_route = true;
    filter.default_rate = 1.0;
    filter.default_burst = 1.0;

    http_request req;
    req.set_header("X-Real-IP", "10.0.0.1");

    req.path = "/api/a";
    http_response resp1;
    EXPECT_TRUE(filter.pre_filter(req, resp1));

    req.path = "/api/b";
    http_response resp2;
    EXPECT_TRUE(filter.pre_filter(req, resp2));
}

TEST_F(TokenBucketFilterTest, RetryAfterHeaderSet) {
    token_bucket_filter filter;
    filter.enabled = true;
    filter.default_rate = 1.0;
    filter.default_burst = 1.0;

    http_request req;
    req.set_header("X-Real-IP", "10.0.0.2");
    http_response resp;
    filter.pre_filter(req, resp);

    http_response resp2;
    filter.pre_filter(req, resp2);
    EXPECT_EQ(resp2.header("Retry-After"), "1");
}

TEST_F(TokenBucketFilterTest, CleanupExpiredDelegatesToLimiter) {
    token_bucket_filter filter;
    filter.enabled = true;
    filter.default_rate = 100.0;
    filter.default_burst = 100.0;

    http_request req;
    req.set_header("X-Real-IP", "10.0.0.3");
    http_response resp;
    filter.pre_filter(req, resp);

    filter.cleanup_expired(seconds{0});
    SUCCEED();
}

TEST(RateLimitStandards, DirectRemoteAddressIsUsedAndXffUntrusted) {
    token_bucket_filter filter(0.0001, 1.0);

    auto first = make_request(http_method::GET(), "/api");
    first.remote_address = "10.0.0.1";
    first.set_header("X-Forwarded-For", "203.0.113.9");
    http_response first_response;
    EXPECT_TRUE(filter.pre_filter(first, first_response));

    auto second = make_request(http_method::GET(), "/api");
    second.remote_address = "10.0.0.1";
    second.set_header("X-Forwarded-For", "203.0.113.10");
    http_response second_response;
    EXPECT_FALSE(filter.pre_filter(second, second_response));
    EXPECT_EQ(static_cast<uint16_t>(second_response.status), 429u);
}

TEST(RateLimitStandards, EmptyRemoteAddressUsesUnknownBucket) {
    token_bucket_filter filter(0.0001, 1.0);

    auto first = make_request(http_method::GET(), "/api");
    first.remote_address.clear();
    first.set_header("X-Forwarded-For", "203.0.113.9");
    http_response first_response;
    EXPECT_TRUE(filter.pre_filter(first, first_response));

    auto second = make_request(http_method::GET(), "/api");
    second.remote_address.clear();
    second.set_header("X-Forwarded-For", "203.0.113.10");
    http_response second_response;
    EXPECT_FALSE(filter.pre_filter(second, second_response));
}

TEST(RateLimitStandards, RetryAfterFollowsTokenRate) {
    token_bucket_filter slow_rate(0.5, 1.0);
    auto first = make_request(http_method::GET(), "/slow");
    http_response first_response;
    EXPECT_TRUE(slow_rate.pre_filter(first, first_response));

    auto second = make_request(http_method::GET(), "/slow");
    http_response second_response;
    EXPECT_FALSE(slow_rate.pre_filter(second, second_response));
    EXPECT_EQ(second_response.header("Retry-After"), "2");
}

TEST(RateLimitStandards, HighRateRetryAfterIsOneSecond) {
    token_bucket bucket(10.0, 1.0);
    bucket.last_refill = 1000000;
    EXPECT_TRUE(bucket.try_consume(1000000));
    milliseconds retry_ms = 0;
    EXPECT_FALSE(bucket.try_consume(1000000, nullptr, &retry_ms));
    EXPECT_EQ((retry_ms.count() + 999U) / 1000U, 1U);
}

TEST(RateLimitStandards, UserKeyHookAndHeaders) {
    token_bucket_filter filter(0.0001, 1.0);
    filter.emit_rate_limit_headers = true;
    filter.user_key_resolver = [](const http_request& request) { return string(request.header("X-User-Id")); };

    auto first = make_request(http_method::GET(), "/user");
    first.remote_address = "10.0.0.1";
    first.set_header("X-User-Id", "user-1");
    http_response first_response;
    EXPECT_TRUE(filter.pre_filter(first, first_response));
    EXPECT_EQ(first_response.header("X-RateLimit-Limit"), "1");

    auto second = make_request(http_method::GET(), "/user");
    second.remote_address = "10.0.0.2";
    second.set_header("X-User-Id", "user-1");
    http_response second_response;
    EXPECT_FALSE(filter.pre_filter(second, second_response));
    EXPECT_EQ(second_response.header("X-RateLimit-Remaining"), "0");
}

TEST(RedisRateLimiterTest, BuildsLuaAndEvalArguments) {
    const string script = redis_rate_limiter_filter::lua_script();
    EXPECT_TRUE(script.contains("INCR"));
    EXPECT_TRUE(script.contains("PEXPIRE"));
    EXPECT_TRUE(script.contains("PTTL"));

    const auto args = redis_rate_limiter_filter::build_eval_args("ratelimit:1.2.3.4", "60000");
    ASSERT_EQ(args.size(), 5u);
    EXPECT_EQ(args[0], "EVAL");
    EXPECT_EQ(args[1], script);
    EXPECT_EQ(args[2], "1");
    EXPECT_EQ(args[3], "ratelimit:1.2.3.4");
    EXPECT_EQ(args[4], "60000");
}

TEST(RedisRateLimiterTest, BuildsRouteAndUserKeys) {
    redis_rate_limit_options options;
    options.per_route = true;
    options.key_prefix = "rl:";
    options.user_key_resolver = [](const http_request& request) { return string(request.header("X-User")); };
    redis_rate_limiter_filter filter(shared_ptr<redis_transport>{}, options);

    auto request = make_request(http_method::GET(), "/api/orders");
    request.remote_address = "10.0.0.1";
    request.set_header("X-User", "user-7");
    EXPECT_EQ(filter.build_key(request), "rl:/api/orders:user:user-7");

    options.per_route = false;
    options.user_key_resolver = {};
    redis_rate_limiter_filter ip_filter(shared_ptr<redis_transport>{}, options);
    EXPECT_EQ(ip_filter.build_key(request), "rl:10.0.0.1");

    request.remote_address.clear();
    EXPECT_EQ(ip_filter.build_key(request), "rl:unknown");
}

TEST(RedisRateLimiterTest, AllowsBelowLimitAndEmitsHeaders) {
    auto transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->reply = redis_reply::make_array({redis_reply::make_integer(1), redis_reply::make_integer(60000)});

    redis_rate_limit_options options;
    options.limit = 60;
    options.window = milliseconds{60000};
    redis_rate_limiter_filter filter(transport, options);

    auto request = make_request(http_method::GET(), "/api");
    request.remote_address = "10.0.0.2";
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    EXPECT_EQ(response.header("X-RateLimit-Limit"), "60");
    EXPECT_EQ(response.header("X-RateLimit-Remaining"), "59");
    EXPECT_EQ(response.header("X-RateLimit-Reset"), "60");
    ASSERT_EQ(transport->last_args.size(), 5u);
    EXPECT_EQ(transport->last_args[0], "EVAL");
    EXPECT_EQ(transport->last_args[4], "60000");
}

TEST(RedisRateLimiterTest, DeniesAboveLimitWithRetryAfter) {
    auto transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->reply = redis_reply::make_array({redis_reply::make_integer(61), redis_reply::make_integer(1500)});

    redis_rate_limit_options options;
    options.limit = 60;
    redis_rate_limiter_filter filter(transport, options);

    auto request = make_request(http_method::GET(), "/api");
    request.remote_address = "10.0.0.3";
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 429u);
    EXPECT_EQ(response.header("Retry-After"), "2");
    EXPECT_EQ(response.header("X-RateLimit-Remaining"), "0");
    EXPECT_EQ(filter.fallback_count(), 0u);
}

TEST(RedisRateLimiterTest, FallsBackWhenRedisFails) {
    auto transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->reply = {};

    redis_rate_limit_options options;
    options.fallback_rate = 0.0001;
    options.fallback_burst = 1.0;
    redis_rate_limiter_filter filter(transport, options);

    auto first = make_request(http_method::GET(), "/fallback");
    first.remote_address = "10.0.0.4";
    http_response first_response;
    EXPECT_TRUE(filter.pre_filter(first, first_response));
    EXPECT_EQ(filter.fallback_count(), 1u);
    EXPECT_EQ(first_response.header("X-RateLimit-Fallback"), "1");

    auto second = make_request(http_method::GET(), "/fallback");
    second.remote_address = "10.0.0.4";
    http_response second_response;
    EXPECT_FALSE(filter.pre_filter(second, second_response));
    EXPECT_EQ(filter.fallback_count(), 2u);
    EXPECT_EQ(static_cast<uint16_t>(second_response.status), 429u);
}

TEST(RedisRateLimiterTest, FallsBackOnMalformedReply) {
    auto transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->reply = redis_reply::make_integer(5);

    redis_rate_limit_options options;
    options.fallback_rate = 100.0;
    options.fallback_burst = 100.0;
    redis_rate_limiter_filter filter(transport, options);

    auto request = make_request(http_method::GET(), "/malformed");
    request.remote_address = "10.0.0.5";
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    EXPECT_EQ(filter.fallback_count(), 1u);
}

TEST(TokenBucketExtra, CopyLifecycleRefillBranchesAndOptionalOutputs) {
    token_bucket bucket(8.0, 2.0);
    bucket.last_refill = 1000;
    bucket.tokens = 2.0;

    double remaining = -1.0;
    milliseconds retry = 0;
    EXPECT_TRUE(bucket.try_consume(milliseconds{1000}, &remaining, &retry));
    EXPECT_DOUBLE_EQ(remaining, 1.0);
    EXPECT_EQ(retry.count(), 125u);
    EXPECT_TRUE(bucket.try_consume(milliseconds{1000}, &remaining, &retry));
    EXPECT_DOUBLE_EQ(remaining, 0.0);
    EXPECT_EQ(retry.count(), 250u);
    EXPECT_FALSE(bucket.try_consume(milliseconds{1000}, &remaining, &retry));
    EXPECT_EQ(retry.count(), 125u);
    EXPECT_FALSE(bucket.try_consume(milliseconds{1000}));

    token_bucket copied(bucket);
    EXPECT_DOUBLE_EQ(copied.tokens, 0.0);
    EXPECT_DOUBLE_EQ(copied.capacity, 2.0);
    token_bucket assigned;
    assigned = copied;
    EXPECT_DOUBLE_EQ(assigned.capacity, 2.0);
    EXPECT_DOUBLE_EQ(assigned.refill_rate, 8.0);

    token_bucket slow(0.5, 1.0);
    slow.last_refill = 1000;
    slow.tokens = 0.5;
    slow.refill(milliseconds{1001});
    EXPECT_DOUBLE_EQ(slow.tokens, 0.5);
    EXPECT_EQ(slow.last_refill.count(), 1000);
    slow.refill(milliseconds{900});
    EXPECT_DOUBLE_EQ(slow.tokens, 0.5);
    slow.refill(milliseconds{1000});
    EXPECT_DOUBLE_EQ(slow.tokens, 0.5);

    token_bucket zero_rate(0.0, 1.0);
    zero_rate.last_refill = 2000;
    double zero_remaining = -1.0;
    milliseconds zero_retry = 0;
    EXPECT_TRUE(zero_rate.try_consume(milliseconds{2000}, &zero_remaining, &zero_retry));
    EXPECT_DOUBLE_EQ(zero_remaining, 0.0);
    EXPECT_EQ(zero_retry.count(), 1000u);
    EXPECT_FALSE(zero_rate.try_consume(milliseconds{2000}, nullptr, nullptr));
}

TEST(TokenBucketExtra, LimiterStateCleanupRetentionAndLruEviction) {
    token_bucket_limiter limiter;
    limiter.set_default_rate(10.0);
    limiter.set_default_burst(20.0);
    token_bucket_limiter::rate_limit_state state;
    EXPECT_TRUE(limiter.allow("client", 0.0, 0.0, &state));
    EXPECT_DOUBLE_EQ(state.limit, 20.0);
    EXPECT_DOUBLE_EQ(state.remaining, 19.0);
    EXPECT_GE(state.retry_after.count(), 1u);

    limiter.cleanup_expired(seconds{300});
    EXPECT_EQ(limiter.size(), 1u);

    token_bucket_limiter bounded;
    bounded.set_default_rate(100.0);
    bounded.set_default_burst(100.0);
    for (size_t i = 0; i < 10000; ++i) {
        EXPECT_TRUE(bounded.allow("key-" + to_string(i)));
    }
    EXPECT_EQ(bounded.size(), 10000u);
    EXPECT_TRUE(bounded.allow("key-10000"));
    EXPECT_EQ(bounded.size(), 10000u);
}

TEST(TokenBucketExtra, FilterPerRouteUserKeyAndSuccessHeaders) {
    token_bucket_filter filter(1.0, 2.0);
    filter.per_route = true;
    filter.emit_rate_limit_headers = true;
    filter.user_key_resolver = [](const http_request& request) { return string(request.header("X-User")); };

    auto first = make_request(http_method::GET(), "/api/a");
    first.remote_address = "10.0.0.1";
    first.set_header("X-User", "alice");
    http_response first_response;
    EXPECT_TRUE(filter.pre_filter(first, first_response));
    EXPECT_EQ(first_response.header("X-RateLimit-Limit"), "2");
    EXPECT_EQ(first_response.header("X-RateLimit-Remaining"), "1");
    EXPECT_FALSE(first_response.header("X-RateLimit-Reset").empty());

    auto second = make_request(http_method::GET(), "/api/b");
    second.remote_address = "10.0.0.2";
    second.set_header("X-User", "alice");
    http_response second_response;
    EXPECT_TRUE(filter.pre_filter(second, second_response));

    auto empty_user = make_request(http_method::GET(), "/api/a");
    empty_user.remote_address = "10.0.0.3";
    http_response empty_user_response;
    EXPECT_TRUE(filter.pre_filter(empty_user, empty_user_response));
    EXPECT_EQ(filter.name(), "token_bucket_filter");
}

TEST(RateLimitAdditional, RetryAfterZeroWhenBucketExceedsCapacityAndFilterMetadata) {
    token_bucket bucket(1.0, 1.0);
    bucket.last_refill = milliseconds{1000};
    bucket.tokens = 2.0;
    double remaining = -1.0;
    milliseconds retry = 1;
    EXPECT_TRUE(bucket.try_consume(milliseconds{1000}, &remaining, &retry));
    EXPECT_DOUBLE_EQ(remaining, 1.0);
    EXPECT_EQ(retry.count(), 0u);

    token_bucket_filter filter;
    http_request request;
    http_response response;
    filter.do_filter(request, response);
    EXPECT_EQ(filter.name(), "token_bucket_filter");
}


TEST(RedisRateLimiterTest, EndpointConstructorAndTransportReplacement) {
    redis_rate_limit_options options;
    redis_rate_limiter_filter filter(redis_endpoint("127.0.0.1", ports::redis), options);
    auto transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->reply = redis_reply::make_array({redis_reply::make_integer(2), redis_reply::make_integer(2000)});
    filter.set_transport(transport);

    auto request = make_request(http_method::GET(), "/api");
    request.remote_address = "10.0.0.9";
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    EXPECT_EQ(response.header("X-RateLimit-Limit"), "60");
    EXPECT_EQ(response.header("X-RateLimit-Remaining"), "58");
    EXPECT_EQ(response.header("X-RateLimit-Reset"), "2");
}

TEST(RedisRateLimiterTest, NullTransportConnectFailureAndHeaderSuppression) {
    redis_rate_limit_options options;
    options.emit_fallback_header = false;
    redis_rate_limiter_filter filter(shared_ptr<redis_transport>{}, options);
    auto request = make_request(http_method::GET(), "/fallback");
    request.remote_address = "10.0.0.10";
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    EXPECT_EQ(filter.fallback_count(), 1u);
    EXPECT_TRUE(response.header("X-RateLimit-Fallback").empty());

    options.emit_rate_limit_headers = false;
    redis_rate_limiter_filter silent(shared_ptr<redis_transport>{}, options);
    http_response silent_response;
    EXPECT_TRUE(silent.pre_filter(request, silent_response));
    EXPECT_EQ(silent.fallback_count(), 1u);
    EXPECT_TRUE(silent_response.header("X-RateLimit-Limit").empty());
    EXPECT_TRUE(silent_response.header("X-RateLimit-Remaining").empty());
    EXPECT_TRUE(silent_response.header("X-RateLimit-Reset").empty());

    auto transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->connect_fails = true;
    redis_rate_limit_options retry_options;
    retry_options.fallback_rate = 100.0;
    retry_options.fallback_burst = 100.0;
    redis_rate_limiter_filter offline(transport, retry_options);
    http_response offline_response;
    EXPECT_TRUE(offline.pre_filter(request, offline_response));
    EXPECT_EQ(offline.fallback_count(), 1u);
    EXPECT_EQ(transport->connect_attempts, 1);
}

TEST(RedisRateLimiterTest, MalformedRepliesFallBackToTokenBucket) {
    struct reply_case {
        redis_reply reply;
    };
    const reply_case cases[] = {
            {redis_reply::make_array({redis_reply::make_integer(1)})},
            {redis_reply::make_array({redis_reply::make_string("1"), redis_reply::make_integer(60000)})},
            {redis_reply::make_array({redis_reply::make_integer(1), redis_reply::make_string("60000")})},
    };
    for (const auto& current: cases) {
        auto transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
        transport->reply = current.reply;
        redis_rate_limit_options options;
        options.fallback_rate = 100.0;
        options.fallback_burst = 100.0;
        redis_rate_limiter_filter filter(transport, options);
        auto request = make_request(http_method::GET(), "/malformed-shape");
        request.remote_address = "10.0.0.11";
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(filter.fallback_count(), 1u);
    }
}

TEST(RedisRateLimiterTest, LimitEqualityNegativeCountAndZeroTtlBoundaries) {
    {
        auto transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
        transport->reply = redis_reply::make_array({redis_reply::make_integer(60), redis_reply::make_integer(2000)});
        redis_rate_limit_options options;
        options.limit = 60;
        redis_rate_limiter_filter filter(transport, options);
        auto request = make_request(http_method::GET(), "/equal");
        request.remote_address = "10.0.0.12";
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(response.header("X-RateLimit-Remaining"), "0");
        EXPECT_EQ(response.header("X-RateLimit-Reset"), "2");
    }
    {
        auto transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
        transport->reply = redis_reply::make_array({redis_reply::make_integer(-5), redis_reply::make_integer(0)});
        redis_rate_limit_options options;
        options.limit = 60;
        redis_rate_limiter_filter filter(transport, options);
        auto request = make_request(http_method::GET(), "/negative");
        request.remote_address = "10.0.0.13";
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(response.header("X-RateLimit-Limit"), "60");
        EXPECT_EQ(response.header("X-RateLimit-Remaining"), "60");
        EXPECT_EQ(response.header("X-RateLimit-Reset"), "1");
    }
}

TEST(RedisRateLimiterTest, DisabledHeadersStillApplyLimitDecision) {
    auto transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->reply = redis_reply::make_array({redis_reply::make_integer(61), redis_reply::make_integer(1500)});
    redis_rate_limit_options options;
    options.limit = 60;
    options.emit_rate_limit_headers = false;
    redis_rate_limiter_filter filter(transport, options);
    auto request = make_request(http_method::GET(), "/silent");
    request.remote_address = "10.0.0.14";
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 429u);
    EXPECT_TRUE(response.header("X-RateLimit-Limit").empty());
    EXPECT_TRUE(response.header("X-RateLimit-Remaining").empty());
    EXPECT_TRUE(response.header("X-RateLimit-Reset").empty());
}

TEST(RateLimitSecurity, TrustedProxyUsesRightmostForwardedHop) {
    token_bucket_filter filter(0.0001, 1.0);
    filter.trusted_proxy_hops = 1;
    auto first = make_request(http_method::GET(), "/api");
    first.remote_address = "10.0.0.1";
    first.trust_forwarded_headers = true;
    first.set_header("X-Forwarded-For", "198.51.100.7, 203.0.113.9");
    http_response first_response;
    EXPECT_TRUE(filter.pre_filter(first, first_response));

    auto second = make_request(http_method::GET(), "/api");
    second.remote_address = "10.0.0.1";
    second.trust_forwarded_headers = true;
    second.set_header("X-Forwarded-For", "198.51.100.99, 203.0.113.9");
    http_response second_response;
    EXPECT_FALSE(filter.pre_filter(second, second_response));
    EXPECT_EQ(static_cast<uint16_t>(second_response.status), 429u);
}

TEST(RateLimitSecurity, MultipleTrustedProxyHopsSkipFromTheRight) {
    token_bucket_filter filter(0.0001, 1.0);
    filter.trusted_proxy_hops = 2;
    auto first = make_request(http_method::GET(), "/api");
    first.remote_address = "10.0.0.1";
    first.trust_forwarded_headers = true;
    first.set_header("X-Forwarded-For", "203.0.113.9, 10.0.0.2");
    http_response first_response;
    EXPECT_TRUE(filter.pre_filter(first, first_response));

    auto second = make_request(http_method::GET(), "/api");
    second.remote_address = "10.0.0.1";
    second.trust_forwarded_headers = true;
    second.set_header("X-Forwarded-For", "203.0.113.10, 10.0.0.2");
    http_response second_response;
    EXPECT_TRUE(filter.pre_filter(second, second_response));
}

TEST(RedisRateLimiterSecurity, FailurePolicyCanFailClosedOrOpen) {
    redis_rate_limit_options options;
    options.on_failure = redis_rate_limit_options::failure_policy::fail_closed;
    auto closed_transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
    closed_transport->reply = redis_reply::make_transport_failure("down");
    redis_rate_limiter_filter closed_filter(closed_transport, options);
    auto request = make_request(http_method::GET(), "/api");
    request.remote_address = "10.0.0.1";
    http_response closed_response;
    EXPECT_FALSE(closed_filter.pre_filter(request, closed_response));
    EXPECT_EQ(static_cast<uint16_t>(closed_response.status), 429u);

    options.on_failure = redis_rate_limit_options::failure_policy::fail_open;
    auto open_transport = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
    open_transport->reply = redis_reply::make_transport_failure("down");
    redis_rate_limiter_filter open_filter(open_transport, options);
    http_response open_response;
    EXPECT_TRUE(open_filter.pre_filter(request, open_response));
    EXPECT_EQ(static_cast<uint16_t>(open_response.status), 404u);
}

TEST(RedisRateLimiterSecurity, FollowsClusterMovedRedirect) {
    auto first = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports::redis));
    first->reply = redis_reply::make_error("MOVED 1234 127.0.0.1:7000");
    auto second = make_shared<scripted_rate_transport>(redis_endpoint("127.0.0.1", ports(7000)));
    second->reply = redis_reply::make_array({redis_reply::make_integer(1), redis_reply::make_integer(60000)});
    redis_rate_limit_options options;
    options.transport_factory = [second](const redis_endpoint&) -> shared_ptr<redis_transport> { return second; };
    redis_rate_limiter_filter filter(first, options);
    auto request = make_request(http_method::GET(), "/api");
    request.remote_address = "10.0.0.1";
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    ASSERT_FALSE(second->last_args.empty());
    EXPECT_EQ(second->last_args[0], "EVAL");
    EXPECT_EQ(filter.fallback_count(), 0u);
}
