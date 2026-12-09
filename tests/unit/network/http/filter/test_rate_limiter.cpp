#include <NeForce/network/http/filter/rate_limiter.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    http_request make_request(const http_method& method, const string& path, const string& query = {}) {
        http_request request;
        request.method = method;
        request.path = path;
        request.query = query;
        request.remote_address = "127.0.0.1";
        return request;
    }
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
    bucket.last_refill_ms = 1000000;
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
    bucket.last_refill_ms = 1000000;
    EXPECT_TRUE(bucket.try_consume(1000000));
    uint64_t retry_ms = 0;
    EXPECT_FALSE(bucket.try_consume(1000000, nullptr, &retry_ms));
    EXPECT_EQ((retry_ms + 999U) / 1000U, 1U);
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
