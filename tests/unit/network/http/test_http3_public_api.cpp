#include <NeForce/core/file/file.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
#include <NeForce/network/http/http3/quic_udp_transport.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/http/http_metrics.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::read_text_file;
using neforce::test::resolve_test_certificate;

namespace {
    ports reserve_tcp_port() {
        tcp_acceptor probe;
        probe.open(ip_address::loopback());
        const auto endpoint = probe.local_endpoint();
        const ports port = endpoint.has_value() ? endpoint->port() : ports(0u);
        probe.close();
        return port;
    }
} // namespace


TEST(Http3PublicApiTest, HttpClientSelectsHttp3OverUdp) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    http_router router;
    router.get("/hello", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_content_type("text/plain");
        response.body = "h3-public-api";
    });

    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    shared_ptr<quic_udp_transport> server_transport;
    atomic<bool> stopping{false};
    thread server_thread([&] {
        server_transport = server.accept(milliseconds(5000));
        if (server_transport == nullptr) {
            return;
        }
        http3_server h3(*server_transport, router);
        h3.start();
        while (!stopping.load() && server_transport->connected()) {
            this_thread::sleep_for(milliseconds(10));
        }
    });
    this_thread::sleep_for(milliseconds(50));

    reactor ioc;
    http_client client(ioc);
    client.set_preference(http_client::protocol_preference::http3);
    client.set_verify_ssl(false);
    const string url = "https://127.0.0.1:" + to_string(server.port().value()) + "/hello";
    const auto response = client.get(url);

    EXPECT_EQ(static_cast<uint16_t>(response.status), 200U);
    EXPECT_EQ(response.body, "h3-public-api");
    EXPECT_EQ(response.header("content-type"), "text/plain");
    EXPECT_EQ(response.http_version_major, 3U);

    stopping = true;
    server_thread.join();
}

TEST(Http3PublicApiTest, HttpServerH3ListenerServesRequest) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    reactor ioc;
    http_server server(reserve_tcp_port(), ioc, 1);
    server.router().get("/h3", [](http_request& request, http_response& response) {
        request.session->set("message", string(request.parameter("message")));
        response.forward_path = "/redirect";
    });
    server.router().get("/redirect", [](http_request&, http_response& response) { response.redirect_url = "/result"; });
    server.router().get("/result", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = string(request.session->get("message"));
        response.trailers["x-result"] = "complete";
    });

    http_server::http3_server_config config;
    config.port = ports::undef;
    config.certificate_pem = read_text_file(cert);
    config.private_key_pem = read_text_file(key);
    ASSERT_TRUE(server.enable_http3(config));
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    ASSERT_TRUE(server.http3_running());
    const ports h3_port = server.http3_port();
    ASSERT_NE(h3_port, ports::undef);

    http_client client(ioc);
    client.set_preference(http_client::protocol_preference::http3);
    client.set_verify_ssl(false);
    const auto response =
            client.get("https://127.0.0.1:" + to_string(h3_port.value()) + "/h3?message=served-by-http3-listener");
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200U);
    EXPECT_EQ(response.http_version_major, 3U);
    EXPECT_EQ(response.redirect_count, 1);
    EXPECT_EQ(response.body, "served-by-http3-listener");
    const auto trailer = response.trailers.find("x-result");
    ASSERT_NE(trailer, response.trailers.end());
    ASSERT_EQ(trailer->second.size(), 1U);
    EXPECT_EQ(trailer->second.front(), "complete");
    EXPECT_TRUE(client.is_connected());
    client.close();
    EXPECT_FALSE(client.is_connected());
    server.stop();
}

TEST(Http3PublicApiTest, HttpServerH3ListenerAcceptsConcurrentConnectionsAfterReenable) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    reactor server_ioc;
    http_server server(ports(0u), server_ioc, 1);
    server.router().get("/parallel", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "parallel-h3";
    });

    http_server::http3_server_config config;
    config.certificate_pem = read_text_file(cert);
    config.private_key_pem = read_text_file(key);
    ASSERT_TRUE(server.enable_http3(config));
    ASSERT_TRUE(server.start());
    ASSERT_TRUE(server.enable_http3(config));
    ASSERT_TRUE(server.http3_running());
    const string url = "https://127.0.0.1:" + to_string(server.http3_port().value()) + "/parallel";

    reactor first_ioc;
    reactor second_ioc;
    http_client first(first_ioc);
    http_client second(second_ioc);
    first.set_preference(http_client::protocol_preference::http3);
    second.set_preference(http_client::protocol_preference::http3);
    first.set_verify_ssl(false);
    second.set_verify_ssl(false);
    http_client_response first_response;
    http_client_response second_response;
    thread first_worker([&] { first_response = first.get(url); });
    thread second_worker([&] { second_response = second.get(url); });
    first_worker.join();
    second_worker.join();

    EXPECT_EQ(static_cast<uint16_t>(first_response.status), 200U);
    EXPECT_EQ(first_response.body, "parallel-h3");
    EXPECT_EQ(first_response.http_version_major, 3U);
    EXPECT_EQ(static_cast<uint16_t>(second_response.status), 200U);
    EXPECT_EQ(second_response.body, "parallel-h3");
    EXPECT_EQ(second_response.http_version_major, 3U);
    first.close();
    second.close();
    server.stop();
}

TEST(Http3PublicApiTest, HttpServerStopsHttp3FromRequestCallbackThenRestarts) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    reactor server_ioc;
    http_server server(ports(0u), server_ioc, 1);
    atomic<bool> stopping{false};
    server.router().get("/stop", [&](http_request&, http_response& response) {
        server.stop();
        response.body = "completed-during-drain";
        stopping = true;
    });
    server.router().get("/ready", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ready";
    });

    http_server::http3_server_config config;
    config.certificate_pem = read_text_file(cert);
    config.private_key_pem = read_text_file(key);
    ASSERT_TRUE(server.enable_http3(config));
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http_client client(client_ioc);
    auto client_config = client.get_config();
    client_config.preferred = http_client::protocol_preference::http3;
    client_config.verify_ssl = false;
    client_config.fallback_to_http1 = false;
    client_config.receive_timeout = milliseconds(1500);
    client.set_config(client_config);
    const auto first_url = "https://127.0.0.1:" + to_string(server.http3_port().value());
    ASSERT_EQ(client.get(first_url + "/ready").body, "ready");
    const auto completed = client.get(first_url + "/stop");
    EXPECT_EQ(completed.http_version_major, 3u);
    EXPECT_EQ(completed.body, "completed-during-drain");
    for (size_t attempt = 0; attempt < 100 && !stopping.load(); ++attempt) {
        this_thread::sleep_for_ms(10);
    }
    EXPECT_TRUE(stopping.load());
    EXPECT_FALSE(server.http3_running());
    client.close();
    server.stop();
    EXPECT_FALSE(server.is_running());
    EXPECT_EQ(server.http3_port(), 0);

    ASSERT_TRUE(server.enable_http3(config));
    ASSERT_TRUE(server.start());
    const auto next_url = "https://127.0.0.1:" + to_string(server.http3_port().value());
    EXPECT_EQ(client.get(next_url + "/ready").body, "ready");
    client.close();
    server.stop();
}

TEST(Http3PublicApiTest, SequentialRequestsReuseOneQuicConnection) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    http_router router;
    int calls = 0;
    router.get("/seq", [&calls](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = to_string(++calls);
    });

    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    shared_ptr<quic_udp_transport> server_transport;
    atomic<bool> stopping{false};
    thread server_thread([&] {
        server_transport = server.accept(milliseconds(5000));
        if (server_transport == nullptr) {
            return;
        }
        http3_server h3(*server_transport, router);
        h3.start();
        while (!stopping.load() && server_transport->connected()) {
            this_thread::sleep_for_ms(10);
        }
    });
    this_thread::sleep_for_ms(50);

    reactor ioc;
    http_client client(ioc);
    client.set_preference(http_client::protocol_preference::http3);
    client.set_verify_ssl(false);
    const string url = "https://127.0.0.1:" + to_string(server.port().value()) + "/seq";
    for (int index = 1; index <= 16; ++index) {
        const auto response = client.get(url);
        ASSERT_EQ(static_cast<uint16_t>(response.status), 200U) << "request " << index;
        EXPECT_EQ(response.body, to_string(index));
    }

    stopping = true;
    server_thread.join();
}

TEST(Http3PublicApiTest, Http3SelectionFailsWithoutFallback) {
    reactor ioc;
    http_client client(ioc);
    auto config = client.get_config();
    config.preferred = http_client::protocol_preference::http3;
    config.fallback_to_http1 = false;
    config.connect_timeout = milliseconds(200);
    config.verify_ssl = false;
    client.set_config(config);

    const auto response = client.get("https://127.0.0.1:1/h3");
    EXPECT_EQ(static_cast<uint16_t>(response.status), 500U);
    EXPECT_EQ(response.status_message, "HTTP/3 connection failed");
}

TEST(Http3PublicApiTest, MetricsEndpointServesPrometheusText) {
    auto& metrics = http_metrics::instance();
    metrics.reset();
    metrics.increment("http_test_total", {}, 5);

    const ports port = reserve_tcp_port();
    reactor ioc;
    http_server server(port, ioc, 1);
    ASSERT_TRUE(server.enable_metrics_endpoint());
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    http_client client(ioc);
    const auto response = client.get("http://127.0.0.1:" + to_string(port.value()) + "/metrics");
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200U);
    EXPECT_NE(response.body.find("http_test_total"), string::npos);
    EXPECT_NE(response.header("content-type").find("text/plain"), string::npos);
    client.close();
    server.stop();
}

TEST(Http3PublicApiTest, HttpServerRejectsHttp3ConfigWithoutCertificate) {
    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    http_server::http3_server_config config;
    EXPECT_THROW(server.enable_http3(config), value_exception);
}

TEST(Http3PublicApiTest, HttpServerRequiresExplicitTrustForClientAuthentication) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    http_server::http3_server_config config;
    config.certificate_pem = read_text_file(cert);
    config.private_key_pem = read_text_file(key);
    config.verify_client = true;
    EXPECT_THROW(server.enable_http3(config), value_exception);
}

TEST(Http3PublicApiTest, MutualTlsAuthenticatesBeforeDispatchingAStream) {
    path cert;
    path key;
    ASSERT_TRUE(resolve_test_certificate(cert, key));
    auto trust = make_shared<x509_store>();
    ASSERT_TRUE(trust->load_file(cert));
    reactor server_ioc;
    http_server server(ports(0u), server_ioc, 1);
    atomic<int> calls{0};
    server.router().get("/authenticated", [&](http_request&, http_response& response) {
        ++calls;
        response.status = http_status::ok;
        response.body = string(128 * 1024, 'x');
        response.trailers["x-complete"] = "yes";
    });
    server.router().get("/same-origin", [](http_request&, http_response& response) {
        response.status = http_status::found;
        response.set_header("location", "/authenticated");
    });
    server.router().get("/cross-origin", [&](http_request&, http_response& response) {
        response.status = http_status::found;
        response.set_header("location",
                            "https://127.0.0.1:" + to_string(server.http3_port().value()) + "/authenticated");
    });
    http_server::http3_server_config server_config;
    server_config.certificate_pem = read_text_file(cert);
    server_config.private_key_pem = read_text_file(key);
    server_config.verify_client = true;
    server_config.client_trust_store = trust;
    ASSERT_TRUE(server.enable_http3(server_config));
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http_client::config config;
    config.preferred = http_client::protocol_preference::http3;
    config.fallback_to_http1 = false;
    config.http3_trust_store = trust;
    config.connect_timeout = milliseconds(1200);
    const auto target = "https://localhost:" + to_string(server.http3_port().value()) + "/authenticated";
    http_client anonymous(client_ioc, config);
    EXPECT_EQ(anonymous.get(target).status, http_status::internal_server_error);
    EXPECT_EQ(calls.load(), 0);

    config.http3_certificate_pem = server_config.certificate_pem;
    config.http3_private_key_pem = server_config.private_key_pem;
    http_client client(client_ioc, config);
    http_client_request request;
    request.method = http_method::GET();
    request.host = "localhost";
    request.port = ports(server.http3_port());
    request.scheme = "https";
    request.path = "/authenticated";
    size_t size = 0;
    size_t chunks = 0;
    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response& headers) {
        EXPECT_EQ(headers.http_version_major, 3u);
        EXPECT_EQ(headers.status, http_status::ok);
        EXPECT_TRUE(client.is_connected());
        EXPECT_THROW(static_cast<void>(client.get(target)), value_exception);
    };
    observer.on_data = [&](string_view data) {
        size += data.size();
        ++chunks;
        return true;
    };
    const auto result = client.request_stream(request, observer);
    EXPECT_EQ(result.status, http_status::ok) << result.status_message.data();
    EXPECT_EQ(size, 128u * 1024u);
    EXPECT_GT(chunks, 1u);
    EXPECT_TRUE(result.body.empty());
    EXPECT_TRUE(result.trailers.contains("x-complete"));
    EXPECT_EQ(calls.load(), 1);
    request.path = "/same-origin";
    size = 0;
    const auto followed = client.request_stream(request, observer);
    EXPECT_EQ(followed.status, http_status::ok) << followed.status_message.data();
    EXPECT_EQ(followed.redirect_count, 1);
    EXPECT_EQ(size, 128u * 1024u);

    request.path = "/cross-origin";
    http_stream_observer redirect_observer;
    redirect_observer.on_data = [](string_view) { return true; };
    const auto refused = client.request_stream(request, redirect_observer);
    EXPECT_EQ(refused.status, http_status::found);
    EXPECT_EQ(refused.redirect_count, 0);
    EXPECT_EQ(calls.load(), 2);
    EXPECT_EQ(client.get("https://localhost:" + to_string(server.http3_port().value()) + request.path).status,
              http_status::found);
    EXPECT_EQ(calls.load(), 2);

    request.path = "/authenticated";
    observer.on_data = [](string_view) { return false; };
    http_stream_handle handle;
    const auto cancelled = client.request_stream(request, observer, &handle);
    EXPECT_TRUE(handle.is_aborted());
    EXPECT_EQ(cancelled.stream_completion, http_stream_completion::cancelled);
    EXPECT_FALSE(cancelled.is_success());
    EXPECT_TRUE(client.is_connected());
    EXPECT_EQ(client.get(target).status, http_status::ok);
}

TEST(Http3PublicApiTest, StreamedUploadAndResponsePreserveBytesAndTrailers) {
    path cert;
    path key;
    ASSERT_TRUE(resolve_test_certificate(cert, key));
    reactor server_ioc;
    http_server server(ports(0u), server_ioc, 1);
    server.router().post("/stream", [](http_request& req, http_response& resp) {
        resp.status = http_status::ok;
        resp.trailers["x-complete"] = "yes";
        resp.stream_body = [body = move(req.body)](http_response::body_writer write) {
            const auto half = body.size() / 2;
            if (write(body.view().head(half))) {
                write(body.view().substr(half));
            }
        };
    });
    http_server::http3_server_config listener;
    listener.certificate_pem = read_text_file(cert);
    listener.private_key_pem = read_text_file(key);
    ASSERT_TRUE(server.enable_http3(listener));
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http_client::config config;
    config.preferred = http_client::protocol_preference::http3;
    config.verify_ssl = false;
    config.fallback_to_http1 = false;
    http_client client(client_ioc, config);
    http_client_request request;
    request.method = http_method::POST();
    request.host = "localhost";
    request.port = ports(server.http3_port());
    request.scheme = "https";
    request.path = "/stream";
    const string left(64 * 1024, 'l');
    const string right(64 * 1024, 'r');
    size_t invocations = 0;
    request.stream_body = [&](http_client_request::body_writer write) {
        ++invocations;
        if (write(left.view())) {
            write(right.view());
        }
    };
    http_stream_observer observer;
    string body;
    observer.on_data = [&](const string_view bytes) {
        body += bytes;
        return true;
    };
    const auto result = client.request_stream(request, observer);
    EXPECT_EQ(result.stream_completion, http_stream_completion::complete) << result.status_message.data();
    EXPECT_TRUE(result.is_success());
    ASSERT_TRUE(result.trailers.contains("x-complete"));
    EXPECT_EQ(result.trailers.at("x-complete").front(), "yes");
    EXPECT_EQ(body, left + right);
    EXPECT_EQ(invocations, 1u);

    auto unsupported = config;
    unsupported.preferred = http_client::protocol_preference::http2;
    http_client other(client_ioc, unsupported);
    EXPECT_THROW(static_cast<void>(other.request(request)), value_exception);
    EXPECT_THROW(static_cast<void>(other.request_stream(request, observer)), value_exception);
    EXPECT_EQ(invocations, 1u);
}
