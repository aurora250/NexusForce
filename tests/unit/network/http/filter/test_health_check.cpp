#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/http/filter/health_check.hpp>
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
                this_thread::sleep_for(milliseconds(120));
                return true;
            },
            milliseconds{10});

    auto request = make_request(http_method::GET(), "/healthz");
    const auto start = steady_clock::now();
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    const auto elapsed = steady_clock::now() - start;

    EXPECT_LT(elapsed, milliseconds(100));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 503u);
    EXPECT_TRUE(response.body.contains("\"slow\":\"fail\""));
    this_thread::sleep_for(milliseconds(150));
}
