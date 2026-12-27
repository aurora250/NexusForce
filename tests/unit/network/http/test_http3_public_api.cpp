#include <NeForce/core/file/file.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/thread/scope_thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
#include <NeForce/network/http/http3/quic_udp_transport.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/http/http_metrics.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/http_session.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <helper/http_helpers.hpp>
#include <helper/valgrind.hpp>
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

    void relax_http_client(http_client& client) {
        if (!neforce::test::running_on_valgrind()) {
            return;
        }
        auto config = client.get_config();
        config.connect_timeout = milliseconds(60000);
        config.send_timeout = milliseconds(60000);
        config.receive_timeout = milliseconds(60000);
        client.set_config(config);
    }

    void relax_http3_server(http_server::http3_server_config& config) {
        config.accept_timeout = neforce::test::slow_timeout(config.accept_timeout);
    }

    struct stopping_thread_guard {
        atomic<bool>& stop;
        thread& worker;

        void join() {
            stop.store(true);
            if (worker.joinable()) {
                worker.join();
            }
        }

        ~stopping_thread_guard() { join(); }
    };


    struct untranslated_error {};

    http3_request_head make_h3_head(const string& path, const string& method = "GET") {
        http3_request_head head;
        head.method = method;
        head.scheme = "https";
        head.authority = "example.com";
        head.path = path;
        return head;
    }

    http_client_request make_h3_request(const string& path, const string& method = "GET") {
        http_client_request request;
        request.method = http_method(method);
        request.scheme = "https";
        request.host = "example.com";
        request.path = path;
        return request;
    }

    byte_vector encode_h3_request(const uint64_t stream_id, const http3_request_head& head, const string& body = {},
                                  const vector<qpack_field>& trailers = {}) {
        http3_session encoder;
        auto encoded = encoder.encode_request(stream_id, head, body.view());
        auto output = move(encoded.stream_data);
        if (!trailers.empty()) {
            http3_message_codec codec;
            const auto section = codec.encoder().encode(trailers, stream_id);
            const auto frame = http3_frame_codec::encode(
                    http3_frame_type::headers, string_view(reinterpret_cast<const char*>(section.field_section.data()),
                                                           section.field_section.size()));
            output.insert(output.end(), frame.begin(), frame.end());
        }
        return output;
    }

    template <typename Predicate>
    bool wait_for(const Predicate& predicate) {
        for (int attempt = 0; attempt < 500; ++attempt) {
            if (predicate()) {
                return true;
            }
            this_thread::sleep_for_ms(2);
        }
        return predicate();
    }

    struct error_recorder {
        atomic<int> count{0};
        mutable mutex mutex_;
        vector<string> messages;

        void record(const string& message) {
            lock<mutex> guard(mutex_);
            messages.push_back(message);
            ++count;
        }

        bool contains(const string& fragment) const {
            lock<mutex> guard(mutex_);
            for (const auto& message: messages) {
                if (message.find(fragment) != string::npos) {
                    return true;
                }
            }
            return false;
        }
    };

    struct recorded_http3_send {
        uint64_t stream_id = 0;
        bool unidirectional = false;
        byte_vector data;
        bool fin = false;
    };

    class scripted_http3_transport final : public http3_transport {
    public:
        bool connected() const noexcept override { return connected_.load(); }

        void set_receive_handler(receive_handler handler) override {
            lock<mutex> guard(mutex_);
            if (throw_on_receive_handler) {
                throw_on_receive_handler = false;
                NEFORCE_THROW_EXCEPTION(value_exception("receive handler registration failed"));
            }
            receive_handler_ = move(handler);
        }

        void set_stream_error_handler(stream_error_handler handler) override {
            lock<mutex> guard(mutex_);
            if (throw_on_stream_error_handler) {
                throw_on_stream_error_handler = false;
                NEFORCE_THROW_EXCEPTION(value_exception("stream error handler registration failed"));
            }
            error_handler_ = move(handler);
        }

        uint64_t open_bidirectional() override {
            lock<mutex> guard(mutex_);
            if (!connected_.load() || fail_open_bidirectional) {
                return numeric_traits<uint64_t>::max();
            }
            const uint64_t id = next_bidirectional;
            next_bidirectional += 4;
            return id;
        }

        uint64_t open_unidirectional() override {
            lock<mutex> guard(mutex_);
            if (!connected_.load() || fail_open_unidirectional) {
                return numeric_traits<uint64_t>::max();
            }
            const uint64_t id = next_unidirectional;
            next_unidirectional += 4;
            return id;
        }

        http3_send_result send_stream(const uint64_t stream_id, const bool unidirectional, const byte_t* data,
                                      const size_t len, const bool fin) override {
            lock<mutex> guard(mutex_);
            ++send_calls_;
            if (!connected_.load()) {
                return http3_send_result::failed;
            }
            http3_send_result result = default_send_result;
            if (send_index < send_results.size()) {
                result = send_results[send_index++];
            }
            if (result != http3_send_result::accepted) {
                return result;
            }
            recorded_http3_send message;
            message.stream_id = stream_id;
            message.unidirectional = unidirectional;
            message.fin = fin;
            if (data != nullptr && len != 0) {
                message.data.assign(data, data + len);
            }
            sent_.push_back(move(message));
            if (disconnect_after_send && stream_id == disconnect_stream) {
                ++disconnect_sends;
                if (disconnect_sends >= disconnect_after_sends) {
                    connected_ = false;
                }
            }
            return result;
        }

        void cancel_stream(const uint64_t stream_id, const http3_error error) override {
            if (throw_on_cancel) {
                NEFORCE_THROW_EXCEPTION(value_exception("stream cancellation failed"));
            }
            lock<mutex> guard(mutex_);
            cancelled_.push_back({stream_id, error});
        }

        void close_connection(const http3_error error) override {
            lock<mutex> guard(mutex_);
            connected_ = false;
            closes_.push_back(error);
        }

        void disconnect() {
            lock<mutex> guard(mutex_);
            connected_ = false;
        }

        void deliver(const uint64_t stream_id, const bool unidirectional, const byte_t* data, const size_t len,
                     const bool fin) {
            receive_handler handler;
            {
                lock<mutex> guard(mutex_);
                handler = receive_handler_;
            }
            if (handler) {
                handler(stream_id, unidirectional, data, len, fin);
            }
        }

        void deliver_stream_error(const uint64_t stream_id, const http3_error error) {
            stream_error_handler handler;
            {
                lock<mutex> guard(mutex_);
                handler = error_handler_;
            }
            if (handler) {
                handler(stream_id, static_cast<uint64_t>(error));
            }
        }

        size_t sent_count(const uint64_t stream_id) const {
            lock<mutex> guard(mutex_);
            size_t count = 0;
            for (const auto& message: sent_) {
                if (message.stream_id == stream_id) {
                    ++count;
                }
            }
            return count;
        }

        vector<recorded_http3_send> sends_for(const uint64_t stream_id) const {
            lock<mutex> guard(mutex_);
            vector<recorded_http3_send> result;
            for (const auto& message: sent_) {
                if (message.stream_id == stream_id) {
                    result.push_back(message);
                }
            }
            return result;
        }

        byte_vector sent_bytes(const uint64_t stream_id) const {
            lock<mutex> guard(mutex_);
            byte_vector result;
            for (const auto& message: sent_) {
                if (message.stream_id == stream_id) {
                    result.insert(result.end(), message.data.begin(), message.data.end());
                }
            }
            return result;
        }

        bool has_cancel(const uint64_t stream_id, const http3_error error) const {
            lock<mutex> guard(mutex_);
            for (const auto& entry: cancelled_) {
                if (entry.first == stream_id && entry.second == error) {
                    return true;
                }
            }
            return false;
        }

        bool has_close(const http3_error error) const {
            lock<mutex> guard(mutex_);
            for (const auto& entry: closes_) {
                if (entry == error) {
                    return true;
                }
            }
            return false;
        }

        size_t send_calls() const {
            lock<mutex> guard(mutex_);
            return send_calls_;
        }

        size_t cancel_count() const {
            lock<mutex> guard(mutex_);
            return cancelled_.size();
        }

        size_t close_count() const {
            lock<mutex> guard(mutex_);
            return closes_.size();
        }

        bool fail_open_bidirectional{false};
        bool fail_open_unidirectional{false};
        bool throw_on_receive_handler{false};
        bool throw_on_stream_error_handler{false};
        bool throw_on_cancel{false};
        uint64_t next_bidirectional{0};
        uint64_t next_unidirectional{3};
        vector<http3_send_result> send_results;
        http3_send_result default_send_result{http3_send_result::accepted};
        bool disconnect_after_send{false};
        uint64_t disconnect_stream{0};
        size_t disconnect_after_sends{1};

    private:
        mutable mutex mutex_;
        atomic<bool> connected_{true};
        receive_handler receive_handler_;
        stream_error_handler error_handler_;
        vector<recorded_http3_send> sent_;
        vector<pair<uint64_t, http3_error>> cancelled_;
        vector<http3_error> closes_;
        size_t send_index{0};
        size_t send_calls_{0};
        size_t disconnect_sends{0};
    };

    http3_request_head decode_response_head(const scripted_http3_transport& transport, const uint64_t stream_id) {
        const byte_vector bytes = transport.sent_bytes(stream_id);
        http3_stream_assembler assembler;
        assembler.feed(bytes.data(), bytes.size());
        http3_frame frame;
        http3_error error = http3_error::no_error;
        http3_request_head head;
        while (assembler.next(frame, error)) {
            if (frame.type != http3_frame_type::headers) {
                continue;
            }
            http3_message_codec codec;
            const auto section = string_view(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
            EXPECT_TRUE(codec.decode_response_head(stream_id, section, head, error));
            break;
        }
        return head;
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
    stopping_thread_guard server_thread_guard{stopping, server_thread};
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
    relax_http3_server(config);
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
    relax_http_client(client);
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
    relax_http3_server(config);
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
    relax_http_client(first);
    relax_http_client(second);
    http_client_response first_response;
    http_client_response second_response;
    scope_thread first_worker([&] { first_response = first.get(url); });
    scope_thread second_worker([&] { second_response = second.get(url); });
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
    relax_http3_server(config);
    ASSERT_TRUE(server.enable_http3(config));
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http_client client(client_ioc);
    auto client_config = client.get_config();
    client_config.preferred = http_client::protocol_preference::http3;
    client_config.verify_ssl = false;
    client_config.fallback_to_http1 = false;
    client_config.receive_timeout = neforce::test::slow_timeout(milliseconds(1500));
    client.set_config(client_config);
    relax_http_client(client);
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
    stopping_thread_guard server_thread_guard{stopping, server_thread};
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
    relax_http3_server(server_config);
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
    relax_http_client(anonymous);
    EXPECT_EQ(anonymous.get(target).status, http_status::internal_server_error);
    EXPECT_EQ(calls.load(), 0);

    config.http3_certificate_pem = server_config.certificate_pem;
    config.http3_private_key_pem = server_config.private_key_pem;
    http_client client(client_ioc, config);
    relax_http_client(client);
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
    relax_http3_server(listener);
    ASSERT_TRUE(server.enable_http3(listener));
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http_client::config config;
    config.preferred = http_client::protocol_preference::http3;
    config.verify_ssl = false;
    config.fallback_to_http1 = false;
    http_client client(client_ioc, config);
    relax_http_client(client);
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

TEST(Http3ServerBranchTest, RejectsInvalidSchedulingLimits) {
    http_router router;
    {
        scripted_http3_transport transport;
        http3_server_options options;
        options.response_workers = 0;
        EXPECT_THROW(http3_server(transport, router, options), value_exception);
    }
    {
        scripted_http3_transport transport;
        http3_server_options options;
        options.max_pending_requests = 0;
        EXPECT_THROW(http3_server(transport, router, options), value_exception);
    }
    {
        scripted_http3_transport transport;
        http3_server_options options;
        options.max_pending_bytes = byte_size(0);
        EXPECT_THROW(http3_server(transport, router, options), value_exception);
    }
}

TEST(Http3ServerBranchTest, LifecycleAndGracefulDrain) {
    scripted_http3_transport transport;
    http_router router;
    http3_server server(transport, router);
    EXPECT_FALSE(server.started());
    EXPECT_EQ(server.control_stream(), 0u);
    EXPECT_FALSE(server.start_graceful_shutdown());
    EXPECT_FALSE(server.drain(milliseconds(10)));
    server.stop();
    EXPECT_FALSE(server.started());

    server.start();
    EXPECT_TRUE(server.started());
    const uint64_t control = server.control_stream();
    EXPECT_EQ(control, 3u);
    EXPECT_EQ(transport.sent_count(control), 1u);
    EXPECT_EQ(transport.send_calls(), 1u);
    server.start();
    EXPECT_EQ(server.control_stream(), control);
    EXPECT_EQ(transport.send_calls(), 1u);

    EXPECT_TRUE(server.start_graceful_shutdown());
    EXPECT_EQ(transport.sent_count(control), 2u);
    EXPECT_TRUE(server.start_graceful_shutdown());
    EXPECT_EQ(transport.sent_count(control), 2u);
    EXPECT_TRUE(server.drain(milliseconds(1000)));
    server.stop();
    EXPECT_FALSE(server.started());
    server.stop();
    EXPECT_FALSE(server.started());

    server.start();
    EXPECT_TRUE(server.started());
    EXPECT_EQ(server.control_stream(), 7u);
    EXPECT_EQ(transport.sent_count(7u), 1u);
    server.stop();
}

TEST(Http3ServerBranchTest, StartFailureModes) {
    http_router router;
    {
        scripted_http3_transport transport;
        transport.fail_open_unidirectional = true;
        http3_server server(transport, router);
        EXPECT_THROW(server.start(), http_exception);
        EXPECT_FALSE(server.started());
        EXPECT_EQ(server.control_stream(), numeric_traits<uint64_t>::max());
        EXPECT_EQ(transport.send_calls(), 0u);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        transport.send_results = {http3_send_result::failed};
        http3_server server(transport, router);
        EXPECT_THROW(server.start(), http_exception);
        EXPECT_FALSE(server.started());
        server.stop();
    }
    {
        scripted_http3_transport transport;
        transport.throw_on_receive_handler = true;
        http3_server server(transport, router);
        EXPECT_THROW(server.start(), value_exception);
        EXPECT_FALSE(server.started());
        EXPECT_EQ(transport.send_calls(), 1u);
        EXPECT_EQ(transport.close_count(), 0u);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        transport.throw_on_stream_error_handler = true;
        http3_server server(transport, router);
        EXPECT_THROW(server.start(), value_exception);
        EXPECT_FALSE(server.started());
        server.stop();
    }
}

TEST(Http3ServerBranchTest, RetriesGracefulShutdownGoaway) {
    scripted_http3_transport transport;
    transport.send_results = {http3_send_result::accepted, http3_send_result::would_block};
    http_router router;
    http3_server server(transport, router);
    server.start();
    const uint64_t control = server.control_stream();
    EXPECT_FALSE(server.start_graceful_shutdown());
    EXPECT_EQ(transport.sent_count(control), 1u);
    EXPECT_TRUE(server.start_graceful_shutdown());
    EXPECT_EQ(transport.sent_count(control), 2u);
    const size_t calls = transport.send_calls();
    EXPECT_TRUE(server.start_graceful_shutdown());
    EXPECT_EQ(transport.send_calls(), calls);
    server.stop();
}

TEST(Http3ServerBranchTest, RejectsRequestsBeyondSchedulingLimits) {
    {
        scripted_http3_transport transport;
        http_router router;
        atomic<bool> entered{false};
        atomic<bool> release{false};
        atomic<bool> done{false};
        router.get("/block", [&](http_request&, http_response& response) {
            entered = true;
            while (!release.load()) {
                this_thread::sleep_for_ms(1);
            }
            response.status = http_status::ok;
            response.body = "done";
            done = true;
        });
        http3_server_options options;
        options.response_workers = 1;
        options.max_pending_requests = 1;
        http3_server server(transport, router, options);
        server.start();
        const auto head = make_h3_head("/block");
        const auto first = encode_h3_request(0, head);
        transport.deliver(0, false, first.data(), first.size(), true);
        EXPECT_TRUE(wait_for([&] { return entered.load(); }));
        const auto second = encode_h3_request(4, head);
        transport.deliver(4, false, second.data(), second.size(), true);
        EXPECT_TRUE(transport.has_cancel(4, http3_error::request_rejected));
        EXPECT_EQ(transport.cancel_count(), 1u);
        release = true;
        ASSERT_TRUE(wait_for([&] { return done.load(); }));
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        atomic<bool> entered{false};
        atomic<bool> release{false};
        atomic<bool> done{false};
        router.get("/block", [&](http_request&, http_response& response) {
            entered = true;
            while (!release.load()) {
                this_thread::sleep_for_ms(1);
            }
            response.status = http_status::ok;
            response.body = "done";
            done = true;
        });
        http3_server_options options;
        options.response_workers = 1;
        options.max_pending_requests = 4;
        options.max_pending_bytes = byte_size(64);
        http3_server server(transport, router, options);
        server.start();
        const auto head = make_h3_head("/block");
        const auto first = encode_h3_request(0, head);
        transport.deliver(0, false, first.data(), first.size(), true);
        EXPECT_TRUE(wait_for([&] { return entered.load(); }));
        const auto second = encode_h3_request(4, head, string(40, 'x'));
        transport.deliver(4, false, second.data(), second.size(), true);
        EXPECT_TRUE(transport.has_cancel(4, http3_error::request_rejected));
        EXPECT_EQ(transport.cancel_count(), 1u);
        release = true;
        ASSERT_TRUE(wait_for([&] { return done.load(); }));
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        http3_server server(transport, router);
        server.start();
        ASSERT_TRUE(server.start_graceful_shutdown());
        const auto head = make_h3_head("/graceful");
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        EXPECT_TRUE(transport.has_cancel(0, http3_error::request_rejected));
        EXPECT_EQ(transport.cancel_count(), 1u);
        server.stop();
    }
}

TEST(Http3ServerBranchTest, ClassifiesStreamFailures) {
    {
        scripted_http3_transport transport;
        http_router router;
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        http3_request_head head;
        head.method = "GET";
        head.scheme = "https";
        head.authority = "example.com";
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        EXPECT_TRUE(transport.has_cancel(0, http3_error::message_error));
        EXPECT_EQ(errors.count.load(), 1);
        EXPECT_TRUE(errors.contains("HTTP/3 stream error"));
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        http3_server server(transport, router);
        server.start();
        transport.deliver(0, false, nullptr, 0, true);
        EXPECT_TRUE(transport.has_cancel(0, http3_error::request_incomplete));
        EXPECT_EQ(transport.close_count(), 0u);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        http3_server server(transport, router);
        server.start();
        const string oversized(64 * 1024 + 1, 'a');
        const auto frame = http3_frame_codec::encode(http3_frame_type::headers, oversized.view());
        transport.deliver(0, false, frame.data(), frame.size(), true);
        EXPECT_TRUE(transport.has_cancel(0, http3_error::excessive_load));
        EXPECT_EQ(transport.close_count(), 0u);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        http3_server server(transport, router);
        server.start();
        byte_vector control;
        quic_varint_encode(control, static_cast<uint64_t>(http3_stream_type::control));
        quic_varint_encode(control, static_cast<uint64_t>(http3_frame_type::settings));
        quic_varint_encode(control, 70000);
        transport.deliver(2, true, control.data(), control.size(), false);
        EXPECT_TRUE(transport.has_close(http3_error::excessive_load));
        EXPECT_EQ(transport.cancel_count(), 0u);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        const auto frame = http3_frame_codec::encode_data("early-data");
        transport.deliver(0, false, frame.data(), frame.size(), true);
        EXPECT_TRUE(transport.has_close(http3_error::frame_unexpected));
        EXPECT_EQ(errors.count.load(), 1);
        EXPECT_TRUE(errors.contains("HTTP/3 stream error"));
        server.stop();
    }
    {
        scripted_http3_transport transport;
        transport.throw_on_cancel = true;
        http_router router;
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        transport.deliver(0, false, nullptr, 0, true);
        EXPECT_TRUE(transport.has_close(http3_error::internal_error));
        EXPECT_TRUE(errors.contains("HTTP/3 receive failed"));
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        http3_server server(transport, router);
        atomic<int> calls{0};
        server.set_error_handler([&](const string&) {
            ++calls;
            NEFORCE_THROW_EXCEPTION(value_exception("observer failed"));
        });
        server.start();
        transport.deliver(0, false, nullptr, 0, true);
        EXPECT_EQ(calls.load(), 1);
        EXPECT_TRUE(transport.has_cancel(0, http3_error::request_incomplete));
        server.stop();
    }
}

TEST(Http3ServerBranchTest, HandlesStreamResets) {
    {
        scripted_http3_transport transport;
        http_router router;
        http3_server server(transport, router);
        server.start();
        transport.deliver_stream_error(server.control_stream(), http3_error::request_cancelled);
        EXPECT_TRUE(transport.has_close(http3_error::closed_critical_stream));
        EXPECT_EQ(transport.close_count(), 1u);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        http3_server server(transport, router);
        server.start();
        http3_session peer;
        const auto control = peer.make_control_stream();
        transport.deliver(2, true, control.data(), control.size(), false);
        EXPECT_EQ(transport.close_count(), 0u);
        transport.deliver_stream_error(2, http3_error::request_cancelled);
        EXPECT_TRUE(transport.has_close(http3_error::closed_critical_stream));
        EXPECT_EQ(transport.close_count(), 1u);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        http3_server server(transport, router);
        server.start();
        transport.deliver_stream_error(4, http3_error::request_cancelled);
        EXPECT_EQ(transport.close_count(), 0u);
        EXPECT_EQ(transport.cancel_count(), 0u);
        EXPECT_TRUE(server.started());
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        atomic<bool> entered{false};
        atomic<bool> release{false};
        router.get("/block", [&](http_request&, http_response& response) {
            entered = true;
            while (!release.load()) {
                this_thread::sleep_for_ms(1);
            }
            response.status = http_status::ok;
            response.body = "late";
        });
        http3_server_options options;
        options.response_workers = 1;
        http3_server server(transport, router, options);
        server.start();
        const auto head = make_h3_head("/block");
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        EXPECT_TRUE(wait_for([&] { return entered.load(); }));
        transport.deliver_stream_error(0, http3_error::request_cancelled);
        release = true;
        ASSERT_TRUE(server.start_graceful_shutdown());
        ASSERT_TRUE(server.drain(milliseconds(1000)));
        EXPECT_EQ(transport.sent_count(0), 0u);
        EXPECT_EQ(transport.cancel_count(), 0u);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        atomic<bool> entered{false};
        atomic<bool> release{false};
        atomic<bool> done{false};
        atomic<bool> second_called{false};
        router.get("/first", [&](http_request&, http_response& response) {
            entered = true;
            while (!release.load()) {
                this_thread::sleep_for_ms(1);
            }
            response.status = http_status::ok;
            response.body = "first";
            done = true;
        });
        router.get("/second", [&](http_request&, http_response& response) {
            second_called = true;
            response.status = http_status::ok;
            response.body = "second";
        });
        http3_server_options options;
        options.response_workers = 1;
        options.max_pending_requests = 2;
        http3_server server(transport, router, options);
        server.start();
        const auto first_head = make_h3_head("/first");
        const auto first = encode_h3_request(0, first_head);
        transport.deliver(0, false, first.data(), first.size(), true);
        EXPECT_TRUE(wait_for([&] { return entered.load(); }));
        const auto second_head = make_h3_head("/second");
        const auto second = encode_h3_request(4, second_head);
        transport.deliver(4, false, second.data(), second.size(), true);
        transport.deliver_stream_error(4, http3_error::request_cancelled);
        release = true;
        ASSERT_TRUE(wait_for([&] { return done.load(); }));
        ASSERT_TRUE(server.start_graceful_shutdown());
        ASSERT_TRUE(server.drain(milliseconds(1000)));
        EXPECT_FALSE(second_called.load());
        EXPECT_EQ(transport.sent_count(4), 0u);
        EXPECT_EQ(transport.cancel_count(), 0u);
        server.stop();
    }
}

TEST(Http3ServerBranchTest, HandlesTransportLossBeforeRequestDispatch) {
    scripted_http3_transport transport;
    http_router router;
    atomic<bool> entered{false};
    atomic<bool> release{false};
    router.get("/first", [&](http_request&, http_response& response) {
        entered = true;
        while (!release.load()) {
            this_thread::sleep_for_ms(1);
        }
        response.status = http_status::ok;
        response.body = "first";
    });
    http3_server_options options;
    options.response_workers = 1;
    options.max_pending_requests = 2;
    http3_server server(transport, router, options);
    server.start();
    const auto first_head = make_h3_head("/first");
    const auto first = encode_h3_request(0, first_head);
    transport.deliver(0, false, first.data(), first.size(), true);
    EXPECT_TRUE(wait_for([&] { return entered.load(); }));
    const auto invalid_head = make_h3_head("%");
    const auto invalid = encode_h3_request(4, invalid_head);
    transport.deliver(4, false, invalid.data(), invalid.size(), true);
    transport.disconnect();
    release = true;
    server.start_graceful_shutdown();
    ASSERT_TRUE(server.drain(milliseconds(1000)));
    EXPECT_EQ(transport.sent_count(4), 0u);
    EXPECT_EQ(transport.cancel_count(), 0u);
    EXPECT_EQ(transport.close_count(), 0u);
    server.stop();
}

TEST(Http3ServerBranchTest, ClosesWhenWorkerFails) {
    scripted_http3_transport transport;
    transport.throw_on_cancel = true;
    transport.send_results = {http3_send_result::accepted, http3_send_result::failed, http3_send_result::failed};
    http_router router;
    http3_server server(transport, router);
    server.start();
    const auto head = make_h3_head("%");
    const auto request = encode_h3_request(0, head);
    transport.deliver(0, false, request.data(), request.size(), true);
    ASSERT_TRUE(wait_for([&] { return transport.close_count() != 0; }));
    EXPECT_TRUE(transport.has_close(http3_error::internal_error));
    EXPECT_EQ(transport.cancel_count(), 0u);
    server.stop();
}

TEST(Http3ServerBranchTest, RetriesWouldBlockWrites) {
    scripted_http3_transport transport;
    transport.send_results = {http3_send_result::accepted, http3_send_result::would_block};
    http_router router;
    router.get("/empty", [](http_request&, http_response& response) { response.status = http_status::ok; });
    http3_server server(transport, router);
    server.start();
    const auto head = make_h3_head("/empty");
    const auto request = encode_h3_request(0, head);
    transport.deliver(0, false, request.data(), request.size(), true);
    ASSERT_TRUE(wait_for([&] { return transport.sent_count(0) == 1; }));
    EXPECT_EQ(transport.cancel_count(), 0u);
    EXPECT_EQ(transport.close_count(), 0u);
    EXPECT_EQ(transport.send_calls(), 3u);
    server.stop();
}

TEST(Http3ServerBranchTest, ReportsWriteFailures) {
    {
        scripted_http3_transport transport;
        transport.send_results = {http3_send_result::accepted, http3_send_result::failed};
        http_router router;
        router.get("/empty", [](http_request&, http_response& response) { response.status = http_status::ok; });
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        const auto head = make_h3_head("/empty");
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        ASSERT_TRUE(wait_for([&] { return errors.count.load() != 0; }));
        EXPECT_TRUE(errors.contains("HTTP/3 response write failed"));
        EXPECT_TRUE(transport.has_cancel(0, http3_error::internal_error));
        EXPECT_EQ(transport.sent_count(0), 0u);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        transport.send_results = {http3_send_result::accepted, http3_send_result::accepted, http3_send_result::failed};
        http_router router;
        router.get("/stream-fail", [](http_request&, http_response& response) {
            response.status = http_status::ok;
            response.stream_body = [](http_response::body_writer write) {
                const string first = "first-chunk";
                const string second = "second-chunk";
                write(first.view());
                write(second.view());
            };
        });
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        const auto head = make_h3_head("/stream-fail");
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        ASSERT_TRUE(wait_for([&] { return errors.count.load() != 0; }));
        EXPECT_TRUE(errors.contains("HTTP/3 response write failed"));
        EXPECT_TRUE(transport.has_cancel(0, http3_error::internal_error));
        EXPECT_EQ(transport.sent_count(0), 1u);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        transport.send_results = {http3_send_result::accepted, http3_send_result::accepted, http3_send_result::accepted,
                                  http3_send_result::failed};
        http_router router;
        router.get("/body", [](http_request&, http_response& response) {
            response.status = http_status::ok;
            response.body = "abc";
        });
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        const auto head = make_h3_head("/body");
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        ASSERT_TRUE(wait_for([&] { return errors.count.load() != 0; }));
        EXPECT_TRUE(errors.contains("HTTP/3 response write failed"));
        EXPECT_TRUE(transport.has_cancel(0, http3_error::internal_error));
        EXPECT_EQ(transport.sent_count(0), 2u);
        server.stop();
    }
}

TEST(Http3ServerBranchTest, StopsWritingAfterDisconnect) {
    {
        scripted_http3_transport transport;
        transport.disconnect_after_send = true;
        transport.disconnect_stream = 0;
        transport.disconnect_after_sends = 1;
        http_router router;
        router.get("/body", [](http_request&, http_response& response) {
            response.status = http_status::ok;
            response.body = "abc";
        });
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        const auto head = make_h3_head("/body");
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        server.start_graceful_shutdown();
        ASSERT_TRUE(server.drain(milliseconds(1000)));
        EXPECT_EQ(transport.sent_count(0), 1u);
        EXPECT_EQ(transport.cancel_count(), 0u);
        EXPECT_EQ(errors.count.load(), 0);
        server.stop();
    }
    {
        scripted_http3_transport transport;
        transport.disconnect_after_send = true;
        transport.disconnect_stream = 0;
        transport.disconnect_after_sends = 1;
        http_router router;
        atomic<bool> produced{false};
        router.get("/stream", [&](http_request&, http_response& response) {
            response.status = http_status::ok;
            response.stream_body = [&produced](http_response::body_writer) { produced = true; };
        });
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        const auto head = make_h3_head("/stream");
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        server.start_graceful_shutdown();
        ASSERT_TRUE(server.drain(milliseconds(1000)));
        EXPECT_FALSE(produced.load());
        EXPECT_EQ(transport.sent_count(0), 1u);
        EXPECT_EQ(transport.cancel_count(), 0u);
        EXPECT_EQ(errors.count.load(), 0);
        server.stop();
    }
}

TEST(Http3ServerBranchTest, MapsRequestFailuresToStatuses) {
    http3_memory_pair pair;
    http_router router;
    atomic<int> calls{0};
    router.get("/ok", [&](http_request&, http_response& response) {
        ++calls;
        response.status = http_status::ok;
        response.body = "ok";
    });
    router.get("/foreign", [](http_request&, http_response&) { throw untranslated_error{}; });
    http3_server server(pair.server(), router);
    error_recorder errors;
    server.set_error_handler([&](const string& message) { errors.record(message); });
    server.start();
    http3_client client(pair.client());

    const auto invalid = client.request(make_h3_request("%"), neforce::test::slow_timeout(milliseconds(1500)));
    EXPECT_EQ(invalid.status, 400u);
    EXPECT_EQ(calls.load(), 0);
    const string long_path = "/" + string(9000, 'a');
    const auto too_long = client.request(make_h3_request(long_path), neforce::test::slow_timeout(milliseconds(1500)));
    EXPECT_EQ(too_long.status, 414u);
    EXPECT_EQ(calls.load(), 0);
    const auto foreign = client.request(make_h3_request("/foreign"), neforce::test::slow_timeout(milliseconds(1500)));
    EXPECT_EQ(foreign.status, 500u);
    EXPECT_EQ(errors.count.load(), 1);
    EXPECT_TRUE(errors.contains("unknown HTTP/3 request error"));
    const auto ok = client.request(make_h3_request("/ok"), neforce::test::slow_timeout(milliseconds(1500)));
    EXPECT_EQ(ok.status, 200u);
    EXPECT_EQ(ok.body, "ok");
    EXPECT_EQ(calls.load(), 1);
}

TEST(Http3ServerBranchTest, HandlesStreamingGeneratorFailures) {
    {
        scripted_http3_transport transport;
        http_router router;
        router.get("/stream", [](http_request&, http_response& response) {
            response.status = http_status::ok;
            response.stream_body = [](http_response::body_writer) {
                NEFORCE_THROW_EXCEPTION(http_exception("stream rejected", http_status::bad_gateway));
            };
        });
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        const auto head = make_h3_head("/stream");
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        ASSERT_TRUE(wait_for([&] { return errors.count.load() != 0; }));
        EXPECT_TRUE(errors.contains("HTTP/3 response write failed"));
        EXPECT_EQ(errors.count.load(), 1);
        EXPECT_TRUE(transport.has_cancel(0, http3_error::internal_error));
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        router.get("/stream", [](http_request&, http_response& response) {
            response.status = http_status::ok;
            response.stream_body = [](http_response::body_writer) {
                NEFORCE_THROW_EXCEPTION(value_exception("stream failure"));
            };
        });
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        const auto head = make_h3_head("/stream");
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        ASSERT_TRUE(wait_for([&] { return errors.count.load() >= 2; }));
        EXPECT_TRUE(errors.contains("stream failure"));
        EXPECT_TRUE(errors.contains("HTTP/3 response write failed"));
        EXPECT_TRUE(transport.has_cancel(0, http3_error::internal_error));
        server.stop();
    }
    {
        scripted_http3_transport transport;
        http_router router;
        router.get("/stream", [](http_request&, http_response& response) {
            response.status = http_status::ok;
            response.stream_body = [](http_response::body_writer) { throw untranslated_error{}; };
        });
        http3_server server(transport, router);
        error_recorder errors;
        server.set_error_handler([&](const string& message) { errors.record(message); });
        server.start();
        const auto head = make_h3_head("/stream");
        const auto request = encode_h3_request(0, head);
        transport.deliver(0, false, request.data(), request.size(), true);
        ASSERT_TRUE(wait_for([&] { return errors.count.load() >= 2; }));
        EXPECT_TRUE(errors.contains("unknown HTTP/3 request error"));
        EXPECT_TRUE(errors.contains("HTTP/3 response write failed"));
        EXPECT_TRUE(transport.has_cancel(0, http3_error::internal_error));
        server.stop();
    }
}

TEST(Http3ServerBranchTest, SkipsContentLengthForInformationalStatus) {
    scripted_http3_transport transport;
    http_router router;
    router.get("/early", [](http_request&, http_response& response) {
        response.status = http_status::early_hints;
        response.set_header("content-length", "5");
        response.body = "abc";
    });
    http3_server server(transport, router);
    server.start();
    const auto head = make_h3_head("/early");
    const auto request = encode_h3_request(0, head);
    transport.deliver(0, false, request.data(), request.size(), true);
    ASSERT_TRUE(wait_for([&] { return transport.sent_count(0) != 0; }));
    const auto response = decode_response_head(transport, 0);
    EXPECT_EQ(response.status, static_cast<uint16_t>(http_status::early_hints));
    EXPECT_FALSE(response.content_length.has_value());
    server.stop();
}

TEST(Http3ServerBranchTest, StopsWhileRequestIsRunning) {
    scripted_http3_transport transport;
    http_router router;
    atomic<bool> entered{false};
    atomic<bool> release{false};
    router.get("/slow", [&](http_request&, http_response& response) {
        entered = true;
        while (!release.load()) {
            this_thread::sleep_for_ms(1);
        }
        response.status = http_status::ok;
        response.body = "late";
    });
    http3_server server(transport, router);
    server.start();
    const auto head = make_h3_head("/slow");
    const auto request = encode_h3_request(0, head);
    transport.deliver(0, false, request.data(), request.size(), true);
    EXPECT_TRUE(wait_for([&] { return entered.load(); }));
    scope_thread stopper([&] { server.stop(); });
    for (int attempt = 0; attempt < 500 && server.started(); ++attempt) {
        this_thread::sleep_for_ms(2);
    }
    ASSERT_FALSE(server.started());
    release = true;
    stopper.join();
    EXPECT_FALSE(server.started());
    EXPECT_EQ(transport.sent_count(0), 0u);
    EXPECT_EQ(transport.cancel_count(), 0u);
    EXPECT_EQ(transport.close_count(), 0u);
}

TEST(Http3ServerBranchTest, NegotiatesResponseHeadersAndTrailers) {
    http3_memory_pair pair;
    http_router router;
    router.get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_header("connection", "close");
        response.set_header("keep-alive", "timeout=5");
        response.set_header("proxy-connection", "close");
        response.set_header("transfer-encoding", "chunked");
        response.set_header("upgrade", "h2c");
        response.set_header("content-length", "999");
        response.set_header("x-visible", "yes");
        http_cookie cookie;
        cookie.name = http_cookie_name("sid");
        cookie.value = "abc";
        response.cookies.push_back(cookie);
        response.body = "abc";
        response.trailers["X-Tail"] = "yes";
        response.trailers["content-length"] = "5";
        response.trailers["connection"] = "close";
        response.trailers[":bad"] = "x";
        response.trailers[""] = "x";
    });
    router.get("/filtered-trailers", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "abc";
        response.trailers["content-length"] = "5";
        response.trailers["connection"] = "close";
        response.trailers[":bad"] = "x";
        response.trailers[""] = "x";
    });
    const string header_value(20, 'v');
    router.get("/large-headers", [&](http_request&, http_response& response) {
        response.status = http_status::ok;
        for (int index = 0; index < 1200; ++index) {
            const string header = "x-h-" + to_string(index);
            response.set_header(header.view(), header_value);
        }
    });
    http3_server server(pair.server(), router);
    server.start();
    http3_client client(pair.client());

    const auto get = client.request(make_h3_request("/get"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(get.status, 200u);
    EXPECT_EQ(get.body, "abc");
    EXPECT_EQ(get.header("x-visible"), "yes");
    EXPECT_EQ(get.header("content-length"), "3");
    EXPECT_TRUE(get.header("connection").empty());
    EXPECT_TRUE(get.header("keep-alive").empty());
    EXPECT_TRUE(get.header("proxy-connection").empty());
    EXPECT_TRUE(get.header("transfer-encoding").empty());
    EXPECT_TRUE(get.header("upgrade").empty());
    const auto cookies = get.headers_all("set-cookie");
    ASSERT_FALSE(cookies.empty());
    EXPECT_NE(cookies.front().find("sid=abc"), string::npos);
    ASSERT_TRUE(get.trailers.contains("x-tail"));
    EXPECT_EQ(get.trailer("x-tail"), "yes");
    EXPECT_EQ(get.trailers.size(), 1u);
    EXPECT_FALSE(get.trailers.contains("content-length"));
    EXPECT_FALSE(get.trailers.contains("connection"));
    EXPECT_FALSE(get.trailers.contains(":bad"));
    EXPECT_FALSE(get.trailers.contains(""));

    const auto filtered =
            client.request(make_h3_request("/filtered-trailers"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(filtered.status, 200u);
    EXPECT_EQ(filtered.body, "abc");
    EXPECT_TRUE(filtered.trailers.empty());

    const auto large =
            client.request(make_h3_request("/large-headers"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(large.status, 200u);
    EXPECT_EQ(large.header("x-h-1199"), header_value);
    EXPECT_TRUE(large.body.empty());
}

TEST(Http3ServerBranchTest, ServesResponseBodyModes) {
    http3_memory_pair pair;
    http_router router;
    router.head("/head", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_header("content-length", "123");
        response.body = "ignored";
    });
    router.get("/not-modified", [](http_request&, http_response& response) {
        response.status = http_status::not_modified;
        response.set_header("content-length", "456");
        response.body = "ignored";
    });
    router.get("/no-content", [](http_request&, http_response& response) {
        response.status = http_status::no_content;
        response.set_header("content-length", "789");
        response.body = "ignored";
    });
    router.get("/reset-content", [](http_request&, http_response& response) {
        response.status = http_status::reset_content;
        response.set_header("content-length", "246");
        response.body = "ignored";
    });
    router.get("/suppressed", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.suppress_content_length = true;
        response.set_header("content-length", "111");
        response.body = "suppressed";
    });
    router.get("/redirect-200", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.redirect_url = "/get";
        response.body = "ignored";
    });
    router.get("/redirect-302", [](http_request&, http_response& response) {
        response.status = http_status::found;
        response.redirect_url = "/get-2";
        response.body = "ignored";
    });
    router.get("/redirect-404", [](http_request&, http_response& response) {
        response.status = http_status::not_found;
        response.redirect_url = "/get";
        response.body = "ignored";
    });
    router.get("/stream", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_header("content-length", "999");
        response.body = "ignored";
        response.trailers["x-stream"] = "done";
        response.stream_body = [](http_response::body_writer write) {
            const string first(40 * 1024, 'a');
            const string second(1024, 'b');
            if (write(first.view())) {
                write(second.view());
            }
        };
    });
    router.get("/stream-empty", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [](http_response::body_writer) {};
    });
    router.get("/trailer-only", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.trailers["x-only"] = "1";
    });
    router.get("/empty", [](http_request&, http_response& response) { response.status = http_status::ok; });
    http3_server server(pair.server(), router);
    server.start();
    http3_client client(pair.client());

    const auto head = client.request(make_h3_request("/head", "HEAD"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(head.status, 200u);
    EXPECT_TRUE(head.body.empty());
    EXPECT_EQ(head.header("content-length"), "123");

    const auto not_modified =
            client.request(make_h3_request("/not-modified"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(not_modified.status, 304u);
    EXPECT_TRUE(not_modified.body.empty());
    EXPECT_EQ(not_modified.header("content-length"), "456");

    const auto no_content =
            client.request(make_h3_request("/no-content"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(no_content.status, 204u);
    EXPECT_TRUE(no_content.body.empty());
    EXPECT_TRUE(no_content.header("content-length").empty());

    const auto reset_content =
            client.request(make_h3_request("/reset-content"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(reset_content.status, 205u);
    EXPECT_TRUE(reset_content.body.empty());
    EXPECT_TRUE(reset_content.header("content-length").empty());

    const auto suppressed =
            client.request(make_h3_request("/suppressed"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(suppressed.status, 200u);
    EXPECT_EQ(suppressed.body, "suppressed");
    EXPECT_TRUE(suppressed.header("content-length").empty());

    const auto redirect_200 =
            client.request(make_h3_request("/redirect-200"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(redirect_200.status, 302u);
    EXPECT_EQ(redirect_200.header("location"), "/get");
    EXPECT_TRUE(redirect_200.body.empty());

    const auto redirect_302 =
            client.request(make_h3_request("/redirect-302"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(redirect_302.status, 302u);
    EXPECT_EQ(redirect_302.header("location"), "/get-2");
    EXPECT_TRUE(redirect_302.body.empty());

    const auto redirect_404 =
            client.request(make_h3_request("/redirect-404"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(redirect_404.status, 302u);
    EXPECT_EQ(redirect_404.header("location"), "/get");
    EXPECT_TRUE(redirect_404.body.empty());

    const auto stream = client.request(make_h3_request("/stream"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(stream.status, 200u);
    EXPECT_TRUE(stream.header("content-length").empty());
    EXPECT_EQ(stream.body, string(40 * 1024, 'a') + string(1024, 'b'));
    EXPECT_EQ(stream.trailer("x-stream"), "done");

    const auto stream_empty =
            client.request(make_h3_request("/stream-empty"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(stream_empty.status, 200u);
    EXPECT_TRUE(stream_empty.body.empty());

    const auto trailer_only =
            client.request(make_h3_request("/trailer-only"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(trailer_only.status, 200u);
    EXPECT_TRUE(trailer_only.body.empty());
    EXPECT_EQ(trailer_only.trailer("x-only"), "1");

    const auto empty = client.request(make_h3_request("/empty"), neforce::test::slow_timeout(milliseconds(1500)));
    ASSERT_EQ(empty.status, 200u);
    EXPECT_TRUE(empty.body.empty());
}

TEST(Http3ServerBranchTest, InspectsRequestHeadersAndTrailers) {
    scripted_http3_transport transport;
    http_router router;
    atomic<bool> handled{false};
    string method;
    string path;
    string query;
    string host;
    string client_header;
    string body;
    string trailer;
    string version;
    bool secure{false};
    router.get("/inspect", [&](http_request& request, http_response& response) {
        method = request.method.method();
        path = request.path;
        query = request.query;
        host = request.header("host");
        client_header = request.header("x-client");
        body = request.body;
        const auto it = request.trailers.find("x-tail");
        trailer = it != request.trailers.end() ? it->second : string{};
        version = request.version;
        secure = request.secure_transport;
        response.status = http_status::ok;
        response.body = "ok";
        handled = true;
    });
    http3_server server(transport, router);
    server.start();
    http3_request_head head = make_h3_head("/inspect?x=1&y=2");
    head.fields.push_back({"x-client", "yes"});
    const auto request = encode_h3_request(0, head, "payload", {{"x-tail", "done"}});
    transport.deliver(0, false, request.data(), request.size(), true);
    ASSERT_TRUE(wait_for([&] { return handled.load(); }));
    EXPECT_EQ(method, "GET");
    EXPECT_EQ(path, "/inspect");
    EXPECT_EQ(query, "x=1&y=2");
    EXPECT_EQ(host, "example.com");
    EXPECT_EQ(client_header, "yes");
    EXPECT_EQ(body, "payload");
    EXPECT_EQ(trailer, "done");
    EXPECT_EQ(version, "HTTP/3");
    EXPECT_TRUE(secure);
    server.stop();
}

TEST(Http3ServerBranchTest, HandlesConnectWithoutPath) {
    scripted_http3_transport transport;
    http_router router;
    atomic<bool> handled{false};
    string method;
    string path;
    string host;
    router.connect("/", [&](http_request& request, http_response& response) {
        method = request.method.method();
        path = request.path;
        host = request.header("host");
        response.status = http_status::ok;
        response.body = "connected";
        handled = true;
    });
    http3_server server(transport, router);
    server.start();
    http3_request_head head;
    head.method = "CONNECT";
    head.authority = "example.com";
    const auto request = encode_h3_request(0, head);
    transport.deliver(0, false, request.data(), request.size(), true);
    ASSERT_TRUE(wait_for([&] { return handled.load(); }));
    EXPECT_EQ(method, "CONNECT");
    EXPECT_EQ(path, "/");
    EXPECT_EQ(host, "example.com");
    server.stop();
}

TEST(Http3ServerBranchTest, TracksGoawayCutoff) {
    scripted_http3_transport transport;
    http_router router;
    atomic<int> calls{0};
    router.get("/count", [&](http_request&, http_response& response) {
        ++calls;
        response.status = http_status::ok;
        response.body = "ok";
    });
    http3_server server(transport, router);
    server.start();
    const uint64_t control = server.control_stream();
    const uint64_t largest = static_cast<uint64_t>(quic_varint_max) & ~uint64_t{3};
    const uint64_t streams[] = {8u, 0u, largest};
    for (const uint64_t stream: streams) {
        const auto head = make_h3_head("/count");
        const auto request = encode_h3_request(stream, head);
        transport.deliver(stream, false, request.data(), request.size(), true);
    }
    ASSERT_TRUE(wait_for([&] { return calls.load() == 3; }));
    ASSERT_TRUE(server.start_graceful_shutdown());
    const auto sends = transport.sends_for(control);
    ASSERT_GE(sends.size(), 2u);
    const auto& goaway = sends.back();
    byte_reader cursor(goaway.data.data(), goaway.data.size());
    http3_frame frame;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(http3_frame_codec::decode(cursor, frame, error));
    EXPECT_EQ(frame.type, http3_frame_type::goaway);
    byte_reader payload(frame.payload.data(), frame.payload.size());
    const auto cutoff = quic_varint_decode(payload);
    ASSERT_TRUE(cutoff.has_value());
    EXPECT_EQ(*cutoff, largest);
    EXPECT_TRUE(server.drain(milliseconds(1000)));
    server.stop();
}

TEST(Http3ServerBranchTest, AcceptsRequestAtExactPendingByteBudget) {
    scripted_http3_transport transport;
    http_router router;
    atomic<bool> entered{false};
    atomic<bool> release{false};
    atomic<bool> second_called{false};
    router.get("/block", [&](http_request&, http_response& response) {
        entered = true;
        while (!release.load()) {
            this_thread::sleep_for_ms(1);
        }
        response.status = http_status::ok;
        response.body = "block";
    });
    router.get("/second", [&](http_request&, http_response& response) {
        second_called = true;
        response.status = http_status::ok;
        response.body = "second";
    });
    http3_server_options options;
    options.response_workers = 1;
    options.max_pending_requests = 4;
    options.max_pending_bytes = byte_size(51);
    http3_server server(transport, router, options);
    server.start();
    const auto first = encode_h3_request(0, make_h3_head("/block"));
    transport.deliver(0, false, first.data(), first.size(), true);
    EXPECT_TRUE(wait_for([&] { return entered.load(); }));
    const auto second = encode_h3_request(4, make_h3_head("/second"));
    transport.deliver(4, false, second.data(), second.size(), true);
    EXPECT_FALSE(transport.has_cancel(4, http3_error::request_rejected));
    EXPECT_EQ(transport.cancel_count(), 0u);
    release = true;
    server.start_graceful_shutdown();
    ASSERT_TRUE(server.drain(milliseconds(1000)));
    EXPECT_TRUE(second_called.load());
    server.stop();
}

TEST(Http3ServerBranchTest, SpawnsOneResponseWorkerForOneWorkerOption) {
    scripted_http3_transport transport;
    http_router router;
    atomic<int> entered{0};
    atomic<bool> release{false};
    router.get("/block", [&](http_request&, http_response& response) {
        ++entered;
        while (!release.load()) {
            this_thread::sleep_for_ms(1);
        }
        response.status = http_status::ok;
        response.body = "block";
    });
    http3_server_options options;
    options.response_workers = 1;
    options.max_pending_requests = 4;
    http3_server server(transport, router, options);
    server.start();
    const auto head = make_h3_head("/block");
    const auto first = encode_h3_request(0, head);
    transport.deliver(0, false, first.data(), first.size(), true);
    EXPECT_TRUE(wait_for([&] { return entered.load() >= 1; }));
    const auto second = encode_h3_request(4, head);
    transport.deliver(4, false, second.data(), second.size(), true);
    for (int attempt = 0; attempt < 100 && entered.load() < 2; ++attempt) {
        this_thread::sleep_for_ms(2);
    }
    EXPECT_EQ(entered.load(), 1);
    release = true;
    server.start_graceful_shutdown();
    ASSERT_TRUE(server.drain(milliseconds(1000)));
    server.stop();
}

TEST(Http3ServerBranchTest, KeepsRedirectStatusBoundaryValues) {
    http3_memory_pair pair;
    http_router router;
    router.get("/redirect-300", [](http_request&, http_response& response) {
        response.status = http_status::multiple_choices;
        response.redirect_url = "/target";
    });
    router.get("/redirect-400", [](http_request&, http_response& response) {
        response.status = http_status::bad_request;
        response.redirect_url = "/target";
    });
    http3_server server(pair.server(), router);
    server.start();
    http3_client client(pair.client());
    const auto choices =
            client.request(make_h3_request("/redirect-300"), neforce::test::slow_timeout(milliseconds(1500)));
    EXPECT_EQ(choices.status, 300u);
    EXPECT_EQ(choices.header("location"), "/target");
    const auto bad = client.request(make_h3_request("/redirect-400"), neforce::test::slow_timeout(milliseconds(1500)));
    EXPECT_EQ(bad.status, 302u);
    EXPECT_EQ(bad.header("location"), "/target");
}
