#include <gtest/gtest.h>
#include <NeForce/network/http/multipart_parser.hpp>
#include <NeForce/network/http/proxy/reverse_proxy.hpp>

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

    string multipart_text_field(const string& boundary, const string& name, const string& value) {
        return "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + name + "\"\r\n\r\n" + value + "\r\n";
    }

    string make_multipart(const string& boundary, const vector<string>& parts) {
        string body;
        for (const auto& part: parts) {
            body += part;
        }
        body += "--" + boundary + "--\r\n";
        return body;
    }

    string to_string_of(const byte_vector& data) { return string(data.begin(), data.end()); }
} // namespace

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

TEST(MultipartStandards, ParsesBoundaryParameterCaseInsensitively) {
    const string content_type = "Multipart/Form-Data; BOUNDARY = \"--x--\"";
    const string body = make_multipart("--x--", {multipart_text_field("--x--", "a", "1")});

    multipart_parser parser;
    vector<multipart_parser::field> fields;
    multipart_error error = multipart_error::none;
    ASSERT_TRUE(parser.parse(content_type.view(), body.view(), fields, error));
    EXPECT_EQ(error, multipart_error::none);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].name, "a");
    EXPECT_EQ(to_string_of(fields[0].data), "1");
}

TEST(MultipartStandards, BoundaryIsOptionalQuoted) {
    multipart_parser parser;
    string boundary;
    multipart_error error = multipart_error::none;
    ASSERT_TRUE(
            multipart_parser::extract_boundary("multipart/form-data; charset=utf-8; boundary=ABCDEF", boundary, error));
    EXPECT_EQ(boundary, "ABCDEF");
    EXPECT_EQ(error, multipart_error::none);

    ASSERT_TRUE(multipart_parser::extract_boundary("multipart/form-data; boundary=\"a b\"", boundary, error));
    EXPECT_EQ(boundary, "a b");
}

TEST(MultipartStandards, RejectsMissingOrInvalidBoundary) {
    multipart_parser parser;
    vector<multipart_parser::field> fields;
    multipart_error error = multipart_error::none;

    EXPECT_FALSE(parser.parse("text/plain", "body", fields, error));
    EXPECT_EQ(error, multipart_error::missing_content_type);

    EXPECT_FALSE(parser.parse("multipart/form-data", "body", fields, error));
    EXPECT_EQ(error, multipart_error::missing_boundary);

    EXPECT_FALSE(parser.parse("multipart/form-data; boundary=\"\"", "body", fields, error));
    EXPECT_EQ(error, multipart_error::invalid_boundary);

    const string too_long = "multipart/form-data; boundary=" + string(71, 'b');
    EXPECT_FALSE(parser.parse(too_long.view(), "body", fields, error));
    EXPECT_EQ(error, multipart_error::invalid_boundary);

    const string at_limit = "multipart/form-data; boundary=" + string(70, 'b');
    const string widest_boundary = string(70, 'b');
    EXPECT_TRUE(multipart_parser::is_valid_boundary(widest_boundary.view()));
    EXPECT_TRUE(parser.parse(at_limit.view(), make_multipart(widest_boundary, {}).view(), fields, error));
    EXPECT_TRUE(multipart_parser::is_valid_boundary("a b"));
    EXPECT_FALSE(multipart_parser::is_valid_boundary("a b "));
    EXPECT_FALSE(multipart_parser::is_valid_boundary("a\"b"));
}

TEST(MultipartStandards, EscapedQuoteInFilenameIsUnescaped) {
    const string boundary = "----b";
    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"f\"; filename=\"re\\\"port.txt\"\r\n\r\n"
                        "data\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].filename, "re\"port.txt");
}

TEST(MultipartStandards, BoundaryProtectsFilenameStar) {
    const string boundary = "----b";
    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"f\"; filename*=UTF-8''%E4%B8%AD%20x.txt\r\n\r\n"
                        "data\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].filename, "\xE4\xB8\xAD x.txt");
    EXPECT_TRUE(fields[0].is_file());
}

TEST(MultipartStandards, NormalisesFileNameToBasename) {
    EXPECT_EQ(multipart_parser::normalize_filename("../../etc/passwd"), "passwd");
    EXPECT_EQ(multipart_parser::normalize_filename("..%2F..%2Fetc%2Fpasswd"), "passwd");
    EXPECT_EQ(multipart_parser::normalize_filename("C:\\temp\\evil.txt"), "evil.txt");
    EXPECT_EQ(multipart_parser::normalize_filename("/absolute/path/name.bin"), "name.bin");
    EXPECT_EQ(multipart_parser::normalize_filename("report%20final.txt"), "report%20final.txt");
    EXPECT_EQ(multipart_parser::normalize_filename("bad%2Gname.txt"), "bad%2Gname.txt");
    EXPECT_EQ(multipart_parser::normalize_filename(".."), "");
    EXPECT_EQ(multipart_parser::normalize_filename("."), "");
    EXPECT_EQ(multipart_parser::normalize_filename("dir/"), "");
}

TEST(MultipartStandards, OnlyLineStartDelimitersTerminateParts) {
    const string boundary = "----b";
    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\n"
                        "line1\r\n--" +
                        boundary + " inside\r\nline3\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(to_string_of(fields[0].data), "line1\r\n--" + boundary + " inside\r\nline3");
}

TEST(MultipartStandards, BoundaryPrefixDoesNotMatchLongerLine) {
    const string boundary = "bc";
    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\n"
                        "v\r\n--bcx\r\nstill part\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(to_string_of(fields[0].data), "v\r\n--bcx\r\nstill part");
}

TEST(MultipartStandards, AcceptsTransportPadding) {
    const string boundary = "----b";
    const string body = "--" + boundary +
                        " \t\r\n"
                        "Content-Disposition: form-data; name=\"a\"\r\n\r\n"
                        "v\r\n--" +
                        boundary + "-- \r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(body.view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(to_string_of(fields[0].data), "v");
}

TEST(MultipartStandards, MissingNameIsAnExplicitError) {
    const string boundary = "----b";
    const string part = "--" + boundary + "\r\nContent-Disposition: form-data\r\n\r\nv\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    vector<multipart_parser::field> fields;
    const bool ok = parser.parse(("multipart/form-data; boundary=" + boundary).view(),
                                 make_multipart(boundary, {part}).view(), fields, error);
    EXPECT_FALSE(ok);
    EXPECT_EQ(error, multipart_error::missing_name);
    EXPECT_TRUE(fields.empty());
}

TEST(MultipartStandards, MissingDispositionIsAnExplicitError) {
    const string boundary = "----b";
    const string part = "--" + boundary + "\r\nContent-Type: text/plain\r\n\r\nv\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    EXPECT_EQ(error, multipart_error::missing_disposition);
    EXPECT_TRUE(fields.empty());
}

TEST(MultipartStandards, ReportsMissingClosingDelimiter) {
    const string boundary = "----b";
    const string body = "--" + boundary + "\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nv\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(body.view(), boundary.view(), error);
    EXPECT_EQ(error, multipart_error::malformed_body);
    EXPECT_TRUE(fields.empty());
}

TEST(MultipartStandards, EnforcesPartCountLimit) {
    const string boundary = "----b";
    multipart_parser parser;
    parser.max_fields = 1;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {multipart_text_field(boundary, "a", "1"),
                                                               multipart_text_field(boundary, "b", "2")})
                                             .view(),
                                     boundary.view(), error);
    EXPECT_EQ(error, multipart_error::too_many_parts);
    EXPECT_EQ(fields.size(), 1u);
}

TEST(MultipartStandards, EnforcesPartSizeLimit) {
    const string boundary = "----b";
    multipart_parser parser;
    parser.max_field_size = byte_size{4};
    multipart_error error = multipart_error::none;
    const auto fields =
            parser.parse(make_multipart(boundary, {multipart_text_field(boundary, "a", "0123456789")}).view(),
                         boundary.view(), error);
    EXPECT_EQ(error, multipart_error::part_too_large);
    EXPECT_TRUE(fields.empty());
}

TEST(MultipartStandards, EnforcesTotalSizeLimit) {
    const string boundary = "----b";
    multipart_parser parser;
    parser.max_total_size = byte_size{8};
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {multipart_text_field(boundary, "a", "123456"),
                                                               multipart_text_field(boundary, "b", "123456")})
                                             .view(),
                                     boundary.view(), error);
    EXPECT_EQ(error, multipart_error::total_too_large);
    ASSERT_EQ(fields.size(), 1u);
}

TEST(MultipartStandards, EnforcesHeaderSizeLimit) {
    const string boundary = "----b";
    multipart_parser parser;
    parser.max_header_size = byte_size{16};
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {multipart_text_field(boundary, "a", "1")}).view(),
                                     boundary.view(), error);
    EXPECT_EQ(error, multipart_error::headers_too_large);
    EXPECT_TRUE(fields.empty());
}

TEST(MultipartStandards, KeepsBinaryPayloadIntact) {
    const string boundary = "----b";
    string payload;
    payload += 'A';
    payload += '\0';
    payload += '\xFF';
    payload += '\r';
    payload += '\n';
    payload += '-';
    payload += '-';
    payload += 'B';

    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"blob\"; filename=\"b.bin\"\r\n"
                        "Content-Type: application/octet-stream\r\n\r\n" +
                        payload + "\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].filename, "b.bin");
    EXPECT_EQ(fields[0].content_type, "application/octet-stream");
    ASSERT_EQ(fields[0].data.size(), payload.size());
    const string decoded = to_string_of(fields[0].data);
    EXPECT_EQ(decoded, payload);
    EXPECT_EQ(decoded.find('\0'), 1u);
}

TEST(MultipartStandards, IgnoresContentTransferEncoding) {
    const string boundary = "----b";
    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"a\"\r\n"
                        "Content-Transfer-Encoding: base64\r\n\r\n" +
                        "aGVsbG8=\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(to_string_of(fields[0].data), "aGVsbG8=");
}

TEST(MultipartStandards, KeepsCharsetFieldAsOrdinaryField) {
    const string boundary = "----b";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields =
            parser.parse(make_multipart(boundary, {multipart_text_field(boundary, "_charset_", "UTF-8")}).view(),
                         boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].name, "_charset_");
    EXPECT_EQ(to_string_of(fields[0].data), "UTF-8");
}

TEST(MultipartStandards, EmptyBodyAndEmptyBoundaryAreHandledExplicitly) {
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    EXPECT_TRUE(parser.parse("", "b", error).empty());
    EXPECT_EQ(error, multipart_error::malformed_body);

    EXPECT_TRUE(parser.parse("data", "", error).empty());
    EXPECT_EQ(error, multipart_error::invalid_boundary);
}
