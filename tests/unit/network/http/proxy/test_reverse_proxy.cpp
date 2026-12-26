#include "../../../../../src/network/http/proxy/reverse_proxy_internal.hpp"
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/proxy/load_balancer.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <helper/valgrind.hpp>
#include <gtest/gtest.h>
#ifndef NEFORCE_PLATFORM_WINDOWS
#    include <sys/socket.h>
#endif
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

        explicit raw_http_backend(shared_ptr<request_latch> latch = nullptr, responder_type responder = nullptr,
                                  const bool close_after_response = false,
                                  const milliseconds close_delay = milliseconds{0},
                                  const bool reset_after_response = false) :
        latch_(move(latch)),
        responder_(move(responder)),
        close_after_response_(close_after_response),
        close_delay_(close_delay),
        reset_after_response_(reset_after_response) {
            acceptor_.open(ip_address::loopback());
            acceptor_.set_nonblocking(true);
            if (const auto bound = acceptor_.local_endpoint()) {
                port_ = bound->port();
            }
        }

        ~raw_http_backend() { stop(); }

        raw_http_backend(const raw_http_backend&) = delete;
        raw_http_backend& operator=(const raw_http_backend&) = delete;

        NEFORCE_NODISCARD bool is_bound() const noexcept { return port_.value() != 0; }
        NEFORCE_NODISCARD ports port() const noexcept { return port_; }
        NEFORCE_NODISCARD int active_connections() const noexcept { return active_.load(memory_order_relaxed); }

        void start() {
            running_.store(true);
            accept_thread_ = thread([this] { accept_loop(); });
        }

        void stop() {
            if (!running_.exchange(false)) {
                return;
            }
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
            acceptor_.close();
        }

    private:
        void accept_loop() {
            while (running_.load(memory_order_relaxed)) {
                tcp_socket socket;
                try {
                    auto accepted = acceptor_.accept_nonblock();
                    if (!accepted) {
                        this_thread::sleep_for_ms(2);
                        continue;
                    }
                    socket = move(*accepted);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception&) {
                    break;
                }
                workers_.push_back(thread([this, connection = move(socket)]() mutable { serve(move(connection)); }));
            }
        }

        void serve(tcp_socket socket) {
            active_.fetch_add(1, memory_order_relaxed);
            try {
                static_cast<void>(socket.set_receive_timeout(milliseconds(1000)));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
            }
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
                if (close_after_response_) {
                    if (close_delay_.count() > 0) {
                        this_thread::sleep_for(close_delay_);
                    }
                    break;
                }
                pending.erase(0, head_end + 4);
            }
#ifndef NEFORCE_PLATFORM_WINDOWS
            if (reset_after_response_) {
                ::linger option{1, 0};
                static_cast<void>(::setsockopt(static_cast<int>(socket.native_handle()), SOL_SOCKET, SO_LINGER,
                                               reinterpret_cast<const char*>(&option), sizeof(option)));
            }
#endif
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
        bool close_after_response_{false};
        milliseconds close_delay_{0};
        bool reset_after_response_{false};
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

    void clear_thread_local_client_cache() {
        reactor cleanup_ctx;
        reverse_proxy_filter cleanup(cleanup_ctx);
        cleanup.add_backend({"bad host name", ports(80), "http"});
        cleanup.enable_thread_local_clients = true;
        cleanup.max_connections_per_backend = 0;
        cleanup.failure_threshold = 0;
        cleanup.connect_timeout = milliseconds(1000);
        cleanup.receive_timeout = milliseconds(1000);
        static_cast<void>(proxy_get(cleanup));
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

    struct async_outcome {
        bool called{false};
        bool continued{true};
    };

    bool drive_reactor(reactor& ctx, const function<bool()>& done) {
        for (int attempt = 0; attempt < 1000 && !done(); ++attempt) {
            static_cast<void>(ctx.run_one(10));
        }
        return done();
    }

    void run_async_filter(reverse_proxy_filter& filter, http_request& request, http_response& response, reactor& ctx,
                          async_outcome& outcome) {
        http_context context;
        filter.pre_filter_async(request, response, context, [&outcome](const bool should_continue) {
            outcome.called = true;
            outcome.continued = should_continue;
        });
        drive_reactor(ctx, [&outcome] { return outcome.called; });
    }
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
    filter.idle_timeout = neforce::test::slow_timeout(milliseconds(40));

    ASSERT_EQ(proxy_get(filter), http_status::ok);
    EXPECT_EQ(filter.stats_collect().pool_size, 1u);

    this_thread::sleep_for(neforce::test::slow_timeout(milliseconds(120)));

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

    filter.recovery_timeout = neforce::test::slow_timeout(milliseconds(50));
    this_thread::sleep_for(neforce::test::slow_timeout(milliseconds(100)));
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

TEST(HttpProxyStandards, OriginFormTargetEdgeCases) {
    auto target = [](const string_view path_value, const string_view query_value) -> string {
        const auto built = http::inner::build_origin_form_target(path_value, query_value);
        return built ? *built : string("<invalid>");
    };
    EXPECT_EQ(target("http://upstream.example?x=1", ""), "/?x=1");
    EXPECT_EQ(target("http://upstream.example/path?x=1#frag", ""), "/path?x=1");
    EXPECT_EQ(target("http://upstream.example#frag", ""), "/");
    EXPECT_EQ(target("HTTPS://Upstream.Example/a%20b", ""), "/a%20b");
    EXPECT_EQ(target("http://upstream.example", ""), "/");
    EXPECT_EQ(target("http://upstream.example?x=1/y", ""), "/?x=1/y");
    EXPECT_EQ(target("/path#frag", ""), "/path");
    EXPECT_EQ(target("/path?x=1#frag", ""), "/path?x=1");
    EXPECT_EQ(target("/path", "q=1#frag"), "/path?q=1");
    EXPECT_EQ(target("/x?a=1", "b=2"), "/x?b=2");
    EXPECT_EQ(target("?x=1", ""), "/?x=1");
    EXPECT_EQ(target("relative", ""), "/relative");
    EXPECT_EQ(target("*", ""), "*");
    EXPECT_EQ(target("/a b", ""), "/a%20b");
    EXPECT_EQ(target("/a\"b<c>d", ""), "/a%22b%3Cc%3Ed");
    EXPECT_EQ(target("/a\\b", ""), "/a%5Cb");
    EXPECT_EQ(target("/{a|b}", ""), "/%7Ba%7Cb%7D");
    string high_byte_path("/x");
    high_byte_path.push_back(static_cast<char>(0x80));
    EXPECT_EQ(target(high_byte_path.view(), ""), "/x%80");
    string control_path("/x");
    control_path.push_back(static_cast<char>(0x1F));
    EXPECT_EQ(target(control_path.view(), ""), "<invalid>");
    string del_path("/x");
    del_path.push_back(static_cast<char>(0x7F));
    EXPECT_EQ(target(del_path.view(), ""), "<invalid>");
    string control_query("a=");
    control_query.push_back(static_cast<char>(0x01));
    EXPECT_EQ(target("/x", control_query.view()), "<invalid>");

    auto request = make_request();
    request.path = "/bad";
    request.path.push_back(static_cast<char>(0x01));
    const auto raw = http::inner::build_forward_request(make_backend(), request, proxy_forward_options{});
    EXPECT_TRUE(raw.starts_with("GET / HTTP/1.1\r\n"));
}

TEST(HttpProxyStandards, AmbiguousFramingEdgeCases) {
    auto with_header = [](const string& name, const string& value) {
        auto request = make_request();
        request.headers[name] = value;
        return http::inner::has_ambiguous_request_framing(request);
    };
    EXPECT_FALSE(with_header("Transfer-Encoding", "gzip, chunked"));
    EXPECT_TRUE(with_header("Transfer-Encoding", "chunked, gzip"));
    EXPECT_FALSE(with_header("Transfer-Encoding", "  CHUNKED  "));
    EXPECT_FALSE(with_header("Transfer-Encoding", ""));
    EXPECT_TRUE(with_header("Content-Length", "5, ,5"));
    EXPECT_TRUE(with_header("Content-Length", ","));
    EXPECT_TRUE(with_header("Content-Length", "05, 5"));
    EXPECT_TRUE(with_header("Content-Length", "12a"));
    EXPECT_FALSE(with_header("Content-Length", " 5 "));
    EXPECT_FALSE(with_header("Content-Length", "5,5 "));
}

TEST(HttpProxyStandards, ForwardRequestHostAndHeaderRewriteInvariants) {
    proxy_forward_options passthrough;
    passthrough.passthrough_host_header = true;
    const auto preserved = http::inner::build_forward_request(make_backend(), make_request(), passthrough);
    EXPECT_TRUE(has_header_line(preserved, "Host: frontend.example"));

    const proxy_backend default_http{"backend.internal", ports(80), "http"};
    EXPECT_TRUE(
            has_header_line(http::inner::build_forward_request(default_http, make_request(), proxy_forward_options{}),
                            "Host: backend.internal"));
    const proxy_backend default_https{"backend.internal", ports(443), "https"};
    EXPECT_TRUE(
            has_header_line(http::inner::build_forward_request(default_https, make_request(), proxy_forward_options{}),
                            "Host: backend.internal"));
    const proxy_backend custom_https{"backend.internal", ports(8443), "https"};
    EXPECT_TRUE(
            has_header_line(http::inner::build_forward_request(custom_https, make_request(), proxy_forward_options{}),
                            "Host: backend.internal:8443"));

    auto missing_host = make_request();
    missing_host.set_header("Host", "");
    const auto fallback_host = http::inner::build_forward_request(make_backend(), missing_host, passthrough);
    EXPECT_TRUE(has_header_line(fallback_host, "Host: backend.internal:8080"));

    bool rewrite_invoked = false;
    proxy_forward_options rewrite_options;
    rewrite_options.header_rewrite = [&rewrite_invoked](flat_unordered_map<string, string>& headers) {
        rewrite_invoked = true;
        EXPECT_TRUE(headers.contains(string("Host")));
        headers[string("X-Rewritten")] = "yes";
        headers[string("Connection")] = "X-Internal";
        headers[string("X-Internal")] = "drop";
        headers[string("Content-Length")] = "99";
        headers[string("Transfer-Encoding")] = "chunked";
        headers[string("Expect")] = "100-continue";
        headers[string("Bad Header")] = "x";
        headers[string("X-Unsafe")] = "bad\nvalue";
    };
    const auto rewritten = http::inner::build_forward_request(make_backend(), make_request(), rewrite_options);
    EXPECT_TRUE(rewrite_invoked);
    EXPECT_TRUE(has_header_line(rewritten, "X-Rewritten: yes"));
    EXPECT_EQ(rewritten.find("X-Internal:"), string::npos);
    EXPECT_EQ(rewritten.find("Bad Header:"), string::npos);
    EXPECT_EQ(rewritten.find("X-Unsafe:"), string::npos);
    EXPECT_EQ(rewritten.find("Transfer-Encoding:"), string::npos);
    EXPECT_EQ(rewritten.find("Expect:"), string::npos);
    EXPECT_EQ(rewritten.find("Content-Length:"), string::npos);
    EXPECT_EQ(count_occurrences(rewritten, "\r\nHost: "), 1u);

    auto dirty = make_request();
    dirty.headers[string("Bad Name")] = "x";
    dirty.headers[string("X-Unsafe")] = "a\nb";
    dirty.set_header("X-Good", "ok");
    const auto cleaned = http::inner::build_forward_request(make_backend(), dirty, proxy_forward_options{});
    EXPECT_EQ(cleaned.find("Bad Name:"), string::npos);
    EXPECT_EQ(cleaned.find("X-Unsafe:"), string::npos);
    EXPECT_TRUE(has_header_line(cleaned, "X-Good: ok"));

    auto no_peer = make_request();
    no_peer.remote_address.clear();
    const auto without_peer = http::inner::build_forward_request(make_backend(), no_peer, proxy_forward_options{});
    EXPECT_EQ(without_peer.find("X-Forwarded-For:"), string::npos);

    auto forwarded_peer = make_request();
    forwarded_peer.remote_address.clear();
    forwarded_peer.trust_forwarded_headers = true;
    forwarded_peer.set_header("X-Forwarded-For", "198.51.100.7, 10.0.0.1");
    const auto from_client_ip =
            http::inner::build_forward_request(make_backend(), forwarded_peer, proxy_forward_options{});
    EXPECT_TRUE(has_header_line(from_client_ip, "X-Forwarded-For: 198.51.100.7"));

    auto trusted = make_request();
    trusted.set_header("X-Forwarded-For", "   ");
    proxy_forward_options trust_options;
    trust_options.trust_forwarded_headers = true;
    const auto trimmed_forwarded = http::inner::build_forward_request(make_backend(), trusted, trust_options);
    EXPECT_TRUE(has_header_line(trimmed_forwarded, "X-Forwarded-For: 203.0.113.9"));

    auto cookie_request = make_request();
    cookie_request.set_header("Cookie", "existing=1");
    cookie_request.set_cookie("parsed", "2");
    const auto existing_cookie =
            http::inner::build_forward_request(make_backend(), cookie_request, proxy_forward_options{});
    EXPECT_EQ(count_occurrences(existing_cookie, "\r\nCookie: "), 1u);
    EXPECT_TRUE(has_header_line(existing_cookie, "Cookie: existing=1"));
    EXPECT_EQ(existing_cookie.find("parsed=2"), string::npos);
}

TEST(HttpProxyStandards, CollectsSetCookiesWithoutInventingAttributes) {
    const vector<string> values{"",
                                "=bad",
                                "noequal",
                                "sid=1",
                                "theme=dark; path=/x; samesite=Lax; domain=.example.com",
                                "flag=1; Path=/a; HttpOnly",
                                "empty_domain=1; Domain="};
    const auto cookies = http::inner::collect_set_cookies(values);
    ASSERT_EQ(cookies.size(), 5u);
    EXPECT_EQ(cookies[0].name.cookie_name(), "UNKNOWN");
    EXPECT_TRUE(cookies[0].path.empty());
    EXPECT_TRUE(cookies[0].same_site.empty());
    EXPECT_TRUE(cookies[0].domain.empty());
    EXPECT_TRUE(cookies[0].host_only);
    EXPECT_EQ(cookies[1].name.cookie_name(), "sid");
    EXPECT_TRUE(cookies[1].path.empty());
    EXPECT_TRUE(cookies[1].same_site.empty());
    EXPECT_TRUE(cookies[1].domain.empty());
    EXPECT_TRUE(cookies[1].host_only);
    EXPECT_EQ(cookies[2].path, "/x");
    EXPECT_EQ(cookies[2].same_site, "Lax");
    EXPECT_EQ(cookies[2].domain, ".example.com");
    EXPECT_FALSE(cookies[2].host_only);
    EXPECT_EQ(cookies[3].path, "/a");
    EXPECT_TRUE(cookies[3].http_only);
    EXPECT_TRUE(cookies[3].same_site.empty());
    EXPECT_TRUE(cookies[4].domain.empty());
    EXPECT_TRUE(cookies[4].host_only);
}

TEST(HttpProxyStandards, ForwardResponseMetadataAndHeaderJoining) {
    http_client_response from;
    from.status = http_status::not_found;
    from.headers[string("Connection")] = vector<string>{"keep-alive", "X-Drop"};
    from.headers[string("Proxy-Connection")] = vector<string>{"X-Proxy-Drop"};
    from.headers[string("X-Drop")] = vector<string>{"1"};
    from.headers[string("X-Proxy-Drop")] = vector<string>{"2"};
    from.headers[string("X-Multi")] = vector<string>{"a", "b"};
    from.headers[string("Via")] = vector<string>{"1.1 a", "1.1 b"};
    from.headers[string("Set-Cookie")] = vector<string>{"", "=bad", "sid=1; path=/"};
    from.body = "missing";
    http_response to;
    proxy_forward_options options;
    options.via_pseudonym = "edge";
    options.via_protocol = "2.0";
    http::inner::build_forward_response(move(from), to, options);

    EXPECT_EQ(to.status, http_status::not_found);
    EXPECT_EQ(to.status_message, http_status_message(http_status::not_found));
    EXPECT_FALSE(to.has_header("Connection"));
    EXPECT_FALSE(to.has_header("X-Drop"));
    EXPECT_FALSE(to.has_header("X-Proxy-Drop"));
    EXPECT_EQ(string(to.header("X-Multi")), "a, b");
    EXPECT_EQ(string(to.header("Via")), "1.1 a, 1.1 b, 2.0 edge");
    ASSERT_EQ(to.cookies.size(), 1u);
    EXPECT_EQ(to.cookies[0].path, "/");
    EXPECT_EQ(string(to.header("Content-Length")), "7");

    http_client_response head;
    head.status = http_status::ok;
    head.headers[string("Content-Type")] = vector<string>{"text/plain"};
    http_response head_to;
    proxy_forward_options head_options;
    head_options.head_request = true;
    http::inner::build_forward_response(move(head), head_to, head_options);
    EXPECT_FALSE(head_to.has_header("Content-Length"));

    http_client_response reset;
    reset.status = http_status::reset_content;
    reset.headers[string("Content-Length")] = vector<string>{"4"};
    reset.body = "body";
    http_response reset_to;
    http::inner::build_forward_response(move(reset), reset_to, proxy_forward_options{});
    EXPECT_EQ(reset_to.status, http_status::reset_content);
    EXPECT_FALSE(reset_to.has_header("Content-Length"));
}

TEST(HttpProxyStandards, ViaAndHopByHopHelpers) {
    EXPECT_EQ(http::inner::append_via_value("", "", ""), "1.1 NexusForce");
    EXPECT_EQ(http::inner::append_via_value("  1.1 a  ", "proxy", "2.0"), "1.1 a, 2.0 proxy");
    EXPECT_EQ(http::inner::append_via_value("1.1 a", "", ""), "1.1 a, 1.1 NexusForce");

    flat_unordered_map<string, string> headers;
    headers[string("via")] = "1.1 upstream";
    http::inner::append_via_header(headers, "edge");
    EXPECT_EQ(headers[string("via")], "1.1 upstream, 1.1 edge");
    flat_unordered_map<string, string> empty_headers;
    http::inner::append_via_header(empty_headers, "edge");
    EXPECT_EQ(empty_headers[string("Via")], "1.1 edge");

    const auto tokens = http::inner::connection_option_tokens("X-Foo, bad token, x-foo, X-Bar");
    ASSERT_EQ(tokens.size(), 2u);
    EXPECT_EQ(tokens[0], "X-Foo");
    EXPECT_EQ(tokens[1], "X-Bar");

    flat_unordered_map<string, string> strip;
    strip[string("Connection")] = "X-Listed, Bad Token";
    strip[string("Proxy-Connection")] = "X-Proxy";
    strip[string("X-Listed")] = "1";
    strip[string("X-Proxy")] = "2";
    strip[string("Keep-Alive")] = "timeout=5";
    strip[string("Transfer-Encoding")] = "chunked";
    strip[string("X-Keep")] = "3";
    http::inner::strip_hop_by_hop_headers(strip);
    EXPECT_FALSE(strip.contains(string("Connection")));
    EXPECT_FALSE(strip.contains(string("X-Listed")));
    EXPECT_FALSE(strip.contains(string("X-Proxy")));
    EXPECT_FALSE(strip.contains(string("Keep-Alive")));
    EXPECT_FALSE(strip.contains(string("Transfer-Encoding")));
    EXPECT_EQ(strip[string("X-Keep")], "3");
}

TEST(HttpProxyStandards, SanitisesRawResponseEdgeCases) {
    proxy_forward_options options;
    {
        const string raw = "HTTP/1.1 100 Continue\r\n\r\n"
                           "HTTP/1.1 201 Created\r\nX-Skip: secret\r\nX-Keep: yes\r\nContent-Length: 4\r\n\r\nmade";
        proxy_forward_options skipping;
        skipping.skip_response_headers = {"x-skip"};
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), skipping);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(sanitised->starts_with("HTTP/1.1 201 Created\r\n"));
        EXPECT_EQ(sanitised->find("100 Continue"), string::npos);
        EXPECT_EQ(sanitised->find("X-Skip:"), string::npos);
        EXPECT_TRUE(has_header_line(*sanitised, "X-Keep: yes"));
        EXPECT_TRUE(has_header_line(*sanitised, "Content-Length: 4"));
        EXPECT_TRUE(sanitised->ends_with("made"));
    }
    {
        const string raw = "HTTP/1.1 204 No Content\r\nContent-Length: 5\r\n\r\nhello";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(sanitised->starts_with("HTTP/1.1 204 No Content\r\n"));
        EXPECT_EQ(sanitised->find("Content-Length:"), string::npos);
        EXPECT_TRUE(sanitised->ends_with("\r\n\r\n"));
        EXPECT_EQ(sanitised->find("hello"), string::npos);
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\nstream";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(has_header_line(*sanitised, "Content-Length: 6"));
        EXPECT_TRUE(sanitised->ends_with("\r\n\r\nstream"));
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n0\r\n\r\n";
        proxy_forward_options head_options;
        head_options.head_request = true;
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), head_options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_EQ(sanitised->find("Transfer-Encoding:"), string::npos);
        EXPECT_EQ(sanitised->find("Content-Length:"), string::npos);
        EXPECT_TRUE(sanitised->ends_with("\r\n\r\n"));
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                           "5;ext=1\r\nhello\r\n0\r\nX-Trailer: 1\r\n\r\n";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(has_header_line(*sanitised, "Content-Length: 5"));
        EXPECT_TRUE(sanitised->ends_with("\r\n\r\nhello"));
    }
    {
        proxy_forward_options close_options;
        close_options.close_after_send = true;
        const string raw = "HTTP/1.0 200 OK\r\nConnection: keep-alive\r\nContent-Length: 2\r\n\r\nok";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), close_options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(has_header_line(*sanitised, "Connection: close"));
        EXPECT_TRUE(sanitised->ends_with("ok"));
    }
    {
        const string raw = "HTTP/1.1   200 OK\r\nConnection: close\r\nContent-Length: 2\r\n\r\nok";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(sanitised->starts_with("HTTP/1.1   200 OK\r\n"));
        EXPECT_TRUE(has_header_line(*sanitised, "Connection: keep-alive"));
    }
    const string invalid_responses[] = {
            "HTTP/1.1\r\n\r\n",
            "HTTP/1 200 OK\r\n\r\n",
            "HTTP/1.x 200 OK\r\n\r\n",
            "HTTP/1.1 2x0 OK\r\n\r\n",
            "HTTP/1.1 200OK\r\n\r\n",
            "HTTP/1.1 \r\n\r\n",
            "HTTP/1.1 200 OK\r\nNoColon\r\n\r\n",
            "HTTP/1.1 200 OK\r\nBad Name: x\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: x\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 2\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nab",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n0\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\nab\r\n0\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFF\r\n"
            "0\r\n\r\n",
            "HTTP/1.1 100 Continue\r\n\r\n",
    };
    for (const auto& raw: invalid_responses) {
        EXPECT_FALSE(http::inner::sanitize_raw_response(raw.view(), options).has_value()) << raw.data();
    }
}

TEST(ProxyResponseTransformTest, DirectTransformEdgeCases) {
    {
        http_response response;
        response.status = http_status::ok;
        response.body = "unchanged";
        response.set_header("Location", "http://backend.internal/x");
        http::inner::apply_response_transform(response, proxy_response_transform{}, "https://public.example",
                                              "http://backend.internal");
        EXPECT_EQ(response.body, "unchanged");
        EXPECT_EQ(string(response.header("Location")), "http://backend.internal/x");
    }
    {
        http_response response;
        response.status = http_status::found;
        response.set_header("Location", "/local");
        response.set_header("X-Other", "keep");
        proxy_response_transform transform;
        transform.rewrite_location = true;
        transform.rewrite_rules = {{"", "ignored"}, {"/local", "/local"}, {"/local", "/changed"}, {"bad\nfrom", "x"}};
        http::inner::apply_response_transform(response, transform, "https://public.example/",
                                              "http://backend.internal/");
        EXPECT_EQ(string(response.header("Location")), "/changed");
        EXPECT_EQ(string(response.header("X-Other")), "keep");
    }
    {
        http_response response;
        response.status = http_status::found;
        response.set_header("Location", "http://backend.example/app?q=1");
        proxy_response_transform transform;
        transform.rewrite_location = true;
        transform.rewrite_rules = {{"http://backend.example", "http://rewritten.example\n"}};
        http::inner::apply_response_transform(response, transform, "https://public.example/",
                                              "http://backend.example/");
        EXPECT_EQ(string(response.header("Location")), "https://public.example/app?q=1");
    }
    {
        http_response response;
        response.status = http_status::found;
        response.set_header("Location", "//backend.example/proto");
        proxy_response_transform transform;
        transform.rewrite_location = true;
        http::inner::apply_response_transform(response, transform, "https://public.example", "http://backend.example");
        EXPECT_EQ(string(response.header("Location")), "https://public.example/proto");
    }
    {
        http_response response;
        response.status = http_status::found;
        response.set_header("Location", "http://backend.example/a");
        proxy_response_transform transform;
        transform.rewrite_location = true;
        transform.rewrite_rules = {{"http://backend.example", "https://rewritten.example"}};
        http::inner::apply_response_transform(response, transform, "", "http://backend.example");
        EXPECT_EQ(string(response.header("Location")), "https://rewritten.example/a");
    }
    {
        http_response response;
        response.status = http_status::ok;
        http_cookie first;
        first.name = "a";
        first.value = "1";
        first.domain = "old.example";
        first.host_only = false;
        first.path = "/old";
        http_cookie second;
        second.name = "b";
        second.value = "2";
        second.path = "/keep";
        response.cookies.push_back(first);
        response.cookies.push_back(second);
        proxy_response_transform clear;
        clear.rewrite_cookies = true;
        http::inner::apply_response_transform(response, clear, "", "");
        ASSERT_EQ(response.cookies.size(), 2u);
        EXPECT_TRUE(response.cookies[0].domain.empty());
        EXPECT_TRUE(response.cookies[0].host_only);
        EXPECT_EQ(response.cookies[0].path, "/old");
        EXPECT_EQ(response.cookies[1].path, "/keep");

        proxy_response_transform set;
        set.rewrite_cookies = true;
        set.cookie_domain = "public.example";
        set.cookie_path = "/new";
        http::inner::apply_response_transform(response, set, "", "");
        EXPECT_EQ(response.cookies[0].domain, "public.example");
        EXPECT_FALSE(response.cookies[0].host_only);
        EXPECT_EQ(response.cookies[0].path, "/new");
        EXPECT_EQ(response.cookies[1].domain, "public.example");
        EXPECT_EQ(response.cookies[1].path, "/new");
    }
    {
        http_response response;
        response.status = http_status::ok;
        response.set_header("Content-Type", "Application/JSON; charset=utf-8");
        response.set_header("ETag", "\"v1\"");
        response.set_header("Content-MD5", "abc");
        response.body = "old";
        proxy_response_transform transform;
        transform.rewrite_body_urls = true;
        transform.allowed_content_types = {"Application/JSON"};
        transform.rewrite_rules = {{"old", "new"}};
        http::inner::apply_response_transform(response, transform, "", "");
        EXPECT_EQ(response.body, "new");
        EXPECT_EQ(string(response.header("Content-Length")), "3");
        EXPECT_FALSE(response.has_header("ETag"));
        EXPECT_FALSE(response.has_header("Content-MD5"));
    }
    {
        http_response response;
        response.status = http_status::ok;
        response.set_header("Content-Type", "text/html");
        response.set_header("Content-Encoding", "Identity");
        response.body = "old";
        proxy_response_transform transform;
        transform.rewrite_body_urls = true;
        transform.rewrite_rules = {{"old", "new"}};
        http::inner::apply_response_transform(response, transform, "", "");
        EXPECT_EQ(response.body, "new");
    }
    {
        const string body("old\0tail", 8);
        http_response response;
        response.status = http_status::ok;
        response.set_header("Content-Type", "text/html");
        response.body = body;
        proxy_response_transform transform;
        transform.rewrite_body_urls = true;
        transform.rewrite_rules = {{"old", "new"}};
        http::inner::apply_response_transform(response, transform, "", "");
        EXPECT_EQ(response.body, body);
    }
    {
        http_response response;
        response.status = http_status::ok;
        response.set_header("Content-Type", "text/html");
        response.body = "old";
        response.set_sse_stream([](function<bool(string_view)>) { return true; });
        proxy_response_transform transform;
        transform.rewrite_body_urls = true;
        transform.rewrite_rules = {{"old", "new"}};
        http::inner::apply_response_transform(response, transform, "", "");
        EXPECT_EQ(response.body, "old");
    }
    {
        http_response response;
        response.status = http_status::ok;
        response.set_header("Content-Type", "text/html");
        response.body = "old";
        proxy_response_transform transform;
        transform.rewrite_body_urls = true;
        transform.max_body_size = byte_size{3};
        transform.rewrite_rules = {{"old", "new"}};
        http::inner::apply_response_transform(response, transform, "", "");
        EXPECT_EQ(response.body, "new");

        response.body = "old";
        transform.max_body_size = byte_size{2};
        http::inner::apply_response_transform(response, transform, "", "");
        EXPECT_EQ(response.body, "old");
    }
    {
        http_response response;
        response.status = http_status::ok;
        response.set_header("Content-Type", "text/html");
        response.body = "http://same.example/old";
        proxy_response_transform transform;
        transform.rewrite_body_urls = true;
        transform.rewrite_rules = {{"old", "new"}};
        http::inner::apply_response_transform(response, transform, "http://same.example", "HTTP://SAME.EXAMPLE/");
        EXPECT_EQ(response.body, "http://same.example/new");
    }
    {
        http_response response;
        response.status = http_status::no_content;
        response.set_header("Content-Type", "text/html");
        response.set_header("ETag", "\"v1\"");
        response.body = "old";
        proxy_response_transform transform;
        transform.rewrite_body_urls = true;
        transform.rewrite_rules = {{"old", "new"}};
        http::inner::apply_response_transform(response, transform, "", "");
        EXPECT_EQ(response.body, "new");
        EXPECT_FALSE(response.has_header("Content-Length"));
        EXPECT_FALSE(response.has_header("ETag"));
    }
    {
        http_response response;
        response.status = http_status::ok;
        response.set_header("Content-Type", "image/png");
        response.body = "old";
        proxy_response_transform transform;
        transform.rewrite_body_urls = true;
        transform.rewrite_rules = {{"old", "new"}};
        http::inner::apply_response_transform(response, transform, "", "");
        EXPECT_EQ(response.body, "old");
    }
}

TEST(ProxyCircuitBreakerTest, PolicyAndStateEdgeCases) {
    proxy_circuit_breaker breaker;
    breaker.failure_threshold = 1;
    breaker.record_failure(steady_clock::now());
    EXPECT_EQ(breaker.state(), circuit_state::open);
    breaker.set_policy(0, milliseconds(100), 0);
    EXPECT_EQ(breaker.state(), circuit_state::closed);
    EXPECT_EQ(breaker.consecutive_failures(), 0u);
    EXPECT_EQ(breaker.half_open_max_requests, 1u);

    proxy_circuit_breaker recovering;
    recovering.failure_threshold = 1;
    recovering.recovery_timeout = milliseconds(0);
    recovering.record_failure(steady_clock::now());
    EXPECT_EQ(recovering.state(), circuit_state::half_open);
    EXPECT_TRUE(recovering.allow_request());
    recovering.release_probe();
    recovering.release_probe();
    EXPECT_TRUE(recovering.allow_request());

    proxy_circuit_breaker zero_probes;
    zero_probes.failure_threshold = 1;
    zero_probes.recovery_timeout = milliseconds(10);
    const auto opened = steady_clock::now();
    zero_probes.record_failure(opened);
    const auto later = opened + milliseconds(50);
    zero_probes.half_open_max_requests = 0;
    EXPECT_EQ(zero_probes.state(later), circuit_state::half_open);
    EXPECT_TRUE(zero_probes.allow_request(later));
    EXPECT_FALSE(zero_probes.allow_request(later));

    proxy_circuit_breaker closed;
    closed.release_probe();
    EXPECT_EQ(closed.state(), circuit_state::closed);
    closed.failure_threshold = 0;
    closed.record_failure(steady_clock::now());
    EXPECT_EQ(closed.consecutive_failures(), 0u);
}

TEST_F(ReverseProxyFilterTest, DirectBackendSelectorAndValidation) {
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    EXPECT_EQ(filter.name(), "reverse_proxy_filter");

    {
        auto request = make_request();
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_FALSE(response.body.empty());
    }

    filter.direct_backend = [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.path;
    };
    {
        auto request = make_request();
        request.path = "/direct";
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(response.body, "/direct");
    }
    filter.set_path_prefix("/api");
    {
        auto request = make_request();
        request.path = "/other";
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request();
        request.path = "/api/items";
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(response.body, "/api/items");
    }
    filter.direct_backend = [](http_request&, http_response&) { throw exception("boom"); };
    {
        auto request = make_request();
        request.path = "/api/boom";
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::bad_gateway);
    }
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.requests, 4u);
    EXPECT_EQ(stats.direct_requests, 3u);

    reverse_proxy_filter constructed(ctx, "127.0.0.1", ports(1), "http");
    constructed.direct_backend = [](http_request&, http_response& response) {
        response.status = http_status::accepted;
    };
    {
        auto request = make_request();
        http_response response;
        EXPECT_FALSE(constructed.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::accepted);
    }

    reverse_proxy_filter selecting(ctx);
    bool selector_called = false;
    selecting.set_backend_selector([&selector_called](const http_request&) {
        selector_called = true;
        proxy_backend backend;
        backend.host = "";
        backend.scheme = "http";
        backend.port = ports(80u);
        return backend;
    });
    {
        auto request = make_request();
        http_response response;
        EXPECT_FALSE(selecting.pre_filter(request, response));
        EXPECT_TRUE(selector_called);
        EXPECT_EQ(response.status, http_status::bad_gateway);
    }

    reverse_proxy_filter rejecting(ctx);
    {
        auto request = make_request();
        request.set_header("Transfer-Encoding", "chunked");
        request.set_header("Content-Length", "4");
        http_response response;
        EXPECT_FALSE(rejecting.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::bad_request);
        EXPECT_EQ(response.body, "Invalid proxy request");
    }
    {
        auto request = make_request();
        request.path = "/bad";
        request.path.push_back(static_cast<char>(0x01));
        http_response response;
        EXPECT_FALSE(rejecting.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::bad_request);
    }
    EXPECT_EQ(rejecting.stats_collect().requests, 0u);

    rejecting.enable_connect_tunnel = true;
    rejecting.connect_targets = {"api.internal:443"};
    {
        http_request request;
        request.method = http_method::CONNECT();
        request.path = "api.internal:443";
        http_response response;
        EXPECT_FALSE(rejecting.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::not_implemented);
        EXPECT_TRUE(response.body.contains("http_server::enable_connect"));
    }
    rejecting.connect_targets = {"api.internal"};
    {
        http_request request;
        request.method = http_method::CONNECT();
        request.path = "API.INTERNAL:8443";
        http_response response;
        EXPECT_FALSE(rejecting.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::not_implemented);
    }
    rejecting.connect_targets = {"::1"};
    EXPECT_TRUE(rejecting.is_connect_target_allowed("[::1]:443"));
    EXPECT_FALSE(rejecting.is_connect_target_allowed("[::1"));

    proxy_response_transform transform;
    transform.rewrite_location = true;
    transform.public_origin = "https://public.example";
    rejecting.set_response_transform(transform);
    const auto copied = rejecting.response_transform_config();
    EXPECT_TRUE(copied.rewrite_location);
    EXPECT_EQ(copied.public_origin, "https://public.example");
}

TEST_F(ReverseProxyFilterTest, ConstructorRegistersBackendAndRewritesHeaders) {
    const string raw = make_raw_response({"X-Keep: yes"}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();

    reactor ctx;
    reverse_proxy_filter filter(ctx, "127.0.0.1", backend.port(), "http");
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 0;
    bool rewrite_called = false;
    filter.set_header_rewrite([&rewrite_called](flat_unordered_map<string, string>& headers) {
        rewrite_called = true;
        headers[string("X-Added")] = "1";
    });
    filter.add_skip_response_header("X-Keep");

    http_request request = make_request();
    http_response response;
    filter.pre_filter(request, response);
    EXPECT_TRUE(rewrite_called);
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.body, "ok");
    EXPECT_FALSE(response.has_header("X-Keep"));
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, RawPassthroughAndStructuredSkipHeaders) {
    {
        const string raw = make_raw_response({"X-Skip: secret", "X-Keep: yes"}, "ok");
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.enable_thread_local_clients = false;
        filter.failure_threshold = 0;
        filter.raw_response_passthrough = true;
        filter.add_skip_response_header("X-Skip");

        http_request request = make_request();
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_TRUE(response.raw_response.starts_with("HTTP/1.1 200 OK\r\n"));
        EXPECT_EQ(response.raw_response.find("X-Skip:"), string::npos);
        EXPECT_TRUE(response.raw_response.contains("X-Keep: yes"));
        EXPECT_FALSE(response.close_after_send);
        filter.close_idle_connections();
        backend.stop();
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.enable_thread_local_clients = false;
        filter.failure_threshold = 0;
        filter.raw_response_passthrough = true;

        http_request request = make_request();
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_TRUE(response.raw_response.starts_with("HTTP/1.1 200 OK\r\n"));
        EXPECT_TRUE(response.raw_response.contains("Connection: close"));
        EXPECT_TRUE(response.close_after_send);
        backend.stop();
    }
    {
        const string raw = make_raw_response({"X-Skip: secret", "X-Keep: yes", "Set-Cookie: sid=1; Path=/"}, "ok");
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.enable_thread_local_clients = false;
        filter.failure_threshold = 0;
        filter.add_skip_response_header("X-Skip");
        filter.add_skip_response_header("Set-Cookie");

        http_request request = make_request();
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_FALSE(response.has_header("X-Skip"));
        EXPECT_TRUE(response.has_header("X-Keep"));
        EXPECT_TRUE(response.cookies.empty());
        EXPECT_EQ(response.body, "ok");
        filter.close_idle_connections();
        backend.stop();
    }
}

TEST(HttpProxyStandards, RejectsEmptyHeaderNameAndKeepsTabInForwardRequest) {
    auto request = make_request();
    request.headers[string("")] = "ignored";
    request.set_header("X-Tab", "a\tb");
    const auto raw = http::inner::build_forward_request(make_backend(), request, proxy_forward_options{});
    EXPECT_TRUE(has_header_line(raw, "X-Tab: a\tb"));
    EXPECT_EQ(raw.find("\r\n: "), string::npos);
}

TEST(HttpProxyStandards, RejectsEmptyHeaderNameInRawResponse) {
    proxy_forward_options options;
    const string raw = "HTTP/1.1 200 OK\r\n: value\r\nContent-Length: 0\r\n\r\n";
    EXPECT_FALSE(http::inner::sanitize_raw_response(raw.view(), options).has_value());
}

TEST(HttpProxyStandards, SanitisesResponseWithMultipleConnectionHeaders) {
    proxy_forward_options options;
    const string raw = "HTTP/1.1 200 OK\r\nConnection: X-A\r\nConnection: X-B\r\n"
                       "X-A: 1\r\nX-B: 2\r\nX-Keep: yes\r\nContent-Length: 2\r\n\r\nok";
    const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
    ASSERT_TRUE(sanitised.has_value());
    EXPECT_EQ(sanitised->find("X-A:"), string::npos);
    EXPECT_EQ(sanitised->find("X-B:"), string::npos);
    EXPECT_TRUE(has_header_line(*sanitised, "X-Keep: yes"));
    EXPECT_TRUE(has_header_line(*sanitised, "Content-Length: 2"));
    EXPECT_TRUE(sanitised->ends_with("\r\n\r\nok"));
}

TEST(HttpProxyStandards, SanitisesResponsesWithoutReasonPhraseAndForResetContent) {
    proxy_forward_options options;
    const string bare = "HTTP/1.1 200\r\nContent-Length: 2\r\n\r\nok";
    const auto sanitised = http::inner::sanitize_raw_response(bare.view(), options);
    ASSERT_TRUE(sanitised.has_value());
    EXPECT_TRUE(sanitised->starts_with("HTTP/1.1 200\r\n"));
    EXPECT_TRUE(sanitised->ends_with("\r\n\r\nok"));

    const string reset = "HTTP/1.1 205 Reset Content\r\nContent-Length: 3\r\n\r\nabc";
    const auto no_body = http::inner::sanitize_raw_response(reset.view(), options);
    ASSERT_TRUE(no_body.has_value());
    EXPECT_TRUE(no_body->starts_with("HTTP/1.1 205 Reset Content\r\n"));
    EXPECT_EQ(no_body->find("Content-Length:"), string::npos);
    EXPECT_TRUE(no_body->ends_with("\r\n\r\n"));
}

TEST(HttpProxyStandards, ResolvesBackendEndpointHostnames) {
    const auto host = http::inner::resolve_backend_endpoint("localhost", ports(8080));
    ASSERT_TRUE(host.has_value());
    EXPECT_EQ(host->port(), ports(8080));
    EXPECT_TRUE(host->is_ipv4() || host->is_ipv6());

    const auto numeric = http::inner::resolve_backend_endpoint("127.0.0.1", ports(9090));
    ASSERT_TRUE(numeric.has_value());
    EXPECT_TRUE(numeric->is_ipv4());
    EXPECT_EQ(numeric->port(), ports(9090));

    EXPECT_FALSE(http::inner::resolve_backend_endpoint("bad host name", ports(80)).has_value());
}

TEST(HttpProxyStandards, MapsProxyErrorNoneAndSendFailureBodies) {
    EXPECT_EQ(http::inner::proxy_error_status(proxy_error::none), http_status::internal_server_error);
    EXPECT_EQ(http::inner::proxy_error_status(proxy_error::circuit_open), http_status::service_unavailable);
    EXPECT_EQ(http::inner::proxy_error_body(proxy_error::send_failed), "Upstream request failed");
    EXPECT_EQ(http::inner::proxy_error_body(proxy_error::rejected), "Upstream concurrency limit reached");
    EXPECT_EQ(http::inner::proxy_error_body(proxy_error::circuit_open), "Upstream circuit is open");
    EXPECT_EQ(http::inner::proxy_error_body(proxy_error::none), "");

    http_response response;
    response.status = http_status::ok;
    response.body = "unchanged";
    http::inner::set_proxy_error_response(response, proxy_error::none);
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.body, "unchanged");
}

TEST(HttpProxyStandards, ForwardResponseJoinsConnectionHeadersAndKeepsStatusMessage) {
    http_client_response from;
    from.status = http_status::created;
    from.status_message = "Made";
    from.headers[string("Connection")] = vector<string>{"X-A", "X-B"};
    from.headers[string("X-A")] = vector<string>{"1"};
    from.headers[string("X-B")] = vector<string>{"2"};
    from.headers[string("X-Keep")] = vector<string>{"yes"};
    from.body = "x";
    http_response to;
    http::inner::build_forward_response(move(from), to, proxy_forward_options{});
    EXPECT_EQ(to.status, http_status::created);
    EXPECT_EQ(to.status_message, "Made");
    EXPECT_FALSE(to.has_header("X-A"));
    EXPECT_FALSE(to.has_header("X-B"));
    EXPECT_EQ(string(to.header("X-Keep")), "yes");
    EXPECT_EQ(string(to.header("Content-Length")), "1");

    http_client_response reset;
    reset.status = http_status::reset_content;
    reset.headers[string("Content-Length")] = vector<string>{"3"};
    reset.body = "abc";
    http_response reset_to;
    http::inner::build_forward_response(move(reset), reset_to, proxy_forward_options{});
    EXPECT_FALSE(reset_to.has_header("Content-Length"));
}

TEST(ProxyResponseTransformTest, SkipsBodyRewriteWithoutContentType) {
    http_response response;
    response.status = http_status::ok;
    response.body = "old";
    proxy_response_transform transform;
    transform.rewrite_body_urls = true;
    transform.rewrite_rules = {{"old", "new"}};
    http::inner::apply_response_transform(response, transform, "", "");
    EXPECT_EQ(response.body, "old");
    EXPECT_FALSE(response.has_header("Content-Length"));
}

TEST(ProxyResponseTransformTest, RewritesProtocolRelativeLocationsAndRejectsUnknownAuthorities) {
    {
        http_response response;
        response.status = http_status::found;
        response.set_header("Location", "//backend.example/proto");
        proxy_response_transform transform;
        transform.rewrite_location = true;
        http::inner::apply_response_transform(response, transform, "https://public.example", "//backend.example");
        EXPECT_EQ(string(response.header("Location")), "https://public.example/proto");
    }
    {
        http_response response;
        response.status = http_status::found;
        response.set_header("Location", "//other.example/proto");
        proxy_response_transform transform;
        transform.rewrite_location = true;
        http::inner::apply_response_transform(response, transform, "https://public.example", "http://backend.example");
        EXPECT_EQ(string(response.header("Location")), "//other.example/proto");
    }
    {
        http_response response;
        response.status = http_status::found;
        response.set_header("Location", "http://backend.example/x");
        proxy_response_transform transform;
        transform.rewrite_location = true;
        http::inner::apply_response_transform(response, transform, "https://public.example", "http:///empty");
        EXPECT_EQ(string(response.header("Location")), "http://backend.example/x");
    }
}

TEST(ProxyResponseTransformTest, UsesRequestHostWhenPublicOriginIsUnset) {
    ports backend_port{0u};
    raw_http_backend backend(nullptr, [&backend_port] {
        return make_raw_response({"Location: http://127.0.0.1:" + to_string(backend_port.value()) + "/next"}, "",
                                 "HTTP/1.1 302 Found");
    });
    ASSERT_TRUE(backend.is_bound());
    backend_port = backend.port();
    backend.start();

    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 0;
    proxy_response_transform transform;
    transform.rewrite_location = true;
    filter.set_response_transform(transform);

    const string backend_location = "http://127.0.0.1:" + to_string(backend.port().value()) + "/next";
    {
        auto request = make_request();
        request.set_header("Host", "public.example");
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(string(response.header("Location")), "http://public.example/next");
    }
    {
        auto request = make_request();
        request.headers[string("Host")] = "";
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(string(response.header("Location")), backend_location);
    }
    {
        auto request = make_request();
        request.set_header("Host", "secure.example");
        request.secure_transport = true;
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(string(response.header("Location")), "https://secure.example/next");
    }
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, ConnectAllowlistIgnoresEmptyEntries) {
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.connect_targets = {"", "allowed.example"};
    EXPECT_TRUE(filter.is_connect_target_allowed("allowed.example"));
    EXPECT_TRUE(filter.is_connect_target_allowed("allowed.example:443"));
    EXPECT_FALSE(filter.is_connect_target_allowed("other.example"));
    EXPECT_FALSE(filter.is_connect_target_allowed(""));
}

TEST_F(ReverseProxyFilterTest, ClientForwardedTrustFlagIsHonoured) {
    ports dead_port{0u};
    {
        raw_http_backend probe;
        dead_port = probe.port();
    }
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", dead_port, "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 0;
    filter.connect_timeout = milliseconds(5000);
    filter.receive_timeout = milliseconds(5000);
    string observed_forwarded;
    filter.set_header_rewrite([&observed_forwarded](flat_unordered_map<string, string>& headers) {
        observed_forwarded = string(headers[string("X-Forwarded-For")]);
    });

    auto request = make_request();
    request.trust_forwarded_headers = true;
    request.set_header("X-Forwarded-For", "198.51.100.4");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(response.status, http_status::bad_gateway);
    EXPECT_TRUE(observed_forwarded.contains("198.51.100.4"));
    EXPECT_TRUE(observed_forwarded.contains("203.0.113.9"));
}

TEST_F(ReverseProxyFilterTest, SyncPathReportsMalformedAndTruncatedResponses) {
    {
        const string raw = "not a response\r\n\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.enable_thread_local_clients = false;
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_EQ(response.body, "Upstream response failed");
        filter.close_idle_connections();
        backend.stop();
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nab";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.enable_thread_local_clients = false;
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_EQ(response.body, "Upstream response failed");
        filter.close_idle_connections();
        backend.stop();
    }
}

TEST_F(ReverseProxyFilterTest, SyncPathParsesInterimChunkedHeadAndCloseDelimitedResponses) {
    auto run = [](const string& raw, const http_method& method, const bool close_after) {
        raw_http_backend backend(nullptr, [raw] { return raw; }, close_after);
        if (!backend.is_bound()) {
            return http_response{};
        }
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.enable_thread_local_clients = false;
        filter.failure_threshold = 0;
        http_request request = make_request();
        request.method = method;
        http_response response;
        filter.pre_filter(request, response);
        filter.close_idle_connections();
        backend.stop();
        return response;
    };

    const string interim = "HTTP/1.1 100 Continue\r\n\r\n"
                           "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Type: text/plain\r\n\r\n"
                           "5\r\nhello\r\n0\r\n\r\n";
    const auto chunked = run(interim, http_method::GET(), false);
    EXPECT_EQ(chunked.status, http_status::ok);
    EXPECT_EQ(chunked.body, "hello");
    EXPECT_EQ(string(chunked.header("Content-Length")), "5");
    EXPECT_FALSE(chunked.close_after_send);

    const auto head = run("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n", http_method::HEAD(), false);
    EXPECT_EQ(head.status, http_status::ok);
    EXPECT_TRUE(head.body.empty());
    EXPECT_EQ(string(head.header("Content-Length")), "10");

    const auto no_content = run("HTTP/1.1 204 No Content\r\n\r\n", http_method::GET(), false);
    EXPECT_EQ(no_content.status, http_status::no_content);
    EXPECT_FALSE(no_content.has_header("Content-Length"));

    const auto close_delimited = run("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nstream", http_method::GET(), true);
    EXPECT_EQ(close_delimited.status, http_status::ok);
    EXPECT_EQ(close_delimited.body, "stream");
    EXPECT_EQ(string(close_delimited.header("Content-Length")), "6");
    EXPECT_TRUE(close_delimited.close_after_send);
}

TEST_F(ReverseProxyFilterTest, SyncPathReleasesProbeAndReportsInvalidRewrite) {
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", ports(1), "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 1;
    filter.set_header_rewrite([](flat_unordered_map<string, string>&) { throw exception("rewrite failed"); });

    auto request = make_request();
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(response.status, http_status::bad_request);
    EXPECT_EQ(response.body, "Invalid proxy request");
    EXPECT_EQ(filter.stats_collect().requests, 1u);
}

TEST_F(ProxyPoolTest, DisabledIdleTimeoutSkipsPurging) {
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.enable_thread_local_clients = false;
    filter.idle_timeout = milliseconds(0);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.pool_size, 0u);
    EXPECT_EQ(stats.idle_evictions, 0u);
}

TEST_F(ProxyPoolTest, StatsReportPoolWaitPercentileAfterQueuedRequestCompletes) {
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
    thread busy([&filter, &busy_status] { busy_status = proxy_get(filter, "/busy"); });
    ASSERT_TRUE(wait_until_arrived(latch, 1));
    http_status queued_status = http_status::internal_server_error;
    thread queued([&filter, &queued_status] { queued_status = proxy_get(filter, "/queued"); });
    this_thread::sleep_for_ms(300);

    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    busy.join();
    queued.join();
    EXPECT_EQ(busy_status, http_status::ok);
    EXPECT_EQ(queued_status, http_status::ok);

    const auto stats = filter.stats_collect();
    EXPECT_GE(stats.pool_waits, 1u);
    EXPECT_GT(stats.pool_wait_p99.count(), 0);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, ThreadLocalClientReusesAcrossRequestsAndSwitchesBackendKey) {
    const string raw = make_raw_response({}, "ok");
    raw_http_backend first(nullptr, [raw] { return raw; });
    raw_http_backend second(nullptr, [raw] { return raw; });
    ASSERT_TRUE(first.is_bound());
    ASSERT_TRUE(second.is_bound());
    first.start();
    second.start();

    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", first.port(), "http"});
    filter.add_backend({"127.0.0.1", second.port(), "http"});
    filter.enable_thread_local_clients = true;
    filter.max_connections_per_backend = 0;
    filter.failure_threshold = 0;

    EXPECT_EQ(proxy_get(filter), http_status::ok);
    EXPECT_EQ(filter.stats_collect().backend_connections, 1u);
    EXPECT_EQ(proxy_get(filter), http_status::ok);
    EXPECT_EQ(filter.stats_collect().backend_connections, 2u);
    EXPECT_EQ(proxy_get(filter), http_status::ok);
    EXPECT_EQ(filter.stats_collect().backend_connections, 3u);

    clear_thread_local_client_cache();
    filter.close_idle_connections();
    first.stop();
    second.stop();
}

TEST_F(ProxyPoolTest, ThreadLocalClientIsReplacedAfterIdleTimeout) {
    const string raw = make_raw_response({}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();

    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = true;
    filter.max_connections_per_backend = 0;
    filter.failure_threshold = 0;
    filter.idle_timeout = milliseconds(50);
    EXPECT_EQ(proxy_get(filter), http_status::ok);
    EXPECT_EQ(filter.stats_collect().backend_connections, 1u);
    this_thread::sleep_for_ms(90);
    EXPECT_EQ(proxy_get(filter), http_status::ok);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.backend_connections, 2u);
    EXPECT_GE(stats.idle_evictions, 1u);

    clear_thread_local_client_cache();
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, EvictsOldestIdleConnectionWhenPoolExceedsLimit) {
    reactor ctx;
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();

    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 0;
    filter.max_idle_connections = 2;

    vector<http_status> statuses(3, http_status::internal_server_error);
    vector<thread> workers;
    for (int i = 0; i < 3; ++i) {
        workers.emplace_back(
                [&filter, &statuses, i] { statuses[static_cast<size_t>(i)] = proxy_get(filter, "/block"); });
    }
    ASSERT_TRUE(wait_until_arrived(latch, 3));
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    for (auto& worker: workers) {
        worker.join();
    }
    for (const auto status: statuses) {
        EXPECT_EQ(status, http_status::ok);
    }
    const auto stats = filter.stats_collect();
    EXPECT_LE(stats.pool_size, 2u);
    EXPECT_GE(stats.idle_evictions, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST(HttpProxyStandards, AcceptsEveryTokenCharacterInHeaderName) {
    const string token_name = "a0z9Z!#$%&'*+-.^_`|~";
    auto request = make_request();
    request.headers[token_name] = "value";
    const auto raw = http::inner::build_forward_request(make_backend(), request, proxy_forward_options{});
    EXPECT_TRUE(has_header_line(raw, token_name + ": value"));
    const auto tokens = http::inner::connection_option_tokens(token_name.view());
    ASSERT_EQ(tokens.size(), 1u);
    EXPECT_EQ(tokens[0], token_name);
}

TEST(HttpProxyStandards, OriginFormTargetAndFramingBoundaries) {
    const auto target = http::inner::build_origin_form_target("http://upstream.example?x=1", "b=2");
    ASSERT_TRUE(target.has_value());
    EXPECT_EQ(*target, "/?b=2");

    auto negative = make_request();
    negative.headers[string("Content-Length")] = "-1";
    EXPECT_TRUE(http::inner::has_ambiguous_request_framing(negative));

    auto mixed = make_request();
    mixed.headers[string("Content-Length")] = "5, -1";
    EXPECT_TRUE(http::inner::has_ambiguous_request_framing(mixed));
}

TEST(HttpProxyStandards, SanitiseRejectsMalformedStatusLines) {
    proxy_forward_options options;
    const string invalids[] = {
            "HTTP/1X1 200 OK\r\n\r\n", "HTTP/x.1 200 OK\r\n\r\n", "HTTP/A.1 200 OK\r\n\r\n", "HTTP/!.1 200 OK\r\n\r\n",
            "HTTP/1.! 200 OK\r\n\r\n", "HTTP/1.1 2!0 OK\r\n\r\n", "HTTP/1.1 2:0 OK\r\n\r\n",
    };
    for (const auto& raw: invalids) {
        EXPECT_FALSE(http::inner::sanitize_raw_response(raw.view(), options).has_value()) << raw.data();
    }
}

TEST(HttpProxyStandards, SanitiseHandlesDuplicateHeadersAndChunkBoundaries) {
    proxy_forward_options options;
    {
        string raw = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 2\r\n"
                     "X-Dup: a\r\nx-dup: b\r\n";
        for (int i = 0; i < 40; ++i) {
            raw += "X-H";
            raw += to_string(i);
            raw += ": v\r\n";
        }
        raw += "\r\nok";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(sanitised->ends_with("\r\n\r\nok"));
        EXPECT_EQ(count_occurrences(*sanitised, "\r\nContent-Length: 2\r\n"), 1u);
        EXPECT_EQ(count_occurrences(*sanitised, "\r\nX-Dup: a\r\n"), 1u);
        EXPECT_EQ(count_occurrences(*sanitised, "\r\nx-dup: b\r\n"), 1u);
        EXPECT_TRUE(has_header_line(*sanitised, "X-H39: v"));
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\nContent-Type: text/plain\r\n\r\ncompressed";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_EQ(sanitised->find("Transfer-Encoding:"), string::npos);
        EXPECT_TRUE(has_header_line(*sanitised, "Content-Length: 10"));
        EXPECT_TRUE(sanitised->ends_with("\r\n\r\ncompressed"));
    }
    {
        const string raw = "HTTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\nok";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(sanitised->starts_with("HTTP/1.0 200 OK\r\n"));
        EXPECT_TRUE(sanitised->ends_with("\r\n\r\nok"));
    }
    {
        const string missing_crlf = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5";
        EXPECT_FALSE(http::inner::sanitize_raw_response(missing_crlf.view(), options).has_value());
        const string short_chunk = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc";
        EXPECT_FALSE(http::inner::sanitize_raw_response(short_chunk.view(), options).has_value());
    }
}

TEST(HttpProxyStandards, SanitiseHandlesSwitchingProtocolsNotModifiedAndListedHeaders) {
    proxy_forward_options options;
    {
        const string raw = "HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n\r\n";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(sanitised->starts_with("HTTP/1.1 101 Switching Protocols\r\n"));
        EXPECT_EQ(sanitised->find("Content-Length:"), string::npos);
        EXPECT_TRUE(sanitised->ends_with("\r\n\r\n"));
    }
    {
        const string raw = "HTTP/1.1 304 Not Modified\r\nETag: \"v1\"\r\nContent-Length: 0\r\n\r\n";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(sanitised->starts_with("HTTP/1.1 304 Not Modified\r\n"));
        EXPECT_TRUE(has_header_line(*sanitised, "ETag: \"v1\""));
        EXPECT_EQ(sanitised->find("Content-Length:"), string::npos);
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nProxy-Connection: X-Drop\r\nX-Drop: remove\r\n"
                           "Content-Length: 2\r\n\r\nok";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_EQ(sanitised->find("X-Drop:"), string::npos);
        EXPECT_EQ(sanitised->find("Proxy-Connection:"), string::npos);
        EXPECT_TRUE(sanitised->ends_with("\r\n\r\nok"));
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nVia: \r\nVia: 1.1 edge\r\nContent-Length: 2\r\n\r\nok";
        const auto sanitised = http::inner::sanitize_raw_response(raw.view(), options);
        ASSERT_TRUE(sanitised.has_value());
        EXPECT_TRUE(has_header_line(*sanitised, "Via: 1.1 edge, 1.1 NexusForce"));
    }
}

TEST(HttpProxyStandards, ForwardResponseDropsTransferEncodingAndKeepsCookies) {
    http_client_response from;
    from.status = http_status::ok;
    from.headers[string("Transfer-Encoding")] = vector<string>{"chunked"};
    from.headers[string("Content-Length")] = vector<string>{"99"};
    from.headers[string("Set-Cookie")] = vector<string>{"sid=1; Path=/"};
    from.headers[string("X-Keep")] = vector<string>{"yes"};
    from.body = "ok";
    http_response to;
    http::inner::build_forward_response(move(from), to, proxy_forward_options{});
    EXPECT_FALSE(to.has_header("Transfer-Encoding"));
    EXPECT_FALSE(to.has_header("Set-Cookie"));
    EXPECT_EQ(string(to.header("Content-Length")), "2");
    EXPECT_EQ(string(to.header("X-Keep")), "yes");
    ASSERT_EQ(to.cookies.size(), 1u);
    EXPECT_EQ(to.cookies[0].name.cookie_name(), "sid");
}

TEST(HttpProxyStandards, ResolvesIpv6BackendHostnames) {
    optional<ip_address> ipv6;
    for (const auto* name: {"ip6-localhost", "ip6-loopback", "localhost"}) {
        const auto endpoint = http::inner::resolve_backend_endpoint(name, ports(8081));
        if (endpoint && endpoint->is_ipv6()) {
            ipv6 = endpoint;
            break;
        }
    }
#ifdef NEFORCE_PLATFORM_LINUX
    ASSERT_TRUE(ipv6.has_value());
#endif
    if (!ipv6) {
        GTEST_SKIP();
    }
    EXPECT_EQ(ipv6->port(), ports(8081));
    EXPECT_TRUE(http::inner::resolve_backend_endpoint("localhost", ports(8080)).has_value());
}

TEST(ProxyResponseTransformTest, SkipsBodyRewriteForEmptyContentType) {
    http_response response;
    response.status = http_status::ok;
    response.set_header("Content-Type", "");
    response.body = "old";
    proxy_response_transform transform;
    transform.rewrite_body_urls = true;
    transform.rewrite_rules = {{"old", "new"}};
    http::inner::apply_response_transform(response, transform, "", "");
    EXPECT_EQ(response.body, "old");
    EXPECT_FALSE(response.has_header("Content-Length"));
}

TEST(ProxyResponseTransformTest, SkipsBodyRewriteWhenNothingMatches) {
    http_response response;
    response.status = http_status::ok;
    response.set_header("Content-Type", "text/html");
    response.body = "unchanged";
    proxy_response_transform transform;
    transform.rewrite_body_urls = true;
    transform.rewrite_rules = {{"old", "new"}};
    http::inner::apply_response_transform(response, transform, "", "");
    EXPECT_EQ(response.body, "unchanged");
    EXPECT_FALSE(response.has_header("Content-Length"));
}

TEST(ProxyResponseTransformTest, RewritesBodyOriginOnlyWhenBothOriginsPresent) {
    for (int i = 0; i < 2; ++i) {
        http_response response;
        response.status = http_status::ok;
        response.set_header("Content-Type", "text/html");
        response.body = "old http://backend.example/x";
        proxy_response_transform transform;
        transform.rewrite_body_urls = true;
        transform.rewrite_rules = {{"old", "new"}};
        http::inner::apply_response_transform(response, transform, i == 0 ? "" : "https://public.example",
                                              i == 0 ? "http://backend.example" : "");
        EXPECT_EQ(response.body, "new http://backend.example/x");
    }
}

TEST(ProxyResponseTransformTest, RewritesLocationWithoutPathAndSkipsEmptyOrigins) {
    proxy_response_transform transform;
    transform.rewrite_location = true;
    const auto rewrite = [&transform](const string& location, const string& public_origin,
                                      const string& backend_origin) {
        http_response response;
        response.status = http_status::found;
        response.set_header("Location", location);
        http::inner::apply_response_transform(response, transform, public_origin.view(), backend_origin.view());
        return string(response.header("Location"));
    };
    EXPECT_EQ(rewrite("http://backend.example", "https://public.example", "http://backend.example"),
              "https://public.example");
    EXPECT_EQ(rewrite("//backend.example", "https://public.example", "http://backend.example"),
              "https://public.example");
    EXPECT_EQ(rewrite("http://backend.example", "https://public.example", ""), "http://backend.example");
    EXPECT_EQ(rewrite("http://backend.example", "", "http://backend.example"), "http://backend.example");
}

TEST(ProxyResponseTransformTest, RejectsControlCharactersInRewriteRules) {
    proxy_rewrite_rule unsafe_to;
    unsafe_to.from = "target";
    unsafe_to.to = "x";
    unsafe_to.to.push_back(static_cast<char>(0x7F));
    proxy_rewrite_rule unsafe_from;
    unsafe_from.from = "tar";
    unsafe_from.from.push_back(static_cast<char>(0x7F));
    unsafe_from.to = "x";

    http_response response;
    response.status = http_status::found;
    response.set_header("Location", "/target");
    proxy_response_transform transform;
    transform.rewrite_location = true;
    transform.rewrite_rules.push_back(move(unsafe_to));
    transform.rewrite_rules.push_back(move(unsafe_from));
    http::inner::apply_response_transform(response, transform, "", "");
    EXPECT_EQ(string(response.header("Location")), "/target");
}

TEST(ProxyCircuitBreakerTest, PolicyEdgeCasesAndProbeLimits) {
    proxy_circuit_breaker breaker;
    breaker.set_policy(0, milliseconds(100), 0);
    EXPECT_EQ(breaker.state(), circuit_state::closed);
    EXPECT_EQ(breaker.half_open_max_requests, 1u);

    breaker.set_policy(2, milliseconds(50), 3);
    const auto now = steady_clock::now();
    EXPECT_TRUE(breaker.allow_request(now));
    breaker.record_failure(now);
    EXPECT_EQ(breaker.consecutive_failures(), 1u);
    EXPECT_EQ(breaker.state(now), circuit_state::closed);
    breaker.record_failure(now);
    EXPECT_EQ(breaker.state(now), circuit_state::open);
    EXPECT_FALSE(breaker.allow_request(now));

    const auto later = now + milliseconds(100);
    EXPECT_TRUE(breaker.allow_request(later));
    EXPECT_EQ(breaker.state(later), circuit_state::half_open);
    EXPECT_TRUE(breaker.allow_request(later));
    EXPECT_TRUE(breaker.allow_request(later));
    EXPECT_FALSE(breaker.allow_request(later));
    breaker.release_probe(later);
    EXPECT_TRUE(breaker.allow_request(later));

    proxy_circuit_breaker immediate;
    immediate.failure_threshold = 1;
    immediate.recovery_timeout = milliseconds(0);
    immediate.record_failure(now);
    EXPECT_TRUE(immediate.allow_request(now));
    EXPECT_EQ(immediate.state(now), circuit_state::half_open);
}

TEST_F(ReverseProxyFilterTest, FilterForwardedTrustFlagIsHonoured) {
    ports dead_port{0u};
    {
        raw_http_backend probe;
        dead_port = probe.port();
    }
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", dead_port, "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 0;
    filter.trust_forwarded_headers = true;
    filter.connect_timeout = milliseconds(5000);
    filter.receive_timeout = milliseconds(5000);
    string observed_forwarded;
    filter.set_header_rewrite([&observed_forwarded](flat_unordered_map<string, string>& headers) {
        observed_forwarded = string(headers[string("X-Forwarded-For")]);
    });

    auto request = make_request();
    request.set_header("X-Forwarded-For", "198.51.100.4");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(response.status, http_status::bad_gateway);
    EXPECT_TRUE(observed_forwarded.contains("198.51.100.4"));
    EXPECT_TRUE(observed_forwarded.contains("203.0.113.9"));
}

TEST_F(ProxyPoolTest, ThreadLocalCacheReplacesClientFromNestedFilter) {
    const string raw = make_raw_response({}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter outer(ctx);
    reverse_proxy_filter inner(ctx);
    outer.add_backend({"127.0.0.1", backend.port(), "http"});
    inner.add_backend({"127.0.0.1", backend.port(), "http"});
    outer.enable_thread_local_clients = true;
    outer.max_connections_per_backend = 0;
    outer.failure_threshold = 0;
    inner.enable_thread_local_clients = true;
    inner.max_connections_per_backend = 0;
    inner.failure_threshold = 0;

    atomic<bool> nested{false};
    atomic<int> nested_status{-1};
    outer.set_header_rewrite([&inner, &nested, &nested_status](flat_unordered_map<string, string>&) {
        if (!nested.exchange(true)) {
            nested_status.store(static_cast<int>(proxy_get(inner, "/inner")), memory_order_relaxed);
        }
    });
    EXPECT_EQ(proxy_get(outer, "/outer"), http_status::ok);
    EXPECT_EQ(nested_status.load(memory_order_relaxed), static_cast<int>(http_status::ok));
    EXPECT_EQ(outer.stats_collect().backend_connections, 1u);
    EXPECT_EQ(inner.stats_collect().backend_connections, 1u);

    clear_thread_local_client_cache();
    outer.close_idle_connections();
    inner.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, ThreadLocalCacheReplacesClientFromNestedBackend) {
    const string raw = make_raw_response({}, "ok");
    raw_http_backend first(nullptr, [raw] { return raw; });
    raw_http_backend second(nullptr, [raw] { return raw; });
    ASSERT_TRUE(first.is_bound());
    ASSERT_TRUE(second.is_bound());
    first.start();
    second.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.enable_thread_local_clients = true;
    filter.max_connections_per_backend = 0;
    filter.failure_threshold = 0;
    const proxy_backend first_backend{"127.0.0.1", first.port(), "http"};
    const proxy_backend second_backend{"127.0.0.1", second.port(), "http"};
    filter.set_backend_selector([&first_backend, &second_backend](const http_request& request) {
        return request.path == "/inner" ? second_backend : first_backend;
    });

    atomic<bool> nested{false};
    atomic<int> nested_status{-1};
    filter.set_header_rewrite([&filter, &nested, &nested_status](flat_unordered_map<string, string>&) {
        if (!nested.exchange(true)) {
            nested_status.store(static_cast<int>(proxy_get(filter, "/inner")), memory_order_relaxed);
        }
    });
    EXPECT_EQ(proxy_get(filter, "/outer"), http_status::ok);
    EXPECT_EQ(nested_status.load(memory_order_relaxed), static_cast<int>(http_status::ok));
    EXPECT_EQ(filter.stats_collect().backend_connections, 2u);
    EXPECT_EQ(proxy_get(filter, "/outer"), http_status::ok);
    EXPECT_EQ(filter.stats_collect().backend_connections, 2u);

    clear_thread_local_client_cache();
    filter.close_idle_connections();
    first.stop();
    second.stop();
}

TEST_F(ReverseProxyFilterTest, SyncTimeoutBudgetVariants) {
    ports dead_port{0u};
    {
        raw_http_backend probe;
        ASSERT_TRUE(probe.is_bound());
        dead_port = probe.port();
    }
    const milliseconds connect_budgets[] = {milliseconds(0), milliseconds(100), milliseconds(5000)};
    const milliseconds receive_budgets[] = {milliseconds(5000), milliseconds(50), milliseconds(0)};
    for (int i = 0; i < 3; ++i) {
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", dead_port, "http"});
        filter.enable_thread_local_clients = false;
        filter.failure_threshold = 0;
        filter.connect_timeout = connect_budgets[i];
        filter.receive_timeout = receive_budgets[i];
        const auto status = proxy_get(filter);
        if (i == 1) {
            EXPECT_TRUE(status == http_status::bad_gateway || status == http_status::gateway_timeout);
        } else {
            EXPECT_EQ(status, http_status::bad_gateway);
        }
    }
}

TEST_F(ReverseProxyFilterTest, SyncPathParsesNotModifiedAndSwitchingProtocols) {
    {
        const string raw = "HTTP/1.1 304 Not Modified\r\nContent-Length: 0\r\n\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.enable_thread_local_clients = false;
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::not_modified);
        EXPECT_TRUE(response.body.empty());
        EXPECT_FALSE(response.has_header("Content-Length"));
        filter.close_idle_connections();
        backend.stop();
    }
    {
        const string raw = "HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.enable_thread_local_clients = false;
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::switching_protocols);
        EXPECT_FALSE(response.close_after_send);
        EXPECT_TRUE(response.body.empty());
        filter.close_idle_connections();
        backend.stop();
    }
}

TEST_F(ProxyPoolTest, SyncPoolClosesConnectionWhenIdleRetentionDisabled) {
    const string raw = make_raw_response({}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 0;
    filter.max_idle_connections = 0;
    EXPECT_EQ(proxy_get(filter), http_status::ok);
    EXPECT_EQ(proxy_get(filter), http_status::ok);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.backend_connections, 2u);
    EXPECT_EQ(stats.pool_size, 0u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, SyncUnlimitedQueueWaitsForActiveConnection) {
    reactor ctx;
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 0;
    filter.failure_threshold = 0;

    http_status busy_status = http_status::internal_server_error;
    thread busy([&filter, &busy_status] { busy_status = proxy_get(filter, "/busy"); });
    ASSERT_TRUE(wait_until_arrived(latch, 1));
    http_status queued_status = http_status::internal_server_error;
    thread queued([&filter, &queued_status] { queued_status = proxy_get(filter, "/queued"); });
    this_thread::sleep_for_ms(200);
    EXPECT_EQ(filter.stats_collect().queue_rejections, 0u);
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    busy.join();
    queued.join();
    EXPECT_EQ(busy_status, http_status::ok);
    EXPECT_EQ(queued_status, http_status::ok);
    EXPECT_GE(filter.stats_collect().pool_waits, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, ThreadLocalCacheHandlesReentrantRequestAndReuse) {
    const string raw = make_raw_response({}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = true;
    filter.max_connections_per_backend = 0;
    filter.failure_threshold = 0;

    atomic<bool> nested{false};
    atomic<int> nested_status{-1};
    filter.set_header_rewrite([&filter, &nested, &nested_status](flat_unordered_map<string, string>&) {
        if (!nested.exchange(true)) {
            nested_status.store(static_cast<int>(proxy_get(filter, "/inner")), memory_order_relaxed);
        }
    });
    EXPECT_EQ(proxy_get(filter, "/outer"), http_status::ok);
    EXPECT_EQ(nested_status.load(memory_order_relaxed), static_cast<int>(http_status::ok));
    EXPECT_EQ(filter.stats_collect().backend_connections, 2u);
    EXPECT_EQ(proxy_get(filter, "/after"), http_status::ok);
    EXPECT_EQ(filter.stats_collect().backend_connections, 2u);

    clear_thread_local_client_cache();
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, ThreadLocalEnabledStillPoolsWhenConcurrencyLimited) {
    reactor ctx;
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = true;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 1;
    filter.failure_threshold = 0;

    http_status busy_status = http_status::internal_server_error;
    thread busy([&filter, &busy_status] { busy_status = proxy_get(filter, "/busy"); });
    ASSERT_TRUE(wait_until_arrived(latch, 1));
    http_status queued_status = http_status::internal_server_error;
    thread queued([&filter, &queued_status] { queued_status = proxy_get(filter, "/queued"); });
    this_thread::sleep_for_ms(200);
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    busy.join();
    queued.join();
    EXPECT_EQ(busy_status, http_status::ok);
    EXPECT_EQ(queued_status, http_status::ok);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.backend_connections, 1u);
    EXPECT_GE(stats.pool_waits, 1u);
    clear_thread_local_client_cache();
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, PurgeCompactsFreshIdleEntryAfterExpiredOne) {
    const string raw = make_raw_response({}, "ok");
    mutex gate_mutex;
    condition_variable gate_cv;
    int calls = 0;
    raw_http_backend backend(nullptr, [&gate_mutex, &gate_cv, &calls, raw] {
        int index = 0;
        {
            unique_lock<mutex> lk(gate_mutex);
            index = calls++;
            gate_cv.notify_all();
            if (index == 0) {
                static_cast<void>(gate_cv.wait_for(lk, milliseconds(2000), [&calls] { return calls >= 2; }));
            }
        }
        if (index == 1) {
            this_thread::sleep_for_ms(200);
        }
        return raw;
    });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.max_connections_per_backend = 2;
    filter.idle_timeout = milliseconds(600);
    filter.failure_threshold = 0;

    http_status statuses[2] = {http_status::internal_server_error, http_status::internal_server_error};
    thread first([&filter, &statuses] { statuses[0] = proxy_get(filter, "/first"); });
    thread second([&filter, &statuses] { statuses[1] = proxy_get(filter, "/second"); });
    first.join();
    second.join();
    ASSERT_EQ(statuses[0], http_status::ok);
    ASSERT_EQ(statuses[1], http_status::ok);

    this_thread::sleep_for_ms(500);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.pool_size, 1u);
    EXPECT_GE(stats.idle_evictions, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, CircuitThresholdRequiresTwoFailures) {
    ports dead_port{0u};
    {
        raw_http_backend probe;
        ASSERT_TRUE(probe.is_bound());
        dead_port = probe.port();
    }
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", dead_port, "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 2;
    filter.recovery_timeout = milliseconds(60000);
    filter.connect_timeout = milliseconds(300);
    filter.receive_timeout = milliseconds(300);

    const auto first = proxy_get(filter);
    EXPECT_TRUE(first == http_status::bad_gateway || first == http_status::gateway_timeout);
    EXPECT_EQ(filter.stats_collect().circuit_opens, 0u);
    const auto second = proxy_get(filter);
    EXPECT_TRUE(second == http_status::bad_gateway || second == http_status::gateway_timeout);
    EXPECT_GE(filter.stats_collect().circuit_opens, 1u);
    EXPECT_EQ(proxy_get(filter), http_status::service_unavailable);
    EXPECT_GE(filter.stats_collect().circuit_open_rejections, 1u);
}

TEST(HttpProxyStandards, TargetAndFramingEqualityBoundaries) {
    const auto http_prefix = http::inner::build_origin_form_target("http://", "");
    ASSERT_TRUE(http_prefix.has_value());
    EXPECT_EQ(*http_prefix, "/");
    const auto https_prefix = http::inner::build_origin_form_target("https://", "");
    ASSERT_TRUE(https_prefix.has_value());
    EXPECT_EQ(*https_prefix, "/");

    const auto ambiguous = [](const string& value) {
        auto request = make_request();
        request.headers[string("Content-Length")] = value;
        return http::inner::has_ambiguous_request_framing(request);
    };
    EXPECT_FALSE(ambiguous("0"));
    EXPECT_FALSE(ambiguous("9"));
    EXPECT_TRUE(ambiguous("5,"));
}

TEST(HttpProxyStandards, SanitiseAcceptsStatusDigitBoundaries) {
    const string raws[] = {
            "HTTP/0.9 200 OK\r\nContent-Length: 2\r\n\r\nok",
            "HTTP/9.1 200 OK\r\nContent-Length: 2\r\n\r\nok",
            "HTTP/1.9 200 OK\r\nContent-Length: 2\r\n\r\nok",
            "HTTP/1.1 299 OK\r\nContent-Length: 2\r\n\r\nok",
    };
    const string prefixes[] = {"HTTP/0.9 200 OK\r\n", "HTTP/9.1 200 OK\r\n", "HTTP/1.9 200 OK\r\n",
                               "HTTP/1.1 299 OK\r\n"};
    for (int i = 0; i < 4; ++i) {
        const auto sanitised = http::inner::sanitize_raw_response(raws[i].view(), proxy_forward_options{});
        ASSERT_TRUE(sanitised.has_value()) << raws[i].data();
        EXPECT_TRUE(sanitised->starts_with(prefixes[i].view()));
        EXPECT_TRUE(sanitised->ends_with("\r\n\r\nok"));
    }
}

TEST(HttpProxyStandards, CollectsSetCookiesWithUppercaseAttributes) {
    const vector<string> values{"sid=1; PATH=/upper; SAMESITE=Lax; DOMAIN=.Example.com"};
    const auto cookies = http::inner::collect_set_cookies(values);
    ASSERT_EQ(cookies.size(), 1u);
    EXPECT_EQ(cookies[0].path, "/upper");
    EXPECT_EQ(cookies[0].same_site, "Lax");
    EXPECT_EQ(cookies[0].domain, ".Example.com");
    EXPECT_FALSE(cookies[0].host_only);
}

TEST(HttpProxyStandards, ClassifiesTimeoutAtExactBudget) {
    EXPECT_EQ(http::inner::classify_proxy_failure(milliseconds{5000}, milliseconds{5000}), proxy_error::timed_out);
    EXPECT_EQ(http::inner::classify_proxy_failure(milliseconds{4999}, milliseconds{5000}), proxy_error::receive_failed);
}

TEST(ProxyResponseTransformTest, AllowsSpacesInRewriteRules) {
    proxy_rewrite_rule rule;
    rule.from = "from space";
    rule.to = "to space";
    http_response response;
    response.status = http_status::found;
    response.set_header("Location", "/from space");
    proxy_response_transform transform;
    transform.rewrite_location = true;
    transform.rewrite_rules.push_back(move(rule));
    http::inner::apply_response_transform(response, transform, "", "");
    EXPECT_EQ(string(response.header("Location")), "/to space");
}

TEST(ProxyCircuitBreakerTest, RecoveryTimeoutBoundaryEdges) {
    const auto now = steady_clock::now();
    {
        proxy_circuit_breaker breaker;
        breaker.failure_threshold = 1;
        breaker.recovery_timeout = milliseconds(50);
        breaker.record_failure(now);
        EXPECT_FALSE(breaker.allow_request(now));
        EXPECT_TRUE(breaker.allow_request(now + milliseconds(50)));
        EXPECT_EQ(breaker.state(now + milliseconds(50)), circuit_state::half_open);
    }
    {
        proxy_circuit_breaker breaker;
        breaker.failure_threshold = 1;
        breaker.recovery_timeout = milliseconds(50);
        breaker.record_failure(now);
        EXPECT_EQ(breaker.state(now + milliseconds(50)), circuit_state::half_open);
    }
    {
        const auto future = now + milliseconds(1000);
        proxy_circuit_breaker breaker;
        breaker.failure_threshold = 1;
        breaker.recovery_timeout = milliseconds(0);
        breaker.record_failure(future);
        EXPECT_TRUE(breaker.allow_request(now));
        EXPECT_EQ(breaker.state(now), circuit_state::half_open);
    }
    {
        const auto future = now + milliseconds(1000);
        proxy_circuit_breaker breaker;
        breaker.failure_threshold = 1;
        breaker.recovery_timeout = milliseconds(0);
        breaker.record_failure(future);
        EXPECT_EQ(breaker.state(now), circuit_state::half_open);
    }
}

TEST_F(ReverseProxyFilterTest, SyncThreadLocalIdleTimeoutZeroBoundary) {
    const string raw = make_raw_response({}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = true;
    filter.max_connections_per_backend = 0;
    filter.failure_threshold = 0;
    filter.idle_timeout = milliseconds(0);
    EXPECT_EQ(proxy_get(filter, "/first"), http_status::ok);
    EXPECT_EQ(proxy_get(filter, "/second"), http_status::ok);
    EXPECT_EQ(filter.stats_collect().backend_connections, 1u);
    clear_thread_local_client_cache();
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, SyncPoolIdleTimeoutZeroKeepsPooledConnection) {
    const string raw = make_raw_response({}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 0;
    filter.idle_timeout = milliseconds(0);
    EXPECT_EQ(proxy_get(filter, "/first"), http_status::ok);
    const auto first = filter.stats_collect();
    EXPECT_EQ(first.pool_size, 1u);
    EXPECT_EQ(first.idle_evictions, 0u);
    const auto second = filter.stats_collect();
    EXPECT_EQ(second.pool_size, 1u);
    EXPECT_EQ(second.idle_evictions, 0u);
    EXPECT_EQ(second.backend_connections, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, SyncCircuitOpensAtThresholdEquality) {
    ports dead_port{0u};
    {
        raw_http_backend probe;
        ASSERT_TRUE(probe.is_bound());
        dead_port = probe.port();
    }
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", dead_port, "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 1;
    filter.recovery_timeout = milliseconds(60000);
    filter.connect_timeout = milliseconds(300);
    filter.receive_timeout = milliseconds(300);
    const auto first = proxy_get(filter);
    EXPECT_TRUE(first == http_status::bad_gateway || first == http_status::gateway_timeout);
    EXPECT_GE(filter.stats_collect().circuit_opens, 1u);
    EXPECT_EQ(proxy_get(filter), http_status::service_unavailable);
    EXPECT_GE(filter.stats_collect().circuit_open_rejections, 1u);
}

TEST_F(ReverseProxyFilterTest, SyncPoolQueueLimitBoundaries) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 1;
    filter.failure_threshold = 0;

    http_status busy_status = http_status::internal_server_error;
    thread busy([&filter, &busy_status] { busy_status = proxy_get(filter, "/busy"); });
    ASSERT_TRUE(wait_until_arrived(latch, 1));

    http_status queued_status = http_status::internal_server_error;
    thread queued([&filter, &queued_status] { queued_status = proxy_get(filter, "/queued"); });
    this_thread::sleep_for_ms(200);
    EXPECT_EQ(latch->arrived.load(memory_order_relaxed), 1);

    atomic<bool> rejected_done{false};
    http_status rejected_status = http_status::internal_server_error;
    thread rejected([&filter, &rejected_status, &rejected_done] {
        rejected_status = proxy_get(filter, "/rejected");
        rejected_done.store(true, memory_order_relaxed);
    });
    this_thread::sleep_for_ms(200);
    EXPECT_TRUE(rejected_done.load(memory_order_relaxed));

    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    busy.join();
    queued.join();
    rejected.join();

    EXPECT_EQ(busy_status, http_status::ok);
    EXPECT_EQ(queued_status, http_status::ok);
    EXPECT_EQ(rejected_status, http_status::service_unavailable);
    EXPECT_GE(filter.stats_collect().queue_rejections, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, SyncPoolUnlimitedQueueBoundary) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 0;
    filter.failure_threshold = 0;

    http_status busy_status = http_status::internal_server_error;
    thread busy([&filter, &busy_status] { busy_status = proxy_get(filter, "/busy"); });
    ASSERT_TRUE(wait_until_arrived(latch, 1));

    atomic<bool> queued_done{false};
    http_status queued_status = http_status::internal_server_error;
    thread queued([&filter, &queued_status, &queued_done] {
        queued_status = proxy_get(filter, "/queued");
        queued_done.store(true, memory_order_relaxed);
    });
    this_thread::sleep_for_ms(200);
    EXPECT_FALSE(queued_done.load(memory_order_relaxed));
    EXPECT_EQ(latch->arrived.load(memory_order_relaxed), 1);
    EXPECT_EQ(filter.stats_collect().queue_rejections, 0u);

    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    busy.join();
    queued.join();

    EXPECT_EQ(busy_status, http_status::ok);
    EXPECT_EQ(queued_status, http_status::ok);
    EXPECT_GE(filter.stats_collect().pool_waits, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, SyncPoolIdleLimitEvictionBoundary) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.max_connections_per_backend = 2;
    filter.max_idle_connections = 1;
    filter.failure_threshold = 0;

    http_status first_status = http_status::internal_server_error;
    http_status second_status = http_status::internal_server_error;
    thread first([&filter, &first_status] { first_status = proxy_get(filter, "/first"); });
    thread second([&filter, &second_status] { second_status = proxy_get(filter, "/second"); });
    ASSERT_TRUE(wait_until_arrived(latch, 2));
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    first.join();
    second.join();
    EXPECT_EQ(first_status, http_status::ok);
    EXPECT_EQ(second_status, http_status::ok);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.backend_connections, 2u);
    EXPECT_EQ(stats.pool_size, 1u);
    EXPECT_GE(stats.idle_evictions, 1u);
    filter.close_idle_connections();
    backend.stop();
}

#ifdef NEFORCE_STANDARD_20
TEST(ReverseProxyAsyncTest, EarlyExitsAndSyncDelegation) {
    reactor ctx;
    {
        reverse_proxy_filter filter(ctx);
        filter.set_path_prefix("/api");
        auto request = make_request();
        request.path = "/other";
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        EXPECT_TRUE(outcome.called);
        EXPECT_TRUE(outcome.continued);
    }
    {
        reverse_proxy_filter filter(ctx);
        http_request request;
        request.method = http_method::CONNECT();
        request.path = "example.com:443";
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        EXPECT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::not_implemented);
    }
    {
        reverse_proxy_filter filter(ctx);
        auto request = make_request();
        request.set_header("Transfer-Encoding", "chunked");
        request.set_header("Content-Length", "4");
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        EXPECT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_request);
        EXPECT_EQ(response.body, "Invalid proxy request");
    }
    {
        reverse_proxy_filter filter(ctx);
        filter.direct_backend = [](http_request&, http_response& response) {
            response.status = http_status::accepted;
            response.body = "direct";
        };
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        EXPECT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::accepted);
        EXPECT_EQ(response.body, "direct");
    }
    {
        reverse_proxy_filter filter(ctx);
        filter.enable_async_backend = false;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        EXPECT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_gateway);
    }
    {
        reverse_proxy_filter filter(ctx);
        filter.set_backend_selector([](const http_request&) {
            proxy_backend backend;
            backend.scheme = "https";
            backend.host = "";
            backend.port = ports(443u);
            return backend;
        });
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        EXPECT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_gateway);
    }
    {
        reverse_proxy_filter filter(ctx);
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        EXPECT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_gateway);
    }
}

TEST(ReverseProxyAsyncTest, ProxiesStructuredResponseAndReusesConnection) {
    const string body(30000, 'x');
    const string raw = make_raw_response({"Content-Type: text/plain", "X-Skip: secret"}, body);
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.add_skip_response_header("X-Skip");
    {
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(response.body.size(), body.size());
        EXPECT_EQ(response.body, body);
        EXPECT_EQ(string(response.header("Content-Length")), to_string(body.size()));
        EXPECT_FALSE(response.has_header("X-Skip"));
        EXPECT_FALSE(response.close_after_send);
        const auto stats = filter.stats_collect();
        EXPECT_EQ(stats.async_requests, 1u);
        EXPECT_EQ(stats.async_connections, 1u);
        EXPECT_EQ(stats.pool_size, 1u);
    }
    {
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(response.body, body);
        const auto stats = filter.stats_collect();
        EXPECT_EQ(stats.async_requests, 2u);
        EXPECT_EQ(stats.async_connections, 1u);
        EXPECT_EQ(stats.pool_size, 1u);
    }
    filter.close_idle_connections();
    EXPECT_EQ(filter.stats_collect().pool_size, 0u);
    backend.stop();
}

TEST(ReverseProxyAsyncTest, HandlesChunkedInterimHeadAndCloseDelimitedResponses) {
    {
        const string raw = "HTTP/1.1 100 Continue\r\n\r\n"
                           "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nX-Skip: yes\r\n"
                           "Content-Type: text/plain\r\n\r\n"
                           "5;ext=1\r\nhello\r\n6\r\n world\r\n0\r\n\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        filter.add_skip_response_header("X-Skip");
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(response.body, "hello world");
        EXPECT_EQ(string(response.header("Content-Length")), "11");
        EXPECT_FALSE(response.has_header("X-Skip"));
        EXPECT_FALSE(response.close_after_send);
        filter.close_idle_connections();
        backend.stop();
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 10\r\n\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        request.method = http_method::HEAD();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_TRUE(response.body.empty());
        EXPECT_EQ(string(response.header("Content-Length")), "10");
        EXPECT_FALSE(response.close_after_send);
        filter.close_idle_connections();
        backend.stop();
    }
    {
        const string raw = "HTTP/1.1 204 No Content\r\nContent-Length: 0\r\n\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::no_content);
        EXPECT_FALSE(response.has_header("Content-Length"));
        EXPECT_FALSE(response.close_after_send);
        filter.close_idle_connections();
        backend.stop();
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: text/plain\r\n\r\nstream-body";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(response.body, "stream-body");
        EXPECT_EQ(string(response.header("Content-Length")), "11");
        EXPECT_TRUE(response.close_after_send);
        EXPECT_EQ(filter.stats_collect().pool_size, 0u);
        backend.stop();
    }
}

TEST(ReverseProxyAsyncTest, RawPassthroughSanitisesAndFlagsClose) {
    {
        const string raw = make_raw_response({"X-Keep: yes"}, "ok");
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        filter.raw_response_passthrough = true;
        filter.add_skip_response_header("X-Keep");
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_TRUE(response.raw_response.starts_with("HTTP/1.1 200 OK\r\n"));
        EXPECT_EQ(response.raw_response.find("X-Keep:"), string::npos);
        EXPECT_FALSE(response.close_after_send);
        EXPECT_EQ(filter.stats_collect().pool_size, 1u);
        filter.close_idle_connections();
        EXPECT_EQ(filter.stats_collect().pool_size, 0u);
        backend.stop();
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        filter.raw_response_passthrough = true;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_TRUE(response.raw_response.starts_with("HTTP/1.1 200 OK\r\n"));
        EXPECT_TRUE(response.raw_response.contains("Connection: close"));
        EXPECT_TRUE(response.close_after_send);
        EXPECT_EQ(filter.stats_collect().pool_size, 0u);
        backend.stop();
    }
}

TEST(ReverseProxyAsyncTest, ReportsMalformedResponsesAndOpensCircuit) {
    const string bad = "not a response\r\n\r\n";
    raw_http_backend backend(nullptr, [bad] { return bad; }, true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 1;
    filter.recovery_timeout = milliseconds(60000);
    {
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_EQ(response.body, "Upstream response failed");
        const auto stats = filter.stats_collect();
        EXPECT_EQ(stats.async_requests, 1u);
        EXPECT_GE(stats.async_errors, 1u);
        EXPECT_GE(stats.circuit_opens, 1u);
    }
    {
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        EXPECT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::service_unavailable);
        EXPECT_EQ(response.body, "Upstream circuit is open");
        EXPECT_GE(filter.stats_collect().circuit_open_rejections, 1u);
    }
    backend.stop();
}

TEST(ReverseProxyAsyncTest, EnforcesMaxResponseSize) {
    const string body(30000, 'y');
    const string raw = make_raw_response({"Content-Type: text/plain"}, body);
    raw_http_backend backend(nullptr, [raw] { return raw; }, true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.async_max_response_size = byte_size{128};
    auto request = make_request();
    http_response response;
    async_outcome outcome;
    run_async_filter(filter, request, response, ctx, outcome);
    ASSERT_TRUE(outcome.called);
    EXPECT_FALSE(outcome.continued);
    EXPECT_EQ(response.status, http_status::bad_gateway);
    EXPECT_EQ(response.body, "Upstream response failed");
    EXPECT_GE(filter.stats_collect().async_errors, 1u);
    backend.stop();
}

TEST(ReverseProxyAsyncTest, QueuesAndRejectsBeyondConcurrencyLimit) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 1;

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    ASSERT_TRUE(drive_reactor(ctx, [&latch] { return latch->arrived.load(memory_order_relaxed) >= 1; }));

    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    EXPECT_FALSE(second_outcome.called);

    http_request third_request = make_request();
    http_response third_response;
    async_outcome third_outcome;
    http_context third_context;
    filter.pre_filter_async(third_request, third_response, third_context, [&third_outcome](const bool should_continue) {
        third_outcome.called = true;
        third_outcome.continued = should_continue;
    });
    EXPECT_TRUE(third_outcome.called);
    EXPECT_FALSE(third_outcome.continued);
    EXPECT_EQ(third_response.status, http_status::service_unavailable);
    EXPECT_EQ(third_response.body, "Upstream concurrency limit reached");
    auto stats = filter.stats_collect();
    EXPECT_GE(stats.queue_rejections, 1u);
    EXPECT_GE(stats.pool_waits, 1u);

    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    ASSERT_TRUE(drive_reactor(
            ctx, [&first_outcome, &second_outcome] { return first_outcome.called && second_outcome.called; }));
    EXPECT_FALSE(first_outcome.continued);
    EXPECT_EQ(first_response.status, http_status::ok);
    EXPECT_FALSE(second_outcome.continued);
    EXPECT_EQ(second_response.status, http_status::ok);
    filter.close_idle_connections();
    backend.stop();
}

TEST(ReverseProxyAsyncTest, TimesOutStalledUpstream) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.receive_timeout = milliseconds(80);
    filter.connect_timeout = milliseconds(500);

    http_request request = make_request();
    http_response response;
    async_outcome outcome;
    http_context context;
    filter.pre_filter_async(request, response, context, [&outcome](const bool should_continue) {
        outcome.called = true;
        outcome.continued = should_continue;
    });
    ASSERT_TRUE(drive_reactor(ctx, [&latch] { return latch->arrived.load(memory_order_relaxed) >= 1; }));
    ASSERT_TRUE(drive_reactor(ctx, [&outcome] { return outcome.called; }));
    EXPECT_FALSE(outcome.continued);
    EXPECT_EQ(response.status, http_status::gateway_timeout);
    EXPECT_EQ(response.body, "Upstream request timed out");
    EXPECT_GE(filter.stats_collect().async_errors, 1u);

    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    backend.stop();
}

TEST(ReverseProxyAsyncTest, EvictsExpiredIdleConnections) {
    const string raw = make_raw_response({"Content-Type: text/plain"}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.idle_timeout = milliseconds(100);
    {
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(filter.stats_collect().pool_size, 1u);
    }
    this_thread::sleep_for_ms(150);
    {
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
        const auto stats = filter.stats_collect();
        EXPECT_EQ(stats.async_requests, 2u);
        EXPECT_EQ(stats.async_connections, 2u);
        EXPECT_GE(stats.idle_evictions, 1u);
        EXPECT_EQ(stats.pool_size, 1u);
    }
    this_thread::sleep_for_ms(150);
    const auto expired_stats = filter.stats_collect();
    EXPECT_EQ(expired_stats.pool_size, 0u);
    EXPECT_GE(expired_stats.idle_evictions, 2u);
    filter.close_idle_connections();
    backend.stop();
}

TEST(ReverseProxyAsyncTest, ReportsConnectionAndResolutionFailures) {
    ports dead_port{0u};
    {
        raw_http_backend probe;
        dead_port = probe.port();
    }
    {
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", dead_port, "http"});
        filter.failure_threshold = 0;
        filter.connect_timeout = milliseconds(1000);
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_EQ(response.body, "Upstream connection failed");
        EXPECT_GE(filter.stats_collect().async_errors, 1u);
    }
    {
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"bad host name", ports(80), "http"});
        filter.failure_threshold = 0;
        filter.connect_timeout = milliseconds(1000);
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_EQ(response.body, "Upstream connection failed");
        EXPECT_GE(filter.stats_collect().async_errors, 1u);
    }
}

TEST(ReverseProxyAsyncTest, ReportsRequestBuildFailureAsGatewayError) {
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", ports(1), "http"});
    filter.failure_threshold = 1;
    filter.set_header_rewrite([](flat_unordered_map<string, string>&) { throw exception("rewrite failed"); });

    auto request = make_request();
    http_response response;
    async_outcome outcome;
    run_async_filter(filter, request, response, ctx, outcome);
    ASSERT_TRUE(outcome.called);
    EXPECT_FALSE(outcome.continued);
    EXPECT_EQ(response.status, http_status::bad_gateway);
    EXPECT_EQ(response.body, "Upstream connection failed");
}

TEST(ReverseProxyAsyncTest, HandlesSplitHeadersAndRejectsOversizedHeaders) {
    {
        const string filler(20000, 'h');
        const string raw = make_raw_response({"X-Big: " + filler}, "ok");
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(response.body, "ok");
        EXPECT_EQ(string(response.header("X-Big")).size(), filler.size());
        filter.close_idle_connections();
        backend.stop();
    }
    {
        const string raw(70000, 'a');
        raw_http_backend backend(nullptr, [raw] { return raw; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_EQ(response.body, "Upstream response failed");
        EXPECT_GE(filter.stats_collect().async_errors, 1u);
        backend.stop();
    }
}

TEST(ReverseProxyAsyncTest, RejectsTruncatedBodyAndStreamsLargeChunkedBody) {
    {
        const string raw = "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nab";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_EQ(response.body, "Upstream response failed");
        EXPECT_GE(filter.stats_collect().async_errors, 1u);
        backend.stop();
    }
    {
        const string body(20000, 'z');
        const string raw = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n"
                           "Content-Type: text/plain\r\n\r\n4E20\r\n" +
                           body + "\r\n0\r\n\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(response.body, body);
        EXPECT_EQ(string(response.header("Content-Length")), to_string(body.size()));
        filter.close_idle_connections();
        backend.stop();
    }
}

TEST(ReverseProxyAsyncTest, HandlesUpgradeStatusAndClosesWithoutIdleRetention) {
    {
        const string raw = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                           "Connection: Upgrade\r\n\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::switching_protocols);
        EXPECT_TRUE(response.close_after_send);
        EXPECT_EQ(filter.stats_collect().pool_size, 0u);
        backend.stop();
    }
    {
        const string raw = make_raw_response({}, "ok");
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        filter.async_max_idle_connections = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(filter.stats_collect().pool_size, 0u);
        backend.stop();
    }
}

TEST(ReverseProxyAsyncTest, EvictsOldestIdleAsyncConnectionWhenPoolFull) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 2;
    filter.async_max_idle_connections = 1;

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    ASSERT_TRUE(drive_reactor(ctx, [&latch] { return latch->arrived.load(memory_order_relaxed) >= 2; }));
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    ASSERT_TRUE(drive_reactor(
            ctx, [&first_outcome, &second_outcome] { return first_outcome.called && second_outcome.called; }));
    EXPECT_EQ(first_response.status, http_status::ok);
    EXPECT_EQ(second_response.status, http_status::ok);
    const auto stats = filter.stats_collect();
    EXPECT_LE(stats.pool_size, 1u);
    EXPECT_GE(stats.idle_evictions, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST(ReverseProxyAsyncTest, AsyncIdleTimeoutZeroReusesConnection) {
    const string raw = make_raw_response({"Content-Type: text/plain"}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.idle_timeout = milliseconds(0);
    for (int i = 0; i < 2; ++i) {
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
    }
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.async_requests, 2u);
    EXPECT_EQ(stats.async_connections, 1u);
    EXPECT_EQ(stats.pool_size, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST(ReverseProxyAsyncTest, AsyncUnlimitedQueueWaitsInsteadOfRejecting) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 0;

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    ASSERT_TRUE(drive_reactor(ctx, [&latch] { return latch->arrived.load(memory_order_relaxed) >= 1; }));

    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    EXPECT_FALSE(second_outcome.called);
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    ASSERT_TRUE(drive_reactor(
            ctx, [&first_outcome, &second_outcome] { return first_outcome.called && second_outcome.called; }));
    EXPECT_EQ(first_response.status, http_status::ok);
    EXPECT_EQ(second_response.status, http_status::ok);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.queue_rejections, 0u);
    EXPECT_GE(stats.pool_waits, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST(ReverseProxyAsyncTest, AsyncConnectFailureHandsOffToQueuedWaiter) {
    ports dead_port{0u};
    {
        raw_http_backend probe;
        ASSERT_TRUE(probe.is_bound());
        dead_port = probe.port();
    }
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", dead_port, "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 1;
    filter.connect_timeout = milliseconds(1000);

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    EXPECT_FALSE(second_outcome.called);
    ASSERT_TRUE(drive_reactor(
            ctx, [&first_outcome, &second_outcome] { return first_outcome.called && second_outcome.called; }));
    EXPECT_EQ(first_response.status, http_status::bad_gateway);
    EXPECT_EQ(first_response.body, "Upstream connection failed");
    EXPECT_EQ(second_response.status, http_status::bad_gateway);
    EXPECT_EQ(second_response.body, "Upstream connection failed");
    EXPECT_GE(filter.stats_collect().async_errors, 2u);
}

TEST(ReverseProxyAsyncTest, AsyncFailedResponseHandsOffToQueuedWaiter) {
    const string bad = "not a response\r\n\r\n";
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch, [bad] { return bad; }, true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 1;
    filter.connect_timeout = milliseconds(1000);

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    ASSERT_TRUE(drive_reactor(ctx, [&latch] { return latch->arrived.load(memory_order_relaxed) >= 1; }));
    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    EXPECT_FALSE(second_outcome.called);
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    ASSERT_TRUE(drive_reactor(
            ctx, [&first_outcome, &second_outcome] { return first_outcome.called && second_outcome.called; }));
    EXPECT_EQ(first_response.status, http_status::bad_gateway);
    EXPECT_EQ(first_response.body, "Upstream response failed");
    EXPECT_EQ(second_response.status, http_status::bad_gateway);
    EXPECT_EQ(second_response.body, "Upstream response failed");
    EXPECT_GE(filter.stats_collect().async_errors, 2u);
    EXPECT_EQ(filter.stats_collect().pool_size, 0u);
    backend.stop();
}

TEST(ReverseProxyAsyncTest, AsyncMalformedChunkAndEmptyResponseFail) {
    {
        const string raw = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nZZ\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_EQ(response.body, "Upstream response failed");
        EXPECT_GE(filter.stats_collect().async_errors, 1u);
        backend.stop();
    }
    {
        const string empty;
        raw_http_backend backend(nullptr, [empty] { return empty; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_FALSE(outcome.continued);
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_EQ(response.body, "Upstream response failed");
        EXPECT_GE(filter.stats_collect().async_errors, 1u);
        backend.stop();
    }
}

TEST(ReverseProxyAsyncTest, AsyncNotModifiedAndEmptyCloseDelimitedResponses) {
    {
        const string raw = "HTTP/1.1 304 Not Modified\r\nETag: \"v1\"\r\n\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; });
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::not_modified);
        EXPECT_TRUE(response.body.empty());
        EXPECT_FALSE(response.has_header("Content-Length"));
        EXPECT_FALSE(response.close_after_send);
        filter.close_idle_connections();
        backend.stop();
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_TRUE(response.body.empty());
        EXPECT_EQ(string(response.header("Content-Length")), "0");
        EXPECT_TRUE(response.close_after_send);
        EXPECT_EQ(filter.stats_collect().pool_size, 0u);
        backend.stop();
    }
}

TEST(ReverseProxyAsyncTest, AsyncZeroReceiveTimeoutRejectsConnectionSetup) {
    const string raw = make_raw_response({}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.receive_timeout = milliseconds(0);
    auto request = make_request();
    http_response response;
    async_outcome outcome;
    run_async_filter(filter, request, response, ctx, outcome);
    ASSERT_TRUE(outcome.called);
    EXPECT_EQ(response.status, http_status::bad_gateway);
    EXPECT_EQ(response.body, "Upstream connection failed");
    const auto stats = filter.stats_collect();
    EXPECT_GE(stats.async_errors, 1u);
    EXPECT_EQ(stats.async_connections, 0u);
    filter.close_idle_connections();
    backend.stop();
}

TEST(ReverseProxyAsyncTest, AsyncRawPassthroughBypassedWhenTransformEnabled) {
    const string raw = make_raw_response({"Content-Type: text/html"}, "old");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.raw_response_passthrough = true;
    proxy_response_transform transform;
    transform.rewrite_body_urls = true;
    transform.rewrite_rules = {{"old", "new"}};
    filter.set_response_transform(transform);
    auto request = make_request();
    http_response response;
    async_outcome outcome;
    run_async_filter(filter, request, response, ctx, outcome);
    ASSERT_TRUE(outcome.called);
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.body, "new");
    EXPECT_TRUE(response.raw_response.empty());
    EXPECT_EQ(string(response.header("Content-Length")), "3");
    filter.close_idle_connections();
    backend.stop();
}

TEST(ReverseProxyAsyncTest, AsyncResetDuringCloseDelimitedAndTruncatedResponses) {
    {
        const string raw = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\npartial";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true, milliseconds(100), true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(response.body, "partial");
        EXPECT_EQ(string(response.header("Content-Length")), "7");
        EXPECT_TRUE(response.close_after_send);
        backend.stop();
    }
    {
        const string raw = "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nab";
        raw_http_backend backend(nullptr, [raw] { return raw; }, true, milliseconds(100), true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.failure_threshold = 0;
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::bad_gateway);
        EXPECT_EQ(response.body, "Upstream response failed");
        EXPECT_GE(filter.stats_collect().async_errors, 1u);
        backend.stop();
    }
}

TEST(ReverseProxyAsyncTest, AsyncPartialWritesLargeRequestBody) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;

    http_request request = make_request();
    request.method = http_method::POST();
    request.body = string(static_cast<size_t>(2) * 1024 * 1024, 'x');
    http_response response;
    async_outcome outcome;
    http_context context;
    filter.pre_filter_async(request, response, context, [&outcome](const bool should_continue) {
        outcome.called = true;
        outcome.continued = should_continue;
    });
    ASSERT_TRUE(drive_reactor(ctx, [&latch] { return latch->arrived.load(memory_order_relaxed) >= 1; }));
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    ASSERT_TRUE(drive_reactor(ctx, [&outcome] { return outcome.called; }));
    EXPECT_EQ(response.status, http_status::ok);
    filter.close_idle_connections();
    backend.stop();
}

TEST(ReverseProxyAsyncTest, AsyncWriteFailureAfterEarlyReset) {
    raw_http_backend backend(nullptr, [] { return string(); }, true, milliseconds(0), true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;

    http_request request = make_request();
    request.method = http_method::POST();
    request.body = string(static_cast<size_t>(8) * 1024 * 1024, 'x');
    http_response response;
    async_outcome outcome;
    run_async_filter(filter, request, response, ctx, outcome);
    ASSERT_TRUE(outcome.called);
    EXPECT_EQ(response.status, http_status::bad_gateway);
    EXPECT_EQ(response.body, "Upstream response failed");
    EXPECT_GE(filter.stats_collect().async_errors, 1u);
    backend.stop();
}

TEST(ReverseProxyAsyncTest, AsyncAcquireCompactsExpiredIdleEntries) {
    const string raw = make_raw_response({"Content-Type: text/plain"}, "ok");
    atomic<int> calls{0};
    raw_http_backend backend(nullptr, [&calls, raw] {
        if (calls.fetch_add(1, memory_order_relaxed) == 1) {
            this_thread::sleep_for_ms(300);
        }
        return raw;
    });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 2;
    filter.async_max_idle_connections = 2;
    filter.idle_timeout = milliseconds(900);

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    ASSERT_TRUE(drive_reactor(
            ctx, [&first_outcome, &second_outcome] { return first_outcome.called && second_outcome.called; }));
    this_thread::sleep_for_ms(750);
    http_request third_request = make_request();
    http_response third_response;
    async_outcome third_outcome;
    http_context third_context;
    filter.pre_filter_async(third_request, third_response, third_context, [&third_outcome](const bool should_continue) {
        third_outcome.called = true;
        third_outcome.continued = should_continue;
    });
    ASSERT_TRUE(drive_reactor(ctx, [&third_outcome] { return third_outcome.called; }));
    EXPECT_EQ(third_response.status, http_status::ok);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.async_connections, 2u);
    EXPECT_EQ(stats.pool_size, 1u);
    EXPECT_GE(stats.idle_evictions, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST(ReverseProxyAsyncTest, AsyncStatsCompactsExpiredIdleEntries) {
    const string raw = make_raw_response({"Content-Type: text/plain"}, "ok");
    atomic<int> calls{0};
    raw_http_backend backend(nullptr, [&calls, raw] {
        if (calls.fetch_add(1, memory_order_relaxed) == 1) {
            this_thread::sleep_for_ms(300);
        }
        return raw;
    });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 2;
    filter.async_max_idle_connections = 2;
    filter.idle_timeout = milliseconds(900);

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    ASSERT_TRUE(drive_reactor(
            ctx, [&first_outcome, &second_outcome] { return first_outcome.called && second_outcome.called; }));
    this_thread::sleep_for_ms(750);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.async_connections, 2u);
    EXPECT_EQ(stats.pool_size, 1u);
    EXPECT_GE(stats.idle_evictions, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, AsyncInterimResponseResolvesFinalResponse) {
    const string raw = "HTTP/1.1 100 Continue\r\n\r\n"
                       "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reverse_proxy_filter filter(ctx_);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    auto request = make_request();
    http_response response;
    async_outcome outcome;
    run_async_filter(filter, request, response, ctx_, outcome);
    ASSERT_TRUE(outcome.called);
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.body, "ok");
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, AsyncIdleTimeoutZeroBoundary) {
    const string raw = make_raw_response({"Content-Type: text/plain"}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reverse_proxy_filter filter(ctx_);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.idle_timeout = milliseconds(0);
    for (int i = 0; i < 2; ++i) {
        auto request = make_request();
        http_response response;
        async_outcome outcome;
        run_async_filter(filter, request, response, ctx_, outcome);
        ASSERT_TRUE(outcome.called);
        EXPECT_EQ(response.status, http_status::ok);
    }
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.async_requests, 2u);
    EXPECT_EQ(stats.async_connections, 1u);
    EXPECT_EQ(stats.pool_size, 1u);
    EXPECT_EQ(stats.idle_evictions, 0u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, AsyncMaxResponseSizeExactBoundary) {
    const string raw = make_raw_response({"Content-Type: text/plain"}, "ok");
    raw_http_backend backend(nullptr, [raw] { return raw; });
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reverse_proxy_filter filter(ctx_);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.async_max_response_size = byte_size{static_cast<uint64_t>(raw.size())};
    auto request = make_request();
    http_response response;
    async_outcome outcome;
    run_async_filter(filter, request, response, ctx_, outcome);
    ASSERT_TRUE(outcome.called);
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.body, "ok");
    EXPECT_EQ(filter.stats_collect().async_errors, 0u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, AsyncUnlimitedQueueBoundary) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reverse_proxy_filter filter(ctx_);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 0;

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    ASSERT_TRUE(drive_reactor(ctx_, [&latch] { return latch->arrived.load(memory_order_relaxed) >= 1; }));

    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    EXPECT_FALSE(second_outcome.called);
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    ASSERT_TRUE(drive_reactor(
            ctx_, [&first_outcome, &second_outcome] { return first_outcome.called && second_outcome.called; }));
    EXPECT_EQ(first_response.status, http_status::ok);
    EXPECT_EQ(second_response.status, http_status::ok);
    EXPECT_GE(filter.stats_collect().pool_waits, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, AsyncQueueRejectsAtLimitEquality) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reverse_proxy_filter filter(ctx_);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 1;

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    ASSERT_TRUE(drive_reactor(ctx_, [&latch] { return latch->arrived.load(memory_order_relaxed) >= 1; }));

    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    EXPECT_FALSE(second_outcome.called);

    http_request third_request = make_request();
    http_response third_response;
    async_outcome third_outcome;
    http_context third_context;
    filter.pre_filter_async(third_request, third_response, third_context, [&third_outcome](const bool should_continue) {
        third_outcome.called = true;
        third_outcome.continued = should_continue;
    });
    EXPECT_TRUE(third_outcome.called);
    EXPECT_FALSE(third_outcome.continued);
    EXPECT_EQ(third_response.status, http_status::service_unavailable);
    EXPECT_EQ(third_response.body, "Upstream concurrency limit reached");
    EXPECT_GE(filter.stats_collect().queue_rejections, 1u);

    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    ASSERT_TRUE(drive_reactor(ctx_, [&first_outcome, &second_outcome, &third_outcome] {
        return first_outcome.called && second_outcome.called && third_outcome.called;
    }));
    EXPECT_EQ(first_response.status, http_status::ok);
    EXPECT_EQ(second_response.status, http_status::ok);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, AsyncIdleLimitEvictionBoundary) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reverse_proxy_filter filter(ctx_);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 2;
    filter.async_max_idle_connections = 1;

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    ASSERT_TRUE(drive_reactor(ctx_, [&latch] { return latch->arrived.load(memory_order_relaxed) >= 2; }));
    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    ASSERT_TRUE(drive_reactor(
            ctx_, [&first_outcome, &second_outcome] { return first_outcome.called && second_outcome.called; }));
    EXPECT_EQ(first_response.status, http_status::ok);
    EXPECT_EQ(second_response.status, http_status::ok);
    const auto stats = filter.stats_collect();
    EXPECT_EQ(stats.async_connections, 2u);
    EXPECT_EQ(stats.pool_size, 1u);
    EXPECT_GE(stats.idle_evictions, 1u);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, AsyncQueuedWaiterTimesOut) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.failure_threshold = 0;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 4;
    filter.pool_wait_timeout = milliseconds(60);

    http_request first_request = make_request();
    http_response first_response;
    async_outcome first_outcome;
    http_context first_context;
    filter.pre_filter_async(first_request, first_response, first_context, [&first_outcome](const bool should_continue) {
        first_outcome.called = true;
        first_outcome.continued = should_continue;
    });
    ASSERT_TRUE(drive_reactor(ctx, [&latch] { return latch->arrived.load(memory_order_relaxed) >= 1; }));

    http_request second_request = make_request();
    http_response second_response;
    async_outcome second_outcome;
    http_context second_context;
    filter.pre_filter_async(second_request, second_response, second_context,
                            [&second_outcome](const bool should_continue) {
                                second_outcome.called = true;
                                second_outcome.continued = should_continue;
                            });
    ASSERT_TRUE(drive_reactor(ctx, [&second_outcome] { return second_outcome.called; }));
    EXPECT_FALSE(second_outcome.continued);
    EXPECT_EQ(second_response.status, http_status::gateway_timeout);

    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    ASSERT_TRUE(drive_reactor(ctx, [&first_outcome] { return first_outcome.called; }));
    EXPECT_EQ(first_response.status, http_status::ok);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, AsyncPreCancelledTokenReturnsRequestTimeout) {
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    http_request request = make_request();
    auto token = make_shared<proxy_cancel_token>();
    token->cancel();
    reverse_proxy_filter::attach_cancel_token(request, token);
    http_response response;
    async_outcome outcome;
    http_context context;
    filter.pre_filter_async(request, response, context, [&outcome](const bool should_continue) {
        outcome.called = true;
        outcome.continued = should_continue;
    });
    EXPECT_TRUE(outcome.called);
    EXPECT_FALSE(outcome.continued);
    EXPECT_EQ(response.status, http_status::request_timeout);
}

#endif

TEST_F(ProxyPoolTest, SyncPoolWaitTimesOut) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 4;
    filter.pool_wait_timeout = milliseconds(80);
    filter.failure_threshold = 0;

    http_status busy_status = http_status::internal_server_error;
    thread busy([&filter, &busy_status] { busy_status = proxy_get(filter, "/block"); });
    ASSERT_TRUE(wait_until_arrived(latch, 1));

    const auto started = steady_clock::now();
    const auto waited = proxy_get(filter, "/wait");
    const auto elapsed = steady_clock::now() - started;
    EXPECT_EQ(waited, http_status::service_unavailable);
    EXPECT_LT(elapsed, milliseconds(2000));
    EXPECT_GE(filter.stats_collect().queue_rejections, 1u);

    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    busy.join();
    EXPECT_EQ(busy_status, http_status::ok);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, DisabledBackendIsNotSelected) {
    const string raw = make_raw_response({}, "ok");
    raw_http_backend live(nullptr, [raw] { return raw; });
    ASSERT_TRUE(live.is_bound());
    live.start();
    ports dead_port{0u};
    {
        raw_http_backend probe;
        dead_port = probe.port();
    }
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", dead_port, "http", 1, false});
    filter.add_backend({"127.0.0.1", live.port(), "http", 1, true});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 0;
    filter.connect_timeout = milliseconds(200);
    filter.receive_timeout = milliseconds(200);
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(proxy_get(filter), http_status::ok);
    }
    filter.close_idle_connections();
    live.stop();
}

TEST_F(ReverseProxyFilterTest, ConnectPolicyAppliesToServer) {
    reactor ctx;
    http_server server(ports(0), ctx, 1);
    reverse_proxy_filter filter(ctx);
    filter.connect_targets = {"example.com:443"};
    filter.enable_connect_tunnel = true;
    filter.apply_connect_policy(server);
    EXPECT_TRUE(server.enable_connect);
    ASSERT_EQ(server.connect_allowlist.size(), 1u);
    EXPECT_EQ(server.connect_allowlist[0], "example.com:443");
}

TEST_F(ProxyPoolTest, SyncPoolWaitCancelledByToken) {
    auto latch = make_shared<request_latch>();
    raw_http_backend backend(latch);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.max_connections_per_backend = 1;
    filter.max_queue_per_backend = 4;
    filter.pool_wait_timeout = milliseconds(5000);
    filter.failure_threshold = 0;

    http_status busy_status = http_status::internal_server_error;
    thread busy([&filter, &busy_status] { busy_status = proxy_get(filter, "/block"); });
    ASSERT_TRUE(wait_until_arrived(latch, 1));

    http_request request = make_request();
    auto token = make_shared<proxy_cancel_token>();
    reverse_proxy_filter::attach_cancel_token(request, token);
    http_response response;
    thread waiter([&filter, &request, &response] { static_cast<void>(filter.pre_filter(request, response)); });
    this_thread::sleep_for_ms(60);
    const auto started = steady_clock::now();
    token->cancel();
    waiter.join();
    const auto elapsed = steady_clock::now() - started;
    EXPECT_EQ(response.status, http_status::request_timeout);
    EXPECT_LT(elapsed, milliseconds(1000));

    {
        unique_lock<mutex> lk(latch->mutex_);
        latch->released.store(true, memory_order_relaxed);
    }
    latch->cv_.notify_all();
    busy.join();
    EXPECT_EQ(busy_status, http_status::ok);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, ReaperClosesIdleConnectionWithoutTraffic) {
    raw_http_backend backend;
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", backend.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.idle_timeout = milliseconds(50);
    filter.failure_threshold = 0;
    ASSERT_EQ(proxy_get(filter), http_status::ok);
    ASSERT_GT(backend.active_connections(), 0);

    for (int attempt = 0; attempt < 500 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(10);
    }
    EXPECT_EQ(backend.active_connections(), 0);
    filter.close_idle_connections();
    backend.stop();
}

TEST_F(ProxyPoolTest, ThreadLocalClientClosedOnFilterDestruction) {
    raw_http_backend backend;
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    {
        reactor ctx;
        reverse_proxy_filter filter(ctx);
        filter.add_backend({"127.0.0.1", backend.port(), "http"});
        filter.enable_thread_local_clients = true;
        filter.max_connections_per_backend = 0;
        filter.idle_timeout = milliseconds(60000);
        filter.failure_threshold = 0;
        ASSERT_EQ(proxy_get(filter), http_status::ok);
        ASSERT_GT(backend.active_connections(), 0);
    }
    for (int attempt = 0; attempt < 500 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(10);
    }
    EXPECT_EQ(backend.active_connections(), 0);
    backend.stop();
}

TEST_F(ReverseProxyFilterTest, BackendSelectionUsesLoadBalancerHealth) {
    const string raw_a = make_raw_response({}, "A");
    const string raw_b = make_raw_response({}, "B");
    raw_http_backend first(nullptr, [raw_a] { return raw_a; });
    raw_http_backend second(nullptr, [raw_b] { return raw_b; });
    ASSERT_TRUE(first.is_bound());
    ASSERT_TRUE(second.is_bound());
    first.start();
    second.start();

    auto balancer = make_shared<load_balancer>();
    balancer->set_max_failures(1);
    balancer->add_backend({"127.0.0.1", first.port()});
    balancer->add_backend({"127.0.0.1", second.port()});
    auto unhealthy = balancer->acquire_backend();
    ASSERT_NE(unhealthy, nullptr);
    balancer->mark_failure(unhealthy);
    balancer->release_backend(unhealthy);

    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.add_backend({"127.0.0.1", first.port(), "http"});
    filter.add_backend({"127.0.0.1", second.port(), "http"});
    filter.enable_thread_local_clients = false;
    filter.failure_threshold = 0;
    filter.set_load_balancer(balancer);
    for (int i = 0; i < 4; ++i) {
        http_request request = make_request();
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(response.body, "B");
    }
    filter.close_idle_connections();
    first.stop();
    second.stop();
}

TEST_F(ReverseProxyFilterTest, ConnectWithBodyIsRejected) {
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.enable_connect_tunnel = true;
    filter.connect_targets = {"example.com:443"};
    http_request request;
    request.method = http_method::CONNECT();
    request.path = "example.com:443";
    request.body = "unexpected";
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(response.status, http_status::bad_request);
}

TEST_F(ReverseProxyFilterTest, ConnectAllowlistMatchesServerAuthoritySemantics) {
    reactor ctx;
    reverse_proxy_filter filter(ctx);
    filter.connect_targets = {"api.internal", "[::1]:443", "example.com:443", "host:bad", ""};
    EXPECT_TRUE(filter.is_connect_target_allowed("api.internal"));
    EXPECT_TRUE(filter.is_connect_target_allowed("API.INTERNAL:8443"));
    EXPECT_FALSE(filter.is_connect_target_allowed("api.internal.evil:8443"));
    EXPECT_TRUE(filter.is_connect_target_allowed("[::1]:443"));
    EXPECT_FALSE(filter.is_connect_target_allowed("[::1]:444"));
    EXPECT_FALSE(filter.is_connect_target_allowed("::1"));
    EXPECT_TRUE(filter.is_connect_target_allowed("example.com:443"));
    EXPECT_FALSE(filter.is_connect_target_allowed("example.com"));
    EXPECT_FALSE(filter.is_connect_target_allowed(""));
}
