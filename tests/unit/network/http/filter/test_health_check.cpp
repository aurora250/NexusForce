#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/http/filter/health_check.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::make_request;

class HealthCheckFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HealthCheckFilterTest, GetHealthzReturnsOk) {
    health_check_filter hc;
    http_request req;
    req.method = http_method::GET();
    req.path = "/healthz";
    http_response res;

    bool cont = hc.pre_filter(req, res);
    EXPECT_FALSE(cont);
    EXPECT_EQ(res.status, http_status::ok);
    EXPECT_TRUE(res.body.contains("ok"));
    EXPECT_TRUE(res.body.contains("uptime"));
}

TEST_F(HealthCheckFilterTest, NonGetMethodReturns405) {
    health_check_filter hc;
    http_request req;
    req.method = http_method::POST();
    req.path = "/healthz";
    http_response res;

    bool cont = hc.pre_filter(req, res);
    EXPECT_FALSE(cont);
    EXPECT_EQ(res.status, http_status::method_not_allowed);
    EXPECT_TRUE(res.header("Allow").contains("GET"));
}

TEST_F(HealthCheckFilterTest, WrongPathBypasses) {
    health_check_filter hc;
    http_request req;
    req.method = http_method::GET();
    req.path = "/api/test";
    http_response res;

    bool cont = hc.pre_filter(req, res);
    EXPECT_TRUE(cont);
}

TEST_F(HealthCheckFilterTest, DisabledFilterBypasses) {
    health_check_filter hc;
    hc.enabled = false;
    http_request req;
    req.method = http_method::GET();
    req.path = "/healthz";
    http_response res;

    bool cont = hc.pre_filter(req, res);
    EXPECT_TRUE(cont);
}

TEST_F(HealthCheckFilterTest, CustomPathWorks) {
    health_check_filter hc;
    hc.path = "/ready";
    http_request req;
    req.method = http_method::GET();
    req.path = "/ready";
    http_response res;

    bool cont = hc.pre_filter(req, res);
    EXPECT_FALSE(cont);
    EXPECT_EQ(res.status, http_status::ok);
}

TEST_F(HealthCheckFilterTest, FailedCheckReturns503) {
    health_check_filter hc;
    hc.add_check("db", [] { return false; });

    http_request req;
    req.method = http_method::GET();
    req.path = "/healthz";
    http_response res;

    bool cont = hc.pre_filter(req, res);
    EXPECT_FALSE(cont);
    EXPECT_EQ(res.status, http_status::service_unavailable);
    EXPECT_TRUE(res.body.contains("unhealthy"));
}

TEST_F(HealthCheckFilterTest, AllChecksPassReturns200) {
    health_check_filter hc;
    hc.add_check("db", [] { return true; });
    hc.add_check("redis", [] { return true; });

    http_request req;
    req.method = http_method::GET();
    req.path = "/healthz";
    http_response res;

    bool cont = hc.pre_filter(req, res);
    EXPECT_FALSE(cont);
    EXPECT_EQ(res.status, http_status::ok);
}

TEST_F(HealthCheckFilterTest, SimpleModeWithoutDetails) {
    health_check_filter hc;
    hc.show_details = false;

    http_request req;
    req.method = http_method::GET();
    req.path = "/healthz";
    http_response res;

    bool cont = hc.pre_filter(req, res);
    EXPECT_FALSE(cont);
    EXPECT_EQ(res.status, http_status::ok);
    EXPECT_TRUE(res.body.contains("ok"));
}

TEST(HealthCheckStandards, HeadReusesGetHandler) {
    health_check_filter filter;
    auto request = make_request(http_method::HEAD(), "/healthz");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_TRUE(response.body.contains("\"status\":\"ok\""));
}

TEST(HealthCheckStandards, NonGetMethodReturns405WithAllow) {
    health_check_filter filter;
    auto request = make_request(http_method::POST(), "/healthz");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 405u);
    EXPECT_EQ(response.header("Allow"), "GET, HEAD");
}

TEST(HealthCheckStandards, DependencyTimeoutReturns503) {
    health_check_filter filter;
    filter.add_check(
            "slow",
            []() {
                this_thread::sleep_for(milliseconds(800));
                return true;
            },
            milliseconds{10});

    auto request = make_request(http_method::GET(), "/healthz");
    const auto start = steady_clock::now();
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    const auto elapsed = steady_clock::now() - start;

    // Keep headroom for OS scheduling under heavy parallel test load while still proving we did not wait for the slow callback.
    EXPECT_LT(elapsed, milliseconds(400));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 503u);
    EXPECT_TRUE(response.body.contains("\"slow\":\"fail\""));
    this_thread::sleep_for(milliseconds(50));
}

TEST(HealthCheckExtra, RemoveCheckRestoresHealthyStatus) {
    health_check_filter filter;
    filter.add_check("db", [] { return false; });
    auto request = make_request(http_method::GET(), "/healthz");
    http_response first;
    EXPECT_FALSE(filter.pre_filter(request, first));
    EXPECT_EQ(static_cast<uint16_t>(first.status), 503u);
    EXPECT_TRUE(first.body.contains("\"db\":\"fail\""));

    filter.remove_check("db");
    filter.remove_check("missing");
    http_response second;
    EXPECT_FALSE(filter.pre_filter(request, second));
    EXPECT_EQ(static_cast<uint16_t>(second.status), 200u);
    EXPECT_TRUE(second.body.contains("\"status\":\"ok\""));
    EXPECT_FALSE(second.body.contains("checks"));
}

TEST(HealthCheckExtra, EmptyCallbackAndThrowingCallbacksReportFailure) {
    health_check_filter filter;
    filter.add_check("empty", health_check_filter::check_callback{});
    filter.add_check("throws", []() -> bool { NEFORCE_THROW_EXCEPTION(value_exception("boom")); });
    auto request = make_request(http_method::GET(), "/healthz");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 503u);
    EXPECT_TRUE(response.body.contains("\"empty\":\"ok\""));
    EXPECT_TRUE(response.body.contains("\"throws\":\"fail\""));
    EXPECT_EQ(response.header("Cache-Control"), "no-cache, no-store, must-revalidate");
    EXPECT_EQ(filter.name(), "health_check_filter");
    http_request other;
    other.method = http_method::GET();
    other.path = "/other";
    EXPECT_TRUE(filter.pre_filter(other, response));
}

TEST(HealthCheckExtra, TimeoutWorkerHandlesSuccessFailureAndThrow) {
    health_check_filter filter;
    filter.add_check("fast", [] { return true; }, milliseconds{1000});
    filter.add_check(
            "async_throw", []() -> bool { NEFORCE_THROW_EXCEPTION(value_exception("async boom")); },
            milliseconds{1000});
    auto request = make_request(http_method::GET(), "/healthz");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 503u);
    EXPECT_TRUE(response.body.contains("\"fast\":\"ok\""));
    EXPECT_TRUE(response.body.contains("\"async_throw\":\"fail\""));
    this_thread::sleep_for(milliseconds{20});

    health_check_filter default_timeout;
    default_timeout.set_check_timeout(milliseconds{1000});
    default_timeout.add_check("fast", [] { return true; });
    http_response timeout_response;
    EXPECT_FALSE(default_timeout.pre_filter(request, timeout_response));
    EXPECT_EQ(static_cast<uint16_t>(timeout_response.status), 200u);
    this_thread::sleep_for(milliseconds{20});
}

TEST(HealthCheckAdditional, SimpleModeReportsUnhealthyWithoutCheckDetails) {
    health_check_filter filter;
    filter.show_details = false;
    filter.add_check("db", [] { return false; });
    auto request = make_request(http_method::GET(), "/healthz");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 503u);
    EXPECT_EQ(response.status_message, "Service Unavailable");
    EXPECT_EQ(response.body, R"({"status":"unhealthy"})");
    EXPECT_EQ(response.header("Cache-Control"), "no-cache, no-store, must-revalidate");
}

TEST(HealthCheckExtra, ReplacingCheckUpdatesCallbackAndTimeout) {
    health_check_filter filter;
    filter.add_check("db", [] { return true; });
    filter.add_check("db", [] { return false; });
    auto request = make_request(http_method::GET(), "/healthz");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 503u);
    EXPECT_TRUE(response.body.contains("\"db\":\"fail\""));

    filter.add_check("db", [] { return true; }, milliseconds{1000});
    http_response healthy;
    EXPECT_FALSE(filter.pre_filter(request, healthy));
    EXPECT_EQ(static_cast<uint16_t>(healthy.status), 200u);
    EXPECT_TRUE(healthy.body.contains("\"db\":\"ok\""));
}

TEST(HealthCheckExtra, HeadRequestReportsHealthyWithoutChecks) {
    health_check_filter filter;
    auto request = make_request(http_method::HEAD(), "/healthz");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(response.header("Allow"), "");
    EXPECT_EQ(response.header("Cache-Control"), "no-cache, no-store, must-revalidate");
}
