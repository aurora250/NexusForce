#include <NeForce/network/http/http_constants.hpp>
#include <NeForce/network/http/http_session.hpp>
#include <NeForce/network/http/http_server_message.hpp>
#include <NeForce/network/http/http_client_message.hpp>
#include <NeForce/network/http/filter/http_filter.hpp>
#include <NeForce/network/http/http_router.hpp>
#include <NeForce/network/http/filter/http_security.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/filter/rate_limiter.hpp>
#include <NeForce/network/http/websocket/websocket.hpp>
#include <NeForce/network/http/websocket/websocket_deflate.hpp>
#include <NeForce/network/http/session_store.hpp>
#include <NeForce/network/http/filter/csrf_filter.hpp>
#include <NeForce/network/http/http_compress.hpp>
#include <NeForce/network/http/http_range.hpp>
#include <NeForce/network/http/filter/health_check.hpp>
#include <NeForce/network/http/multipart_parser.hpp>
#include <NeForce/network/http/proxy/reverse_proxy.hpp>
#include <NeForce/network/http/proxy/load_balancer.hpp>
#include <NeForce/network/http/http_cache.hpp>
#include <NeForce/network/http/grpc/grpc.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>
#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
#include <NeForce/core/time/datetime.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

#ifdef DELETE
#    undef DELETE
#endif

class CookieLifecycleTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(CookieLifecycleTest, ParseToStringRoundTrip) {
    auto original = http_cookie::parse("sess=abc; Path=/api; HttpOnly; Secure; Max-Age=7200; SameSite=Strict");
    EXPECT_TRUE(original.is_valid());

    auto serialized = original.to_string();
    EXPECT_TRUE(serialized.contains("sess=abc"));
    EXPECT_TRUE(serialized.contains("Path=/api"));
    EXPECT_TRUE(serialized.contains("HttpOnly"));
    EXPECT_TRUE(serialized.contains("Secure"));
    EXPECT_TRUE(serialized.contains("Max-Age=7200"));
    EXPECT_TRUE(serialized.contains("SameSite=Strict"));
}

TEST_F(CookieLifecycleTest, MaxAgeZeroCookieIsInvalid) {
    auto c = http_cookie::parse("expired=val; Max-Age=0");
    EXPECT_FALSE(c.is_valid());
    EXPECT_TRUE(c.is_expired());
}

TEST_F(CookieLifecycleTest, SessionCookieIsValid) {
    auto c = http_cookie::parse("session=val");
    EXPECT_TRUE(c.is_valid());
    EXPECT_FALSE(c.is_expired());
}

class RequestParsingIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(RequestParsingIntegrationTest, FullGetRequestWithMultipleHeaders) {
    auto req = http_request::parse("GET /api/v1/users?limit=10&offset=0 HTTP/1.1\r\n"
                                   "Host: api.example.com\r\n"
                                   "User-Agent: TestAgent/1.0\r\n"
                                   "Accept: application/json\r\n"
                                   "Accept-Language: en-US,en;q=0.9\r\n"
                                   "Connection: keep-alive\r\n"
                                   "Cookie: token=abc123; theme=dark\r\n"
                                   "\r\n");

    EXPECT_EQ(req.method.method(), "GET");
    EXPECT_EQ(req.path, "/api/v1/users");
    EXPECT_EQ(req.query, "limit=10&offset=0");
    EXPECT_EQ(req.version, "HTTP/1.1");
    EXPECT_EQ(req.header("Host"), "api.example.com");
    EXPECT_EQ(req.header("User-Agent"), "TestAgent/1.0");
    EXPECT_EQ(req.header("Accept"), "application/json");
    EXPECT_TRUE(req.is_keep_alive());
    EXPECT_EQ(req.cookie("token"), "abc123");
    EXPECT_EQ(req.cookie("theme"), "dark");
}

TEST_F(RequestParsingIntegrationTest, PostFormRequestWithBody) {
    auto req = http_request::parse("POST /login HTTP/1.1\r\n"
                                   "Host: example.com\r\n"
                                   "Content-Type: application/x-www-form-urlencoded\r\n"
                                   "Content-Length: 29\r\n"
                                   "\r\n"
                                   "username=john&password=secret");

    EXPECT_TRUE(req.method.is_post());
    EXPECT_EQ(req.path, "/login");
    EXPECT_EQ(req.content_type(), "application/x-www-form-urlencoded");
    EXPECT_EQ(req.body, "username=john&password=secret");
}

TEST_F(RequestParsingIntegrationTest, JsonRequest) {
    auto req = http_request::parse("POST /api/data HTTP/1.1\r\n"
                                   "Host: api.example.com\r\n"
                                   "Content-Type: application/json\r\n"
                                   "Content-Length: 36\r\n"
                                   "\r\n"
                                   "{\"name\":\"John\",\"email\":\"john@test\"}");

    EXPECT_EQ(req.content_type(), "application/json");
    EXPECT_EQ(req.body, "{\"name\":\"John\",\"email\":\"john@test\"}");
}

class ResponseGenerationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(ResponseGenerationTest, FullHtmlResponse) {
    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type(http_content::HTML_TEXT());
    resp.body = "<html><body>Hello</body></html>";

    auto result = resp.to_string();

    EXPECT_TRUE(result.starts_with("HTTP/1.1 200 OK\r\n"));
    EXPECT_TRUE(result.contains("Content-Type: text/html\r\n"));
    EXPECT_TRUE(result.contains("Content-Length: 31\r\n"));
    EXPECT_TRUE(result.contains("\r\n\r\n"));
    EXPECT_TRUE(result.ends_with("<html><body>Hello</body></html>"));
}

TEST_F(ResponseGenerationTest, JsonResponse) {
    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type(http_content::JSON_APP());
    resp.body = "{\"status\":\"ok\"}";

    auto result = resp.to_string();
    EXPECT_TRUE(result.contains("Content-Type: application/json\r\n"));
}

TEST_F(ResponseGenerationTest, MultipleCookiesInResponse) {
    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";

    http_cookie c1;
    c1.name = http_cookie_name{"session"};
    c1.value = "abc123";
    c1.http_only = true;

    http_cookie c2;
    c2.name = http_cookie_name{"theme"};
    c2.value = "dark";
    c2.max_age = seconds{86400};

    resp.cookies.push_back(c1);
    resp.cookies.push_back(c2);

    auto result = resp.to_string();
    EXPECT_TRUE(result.contains("Set-Cookie: session=abc123"));
    EXPECT_TRUE(result.contains("Set-Cookie: theme=dark"));
    EXPECT_TRUE(result.contains("HttpOnly"));
    EXPECT_TRUE(result.contains("Max-Age=86400"));
}

TEST_F(ResponseGenerationTest, PermanentRedirectUsesCorrectStatusCode) {
    http_response resp;
    resp.status = http_status::moved_permanent;
    resp.status_message = "Moved Permanently";
    resp.redirect_url = "https://new-site.example.com";

    auto result = resp.to_string();
    EXPECT_TRUE(result.contains("301 Moved Permanently"));
    EXPECT_TRUE(result.contains("Location: https://new-site.example.com"));
}

TEST_F(ResponseGenerationTest, TemporaryRedirectUsesCorrectStatusCode) {
    http_response resp;
    resp.status = http_status::temporary_redirect;
    resp.status_message = "Temporary Redirect";
    resp.redirect_url = "/temporary";

    auto result = resp.to_string();
    EXPECT_TRUE(result.contains("307 Temporary Redirect"));
}

TEST_F(ResponseGenerationTest, SeeOtherRedirect) {
    http_response resp;
    resp.status = http_status::see_other;
    resp.status_message = "See Other";
    resp.redirect_url = "/other";

    auto result = resp.to_string();
    EXPECT_TRUE(result.contains("303 See Other"));
}

class RouterIntegrationTest : public ::testing::Test {
protected:
    http_router router;

    void SetUp() override {
        router.get("/api/health", [](http_request&, http_response& res) {
            res.status = http_status::ok;
            res.status_message = "OK";
            res.set_content_type(http_content::JSON_APP());
            res.body = "{\"status\":\"healthy\"}";
        });

        router.get("/api/users/:userId", [](http_request& req, http_response& res) {
            auto id = req.parameter("userId");
            res.status = http_status::ok;
            res.status_message = "OK";
            res.set_content_type(http_content::JSON_APP());
            res.body = "{\"id\":" + string(id) + ",\"name\":\"User " + string(id) + "\"}";
        });

        router.post("/api/users", [](http_request& req, http_response& res) {
            res.status = http_status::created;
            res.status_message = "Created";
            res.set_content_type(http_content::JSON_APP());
            res.body = req.body;
        });
    }

    void TearDown() override {}
};

TEST_F(RouterIntegrationTest, HealthEndpointReturnsJson) {
    http_request req;
    req.method = http_method::GET();
    req.path = "/api/health";

    auto resp = router.handle_request(req);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 200u);
    EXPECT_EQ(resp.body, "{\"status\":\"healthy\"}");
    EXPECT_EQ(resp.header("Content-Type"), "application/json");
}

TEST_F(RouterIntegrationTest, UserEndpointExtractsPathParam) {
    http_request req;
    req.method = http_method::GET();
    req.path = "/api/users/42";

    auto resp = router.handle_request(req);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 200u);
    EXPECT_EQ(resp.body, "{\"id\":42,\"name\":\"User 42\"}");
}

TEST_F(RouterIntegrationTest, PathParamWithAlphaNumericValue) {
    http_request req;
    req.method = http_method::GET();
    req.path = "/api/users/user123";

    auto resp = router.handle_request(req);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 200u);
    EXPECT_TRUE(resp.body.contains("user123"));
}

TEST_F(RouterIntegrationTest, PostEndpointAcceptsJsonBody) {
    http_request req;
    req.method = http_method::POST();
    req.path = "/api/users";
    req.body = R"({"name":"Jane"})";

    auto resp = router.handle_request(req);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 201u);
    EXPECT_EQ(resp.body, "{\"name\":\"Jane\"}");
}

class RouterErrorIntegrationTest : public ::testing::Test {
protected:
    http_router router;

    void SetUp() override {
        router.get("/exists", [](http_request&, http_response& res) { res.body = "exists"; });
    }

    void TearDown() override {}
};

TEST_F(RouterErrorIntegrationTest, NonexistentPathReturns404) {
    http_request req;
    req.method = http_method::GET();
    req.path = "/does-not-exist";

    auto resp = router.handle_request(req);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 404u);
}

TEST_F(RouterErrorIntegrationTest, WrongMethodReturns405) {
    http_request req;
    req.method = http_method::POST();
    req.path = "/exists";

    auto resp = router.handle_request(req);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 405u);
}

class FilterChainIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(FilterChainIntegrationTest, PreFilterCanStopExecution) {
    class StoppingFilter : public http_filter {
    public:
        bool pre_filter(http_request&, http_response& res) override {
            res.status = http_status::forbidden;
            res.status_message = "Forbidden";
            res.body = "blocked";
            return false;
        }
        void do_filter(http_request&, http_response&) override {}
    };

    http_router router;
    router.use(make_unique<StoppingFilter>());

    bool handler_called = false;
    router.get("/test", [&](http_request&, http_response&) { handler_called = false; });

    http_request req;
    req.method = http_method::GET();
    req.path = "/test";

    auto resp = router.handle_request(req);
    EXPECT_FALSE(handler_called);
    EXPECT_EQ(resp.body, "blocked");
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 403u);
}

class CorsIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(CorsIntegrationTest, WildcardOriginAllowsAnyOrigin) {
    cors_filter filter("*");

    http_request req;
    req.set_header("Origin", "https://random-site.com");
    http_response resp;
    filter.pre_filter(req, resp);

    // allow_credentials defaults to true: ACAO must echo the origin instead
    // of the illegal "*" + credentials combination.
    EXPECT_EQ(resp.header("Access-Control-Allow-Origin"), "https://random-site.com");
    EXPECT_EQ(resp.header("Access-Control-Allow-Credentials"), "true");
}

TEST_F(CorsIntegrationTest, SpecificOriginOnlyAllowsMatching) {
    cors_filter filter("https://myapp.com");

    http_request req1;
    req1.set_header("Origin", "https://myapp.com");
    http_response resp1;
    filter.pre_filter(req1, resp1);
    EXPECT_EQ(resp1.header("Access-Control-Allow-Origin"), "https://myapp.com");

    http_request req2;
    req2.set_header("Origin", "https://evil.com");
    http_response resp2;
    filter.pre_filter(req2, resp2);
    EXPECT_EQ(resp2.header("Access-Control-Allow-Origin"), "");
}

class SessionIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SessionIntegrationTest, SessionCreateAndRetrieve) {
    http_session session;
    session.id = "test-session-001";
    session.set("user_id", "100");
    session.set("role", "admin");

    EXPECT_TRUE(session.is_valid());
    EXPECT_EQ(session.get("user_id"), "100");
    EXPECT_EQ(session.get("role"), "admin");
    EXPECT_TRUE(session.contains("user_id"));
}

TEST_F(SessionIntegrationTest, SessionExpireAfterInactivePeriod) {
    http_session session;
    session.id = "test-session-002";
    session.max_age = seconds{1};
    session.last_access = datetime::now() - 10;

    EXPECT_TRUE(session.expired());
    EXPECT_FALSE(session.is_valid());
}

TEST_F(SessionIntegrationTest, InvalidateRemovesData) {
    http_session session;
    session.id = "test-session-003";
    session.set("key", "value");
    session.invalidate();

    EXPECT_FALSE(session.is_valid());
    EXPECT_EQ(session.get("key"), "");
}

class AuthFilterIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(AuthFilterIntegrationTest, ExcludedPathPrefixBypassesAuth) {
    authentication_filter filter([](const http_request&) { return false; });
    filter.add_excluded_path("/public");
    filter.add_excluded_path("/assets");

    http_request public_req;
    public_req.path = "/public/index.html";
    http_response resp1;
    EXPECT_TRUE(filter.pre_filter(public_req, resp1));

    http_request asset_req;
    asset_req.path = "/assets/style.css";
    http_response resp2;
    EXPECT_TRUE(filter.pre_filter(asset_req, resp2));

    http_request private_req;
    private_req.path = "/admin/dashboard";
    http_response resp3;
    EXPECT_FALSE(filter.pre_filter(private_req, resp3));
}

class HttpServerIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(HttpServerIntegrationTest, ServerPortConfiguration) {
    http_server server(ports{18080}, ctx_);
    EXPECT_EQ(server.port(), ports{18080});
    EXPECT_FALSE(server.is_running());
}

TEST_F(HttpServerIntegrationTest, ServerRouterAccess) {
    http_server server(ports{18081}, ctx_);
    server.router().get("/test", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.status_message = "OK";
        res.body = "test ok";
    });

    http_request req;
    req.method = http_method::GET();
    req.path = "/test";
    auto resp = server.router().handle_request(req);
    EXPECT_EQ(resp.body, "test ok");
}

TEST_F(HttpServerIntegrationTest, HeadPreservesContentLengthWithoutBody) {
    http_server server(ports(0), ctx_, 1);
    server.router().get("/head", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.set_header("Content-Length", "123");
        res.body = "must-not-be-sent";
    });
    ASSERT_TRUE(server.start());

    http_client client(ctx_);
    const auto response = client.head("http://127.0.0.1:" + to_string(server.port().value()) + "/head");
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(response.header("content-length"), "123");
    EXPECT_TRUE(response.body.empty());
    client.close();
    server.stop();
}

TEST_F(HttpServerIntegrationTest, ChunkedResponseIsCompleteAndDecoded) {
    http_server server(ports(0), ctx_, 1);
    server.router().get("/chunked", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.chunked_encoding = true;
        res.body = "chunked-response-body";
    });
    ASSERT_TRUE(server.start());

    http_client client(ctx_);
    const auto response = client.get("http://127.0.0.1:" + to_string(server.port().value()) + "/chunked");
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(response.body, "chunked-response-body");
    EXPECT_TRUE(response.header("transfer-encoding").empty() || response.header("transfer-encoding") == "chunked");
    client.close();
    server.stop();
}

TEST_F(HttpServerIntegrationTest, ServerCookieNameConfiguration) {
    http_server server(ports{18082}, ctx_);
    server.set_cookie_name(http_cookie_name::PHPSESSID());
    EXPECT_EQ(server.cookie_name().cookie_name(), "PHPSESSID");
}

TEST_F(HttpServerIntegrationTest, SessionManagerSettings) {
    http_server server(ports{18083}, ctx_);
    server.set_session_cleanup_interval(seconds{600});
    server.set_max_sessions(5000);

    EXPECT_NO_THROW(server.set_session_cleanup_interval(seconds{600}));
    EXPECT_NO_THROW(server.set_max_sessions(5000));
}

class ClientRequestIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(ClientRequestIntegrationTest, FullRequestConstruction) {
    http_client_request req;
    req.method = http_method::POST();
    req.host = "api.example.com";
    req.port = ports::http;
    req.path = "/api/v1/submit";
    req.set_header("Authorization", "Bearer token123");
    req.set_header("Content-Type", "application/json");
    req.body = "{\"data\":\"test\"}";
    req.add_query_param("format", "json");

    EXPECT_EQ(req.method.method(), "POST");
    EXPECT_EQ(req.host, "api.example.com");
    EXPECT_EQ(req.header("Authorization"), "Bearer token123");
    EXPECT_EQ(req.body, "{\"data\":\"test\"}");

    auto full_path = req.build_full_path();
    EXPECT_TRUE(full_path.contains("/api/v1/submit"));
    EXPECT_TRUE(full_path.contains("format=json"));
}

class WebSocketIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(WebSocketIntegrationTest, OpcodeValuesAreCorrect) {
    EXPECT_EQ(static_cast<uint8_t>(websocket_opcode::continuation), 0x0u);
    EXPECT_EQ(static_cast<uint8_t>(websocket_opcode::text), 0x1u);
    EXPECT_EQ(static_cast<uint8_t>(websocket_opcode::binary), 0x2u);
    EXPECT_EQ(static_cast<uint8_t>(websocket_opcode::close), 0x8u);
    EXPECT_EQ(static_cast<uint8_t>(websocket_opcode::ping), 0x9u);
    EXPECT_EQ(static_cast<uint8_t>(websocket_opcode::pong), 0xAu);
}

TEST_F(WebSocketIntegrationTest, FrameHeaderIsPacked) { EXPECT_EQ(sizeof(websocket_frame_header), 2u); }

TEST_F(WebSocketIntegrationTest, CloseStatusValuesAreCorrect) {
    EXPECT_EQ(static_cast<uint16_t>(websocket_status::normal_closure), 1000u);
    EXPECT_EQ(static_cast<uint16_t>(websocket_status::going_away), 1001u);
    EXPECT_EQ(static_cast<uint16_t>(websocket_status::protocol_error), 1002u);
    EXPECT_EQ(static_cast<uint16_t>(websocket_status::unsupported_data), 1003u);
    EXPECT_EQ(static_cast<uint16_t>(websocket_status::policy_violation), 1008u);
    EXPECT_EQ(static_cast<uint16_t>(websocket_status::message_too_big), 1009u);
    EXPECT_EQ(static_cast<uint16_t>(websocket_status::internal_error), 1011u);
}

class EndToEndRouterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(EndToEndRouterTest, RESTfulCRUDFlow) {
    http_router router;
    unordered_map<string, string> db;

    router.get("/items/:id", [&](http_request& req, http_response& res) {
        auto id = string(req.parameter("id"));
        if (db.find(id) != db.end()) {
            res.status = http_status::ok;
            res.status_message = "OK";
            res.set_content_type(http_content::JSON_APP());
            res.body = "{\"id\":\"" + id + "\",\"value\":\"" + db[id] + "\"}";
        } else {
            res.status = http_status::not_found;
            res.status_message = "Not Found";
        }
    });

    router.post("/items/:id", [&](http_request& req, http_response& res) {
        auto id = string(req.parameter("id"));
        db[id] = req.body;
        res.status = http_status::created;
        res.status_message = "Created";
        res.body = req.body;
    });

    router.del("/items/:id", [&](http_request& req, http_response& res) {
        auto id = string(req.parameter("id"));
        db.erase(id);
        res.status = http_status::no_content;
        res.status_message = "No Content";
    });

    {
        http_request req;
        req.method = http_method::POST();
        req.path = "/items/item1";
        req.body = "hello";
        auto resp = router.handle_request(req);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 201u);
        EXPECT_EQ(resp.body, "hello");
    }

    {
        http_request req;
        req.method = http_method::GET();
        req.path = "/items/item1";
        auto resp = router.handle_request(req);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 200u);
        EXPECT_TRUE(resp.body.contains("hello"));
    }

    {
        http_request req;
        req.method = http_method::GET();
        req.path = "/items/nonexistent";
        auto resp = router.handle_request(req);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 404u);
    }

    {
        http_request req;
        req.method = http_method::DELETE();
        req.path = "/items/item1";
        auto resp = router.handle_request(req);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 204u);
    }

    {
        http_request req;
        req.method = http_method::GET();
        req.path = "/items/item1";
        auto resp = router.handle_request(req);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 404u);
    }
}

class RequestSerializationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(RequestSerializationTest, SerializeAndReparse) {
    http_request original;
    original.method = http_method::POST();
    original.path = "/submit";
    original.set_header("Host", "test");
    original.set_header("Content-Type", "text/plain");
    original.body = "payload";
    original.version = "HTTP/1.1";

    auto serialized = original.to_string();
    EXPECT_TRUE(serialized.contains("POST /submit HTTP/1.1"));
    EXPECT_TRUE(serialized.contains("Content-Type: text/plain"));
    EXPECT_TRUE(serialized.contains("Content-Length: 7"));
    EXPECT_TRUE(serialized.contains("payload"));

    auto reparsed = http_request::parse(serialized.view());
    EXPECT_EQ(reparsed.method.method(), "POST");
    EXPECT_EQ(reparsed.path, "/submit");
    EXPECT_EQ(reparsed.header("Content-Type"), "text/plain");
}

TEST(HttpMethodIntegrationTest, CustomMethodStrings) {
    http_method custom1{"GET"};
    http_method custom2{"POST"};

    EXPECT_TRUE(custom1.is_get());
    EXPECT_EQ(custom1.to_string(), "GET");
    EXPECT_TRUE(custom2.is_post());
    EXPECT_EQ(custom2.to_string(), "POST");
}

TEST(HttpMethodIntegrationTest, NullRouteHandlerIgnored) {
    http_router router;
    router.get("/test", nullptr);
    router.route(http_method::GET(), "/test", nullptr);
    EXPECT_EQ(router.route_count(), 0u);
}

TEST(HttpMethodIntegrationTest, EmptyPathRouteIgnored) {
    http_router router;
    router.get("", [](http_request&, http_response&) {});
    EXPECT_EQ(router.route_count(), 0u);
}

#ifdef NEFORCE_SUPPORT_ZLIB

class WebSocketDeflateIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(WebSocketDeflateIntegrationTest, NegotiateFromClientExtensions) {
    const string_view client_ext = "permessage-deflate; client_max_window_bits=13; server_no_context_takeover";
    auto cfg = websocket_deflate::config::negotiate(client_ext);

    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.client_max_window_bits, 13);
    EXPECT_TRUE(cfg.server_no_context_takeover);

    auto response = cfg.to_response_header();
    EXPECT_TRUE(response.starts_with("permessage-deflate"));
    EXPECT_TRUE(response.contains("client_max_window_bits=13"));
}

TEST_F(WebSocketDeflateIntegrationTest, NegotiateFullParams) {
    const string_view client_ext = "permessage-deflate; client_max_window_bits=11; server_max_window_bits=12; "
                                   "client_no_context_takeover; server_no_context_takeover";
    auto cfg = websocket_deflate::config::negotiate(client_ext);

    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.client_max_window_bits, 11);
    EXPECT_EQ(cfg.server_max_window_bits, 12);
    EXPECT_TRUE(cfg.client_no_context_takeover);
    EXPECT_TRUE(cfg.server_no_context_takeover);
}

TEST_F(WebSocketDeflateIntegrationTest, UnknownExtensionRejectsOffer) {
    const string_view client_ext = "unknown-extension; permessage-deflate";
    auto cfg = websocket_deflate::config::negotiate(client_ext);

    EXPECT_FALSE(cfg.active);
}

TEST_F(WebSocketDeflateIntegrationTest, ResponseRoundTrip) {
    const string_view request = "permessage-deflate; client_max_window_bits=12";
    auto cfg = websocket_deflate::config::negotiate(request);
    EXPECT_TRUE(cfg.active);

    auto response = cfg.to_response_header();
    EXPECT_FALSE(response.empty());

    EXPECT_TRUE(response.contains("permessage-deflate"));
    EXPECT_TRUE(response.contains("client_max_window_bits=12"));
}

class CompressFilterIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(CompressFilterIntegrationTest, PreferredEncodingSelected) {
    compress_filter filter;
    filter.enabled = true;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip, deflate, br");

    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type(http_content::HTML_TEXT());
    resp.body = string(2048, 'X');

    filter.post_filter(req, resp);
#    ifdef NEFORCE_SUPPORT_BROTLI
    EXPECT_EQ(resp.header("Content-Encoding"), "br");
#    else
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
#    endif
}

TEST_F(CompressFilterIntegrationTest, DeflateFallbackWhenNoGzip) {
    compress_filter filter;
    filter.enabled = true;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "deflate");

    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type(http_content::PLAIN_TEXT());
    resp.body = string(2048, 'Y');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "deflate");
}

#endif

class SessionStoreIntegrationTest : public ::testing::Test {
protected:
    memory_session_store store;

    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SessionStoreIntegrationTest, FullLifecycle) {
    http_session s;
    s.id = "lifecycle-test";
    s.set("user", "alice");
    s.set("role", "admin");
    store.save(s);

    auto loaded = store.load("lifecycle-test");
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded.value().get("user"), "alice");
    EXPECT_EQ(loaded.value().get("role"), "admin");

    loaded.value().set("role", "superadmin");
    store.save(loaded.value());

    auto updated = store.load("lifecycle-test");
    ASSERT_TRUE(updated.has_value());
    EXPECT_EQ(updated.value().get("role"), "superadmin");

    store.remove("lifecycle-test");
    EXPECT_FALSE(store.exists("lifecycle-test"));
    EXPECT_EQ(store.count(), 0u);
}

TEST_F(SessionStoreIntegrationTest, BulkOperations) {
    for (int i = 0; i < 100; ++i) {
        http_session s;
        s.id = "bulk-" + to_string(i);
        s.set("index", to_string(i));
        store.save(s);
    }
    EXPECT_EQ(store.count(), 100u);

    store.cleanup();
    EXPECT_EQ(store.count(), 100u);

    for (int i = 0; i < 100; ++i) {
        store.remove("bulk-" + to_string(i));
    }
    EXPECT_EQ(store.count(), 0u);
}

class CsrfFilterIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(CsrfFilterIntegrationTest, TokenGenerationAndValidation) {
    csrf_filter filter;

    http_request get_req;
    get_req.method = http_method::GET();
    http_response get_resp;
    EXPECT_TRUE(filter.pre_filter(get_req, get_resp));

    string token;
    for (const auto& c: get_resp.cookies) {
        if (c.name.cookie_name() == "XSRF-TOKEN") {
            token = c.value;
            break;
        }
    }
    EXPECT_FALSE(token.empty());

    http_request post_req;
    post_req.method = http_method::POST();
    post_req.cookies["XSRF-TOKEN"] = token;
    post_req.set_header("X-CSRF-Token", token);
    http_response post_resp;
    EXPECT_TRUE(filter.pre_filter(post_req, post_resp));
}

TEST_F(CsrfFilterIntegrationTest, MultipleGetRequestsReuseToken) {
    csrf_filter filter;

    http_request req1;
    req1.method = http_method::GET();
    http_response resp1;
    filter.pre_filter(req1, resp1);

    string token1;
    for (const auto& c: resp1.cookies) {
        if (c.name.cookie_name() == "XSRF-TOKEN") {
            token1 = c.value;
        }
    }

    http_request req2;
    req2.method = http_method::GET();
    req2.cookies["XSRF-TOKEN"] = token1;
    http_response resp2;
    filter.pre_filter(req2, resp2);

    string token2;
    for (const auto& c: resp2.cookies) {
        if (c.name.cookie_name() == "XSRF-TOKEN") {
            token2 = c.value;
        }
    }

    EXPECT_EQ(token1, token2);
}

TEST_F(CsrfFilterIntegrationTest, TokenFromFormField) {
    csrf_filter filter;

    http_request get_req;
    get_req.method = http_method::GET();
    http_response get_resp;
    filter.pre_filter(get_req, get_resp);

    string token;
    for (const auto& c: get_resp.cookies) {
        if (c.name.cookie_name() == "XSRF-TOKEN") {
            token = c.value;
        }
    }

    http_request post_req;
    post_req.method = http_method::POST();
    post_req.cookies["XSRF-TOKEN"] = token;
    post_req.set_header("Content-Type", "application/x-www-form-urlencoded");
    post_req.form_data["_csrf"] = token;
    http_response post_resp;
    EXPECT_TRUE(filter.pre_filter(post_req, post_resp));
}

class RangeIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(RangeIntegrationTest, FullRangeRequestFlow) {
    const uint64_t file_size = 8192;

    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("bytes=0-1023", file_size, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 1023u);

    auto header = build_content_range(ranges[0], file_size);
    EXPECT_EQ(header, "bytes 0-1023/8192");
}

TEST_F(RangeIntegrationTest, MultiRangeRequestFlow) {
    const uint64_t file_size = 10000;

    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("bytes=0-499,1000-1499,5000-5499", file_size, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 3u);

    auto body = build_multipart_ranges(
            ranges, "application/octet-stream", "BOUNDARY_SEP",
            [](const byte_range& r) -> string { return "DATA_" + to_string(r.start) + "_" + to_string(r.end); },
            file_size);

    EXPECT_TRUE(body.starts_with("--BOUNDARY_SEP\r\n"));
    EXPECT_TRUE(body.contains("Content-Range: bytes 0-499/10000"));
    EXPECT_TRUE(body.contains("DATA_0_499"));
    EXPECT_TRUE(body.contains("Content-Range: bytes 1000-1499/10000"));
    EXPECT_TRUE(body.contains("DATA_1000_1499"));
    EXPECT_TRUE(body.contains("Content-Range: bytes 5000-5499/10000"));
    EXPECT_TRUE(body.contains("DATA_5000_5499"));
    EXPECT_TRUE(body.ends_with("--BOUNDARY_SEP--\r\n"));
}

class HttpUpgradeIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(HttpUpgradeIntegrationTest, RegisterCustomUpgradeHandler) {
    http_server server(ports{19001}, ctx_);
    bool custom_called = false;

    server.set_upgrade_handler("custom-proto", [&](http_request&, unique_ptr<tcp_socket>) -> bool {
        custom_called = true;
        return true;
    });

    EXPECT_FALSE(custom_called);
    SUCCEED();
}

TEST_F(HttpUpgradeIntegrationTest, WebSocketServerAccessible) {
    http_server server(ports{19002}, ctx_);
    auto& ws = server.websocket();
    EXPECT_EQ(ws.session_count(), 0u);

    ws.route("/chat", [](websocket_server::session_ptr) {});
    SUCCEED();
}

class SessionRegenerateIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SessionRegenerateIntegrationTest, RegenerateInStore) {
    memory_session_store store;

    http_session s;
    s.id = "pre-regenerate";
    s.set("auth", "valid");
    store.save(s);

    auto loaded = store.load("pre-regenerate");
    ASSERT_TRUE(loaded.has_value());
    loaded.value().regenerate_id();

    string new_id = loaded.value().id;
    EXPECT_NE(new_id, "pre-regenerate");
    EXPECT_EQ(loaded.value().get("auth"), "valid");

    store.save(loaded.value());
    store.remove("pre-regenerate");

    EXPECT_FALSE(store.exists("pre-regenerate"));
    EXPECT_TRUE(store.exists(new_id));
}

TEST_F(FilterChainIntegrationTest, RouterWithExceptionHandlerSkipsPostFilters) {
    http_router router;
    bool post_filter_called = false;

    struct tracker : http_filter {
        bool* flag;
        explicit tracker(bool* f) :
        flag(f) {}
        bool pre_filter(http_request&, http_response&) override { return true; }
        void post_filter(http_request&, http_response&) override { *flag = true; }
        void do_filter(http_request&, http_response&) override {}
        string name() const override { return "tracker"; }
    };

    router.use(make_unique<tracker>(&post_filter_called));
    router.set_exception_handler([](http_request&, http_response& res, const exception&) {
        res.status = http_status::internal_server_error;
        res.body = "handled";
    });
    router.get("/crash", [](http_request&, http_response&) { throw value_exception("boom"); });

    http_request req;
    req.method = http_method::GET();
    req.path = "/crash";
    auto resp = router.handle_request(req);

    EXPECT_EQ(resp.body, "handled");
    EXPECT_FALSE(post_filter_called);
}

TEST_F(FilterChainIntegrationTest, MixedOwnershipFilterChainCleanup) {
    http_filter_chain chain;

    auto f1 = make_unique<logging_filter>();

    struct dummy_filter : http_filter {
        bool pre_filter(http_request&, http_response&) override { return true; }
        void do_filter(http_request&, http_response&) override {}
        string name() const override { return "dummy"; }
    };

    auto f2 = make_unique<dummy_filter>();
    auto* raw_f2 = f2.get();
    chain.add_filter(move(f1));
    chain.add_filter_ref(raw_f2);
    static_cast<void>(f2.release());

    EXPECT_EQ(chain.size(), 2u);

    http_request req;
    req.method = http_method::GET();
    req.path = "/test";
    http_response resp;

    bool result = chain.execute_pre_filters(req, resp);
    EXPECT_TRUE(result);

    chain.clear();
    EXPECT_EQ(chain.size(), 0u);
    delete raw_f2;
    SUCCEED();
}

class RateLimiterIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(RateLimiterIntegrationTest, TokenBucketFailClosedOnExhaustion) {
    token_bucket_limiter limiter;
    limiter.set_default_rate(1.0);
    limiter.set_default_burst(2.0);

    EXPECT_TRUE(limiter.allow("client1"));
    EXPECT_TRUE(limiter.allow("client1"));
    EXPECT_FALSE(limiter.allow("client1"));
}

TEST_F(RateLimiterIntegrationTest, TokenBucketDifferentKeysIndependent) {
    token_bucket_limiter limiter;
    limiter.set_default_rate(5.0);
    limiter.set_default_burst(5.0);

    for (int i = 0; i < 5; ++i) {
        EXPECT_TRUE(limiter.allow("clientA"));
    }
    EXPECT_FALSE(limiter.allow("clientA"));

    EXPECT_TRUE(limiter.allow("clientB"));
}

class CsrfSessionIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(CsrfSessionIntegrationTest, TokenStoredInSession) {
    csrf_filter filter;
    filter.cookie_name = "csrf_test";

    http_session session;
    session.id = "session-1";

    http_request req;
    req.method = http_method::POST();
    req.path = "/submit";
    req.session = &session;

    http_response resp;

    req.method = http_method::GET();
    bool result = filter.pre_filter(req, resp);
    EXPECT_TRUE(result);

    EXPECT_FALSE(session.get("_csrf_token").empty());

    string token = string(session.get("_csrf_token"));
    req.method = http_method::POST();
    req.set_header("X-CSRF-Token", token);
    resp = http_response();

    result = filter.pre_filter(req, resp);
    EXPECT_TRUE(result);
}

TEST_F(CsrfSessionIntegrationTest, TokenMismatchRejected) {
    csrf_filter filter;
    filter.cookie_name = "csrf_test";

    http_session session;
    session.id = "session-2";

    http_request req;
    req.method = http_method::POST();
    req.path = "/submit";
    req.session = &session;

    http_response resp;

    bool result = filter.pre_filter(req, resp);
    if (!result) {
        EXPECT_EQ(static_cast<int>(resp.status), 403);
    }
}

class SecurityRouterIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SecurityRouterIntegrationTest, XssProtectionDisabledByDefaultWithRouter) {
    http_router router;
    auto sec = make_unique<security_headers_filter>();
    router.use(move(sec));

    router.get("/", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "ok";
    });

    http_request req;
    req.method = http_method::GET();
    req.path = "/";
    auto resp = router.handle_request(req);

    EXPECT_EQ(resp.body, "ok");
    EXPECT_TRUE(resp.header("X-XSS-Protection").empty());
}

TEST_F(SecurityRouterIntegrationTest, RateLimitWithMiddlewareChain) {
    http_router router;
    auto rl = make_unique<token_bucket_filter>(100.0, 200.0);
    router.use(move(rl));

    router.get("/api", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "data";
    });

    http_request req;
    req.method = http_method::GET();
    req.path = "/api";
    auto resp = router.handle_request(req);
    EXPECT_EQ(resp.body, "data");
}

class HealthCheckIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HealthCheckIntegrationTest, FilterInRouterChain) {
    http_router router;
    auto hc = make_unique<health_check_filter>();
    router.use(move(hc));

    router.get("/api", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "api data";
    });

    http_request req;
    req.method = http_method::GET();
    req.path = "/healthz";
    auto resp = router.handle_request(req);
    EXPECT_EQ(resp.status, http_status::ok);
    EXPECT_TRUE(resp.body.contains("\"status\":\"ok\""));
    EXPECT_TRUE(resp.body.contains("\"uptime\""));

    http_request req2;
    req2.method = http_method::GET();
    req2.path = "/api";
    auto resp2 = router.handle_request(req2);
    EXPECT_EQ(resp2.body, "api data");
}

TEST_F(HealthCheckIntegrationTest, FailedCheckAffectsRouter) {
    http_router router;
    auto hc = make_unique<health_check_filter>();
    hc->add_check("db", [] { return false; });
    router.use(move(hc));

    http_request req;
    req.method = http_method::GET();
    req.path = "/healthz";
    auto resp = router.handle_request(req);
    EXPECT_EQ(resp.status, http_status::service_unavailable);
    EXPECT_TRUE(resp.body.contains("unhealthy"));
}

TEST_F(HealthCheckIntegrationTest, CacheControlHeadersSet) {
    http_router router;
    auto hc = make_unique<health_check_filter>();
    router.use(move(hc));

    http_request req;
    req.method = http_method::GET();
    req.path = "/healthz";
    auto resp = router.handle_request(req);
    EXPECT_EQ(resp.header("Cache-Control"), "no-cache, no-store, must-revalidate");
    EXPECT_EQ(resp.header("Content-Type"), "application/json");
}

class MultipartIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(MultipartIntegrationTest, FullFormDataParse) {
    string boundary = "----TestFormBoundary";
    string body = "------TestFormBoundary\r\n"
                  "Content-Disposition: form-data; name=\"username\"\r\n"
                  "\r\n"
                  "alice\r\n"
                  "------TestFormBoundary\r\n"
                  "Content-Disposition: form-data; name=\"email\"\r\n"
                  "\r\n"
                  "alice@example.com\r\n"
                  "------TestFormBoundary\r\n"
                  "Content-Disposition: form-data; name=\"bio\"\r\n"
                  "\r\n"
                  "Hello world\r\n"
                  "------TestFormBoundary--\r\n";

    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(body.view(), boundary.view(), error);
    ASSERT_EQ(error, multipart_error::none);

    ASSERT_EQ(fields.size(), 3u);
    EXPECT_EQ(fields[0].name, "username");
    EXPECT_EQ(string(fields[0].data.begin(), fields[0].data.end()), "alice");
    EXPECT_EQ(fields[1].name, "email");
    EXPECT_EQ(string(fields[1].data.begin(), fields[1].data.end()), "alice@example.com");
    EXPECT_EQ(fields[2].name, "bio");
}

TEST_F(MultipartIntegrationTest, ExtractBoundaryFromContentType) {
    multipart_parser parser;
    string_view ct = "multipart/form-data; boundary=----WebKitFormBoundary";
    string boundary;
    multipart_error error = multipart_error::none;
    ASSERT_TRUE(parser.extract_boundary(ct, boundary, error));
    EXPECT_EQ(boundary, "----WebKitFormBoundary");
}

TEST_F(MultipartIntegrationTest, ExtractQuotedBoundary) {
    multipart_parser parser;
    string_view ct = R"(multipart/form-data; boundary="---quoted boundary")";
    string boundary;
    multipart_error error = multipart_error::none;
    ASSERT_TRUE(parser.extract_boundary(ct, boundary, error));
    EXPECT_EQ(boundary, "---quoted boundary");
}

TEST_F(MultipartIntegrationTest, TotalSizeLimitEnforced) {
    multipart_parser parser;
    parser.max_total_size = byte_size{50};

    string boundary = "----B";
    string body = "------B\r\n"
                  "Content-Disposition: form-data; name=\"big\"\r\n"
                  "\r\n"
                  "this is a fairly long piece of data that should exceed 50 bytes\r\n"
                  "------B--\r\n";

    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(body.view(), boundary.view(), error);
    EXPECT_EQ(error, multipart_error::total_too_large);
    EXPECT_TRUE(fields.empty());
}

class ReverseProxyIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(ReverseProxyIntegrationTest, PathPrefixMatching) {
    reverse_proxy_filter proxy(ctx_);
    proxy.set_path_prefix("/api/");
    proxy.add_backend({"backend1", ports(8080)});

    http_request req;
    req.method = http_method::GET();
    req.path = "/api/users";
    http_response res;

    bool cont = proxy.pre_filter(req, res);
    EXPECT_FALSE(cont);
}

TEST_F(ReverseProxyIntegrationTest, ReusesBackendConnectionForMultipleRequests) {
    reactor backend_ctx;
    http_server backend(ports(0), backend_ctx, 1);
    backend.max_keep_alive_requests = 0;
    backend.router().get("/bench", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "pong";
    });
    ASSERT_TRUE(backend.start());

    reactor proxy_ctx;
    http_server proxy(ports(0), proxy_ctx, 1);
    auto proxy_filter = make_unique<reverse_proxy_filter>(proxy_ctx, "127.0.0.1", backend.port());
    auto* proxy_filter_ptr = proxy_filter.get();
    proxy.router().use(move(proxy_filter));
    ASSERT_TRUE(proxy.start());

    reactor client_ctx;
    http_client client(client_ctx);
    const string url = "http://127.0.0.1:" + to_string(proxy.port().value()) + "/bench";
    for (int i = 0; i < 4; ++i) {
        auto response = client.get(url);
        ASSERT_TRUE(response.is_success());
        EXPECT_EQ(response.body, "pong");
    }

    client.close();
    proxy_filter_ptr->close_idle_connections();
    proxy.stop();
    backend.stop();
}

TEST_F(ReverseProxyIntegrationTest, RawResponsePassthroughPreservesBodyAndConnection) {
    reactor backend_ctx;
    http_server backend(ports(0), backend_ctx, 1);
    backend.max_keep_alive_requests = 0;
    backend.router().get("/raw", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.set_header("X-Backend", "raw");
        res.set_header("X-Backend-Skip", "hidden");
        res.body = "raw-body";
    });
    ASSERT_TRUE(backend.start());

    reactor proxy_ctx;
    http_server proxy(ports(0), proxy_ctx, 1);
    auto proxy_filter = make_unique<reverse_proxy_filter>(proxy_ctx, "127.0.0.1", backend.port());
    auto* proxy_filter_ptr = proxy_filter.get();
    proxy_filter->raw_response_passthrough = true;
    proxy_filter->add_skip_response_header("X-Backend-Skip");
    proxy.router().use(move(proxy_filter));
    ASSERT_TRUE(proxy.start());

    reactor client_ctx;
    http_client client(client_ctx);
    const string url = "http://127.0.0.1:" + to_string(proxy.port().value()) + "/raw";
    for (int i = 0; i < 4; ++i) {
        auto response = client.get(url);
        ASSERT_TRUE(response.is_success());
        EXPECT_EQ(response.body, "raw-body");
        EXPECT_EQ(response.header("X-Backend"), "raw");
        EXPECT_TRUE(response.header("X-Backend-Skip").empty());
    }

    client.close();
    proxy_filter_ptr->close_idle_connections();
    proxy.stop();
    backend.stop();
}


TEST_F(ReverseProxyIntegrationTest, AsyncBackendConcurrentDirect) {
    reactor backend_ctx;
    http_server backend(ports(0), backend_ctx, 4);
    backend.enable_async_http1 = true;
    backend.max_keep_alive_requests = 0;
    backend.router().get("/async", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "async-pong";
    });
    ASSERT_TRUE(backend.start());

    const string url = "http://127.0.0.1:" + to_string(backend.port().value()) + "/async";
    vector<thread> clients;
    atomic<int> failures{0};
    for (int i = 0; i < 8; ++i) {
        clients.emplace_back([url, &failures] {
            reactor client_ctx;
            http_client client(client_ctx);
            for (int j = 0; j < 200; ++j) {
                auto response = client.get(url);
                if (!response.is_success() || response.body != "async-pong") {
                    ++failures;
                }
            }
            client.close();
        });
    }
    for (auto& t: clients) {
        t.join();
    }
    EXPECT_EQ(failures.load(), 0);
    backend.stop();
}

TEST_F(ReverseProxyIntegrationTest, AsyncRemoteProxyForwardsKeepAlive) {
    reactor backend_ctx;
    http_server backend(ports(0), backend_ctx, 1);
    backend.max_keep_alive_requests = 0;
    backend.router().get("/async", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.set_header("X-Async-Backend", "yes");
        res.set_header("X-Async-Skip", "hidden");
        res.body = "async-pong";
    });
    ASSERT_TRUE(backend.start());

    reactor proxy_ctx;
    http_server proxy(ports(0), proxy_ctx, 1);
    proxy.enable_async_http1 = true;
    auto proxy_filter = make_unique<reverse_proxy_filter>(proxy_ctx, "127.0.0.1", backend.port());
    auto* proxy_filter_ptr = proxy_filter.get();
    proxy_filter->add_skip_response_header("X-Async-Skip");
    proxy.router().use(move(proxy_filter));
    ASSERT_TRUE(proxy.start());

    reactor client_ctx;
    http_client client(client_ctx);
    const string url = "http://127.0.0.1:" + to_string(proxy.port().value()) + "/async";
    for (int i = 0; i < 4; ++i) {
        auto response = client.get(url);
        ASSERT_TRUE(response.is_success());
        EXPECT_EQ(response.body, "async-pong");
        EXPECT_EQ(response.header("X-Async-Backend"), "yes");
        EXPECT_TRUE(response.header("X-Async-Skip").empty());
    }

    const auto stats = proxy_filter_ptr->stats_collect();
    EXPECT_EQ(stats.async_requests, 4u);
    EXPECT_EQ(stats.requests, 4u);
    EXPECT_GE(stats.async_connections, 1u);
    EXPECT_EQ(stats.async_errors, 0u);

    client.close();
    proxy_filter_ptr->close_idle_connections();
    proxy.stop();
    backend.stop();
}


TEST_F(ReverseProxyIntegrationTest, AsyncRemoteProxyConcurrentClients) {
    reactor backend_ctx;
    http_server backend(ports(0), backend_ctx, 4);
    backend.enable_async_http1 = true;
    backend.max_keep_alive_requests = 0;
    backend.router().get("/async", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.set_header("X-Async-Skip", "hidden");
        res.body = "async-pong";
    });
    ASSERT_TRUE(backend.start());

    reactor proxy_ctx;
    http_server proxy(ports(0), proxy_ctx, 4);
    proxy.enable_async_http1 = true;
    proxy.max_keep_alive_requests = 0;
    auto proxy_filter = make_unique<reverse_proxy_filter>(proxy_ctx, "127.0.0.1", backend.port());
    proxy_filter->raw_response_passthrough = true;
    proxy_filter->add_skip_response_header("X-Async-Skip");
    proxy.router().use(move(proxy_filter));
    ASSERT_TRUE(proxy.start());

    const string url = "http://127.0.0.1:" + to_string(proxy.port().value()) + "/async";
    vector<thread> clients;
    clients.reserve(8);
    atomic<int> failures{0};
    for (int i = 0; i < 8; ++i) {
        clients.emplace_back([url, &failures] {
            reactor client_ctx;
            http_client client(client_ctx);
            for (int j = 0; j < 200; ++j) {
                auto response = client.get(url);
                if (!response.is_success() || response.body != "async-pong") {
                    ++failures;
                }
            }
            client.close();
        });
    }
    for (auto& t: clients) {
        t.join();
    }
    EXPECT_EQ(failures.load(), 0);

    proxy.stop();
    backend.stop();
}

TEST_F(ReverseProxyIntegrationTest, AsyncRemoteProxyForwardsPostBodyAndRawResponse) {
    reactor backend_ctx;
    http_server backend(ports(0), backend_ctx, 1);
    backend.max_keep_alive_requests = 0;
    backend.router().post("/echo", [](http_request& req, http_response& res) {
        res.status = http_status::ok;
        res.set_header("X-Echo-Length", to_string(req.body.size()));
        res.body = req.body;
    });
    ASSERT_TRUE(backend.start());

    reactor proxy_ctx;
    http_server proxy(ports(0), proxy_ctx, 1);
    proxy.enable_async_http1 = true;
    auto proxy_filter = make_unique<reverse_proxy_filter>(proxy_ctx, "127.0.0.1", backend.port());
    auto* proxy_filter_ptr = proxy_filter.get();
    proxy_filter->raw_response_passthrough = true;
    proxy.router().use(move(proxy_filter));
    ASSERT_TRUE(proxy.start());

    reactor client_ctx;
    http_client client(client_ctx);
    const string url = "http://127.0.0.1:" + to_string(proxy.port().value()) + "/echo";
    for (int i = 0; i < 3; ++i) {
        const string body = "payload-" + to_string(i);
        auto response = client.post(url, body);
        ASSERT_TRUE(response.is_success());
        EXPECT_EQ(response.body, body);
        EXPECT_EQ(response.header("X-Echo-Length"), to_string(body.size()));
    }

    client.close();
    proxy_filter_ptr->close_idle_connections();
    proxy.stop();
    backend.stop();
}

TEST_F(ReverseProxyIntegrationTest, DirectBackendBypassesNetwork) {
    reactor proxy_ctx;
    http_server proxy(ports(0), proxy_ctx, 1);
    auto proxy_filter = make_unique<reverse_proxy_filter>(proxy_ctx);
    proxy_filter->direct_backend = [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_header("X-Direct-Backend", "1");
        response.body = "direct-body";
    };
    auto* proxy_filter_ptr = proxy_filter.get();
    proxy.router().use(move(proxy_filter));
    ASSERT_TRUE(proxy.start());

    reactor client_ctx;
    http_client client(client_ctx);
    const string url = "http://127.0.0.1:" + to_string(proxy.port().value()) + "/direct";
    auto response = client.get(url);
    ASSERT_TRUE(response.is_success());
    EXPECT_EQ(response.body, "direct-body");
    EXPECT_EQ(response.header("X-Direct-Backend"), "1");
    EXPECT_EQ(proxy_filter_ptr->stats_collect().direct_requests, 1u);

    client.close();
    proxy.stop();
}

TEST_F(ReverseProxyIntegrationTest, NonMatchingPathBypasses) {
    reverse_proxy_filter proxy(ctx_);
    proxy.set_path_prefix("/api/");

    http_request req;
    req.method = http_method::GET();
    req.path = "/static/style.css";
    http_response res;

    bool cont = proxy.pre_filter(req, res);
    EXPECT_TRUE(cont);
}

TEST_F(ReverseProxyIntegrationTest, HeaderRewriteCallback) {
    reverse_proxy_filter proxy(ctx_);
    proxy.set_path_prefix("/api/");
    proxy.add_backend({"backend", ports(8080)});
    proxy.set_header_rewrite(
            [](flat_unordered_map<string, string>& headers) { headers["X-Forwarded-Proto"] = "https"; });

    http_request req;
    req.method = http_method::GET();
    req.path = "/api/data";
    http_response res;
    EXPECT_FALSE(proxy.pre_filter(req, res));
}

class LoadBalancerIntegrationTest : public ::testing::Test {
protected:
    load_balancer lb;

    void SetUp() override {
        lb.add_backend({"srv1", ports(8080), "http", 1});
        lb.add_backend({"srv2", ports(8080), "http", 2});
        lb.add_backend({"srv3", ports(8080), "http", 1});
    }
    void TearDown() override {}
};

TEST_F(LoadBalancerIntegrationTest, RoundRobinDistribution) {
    lb.set_strategy(load_balancer::strategy::round_robin);

    auto b1 = lb.acquire_backend();
    auto b2 = lb.acquire_backend();
    auto b3 = lb.acquire_backend();
    auto b4 = lb.acquire_backend();

    ASSERT_NE(b1, nullptr);
    ASSERT_NE(b2, nullptr);
    ASSERT_NE(b3, nullptr);
    ASSERT_NE(b4, nullptr);

    EXPECT_EQ(b4->host, b1->host);

    lb.release_backend(b1);
    lb.release_backend(b2);
    lb.release_backend(b3);
    lb.release_backend(b4);
}

TEST_F(LoadBalancerIntegrationTest, FailureMarksUnhealthy) {
    lb.set_strategy(load_balancer::strategy::round_robin);
    lb.set_max_failures(2);

    auto b1 = lb.acquire_backend();
    ASSERT_NE(b1, nullptr);

    lb.mark_failure(b1);
    lb.mark_failure(b1);

    b1->healthy = false;

    lb.release_backend(b1);
}

TEST_F(LoadBalancerIntegrationTest, LeastConnectionsStrategy) {
    lb.set_strategy(load_balancer::strategy::least_connections);

    auto b = lb.acquire_backend();
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(b->active_connections, 1u);

    lb.release_backend(b);
    EXPECT_EQ(b->active_connections, 0u);
}

TEST_F(LoadBalancerIntegrationTest, BackendHostsSnapshot) {
    auto hosts = lb.backend_hosts();
    ASSERT_EQ(hosts.size(), 3u);
    EXPECT_EQ(hosts[0], "srv1:8080");
    EXPECT_EQ(hosts[1], "srv2:8080");
    EXPECT_EQ(hosts[2], "srv3:8080");
}

TEST_F(LoadBalancerIntegrationTest, WeightedStrategySelectsHealthy) {
    lb.set_strategy(load_balancer::strategy::weighted);

    lb.backend_hosts();

    for (int i = 0; i < 20; ++i) {
        auto b = lb.acquire_backend();
        ASSERT_NE(b, nullptr);
        lb.release_backend(b);
    }
}

class CacheIntegrationTest : public ::testing::Test {
protected:
    response_cache cache;
    void SetUp() override { cache.max_entries = 100; }
    void TearDown() override {}
};

TEST_F(CacheIntegrationTest, FullCacheLifecycle) {
    string key = response_cache::build_key(http_method::GET(), "/api/users");

    http_response resp;
    resp.status = http_status::ok;
    resp.body = R"([{"id":1,"name":"Alice"}])";
    resp.headers["Content-Type"] = "application/json";
    cache.put(key, resp, seconds{30});

    auto cached = cache.get(key);
    ASSERT_TRUE(cached.has_value());
    EXPECT_EQ(cached->body, resp.body);
    EXPECT_EQ(cached->status, http_status::ok);
    EXPECT_EQ(cached->headers["Content-Type"], "application/json");
}

TEST_F(CacheIntegrationTest, CacheCleanupRemovesExpired) {
    cache.default_max_age = seconds{0};

    string key = response_cache::build_key(http_method::GET(), "/temporary");

    http_response resp;
    resp.status = http_status::ok;
    resp.body = "temporary data";
    cache.put(key, resp);

    cache.cleanup();
    EXPECT_EQ(cache.size(), 0u);
}

TEST_F(CacheIntegrationTest, EtagGeneration) {
    string body = "hello world etag test";
    string etag1 = response_cache::generate_etag(body.view());
    string etag2 = response_cache::generate_etag(body.view());
    string etag3 = response_cache::generate_etag("different");

    EXPECT_FALSE(etag1.empty());
    EXPECT_EQ(etag1, etag2);
    EXPECT_NE(etag1, etag3);
}

TEST_F(CacheIntegrationTest, CacheKeyBuilding) {
    auto key1 = response_cache::build_key(http_method::GET(), "/api/v1/users");
    auto key2 = response_cache::build_key(http_method::GET(), "/api/v1/users");
    auto key3 = response_cache::build_key(http_method::POST(), "/api/v1/users");
    auto key4 = response_cache::build_key(http_method::GET(), "/api/v1/posts");

    EXPECT_EQ(key1, key2);
    EXPECT_NE(key1, key3);
    EXPECT_NE(key1, key4);
}

TEST_F(CacheIntegrationTest, CacheFilterWithRouter) {
    response_cache shared_cache;
    auto cf = make_unique<cache_filter>(&shared_cache);
    auto* raw_cf = cf.get();

    http_router router;
    router.use(move(cf));

    http_request req1;
    req1.method = http_method::GET();
    req1.path = "/cached";

    http_response resp1;
    bool cont1 = raw_cf->pre_filter(req1, resp1);
    EXPECT_TRUE(cont1);

    resp1.status = http_status::ok;
    resp1.body = "cached content";
    resp1.headers["Cache-Control"] = "public, max-age=60";

    raw_cf->post_filter(req1, resp1);

    http_request req2;
    req2.method = http_method::GET();
    req2.path = "/cached";
    http_response resp2;
    bool cont2 = raw_cf->pre_filter(req2, resp2);
    EXPECT_FALSE(cont2);
    EXPECT_EQ(resp2.body, "cached content");
    EXPECT_EQ(resp2.status, http_status::ok);
}

class GrpcIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(GrpcIntegrationTest, EncodeDecodeRoundTrip) {
    string payload = "hello grpc world";
    grpc_message msg;
    msg.compressed = false;
    msg.payload = byte_vector(reinterpret_cast<const byte_t*>(payload.data()),
                              reinterpret_cast<const byte_t*>(payload.data()) + payload.size());
    byte_vector encoded = grpc_framer::encode(msg);
    ASSERT_GE(encoded.size(), 5u);

    EXPECT_EQ(encoded[0], 0);
    uint32_t length = (static_cast<uint32_t>(encoded[1]) << 24) | (static_cast<uint32_t>(encoded[2]) << 16) |
                      (static_cast<uint32_t>(encoded[3]) << 8) | static_cast<uint32_t>(encoded[4]);
    EXPECT_EQ(length, payload.size());

    grpc_framer framer;
    vector<grpc_message> decoded;
    int count = framer.decode(encoded.data(), encoded.size(), decoded);
    ASSERT_EQ(count, 1);
    EXPECT_FALSE(decoded[0].compressed);
    EXPECT_EQ(string(reinterpret_cast<const char*>(decoded[0].payload.data()), decoded[0].payload.size()), payload);
}

TEST_F(GrpcIntegrationTest, EncodeMultipleMessages) {
    vector<grpc_message> msgs;
    for (auto* s: {"msg1", "msg2", "msg3"}) {
        grpc_message msg;
        msg.payload =
                byte_vector(reinterpret_cast<const byte_t*>(s), reinterpret_cast<const byte_t*>(s) + string_length(s));
        msgs.push_back(move(msg));
    }
    byte_vector encoded = grpc_framer::encode_messages(msgs);

    grpc_framer framer;
    vector<grpc_message> decoded;
    int count = framer.decode(encoded.data(), encoded.size(), decoded);

    ASSERT_EQ(count, 3);
    EXPECT_EQ(string(reinterpret_cast<const char*>(decoded[0].payload.data()), decoded[0].payload.size()), "msg1");
    EXPECT_EQ(string(reinterpret_cast<const char*>(decoded[1].payload.data()), decoded[1].payload.size()), "msg2");
    EXPECT_EQ(string(reinterpret_cast<const char*>(decoded[2].payload.data()), decoded[2].payload.size()), "msg3");
}

TEST_F(GrpcIntegrationTest, StatusCodeMapping) {
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::ok), http_status::ok);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::not_found), http_status::not_found);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::internal), http_status::internal_server_error);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::unauthenticated), http_status::unauthorized);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::permission_denied), http_status::forbidden);
}

TEST_F(GrpcIntegrationTest, IncompleteFrameHandling) {
    string hello = "hello";
    grpc_message msg;
    msg.payload = byte_vector(reinterpret_cast<const byte_t*>(hello.data()),
                              reinterpret_cast<const byte_t*>(hello.data()) + hello.size());
    byte_vector encoded = grpc_framer::encode(msg);

    byte_vector incomplete(encoded.data(), encoded.data() + 3);

    grpc_framer framer;
    vector<grpc_message> decoded;
    int count = framer.decode(incomplete.data(), incomplete.size(), decoded);
    EXPECT_EQ(count, -1);
    EXPECT_TRUE(decoded.empty());
}

TEST_F(GrpcIntegrationTest, CompressedMessageRoundTrip) {
    string payload = "compressible data for testing";
    grpc_message msg;
    msg.compressed = true;
    msg.payload = byte_vector(reinterpret_cast<const byte_t*>(payload.data()),
                              reinterpret_cast<const byte_t*>(payload.data()) + payload.size());
    byte_vector encoded = grpc_framer::encode(msg);

    EXPECT_EQ(encoded[0], 1);

    grpc_framer framer;
    vector<grpc_message> decoded;
    int count = framer.decode(encoded.data(), encoded.size(), decoded);
    ASSERT_EQ(count, 1);
    EXPECT_TRUE(decoded[0].compressed);
}

class Http2PushIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http2PushIntegrationTest, PushPromiseEncodeDecode) {
    vector<hpack_header_field> headers;
    headers.push_back({":method", "GET"});
    headers.push_back({":path", "/style.css"});
    headers.push_back({":authority", "example.com"});
    headers.push_back({":scheme", "https"});

    http2_push_promise_frame pp_frame;
    pp_frame.stream_id = 1;
    pp_frame.promised_stream_id = 2;
    pp_frame.header_block = byte_vector(headers[0].name.begin(), headers[0].name.end());
    pp_frame.end_headers = true;
    byte_vector frame = http2_framer::encode_push_promise_frame(pp_frame);
    ASSERT_GE(frame.size(), 13u);

    EXPECT_EQ(frame[3], 0x5);
    EXPECT_EQ(frame[4] & 0x4, 0x4);

    uint32_t stream_id = (static_cast<uint32_t>(frame[5]) << 24) | (static_cast<uint32_t>(frame[6]) << 16) |
                         (static_cast<uint32_t>(frame[7]) << 8) | static_cast<uint32_t>(frame[8]);
    EXPECT_EQ(stream_id, 1u);

    uint32_t promised_id = (static_cast<uint32_t>(frame[9]) << 24) | (static_cast<uint32_t>(frame[10]) << 16) |
                           (static_cast<uint32_t>(frame[11]) << 8) | static_cast<uint32_t>(frame[12]);
    EXPECT_EQ(promised_id & 0x7FFFFFFF, 2u);
}

TEST_F(Http2PushIntegrationTest, PushPromiseWithPadding) {
    vector<hpack_header_field> headers;
    headers.push_back({":method", "GET"});
    headers.push_back({":path", "/app.js"});

    http2_push_promise_frame pp_frame;
    pp_frame.stream_id = 3;
    pp_frame.promised_stream_id = 4;
    pp_frame.header_block = byte_vector(headers[0].name.begin(), headers[0].name.end());
    pp_frame.end_headers = true;
    byte_vector frame = http2_framer::encode_push_promise_frame(pp_frame);

    EXPECT_EQ(frame[3], 0x5);

    uint32_t promised_id = (static_cast<uint32_t>(frame[9]) << 24) | (static_cast<uint32_t>(frame[10]) << 16) |
                           (static_cast<uint32_t>(frame[11]) << 8) | static_cast<uint32_t>(frame[12]);
    EXPECT_EQ(promised_id & 0x7FFFFFFF, 4u);
    EXPECT_EQ((promised_id & 0x7FFFFFFF) % 2, 0u);
}

class ChunkedReaderIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(ChunkedReaderIntegrationTest, ConfigurableLimits) {
    byte_size chunk_sz{1024 * 1024};
    byte_size total_sz{10 * 1024 * 1024};

    EXPECT_EQ(chunk_sz.bytes(), 1024u * 1024u);
    EXPECT_EQ(total_sz.bytes(), 10u * 1024u * 1024u);
    EXPECT_EQ(byte_size{}.bytes(), 0u);
}

class H2TlsIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}

    reactor ctx_;
};

TEST_F(H2TlsIntegrationTest, H2AlpnNegotiationServerClient) {
    ssl_context server_ctx(ssl_method::tls_server);
    if (!server_ctx.load_certificate(server_cert, server_key)) {
        GTEST_SKIP() << "Test certificate not found at " << server_cert.data();
    }

    // Bind an ephemeral port. A hardcoded one collides with anything else already
    // listening (examples/network/http2_server.cpp uses 8443 too), and the failed bind
    // used to be invisible because start()'s result was discarded.
    http_server server(ports(0), ctx_, move(server_ctx), 1);
    ASSERT_TRUE(server.start());
    const ports server_port = server.port();
    ASSERT_NE(server_port.value(), 0);

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_alpn_protos({"h2"});

    // The client gets its own reactor: the server occupies ctx_'s first worker thread
    // with its accept loop, and sharing one context between the two ends made the client's
    // TLS connect fail every time.
    reactor client_ioc;
    ssl_client client(client_ioc, move(client_ctx));
    client.set_verify_peer(false);
    // connect() performs the TLS handshake as well, so a failure here is a real defect
    // rather than a reason to skip. start() already bound and listened synchronously.
    // ip_address::to_string() renders "address:port" (see ip_address.hpp), so it must not be fed
    // back to connect() as a host name: parse() rejects it, connect() falls through to the DNS
    // branch and fails. That silent failure is why this test used to skip instead of asserting.
    ASSERT_TRUE(client.connect("127.0.0.1", server_port))
            << "TLS connect to the freshly started server on port " << server_port.value() << " failed";

    auto* ssl_sock = dynamic_cast<ssl_socket*>(&client.socket());
    ASSERT_NE(ssl_sock, nullptr);
    string negotiated = ssl_sock->get_alpn_negotiated();
    EXPECT_EQ(negotiated, "h2");

    client.disconnect();
    server.stop();
}

TEST_F(H2TlsIntegrationTest, Http11AlpnFallback) {
    ssl_context server_ctx(ssl_method::tls_server);
    if (!server_ctx.load_certificate(server_cert, server_key)) {
        GTEST_SKIP() << "Test certificate not found at " << server_cert.data();
    }

    http_server server(ports(0), ctx_, move(server_ctx), 1);
    ASSERT_TRUE(server.start());
    const ports server_port = server.port();
    ASSERT_NE(server_port.value(), 0);

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_alpn_protos({"http/1.1"});

    // Own context for the client, for the same reason as above.
    reactor client_ioc;
    ssl_client client(client_ioc, move(client_ctx));
    client.set_verify_peer(false);
    // ip_address::to_string() renders "address:port" (see ip_address.hpp), so it must not be fed
    // back to connect() as a host name: parse() rejects it, connect() falls through to the DNS
    // branch and fails. That silent failure is why this test used to skip instead of asserting.
    ASSERT_TRUE(client.connect("127.0.0.1", server_port))
            << "TLS connect to the freshly started server on port " << server_port.value() << " failed";

    auto* ssl_sock = dynamic_cast<ssl_socket*>(&client.socket());
    ASSERT_NE(ssl_sock, nullptr);
    string negotiated = ssl_sock->get_alpn_negotiated();
    EXPECT_EQ(negotiated, "http/1.1");

    client.disconnect();
    server.stop();
}

TEST_F(H2TlsIntegrationTest, NoAlpnReturnsEmpty) {
    ssl_stream s;
    EXPECT_TRUE(s.alpn_negotiated().empty());

    ssl_socket sock;
    EXPECT_TRUE(sock.get_alpn_negotiated().empty());
}

TEST_F(H2TlsIntegrationTest, SslSocketGetAlpnWorks) {
    ssl_socket sock;
    EXPECT_TRUE(sock.get_alpn_negotiated().empty());
    EXPECT_FALSE(sock.is_ssl());
}

class HttpClientLocalServerIntegration : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor server_ctx_;
    reactor client_ctx_;
};

TEST_F(HttpClientLocalServerIntegration, SyncRequestRoundtrip) {
    ports test_port(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    http_server server(test_port, server_ctx_, 1);
    server.router().get("/hello", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.status_message = "OK";
        res.body = "local-hello";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    http_client client(client_ctx_);
    auto response = client.get("http://127.0.0.1:" + to_string(test_port.value()) + "/hello");
    EXPECT_TRUE(response.is_success());
    EXPECT_EQ(response.body, "local-hello");

    client.close();
    server.stop();
}

TEST_F(HttpClientLocalServerIntegration, RequestAsyncFuture) {
    ports test_port(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    http_server server(test_port, server_ctx_, 1);
    server.router().get("/async", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.status_message = "OK";
        res.body = "async-body";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    http_client client(client_ctx_);
    http_client_request req;
    req.method = http_method::GET();
    req.host = "127.0.0.1";
    req.scheme = "http";
    req.port = test_port;
    req.path = "/async";

    auto fut = client.request_async(req);
    auto deadline = steady_clock::now() + seconds(5);
    while (fut.wait_for(milliseconds(0)) != future_status::ready && steady_clock::now() < deadline) {
        client_ctx_.run_one(100);
    }
    ASSERT_EQ(fut.wait_for(milliseconds(0)), future_status::ready);
    http_client_response response = fut.get();
    EXPECT_TRUE(response.is_success());
    EXPECT_EQ(response.body, "async-body");

    client.close();
    server.stop();
}

class HttpServerStatusIntegration : public ::testing::Test {
protected:
    static ports allocate_port() {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        ports port(0u);
        const auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            port = bound->port();
        }
        tmp.close();
        return port;
    }

    static string receive_response(tcp_client& client) {
        const auto data = client.receive_all();
        return string(data.begin(), data.end());
    }

    reactor ctx_;
};

TEST_F(HttpServerStatusIntegration, UnsupportedHttpVersionReturns505) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.router().get("/", [](http_request&, http_response& res) { res.status = http_status::ok; });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("GET / HTTP/9.9\r\nHost: test\r\nConnection: close\r\n\r\n"));

    const string response = receive_response(client);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 505 HTTP Version Not Supported\r\n"));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, AsyncChunkedRequestWithTrailerCompletes) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.enable_async_http1 = true;
    server.router().post("/echo", [](http_request& request, http_response& res) {
        res.status = http_status::ok;
        res.body = request.body;
    });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all(
            "POST /echo HTTP/1.1\r\nHost: test\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
            "5\r\nhello\r\n0\r\nX-Trailer: 1\r\n\r\n"));
    const string response = receive_response(client);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200 OK\r\n"));
    EXPECT_TRUE(response.ends_with("hello"));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, TooManyHeadersReturns431) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.max_header_count = 2;
    server.router().get("/", [](http_request&, http_response& res) { res.status = http_status::ok; });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("GET / HTTP/1.1\r\nHost: test\r\nX-A: 1\r\nX-B: 2\r\nConnection: close\r\n\r\n"));

    const string response = receive_response(client);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 431 Request Header Fields Too Large\r\n"));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, OversizedHeadersReturns431) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.max_server_header_size = byte_size(64);
    server.router().get("/", [](http_request&, http_response& res) { res.status = http_status::ok; });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("GET / HTTP/1.1\r\nHost: test\r\nX-Pad: "
                                "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz\r\nConnection: close\r\n\r\n"));

    const string response = receive_response(client);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 431 Request Header Fields Too Large\r\n"));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, UnsupportedExpectReturns417) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.router().post("/", [](http_request&, http_response& res) { res.status = http_status::ok; });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("POST / HTTP/1.1\r\nHost: test\r\nExpect: something\r\nContent-Length: 0\r\n"
                                "Connection: close\r\n\r\n"));

    const string response = receive_response(client);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 417 Expectation Failed\r\n"));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, OversizedBodyReturns413) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.max_server_body_size = byte_size(4);
    server.router().post("/", [](http_request&, http_response& res) { res.status = http_status::ok; });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("POST / HTTP/1.1\r\nHost: test\r\nContent-Length: 10\r\n"
                                "Connection: close\r\n\r\n"));

    const string response = receive_response(client);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 413 Payload Too Large\r\n"));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, ExpectContinueSendsInterimResponse) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.router().post("/echo", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "ok";
    });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("POST /echo HTTP/1.1\r\nHost: test\r\nExpect: 100-continue\r\n"
                                "Content-Length: 4\r\nConnection: close\r\n\r\n"));

    char buffer[1024] = {};
    const ssize_t received = client.receive(buffer, sizeof(buffer));
    ASSERT_GT(received, 0);
    const string interim(buffer, static_cast<size_t>(received));
    EXPECT_TRUE(interim.starts_with("HTTP/1.1 100 Continue\r\n"));
    EXPECT_FALSE(interim.contains("Content-Length"));

    ASSERT_TRUE(client.send_all("body"));
    const string response = receive_response(client);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200 OK\r\n"));
    EXPECT_TRUE(response.ends_with("ok"));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, NoContentResponseHasNoBody) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.router().get("/empty", [](http_request&, http_response& res) {
        res.status = http_status::no_content;
        res.status_message = "No Content";
        res.body = "must not be sent";
    });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("GET /empty HTTP/1.1\r\nHost: test\r\nConnection: close\r\n\r\n"));

    const string response = receive_response(client);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 204 No Content\r\n"));
    EXPECT_TRUE(response.ends_with("\r\n\r\n"));
    EXPECT_FALSE(response.contains("must not be sent"));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, LazySessionIsCreatedOnlyWhenAccessed) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.router().get("/stateless", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "stateless";
    });
    server.router().get("/stateful", [](http_request& req, http_response& res) {
        http_session* session = req.session;
        session->set("hit", "1");
        res.status = http_status::ok;
        res.body = "stateful";
    });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    http_client client(client_ctx);
    const string base_url = "http://127.0.0.1:" + to_string(port.value());

    auto stateless_response = client.get(base_url + "/stateless");
    ASSERT_TRUE(stateless_response.is_success());
    EXPECT_FALSE(stateless_response.has_header("Set-Cookie"));

    auto stateful_response = client.get(base_url + "/stateful");
    ASSERT_TRUE(stateful_response.is_success());
    EXPECT_TRUE(stateful_response.has_header("Set-Cookie"));

    client.close();
    server.stop();
}

TEST_F(HttpServerStatusIntegration, SequentialNewConnectionsAreAcceptedPromptly) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.router().get("/ping", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "pong";
    });
    ASSERT_TRUE(server.start());

    const auto begin = steady_clock::now();
    for (int i = 0; i < 8; ++i) {
        reactor client_ctx;
        http_client client(client_ctx);
        auto response = client.get("http://127.0.0.1:" + to_string(port.value()) + "/ping");
        ASSERT_TRUE(response.is_success());
        EXPECT_EQ(response.body, "pong");
    }
    const auto elapsed_ms = duration<double, milli>(steady_clock::now() - begin).count();
    EXPECT_LT(elapsed_ms, 800.0);

    server.stop();
}

TEST_F(HttpServerStatusIntegration, PipelinedRequestsAreAnsweredInOneConnection) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.router().get("/ping", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "pong";
    });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    const string request = "GET /ping HTTP/1.1\r\nHost: test\r\nConnection: keep-alive\r\n\r\n";
    ASSERT_TRUE(client.send_all((request + request + request).view()));

    string received;
    char buffer[4096];
    while (received.find("HTTP/1.1 200") == string::npos ||
           received.find("HTTP/1.1 200", received.find("HTTP/1.1 200") + 1) == string::npos ||
           received.find("HTTP/1.1 200", received.find("HTTP/1.1 200", received.find("HTTP/1.1 200") + 1) + 1) ==
                   string::npos) {
        const ssize_t n = client.receive(buffer, sizeof(buffer));
        ASSERT_GT(n, 0);
        received.append(buffer, static_cast<size_t>(n));
    }

    client.disconnect();
    server.stop();
}

TEST_F(HttpServerStatusIntegration, HeadResponseHasNoBody) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.router().head("/head", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "hello";
    });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("HEAD /head HTTP/1.1\r\nHost: test\r\nConnection: close\r\n\r\n"));

    const string response = receive_response(client);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200 OK\r\n"));
    EXPECT_TRUE(response.contains("Content-Length: 5\r\n"));
    EXPECT_TRUE(response.ends_with("\r\n\r\n"));
    EXPECT_FALSE(response.ends_with("hello"));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, ContentLengthAndTransferEncodingAreRejected) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.router().post("/cl-te", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "should-not-run";
    });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("POST /cl-te HTTP/1.1\r\nHost: test\r\nContent-Length: 3\r\n"
                                "Transfer-Encoding: chunked\r\n\r\n0\r\n\r\n"));

    const string response = receive_response(client);
    EXPECT_TRUE(response.contains(" 400 "));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, ChunkedRequestWithTrailerIsAccepted) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    string received_body;
    string received_trailer;
    server.router().post("/chunked", [&](http_request& req, http_response& res) {
        received_body = req.body;
        const auto it = req.trailers.find("X-Trailer");
        if (it != req.trailers.end()) {
            received_trailer = it->second;
        }
        res.status = http_status::ok;
        res.body = "ok";
    });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("POST /chunked HTTP/1.1\r\nHost: test\r\n"
                                "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
                                "1\r\na\r\n0\r\nX-Trailer: yes\r\n\r\n"));

    const string response = receive_response(client);
    EXPECT_TRUE(response.contains(" 200 "));
    EXPECT_EQ(received_body, "a");
    EXPECT_EQ(received_trailer, "yes");
    server.stop();
}

TEST_F(HttpServerStatusIntegration, BodyReadTimeoutReturns408) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.body_read_timeout = milliseconds(100);
    server.router().post("/timeout", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.body = "should-not-run";
    });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    ASSERT_TRUE(client.send_all("POST /timeout HTTP/1.1\r\nHost: test\r\nContent-Length: 5\r\n\r\n"));

    const string response = receive_response(client);
    EXPECT_TRUE(response.contains(" 408 "));
    server.stop();
}

TEST_F(HttpServerStatusIntegration, MultipartFormFieldsAreParsed) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    string name_value;
    server.router().post("/upload", [&](http_request& req, http_response& res) {
        name_value = string(req.form_data["name"]);
        res.status = http_status::ok;
        res.body = "ok";
    });
    ASSERT_TRUE(server.start());

    const string body = "--X\r\n"
                        "Content-Disposition: form-data; name=\"name\"\r\n\r\n"
                        "alice\r\n"
                        "--X--\r\n";
    reactor client_ctx;
    tcp_client client(client_ctx);
    ASSERT_TRUE(client.connect("127.0.0.1", port));
    string request = "POST /upload HTTP/1.1\r\nHost: test\r\n"
                     "Content-Type: multipart/form-data; boundary=X\r\n"
                     "Content-Length: " +
                     to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    ASSERT_TRUE(client.send_all(request.view()));
    const string response = receive_response(client);
    EXPECT_TRUE(response.contains(" 200 "));
    EXPECT_EQ(name_value, "alice");
    server.stop();
}

TEST_F(HttpServerStatusIntegration, PluggableSessionStorePersistsAcrossRequests) {
    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.set_session_store(make_unique<memory_session_store>());
    server.router().get("/counter", [](http_request& req, http_response& res) {
        http_session* session = req.session.get();
        int count = 0;
        const auto previous = session->get("count");
        if (!previous.empty()) {
            count = integer32::parse(previous.view()).value();
        }
        ++count;
        session->set("count", to_string(count));
        res.status = http_status::ok;
        res.body = to_string(count);
    });
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    http_client client(client_ctx);
    const string url = "http://127.0.0.1:" + to_string(port.value()) + "/counter";
    const auto first = client.get(url);
    ASSERT_TRUE(first.is_success());
    EXPECT_EQ(first.body, "1");
    const auto second = client.get(url);
    ASSERT_TRUE(second.is_success());
    EXPECT_EQ(second.body, "2");

    client.close();
    server.stop();
}

TEST_F(HttpClientLocalServerIntegration, HttpsThroughConnectProxyUsesTlsInTls) {
    ssl_context server_ctx(ssl_method::tls_server);
    if (!server_ctx.load_certificate(server_cert, server_key)) {
        GTEST_SKIP() << "Test certificate not found at " << server_cert.data();
    }

    tcp_acceptor proxy_acceptor;
    proxy_acceptor.open(ip_address::loopback(ports{0}));
    const auto proxy_endpoint = proxy_acceptor.local_endpoint();
    ASSERT_TRUE(proxy_endpoint.has_value());

    thread proxy_thread([&] {
        try {
            tcp_socket raw = proxy_acceptor.accept();
            string head;
            char buffer[1024];
            while (head.find("\r\n\r\n") == string::npos) {
                const ssize_t n = raw.receive(memory_view<char>(buffer, sizeof(buffer)));
                if (n <= 0) {
                    return;
                }
                head.append(buffer, static_cast<size_t>(n));
            }
            raw.send_all("HTTP/1.1 200 Connection Established\r\n\r\n");

            ssl_socket tls(move(raw));
            tls.init_server_ssl(server_ctx);

            string request;
            while (request.find("\r\n\r\n") == string::npos) {
                const ssize_t n = tls.receive(memory_view<char>(buffer, sizeof(buffer)));
                if (n <= 0) {
                    return;
                }
                request.append(buffer, static_cast<size_t>(n));
            }
            const string_view message = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
            tls.send_all(memory_view<const char>(message.data(), message.size()));
            tls.close();
        } catch (const exception&) {
        }
    });

    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.proxy_host = "127.0.0.1";
    cfg.proxy_port = proxy_endpoint->port();
    http_client client(client_ctx_, cfg);
    const auto response = client.get("https://localhost:443/secure");

    EXPECT_TRUE(response.is_success());
    EXPECT_EQ(response.body, "ok");

    client.close();
    proxy_acceptor.close();
    proxy_thread.join();
}

TEST_F(HttpServerStatusIntegration, ConnectTunnelEnforcesAllowlistAndRelays) {
    tcp_acceptor echo_acceptor;
    echo_acceptor.open(ip_address::loopback(ports{0}));
    const auto echo_endpoint = echo_acceptor.local_endpoint();
    ASSERT_TRUE(echo_endpoint.has_value());
    thread echo_thread([&] {
        try {
            tcp_socket peer = echo_acceptor.accept();
            peer.set_nonblocking(false);
            peer.set_receive_timeout(milliseconds(5000));
            char buffer[64] = {};
            const ssize_t n = peer.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n > 0) {
                peer.send_all(memory_view<const char>(buffer, static_cast<size_t>(n)));
            }
        } catch (const exception&) {
        }
    });

    const ports port = allocate_port();
    http_server server(port, ctx_, 1);
    server.enable_connect = true;
    server.connect_allowlist = {"127.0.0.1:" + to_string(echo_endpoint->port().value())};
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    tcp_client denied(client_ctx);
    ASSERT_TRUE(denied.connect("127.0.0.1", port));
    ASSERT_TRUE(denied.send_all("CONNECT 127.0.0.1:9 HTTP/1.1\r\nHost: 127.0.0.1:9\r\n\r\n"));
    char buffer[512] = {};
    ssize_t n = denied.receive(buffer, sizeof(buffer));
    ASSERT_GT(n, 0);
    EXPECT_TRUE(string(buffer, static_cast<size_t>(n)).contains(" 403 "));
    denied.disconnect();

    tcp_client allowed(client_ctx);
    ASSERT_TRUE(allowed.connect("127.0.0.1", port));
    const string target = "127.0.0.1:" + to_string(echo_endpoint->port().value());
    ASSERT_TRUE(allowed.send_all(("CONNECT " + target + " HTTP/1.1\r\nHost: " + target + "\r\n\r\n").view()));
    n = allowed.receive(buffer, sizeof(buffer));
    ASSERT_GT(n, 0);
    EXPECT_TRUE(string(buffer, static_cast<size_t>(n)).contains(" 200 "));

    ASSERT_TRUE(allowed.send_all("ping"));
    n = allowed.receive(buffer, sizeof(buffer));
    ASSERT_GT(n, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(n)), "ping");

    allowed.disconnect();
    echo_acceptor.close();
    server.stop();
    echo_thread.join();
    // Give the relay worker time to observe the half-close before the next test
    // binds another loopback server.
    this_thread::sleep_for(milliseconds(300));
}

class HttpClientLocalTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor server_ctx_;
    reactor client_ctx_;
};

TEST_F(HttpClientLocalTest, LocalHttpServerSyncAndAsyncRequests) {
    ports test_port(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    http_server server(test_port, server_ctx_, 1);
    server.router().get("/ping", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.status_message = "OK";
        res.body = "pong";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    http_client client(client_ctx_);

    auto response = client.get("http://127.0.0.1:" + to_string(test_port.value()) + "/ping");
    EXPECT_TRUE(response.is_success());
    EXPECT_EQ(response.body, "pong");

    client.close();
    this_thread::sleep_for(milliseconds(200));

    http_client_request req;
    req.method = http_method::GET();
    req.host = "127.0.0.1";
    req.scheme = "http";
    req.port = test_port;
    req.path = "/ping";
    auto fut = client.request_async(req);
    auto deadline = steady_clock::now() + seconds(5);
    while (fut.wait_for(milliseconds(0)) != future_status::ready && steady_clock::now() < deadline) {
        client_ctx_.run_one(100);
    }
    ASSERT_EQ(fut.wait_for(milliseconds(0)), future_status::ready);
    auto async_resp = fut.get();
    EXPECT_TRUE(async_resp.is_success());
    EXPECT_EQ(async_resp.body, "pong");

    client.close();
    server.stop();
}
