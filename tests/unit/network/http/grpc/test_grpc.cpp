#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/network/http/grpc/grpc.hpp>
#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/ssl/ssl_acceptor.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::decoded_frame;
using neforce::test::handshake;
using neforce::test::make_data_frame;
using neforce::test::make_headers_frame;
using neforce::test::resolve_test_certificate;
using neforce::test::split_frames;

namespace {
    grpc_message make_message(const string& text, bool compressed = false) {
        grpc_message msg;
        msg.payload.assign(reinterpret_cast<const byte_t*>(text.data()),
                           reinterpret_cast<const byte_t*>(text.data()) + text.size());
        msg.compressed = compressed;
        return msg;
    }

    string message_text(const grpc_message& msg) {
        return string(reinterpret_cast<const char*>(msg.payload.data()), msg.payload.size());
    }

    vector<hpack_header_field> request_headers(const string_view method, const string_view path) {
        vector<hpack_header_field> headers;
        headers.push_back({":method", string(method)});
        headers.push_back({":scheme", "https"});
        headers.push_back({":path", string(path)});
        headers.push_back({":authority", "example.com"});
        headers.push_back({"content-type", "application/grpc"});
        headers.push_back({"te", "trailers"});
        headers.push_back({"grpc-accept-encoding", "identity, gzip"});
        return headers;
    }

    vector<hpack_header_field> decode_header_block(const byte_vector& block) {
        hpack_decoder decoder;
        hpack_error error = hpack_error::none;
        vector<hpack_header_field> fields;
        if (!decoder.decode(block.data(), block.size(), fields, error)) {
            return {};
        }
        return fields;
    }

    string header_value(const vector<hpack_header_field>& fields, const string_view name) {
        for (const auto& field: fields) {
            if (field.name.view() == name) {
                return field.value;
            }
        }
        return {};
    }

    struct connection_harness {
        reactor ctx;
        byte_vector output;
        shared_ptr<http2_connection> conn;

        connection_harness() {
            conn = make_shared<http2_connection>(ctx);
            conn->set_output_sink([this](const byte_t* data, size_t len) {
                if (data != nullptr && len > 0) {
                    output.insert(output.end(), data, data + len);
                }
            });
        }

        void start() { conn->start(); }

        void feed(const byte_vector& bytes) { conn->process_input(bytes.data(), bytes.size()); }

        void feed_handshake() { feed(handshake()); }

        void feed_grpc_headers(const uint32_t stream_id, const bool end_stream = false,
                               const char* encoding = nullptr) {
            auto headers = request_headers("POST", "/test.Service/Method");
            if (encoding != nullptr) {
                headers.push_back({"grpc-encoding", string(encoding)});
            }
            feed(make_headers_frame(stream_id, headers, end_stream));
        }

        vector<decoded_frame> take_frames() {
            auto frames = split_frames(output);
            output.clear();
            return frames;
        }
    };

    http_request make_unary_request(const grpc_message& message, const char* accept_encoding = nullptr,
                                    const char* encoding = nullptr) {
        http_request request;
        request.method = http_method::POST();
        request.path = "/test.Service/Method";
        request.set_header("content-type", "application/grpc");
        request.set_header("te", "trailers");
        if (accept_encoding != nullptr) {
            request.set_header("grpc-accept-encoding", accept_encoding);
        }
        if (encoding != nullptr) {
            request.set_header("grpc-encoding", encoding);
        }
        const auto frame = grpc_framer::encode(message);
        request.body.assign(reinterpret_cast<const char*>(frame.data()), frame.size());
        return request;
    }

    vector<grpc_message> decode_body(const string& body) {
        vector<grpc_message> messages;
        grpc_framer framer;
        if (framer.decode(reinterpret_cast<const byte_t*>(body.data()), body.size(), messages) < 0) {
            return {};
        }
        return messages;
    }

    byte_vector concat_data_frames(const vector<decoded_frame>& frames, const uint32_t stream_id) {
        byte_vector data;
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::data && frame.stream_id == stream_id) {
                data.insert(data.end(), frame.payload.begin(), frame.payload.end());
            }
        }
        return data;
    }

    struct grpc_test_server_options {
        grpc_compression request_compression{grpc_compression::identity};
        grpc_compression response_compression{grpc_compression::identity};
        byte_size initial_window_size{http2_default_initial_window_size};
        grpc_status finish_status{grpc_status::ok};
        string finish_message;
        int reset_after_messages{0};
        milliseconds response_delay{0};
        string response_prefix{"aggregate"};
        bool raw_response{false};
        uint16_t raw_http_status{200};
        string raw_content_type{"application/grpc"};
        string raw_encoding;
        string raw_grpc_status{"0"};
        string raw_grpc_message;
        bool raw_omit_grpc_status{false};
        string raw_body;
    };

    class grpc_test_tls_server {
    public:
        grpc_test_tls_server(const path& cert, const path& key, grpc_test_server_options options) :
        options_(move(options)) {
            ssl_context ctx(ssl_method::tls_server);
            if (!ctx.load_certificate(cert, key)) {
                NEFORCE_THROW_EXCEPTION(http_exception("failed to load gRPC test certificate"));
            }
            ctx.set_alpn_protos({"h2"});
            acceptor_.set_ssl_context(move(ctx));
            acceptor_.open(ip_address::loopback());
            const auto bound = acceptor_.local_endpoint();
            if (bound.has_value()) {
                port_ = bound->port();
            }
            worker_ = thread([this] { run(); });
        }

        ~grpc_test_tls_server() { join(); }

        NEFORCE_NODISCARD ports port() const noexcept { return port_; }

        void join() {
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        NEFORCE_NODISCARD const vector<string>& received() const noexcept { return received_; }

        NEFORCE_NODISCARD size_t max_data_frame_size() const noexcept { return max_data_frame_size_; }

        NEFORCE_NODISCARD const string& error() const noexcept { return error_; }

    private:
        void run() {
            try {
                ssl_socket socket = acceptor_.accept_ssl();
                socket.set_receive_timeout(milliseconds(8000));

                reactor ctx;
                http2_connection connection(ctx);
                connection.local_settings().set(http2_settings_id::initial_window_size,
                                                static_cast<uint32_t>(options_.initial_window_size.bytes()));
                connection.set_output_sink([&socket](const byte_t* data, size_t len) {
                    if (data != nullptr && len > 0) {
                        socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(data), len));
                    }
                });
                connection.start();

                unique_ptr<grpc_client_stream_session> session;
                if (options_.raw_response) {
                    connection.set_data_handler(
                            [this, &connection](uint32_t stream_id, const byte_t* data, size_t len, bool end_stream) {
                                if (stream_id != 1u) {
                                    return;
                                }
                                if (len > max_data_frame_size_) {
                                    max_data_frame_size_ = len;
                                }
                                if (!end_stream) {
                                    return;
                                }
                                vector<hpack_header_field> headers;
                                headers.push_back({":status", to_string(options_.raw_http_status)});
                                if (!options_.raw_content_type.empty()) {
                                    headers.push_back({"content-type", options_.raw_content_type});
                                }
                                if (!options_.raw_encoding.empty()) {
                                    headers.push_back({"grpc-encoding", options_.raw_encoding});
                                }
                                connection.send_headers(1u, headers, false);
                                if (!options_.raw_body.empty()) {
                                    connection.send_data(
                                            1u, string_view(options_.raw_body.data(), options_.raw_body.size()), false);
                                }
                                vector<hpack_header_field> trailers;
                                if (!options_.raw_omit_grpc_status) {
                                    trailers.push_back({"grpc-status", options_.raw_grpc_status});
                                }
                                if (!options_.raw_grpc_message.empty()) {
                                    trailers.push_back({"grpc-message", options_.raw_grpc_message});
                                }
                                connection.send_trailers(1u, trailers);
                            },
                            false);
                } else {
                    session = make_unique<grpc_client_stream_session>(
                            connection, 1u, string(grpc_handler::compression_name(options_.request_compression)),
                            options_.response_compression);
                    auto* session_ptr = session.get();
                    session->set_message_handler([this, &connection](const grpc_message& message, bool) {
                        received_.push_back(message_text(message));
                        if (options_.reset_after_messages > 0 &&
                            received_.size() == static_cast<size_t>(options_.reset_after_messages)) {
                            connection.send_rst_stream(1u, http2_error::cancel);
                        }
                    });
                    session->set_finish_status(options_.finish_status, options_.finish_message);
                    if (options_.finish_status == grpc_status::ok) {
                        session->set_response_provider([this] {
                            return make_message(options_.response_prefix + "-" +
                                                to_string(static_cast<uint32_t>(received_.size())));
                        });
                    }
                    connection.set_data_handler(
                            [this, session_ptr](uint32_t stream_id, const byte_t* data, size_t len, bool end_stream) {
                                if (stream_id != 1u) {
                                    return;
                                }
                                if (len > max_data_frame_size_) {
                                    max_data_frame_size_ = len;
                                }
                                if (end_stream && options_.response_delay > milliseconds(0)) {
                                    this_thread::sleep_for_ms(static_cast<uint32_t>(options_.response_delay.count()));
                                }
                                static_cast<void>(session_ptr->process(data, len, end_stream));
                            },
                            false);
                }

                char buffer[16384];
                for (;;) {
                    const ssize_t received = socket.receive(buffer, sizeof(buffer));
                    if (received <= 0) {
                        break;
                    }
                    connection.process_input(reinterpret_cast<const byte_t*>(buffer), static_cast<size_t>(received));
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& e) {
                error_ = e.what();
            } catch (...) {
                error_ = "unknown error";
            }
        }

        ssl_acceptor acceptor_;
        ports port_{0u};
        grpc_test_server_options options_;
        thread worker_;
        vector<string> received_;
        size_t max_data_frame_size_{0};
        string error_;
    };

    string stream_trailer(const vector<decoded_frame>& frames, const string_view name) {
        string value;
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::headers && frame.stream_id == 1u &&
                (frame.flags & http2_flag::end_stream) != http2_flag::none) {
                const string found = header_value(decode_header_block(frame.payload), name);
                if (!found.empty()) {
                    value = found;
                }
            }
        }
        return value;
    }
} // namespace


TEST(GrpcCompressionTest, SupportsIdentityAndGzip) {
    EXPECT_TRUE(grpc_handler::compression_supported(""));
    EXPECT_TRUE(grpc_handler::compression_supported("identity"));
    EXPECT_TRUE(grpc_handler::compression_supported("IDENTITY"));
#ifdef NEFORCE_SUPPORT_ZLIB
    EXPECT_TRUE(grpc_handler::compression_supported("gzip"));
    EXPECT_TRUE(grpc_handler::compression_supported("GZip"));
#else
    EXPECT_FALSE(grpc_handler::compression_supported("gzip"));
#endif
    EXPECT_FALSE(grpc_handler::compression_supported("br"));
}

TEST(GrpcCompressionTest, IdentityLeavesPayloadUntouched) {
    const grpc_message input = make_message("identity");
    const grpc_message compressed = grpc_handler::compress_message(input, grpc_compression::identity);
    EXPECT_FALSE(compressed.compressed);
    EXPECT_EQ(compressed.payload, input.payload);

    const grpc_message decoded = grpc_handler::decompress_message(compressed, "identity");
    EXPECT_FALSE(decoded.compressed);
    EXPECT_EQ(decoded.payload, input.payload);
}

TEST(GrpcCompressionTest, RejectsCompressingAnAlreadyCompressedMessage) {
    grpc_message already;
    already.compressed = true;
    already.payload = {static_cast<byte_t>(0x1f), static_cast<byte_t>(0x8b)};
    EXPECT_THROW(static_cast<void>(grpc_handler::compress_message(already, grpc_compression::identity)), exception);
    EXPECT_THROW(static_cast<void>(grpc_handler::compress_message(already, grpc_compression::gzip)), exception);
}

TEST(GrpcCompressionTest, RejectsCompressedFlagWithoutNegotiatedEncoding) {
    http_request request;
    grpc_message message;
    message.compressed = true;

    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::internal);

    request.set_header("grpc-encoding", "identity");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::internal);

    request.set_header("grpc-encoding", "br");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::unimplemented);

    request.set_header("grpc-encoding", "gzip");
#ifdef NEFORCE_SUPPORT_ZLIB
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::ok);
#else
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::unimplemented);
#endif

    message.compressed = false;
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::ok);
}

TEST(GrpcCompressionTest, NegotiatesAcceptEncoding) {
    EXPECT_TRUE(grpc_handler::accepts_encoding("", grpc_compression::identity));
    EXPECT_TRUE(grpc_handler::accepts_encoding("identity", grpc_compression::identity));
#ifdef NEFORCE_SUPPORT_ZLIB
    EXPECT_TRUE(grpc_handler::accepts_encoding("identity, gzip", grpc_compression::gzip));
    EXPECT_TRUE(grpc_handler::accepts_encoding("GZIP", grpc_compression::gzip));
    EXPECT_FALSE(grpc_handler::accepts_encoding("identity", grpc_compression::gzip));
    EXPECT_FALSE(grpc_handler::accepts_encoding("deflate, br", grpc_compression::gzip));
#else
    EXPECT_FALSE(grpc_handler::accepts_encoding("gzip", grpc_compression::gzip));
#endif
}

#ifdef NEFORCE_SUPPORT_ZLIB
TEST(GrpcCompressionTest, GzipRoundTripsPayload) {
    const grpc_message input = make_message(string(4096, 'x'));
    const grpc_message compressed = grpc_handler::compress_message(input, grpc_compression::gzip);
    ASSERT_TRUE(compressed.compressed);
    EXPECT_LT(compressed.payload.size(), input.payload.size());
    ASSERT_GE(compressed.payload.size(), 2u);
    EXPECT_EQ(compressed.payload[0], static_cast<byte_t>(0x1f));
    EXPECT_EQ(compressed.payload[1], static_cast<byte_t>(0x8b));

    const grpc_message decoded = grpc_handler::decompress_message(compressed, "gzip");
    EXPECT_FALSE(decoded.compressed);
    EXPECT_EQ(message_text(decoded), message_text(input));
}

TEST(GrpcCompressionTest, GzipRoundTripsEmptyPayload) {
    const grpc_message input;
    const grpc_message compressed = grpc_handler::compress_message(input, grpc_compression::gzip);
    ASSERT_TRUE(compressed.compressed);
    EXPECT_FALSE(compressed.payload.empty());

    const grpc_message decoded = grpc_handler::decompress_message(compressed, "gzip");
    EXPECT_FALSE(decoded.compressed);
    EXPECT_TRUE(decoded.payload.empty());
}

TEST(GrpcCompressionTest, CorruptGzipThrows) {
    grpc_message corrupt;
    corrupt.compressed = true;
    corrupt.payload = {static_cast<byte_t>(0x1f), static_cast<byte_t>(0x8b), static_cast<byte_t>(0x08),
                       static_cast<byte_t>(0x00), static_cast<byte_t>(0x00)};
    EXPECT_THROW(static_cast<void>(grpc_handler::decompress_message(corrupt, "gzip")), exception);
}
#endif

TEST(GrpcCompressionTest, DecompressRequiresMatchingEncoding) {
    grpc_message compressed;
    compressed.compressed = true;
    compressed.payload = {static_cast<byte_t>(0x1f), static_cast<byte_t>(0x8b)};
    EXPECT_THROW(static_cast<void>(grpc_handler::decompress_message(compressed, "")), exception);
    EXPECT_THROW(static_cast<void>(grpc_handler::decompress_message(compressed, "identity")), exception);
    EXPECT_THROW(static_cast<void>(grpc_handler::decompress_message(compressed, "br")), exception);
}

#ifdef NEFORCE_SUPPORT_ZLIB
TEST(GrpcCompressionTest, UnaryCompressesResponseWhenAccepted) {
    http_request request = make_unary_request(make_message("hello"), "identity, gzip");
    grpc_handler handler;
    handler.response_compression = grpc_compression::gzip;

    http_response response;
    handler.process_unary(request, response,
                          [](const grpc_message& incoming) { return make_message("echo:" + message_text(incoming)); });

    ASSERT_EQ(response.trailers["grpc-status"], "0");
    EXPECT_EQ(response.header("grpc-encoding"), "gzip");

    const auto messages = decode_body(response.body);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_TRUE(messages.front().compressed);
    const grpc_message decoded = grpc_handler::decompress_message(messages.front(), "gzip");
    EXPECT_EQ(message_text(decoded), "echo:hello");
}

TEST(GrpcCompressionTest, UnaryFallsBackToIdentityWhenNotAccepted) {
    http_request request = make_unary_request(make_message("hello"), "identity");
    grpc_handler handler;
    handler.response_compression = grpc_compression::gzip;

    http_response response;
    handler.process_unary(request, response,
                          [](const grpc_message& incoming) { return make_message("echo:" + message_text(incoming)); });

    EXPECT_EQ(response.trailers["grpc-status"], "0");
    EXPECT_TRUE(response.header("grpc-encoding").empty());

    const auto messages = decode_body(response.body);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_FALSE(messages.front().compressed);
    EXPECT_EQ(message_text(messages.front()), "echo:hello");
}

TEST(GrpcCompressionTest, UnaryDecompressesCompressedRequest) {
    const grpc_message compressed = grpc_handler::compress_message(make_message("hello"), grpc_compression::gzip);
    http_request request = make_unary_request(compressed, "identity, gzip", "gzip");

    grpc_handler handler;
    bool handler_saw_plaintext = false;
    http_response response;
    handler.process_unary(request, response, [&handler_saw_plaintext](const grpc_message& incoming) {
        handler_saw_plaintext = !incoming.compressed && message_text(incoming) == "hello";
        return make_message("ok");
    });

    EXPECT_TRUE(handler_saw_plaintext);
    EXPECT_EQ(response.trailers["grpc-status"], "0");
}
#endif

TEST(GrpcCompressionTest, UnaryRejectsCompressedFlagWithoutEncoding) {
    grpc_message message;
    message.compressed = true;
    message.payload = {static_cast<byte_t>(0x1f)};
    http_request request = make_unary_request(message);
    grpc_handler handler;
    http_response response;
    bool called = false;
    handler.process_unary(request, response, [&called](const grpc_message&) {
        called = true;
        return grpc_message{};
    });

    EXPECT_FALSE(called);
    EXPECT_EQ(response.trailers["grpc-status"], "13");
}

TEST(GrpcInterceptorTest, RunsInOrderAndCanShortCircuit) {
    grpc_interceptor_chain chain;
    vector<int> order;
    chain.add([&order](const grpc_message& req, grpc_message& res, const grpc_interceptor_chain::next& next) {
        order.push_back(1);
        const grpc_status status = next(req, res);
        order.push_back(2);
        return status;
    });
    chain.add([&order](const grpc_message& req, grpc_message& res, const grpc_interceptor_chain::next& next) {
        order.push_back(3);
        const grpc_status status = next(req, res);
        order.push_back(4);
        return status;
    });

    grpc_message response;
    EXPECT_EQ(chain.run(make_message("req"), response,
                        [](const grpc_message&, grpc_message& out) {
                            out = make_message("res");
                            return grpc_status::ok;
                        }),
              grpc_status::ok);
    EXPECT_EQ(order, (vector<int>{1, 3, 4, 2}));
    EXPECT_EQ(message_text(response), "res");

    grpc_interceptor_chain rejecting;
    rejecting.add([](const grpc_message&, grpc_message&, const grpc_interceptor_chain::next&) {
        return grpc_status::unauthenticated;
    });
    bool terminal_called = false;
    EXPECT_EQ(rejecting.run(make_message("req"), response,
                            [&terminal_called](const grpc_message&, grpc_message&) {
                                terminal_called = true;
                                return grpc_status::ok;
                            }),
              grpc_status::unauthenticated);
    EXPECT_FALSE(terminal_called);
}

TEST(GrpcInterceptorTest, StreamChainRunsInOrder) {
    grpc_interceptor_chain chain;
    vector<int> order;
    chain.add_stream([&order](const grpc_message& req, const grpc_interceptor_chain::stream_next& next) {
        order.push_back(1);
        const grpc_status status = next(req);
        order.push_back(2);
        return status;
    });
    chain.add_stream([&order](const grpc_message& req, const grpc_interceptor_chain::stream_next& next) {
        order.push_back(3);
        const grpc_status status = next(req);
        order.push_back(4);
        return status;
    });

    EXPECT_EQ(chain.run_stream(make_message("req"),
                               [&order](const grpc_message&) {
                                   order.push_back(5);
                                   return grpc_status::ok;
                               }),
              grpc_status::ok);
    EXPECT_EQ(order, (vector<int>{1, 3, 5, 4, 2}));
    EXPECT_EQ(chain.stream_size(), 2u);
}

TEST(GrpcInterceptorTest, MapsExceptionsToStatus) {
    grpc_interceptor_chain chain;
    chain.add([](const grpc_message&, grpc_message&, const grpc_interceptor_chain::next&) -> grpc_status {
        throw grpc_exception(grpc_status::permission_denied, "denied");
    });

    grpc_message response;
    string error;
    EXPECT_EQ(chain.run(
                      make_message("req"), response, [](const grpc_message&, grpc_message&) { return grpc_status::ok; },
                      &error),
              grpc_status::permission_denied);
    EXPECT_EQ(error, "denied");

    grpc_interceptor_chain generic;
    generic.add([](const grpc_message&, grpc_message&, const grpc_interceptor_chain::next&) -> grpc_status {
        throw exception("boom");
    });
    error.clear();
    EXPECT_EQ(generic.run(
                      make_message("req"), response, [](const grpc_message&, grpc_message&) { return grpc_status::ok; },
                      &error),
              grpc_status::internal);
    EXPECT_EQ(error, "boom");
}

TEST(GrpcInterceptorTest, MapsTerminalExceptionToStatus) {
    grpc_interceptor_chain chain;
    grpc_message response;
    EXPECT_EQ(chain.run(make_message("req"), response,
                        [](const grpc_message&, grpc_message&) -> grpc_status {
                            throw grpc_exception(grpc_status::not_found, "gone");
                        }),
              grpc_status::not_found);
}

#ifdef NEFORCE_SUPPORT_ZLIB
TEST(GrpcInterceptorTest, UnaryHandlerDecompressesAndInvokesChain) {
    const grpc_message compressed = grpc_handler::compress_message(make_message("hello"), grpc_compression::gzip);
    http_request request = make_unary_request(compressed, "identity, gzip", "gzip");

    grpc_handler handler;
    bool intercepted = false;
    handler.interceptors().add(
            [&intercepted](const grpc_message& req, grpc_message& res, const grpc_interceptor_chain::next& next) {
                intercepted = true;
                EXPECT_EQ(message_text(req), "hello");
                return next(req, res);
            });

    http_response response;
    handler.process_unary(request, response,
                          [](const grpc_message& req) { return make_message("echo:" + message_text(req)); });

    EXPECT_TRUE(intercepted);
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "0");
    EXPECT_EQ(message_text(decode_body(response.body).front()), "echo:hello");
}
#endif

TEST(GrpcInterceptorTest, UnaryMapsInterceptorExceptionToTrailerStatus) {
    http_request request = make_unary_request(make_message("hello"));
    grpc_handler handler;
    handler.interceptors().add(
            [](const grpc_message&, grpc_message&, const grpc_interceptor_chain::next&) -> grpc_status {
                throw grpc_exception(grpc_status::permission_denied, "denied");
            });

    http_response response;
    bool called = false;
    handler.process_unary(request, response, [&called](const grpc_message&) {
        called = true;
        return grpc_message{};
    });

    EXPECT_FALSE(called);
    EXPECT_EQ(response.trailers["grpc-status"], "7");
    EXPECT_EQ(grpc_handler::decode_message(response.trailers["grpc-message"].view()), "denied");
}

TEST(GrpcInterceptorTest, AuthRejectsMissingAndAcceptsBearerToken) {
    http_request request = make_unary_request(make_message("hello"));

    grpc_handler handler;
    handler.interceptors().add(
            grpc_auth_interceptor(request, [](const string_view token) { return token == "secret"; }));

    http_response response;
    bool called = false;
    handler.process_unary(request, response, [&called](const grpc_message&) {
        called = true;
        return make_message("ok");
    });
    EXPECT_FALSE(called);
    EXPECT_EQ(response.trailers["grpc-status"], "16");

    request.set_header("authorization", "Bearer secret");
    http_response authorized;
    handler.process_unary(request, authorized, [&called](const grpc_message&) {
        called = true;
        return make_message("ok");
    });
    EXPECT_TRUE(called);
    EXPECT_EQ(authorized.trailers["grpc-status"], "0");
}

TEST(GrpcInterceptorTest, LoggingInterceptorEmitsBeginAndEnd) {
    http_request request = make_unary_request(make_message("hello"));
    vector<string> lines;
    grpc_handler handler;
    handler.interceptors().add(grpc_logging_interceptor([&lines](const string_view level, const string_view message) {
        EXPECT_EQ(level, "debug");
        lines.push_back(string(message));
    }));

    http_response response;
    handler.process_unary(request, response,
                          [](const grpc_message& incoming) { return make_message("echo:" + message_text(incoming)); });

    ASSERT_EQ(lines.size(), 2u);
    EXPECT_NE(lines[0].find("unary begin"), string::npos);
    EXPECT_NE(lines[1].find("status=0"), string::npos);
}

TEST(GrpcInterceptorTest, MetricsCountsSuccessAndFailure) {
    grpc_metrics_interceptor metrics;
    grpc_handler handler;
    handler.interceptors().add(metrics);

    http_request success_request = make_unary_request(make_message("hello"));
    http_request failure_request = make_unary_request(make_message("hello"));

    http_response success;
    handler.process_unary(success_request, success, [](const grpc_message&) { return make_message("ok"); });

    http_response failure;
    handler.process_unary(failure_request, failure, [](const grpc_message&) -> grpc_message {
        throw grpc_exception(grpc_status::not_found, "gone");
    });

    EXPECT_EQ(failure.trailers["grpc-status"], "5");
    const auto snapshot = metrics.snapshot();
    EXPECT_EQ(snapshot.calls, 2u);
    EXPECT_EQ(snapshot.failures, 1u);
}

TEST(GrpcServerStreamTest, AppliesSettingsAndInterceptors) {
    connection_harness harness;
    harness.start();
    harness.take_frames();

    grpc_interceptor_chain chain;
    vector<int> order;
    chain.add_stream([&order](const grpc_message& req, const grpc_interceptor_chain::stream_next& next) {
        order.push_back(1);
        const grpc_status status = next(req);
        order.push_back(2);
        return status;
    });
    chain.add_stream([&order](const grpc_message& req, const grpc_interceptor_chain::stream_next& next) {
        order.push_back(3);
        const grpc_status status = next(req);
        order.push_back(4);
        return status;
    });

    grpc_stream_settings settings;
    settings.grpc_accept_encoding = "identity, gzip";
    settings.response_encoding = grpc_compression::gzip;
    settings.interceptors = &chain;

    const auto request_frame = grpc_framer::encode(make_message("stream-request"));
    size_t streamed = 0;
    grpc_handler::process_server_stream(
            *harness.conn, 1, request_frame.data(), request_frame.size(),
            [&streamed](const grpc_message& request, const function<void(grpc_message)> sink) {
                EXPECT_EQ(message_text(request), "stream-request");
                sink(make_message("part-1"));
                sink(make_message("part-2"));
                ++streamed;
            },
            settings);

    EXPECT_EQ(order, (vector<int>{1, 3, 4, 2}));
    EXPECT_EQ(streamed, 1u);

    const auto frames = harness.take_frames();
    ASSERT_GE(frames.size(), 3u);
    EXPECT_EQ(frames.front().type, http2_frame_type::headers);
    const string encoding = header_value(decode_header_block(frames.front().payload), "grpc-encoding");
#ifdef NEFORCE_SUPPORT_ZLIB
    EXPECT_EQ(encoding, "gzip");
#else
    EXPECT_TRUE(encoding.empty());
#endif

    const auto data = concat_data_frames(frames, 1);
    const auto messages = decode_body(string(reinterpret_cast<const char*>(data.data()), data.size()));
    ASSERT_EQ(messages.size(), 2u);
#ifdef NEFORCE_SUPPORT_ZLIB
    EXPECT_TRUE(messages[0].compressed);
    EXPECT_EQ(message_text(grpc_handler::decompress_message(messages[0], "gzip")), "part-1");
    EXPECT_TRUE(messages[1].compressed);
    EXPECT_EQ(message_text(grpc_handler::decompress_message(messages[1], "gzip")), "part-2");
#else
    EXPECT_EQ(message_text(messages[0]), "part-1");
    EXPECT_EQ(message_text(messages[1]), "part-2");
#endif

    bool has_status = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::headers && frame.stream_id == 1 &&
            (frame.flags & http2_flag::end_stream) != http2_flag::none) {
            has_status = header_value(decode_header_block(frame.payload), "grpc-status") == "0";
        }
    }
    EXPECT_TRUE(has_status);
}

TEST(GrpcServerStreamTest, LegacySignatureStreamsUncompressed) {
    connection_harness harness;
    harness.start();
    harness.take_frames();

    const auto request_frame = grpc_framer::encode(make_message("legacy"));
    bool handler_called = false;
    grpc_handler::process_server_stream(
            *harness.conn, 1, request_frame.data(), request_frame.size(),
            [&handler_called](const grpc_message& request, const function<void(grpc_message)> sink) {
                handler_called = true;
                EXPECT_EQ(message_text(request), "legacy");
                sink(make_message("one"));
                sink(make_message("two"));
            });
    EXPECT_TRUE(handler_called);

    const auto frames = harness.take_frames();
    ASSERT_GE(frames.size(), 3u);
    EXPECT_TRUE(header_value(decode_header_block(frames.front().payload), "grpc-encoding").empty());

    const auto data = concat_data_frames(frames, 1);
    const auto messages = decode_body(string(reinterpret_cast<const char*>(data.data()), data.size()));
    ASSERT_EQ(messages.size(), 2u);
    EXPECT_FALSE(messages[0].compressed);
    EXPECT_EQ(message_text(messages[0]), "one");
    EXPECT_EQ(message_text(messages[1]), "two");
}

TEST(GrpcServerStreamTest, InterceptorExceptionMapsToTrailerStatus) {
    connection_harness harness;
    harness.start();
    harness.take_frames();

    grpc_interceptor_chain chain;
    chain.add_stream([](const grpc_message&, const grpc_interceptor_chain::stream_next&) -> grpc_status {
        throw grpc_exception(grpc_status::unauthenticated, "no token");
    });
    grpc_stream_settings settings;
    settings.interceptors = &chain;

    const auto request_frame = grpc_framer::encode(make_message("req"));
    bool handler_called = false;
    grpc_handler::process_server_stream(
            *harness.conn, 1, request_frame.data(), request_frame.size(),
            [&handler_called](const grpc_message&, const function<void(grpc_message)>) { handler_called = true; },
            settings);
    EXPECT_FALSE(handler_called);

    const auto frames = harness.take_frames();
    string status;
    string message;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::headers && frame.stream_id == 1 &&
            (frame.flags & http2_flag::end_stream) != http2_flag::none) {
            const auto trailers = decode_header_block(frame.payload);
            status = header_value(trailers, "grpc-status");
            message = header_value(trailers, "grpc-message");
        }
    }
    EXPECT_EQ(status, "16");
    EXPECT_EQ(grpc_handler::decode_message(message.view()), "no token");
}

TEST(GrpcBidiTest, DecodesIncrementalMessagesAndEndStream) {
    reactor ctx;
    http2_connection connection(ctx);
    grpc_bidi_session session(connection, 1u);

    const byte_vector first = grpc_framer::encode(make_message("one"));
    const byte_vector second = grpc_framer::encode(make_message("two"));
    byte_vector combined = first;
    combined.insert(combined.end(), second.begin(), second.end());

    vector<string> received;
    bool last_seen = false;
    const grpc_bidi_session::message_handler handler =
            [&received, &last_seen](grpc_bidi_session&, const grpc_message& message, const bool end_stream) {
                received.push_back(message_text(message));
                last_seen = last_seen || end_stream;
            };

    EXPECT_TRUE(session.process(combined.data(), 3, false, handler));
    EXPECT_TRUE(received.empty());
    EXPECT_TRUE(session.process(combined.data() + 3, combined.size() - 3, true, handler));
    EXPECT_EQ(received, (vector<string>{"one", "two"}));
    EXPECT_TRUE(last_seen);
}

TEST(GrpcBidiTest, ConnectsToHttp2DataHandler) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.take_frames();
    harness.feed_grpc_headers(1);
    harness.take_frames();

    grpc_bidi_session session(*harness.conn, 1u);
    vector<string> received;
    bool half_closed = false;
    session.set_message_handler(
            [&received, &half_closed](grpc_bidi_session&, const grpc_message& message, const bool end_stream) {
                received.push_back(message_text(message));
                half_closed = half_closed || end_stream;
            });
    grpc_bidi_session::attach(*harness.conn, session);

    byte_vector combined = grpc_framer::encode(make_message("one"));
    const byte_vector second = grpc_framer::encode(make_message("two"));
    combined.insert(combined.end(), second.begin(), second.end());
    const size_t split = 3;

    harness.feed(make_data_frame(1, string_view(reinterpret_cast<const char*>(combined.data()), split), false));
    EXPECT_TRUE(received.empty());
    harness.feed(make_data_frame(
            1, string_view(reinterpret_cast<const char*>(combined.data() + split), combined.size() - split), true));

    EXPECT_EQ(received, (vector<string>{"one", "two"}));
    EXPECT_TRUE(half_closed);
}

TEST(GrpcBidiTest, SendsMessagesAndTrailersThroughConnection) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.take_frames();
    harness.feed_grpc_headers(1);
    harness.take_frames();

    grpc_bidi_session session(*harness.conn, 1u);
    grpc_bidi_session::attach(*harness.conn, session);
    EXPECT_TRUE(session.send(make_message("reply")));
    session.finish(grpc_status::ok);

    const auto frames = harness.take_frames();
    ASSERT_GE(frames.size(), 3u);
    EXPECT_EQ(frames.front().type, http2_frame_type::headers);
    EXPECT_EQ(header_value(decode_header_block(frames.front().payload), "content-type"), "application/grpc");

    const auto data = concat_data_frames(frames, 1);
    const auto messages = decode_body(string(reinterpret_cast<const char*>(data.data()), data.size()));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(message_text(messages.front()), "reply");

    bool has_status = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::headers && frame.stream_id == 1 &&
            (frame.flags & http2_flag::end_stream) != http2_flag::none) {
            has_status = header_value(decode_header_block(frame.payload), "grpc-status") == "0";
        }
    }
    EXPECT_TRUE(has_status);
    EXPECT_TRUE(session.finished());
}

TEST(GrpcBidiTest, SendsCompressedRepliesWhenConfigured) {
#ifdef NEFORCE_SUPPORT_ZLIB
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.take_frames();
    harness.feed_grpc_headers(1);
    harness.take_frames();

    grpc_bidi_session session(*harness.conn, 1u, "", grpc_compression::gzip);
    grpc_bidi_session::attach(*harness.conn, session);
    EXPECT_TRUE(session.send(make_message("compressed reply")));
    session.finish(grpc_status::ok);

    const auto frames = harness.take_frames();
    ASSERT_GE(frames.size(), 3u);
    EXPECT_EQ(header_value(decode_header_block(frames.front().payload), "grpc-encoding"), "gzip");

    const auto data = concat_data_frames(frames, 1);
    const auto messages = decode_body(string(reinterpret_cast<const char*>(data.data()), data.size()));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_TRUE(messages.front().compressed);
    EXPECT_EQ(message_text(grpc_handler::decompress_message(messages.front(), "gzip")), "compressed reply");
#endif
}

TEST(GrpcBidiTest, DecodesCompressedRequestsWhenConfigured) {
#ifdef NEFORCE_SUPPORT_ZLIB
    reactor ctx;
    http2_connection connection(ctx);
    grpc_bidi_session session(connection, 1u, "gzip");

    const auto compressed = grpc_handler::compress_message(make_message("ping"), grpc_compression::gzip);
    const auto frame = grpc_framer::encode(compressed);

    vector<string> received;
    session.set_message_handler([&received](grpc_bidi_session&, const grpc_message& message, const bool) {
        EXPECT_FALSE(message.compressed);
        received.push_back(message_text(message));
    });
    EXPECT_TRUE(session.process(frame.data(), frame.size(), true));
    EXPECT_EQ(received, (vector<string>{"ping"}));
#endif
}

TEST(GrpcBidiTest, RejectsTruncatedFrameAtEndOfStream) {
    reactor ctx;
    http2_connection connection(ctx);
    grpc_bidi_session session(connection, 1u);

    const byte_vector partial{0x00, 0x00, 0x00, 0x00, 0x10, 'a'};
    EXPECT_FALSE(session.process(partial.data(), partial.size(), true));
}

TEST(GrpcBidiTest, RejectsCompressedMessageWithoutEncoding) {
    reactor ctx;
    http2_connection connection(ctx);
    grpc_bidi_session session(connection, 1u);

    grpc_message corrupted;
    corrupted.compressed = true;
    corrupted.payload = {static_cast<byte_t>(0x1f), static_cast<byte_t>(0x8b)};
    const auto frame = grpc_framer::encode(corrupted);
    EXPECT_FALSE(session.process(frame.data(), frame.size(), true));
}

using namespace neforce;
using namespace neforce::http;

TEST(GrpcStandards, DecodeRejectsTruncatedFrame) {
    grpc_framer framer;
    byte_vector bytes{0x00, 0x00, 0x00, 0x00, 0x0A, 'a', 'b', 'c'};
    vector<grpc_message> messages;
    EXPECT_EQ(framer.decode(bytes.data(), bytes.size(), messages), -1);
}

TEST(GrpcStandards, DecodeRejectsInvalidCompressedFlag) {
    grpc_framer framer;
    byte_vector bytes{0x02, 0x00, 0x00, 0x00, 0x01, 'a'};
    vector<grpc_message> messages;
    EXPECT_EQ(framer.decode(bytes.data(), bytes.size(), messages), -1);
}

TEST(GrpcStandards, DecodeRejectsTrailingPartialPrefix) {
    grpc_framer framer;
    grpc_message message;
    message.payload = byte_vector{'a'};
    auto frame = grpc_framer::encode(message);
    frame.push_back(0x00);
    frame.push_back(0x00);
    vector<grpc_message> messages;
    EXPECT_EQ(framer.decode(frame.data(), frame.size(), messages), -1);
}

TEST(GrpcStandards, PercentEncodingRoundTrip) {
    const string message = "bad\nmessage 100% \x01";
    const string encoded = grpc_handler::encode_message(message);
    EXPECT_EQ(encoded, "bad%0Amessage 100%25 %01");
    EXPECT_EQ(grpc_handler::decode_message(encoded.view()), message);
}

TEST(GrpcStandards, PercentDecodingKeepsInvalidEscapes) { EXPECT_EQ(grpc_handler::decode_message("abc%zz"), "abc%zz"); }

TEST(GrpcStandards, TimeoutParsing) {
    uint64_t milliseconds = 0;
    ASSERT_TRUE(grpc_handler::parse_timeout("100m", milliseconds));
    EXPECT_EQ(milliseconds, 100u);
    ASSERT_TRUE(grpc_handler::parse_timeout("2S", milliseconds));
    EXPECT_EQ(milliseconds, 2000u);
    ASSERT_TRUE(grpc_handler::parse_timeout("1H", milliseconds));
    EXPECT_EQ(milliseconds, 3600000u);
    ASSERT_TRUE(grpc_handler::parse_timeout("1000000n", milliseconds));
    EXPECT_EQ(milliseconds, 1u);

    EXPECT_FALSE(grpc_handler::parse_timeout("", milliseconds));
    EXPECT_FALSE(grpc_handler::parse_timeout("12", milliseconds));
    EXPECT_FALSE(grpc_handler::parse_timeout("123456789m", milliseconds));
    EXPECT_FALSE(grpc_handler::parse_timeout("1.5S", milliseconds));
    EXPECT_FALSE(grpc_handler::parse_timeout("1X", milliseconds));
}

TEST(GrpcStandards, RequestValidationChecksContentTypeAndTe) {
    http_request request;
    request.set_header("content-type", "application/grpc+proto");
    request.set_header("te", "trailers, deflate");

    bool te_warning = true;
    EXPECT_EQ(grpc_handler::validate_request(request, true, te_warning), grpc_status::ok);
    EXPECT_FALSE(te_warning);

    http_request missing_te;
    missing_te.set_header("content-type", "application/grpc");
    EXPECT_EQ(grpc_handler::validate_request(missing_te, false, te_warning), grpc_status::ok);
    EXPECT_TRUE(te_warning);
    EXPECT_EQ(grpc_handler::validate_request(missing_te, true, te_warning), grpc_status::invalid_argument);

    http_request wrong_type;
    wrong_type.set_header("content-type", "text/plain");
    EXPECT_EQ(grpc_handler::validate_request(wrong_type, false, te_warning), grpc_status::invalid_argument);
}

#ifdef NEFORCE_SUPPORT_ZLIB
TEST(GrpcStandards, CompressedFlagWithoutEncodingRejected) {
    http_request request;
    grpc_message message;
    message.compressed = true;

    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::internal);

    request.set_header("grpc-encoding", "identity");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::internal);

    request.set_header("grpc-encoding", "gzip");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::ok);
    request.set_header("grpc-encoding", "br");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::unimplemented);

    message.compressed = false;
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::ok);
}
#endif

TEST(GrpcStandards, UnaryRequiresExactlyOneMessage) {
    http_request request;
    request.set_header("content-type", "application/grpc");
    request.set_header("te", "trailers");

    grpc_message first;
    first.payload = byte_vector{'a'};
    grpc_message second;
    second.payload = byte_vector{'b'};
    const auto encoded = grpc_framer::encode_messages({first, second});
    request.body.assign(reinterpret_cast<const char*>(encoded.data()), encoded.size());

    grpc_handler handler;
    http_response response;
    handler.process_unary(request, response, [](const grpc_message&) { return grpc_message(); });

    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "3");
}

TEST(GrpcStandards, UnaryRejectsInvalidContentType) {
    http_request request;
    request.set_header("content-type", "text/plain");
    request.set_header("te", "trailers");
    grpc_message message;
    message.payload = byte_vector{'a'};
    const auto encoded = grpc_framer::encode(message);
    request.body.assign(reinterpret_cast<const char*>(encoded.data()), encoded.size());

    grpc_handler handler;
    http_response response;
    handler.process_unary(request, response, [](const grpc_message&) { return grpc_message(); });

    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "3");
}

TEST(GrpcStandards, UnaryRejectsCompressedWithoutEncoding) {
    http_request request;
    request.set_header("content-type", "application/grpc");
    request.set_header("te", "trailers");
    grpc_message message;
    message.compressed = true;
    message.payload = byte_vector{'a'};
    const auto encoded = grpc_framer::encode(message);
    request.body.assign(reinterpret_cast<const char*>(encoded.data()), encoded.size());

    grpc_handler handler;
    http_response response;
    handler.process_unary(request, response, [](const grpc_message&) { return grpc_message(); });

    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "13");
}

TEST(GrpcStandards, SendErrorUsesHttpOkAndEncodesMessage) {
    http_response response;
    grpc_handler::send_error(response, grpc_status::internal, "bad\nmessage%");
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "13");
    EXPECT_EQ(response.trailers["grpc-message"], "bad%0Amessage%25");
}

TEST(GrpcStandards, UnarySuccessEmitsTrailers) {
    http_request request;
    request.set_header("content-type", "application/grpc");
    request.set_header("te", "trailers");
    grpc_message message;
    message.payload = byte_vector{'i', 'n'};
    const auto encoded = grpc_framer::encode(message);
    request.body.assign(reinterpret_cast<const char*>(encoded.data()), encoded.size());

    grpc_handler handler;
    http_response response;
    handler.process_unary(request, response, [](const grpc_message& request_message) {
        grpc_message reply;
        reply.payload = request_message.payload;
        return reply;
    });

    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "0");
    vector<grpc_message> out;
    grpc_framer framer;
    ASSERT_EQ(framer.decode(reinterpret_cast<const byte_t*>(response.body.data()), response.body.size(), out), 1);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].payload, message.payload);
}


TEST(GrpcStandards, ParseTimeoutRejectsMalformedValues) {
    uint64_t timeout = 0;
    EXPECT_FALSE(grpc_handler::parse_timeout("", timeout));
    EXPECT_FALSE(grpc_handler::parse_timeout("1X", timeout));
    EXPECT_FALSE(grpc_handler::parse_timeout("abc", timeout));
    EXPECT_FALSE(grpc_handler::parse_timeout("99999999999999999999H", timeout));
    EXPECT_TRUE(grpc_handler::parse_timeout("1500m", timeout));
    EXPECT_EQ(timeout, 1500u);
    EXPECT_TRUE(grpc_handler::parse_timeout("2S", timeout));
    EXPECT_EQ(timeout, 2000u);
}

TEST(GrpcStandards, UnaryHandlerReceivesMessageAndEmitsTrailers) {
    http_request request;
    request.method = http_method::POST();
    request.path = "/helloworld.Greeter/SayHello";
    request.set_header("content-type", "application/grpc");
    request.set_header("te", "trailers");

    grpc_message message;
    const string name = "Nexus";
    message.payload.assign(name.begin(), name.end());
    const auto encoded = grpc_framer::encode(message);
    request.body = string(reinterpret_cast<const char*>(encoded.data()), encoded.size());

    http_response response;
    grpc_handler handler;
    handler.process_unary(request, response, [](const grpc_message& incoming) {
        grpc_message reply;
        const string text(reinterpret_cast<const char*>(incoming.payload.data()), incoming.payload.size());
        const string greeting = "Hello, " + text + "!";
        reply.payload.assign(greeting.begin(), greeting.end());
        return reply;
    });

    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.header("Content-Type"), "application/grpc");
    EXPECT_EQ(response.trailers["grpc-status"], "0");
    grpc_framer framer;
    vector<grpc_message> replies;
    ASSERT_GT(framer.decode(reinterpret_cast<const byte_t*>(response.body.data()), response.body.size(), replies), 0);
    ASSERT_EQ(replies.size(), 1u);
    EXPECT_EQ(string(reinterpret_cast<const char*>(replies[0].payload.data()), replies[0].payload.size()),
              "Hello, Nexus!");
}

TEST(GrpcStandards, ProcessUnaryRejectsMissingContentType) {
    http_request request;
    request.method = http_method::POST();
    request.set_header("te", "trailers");
    request.body = "frame";

    http_response response;
    grpc_handler handler;
    handler.process_unary(request, response, [](const grpc_message&) { return grpc_message{}; });
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "3");
}

class GrpcTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(GrpcTest, EncodeSimpleMessage) {
    string payload = "hello";
    grpc_message msg{byte_vector(payload.begin(), payload.end()), false};
    auto frame = grpc_framer::encode(msg);
    ASSERT_EQ(frame.size(), 10u);
    EXPECT_EQ(frame[0], 0);
    uint32_t len = (static_cast<uint32_t>(frame[1]) << 24) | (static_cast<uint32_t>(frame[2]) << 16) |
                   (static_cast<uint32_t>(frame[3]) << 8) | static_cast<uint32_t>(frame[4]);
    EXPECT_EQ(len, 5u);
}

TEST_F(GrpcTest, EncodeCompressedMessage) {
    grpc_message msg{byte_vector{'a', 'b', 'c'}, true};
    auto frame = grpc_framer::encode(msg);
    EXPECT_EQ(frame[0], 1);
}

TEST_F(GrpcTest, DecodeSingleMessage) {
    grpc_message msg{byte_vector{'t', 'e', 's', 't'}, false};
    auto frame = grpc_framer::encode(msg);

    grpc_framer framer;
    vector<grpc_message> out;
    int n = framer.decode(frame.data(), frame.size(), out);
    EXPECT_EQ(n, 1);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_FALSE(out[0].compressed);
    EXPECT_EQ(string(out[0].payload.begin(), out[0].payload.end()), "test");
}

TEST_F(GrpcTest, DecodeMultipleMessages) {
    grpc_framer framer;
    byte_vector combined;
    for (int i = 0; i < 3; i++) {
        string content = "msg" + to_string(i);
        grpc_message msg{byte_vector(content.begin(), content.end()), false};
        auto f = grpc_framer::encode(msg);
        combined.insert(combined.end(), f.begin(), f.end());
    }

    vector<grpc_message> out;
    int n = framer.decode(combined.data(), combined.size(), out);
    EXPECT_EQ(n, 3);
}

TEST_F(GrpcTest, EncodeMessagesHelper) {
    vector<grpc_message> msgs;
    msgs.push_back({byte_vector{'a'}, false});
    msgs.push_back({byte_vector{'b', 'c'}, false});
    auto combined = grpc_framer::encode_messages(msgs);
    EXPECT_GT(combined.size(), 10u);
}

TEST_F(GrpcTest, MaxReceiveSizeExceeded) {
    grpc_framer framer;
    framer.max_receive_size = byte_size{10};
    grpc_message msg{byte_vector(100, 'x'), false};
    auto frame = grpc_framer::encode(msg);

    vector<grpc_message> out;
    int n = framer.decode(frame.data(), frame.size(), out);
    EXPECT_EQ(n, -1);
}

TEST_F(GrpcTest, GrpcStatusToHttpStatus) {
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::ok), http_status::ok);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::not_found), http_status::not_found);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::unauthenticated), http_status::unauthorized);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::internal), http_status::internal_server_error);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::unavailable), http_status::service_unavailable);
}

TEST_F(GrpcTest, Http2ServerStreamWriterEmitsHeadersDataAndTrailers) {
#ifdef NEFORCE_PLATFORM_POSIX
    int fds[2];
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
    reactor ctx;
    auto connection = make_unique<http2_connection>(make_unique<tcp_socket>(fds[0]), ctx);
    grpc_stream_writer writer(*connection, 1);
    grpc_message message;
    message.payload = byte_vector{'s', 't', 'r', 'e', 'a', 'm'};
    writer.start();
    EXPECT_TRUE(writer.write(message));
    writer.finish(grpc_status::ok);
    EXPECT_TRUE(writer.started());
    EXPECT_TRUE(writer.finished());

    tcp_socket peer(fds[1]);
    peer.set_receive_timeout(milliseconds(1000));
    const auto read_frame = [&peer](byte_t& type, http2_flag& flags, byte_vector& payload) {
        byte_t header[9];
        size_t offset = 0;
        while (offset < sizeof(header)) {
            const ssize_t n =
                    peer.receive(memory_view<char>(reinterpret_cast<char*>(header) + offset, sizeof(header) - offset));
            if (n <= 0) {
                return false;
            }
            offset += static_cast<size_t>(n);
        }
        const uint32_t length =
                (static_cast<uint32_t>(header[0]) << 16) | (static_cast<uint32_t>(header[1]) << 8) | header[2];
        type = header[3];
        flags = static_cast<http2_flag>(header[4]);
        payload.resize(length);
        offset = 0;
        while (offset < length) {
            const ssize_t n =
                    peer.receive(memory_view<char>(reinterpret_cast<char*>(payload.data()) + offset, length - offset));
            if (n <= 0) {
                return false;
            }
            offset += static_cast<size_t>(n);
        }
        return true;
    };

    byte_t type = 0;
    http2_flag flags = http2_flag::none;
    byte_vector payload;
    ASSERT_TRUE(read_frame(type, flags, payload));
    EXPECT_EQ(type, static_cast<byte_t>(http2_frame_type::headers));
    EXPECT_EQ(flags & http2_flag::end_stream, http2_flag::none);

    ASSERT_TRUE(read_frame(type, flags, payload));
    EXPECT_EQ(type, static_cast<byte_t>(http2_frame_type::data));
    grpc_framer framer;
    vector<grpc_message> decoded;
    ASSERT_EQ(framer.decode(payload.data(), payload.size(), decoded), 1);
    ASSERT_EQ(decoded.size(), 1u);
    EXPECT_EQ(decoded.front().payload, message.payload);

    ASSERT_TRUE(read_frame(type, flags, payload));
    EXPECT_EQ(type, static_cast<byte_t>(http2_frame_type::headers));
    EXPECT_NE(flags & http2_flag::end_stream, http2_flag::none);
#endif
}

TEST_F(GrpcTest, SendErrorSetsTrailers) {
    http_response res;
    grpc_handler::send_error(res, grpc_status::not_found, "Resource missing");
    EXPECT_EQ(res.status, http_status::ok);
    EXPECT_EQ(res.trailers["grpc-status"], "5");
    EXPECT_EQ(res.trailers["grpc-message"], "Resource missing");
}

TEST(GrpcClientStreamServerTest, SessionDecodesIncrementalMessagesAndRespondsOnce) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed_grpc_headers(1);
    static_cast<void>(harness.take_frames());

    grpc_client_stream_session session(*harness.conn, 1u);
    vector<string> received;
    bool last_seen = false;
    session.set_message_handler([&received, &last_seen](const grpc_message& message, bool end_stream) {
        received.push_back(message_text(message));
        last_seen = last_seen || end_stream;
    });
    session.set_response(make_message("total"));

    byte_vector combined = grpc_framer::encode(make_message("one"));
    const byte_vector second = grpc_framer::encode(make_message("two"));
    const byte_vector third = grpc_framer::encode(make_message("three"));
    combined.insert(combined.end(), second.begin(), second.end());
    combined.insert(combined.end(), third.begin(), third.end());
    const size_t split = combined.size() / 3;

    ASSERT_TRUE(session.process(combined.data(), split, false));
    ASSERT_TRUE(session.process(combined.data() + split, combined.size() - split, true));
    EXPECT_TRUE(session.finished());
    EXPECT_EQ(received, (vector<string>{"one", "two", "three"}));
    EXPECT_TRUE(last_seen);

    const auto frames = harness.take_frames();
    string data;
    string status_value;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::data && frame.stream_id == 1u) {
            data.append(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
        }
        if (frame.type == http2_frame_type::headers && frame.stream_id == 1u &&
            (frame.flags & http2_flag::end_stream) != http2_flag::none) {
            status_value = header_value(decode_header_block(frame.payload), "grpc-status");
        }
    }
    const auto messages = decode_body(data);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(message_text(messages.front()), "total");
    EXPECT_EQ(status_value, "0");
}

TEST(GrpcClientStreamServerTest, SessionGzipRoundTrip) {
#ifdef NEFORCE_SUPPORT_ZLIB
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed_grpc_headers(1);
    static_cast<void>(harness.take_frames());

    grpc_client_stream_session session(*harness.conn, 1u, "gzip", grpc_compression::gzip);
    vector<string> received;
    session.set_message_handler(
            [&received](const grpc_message& message, bool) { received.push_back(message_text(message)); });
    session.set_response(make_message("zipped-reply"));

    const grpc_message compressed =
            grpc_handler::compress_message(make_message("zipped-request"), grpc_compression::gzip);
    const byte_vector frame = grpc_framer::encode(compressed);
    ASSERT_TRUE(session.process(frame.data(), frame.size(), true));
    EXPECT_EQ(received, (vector<string>{"zipped-request"}));

    const auto frames = harness.take_frames();
    string data;
    string encoding;
    string status_value;
    for (const auto& item: frames) {
        if (item.stream_id != 1u) {
            continue;
        }
        if (item.type == http2_frame_type::headers) {
            const auto fields = decode_header_block(item.payload);
            if ((item.flags & http2_flag::end_stream) == http2_flag::none) {
                encoding = header_value(fields, "grpc-encoding");
            } else {
                status_value = header_value(fields, "grpc-status");
            }
        } else if (item.type == http2_frame_type::data) {
            data.append(reinterpret_cast<const char*>(item.payload.data()), item.payload.size());
        }
    }
    EXPECT_EQ(encoding, "gzip");
    EXPECT_EQ(status_value, "0");
    const auto messages = decode_body(data);
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_TRUE(messages.front().compressed);
    EXPECT_EQ(message_text(grpc_handler::decompress_message(messages.front(), "gzip")), "zipped-reply");
#endif
}

TEST(GrpcClientStreamServerTest, SessionReportsNonOkStatus) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed_grpc_headers(1);
    static_cast<void>(harness.take_frames());

    grpc_client_stream_session session(*harness.conn, 1u);
    session.set_finish_status(grpc_status::failed_precondition, "not ready");
    const byte_vector frame = grpc_framer::encode(make_message("one"));
    ASSERT_TRUE(session.process(frame.data(), frame.size(), true));

    const auto frames = harness.take_frames();
    string status_value;
    string message_value;
    bool has_data = false;
    for (const auto& item: frames) {
        if (item.type == http2_frame_type::data) {
            has_data = true;
        }
        if (item.type == http2_frame_type::headers && item.stream_id == 1u &&
            (item.flags & http2_flag::end_stream) != http2_flag::none) {
            const auto fields = decode_header_block(item.payload);
            status_value = header_value(fields, "grpc-status");
            message_value = header_value(fields, "grpc-message");
        }
    }
    EXPECT_FALSE(has_data);
    EXPECT_EQ(status_value, "9");
    EXPECT_EQ(grpc_handler::decode_message(message_value.view()), "not ready");
}

TEST(GrpcClientStreamServerTest, SessionRejectsTruncatedFrame) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed_grpc_headers(1);
    static_cast<void>(harness.take_frames());

    grpc_client_stream_session session(*harness.conn, 1u);
    const byte_vector partial{0x00, 0x00, 0x00, 0x00, 0x10, 'a'};
    EXPECT_FALSE(session.process(partial.data(), partial.size(), true));

    const auto frames = harness.take_frames();
    string status_value;
    for (const auto& item: frames) {
        if (item.type == http2_frame_type::headers && item.stream_id == 1u &&
            (item.flags & http2_flag::end_stream) != http2_flag::none) {
            status_value = header_value(decode_header_block(item.payload), "grpc-status");
        }
    }
    EXPECT_EQ(status_value, "13");
}

TEST(GrpcClientStreamTest, SendsMultipleMessagesAndReceivesSingleResponse) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }

    grpc_test_server_options options;
    grpc_test_tls_server server(cert, key, options);
    {
        reactor ioc;
        http2_client::config config;
        config.verify_ssl = false;
        http2_client client(ioc, config);

        grpc_client_stream call(client, "/test.Service/Collect");
        call.start("127.0.0.1", server.port(), "https", milliseconds(8000));
        call.send(make_message("one"));
        call.send(make_message("two"));
        call.send(make_message("three"));
        const grpc_message reply = call.finish_and_receive(milliseconds(8000));

        EXPECT_EQ(message_text(reply), "aggregate-3");
        EXPECT_EQ(call.status(), grpc_status::ok);
        EXPECT_EQ(call.response().trailer("grpc-status"), "0");
        EXPECT_EQ(call.response().status, 200u);
    }
    server.join();

    EXPECT_EQ(server.error(), "");
    ASSERT_EQ(server.received().size(), 3u);
    EXPECT_EQ(server.received()[0], "one");
    EXPECT_EQ(server.received()[1], "two");
    EXPECT_EQ(server.received()[2], "three");
}

TEST(GrpcClientStreamTest, GzipRoundTrip) {
#ifdef NEFORCE_SUPPORT_ZLIB
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }

    grpc_test_server_options options;
    options.request_compression = grpc_compression::gzip;
    options.response_compression = grpc_compression::gzip;
    grpc_test_tls_server server(cert, key, options);
    {
        reactor ioc;
        http2_client::config config;
        config.verify_ssl = false;
        http2_client client(ioc, config);

        grpc_client_stream call(client, "/test.Service/Collect");
        call.set_request_compression(grpc_compression::gzip);
        call.start("127.0.0.1", server.port(), "https", milliseconds(8000));
        call.send(make_message("zipped-request"));
        const grpc_message reply = call.finish_and_receive(milliseconds(8000));

        EXPECT_EQ(message_text(reply), "aggregate-1");
        EXPECT_EQ(call.status(), grpc_status::ok);
        EXPECT_EQ(call.response().header("grpc-encoding"), "gzip");
    }
    server.join();

    EXPECT_EQ(server.error(), "");
    ASSERT_EQ(server.received().size(), 1u);
    EXPECT_EQ(server.received()[0], "zipped-request");
#endif
}

TEST(GrpcClientStreamTest, ReportsNonOkStatus) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }

    grpc_test_server_options options;
    options.finish_status = grpc_status::invalid_argument;
    options.finish_message = "bad input";
    grpc_test_tls_server server(cert, key, options);
    {
        reactor ioc;
        http2_client::config config;
        config.verify_ssl = false;
        http2_client client(ioc, config);

        grpc_client_stream call(client, "/test.Service/Collect");
        call.start("127.0.0.1", server.port(), "https", milliseconds(8000));
        call.send(make_message("one"));

        bool threw = false;
        try {
            static_cast<void>(call.finish_and_receive(milliseconds(8000)));
        } catch (const grpc_exception& e) {
            threw = true;
            EXPECT_EQ(e.status, grpc_status::invalid_argument);
        }
        EXPECT_TRUE(threw);
        EXPECT_EQ(call.status(), grpc_status::invalid_argument);
        EXPECT_EQ(call.status_message(), "bad input");
    }
    server.join();
}

TEST(GrpcClientStreamTest, LargeMessageHonorsFlowControl) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }

    grpc_test_server_options options;
    options.initial_window_size = 1_KB;
    grpc_test_tls_server server(cert, key, options);
    const string large(64 * 1024, 'x');
    {
        reactor ioc;
        http2_client::config config;
        config.verify_ssl = false;
        http2_client client(ioc, config);

        grpc_client_stream call(client, "/test.Service/Collect");
        call.start("127.0.0.1", server.port(), "https", milliseconds(15000));
        call.send(make_message(large));
        const grpc_message reply = call.finish_and_receive(milliseconds(15000));

        EXPECT_EQ(message_text(reply), "aggregate-1");
        EXPECT_EQ(call.status(), grpc_status::ok);
    }
    server.join();

    EXPECT_EQ(server.error(), "");
    ASSERT_EQ(server.received().size(), 1u);
    EXPECT_EQ(server.received()[0].size(), large.size());
    EXPECT_LE(server.max_data_frame_size(), 1024u);
}

TEST(GrpcClientStreamTest, ResetStreamThrowsUnavailable) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }

    grpc_test_server_options options;
    options.reset_after_messages = 1;
    grpc_test_tls_server server(cert, key, options);
    {
        reactor ioc;
        http2_client::config config;
        config.verify_ssl = false;
        http2_client client(ioc, config);

        grpc_client_stream call(client, "/test.Service/Collect");
        call.start("127.0.0.1", server.port(), "https", milliseconds(8000));
        bool threw = false;
        try {
            call.send(make_message("first"));
            call.send(make_message("second"));
            static_cast<void>(call.finish_and_receive(milliseconds(8000)));
        } catch (const grpc_exception& e) {
            threw = true;
            EXPECT_EQ(e.status, grpc_status::unavailable);
        }
        EXPECT_TRUE(threw);
    }
    server.join();
}

TEST(GrpcClientStreamTest, ReceiveTimeoutRaisesDeadlineExceeded) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }

    grpc_test_server_options options;
    options.response_delay = milliseconds(1500);
    grpc_test_tls_server server(cert, key, options);
    {
        reactor ioc;
        http2_client::config config;
        config.verify_ssl = false;
        http2_client client(ioc, config);

        grpc_client_stream call(client, "/test.Service/Collect");
        call.start("127.0.0.1", server.port(), "https", milliseconds(8000));
        call.send(make_message("one"));

        bool threw = false;
        try {
            static_cast<void>(call.finish_and_receive(milliseconds(300)));
        } catch (const grpc_exception& e) {
            threw = true;
            EXPECT_EQ(e.status, grpc_status::deadline_exceeded);
        }
        EXPECT_TRUE(threw);
    }
    server.join();
}

TEST(GrpcStandards, FramerHandlesEmptyAndMultipleMessages) {
    grpc_framer framer;
    vector<grpc_message> empty_out;
    EXPECT_EQ(framer.decode(nullptr, 0, empty_out), 0);
    EXPECT_EQ(framer.decode(nullptr, 0, empty_out), 0);
    EXPECT_TRUE(empty_out.empty());

    vector<grpc_message> messages;
    messages.push_back(make_message("one"));
    grpc_message empty_message;
    messages.push_back(empty_message);
    messages.push_back(make_message("three", true));
    const auto encoded = grpc_framer::encode_messages(messages);
    EXPECT_EQ(encoded.size(), 8u + 5u + 10u);

    vector<grpc_message> decoded;
    EXPECT_EQ(framer.decode(encoded.data(), encoded.size(), decoded), 3);
    ASSERT_EQ(decoded.size(), 3U);
    EXPECT_EQ(message_text(decoded[0]), "one");
    EXPECT_FALSE(decoded[0].compressed);
    EXPECT_TRUE(decoded[1].payload.empty());
    EXPECT_FALSE(decoded[1].compressed);
    EXPECT_TRUE(decoded[2].compressed);
    EXPECT_EQ(message_text(decoded[2]), "three");

    vector<grpc_message> prefilled;
    prefilled.push_back(make_message("pre"));
    const auto single = grpc_framer::encode(make_message("x"));
    EXPECT_EQ(framer.decode(single.data(), single.size(), prefilled), 1);
    EXPECT_EQ(prefilled.size(), 2U);

    byte_vector oversized(5, 0);
    oversized[1] = 0xFF;
    oversized[2] = 0xFF;
    oversized[3] = 0xFF;
    oversized[4] = 0xFF;
    EXPECT_EQ(framer.decode(oversized.data(), oversized.size(), empty_out), -1);
    const vector<grpc_message> none;
    EXPECT_TRUE(grpc_framer::encode_messages(none).empty());
}

TEST(GrpcStandards, CompressionNamesEncodingAndMessageEscapes) {
    EXPECT_FALSE(grpc_handler::compression_supported("deflate"));
    EXPECT_TRUE(grpc_handler::compression_supported(" Identity "));
    EXPECT_TRUE(grpc_handler::compression_supported(""));
    EXPECT_EQ(grpc_handler::compression_name(grpc_compression::gzip), "gzip");
    EXPECT_EQ(grpc_handler::compression_name(grpc_compression::identity), "identity");
    EXPECT_TRUE(grpc_handler::accepts_encoding("", grpc_compression::identity));
    EXPECT_FALSE(grpc_handler::accepts_encoding("", grpc_compression::gzip));
    EXPECT_FALSE(grpc_handler::accepts_encoding("gzip;q=0", grpc_compression::gzip));
#ifdef NEFORCE_SUPPORT_ZLIB
    EXPECT_TRUE(grpc_handler::accepts_encoding("deflate, GZip", grpc_compression::gzip));
#endif
    EXPECT_EQ(grpc_handler::encode_message(string("a b%c")), "a b%25c");
    EXPECT_EQ(grpc_handler::decode_message("%41%4a"), "AJ");
    EXPECT_EQ(grpc_handler::decode_message("%"), "%");
    EXPECT_EQ(grpc_handler::decode_message("%2G"), "%2G");
    EXPECT_EQ(grpc_handler::decode_message("%%41"), "%A");
    EXPECT_EQ(grpc_handler::decode_message("x%zz"), "x%zz");

    grpc_message plain = make_message("data");
    EXPECT_EQ(message_text(grpc_handler::compress_message(plain, grpc_compression::identity)), "data");
    EXPECT_FALSE(grpc_handler::compress_message(plain, grpc_compression::identity).compressed);
    const grpc_message decompressed = grpc_handler::decompress_message(plain, "");
    EXPECT_FALSE(decompressed.compressed);
    EXPECT_EQ(message_text(decompressed), "data");
}

TEST(GrpcStandards, ParseTimeoutUnitsAndBounds) {
    uint64_t ms = 123;
    EXPECT_FALSE(grpc_handler::parse_timeout("", ms));
    EXPECT_EQ(ms, 0U);
    EXPECT_FALSE(grpc_handler::parse_timeout("1", ms));
    EXPECT_FALSE(grpc_handler::parse_timeout("123456789m", ms));
    EXPECT_FALSE(grpc_handler::parse_timeout("12x", ms));
    EXPECT_FALSE(grpc_handler::parse_timeout("1h", ms));
    EXPECT_FALSE(grpc_handler::parse_timeout("-1S", ms));
    EXPECT_TRUE(grpc_handler::parse_timeout("2H", ms));
    EXPECT_EQ(ms, 7200000U);
    EXPECT_TRUE(grpc_handler::parse_timeout("3M", ms));
    EXPECT_EQ(ms, 180000U);
    EXPECT_TRUE(grpc_handler::parse_timeout("4S", ms));
    EXPECT_EQ(ms, 4000U);
    EXPECT_TRUE(grpc_handler::parse_timeout("5m", ms));
    EXPECT_EQ(ms, 5U);
    EXPECT_TRUE(grpc_handler::parse_timeout("1500u", ms));
    EXPECT_EQ(ms, 1U);
    EXPECT_TRUE(grpc_handler::parse_timeout("2500000n", ms));
    EXPECT_EQ(ms, 2U);
    EXPECT_TRUE(grpc_handler::parse_timeout("0m", ms));
    EXPECT_EQ(ms, 0U);
}

TEST(GrpcStandards, ValidationEdgeCasesAndStatusMapping) {
    http_request request;
    request.method = http_method::POST();
    request.path = "/x";
    request.set_header("content-type", "application/grpc+proto");
    bool warning = true;
    EXPECT_EQ(grpc_handler::validate_request(request, false, warning), grpc_status::ok);
    EXPECT_TRUE(warning);
    request.set_header("te", "gzip, TRAILERS");
    warning = true;
    EXPECT_EQ(grpc_handler::validate_request(request, true, warning), grpc_status::ok);
    EXPECT_FALSE(warning);
    request.set_header("content-type", "text/plain");
    warning = false;
    EXPECT_EQ(grpc_handler::validate_request(request, false, warning), grpc_status::invalid_argument);
    EXPECT_FALSE(warning);

    const grpc_message plain = make_message("x");
    const grpc_message compressed = make_message("x", true);
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, plain), grpc_status::ok);
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, compressed), grpc_status::internal);
    request.set_header("grpc-encoding", "identity");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, compressed), grpc_status::internal);
    request.set_header("grpc-encoding", "br");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, compressed), grpc_status::unimplemented);
#ifdef NEFORCE_SUPPORT_ZLIB
    request.set_header("grpc-encoding", " GZIP ");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, compressed), grpc_status::ok);
#endif

    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::ok), http_status::ok);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::cancelled), http_status::internal_server_error);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::invalid_argument), http_status::bad_request);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::deadline_exceeded), http_status::request_timeout);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::not_found), http_status::not_found);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::already_exists), http_status::internal_server_error);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::permission_denied), http_status::forbidden);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::resource_exhausted), http_status::too_many_requests);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::failed_precondition), http_status::internal_server_error);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::aborted), http_status::conflict);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::out_of_range), http_status::bad_request);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::unimplemented), http_status::not_implemented);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::internal), http_status::internal_server_error);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::unavailable), http_status::service_unavailable);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::data_loss), http_status::internal_server_error);
    EXPECT_EQ(grpc_handler::grpc_to_http_status(grpc_status::unauthenticated), http_status::unauthorized);
}

TEST(GrpcStandards, UnaryHandlerFailureBranches) {
    grpc_handler handler;
    auto request = make_unary_request(make_message("x"));
    http_response response;
    handler.process_unary(request, response, [](const grpc_message&) -> grpc_message {
        NEFORCE_THROW_EXCEPTION(grpc_exception(grpc_status::invalid_argument, "bad handler"));
    });
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], to_string(static_cast<int>(grpc_status::invalid_argument)));
    EXPECT_EQ(grpc_handler::decode_message(response.trailers["grpc-message"].view()), "bad handler");

    auto compressed_request = make_unary_request(make_message("x"));
    http_response compressed_response;
    handler.process_unary(compressed_request, compressed_response,
                          [](const grpc_message&) -> grpc_message { return make_message("z", true); });
    EXPECT_EQ(compressed_response.trailers["grpc-status"], to_string(static_cast<int>(grpc_status::internal)));
    EXPECT_EQ(grpc_handler::decode_message(compressed_response.trailers["grpc-message"].view()),
              "handler must return an uncompressed response");

    auto malformed_request = make_unary_request(make_message("x"));
    malformed_request.body.assign("\x01\x00", 2);
    http_response malformed_response;
    handler.process_unary(malformed_request, malformed_response, [](const grpc_message&) { return make_message("y"); });
    EXPECT_EQ(malformed_response.trailers["grpc-status"], to_string(static_cast<int>(grpc_status::invalid_argument)));
    EXPECT_EQ(grpc_handler::decode_message(malformed_response.trailers["grpc-message"].view()), "malformed gRPC frame");
}

TEST(GrpcInterceptorTest, ChainExceptionPathsAndEmptyTerminals) {
    grpc_message request = make_message("q");
    grpc_message response;
    grpc_interceptor_chain chain;
    EXPECT_TRUE(chain.empty());
    EXPECT_EQ(chain.run(request, response, {}), grpc_status::internal);
    EXPECT_EQ(chain.run_stream(request, {}, nullptr), grpc_status::internal);

    string error;
    EXPECT_EQ(chain.run(
                      request, response,
                      [](const grpc_message&, grpc_message&) -> grpc_status {
                          NEFORCE_THROW_EXCEPTION(grpc_exception(grpc_status::permission_denied, "nope"));
                      },
                      &error),
              grpc_status::permission_denied);
    EXPECT_EQ(error, "nope");
    error.clear();
    EXPECT_EQ(chain.run(
                      request, response,
                      [](const grpc_message&, grpc_message&) -> grpc_status {
                          NEFORCE_THROW_EXCEPTION(value_exception("bad value"));
                      },
                      &error),
              grpc_status::internal);
    EXPECT_FALSE(error.empty());
    error.clear();
    EXPECT_EQ(chain.run(
                      request, response, [](const grpc_message&, grpc_message&) -> grpc_status { throw 7; }, &error),
              grpc_status::unknown);
    EXPECT_EQ(error, string("unknown exception in gRPC interceptor chain"));

    error.clear();
    EXPECT_EQ(chain.run_stream(
                      request,
                      [](const grpc_message&) -> grpc_status {
                          NEFORCE_THROW_EXCEPTION(grpc_exception(grpc_status::deadline_exceeded, "late"));
                      },
                      &error),
              grpc_status::deadline_exceeded);
    EXPECT_EQ(error, "late");
    error.clear();
    EXPECT_EQ(
            chain.run_stream(
                    request,
                    [](const grpc_message&) -> grpc_status { NEFORCE_THROW_EXCEPTION(value_exception("stream bad")); },
                    &error),
            grpc_status::internal);
    EXPECT_FALSE(error.empty());
    error.clear();
    EXPECT_EQ(chain.run_stream(
                      request, [](const grpc_message&) -> grpc_status { throw 9; }, &error),
              grpc_status::unknown);
    EXPECT_EQ(error, string("unknown exception in gRPC stream interceptor chain"));

    chain.add([](const grpc_message&, grpc_message&, const grpc_interceptor_chain::next&) {
        return grpc_status::aborted;
    });
    EXPECT_EQ(chain.size(), 1U);
    EXPECT_FALSE(chain.empty());
    chain.add_stream(
            [](const grpc_message&, const grpc_interceptor_chain::stream_next&) { return grpc_status::cancelled; });
    EXPECT_EQ(chain.stream_size(), 1U);
}

TEST(GrpcInterceptorTest, LoggingAndMetricsEdgePaths) {
    grpc_logging_interceptor null_logger(nullptr, "p");
    grpc_message request = make_message("abc");
    grpc_message response;
    EXPECT_EQ(null_logger(request, response, {}), grpc_status::internal);
    EXPECT_EQ(null_logger(request, {}), grpc_status::internal);

    vector<string> messages;
    grpc_logging_interceptor logger([&](string_view, string_view message) { messages.push_back(string(message)); },
                                    "x");
    auto unary_ok = [](const grpc_message&, grpc_message&) { return grpc_status::ok; };
    auto stream_fail = [](const grpc_message&) { return grpc_status::unavailable; };
    EXPECT_EQ(logger(request, response, unary_ok), grpc_status::ok);
    EXPECT_EQ(logger(request, stream_fail), grpc_status::unavailable);
    ASSERT_EQ(messages.size(), 4U);
    EXPECT_TRUE(messages[0].contains("x unary begin bytes=3"));
    EXPECT_TRUE(messages[1].contains("unary end status=0"));
    EXPECT_TRUE(messages[2].contains("stream begin bytes=3"));
    EXPECT_TRUE(messages[3].contains("stream end status=14"));

    grpc_metrics_interceptor metrics;
    auto initial = metrics.snapshot();
    EXPECT_EQ(initial.calls, 0U);
    EXPECT_EQ(initial.failures, 0U);
    EXPECT_EQ(metrics(request, response, {}), grpc_status::internal);
    auto s1 = metrics.snapshot();
    EXPECT_EQ(s1.calls, 1U);
    EXPECT_EQ(s1.failures, 1U);
    EXPECT_EQ(metrics(request, response, unary_ok), grpc_status::ok);
    auto s2 = metrics.snapshot();
    EXPECT_EQ(s2.calls, 2U);
    EXPECT_EQ(s2.failures, 1U);
    EXPECT_EQ(metrics(request, {}), grpc_status::internal);
    EXPECT_EQ(metrics.snapshot().failures, 2U);
    EXPECT_EQ(metrics(request, stream_fail), grpc_status::unavailable);
    auto s3 = metrics.snapshot();
    EXPECT_EQ(s3.calls, 4U);
    EXPECT_EQ(s3.failures, 3U);
    EXPECT_THROW(metrics(request, response, [](const grpc_message&, grpc_message&) -> grpc_status { throw 1; }), int);
    EXPECT_EQ(metrics.snapshot().calls, 5U);
    EXPECT_EQ(metrics.snapshot().failures, 4U);
    EXPECT_THROW(metrics(request, [](const grpc_message&) -> grpc_status { throw 2; }), int);
    EXPECT_EQ(metrics.snapshot().calls, 6U);
    EXPECT_EQ(metrics.snapshot().failures, 5U);
}

TEST(GrpcInterceptorTest, AuthInterceptorCoverageForMissingAndCustomSchemes) {
    grpc_message request = make_message("x");
    grpc_message response;
    auto next_ok = [](const grpc_message&, grpc_message&) { return grpc_status::ok; };
    auto stream_ok = [](const grpc_message&) { return grpc_status::ok; };
    http_request http_request;
    grpc_auth_interceptor missing_validator(http_request, nullptr);
    EXPECT_EQ(missing_validator(request, response, next_ok), grpc_status::unauthenticated);
    EXPECT_EQ(missing_validator(request, stream_ok), grpc_status::unauthenticated);

    int validator_calls = 0;
    http_request.set_header("Authorization", "Basic abc");
    grpc_auth_interceptor wrong_scheme(http_request, [&](string_view) {
        ++validator_calls;
        return true;
    });
    EXPECT_EQ(wrong_scheme(request, response, next_ok), grpc_status::unauthenticated);
    EXPECT_EQ(validator_calls, 0);

    http_request.set_header("Authorization", "Bearer    ");
    grpc_auth_interceptor empty_token(http_request, [&](string_view) {
        ++validator_calls;
        return true;
    });
    EXPECT_EQ(empty_token(request, response, next_ok), grpc_status::unauthenticated);
    EXPECT_EQ(validator_calls, 0);

    http_request.set_header("Authorization", "Bearer tok");
    grpc_auth_interceptor valid(http_request, [&](string_view token) {
        ++validator_calls;
        return token == "tok";
    });
    EXPECT_EQ(valid(request, response, next_ok), grpc_status::ok);
    EXPECT_EQ(validator_calls, 1);
    EXPECT_EQ(valid(request, response, {}), grpc_status::internal);
    EXPECT_EQ(valid(request, stream_ok), grpc_status::ok);
    EXPECT_EQ(valid(request, {}), grpc_status::internal);

    http_request.set_header("Authorization", "Token abc");
    grpc_auth_interceptor custom_scheme(http_request, [](string_view) { return false; }, "Token");
    EXPECT_EQ(custom_scheme(request, response, next_ok), grpc_status::unauthenticated);
    grpc_auth_interceptor rejecting(http_request, [](string_view) { return false; }, "Token");
    EXPECT_EQ(rejecting(request, stream_ok), grpc_status::unauthenticated);
}

TEST(GrpcServerStreamExtra, RejectsEmptyUnsupportedAndCorruptRequests) {
    {
        connection_harness harness;
        harness.start();
        static_cast<void>(harness.take_frames());
        grpc_stream_settings settings;
        settings.grpc_accept_encoding = "identity";
        settings.response_encoding = grpc_compression::gzip;
        grpc_handler::process_server_stream(
                *harness.conn, 1, nullptr, 0, [](const grpc_message&, const function<void(grpc_message)>) {}, settings);
        const auto frames = harness.take_frames();
        EXPECT_EQ(stream_trailer(frames, "grpc-status"), to_string(static_cast<int>(grpc_status::invalid_argument)));
        EXPECT_EQ(grpc_handler::decode_message(stream_trailer(frames, "grpc-message").view()), "Empty gRPC request");
        bool has_encoding = false;
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::headers && frame.stream_id == 1u &&
                (frame.flags & http2_flag::end_stream) == http2_flag::none) {
                has_encoding = !header_value(decode_header_block(frame.payload), "grpc-encoding").empty();
            }
        }
        EXPECT_FALSE(has_encoding);
    }
    {
        connection_harness harness;
        harness.start();
        static_cast<void>(harness.take_frames());
        grpc_stream_settings settings;
        settings.grpc_encoding = "br";
        const auto frame = grpc_framer::encode(make_message("compressed", true));
        grpc_handler::process_server_stream(
                *harness.conn, 1, frame.data(), frame.size(),
                [](const grpc_message&, const function<void(grpc_message)>) {}, settings);
        const auto frames = harness.take_frames();
        EXPECT_EQ(stream_trailer(frames, "grpc-status"), to_string(static_cast<int>(grpc_status::unimplemented)));
        EXPECT_EQ(grpc_handler::decode_message(stream_trailer(frames, "grpc-message").view()),
                  "unsupported grpc-encoding");
    }
#ifdef NEFORCE_SUPPORT_ZLIB
    {
        connection_harness harness;
        harness.start();
        static_cast<void>(harness.take_frames());
        grpc_stream_settings settings;
        settings.grpc_encoding = "gzip";
        grpc_message corrupt;
        corrupt.compressed = true;
        corrupt.payload = {static_cast<byte_t>(0x1f), static_cast<byte_t>(0x8b), static_cast<byte_t>(0x08),
                           static_cast<byte_t>(0x00), static_cast<byte_t>(0x00)};
        const auto frame = grpc_framer::encode(corrupt);
        grpc_handler::process_server_stream(
                *harness.conn, 1, frame.data(), frame.size(),
                [](const grpc_message&, const function<void(grpc_message)>) {}, settings);
        const auto frames = harness.take_frames();
        EXPECT_EQ(stream_trailer(frames, "grpc-status"), to_string(static_cast<int>(grpc_status::internal)));
        EXPECT_FALSE(grpc_handler::decode_message(stream_trailer(frames, "grpc-message").view()).empty());
    }
#endif
}

TEST(GrpcStreamWriterExtra, StateTransitionsAndCompressionGuards) {
    grpc_message precompressed;
    precompressed.compressed = true;
    precompressed.payload = {static_cast<byte_t>('x')};
    {
        connection_harness harness;
        harness.start();
        static_cast<void>(harness.take_frames());
        grpc_stream_writer writer(*harness.conn, 1);
        writer.set_compression(grpc_compression::gzip);
        EXPECT_EQ(writer.compression(), grpc_compression::gzip);
        writer.set_compression(grpc_compression::identity);
        writer.flush();
        writer.start();
        writer.start();
        writer.set_compression(grpc_compression::gzip);
        EXPECT_EQ(writer.compression(), grpc_compression::identity);
        EXPECT_TRUE(writer.write(make_message(string(20000, 'x'))));
        EXPECT_FALSE(writer.write(precompressed));
        writer.finish(grpc_status::ok);
        writer.finish(grpc_status::ok);
        EXPECT_FALSE(writer.write(make_message("late")));
        writer.set_compression(grpc_compression::gzip);
        EXPECT_EQ(writer.compression(), grpc_compression::identity);
        EXPECT_TRUE(writer.finished());
        const auto frames = harness.take_frames();
        size_t data_frames = 0;
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::data) {
                ++data_frames;
            }
        }
        EXPECT_GE(data_frames, 1u);
    }
    {
        connection_harness harness;
        harness.start();
        static_cast<void>(harness.take_frames());
        grpc_stream_writer writer(*harness.conn, 1, grpc_compression::gzip);
        EXPECT_TRUE(writer.write(precompressed));
        writer.finish(grpc_status::ok);
        const auto frames = harness.take_frames();
        bool has_encoding = false;
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::headers && frame.stream_id == 1u &&
                (frame.flags & http2_flag::end_stream) == http2_flag::none) {
                has_encoding = header_value(decode_header_block(frame.payload), "grpc-encoding") == "gzip";
            }
        }
        EXPECT_TRUE(has_encoding);
    }
    {
        connection_harness harness;
        harness.start();
        static_cast<void>(harness.take_frames());
        grpc_stream_writer writer(*harness.conn, 1);
        writer.finish(grpc_status::ok);
        EXPECT_TRUE(writer.started());
        EXPECT_TRUE(writer.finished());
    }
}

TEST(GrpcBidiTest, RejectsNullAndInvalidFramesAndSendAfterFinish) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed_grpc_headers(1);
    static_cast<void>(harness.take_frames());

    grpc_bidi_session session(*harness.conn, 1u);
    session.finish(grpc_status::ok);
    EXPECT_FALSE(session.send(make_message("late")));
    EXPECT_FALSE(session.process(nullptr, 1, false));
    const byte_vector invalid{0x02, 0x00, 0x00, 0x00, 0x00};
    EXPECT_FALSE(session.process(invalid.data(), invalid.size(), false));
}

TEST(GrpcClientStreamServerExtra, HandlerExceptionsAndFinishedGuards) {
    {
        connection_harness harness;
        harness.start();
        harness.feed_handshake();
        static_cast<void>(harness.take_frames());
        harness.feed_grpc_headers(1);
        static_cast<void>(harness.take_frames());

        grpc_client_stream_session session(*harness.conn, 1u);
        session.set_message_handler([](const grpc_message&, bool) {
            NEFORCE_THROW_EXCEPTION(grpc_exception(grpc_status::permission_denied, "no token"));
        });
        byte_vector combined = grpc_framer::encode(make_message("one"));
        const auto second = grpc_framer::encode(make_message("two"));
        combined.insert(combined.end(), second.begin(), second.end());
        EXPECT_FALSE(session.process(combined.data(), combined.size(), true));
        EXPECT_TRUE(session.finished());
        EXPECT_TRUE(session.process(combined.data(), combined.size(), false));
        const auto frames = harness.take_frames();
        EXPECT_EQ(stream_trailer(frames, "grpc-status"), "7");
        EXPECT_EQ(grpc_handler::decode_message(stream_trailer(frames, "grpc-message").view()), "no token");
    }
    {
        connection_harness harness;
        harness.start();
        harness.feed_handshake();
        static_cast<void>(harness.take_frames());
        harness.feed_grpc_headers(1);
        static_cast<void>(harness.take_frames());

        grpc_client_stream_session session(*harness.conn, 1u);
        session.set_message_handler(
                [](const grpc_message&, bool) { NEFORCE_THROW_EXCEPTION(value_exception("bad value")); });
        const auto frame = grpc_framer::encode(make_message("one"));
        EXPECT_FALSE(session.process(frame.data(), frame.size(), true));
        EXPECT_TRUE(session.finished());
        const auto frames = harness.take_frames();
        EXPECT_EQ(stream_trailer(frames, "grpc-status"), "13");
        EXPECT_FALSE(stream_trailer(frames, "grpc-message").empty());
    }
}

TEST(GrpcClientStreamServerExtra, AttachMatchesStreamAndExposesState) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed_grpc_headers(1);
    harness.feed_grpc_headers(3);
    static_cast<void>(harness.take_frames());

    grpc_client_stream_session session(*harness.conn, 1u);
    vector<string> received;
    bool last_seen = false;
    session.set_message_handler([&received, &last_seen](const grpc_message& message, bool last) {
        received.push_back(message_text(message));
        last_seen = last_seen || last;
    });
    session.set_response(make_message("done"));
    EXPECT_EQ(session.stream_id(), 1u);
    EXPECT_FALSE(session.started());
    EXPECT_FALSE(session.finished());

    grpc_client_stream_session::attach(*harness.conn, session);
    const auto other = grpc_framer::encode(make_message("other"));
    harness.feed(make_data_frame(3, string_view(reinterpret_cast<const char*>(other.data()), other.size()), true));
    EXPECT_TRUE(received.empty());
    const auto mine = grpc_framer::encode(make_message("mine"));
    harness.feed(make_data_frame(1, string_view(reinterpret_cast<const char*>(mine.data()), mine.size()), true));
    ASSERT_EQ(received.size(), 1u);
    EXPECT_EQ(received.front(), "mine");
    EXPECT_TRUE(last_seen);
    EXPECT_TRUE(session.started());
    EXPECT_TRUE(session.finished());
    session.finish(grpc_status::ok);
    EXPECT_TRUE(session.finished());
    const auto frames = harness.take_frames();
    EXPECT_EQ(stream_trailer(frames, "grpc-status"), "0");
}

TEST(GrpcHandlerClientStreamExtra, ProcessesFixedResponseAndFallsBackToIdentity) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    grpc_stream_settings settings;
    settings.response_encoding = grpc_compression::gzip;
    settings.grpc_accept_encoding = "identity";
    const auto frame = grpc_framer::encode(make_message("one"));
    vector<string> received;
    grpc_handler::process_client_stream(
            *harness.conn, 1, frame.data(), frame.size(),
            [&received](const grpc_message& message) { received.push_back(message_text(message)); },
            make_message("reply"), settings);
    ASSERT_EQ(received.size(), 1u);
    EXPECT_EQ(received.front(), "one");
    const auto frames = harness.take_frames();
    string encoding;
    for (const auto& item: frames) {
        if (item.type == http2_frame_type::headers && item.stream_id == 1u &&
            (item.flags & http2_flag::end_stream) == http2_flag::none) {
            encoding = header_value(decode_header_block(item.payload), "grpc-encoding");
        }
    }
    EXPECT_TRUE(encoding.empty());
    EXPECT_EQ(stream_trailer(frames, "grpc-status"), "0");
    const auto data = concat_data_frames(frames, 1);
    const auto messages = decode_body(string(reinterpret_cast<const char*>(data.data()), data.size()));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(message_text(messages.front()), "reply");
}

TEST(GrpcHandlerClientStreamExtra, ProcessesProviderResponseWithNullHandler) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    grpc_stream_settings settings;
    settings.response_encoding = grpc_compression::gzip;
    settings.grpc_accept_encoding = "identity";
    const auto frame = grpc_framer::encode(make_message("one"));
    int provider_calls = 0;
    grpc_handler::process_client_stream(
            *harness.conn, 1, frame.data(), frame.size(), function<void(const grpc_message&)>{},
            [&provider_calls] {
                ++provider_calls;
                return make_message("provided");
            },
            settings);
    EXPECT_EQ(provider_calls, 1);
    const auto frames = harness.take_frames();
    EXPECT_EQ(stream_trailer(frames, "grpc-status"), "0");
    const auto data = concat_data_frames(frames, 1);
    const auto messages = decode_body(string(reinterpret_cast<const char*>(data.data()), data.size()));
    ASSERT_EQ(messages.size(), 1u);
    EXPECT_EQ(message_text(messages.front()), "provided");
}

TEST(GrpcClientStreamTest, RejectsUseBeforeStartAndInvalidTarget) {
    reactor ioc;
    http2_client client(ioc);
    grpc_client_stream call(client, "/test.Service/Collect");
    EXPECT_EQ(call.request_compression(), grpc_compression::identity);
    call.set_request_compression(grpc_compression::gzip);
    EXPECT_EQ(call.request_compression(), grpc_compression::gzip);
    call.set_request_compression(grpc_compression::identity);
    call.set_header("x-custom", "value");
    EXPECT_EQ(call.stream_id(), 0u);
    EXPECT_THROW(call.send(make_message("x")), grpc_exception);
    EXPECT_THROW(call.finish(), grpc_exception);
    EXPECT_THROW(ignore = call.receive(), grpc_exception);
    EXPECT_THROW(grpc_client_stream(client, ""), grpc_exception);
    EXPECT_THROW(call.start("", ports{7000}), grpc_exception);
    EXPECT_THROW(call.start("127.0.0.1", ports{0}), grpc_exception);
}

TEST(GrpcClientStreamTest, LocalGuardsAndCustomHeaders) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }
    grpc_test_server_options options;
    grpc_test_tls_server server(cert, key, options);
    {
        reactor ioc;
        http2_client::config config;
        config.verify_ssl = false;
        http2_client client(ioc, config);

        grpc_client_stream call(client, "/test.Service/Collect");
        call.set_header("x-custom", "value");
        call.start("127.0.0.1", server.port(), "https", milliseconds(8000));
        EXPECT_THROW(call.start("127.0.0.1", server.port(), "https", milliseconds(8000)), grpc_exception);
        EXPECT_THROW(call.send(make_message("x", true)), grpc_exception);
        call.send(make_message("one"));
        EXPECT_THROW(static_cast<void>(call.receive(milliseconds(50))), grpc_exception);
        call.finish();
        const grpc_message reply = call.receive(milliseconds(8000));
        EXPECT_EQ(message_text(reply), "aggregate-1");
        EXPECT_THROW(call.send(make_message("late")), grpc_exception);
        call.finish();
        const grpc_message again = call.receive();
        EXPECT_EQ(message_text(again), "aggregate-1");
        EXPECT_GT(call.stream_id(), 0u);
    }
    server.join();
    EXPECT_EQ(server.error(), "");
    ASSERT_EQ(server.received().size(), 1u);
    EXPECT_EQ(server.received().front(), "one");
}

TEST(GrpcClientStreamTest, StartMapsConnectionFailureToGrpcException) {
    reactor ioc;
    http2_client::config config;
    config.verify_ssl = false;
    config.connect_timeout = milliseconds(500);
    http2_client client(ioc, config);
    grpc_client_stream call(client, "/test.Service/Collect");
    bool threw = false;
    try {
        call.start("127.0.0.1", ports{1}, "https", milliseconds(500));
    } catch (const grpc_exception& e) {
        threw = true;
        EXPECT_NE(e.status, grpc_status::ok);
    }
    EXPECT_TRUE(threw);
    EXPECT_EQ(call.stream_id(), 0u);
}

TEST(GrpcClientStreamTest, MapsMalformedResponseMetadataAndBodies) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }
    struct raw_case {
        grpc_test_server_options options;
        grpc_status status{grpc_status::internal};
        string expected_message;
    };

    grpc_message compressed;
    compressed.compressed = true;
    compressed.payload = {static_cast<byte_t>(0x1f), static_cast<byte_t>(0x8b)};
    const auto compressed_frame = grpc_framer::encode(compressed);
    const auto first_frame = grpc_framer::encode(make_message("a"));
    const auto second_frame = grpc_framer::encode(make_message("b"));
    string multiple(reinterpret_cast<const char*>(first_frame.data()), first_frame.size());
    multiple.append(reinterpret_cast<const char*>(second_frame.data()), second_frame.size());
    string malformed("\x01\x00", 2);
    string compressed_body(reinterpret_cast<const char*>(compressed_frame.data()), compressed_frame.size());

    vector<raw_case> cases;
    {
        raw_case item;
        item.options.raw_http_status = 500;
        item.expected_message = "unexpected HTTP status 500";
        cases.push_back(move(item));
    }
    {
        raw_case item;
        item.options.raw_content_type.clear();
        item.expected_message = "missing application/grpc content-type";
        cases.push_back(move(item));
    }
    {
        raw_case item;
        item.options.raw_omit_grpc_status = true;
        item.options.raw_grpc_message = "x";
        item.status = grpc_status::unknown;
        item.expected_message = "missing grpc-status trailer";
        cases.push_back(move(item));
    }
    {
        raw_case item;
        item.options.raw_grpc_status = "1x";
        item.status = grpc_status::unknown;
        item.expected_message = "invalid grpc-status trailer";
        cases.push_back(move(item));
    }
    {
        raw_case item;
        item.options.raw_grpc_status = "5";
        item.options.raw_grpc_message = "bad%20input";
        item.status = grpc_status::not_found;
        item.expected_message = "bad input";
        cases.push_back(move(item));
    }
    {
        raw_case item;
        item.options.raw_grpc_status = "7";
        item.status = grpc_status::permission_denied;
        item.expected_message = "gRPC call failed";
        cases.push_back(move(item));
    }
    {
        raw_case item;
        item.options.raw_body = malformed;
        item.expected_message = "malformed gRPC response frame";
        cases.push_back(move(item));
    }
    {
        raw_case item;
        item.expected_message = "expected exactly one response message";
        cases.push_back(move(item));
    }
    {
        raw_case item;
        item.options.raw_body = multiple;
        item.expected_message = "expected exactly one response message";
        cases.push_back(move(item));
    }
    {
        raw_case item;
        item.options.raw_body = compressed_body;
        item.expected_message = "requires a negotiated encoding";
        cases.push_back(move(item));
    }

    for (auto& item: cases) {
        item.options.raw_response = true;
        grpc_test_tls_server server(cert, key, item.options);
        {
            reactor ioc;
            http2_client::config config;
            config.verify_ssl = false;
            http2_client client(ioc, config);
            grpc_client_stream call(client, "/test.Service/Collect");
            call.start("127.0.0.1", server.port(), "https", milliseconds(4000));
            call.send(make_message("payload"));
            bool threw = false;
            try {
                static_cast<void>(call.finish_and_receive(milliseconds(4000)));
            } catch (const grpc_exception& e) {
                threw = true;
                EXPECT_EQ(e.status, item.status);
                EXPECT_NE(string(e.what()).find(item.expected_message), string::npos) << e.what();
            }
            EXPECT_TRUE(threw);
            EXPECT_EQ(call.status(), item.status);
        }
        server.join();
        EXPECT_EQ(server.error(), "");
    }
}

TEST(GrpcStandards, UnaryCorruptCompressedRequestReturnsInternal) {
#ifdef NEFORCE_SUPPORT_ZLIB
    grpc_message corrupt;
    corrupt.compressed = true;
    corrupt.payload = {static_cast<byte_t>(0x1f), static_cast<byte_t>(0x8b), static_cast<byte_t>(0x08),
                       static_cast<byte_t>(0x00), static_cast<byte_t>(0x00)};
    http_request request = make_unary_request(corrupt, "identity, gzip", "gzip");
    grpc_handler handler;
    http_response response;
    bool called = false;
    handler.process_unary(request, response, [&called](const grpc_message&) {
        called = true;
        return grpc_message{};
    });
    EXPECT_FALSE(called);
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], to_string(static_cast<int>(grpc_status::internal)));
    EXPECT_FALSE(grpc_handler::decode_message(response.trailers["grpc-message"].view()).empty());
#endif
}
