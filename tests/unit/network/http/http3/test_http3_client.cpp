#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/thread/thread.hpp>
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

    byte_vector control_stream(const vector<byte_vector>& frames) {
        byte_vector output;
        quic_varint_encode(output, static_cast<uint64_t>(http3_stream_type::control));
        for (const auto& frame: frames) {
            output.insert(output.end(), frame.begin(), frame.end());
        }
        return output;
    }

    class scripted_http3_transport final : public http3_transport {
    public:
        NEFORCE_NODISCARD bool connected() const noexcept override { return connected_; }
        void set_receive_handler(receive_handler handler) override { receive_handler_ = move(handler); }
        void set_stream_error_handler(stream_error_handler handler) override { error_handler_ = move(handler); }
        void close_connection(http3_error error) override {
            connected_ = false;
            close_errors.push_back(error);
        }
        uint64_t open_bidirectional() override {
            if (on_open_bidirectional) {
                on_open_bidirectional();
            }
            if (!connected_ || fail_open_bidirectional) {
                return numeric_traits<uint64_t>::max();
            }
            const uint64_t id = next_bidirectional;
            next_bidirectional += 4;
            return id;
        }
        uint64_t open_unidirectional() override {
            if (!connected_ || fail_open_unidirectional) {
                return numeric_traits<uint64_t>::max();
            }
            const uint64_t id = next_unidirectional;
            next_unidirectional += 4;
            return id;
        }
        http3_send_result send_stream(uint64_t, bool, const byte_t* data, size_t len, bool fin) override {
            if (on_send) {
                on_send(fin);
            }
            if (!connected_) {
                return http3_send_result::failed;
            }
            ++send_calls;
            if (send_index < send_results.size()) {
                return send_results[send_index++];
            }
            return default_send_result;
        }
        void deliver(uint64_t stream_id, bool unidirectional, const byte_t* data, size_t len, bool fin) {
            if (receive_handler_) {
                receive_handler_(stream_id, unidirectional, data, len, fin);
            }
        }

        bool connected_{true};
        bool fail_open_bidirectional{false};
        bool fail_open_unidirectional{false};
        uint64_t next_bidirectional{0};
        uint64_t next_unidirectional{2};
        size_t send_calls{0};
        size_t send_index{0};
        http3_send_result default_send_result{http3_send_result::accepted};
        vector<http3_send_result> send_results;
        vector<http3_error> close_errors;
        function<void()> on_open_bidirectional;
        function<void(bool fin)> on_send;
        receive_handler receive_handler_;
        stream_error_handler error_handler_;
    };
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

TEST(Http3ClientServerTest, RequestRejectedReportsUnprocessedWithoutStatus) {
    http3_memory_pair pair;
    pair.server().set_receive_handler([&](uint64_t id, bool unidirectional, const byte_t*, size_t, bool) {
        if (!unidirectional) {
            pair.server().cancel_stream(id, http3_error::request_rejected);
        }
    });
    http3_client client(pair.client());
    http3_client::response_sink sink;
    bool delivered_headers = false;
    sink.on_headers = [&](const http3_client_response&) {
        delivered_headers = true;
        return true;
    };
    const auto result = client.request_stream(make_request("/unprocessed", "POST"), milliseconds(100),
                                              milliseconds(100), 1_KB, sink);
    EXPECT_TRUE(result.request_unprocessed);
    EXPECT_EQ(result.stream_completion, http_stream_completion::failed);
    EXPECT_FALSE(delivered_headers);
}

TEST(Http3ClientServerTest, GoawayRefusesNewRequestsAndDrainsAcceptedResponse) {
    http3_memory_pair pair;
    http_router router;
    atomic<bool> entered{false};
    atomic<bool> resume{false};
    router.get("/slow", [&](http_request&, http_response& response) {
        entered = true;
        while (!resume) {
            this_thread::sleep_for_ms(1);
        }
        response.body = "finished";
    });
    http3_server_options options;
    options.response_workers = 1;
    options.max_pending_requests = 1;
    http3_server server(pair.server(), router, options);
    server.start();
    http3_client client(pair.client());
    client.start();
    http3_client_response response;
    bool succeeded = false;
    thread worker([&] {
        try {
            response = client.request(make_request("/slow"), milliseconds(5000));
            succeeded = true;
        } catch (...) {
        }
    });
    for (int i = 0; i < 200 && !entered; ++i) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(entered.load());
    EXPECT_TRUE(server.start_graceful_shutdown());
    EXPECT_TRUE(server.start_graceful_shutdown());
    EXPECT_FALSE(server.drain(milliseconds(10)));
    EXPECT_FALSE(client.accepting_requests());
    resume = true;
    EXPECT_TRUE(server.drain(milliseconds(5000)));
    worker.join();
    EXPECT_TRUE(succeeded);
    EXPECT_EQ(response.body, "finished");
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

TEST(Http3ClientServerTest, ResponseLimitAppliesAcrossDataFrames) {
    http3_memory_pair pair;
    http3_message_codec codec;
    pair.server().set_receive_handler([&](uint64_t id, bool unidirectional, const byte_t*, size_t, bool fin) {
        if (unidirectional || !fin) {
            return;
        }
        const auto head = codec.encode_response(id, 200, {}, "", false);
        pair.server().send_stream(id, false, head.stream_data.data(), head.stream_data.size(), false);
        const auto chunk = http3_frame_codec::encode_data("abc");
        pair.server().send_stream(id, false, chunk.data(), chunk.size(), false);
        pair.server().send_stream(id, false, chunk.data(), chunk.size(), true);
    });
    http3_client client(pair.client());
    EXPECT_THROW(static_cast<void>(client.request(make_request("/bounded"), milliseconds(100), byte_size(5))),
                 http_exception);
    const auto response = client.request(make_request("/bounded"), milliseconds(100), byte_size(6));
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "abcabc");
}

TEST(Http3ClientServerTest, FinWithPartialFrameDoesNotReturnSuccess) {
    http3_memory_pair pair;
    http3_message_codec codec;
    pair.server().set_receive_handler([&](uint64_t id, bool unidirectional, const byte_t*, size_t, bool fin) {
        if (unidirectional || !fin) {
            return;
        }
        const auto response = codec.encode_response(id, 200, {}, "abc", true);
        pair.server().send_stream(id, false, response.stream_data.data(), response.stream_data.size() - 1, true);
    });
    http3_client client(pair.client());
    EXPECT_THROW(static_cast<void>(client.request(make_request("/truncated"), milliseconds(100))), http_exception);
}

TEST(Http3ClientServerTest, DeliversDataBeforeFinAndRetainsTrailers) {
    http3_memory_pair pair;
    http3_message_codec codec;
    uint64_t stream = 0;
    const auto data = http3_frame_codec::encode_data("abcdef");
    bool sent_fin = false;
    pair.server().set_receive_handler([&](uint64_t id, bool unidirectional, const byte_t*, size_t, bool fin) {
        if (!unidirectional && fin) {
            stream = id;
            const auto head = codec.encode_response(id, 200, {}, "", false);
            pair.server().send_stream(id, false, head.stream_data.data(), head.stream_data.size(), false);
            pair.server().send_stream(id, false, data.data(), data.size() - 3, false);
        }
    });
    http3_client client(pair.client());
    http3_client::response_sink sink;
    string received;
    bool saw_headers = false;
    sink.on_headers = [&](const http3_client_response& head) {
        saw_headers = true;
        EXPECT_EQ(head.status, 200u);
        return true;
    };
    sink.on_data = [&](string_view chunk) {
        EXPECT_TRUE(saw_headers);
        received += chunk;
        if (!sent_fin) {
            EXPECT_EQ(received, "abc");
            pair.server().send_stream(stream, false, data.data() + data.size() - 3, 3, false);
            const auto trailers = codec.encoder().encode({{"x-complete", "yes"}}, stream);
            const auto frame = http3_frame_codec::encode(
                    http3_frame_type::headers, string_view(reinterpret_cast<const char*>(trailers.field_section.data()),
                                                           trailers.field_section.size()));
            pair.server().send_stream(stream, false, frame.data(), frame.size(), true);
            sent_fin = true;
        }
        return true;
    };
    const auto response =
            client.request_stream(make_request("/fragmented"), milliseconds(250), milliseconds(250), 6_B, sink);
    EXPECT_TRUE(sent_fin);
    EXPECT_EQ(received, "abcdef");
    EXPECT_EQ(response.trailer("x-complete"), "yes");
    EXPECT_TRUE(response.body.empty());
}

TEST(Http3ClientServerTest, StreamReportsIdleTimeoutAfterDeliveringHeaders) {
    http3_memory_pair pair;
    http3_message_codec codec;
    pair.server().set_receive_handler([&](uint64_t id, bool unidirectional, const byte_t*, size_t, bool fin) {
        if (!unidirectional && fin) {
            const auto head = codec.encode_response(id, 200, {}, "", false);
            pair.server().send_stream(id, false, head.stream_data.data(), head.stream_data.size(), false);
        }
    });
    http3_client client(pair.client());
    http3_client::response_sink sink;
    size_t heads = 0;
    sink.on_headers = [&](const http3_client_response& head) {
        ++heads;
        EXPECT_EQ(head.status, 200u);
        return true;
    };
    const auto result =
            client.request_stream(make_request("/stalled"), milliseconds(500), milliseconds(30), 1_KB, sink);
    EXPECT_EQ(result.stream_completion, http_stream_completion::timed_out);
    EXPECT_EQ(result.status, 200u);
    EXPECT_FALSE(result.is_success());
    EXPECT_EQ(heads, 1u);
}

TEST(Http3ClientServerTest, SlowConsumerDoesNotBlockAnotherRequest) {
    http3_memory_pair pair;
    http_router router;
    const string block(16 * 1024, 'x');
    atomic<size_t> produced{0};
    router.get("/large", [&](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [&](http_response::body_writer write) {
            for (size_t i = 0; i != 32 && write(block.view()); ++i) {
                ++produced;
            }
        };
    });
    router.get("/fast", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "fast";
    });
    http3_server server(pair.server(), router);
    server.start();
    http3_client client(pair.client());
    size_t consumed = 0;
    http3_client::response_sink sink;
    sink.on_data = [&](const string_view bytes) {
        if (consumed == 0) {
            const auto other = client.request(make_request("/fast"), milliseconds(1000));
            EXPECT_EQ(other.body, "fast");
            EXPECT_LT(produced.load(), 32u);
        }
        consumed += bytes.size();
        return true;
    };
    const auto response =
            client.request_stream(make_request("/large"), milliseconds(1000), milliseconds(1000), 1_MB, sink);
    EXPECT_EQ(response.stream_completion, http_stream_completion::complete);
    EXPECT_EQ(consumed, 32 * block.size());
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

TEST(Http3MemoryTransportTest, OpenAndCloseConnectionLifecycle) {
    http3_memory_pair pair;
    auto& client = pair.client();
    auto& server = pair.server();
    EXPECT_TRUE(client.connected());
    EXPECT_TRUE(server.connected());
    EXPECT_EQ(client.open_bidirectional(), 0u);
    EXPECT_EQ(client.open_bidirectional(), 4u);
    EXPECT_EQ(client.open_unidirectional(), 2u);
    EXPECT_EQ(client.open_unidirectional(), 6u);
    EXPECT_EQ(server.open_bidirectional(), 1u);
    EXPECT_EQ(server.open_unidirectional(), 3u);

    const byte_t value = 'x';
    client.close_connection(http3_error::no_error);
    EXPECT_FALSE(client.connected());
    EXPECT_FALSE(server.connected());
    EXPECT_EQ(client.open_bidirectional(), numeric_traits<uint64_t>::max());
    EXPECT_EQ(client.open_unidirectional(), numeric_traits<uint64_t>::max());
    EXPECT_EQ(client.send_stream(0, false, &value, 1, false), http3_send_result::failed);
}

TEST(Http3MemoryTransportTest, BuffersMessagesAndFiltersCanceledStreams) {
    http3_memory_pair pair;
    auto& client = pair.client();
    auto& server = pair.server();
    const byte_vector data{'a', 'b'};
    EXPECT_EQ(client.send_stream(0, false, data.data(), data.size(), true), http3_send_result::accepted);

    size_t errors = 0;
    server.set_stream_error_handler([&](uint64_t, uint64_t code) {
        ++errors;
        EXPECT_EQ(code, static_cast<uint64_t>(http3_error::request_cancelled));
    });
    client.cancel_stream(0, http3_error::request_cancelled);
    EXPECT_EQ(errors, 1U);
    client.cancel_stream(0, http3_error::request_cancelled);
    EXPECT_EQ(errors, 1U);

    size_t delivered = 0;
    server.set_receive_handler([&](uint64_t, bool, const byte_t*, size_t, bool) { ++delivered; });
    EXPECT_EQ(delivered, 0U);
    client.send_stream(4, false, data.data(), data.size(), true);
    EXPECT_EQ(delivered, 1U);
}

TEST(Http3MemoryTransportTest, EnforcesManualReceiveCreditAndConsumesStreamData) {
    http3_memory_pair pair;
    auto& client = pair.client();
    auto& server = pair.server();
    server.set_manual_receive_credit(true);
    server.set_receive_handler([](uint64_t, bool, const byte_t*, size_t, bool) {});

    const byte_vector full(256 * 1024, 0x5A);
    EXPECT_EQ(client.send_stream(0, false, full.data(), full.size(), false), http3_send_result::accepted);
    const byte_t one = 0x01;
    EXPECT_EQ(client.send_stream(0, false, &one, 1, false), http3_send_result::would_block);

    const byte_vector too_large(256 * 1024 + 1, 0x5A);
    EXPECT_EQ(client.send_stream(4, false, too_large.data(), too_large.size(), false), http3_send_result::failed);
    EXPECT_EQ(client.send_stream(0, false, nullptr, 1, false), http3_send_result::failed);

    server.consume_stream_data(0, 128 * 1024);
    EXPECT_EQ(client.send_stream(0, false, &one, 1, false), http3_send_result::accepted);
    server.consume_stream_data(0, 256 * 1024);
    server.consume_stream_data(999, 1);
    EXPECT_EQ(client.send_stream(4, false, full.data(), full.size(), false), http3_send_result::accepted);
}

TEST(Http3ClientExtra, GetAndPostBuildPathsFromUrls) {
    http3_memory_pair pair;
    http_router router;
    string get_query;
    string get_extra_header;
    string post_query;
    string post_content_type;
    string post_body;
    router.get("/search", [&](http_request& request, http_response& response) {
        get_query = request.query;
        get_extra_header = string(request.header("x-extra"));
        response.status = http_status::ok;
        response.set_header("content-type", "text/plain");
        response.body = "get";
    });
    router.post("/echo", [&](http_request& request, http_response& response) {
        post_query = request.query;
        post_content_type = string(request.header("content-type"));
        post_body = request.body;
        response.status = http_status::ok;
        response.body = request.body;
    });
    http3_server server(pair.server(), router);
    server.start();
    http3_client client(pair.client());

    flat_unordered_map<string, string> headers;
    headers["x-extra"] = "yes";
    const auto get = client.get("https://example.com/search?q=1", headers, milliseconds(1000));
    EXPECT_EQ(get.status, 200u);
    EXPECT_EQ(get.body, "get");
    EXPECT_EQ(get.header("content-type"), "text/plain");
    ASSERT_FALSE(get.headers_all("content-type").empty());
    EXPECT_EQ(get.headers_all("content-type").front(), "text/plain");
    EXPECT_TRUE(get.headers_all("missing").empty());
    EXPECT_EQ(get_query, "q=1");
    EXPECT_EQ(get_extra_header, "yes");

    const auto post = client.post("https://example.com/echo?x=2", "payload", "text/plain", milliseconds(1000));
    EXPECT_EQ(post.status, 200u);
    EXPECT_EQ(post.body, "payload");
    EXPECT_EQ(post_query, "x=2");
    EXPECT_EQ(post_content_type, "text/plain");
    EXPECT_EQ(post_body, "payload");
}

TEST(Http3ClientExtra, StartFailurePathsAndRejectingRequests) {
    {
        http3_memory_pair pair;
        pair.client().close_connection(http3_error::no_error);
        http3_client client(pair.client());
        EXPECT_THROW(client.start(), http_exception);
        EXPECT_FALSE(client.started());
        EXPECT_FALSE(client.accepting_requests());
    }
    {
        http3_memory_pair pair;
        pair.server().set_manual_receive_credit(true);
        const byte_vector full(256 * 1024, 0x5A);
        ASSERT_EQ(pair.client().send_stream(2, true, full.data(), full.size(), false), http3_send_result::accepted);
        http3_client client(pair.client());
        EXPECT_THROW(client.start(), http_exception);
        EXPECT_FALSE(client.started());
    }
    {
        http3_memory_pair pair;
        http3_client client(pair.client());
        client.start();
        EXPECT_TRUE(client.started());
        pair.client().close_connection(http3_error::no_error);
        EXPECT_FALSE(client.accepting_requests());
        EXPECT_THROW(ignore = client.request(make_request("/closed"), milliseconds(50)), http_exception);
    }
}

TEST(Http3ClientExtra, ControlStreamErrorsGoawayAndPeerFailure) {
    {
        http3_memory_pair pair;
        http3_client client(pair.client());
        client.start();
        const auto control = control_stream({http3_frame_codec::encode_settings(http3_settings{})});
        const uint64_t server_control = pair.server().open_unidirectional();
        ASSERT_EQ(server_control, 3u);
        ASSERT_EQ(pair.server().send_stream(server_control, true, control.data(), control.size(), false),
                  http3_send_result::accepted);
        EXPECT_TRUE(client.accepting_requests());
        pair.server().cancel_stream(server_control, http3_error::request_cancelled);
        EXPECT_FALSE(client.accepting_requests());
        EXPECT_FALSE(pair.client().connected());
    }
    {
        http3_memory_pair pair;
        http3_client client(pair.client());
        client.start();
        const auto settings = http3_frame_codec::encode_settings(http3_settings{});
        const auto control = control_stream({settings, settings});
        const uint64_t server_control = pair.server().open_unidirectional();
        ASSERT_EQ(pair.server().send_stream(server_control, true, control.data(), control.size(), false),
                  http3_send_result::accepted);
        EXPECT_FALSE(client.accepting_requests());
        EXPECT_FALSE(pair.client().connected());
    }
    {
        http3_memory_pair pair;
        http3_client client(pair.client());
        client.start();
        const auto control = control_stream(
                {http3_frame_codec::encode_settings(http3_settings{}), http3_frame_codec::encode_goaway(0)});
        const uint64_t server_control = pair.server().open_unidirectional();
        pair.server().set_receive_handler([&](uint64_t, bool unidirectional, const byte_t*, size_t, bool fin) {
            if (!unidirectional && fin) {
                static_cast<void>(
                        pair.server().send_stream(server_control, true, control.data(), control.size(), false));
            }
        });
        http3_client::response_sink sink;
        sink.on_headers = [](const http3_client_response&) { return true; };
        const auto result =
                client.request_stream(make_request("/goaway"), milliseconds(500), milliseconds(500), 1_KB, sink);
        EXPECT_EQ(result.stream_completion, http_stream_completion::failed);
        EXPECT_TRUE(result.request_unprocessed);
        EXPECT_FALSE(result.is_success());
    }
}

TEST(Http3ClientExtra, RejectsInvalidStreamsAndMalformedResponseFrames) {
    const auto install = [](http3_memory_pair& pair, function<void(uint64_t)> send) {
        pair.server().set_receive_handler(
                [&pair, send = move(send)](uint64_t id, bool unidirectional, const byte_t*, size_t, bool fin) {
                    if (!unidirectional && fin) {
                        send(id);
                    }
                });
    };
    {
        http3_memory_pair pair;
        http3_client client(pair.client());
        client.start();
        const byte_t byte = 0;
        ASSERT_EQ(pair.server().send_stream(3, false, &byte, 1, false), http3_send_result::accepted);
        EXPECT_FALSE(pair.client().connected());
    }
    {
        http3_memory_pair pair;
        http3_client client(pair.client());
        client.start();
        const byte_t byte = 0;
        ASSERT_EQ(pair.server().send_stream(4, false, &byte, 1, false), http3_send_result::accepted);
        EXPECT_TRUE(pair.client().connected());
        EXPECT_TRUE(client.accepting_requests());
    }
    {
        http3_memory_pair pair;
        install(pair, [&](uint64_t id) {
            const byte_t byte = 0x01;
            static_cast<void>(pair.server().send_stream(id, false, &byte, 1, false));
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/incomplete-header"), milliseconds(50)), http_exception);
    }
    {
        http3_memory_pair pair;
        install(pair, [&](uint64_t id) {
            const auto frame = http3_frame_codec::encode_data("x");
            static_cast<void>(pair.server().send_stream(id, false, frame.data(), frame.size(), true));
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/data-before-headers"), milliseconds(200)), http_exception);
    }
    {
        http3_memory_pair pair;
        install(pair, [&](uint64_t id) {
            const string payload(70000, 'x');
            const auto frame = http3_frame_codec::encode(http3_frame_type::headers, payload.view());
            static_cast<void>(pair.server().send_stream(id, false, frame.data(), frame.size(), true));
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/oversized-headers"), milliseconds(200)), http_exception);
    }
    {
        http3_memory_pair pair;
        install(pair, [&](uint64_t id) {
            const auto frame = http3_frame_codec::encode(http3_frame_type::push_promise, string_view());
            static_cast<void>(pair.server().send_stream(id, false, frame.data(), frame.size(), true));
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/push-promise"), milliseconds(200)), http_exception);
        EXPECT_FALSE(pair.client().connected());
    }
    {
        http3_memory_pair pair;
        install(pair, [&](uint64_t id) {
            const auto frame = http3_frame_codec::encode(http3_frame_type::settings, string_view());
            static_cast<void>(pair.server().send_stream(id, false, frame.data(), frame.size(), true));
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/settings-frame"), milliseconds(200)), http_exception);
        EXPECT_FALSE(pair.client().connected());
    }
    {
        http3_memory_pair pair;
        http3_message_codec codec;
        install(pair, [&](uint64_t id) {
            const auto encoded = codec.encode_response(id, 200, {}, "body", true);
            ASSERT_GT(encoded.stream_data.size(), 3u);
            static_cast<void>(pair.server().send_stream(id, false, encoded.stream_data.data(), 3, false));
            static_cast<void>(pair.server().send_stream(id, false, encoded.stream_data.data() + 3,
                                                        encoded.stream_data.size() - 3, true));
        });
        http3_client client(pair.client());
        const auto response = client.request(make_request("/split-headers"), milliseconds(500));
        EXPECT_EQ(response.status, 200u);
        EXPECT_EQ(response.body, "body");
    }
    {
        http3_memory_pair pair;
        http3_message_codec codec;
        install(pair, [&](uint64_t id) {
            const auto head = codec.encode_response(id, 200, {}, "", false);
            static_cast<void>(
                    pair.server().send_stream(id, false, head.stream_data.data(), head.stream_data.size(), false));
            const auto trailers = codec.encoder().encode({{"x-check", "1"}}, id);
            const auto frame = http3_frame_codec::encode(
                    http3_frame_type::headers, string_view(reinterpret_cast<const char*>(trailers.field_section.data()),
                                                           trailers.field_section.size()));
            static_cast<void>(pair.server().send_stream(id, false, frame.data(), frame.size(), false));
            static_cast<void>(pair.server().send_stream(id, false, frame.data(), frame.size(), true));
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/extra-headers"), milliseconds(200)), http_exception);
    }
    {
        http3_memory_pair pair;
        install(pair, [&](uint64_t id) {
            const char section[] = {0x00};
            const auto frame = http3_frame_codec::encode(http3_frame_type::headers, string_view(section, 1));
            static_cast<void>(pair.server().send_stream(id, false, frame.data(), frame.size(), true));
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/qpack-failure"), milliseconds(200)), http_exception);
        EXPECT_FALSE(pair.client().connected());
    }
    {
        http3_memory_pair pair;
        http3_message_codec codec;
        install(pair, [&](uint64_t id) {
            const auto encoded = codec.encoder().encode({{":status", "999"}}, id);
            const auto frame = http3_frame_codec::encode(
                    http3_frame_type::headers, string_view(reinterpret_cast<const char*>(encoded.field_section.data()),
                                                           encoded.field_section.size()));
            static_cast<void>(pair.server().send_stream(id, false, frame.data(), frame.size(), true));
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/invalid-status"), milliseconds(200)), http_exception);
        EXPECT_TRUE(pair.client().connected());
    }
    {
        http3_memory_pair pair;
        http3_message_codec codec;
        install(pair, [&](uint64_t id) {
            const auto head = codec.encode_response(id, 200, {}, "", false);
            static_cast<void>(
                    pair.server().send_stream(id, false, head.stream_data.data(), head.stream_data.size(), false));
            const char section[] = {0x00};
            const auto frame = http3_frame_codec::encode(http3_frame_type::headers, string_view(section, 1));
            static_cast<void>(pair.server().send_stream(id, false, frame.data(), frame.size(), true));
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/bad-trailer-qpack"), milliseconds(200)), http_exception);
        EXPECT_FALSE(pair.client().connected());
    }
    {
        http3_memory_pair pair;
        http3_message_codec codec;
        install(pair, [&](uint64_t id) {
            const auto head = codec.encode_response(id, 200, {}, "", false);
            static_cast<void>(
                    pair.server().send_stream(id, false, head.stream_data.data(), head.stream_data.size(), false));
            const auto trailers = codec.encoder().encode({{"host", "x"}}, id);
            const auto frame = http3_frame_codec::encode(
                    http3_frame_type::headers, string_view(reinterpret_cast<const char*>(trailers.field_section.data()),
                                                           trailers.field_section.size()));
            static_cast<void>(pair.server().send_stream(id, false, frame.data(), frame.size(), true));
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/bad-trailer"), milliseconds(200)), http_exception);
        EXPECT_TRUE(pair.client().connected());
    }
}

TEST(Http3ClientExtra, StreamingConsumerQueueLimitFailsExchange) {
    http3_memory_pair pair;
    http3_message_codec codec;
    const string chunk(200 * 1024, 'x');
    const string tail(50 * 1024, 'y');
    pair.server().set_receive_handler([&](uint64_t id, bool unidirectional, const byte_t*, size_t, bool fin) {
        if (unidirectional || !fin) {
            return;
        }
        const auto head = codec.encode_response(id, 200, {}, "", false);
        ASSERT_EQ(pair.server().send_stream(id, false, head.stream_data.data(), head.stream_data.size(), false),
                  http3_send_result::accepted);
        const auto data = http3_frame_codec::encode_data(chunk.view());
        for (int i = 0; i < 5; ++i) {
            ASSERT_EQ(pair.server().send_stream(id, false, data.data(), data.size(), false),
                      http3_send_result::accepted);
            pair.client().consume_stream_data(id, chunk.size());
        }
        const auto last = http3_frame_codec::encode_data(tail.view());
        ASSERT_EQ(pair.server().send_stream(id, false, last.data(), last.size(), false), http3_send_result::accepted);
    });
    http3_client client(pair.client());
    http3_client::response_sink sink;
    sink.on_headers = [](const http3_client_response&) { return true; };
    const auto result =
            client.request_stream(make_request("/queue-limit"), milliseconds(1000), milliseconds(1000), 2_MB, sink);
    EXPECT_EQ(result.stream_completion, http_stream_completion::failed);
    EXPECT_FALSE(result.stream_error.empty());
}

TEST(Http3ClientExtra, SendFailuresTimeoutsCancellationAndProducerErrors) {
    {
        scripted_http3_transport transport;
        transport.send_results = {http3_send_result::accepted, http3_send_result::would_block};
        transport.default_send_result = http3_send_result::would_block;
        http3_client client(transport);
        EXPECT_THROW(ignore = client.request(make_request("/would-block"), milliseconds(20)), http_exception);
    }
    {
        scripted_http3_transport transport;
        transport.send_results = {http3_send_result::accepted, http3_send_result::failed};
        transport.default_send_result = http3_send_result::failed;
        http3_client client(transport);
        EXPECT_THROW(ignore = client.request(make_request("/headers-failed"), milliseconds(50)), http_exception);
    }
    {
        scripted_http3_transport transport;
        transport.send_results = {http3_send_result::accepted, http3_send_result::accepted, http3_send_result::accepted,
                                  http3_send_result::failed};
        http3_client client(transport);
        EXPECT_THROW(ignore = client.request(make_request("/final-send", "POST", "abc"), milliseconds(50)),
                     http_exception);
    }
    {
        scripted_http3_transport transport;
        http3_client client(transport);
        auto request = make_request("/conflict", "POST", "body");
        request.stream_body = [](http_client_request::body_writer) {};
        http3_client::response_sink sink;
        sink.on_headers = [](const http3_client_response&) { return true; };
        const auto result = client.request_stream(request, milliseconds(100), milliseconds(100), 1_KB, sink);
        EXPECT_EQ(result.stream_completion, http_stream_completion::failed);
        EXPECT_TRUE(result.stream_error.contains("mutually exclusive"));
    }
    {
        scripted_http3_transport transport;
        http3_client client(transport);
        auto request = make_request("/producer-failure", "POST");
        request.stream_body = [](http_client_request::body_writer) {
            NEFORCE_THROW_EXCEPTION(http_exception("producer failed"));
        };
        http3_client::response_sink sink;
        sink.on_headers = [](const http3_client_response&) { return true; };
        const auto result = client.request_stream(request, milliseconds(100), milliseconds(100), 1_KB, sink);
        EXPECT_EQ(result.stream_completion, http_stream_completion::failed);
        EXPECT_TRUE(result.stream_error.contains("body producer failed"));
    }
    {
        scripted_http3_transport transport;
        http3_client client(transport);
        http3_client::response_sink sink;
        sink.cancelled = []() { return true; };
        const auto result = client.request_stream(make_request("/cancel-before-send"), milliseconds(100),
                                                  milliseconds(100), 1_KB, sink);
        EXPECT_EQ(result.stream_completion, http_stream_completion::cancelled);
        EXPECT_FALSE(result.stream_error.empty());
    }
}

TEST(Http3ClientExtra, CancellationWhileWaitingAndTransportClose) {
    {
        http3_memory_pair pair;
        bool cancel = false;
        pair.server().set_receive_handler([&](uint64_t, bool unidirectional, const byte_t*, size_t, bool fin) {
            if (!unidirectional && fin) {
                cancel = true;
            }
        });
        http3_client client(pair.client());
        http3_client::response_sink sink;
        sink.cancelled = [&cancel]() { return cancel; };
        const auto result =
                client.request_stream(make_request("/cancel-wait"), milliseconds(500), milliseconds(500), 1_KB, sink);
        EXPECT_EQ(result.stream_completion, http_stream_completion::cancelled);
        EXPECT_FALSE(result.stream_error.empty());
    }
    {
        http3_memory_pair pair;
        pair.server().set_receive_handler([&](uint64_t, bool unidirectional, const byte_t*, size_t, bool fin) {
            if (!unidirectional && fin) {
                pair.client().close_connection(http3_error::no_error);
            }
        });
        http3_client client(pair.client());
        EXPECT_THROW(ignore = client.request(make_request("/closed-during-request"), milliseconds(200)),
                     http_exception);
    }
}

TEST(Http3ClientExtra, StreamingCallbacksCanCancelExchange) {
    {
        http3_memory_pair pair;
        http3_message_codec codec;
        pair.server().set_receive_handler([&](uint64_t id, bool unidirectional, const byte_t*, size_t, bool fin) {
            if (unidirectional || !fin) {
                return;
            }
            const auto encoded = codec.encode_response(id, 200, {}, "abc", true);
            static_cast<void>(
                    pair.server().send_stream(id, false, encoded.stream_data.data(), encoded.stream_data.size(), true));
        });
        http3_client client(pair.client());
        http3_client::response_sink sink;
        sink.on_headers = [](const http3_client_response&) { return false; };
        const auto result = client.request_stream(make_request("/headers-cancel"), milliseconds(500), milliseconds(500),
                                                  1_KB, sink);
        EXPECT_EQ(result.stream_completion, http_stream_completion::cancelled);
        EXPECT_FALSE(result.stream_error.empty());
    }
    {
        http3_memory_pair pair;
        http3_message_codec codec;
        pair.server().set_receive_handler([&](uint64_t id, bool unidirectional, const byte_t*, size_t, bool fin) {
            if (unidirectional || !fin) {
                return;
            }
            const auto encoded = codec.encode_response(id, 200, {}, "abc", true);
            static_cast<void>(
                    pair.server().send_stream(id, false, encoded.stream_data.data(), encoded.stream_data.size(), true));
        });
        http3_client client(pair.client());
        http3_client::response_sink sink;
        bool saw_headers = false;
        sink.on_headers = [&saw_headers](const http3_client_response&) {
            saw_headers = true;
            return true;
        };
        sink.on_data = [](string_view) { return false; };
        const auto result =
                client.request_stream(make_request("/data-cancel"), milliseconds(500), milliseconds(500), 1_KB, sink);
        EXPECT_TRUE(saw_headers);
        EXPECT_EQ(result.stream_completion, http_stream_completion::cancelled);
        EXPECT_FALSE(result.stream_error.empty());
    }
}

TEST(Http3ClientExtra, OpenBidirectionalFailureMapsToException) {
    scripted_http3_transport transport;
    transport.fail_open_bidirectional = true;
    http3_client client(transport);
    EXPECT_THROW(ignore = client.request(make_request("/open-failed"), milliseconds(100)), http_exception);
}

TEST(Http3ClientExtra, RejectedRequestWhenPeerAlreadyFailed) {
    scripted_http3_transport transport;
    const auto control =
            control_stream({http3_frame_codec::encode_settings(http3_settings{}), http3_frame_codec::encode_goaway(0)});
    transport.on_open_bidirectional = [&transport, &control] {
        transport.deliver(3, true, control.data(), control.size(), false);
    };
    http3_client client(transport);
    http3_client::response_sink sink;
    sink.on_headers = [](const http3_client_response&) { return true; };
    const auto result =
            client.request_stream(make_request("/rejected"), milliseconds(100), milliseconds(100), 1_KB, sink);
    EXPECT_EQ(result.stream_completion, http_stream_completion::failed);
    EXPECT_TRUE(result.request_unprocessed);
    EXPECT_FALSE(result.is_success());
}

TEST(Http3ClientExtra, StreamBodyProducerWritesRequestChunks) {
    http3_memory_pair pair;
    http_router router;
    string received;
    router.post("/stream", [&](http_request& request, http_response& response) {
        received = request.body;
        response.status = http_status::ok;
        response.body = request.body;
    });
    http3_server server(pair.server(), router);
    server.start();
    http3_client client(pair.client());
    auto request = make_request("/stream", "POST");
    request.stream_body = [](http_client_request::body_writer write) {
        static_cast<void>(write("chunk-1"));
        static_cast<void>(write("chunk-2"));
    };
    const auto response = client.request(request, milliseconds(1000));
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "chunk-1chunk-2");
    EXPECT_EQ(received, "chunk-1chunk-2");
}

TEST(Http3ClientExtra, AcceptsResponseHeadersAtExactFrameLimit) {
    constexpr size_t limit = 64 * 1024;
    const auto encode_section = [](const size_t padding) {
        http3_message_codec codec;
        codec.encoder().set_huffman_enabled(false);
        vector<qpack_field> fields;
        fields.push_back({":status", "200"});
        fields.push_back({"x-pad", string(padding, 'a')});
        return codec.encoder().encode(fields, 0);
    };
    size_t padding = limit;
    auto section = encode_section(padding);
    for (int attempt = 0; attempt < 8 && section.field_section.size() != limit; ++attempt) {
        if (section.field_section.size() > limit) {
            padding -= section.field_section.size() - limit;
        } else {
            padding += limit - section.field_section.size();
        }
        section = encode_section(padding);
    }
    ASSERT_EQ(section.field_section.size(), limit);
    const auto frame = http3_frame_codec::encode(
            http3_frame_type::headers,
            string_view(reinterpret_cast<const char*>(section.field_section.data()), section.field_section.size()));

    http3_memory_pair pair;
    bool responded = false;
    pair.server().set_receive_handler(
            [&](const uint64_t stream_id, const bool unidirectional, const byte_t*, const size_t, const bool fin) {
                if (unidirectional || !fin || responded) {
                    return;
                }
                responded = true;
                static_cast<void>(pair.server().send_stream(stream_id, false, frame.data(), frame.size(), true));
            });
    http3_client client(pair.client());
    const auto response = client.request(make_request("/exact-headers"), milliseconds(1000));
    EXPECT_TRUE(responded);
    EXPECT_EQ(response.status, 200u);
    EXPECT_TRUE(response.body.empty());
}

TEST(Http3ClientExtra, AcceptsContinueStatusBeforeFinalResponse) {
    http3_memory_pair pair;
    bool responded = false;
    pair.server().set_receive_handler(
            [&](const uint64_t stream_id, const bool unidirectional, const byte_t*, const size_t, const bool fin) {
                if (unidirectional || !fin || responded) {
                    return;
                }
                responded = true;
                http3_message_codec codec;
                const auto informational = codec.encode_response(stream_id, 100, {}, "", true);
                const auto final = codec.encode_response(stream_id, 200, {}, "ok", true);
                static_cast<void>(pair.server().send_stream(stream_id, false, informational.stream_data.data(),
                                                            informational.stream_data.size(), false));
                static_cast<void>(pair.server().send_stream(stream_id, false, final.stream_data.data(),
                                                            final.stream_data.size(), true));
            });
    http3_client client(pair.client());
    const auto response = client.request(make_request("/continue"), milliseconds(1000));
    EXPECT_TRUE(responded);
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "ok");
}

TEST(Http3ClientExtra, AcceptsStreamingChunkAtExactQueueLimit) {
    http3_memory_pair pair;
    const string chunk(64 * 1024, 'q');
    bool responded = false;
    pair.server().set_receive_handler([&](const uint64_t stream_id, const bool unidirectional, const byte_t*,
                                          const size_t, const bool fin) {
        if (unidirectional || !fin || responded) {
            return;
        }
        responded = true;
        http3_message_codec codec;
        const auto head = codec.encode_response(stream_id, 200, {}, "", true);
        const auto data = http3_frame_codec::encode_data(chunk.view());
        static_cast<void>(
                pair.server().send_stream(stream_id, false, head.stream_data.data(), head.stream_data.size(), false));
        for (int index = 0; index < 16; ++index) {
            static_cast<void>(pair.server().send_stream(stream_id, false, data.data(), data.size(), index == 15));
            pair.client().consume_stream_data(stream_id, chunk.size());
        }
    });
    http3_client client(pair.client());
    http3_client::response_sink sink;
    sink.on_headers = [](const http3_client_response&) { return true; };
    size_t received = 0;
    sink.on_data = [&](const string_view bytes) {
        received += bytes.size();
        return true;
    };
    const auto result =
            client.request_stream(make_request("/queue-boundary"), milliseconds(1000), milliseconds(1000), 2_MB, sink);
    EXPECT_EQ(result.stream_completion, http_stream_completion::complete);
    EXPECT_EQ(received, chunk.size() * 16);
}

TEST(Http3ClientExtra, IsSuccessStatusAndCompletionBoundaries) {
    http3_client_response response;
    response.status = 199;
    EXPECT_FALSE(response.is_success());
    response.status = 200;
    EXPECT_TRUE(response.is_success());
    response.status = 299;
    EXPECT_TRUE(response.is_success());
    response.status = 300;
    EXPECT_FALSE(response.is_success());
    response.status = 204;
    response.stream_completion = http_stream_completion::complete;
    EXPECT_TRUE(response.is_success());
    response.stream_completion = http_stream_completion::failed;
    EXPECT_FALSE(response.is_success());
}
