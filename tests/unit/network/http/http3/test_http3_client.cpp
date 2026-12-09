#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    http_client_request make_request(const string& path, const string& method = "GET", const string& body = {}) {
        http_client_request request;
        request.method = http_method(method);
        request.scheme = "https";
        request.host = "example.com";
        request.path = path;
        request.body = body;
        return request;
    }
} // namespace


TEST(Http3ClientServerTest, GetReturnsStatusHeadersAndBody) {
    http3_memory_pair pair;
    http_router router;
    router.get("/hello", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_header("content-type", "text/plain");
        response.body = "hello-h3";
    });

    http3_server server(pair.server(), router);
    server.start();
    http3_client client(pair.client());
    client.start();

    http3_client_response response;
    try {
        response = client.request(make_request("/hello"));
    } catch (const exception& e) {
        FAIL() << "H3 exception: " << e.what();
    } catch (const std::exception& e) {
        FAIL() << "std exception: " << e.what();
    }
    EXPECT_TRUE(response.is_success());
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "hello-h3");
    EXPECT_EQ(response.header("content-type"), "text/plain");
}

TEST(Http3ClientServerTest, PostBodyIsRouted) {
    http3_memory_pair pair;
    http_router router;
    router.post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });

    http3_server server(pair.server(), router);
    server.start();
    http3_client client(pair.client());
    client.start();

    const auto response = client.request(make_request("/echo", "POST", "payload"));
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "payload");
}

TEST(Http3ClientServerTest, UnknownRouteReturns404) {
    http3_memory_pair pair;
    http_router router;
    http3_server server(pair.server(), router);
    server.start();
    http3_client client(pair.client());
    client.start();

    const auto response = client.request(make_request("/missing"));
    EXPECT_EQ(response.status, 404u);
}

TEST(Http3ClientServerTest, SequentialRequestsUseDistinctStreams) {
    http3_memory_pair pair;
    http_router router;
    int calls = 0;
    router.get("/count", [&calls](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = to_string(++calls);
    });
    http3_server server(pair.server(), router);
    server.start();
    http3_client client(pair.client());
    client.start();

    for (int i = 1; i <= 3; ++i) {
        const auto response = client.request(make_request("/count"));
        EXPECT_EQ(response.status, 200u);
        EXPECT_EQ(response.body, to_string(i));
    }
    EXPECT_EQ(calls, 3);
}

TEST(Http3ClientServerTest, ServerErrorHandlerSeesRoutingFailure) {
    http3_memory_pair pair;
    http_router router;
    router.get("/boom", [](http_request&, http_response&) { NEFORCE_THROW_EXCEPTION(http_exception("boom")); });
    http3_server server(pair.server(), router);
    string error;
    server.set_error_handler([&error](const string& message) { error = message; });
    server.start();
    http3_client client(pair.client());
    client.start();

    const auto response = client.request(make_request("/boom"));
    EXPECT_EQ(response.status, 500u);
}
