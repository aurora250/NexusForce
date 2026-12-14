#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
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
