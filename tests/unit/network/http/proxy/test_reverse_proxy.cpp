#include "../../../../../src/network/http/proxy/reverse_proxy_internal.hpp"
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    proxy_backend make_backend(string scheme = "http", ports port = ports(8080)) {
        proxy_backend backend;
        backend.host = "backend.internal";
        backend.port = port;
        backend.scheme = move(scheme);
        return backend;
    }

    http_request make_request() {
        http_request request;
        request.method = http_method::GET();
        request.path = "/api/items";
        request.version = "HTTP/1.1";
        request.remote_address = "203.0.113.9";
        request.set_header("Host", "frontend.example");
        return request;
    }

    size_t count_occurrences(const string& haystack, const string& needle) {
        size_t count = 0;
        size_t pos = 0;
        while ((pos = haystack.find(needle, pos)) != string::npos) {
            ++count;
            pos += needle.size();
        }
        return count;
    }

    bool has_header_line(const string& raw, const string& line) {
        return raw.find("\r\n" + line + "\r\n") != string::npos;
    }

    struct request_latch {
        mutex mutex_;
        condition_variable cv_;
        atomic<int> arrived{0};
        atomic<bool> released{false};
    };

    bool write_text(tcp_socket& socket, const string& data) {
        try {
            socket.send_all(memory_view<const char>(data.data(), data.size()));
            return true;
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
            return false;
        }
    }

    class raw_http_backend {
    public:
        using responder_type = function<string()>;

        explicit raw_http_backend(shared_ptr<request_latch> latch = nullptr, responder_type responder = nullptr) :
        latch_(move(latch)),
        responder_(move(responder)) {
            acceptor_.open(ip_address::loopback());
            if (const auto bound = acceptor_.local_endpoint()) {
                port_ = bound->port();
            }
        }

        ~raw_http_backend() { stop(); }

        raw_http_backend(const raw_http_backend&) = delete;
        raw_http_backend& operator=(const raw_http_backend&) = delete;

        NEFORCE_NODISCARD bool is_bound() const noexcept { return port_.value() != 0; }
        NEFORCE_NODISCARD ports port() const noexcept { return port_; }

        void start() {
            running_.store(true);
            accept_thread_ = thread([this] { accept_loop(); });
        }

        void stop() {
            if (!running_.exchange(false)) {
                return;
            }
            acceptor_.close();
            if (accept_thread_.joinable()) {
                accept_thread_.join();
            }
            for (int attempt = 0; attempt < 400 && active_.load() > 0; ++attempt) {
                this_thread::sleep_for_ms(5);
            }
            for (auto& worker: workers_) {
                if (worker.joinable()) {
                    worker.join();
                }
            }
            workers_.clear();
        }

    private:
        void accept_loop() {
            for (;;) {
                tcp_socket socket;
                try {
                    socket = acceptor_.accept();
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception&) {
                    break;
                }
                workers_.push_back(thread([this, connection = move(socket)]() mutable { serve(move(connection)); }));
            }
        }

        void serve(tcp_socket socket) {
            active_.fetch_add(1, memory_order_relaxed);
            vector<char> buffer(8192);
            string pending;
            for (;;) {
                size_t head_end = pending.find("\r\n\r\n");
                while (head_end == string::npos) {
                    ssize_t received = 0;
                    try {
                        received = socket.receive(memory_view<char>(buffer.data(), buffer.size()));
                        // NOLINTNEXTLINE(bugprone-empty-catch)
                    } catch (const exception&) {
                        received = 0;
                    }
                    if (received <= 0) {
                        break;
                    }
                    pending.append(buffer.data(), static_cast<size_t>(received));
                    head_end = pending.find("\r\n\r\n");
                }
                if (head_end == string::npos) {
                    break;
                }
                if (latch_) {
                    latch_->arrived.fetch_add(1, memory_order_relaxed);
                    unique_lock<mutex> lk(latch_->mutex_);
                    latch_->cv_.wait(lk, [this] { return latch_->released.load(memory_order_relaxed); });
                }
                const string response =
                        responder_ ? responder_()
                                   : string("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 2\r\n"
                                            "Connection: keep-alive\r\n\r\nok");
                if (!write_text(socket, response)) {
                    break;
                }
                pending.erase(0, head_end + 4);
            }
            try {
                socket.close();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
            }
            active_.fetch_sub(1, memory_order_relaxed);
        }

        tcp_acceptor acceptor_;
        ports port_{0u};
        shared_ptr<request_latch> latch_;
        responder_type responder_;
        atomic<bool> running_{false};
        atomic<int> active_{0};
        thread accept_thread_;
        vector<thread> workers_;
    };

    http_status proxy_get(reverse_proxy_filter& filter, const string& path = "/ok") {
        http_request request;
        request.method = http_method::GET();
        request.path = path;
        request.version = "HTTP/1.1";
        request.remote_address = "203.0.113.5";
        request.set_header("Host", "frontend.example");
        http_response response;
        filter.pre_filter(request, response);
        return response.status;
    }

    bool wait_until_arrived(const shared_ptr<request_latch>& latch, const int expected) {
        for (int attempt = 0; attempt < 600; ++attempt) {
            if (latch->arrived.load(memory_order_relaxed) >= expected) {
                return true;
            }
            this_thread::sleep_for_ms(5);
        }
        return latch->arrived.load(memory_order_relaxed) >= expected;
    }

    string make_raw_response(const vector<string>& headers, const string& body,
                             const string& status_line = "HTTP/1.1 200 OK") {
        string response = status_line;
        response += "\r\n";
        for (const auto& header: headers) {
            response += header;
            response += "\r\n";
        }
        response += "Content-Length: ";
        response += to_string(body.size());
        response += "\r\nConnection: keep-alive\r\n\r\n";
        response += body;
        return response;
    }

    proxy_response_transform location_transform() {
        proxy_response_transform transform;
        transform.rewrite_location = true;
        transform.public_origin = "https://public.example";
        transform.backend_origin = "http://backend.internal:8080";
        return transform;
    }

    http_response run_transform_request(const string& raw_response, const proxy_response_transform& transform,
                                        const bool raw_passthrough = false, const string& path = "/app") {
        raw_http_backend backend(nullptr, [raw_response] { return raw_response; });
        if (!backend.is_bound()) {
            return {};
        }
        backend.start();

        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.enable_thread_local_clients = false;
        filter.failure_threshold = 0;
        filter.raw_response_passthrough = raw_passthrough;
        filter.set_response_transform(transform);

        http_request request;
        request.method = http_method::GET();
        request.path = path;
        request.version = "HTTP/1.1";
        request.remote_address = "203.0.113.5";
        request.set_header("Host", "public.example");

        http_response response;
        filter.pre_filter(request, response);
        filter.close_idle_connections();
        backend.stop();
        return response;
    }

    bool contains_domain_attribute(const http_cookie& cookie) { return cookie.to_string().contains("Domain="); }
} // namespace


class ReverseProxyFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(ReverseProxyFilterTest, ShouldProxyWithPrefix) {
    reverse_proxy_filter proxy(ctx_);
    proxy.set_path_prefix("/api");

    http_request req;
    req.path = "/api/users";
    http_response res;

    bool cont = proxy.pre_filter(req, res);
    EXPECT_FALSE(cont);
    EXPECT_EQ(res.status, http_status::bad_gateway);
}

TEST_F(ReverseProxyFilterTest, ShouldNotProxyWithoutPrefix) {
    reverse_proxy_filter proxy(ctx_);
    proxy.set_path_prefix("/api");

    http_request req;
    req.path = "/other";
    http_response res;

    bool cont = proxy.pre_filter(req, res);
    EXPECT_TRUE(cont);
}

TEST_F(ReverseProxyFilterTest, NoPrefixProxiesEverything) {
    reverse_proxy_filter proxy(ctx_);

    http_request req;
    req.path = "/anything";
    http_response res;

    bool cont = proxy.pre_filter(req, res);
    EXPECT_FALSE(cont);
    EXPECT_EQ(res.status, http_status::bad_gateway);
}

TEST(HttpProxyStandards, StripsFixedHopByHopRequestHeaders) {
    auto request = make_request();
    request.set_header("Keep-Alive", "timeout=5");
    request.set_header("Proxy-Connection", "keep-alive");
    request.set_header("TE", "trailers");
    request.set_header("Trailer", "X-Checksum");
    request.set_header("Upgrade", "h2c");
    request.set_header("Proxy-Authorization", "Basic Zm9vOmJhcg==");
    request.set_header("Proxy-Authenticate", "Basic");

    const auto raw = http::inner::build_forward_request(make_backend(), request, proxy_forward_options{});

    EXPECT_EQ(raw.find("Keep-Alive:"), string::npos);
    EXPECT_EQ(raw.find("Proxy-Connection:"), string::npos);
    EXPECT_EQ(raw.find("TE:"), string::npos);
    EXPECT_EQ(raw.find("Trailer:"), string::npos);
    EXPECT_EQ(raw.find("Upgrade:"), string::npos);
    EXPECT_EQ(raw.find("Proxy-Authorization:"), string::npos);
    EXPECT_EQ(raw.find("Proxy-Authenticate:"), string::npos);
    EXPECT_EQ(count_occurrences(raw, "\r\nConnection: "), 1u);
}

TEST(HttpProxyStandards, StripsHeadersListedByConnection) {
    auto request = make_request();
    request.set_header("Connection", "X-Foo, X-Bar");
    request.set_header("X-Foo", "1");
    request.set_header("X-Bar", "2");
    request.set_header("X-Keep", "3");

    const auto raw = http::inner::build_forward_request(make_backend(), request, proxy_forward_options{});

    EXPECT_EQ(raw.find("X-Foo:"), string::npos);
    EXPECT_EQ(raw.find("X-Bar:"), string::npos);
    EXPECT_TRUE(has_header_line(raw, "X-Keep: 3"));
}

TEST(HttpProxyStandards, RebuildsRequestFramingWithoutTransferEncoding) {
    auto request = make_request();
    request.method = http_method::POST();
    request.body = "hello";
    request.set_header("Transfer-Encoding", "chunked");
    request.set_header("Content-Length", "5");

    const auto raw = http::inner::build_forward_request(make_backend(), request, proxy_forward_options{});

    EXPECT_EQ(raw.find("Transfer-Encoding:"), string::npos);
    EXPECT_EQ(count_occurrences(raw, "\r\nContent-Length: "), 1u);
    EXPECT_TRUE(has_header_line(raw, "Content-Length: 5"));
    EXPECT_TRUE(raw.ends_with("\r\n\r\nhello"));
}

TEST(HttpProxyStandards, OmitsFramingHeadersWithoutBody) {
    auto request = make_request();
    request.set_header("Content-Length", "0");
    request.set_header("Transfer-Encoding", "chunked");

    const auto raw = http::inner::build_forward_request(make_backend(), request, proxy_forward_options{});

    EXPECT_EQ(raw.find("Content-Length:"), string::npos);
    EXPECT_EQ(raw.find("Transfer-Encoding:"), string::npos);
}

TEST(HttpProxyStandards, DetectsAmbiguousRequestFraming) {
    auto request = make_request();
    request.set_header("Transfer-Encoding", "chunked");
    request.set_header("Content-Length", "5");
    EXPECT_TRUE(http::inner::has_ambiguous_request_framing(request));

    auto only_te = make_request();
    only_te.set_header("Transfer-Encoding", "chunked");
    EXPECT_FALSE(http::inner::has_ambiguous_request_framing(only_te));

    auto unknown_te = make_request();
    unknown_te.set_header("Transfer-Encoding", "gzip");
    EXPECT_TRUE(http::inner::has_ambiguous_request_framing(unknown_te));

    auto conflicting = make_request();
    conflicting.set_header("Content-Length", "5, 6");
    EXPECT_TRUE(http::inner::has_ambiguous_request_framing(conflicting));

    auto equal = make_request();
    equal.set_header("Content-Length", "5, 5");
    EXPECT_FALSE(http::inner::has_ambiguous_request_framing(equal));

    auto garbage = make_request();
    garbage.set_header("Content-Length", "5x");
    EXPECT_TRUE(http::inner::has_ambiguous_request_framing(garbage));

    EXPECT_FALSE(http::inner::has_ambiguous_request_framing(make_request()));
}

TEST(HttpProxyStandards, AppendsViaInsteadOfOverwriting) {
    auto fresh = make_request();
    const auto raw_fresh = http::inner::build_forward_request(make_backend(), fresh, proxy_forward_options{});
    EXPECT_TRUE(has_header_line(raw_fresh, "Via: 1.1 NexusForce"));

    auto chained = make_request();
    chained.set_header("Via", "1.1 edge-a");
    const auto raw_chained = http::inner::build_forward_request(make_backend(), chained, proxy_forward_options{});
    EXPECT_TRUE(has_header_line(raw_chained, "Via: 1.1 edge-a, 1.1 NexusForce"));
    EXPECT_EQ(count_occurrences(raw_chained, "\r\nVia: "), 1u);

    proxy_forward_options options;
    options.via_pseudonym = "nexus-proxy-7";
    const auto raw_custom = http::inner::build_forward_request(make_backend(), make_request(), options);
    EXPECT_TRUE(has_header_line(raw_custom, "Via: 1.1 nexus-proxy-7"));
}

TEST(HttpProxyStandards, PassesCookieHeaderThrough) {
    auto request = make_request();
    request.set_header("Cookie", "session=abc; theme=dark");

    const auto raw = http::inner::build_forward_request(make_backend(), request, proxy_forward_options{});

    EXPECT_TRUE(has_header_line(raw, "Cookie: session=abc; theme=dark"));
}

TEST(HttpProxyStandards, SynthesisesCookieFromParsedJar) {
    auto request = make_request();
    request.set_cookie("session", "abc");
    request.set_cookie("theme", "dark");

    const auto raw = http::inner::build_forward_request(make_backend(), request, proxy_forward_options{});

    const auto cookie_pos = raw.find("\r\nCookie: ");
    ASSERT_NE(cookie_pos, string::npos);
    const auto cookie_end = raw.find("\r\n", cookie_pos + 2);
    ASSERT_NE(cookie_end, string::npos);
    const string cookie_header = raw.substr(cookie_pos + 10, cookie_end - cookie_pos - 10);
    EXPECT_TRUE(cookie_header.contains("session=abc"));
    EXPECT_TRUE(cookie_header.contains("theme=dark"));
    EXPECT_TRUE(cookie_header.contains("; "));
}

TEST(HttpProxyStandards, PreservesEverySetCookie) {
    http_client_response from;
    from.status = http_status::ok;
    from.status_message = "OK";
    from.headers["Content-Type"] = vector<string>{"text/plain"};
    from.headers["Set-Cookie"] = vector<string>{"sid=1; Path=/; HttpOnly", "theme=dark; SameSite=Lax"};
    from.body = "ok";

    http_response to;
    http::inner::build_forward_response(move(from), to, proxy_forward_options{});

    ASSERT_EQ(to.cookies.size(), 2u);
    const auto first = to.cookies[0].to_string();
    const auto second = to.cookies[1].to_string();
    EXPECT_TRUE(first.contains("sid=1"));
    EXPECT_TRUE(first.contains("HttpOnly"));
    EXPECT_TRUE(second.contains("theme=dark"));
    EXPECT_TRUE(second.contains("SameSite=Lax"));
    EXPECT_FALSE(to.has_header("Set-Cookie"));
}

TEST(HttpProxyStandards, ResponseStripsHopByHopAndListedHeaders) {
    http_client_response from;
    from.status = http_status::ok;
    from.headers["Connection"] = vector<string>{"keep-alive, X-Internal"};
    from.headers["Keep-Alive"] = vector<string>{"timeout=5"};
    from.headers["Transfer-Encoding"] = vector<string>{"chunked"};
    from.headers["Content-Length"] = vector<string>{"4"};
    from.headers["X-Internal"] = vector<string>{"secret"};
    from.headers["X-Public"] = vector<string>{"visible"};
    from.body = "body";

    http_response to;
    http::inner::build_forward_response(move(from), to, proxy_forward_options{});

    EXPECT_FALSE(to.has_header("Keep-Alive"));
    EXPECT_FALSE(to.has_header("X-Internal"));
    EXPECT_FALSE(to.has_header("Connection"));
    EXPECT_FALSE(to.has_header("Transfer-Encoding"));
    EXPECT_TRUE(to.has_header("X-Public"));
    EXPECT_EQ(string(to.header("X-Public")), "visible");
    EXPECT_EQ(string(to.header("Content-Length")), "4");
    EXPECT_EQ(string(to.header("Via")), "1.1 NexusForce");
}

TEST(HttpProxyStandards, ResponseRebuildsContentLengthForChunkedUpstream) {
    http_client_response from;
    from.status = http_status::ok;
    from.headers["Content-Type"] = vector<string>{"text/plain"};
    from.body = "0123456789";

    http_response to;
    http::inner::build_forward_response(move(from), to, proxy_forward_options{});

    EXPECT_EQ(string(to.header("Content-Length")), "10");
    EXPECT_FALSE(to.has_header("Transfer-Encoding"));
    EXPECT_FALSE(to.chunked_encoding);
}

TEST(HttpProxyStandards, HeadResponseKeepsEntityLengthWithoutBody) {
    http_client_response from;
    from.status = http_status::ok;
    from.has_content_length = true;
    from.content_length = 42;
    from.headers["Content-Length"] = vector<string>{"42"};

    http_response to;
    proxy_forward_options options;
    options.head_request = true;
    http::inner::build_forward_response(move(from), to, options);

    EXPECT_EQ(string(to.header("Content-Length")), "42");
    EXPECT_TRUE(to.body.empty());
}

TEST(HttpProxyStandards, NoBodyStatusesOmitFraming) {
    for (const auto status: {http_status::no_content, http_status::not_modified}) {
        http_client_response from;
        from.status = status;
        from.headers["Content-Length"] = vector<string>{"10"};
        from.body = "0123456789";

        http_response to;
        http::inner::build_forward_response(move(from), to, proxy_forward_options{});
        EXPECT_FALSE(to.has_header("Content-Length"));
        EXPECT_FALSE(to.has_header("Transfer-Encoding"));
    }
}

TEST(HttpProxyStandards, DoesNotTrustClientForwardedHeadersByDefault) {
    auto request = make_request();
    request.set_header("X-Forwarded-For", "198.51.100.1");
    request.set_header("X-Forwarded-Proto", "https");
    request.set_header("X-Forwarded-Host", "spoofed.example");

    const auto raw = http::inner::build_forward_request(make_backend("https"), request, proxy_forward_options{});

    EXPECT_TRUE(has_header_line(raw, "X-Forwarded-For: 203.0.113.9"));
    EXPECT_TRUE(has_header_line(raw, "X-Forwarded-Proto: http"));
    EXPECT_TRUE(has_header_line(raw, "X-Forwarded-Host: frontend.example"));
    EXPECT_EQ(count_occurrences(raw, "\r\nX-Forwarded-For: "), 1u);
}

TEST(HttpProxyStandards, AppendsClientToForwardedForWhenTrusted) {
    auto request = make_request();
    request.set_header("X-Forwarded-For", "198.51.100.1, 198.51.100.2");

    proxy_forward_options options;
    options.trust_forwarded_headers = true;
    const auto raw = http::inner::build_forward_request(make_backend(), request, options);

    EXPECT_TRUE(has_header_line(raw, "X-Forwarded-For: 198.51.100.1, 198.51.100.2, 203.0.113.9"));
}

TEST(HttpProxyStandards, ForwardedProtoUsesInboundTransport) {
    auto secure = make_request();
    secure.secure_transport = true;
    const auto raw_secure = http::inner::build_forward_request(make_backend("https"), secure, proxy_forward_options{});
    EXPECT_TRUE(has_header_line(raw_secure, "X-Forwarded-Proto: https"));

    auto plain = make_request();
    plain.secure_transport = false;
    const auto raw_plain = http::inner::build_forward_request(make_backend("https"), plain, proxy_forward_options{});
    EXPECT_TRUE(has_header_line(raw_plain, "X-Forwarded-Proto: http"));
}

TEST(HttpProxyStandards, BuildsOriginFormTargetAndKeepsPercentEncoding) {
    ASSERT_TRUE(http::inner::build_origin_form_target("/a%20b", "q=1").has_value());
    EXPECT_EQ(*http::inner::build_origin_form_target("/a%20b", "q=1"), "/a%20b?q=1");

    ASSERT_TRUE(http::inner::build_origin_form_target("http://upstream.example:8080/x%2Fy?z=1", "").has_value());
    EXPECT_EQ(*http::inner::build_origin_form_target("http://upstream.example:8080/x%2Fy?z=1", ""), "/x%2Fy?z=1");

    ASSERT_TRUE(http::inner::build_origin_form_target("https://upstream.example", "").has_value());
    EXPECT_EQ(*http::inner::build_origin_form_target("https://upstream.example", ""), "/");

    EXPECT_EQ(*http::inner::build_origin_form_target("*", ""), "*");
    EXPECT_FALSE(http::inner::build_origin_form_target("/x\r\nInjected: 1", "").has_value());
    EXPECT_FALSE(http::inner::build_origin_form_target("/x", "a=\n1").has_value());
}

TEST(HttpProxyStandards, SerialisesOriginFormRequestLine) {
    auto request = make_request();
    request.path = "http://upstream.example/api%2Fv1/items";
    request.query = "page=2";

    const auto raw = http::inner::build_forward_request(make_backend(), request, proxy_forward_options{});

    EXPECT_TRUE(raw.starts_with("GET /api%2Fv1/items?page=2 HTTP/1.1\r\n"));
    EXPECT_EQ(raw.find("upstream.example"), string::npos);
}

TEST(HttpProxyStandards, MapsProxyErrorsToGatewayStatuses) {
    EXPECT_EQ(http::inner::proxy_error_status(proxy_error::connect_failed), http_status::bad_gateway);
    EXPECT_EQ(http::inner::proxy_error_status(proxy_error::send_failed), http_status::bad_gateway);
    EXPECT_EQ(http::inner::proxy_error_status(proxy_error::receive_failed), http_status::bad_gateway);
    EXPECT_EQ(http::inner::proxy_error_status(proxy_error::timed_out), http_status::gateway_timeout);
    EXPECT_EQ(http::inner::proxy_error_status(proxy_error::rejected), http_status::service_unavailable);
    EXPECT_EQ(http::inner::proxy_error_status(proxy_error::invalid_request), http_status::bad_request);

    http_response response;
    http::inner::set_proxy_error_response(response, proxy_error::timed_out);
    EXPECT_EQ(response.status, http_status::gateway_timeout);
    EXPECT_EQ(response.body, http::inner::proxy_error_body(proxy_error::timed_out));
    EXPECT_EQ(response.body.find("exception"), string::npos);
    EXPECT_FALSE(response.body.empty());

    http_response connect_response;
    http::inner::set_proxy_error_response(connect_response, proxy_error::connect_failed);
    EXPECT_EQ(connect_response.status, http_status::bad_gateway);
}

TEST(HttpProxyStandards, ClassifiesTimeoutFromElapsedTime) {
    EXPECT_EQ(http::inner::classify_proxy_failure(milliseconds{30000}, milliseconds{5000}), proxy_error::timed_out);
    EXPECT_EQ(http::inner::classify_proxy_failure(milliseconds{20}, milliseconds{5000}), proxy_error::receive_failed);
    EXPECT_EQ(http::inner::classify_proxy_failure(milliseconds{10}, milliseconds{0}), proxy_error::receive_failed);
}

TEST(HttpProxyStandards, SanitisesRawChunkedResponse) {
    const string raw = "HTTP/1.1 200 OK\r\n"
                       "Transfer-Encoding: chunked\r\n"
                       "Connection: keep-alive, X-Secret\r\n"
                       "X-Secret: hidden\r\n"
                       "Content-Type: text/plain\r\n"
                       "\r\n"
                       "5\r\nhello\r\n0\r\n\r\n";

    proxy_forward_options options;
    auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
    ASSERT_TRUE(sanitised.has_value());

    EXPECT_TRUE(sanitised->starts_with("HTTP/1.1 200 OK\r\n"));
    EXPECT_EQ(sanitised->find("Transfer-Encoding:"), string::npos);
    EXPECT_EQ(sanitised->find("X-Secret"), string::npos);
    EXPECT_TRUE(has_header_line(*sanitised, "Content-Length: 5"));
    EXPECT_TRUE(has_header_line(*sanitised, "Via: 1.1 NexusForce"));
    EXPECT_TRUE(has_header_line(*sanitised, "Connection: keep-alive"));
    EXPECT_TRUE(sanitised->ends_with("\r\n\r\nhello"));
}

TEST(HttpProxyStandards, SanitisesRawResponseForHeadAndClose) {
    const string raw = "HTTP/1.1 200 OK\r\nContent-Length: 42\r\nContent-Type: text/plain\r\n\r\n";

    proxy_forward_options options;
    options.head_request = true;
    options.close_after_send = true;
    auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
    ASSERT_TRUE(sanitised.has_value());
    EXPECT_TRUE(has_header_line(*sanitised, "Content-Length: 42"));
    EXPECT_TRUE(has_header_line(*sanitised, "Connection: close"));
    EXPECT_TRUE(sanitised->ends_with("\r\n\r\n"));
}

TEST(HttpProxyStandards, SanitiserAppendsToExistingVia) {
    const string raw = "HTTP/1.1 200 OK\r\n"
                       "Via: 1.1 edge-a\r\n"
                       "Via: 1.1 edge-b\r\n"
                       "Content-Length: 2\r\n"
                       "\r\n"
                       "ok";
    proxy_forward_options options;
    auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
    ASSERT_TRUE(sanitised.has_value());
    EXPECT_TRUE(has_header_line(*sanitised, "Via: 1.1 edge-a, 1.1 edge-b, 1.1 NexusForce"));
    EXPECT_EQ(count_occurrences(*sanitised, "\r\nVia: "), 1u);
}

TEST(HttpProxyStandards, RejectsUnsaneRawResponse) {
    proxy_forward_options options;
    EXPECT_FALSE(http::inner::sanitize_raw_response("not a response", options).has_value());

    const string ambiguous = "HTTP/1.1 200 OK\r\n"
                             "Transfer-Encoding: chunked\r\n"
                             "Content-Length: 5\r\n"
                             "\r\n"
                             "5\r\nhello\r\n0\r\n\r\n";
    EXPECT_FALSE(http::inner::sanitize_raw_response(ambiguous.view(), options).has_value());

    const string broken_chunk = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nZZ\r\n";
    EXPECT_FALSE(http::inner::sanitize_raw_response(broken_chunk.view(), options).has_value());
}

TEST(HttpProxyStandards, HopByHopHeaderSetIsComplete) {
    for (const auto* name: {"Connection", "Proxy-Connection", "Keep-Alive", "TE", "Trailer", "Transfer-Encoding",
                            "Upgrade", "Proxy-Authorization", "Proxy-Authenticate"}) {
        EXPECT_TRUE(http::inner::is_hop_by_hop_header(string_view{name})) << name;
    }
    EXPECT_FALSE(http::inner::is_hop_by_hop_header(string_view{"Content-Length"}));
    EXPECT_FALSE(http::inner::is_hop_by_hop_header(string_view{"Via"}));
    EXPECT_EQ(http::inner::hop_by_hop_header_names().size(), 9u);
}

TEST(HttpProxyStandards, ConnectionTokensAreParsedAndDeduplicated) {
    const auto tokens = http::inner::connection_option_tokens("  X-Foo , , x-foo,Y-Bar\t");
    ASSERT_EQ(tokens.size(), 2u);
    EXPECT_EQ(tokens[0], "X-Foo");
    EXPECT_EQ(tokens[1], "Y-Bar");
    EXPECT_TRUE(http::inner::connection_option_tokens("").empty());
}

TEST(HttpProxyStandards, ConnectTunnellingIsGatedAndDisabledByDefault) {
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.passthrough_host_header = false;

    http_request connect_request;
    connect_request.method = http_method::CONNECT();
    connect_request.path = "example.com:443";

    http_response disabled_response;
    EXPECT_FALSE(filter.pre_filter(connect_request, disabled_response));
    EXPECT_EQ(disabled_response.status, http_status::not_implemented);
    EXPECT_FALSE(filter.is_connect_target_allowed("example.com:443"));

    filter.connect_targets.push_back("example.com:443");
    EXPECT_TRUE(filter.is_connect_target_allowed("example.com:443"));
    EXPECT_TRUE(filter.is_connect_target_allowed("EXAMPLE.COM:443"));
    EXPECT_FALSE(filter.is_connect_target_allowed("example.com"));
    EXPECT_FALSE(filter.is_connect_target_allowed("other.example:443"));
    EXPECT_FALSE(filter.is_connect_target_allowed(""));

    filter.connect_targets.push_back("api.internal");
    EXPECT_TRUE(filter.is_connect_target_allowed("api.internal"));
    EXPECT_TRUE(filter.is_connect_target_allowed("API.INTERNAL:8443"));
    EXPECT_TRUE(filter.is_connect_target_allowed("[::1]:443") == false);

    filter.enable_connect_tunnel = true;
    http_response allowed_response;
    EXPECT_FALSE(filter.pre_filter(connect_request, allowed_response));
    EXPECT_EQ(allowed_response.status, http_status::not_implemented);

    http_request other_request;
    other_request.method = http_method::CONNECT();
    other_request.path = "evil.example:22";
    http_response denied_response;
    EXPECT_FALSE(filter.pre_filter(other_request, denied_response));
    EXPECT_EQ(denied_response.status, http_status::forbidden);
}

class ProxyPoolTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(ProxyPoolTest, DefaultStatsAreZero) {
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.requests, 0u);
    EXPECT_EQ(stats.pool_size, 0u);
    EXPECT_EQ(stats.idle_evictions, 0u);
    EXPECT_EQ(stats.circuit_open_rejections, 0u);
    EXPECT_EQ(stats.circuit_opens, 0u);
}

TEST_F(ProxyPoolTest, IdleConnectionEvictedAfterIdleTimeout) {
    reactor ctx;
    raw_http_backend backend;
    ASSERT_TRUE(backend.is_bound());
    backend.start();

    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.max_idle_connections = 4;
    filter.idle_timeout = milliseconds(40);

    ASSERT_EQ(proxy_get(filter), http_status::ok);
    EXPECT_EQ(filter.stats_collect().pool_size, 1u);

    this_thread::sleep_for_ms(120);

    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.pool_size, 0u);
    EXPECT_GE(stats.idle_evictions, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, MaxIdleConnectionsIsStrictUnderConcurrency) {
    reactor ctx;
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();

    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.max_idle_connections = 1;
    filter.failure_threshold = 0;

    vector<http_status> statuses(4, http_status::internal_server_error);
    thread first([&filter, &statuses] { statuses[0] = proxy_get(filter, "/block"); });
    thread second([&filter, &statuses] { statuses[1] = proxy_get(filter, "/block"); });
    thread third([&filter, &statuses] { statuses[2] = proxy_get(filter, "/block"); });
    thread fourth([&filter, &statuses] { statuses[3] = proxy_get(filter, "/block"); });

    const bool all_arrived = wait_until_arrived(latch, 4);
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();

    first.join();
    second.join();
    third.join();
    fourth.join();

    EXPECT_TRUE(all_arrived);
    for (const auto status: statuses) {
        EXPECT_EQ(status, http_status::ok);
    }
    const auto stats = filter.stats_collect();
    EXPECT_LE(stats.pool_size, 1u);
    EXPECT_GE(stats.idle_evictions, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, QueueLimitRejectsWhenBackendBusy) {
    reactor ctx;
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();

    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 1;
    filter.failure_threshold = 0;

    http_status busy_status = http_status::internal_server_error;
    thread busy([&filter, &busy_status] { busy_status = proxy_get(filter, "/block"); });
    ASSERT_TRUE(wait_until_arrived(latch, 1));

    http_status queued_status = http_status::internal_server_error;
    thread waiter([&filter, &queued_status] { queued_status = proxy_get(filter, "/block"); });
    this_thread::sleep_for_ms(200);

    const auto rejected = proxy_get(filter, "/block");
    EXPECT_EQ(rejected, http_status::service_unavailable);
    EXPECT_GE(filter.stats_collect().queue_rejections, 1u);

    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    busy.join();
    waiter.join();
    EXPECT_EQ(busy_status, http_status::ok);
    EXPECT_EQ(queued_status, http_status::ok);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, CircuitOpensAfterBackendFailureAndRejectsRequests) {
    ports dead_port{0u};
    {
        raw_http_backend probe;
        ASSERT_TRUE(probe.is_bound());
        dead_port = probe.port();
        probe.stop();
    }

    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", dead_port, "http"});
    filter.enable_thread_local_clients = false;
    filter.connect_timeout = milliseconds(300);
    filter.receive_timeout = milliseconds(300);
    filter.failure_threshold = 1;
    filter.recovery_timeout = milliseconds(60000);

    const auto first = proxy_get(filter);
    EXPECT_TRUE(first == http_status::bad_gateway || first == http_status::gateway_timeout);

    const auto rejected = proxy_get(filter);
    EXPECT_EQ(rejected, http_status::service_unavailable);
    auto stats = filter.stats_collect();
    EXPECT_GE(stats.circuit_opens, 1u);
    EXPECT_GE(stats.circuit_open_rejections, 1u);

    filter.recovery_timeout = milliseconds(1);
    this_thread::sleep_for_ms(10);
    const auto probe_status = proxy_get(filter);
    EXPECT_TRUE(probe_status == http_status::bad_gateway || probe_status == http_status::gateway_timeout);
    EXPECT_GE(filter.stats_collect().circuit_opens, 2u);

    filter.recovery_timeout = milliseconds(60000);
    EXPECT_EQ(proxy_get(filter), http_status::service_unavailable);
}

TEST(ProxyCircuitBreakerTest, OpensAfterConsecutiveFailures) {
    proxy_circuit_breaker breaker;
    breaker.failure_threshold = 3;
    breaker.recovery_timeout = milliseconds(1000);
    const auto now = steady_clock::now();

    EXPECT_EQ(breaker.state(now), circuit_state::closed);
    EXPECT_TRUE(breaker.allow_request(now));
    breaker.record_failure(now);
    breaker.record_failure(now);
    EXPECT_EQ(breaker.state(now), circuit_state::closed);
    EXPECT_EQ(breaker.consecutive_failures(), 2u);

    breaker.record_failure(now);
    EXPECT_EQ(breaker.state(now), circuit_state::open);
    EXPECT_FALSE(breaker.allow_request(now));
}

TEST(ProxyCircuitBreakerTest, SuccessResetsFailureCounter) {
    proxy_circuit_breaker breaker;
    breaker.failure_threshold = 2;
    const auto now = steady_clock::now();

    breaker.record_failure(now);
    breaker.record_success(now);
    EXPECT_EQ(breaker.consecutive_failures(), 0u);
    breaker.record_failure(now);
    EXPECT_EQ(breaker.state(now), circuit_state::closed);
}

TEST(ProxyCircuitBreakerTest, HalfOpenAfterRecoveryAndClosesOnSuccess) {
    proxy_circuit_breaker breaker;
    breaker.failure_threshold = 1;
    breaker.recovery_timeout = milliseconds(100);
    const auto opened = steady_clock::now();

    breaker.record_failure(opened);
    EXPECT_EQ(breaker.state(opened), circuit_state::open);
    EXPECT_FALSE(breaker.allow_request(opened + milliseconds(50)));

    const auto later = opened + milliseconds(150);
    EXPECT_EQ(breaker.state(later), circuit_state::half_open);
    EXPECT_TRUE(breaker.allow_request(later));
    EXPECT_FALSE(breaker.allow_request(later));

    breaker.record_success(later);
    EXPECT_EQ(breaker.state(later), circuit_state::closed);
    EXPECT_TRUE(breaker.allow_request(later));
}

TEST(ProxyCircuitBreakerTest, HalfOpenFailureReopensImmediately) {
    proxy_circuit_breaker breaker;
    breaker.failure_threshold = 1;
    breaker.recovery_timeout = milliseconds(50);
    const auto opened = steady_clock::now();

    breaker.record_failure(opened);
    const auto later = opened + milliseconds(100);
    EXPECT_TRUE(breaker.allow_request(later));
    EXPECT_EQ(breaker.state(later), circuit_state::half_open);
    breaker.record_failure(later);
    EXPECT_EQ(breaker.state(later), circuit_state::open);
    EXPECT_FALSE(breaker.allow_request(later));
}

TEST(ProxyCircuitBreakerTest, HalfOpenHonoursProbeLimit) {
    proxy_circuit_breaker breaker;
    breaker.failure_threshold = 1;
    breaker.recovery_timeout = milliseconds(10);
    breaker.half_open_max_requests = 2;
    const auto opened = steady_clock::now();

    breaker.record_failure(opened);
    const auto later = opened + milliseconds(50);
    EXPECT_TRUE(breaker.allow_request(later));
    EXPECT_TRUE(breaker.allow_request(later));
    EXPECT_FALSE(breaker.allow_request(later));
}

TEST(ProxyCircuitBreakerTest, ReleaseProbeReturnsHalfOpenSlot) {
    proxy_circuit_breaker breaker;
    breaker.failure_threshold = 1;
    breaker.recovery_timeout = milliseconds(10);
    const auto opened = steady_clock::now();

    breaker.record_failure(opened);
    const auto later = opened + milliseconds(50);
    EXPECT_TRUE(breaker.allow_request(later));
    EXPECT_EQ(breaker.state(later), circuit_state::half_open);
    EXPECT_FALSE(breaker.allow_request(later));

    breaker.release_probe(later);
    EXPECT_TRUE(breaker.allow_request(later));
}

TEST(ProxyCircuitBreakerTest, ZeroThresholdDisablesBreaking) {
    proxy_circuit_breaker breaker;
    breaker.failure_threshold = 0;
    const auto now = steady_clock::now();
    for (int i = 0; i < 10; ++i) {
        breaker.record_failure(now);
        EXPECT_TRUE(breaker.allow_request(now));
    }
    EXPECT_EQ(breaker.state(now), circuit_state::closed);
}

TEST(ProxyCircuitBreakerTest, ResetClosesAndClearsFailures) {
    proxy_circuit_breaker breaker;
    breaker.failure_threshold = 1;
    const auto now = steady_clock::now();
    breaker.record_failure(now);
    EXPECT_EQ(breaker.state(now), circuit_state::open);
    breaker.reset();
    EXPECT_EQ(breaker.state(now), circuit_state::closed);
    EXPECT_EQ(breaker.consecutive_failures(), 0u);
}

TEST(ProxyResponseTransformTest, RewritesAbsoluteLocationOfBackendOrigin) {
    const auto raw = make_raw_response(
            {"Location: http://backend.internal:8080/login?next=%2Fdashboard", "Content-Type: text/plain"}, "",
            "HTTP/1.1 302 Found");
    const auto response = run_transform_request(raw, location_transform());

    EXPECT_EQ(response.status, http_status::found);
    EXPECT_EQ(string(response.header("Location")), "https://public.example/login?next=%2Fdashboard");
}

TEST(ProxyResponseTransformTest, PreservesRelativeAndExternalLocation) {
    const auto relative = make_raw_response({"Location: /login?step=2"}, "", "HTTP/1.1 302 Found");
    EXPECT_EQ(string(run_transform_request(relative, location_transform()).header("Location")), "/login?step=2");

    const auto external = make_raw_response({"Location: https://accounts.example/oauth"}, "", "HTTP/1.1 302 Found");
    EXPECT_EQ(string(run_transform_request(external, location_transform()).header("Location")),
              "https://accounts.example/oauth");

    const auto network_path = make_raw_response({"Location: //backend.internal:8080/proto"}, "", "HTTP/1.1 302 Found");
    EXPECT_EQ(string(run_transform_request(network_path, location_transform()).header("Location")),
              "https://public.example/proto");
}

TEST(ProxyResponseTransformTest, RewritesSetCookieDomainAndPath) {
    const auto raw = make_raw_response(
            {"Set-Cookie: sid=abc; Domain=backend.internal; Path=/app; HttpOnly", "Set-Cookie: theme=dark; Path=/"},
            "");
    proxy_response_transform transform;
    transform.rewrite_cookies = true;
    transform.cookie_domain = "public.example";
    transform.cookie_path = "/";

    const auto response = run_transform_request(raw, transform);
    ASSERT_EQ(response.cookies.size(), 2u);
    const string first = response.cookies[0].to_string();
    const string second = response.cookies[1].to_string();
    EXPECT_TRUE(first.contains("Domain=public.example"));
    EXPECT_TRUE(first.contains("Path=/"));
    EXPECT_TRUE(first.contains("HttpOnly"));
    EXPECT_TRUE(second.contains("Domain=public.example"));
    EXPECT_TRUE(second.contains("Path=/"));
}

TEST(ProxyResponseTransformTest, ClearsCookieDomainToHostOnly) {
    const auto raw = make_raw_response({"Set-Cookie: sid=abc; Domain=backend.internal; Path=/app"}, "");
    proxy_response_transform transform;
    transform.rewrite_cookies = true;

    const auto response = run_transform_request(raw, transform);
    ASSERT_EQ(response.cookies.size(), 1u);
    EXPECT_FALSE(contains_domain_attribute(response.cookies[0]));
    EXPECT_EQ(response.cookies[0].to_string(), "sid=abc; Path=/app");
}

TEST(ProxyResponseTransformTest, RewritesHtmlBodyWithRules) {
    const string body = "<html><body><script src=\"https://cdn.internal/static/app.js\"></script></body></html>";
    const auto raw = make_raw_response({"Content-Type: text/html; charset=utf-8", "ETag: \"v1\""}, body);
    proxy_response_transform transform;
    transform.rewrite_body_urls = true;
    transform.public_origin = "https://public.example";
    transform.backend_origin = "http://backend.internal:8080";
    transform.rewrite_rules = {{"https://cdn.internal/static/", "https://public.example/assets/"}};

    const auto response = run_transform_request(raw, transform);
    EXPECT_TRUE(response.body.contains("https://public.example/assets/app.js"));
    EXPECT_FALSE(response.body.contains("cdn.internal"));
    EXPECT_EQ(string(response.header("Content-Length")), to_string(response.body.size()));
    EXPECT_FALSE(response.has_header("ETag"));
}

TEST(ProxyResponseTransformTest, RewritesJsonBodyOrigin) {
    const string body = R"({"next":"http://backend.internal:8080/api","local":"/x"})";
    const auto raw = make_raw_response({"Content-Type: application/json"}, body);
    proxy_response_transform transform;
    transform.rewrite_body_urls = true;
    transform.public_origin = "https://public.example";
    transform.backend_origin = "http://backend.internal:8080";

    const auto response = run_transform_request(raw, transform);
    EXPECT_TRUE(response.body.contains("\"next\":\"https://public.example/api\""));
    EXPECT_TRUE(response.body.contains("\"local\":\"/x\""));
}

TEST(ProxyResponseTransformTest, SkipsBodyRewriteWhenContentTypeNotAllowed) {
    const string body = "http://backend.internal:8080api";
    const auto raw = make_raw_response({"Content-Type: image/png"}, body);
    proxy_response_transform transform;
    transform.rewrite_body_urls = true;
    transform.public_origin = "https://public.example";
    transform.backend_origin = "http://backend.internal:8080";

    EXPECT_EQ(run_transform_request(raw, transform).body, body);
}

TEST(ProxyResponseTransformTest, SkipsBodyRewriteWhenBodyTooLarge) {
    const string body = "http://backend.internal:8080/" + string(64, 'a');
    const auto raw = make_raw_response({"Content-Type: text/html"}, body);
    proxy_response_transform transform;
    transform.rewrite_body_urls = true;
    transform.public_origin = "https://public.example";
    transform.backend_origin = "http://backend.internal:8080";
    transform.max_body_size = byte_size{16};

    EXPECT_EQ(run_transform_request(raw, transform).body, body);
}

TEST(ProxyResponseTransformTest, SkipsBodyRewriteWhenCompressed) {
    const string body = "http://backend.internal:8080/app.js";
    const auto raw = make_raw_response({"Content-Type: text/html", "Content-Encoding: gzip"}, body);
    proxy_response_transform transform;
    transform.rewrite_body_urls = true;
    transform.public_origin = "https://public.example";
    transform.backend_origin = "http://backend.internal:8080";

    EXPECT_EQ(run_transform_request(raw, transform).body, body);
}

TEST(ProxyResponseTransformTest, RawPassthroughIsBypassedWhenTransformEnabled) {
    const auto raw = make_raw_response({"Location: http://backend.internal:8080/next"}, "", "HTTP/1.1 302 Found");
    const auto response = run_transform_request(raw, location_transform(), true);
    EXPECT_TRUE(response.raw_response.empty());
    EXPECT_EQ(string(response.header("Location")), "https://public.example/next");
}

TEST(ProxyResponseTransformTest, TransformDisabledByDefault) {
    const string body = "http://backend.internal:8080/api";
    const auto raw = make_raw_response({"Location: http://backend.internal:8080/next", "Content-Type: text/html",
                                        "Set-Cookie: sid=abc; Domain=backend.internal; Path=/app"},
                                       body, "HTTP/1.1 302 Found");

    const auto response = run_transform_request(raw, proxy_response_transform{});
    EXPECT_EQ(string(response.header("Location")), "http://backend.internal:8080/next");
    EXPECT_EQ(response.body, body);
    ASSERT_EQ(response.cookies.size(), 1u);
    EXPECT_TRUE(contains_domain_attribute(response.cookies[0]));
}

#ifdef NEFORCE_STANDARD_20
TEST(ProxyResponseTransformTest, AsyncPathAppliesBodyTransform) {
    const string body = "<html><body><a href=\"http://backend.internal:8080/a\">a</a></body></html>";
    const string raw = make_raw_response({"Content-Type: text/html"}, body);

    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();

    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 0;
    proxy_response_transform transform;
    transform.rewrite_body_urls = true;
    transform.public_origin = "https://public.example";
    transform.backend_origin = "http://backend.internal:8080";
    filter.set_response_transform(transform);

    http_request request;
    request.method = http_method::GET();
    request.path = "/app";
    request.version = "HTTP/1.1";
    request.remote_address = "203.0.113.5";
    request.set_header("Host", "public.example");

    http_response response;
    http_context context;
    bool called = false;
    bool continued = true;
    filter.pre_filter_async(request, response, context, [&called, &continued](bool should_continue) {
        called = true;
        continued = should_continue;
    });
    for (int attempt = 0; attempt < 1000 && !called; ++attempt) {
        static_cast<void>(ctx.run_one(10));
    }

    ASSERT_TRUE(called);
    EXPECT_FALSE(continued);
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_TRUE(response.body.contains("https://public.example/a"));
    filter.close_idle_connections();
    backend.stop();
}
#endif
