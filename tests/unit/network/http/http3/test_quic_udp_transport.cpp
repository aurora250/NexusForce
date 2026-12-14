#include "../../../../../src/network/http/http3/quic_udp_receive.hpp"
#include <NeForce/core/file/file.hpp>
#include <NeForce/network/http/http3/quic_udp_transport.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::read_text_file;
using neforce::test::resolve_test_certificate;

namespace {
    // Instrumented runs (valgrind) execute the same exchange orders of magnitude slower,
    // so the io timeout must not be tight enough for the machine, only tight enough to bound a hang.
    const auto io_timeout = milliseconds(60000);

    struct server_thread_guard {
        atomic<bool>& done;
        thread& worker;

        void join() {
            done = true;
            if (worker.joinable()) {
                worker.join();
            }
        }

        ~server_thread_guard() { join(); }
    };

    void establish_direct(quic_udp_server& server, const uint16_t connect_port, shared_ptr<quic_udp_transport>& client,
                          shared_ptr<quic_udp_transport>& accepted) {
        thread accept_thread([&server, &accepted] { accepted = server.accept(milliseconds(5000)); });
        this_thread::sleep_for(milliseconds(50));
        client = quic_udp_client::connect("127.0.0.1", connect_port, false, milliseconds(5000));
        accept_thread.join();
    }

    bool wait_settled(const shared_ptr<quic_udp_transport>& transport,
                      const milliseconds timeout = milliseconds(2000)) {
        const auto deadline = steady_clock::now() + timeout;
        while (steady_clock::now() < deadline) {
            if (transport->bytes_in_flight() == 0 && transport->acked_packets() > 0) {
                return true;
            }
            this_thread::sleep_for(milliseconds(5));
        }
        return false;
    }

    class quic_udp_proxy {
    public:
        explicit quic_udp_proxy(const uint16_t target_port) :
        target_(ip_address::parse("127.0.0.1", ports(target_port)).value()) {
            socket_.open(ip_family::inet4);
            socket_.set_receive_timeout(milliseconds(1));
            socket_.bind(ip_address::parse("127.0.0.1", ports(0)).value());
            port_ = socket_.local_endpoint().value().port().value();
            worker_ = thread([this] { run(); });
        }

        ~quic_udp_proxy() {
            stop_ = true;
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        quic_udp_proxy(const quic_udp_proxy&) = delete;
        quic_udp_proxy& operator=(const quic_udp_proxy&) = delete;

        NEFORCE_NODISCARD uint16_t port() const noexcept { return port_; }

        void drop_next_client_packets(const uint64_t count) noexcept { drop_count_ = count; }

        void drop_server_packets(const bool enabled) noexcept { drop_server_packets_ = enabled; }

        bool saw_server_packet() const noexcept { return saw_server_packet_.load(); }

    private:
        void run() {
            byte_t buffer[65536] = {};
            while (!stop_) {
                try {
                    auto result =
                            socket_.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
                    if (result.first <= 0) {
                        continue;
                    }
                    const char* data = reinterpret_cast<const char*>(buffer);
                    const size_t size = static_cast<size_t>(result.first);
                    if (result.second.port() == target_.port()) {
                        saw_server_packet_ = true;
                        if (has_client_ && !drop_server_packets_) {
                            socket_.send_to(memory_view<const char>(data, size), client_);
                        }
                    } else {
                        client_ = result.second;
                        has_client_ = true;
                        if (drop_count_ > 0) {
                            --drop_count_;
                            continue;
                        }
                        socket_.send_to(memory_view<const char>(data, size), target_);
                    }
                } catch (...) {
                    continue;
                }
            }
        }

        udp_socket socket_;
        ip_address target_;
        ip_address client_;
        bool has_client_ = false;
        uint16_t port_ = 0;
        atomic<uint64_t> drop_count_{0};
        atomic<bool> drop_server_packets_{false};
        atomic<bool> saw_server_packet_{false};
        atomic<bool> stop_{false};
        thread worker_;
    };
} // namespace


TEST(QuicUdpHandshakeTest, ClientServerCompleteTlsHandshakeOverUdp) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    shared_ptr<quic_udp_transport> server_transport;
    atomic<bool> server_done{false};
    exception_ptr server_error;
    thread server_thread([&] {
        try {
            server_transport = server.accept(io_timeout);
        } catch (...) {
            server_error = current_exception();
        }
    });
    server_thread_guard guard{server_done, server_thread};
    this_thread::sleep_for(milliseconds(50));

    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, io_timeout);
    guard.join();
    if (server_error) {
        try {
            rethrow_exception(server_error);
        } catch (const exception& e) {
            FAIL() << "server error: " << e.what();
        }
    }
    ASSERT_NE(client, nullptr);
    ASSERT_NE(server_transport, nullptr);
    EXPECT_TRUE(client->connected());
    EXPECT_TRUE(server_transport->connected());
}

TEST(QuicUdpHttp3Test, GetOverRealUdpTlsAndHttp3) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    http_router router;
    router.get("/hello", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_header("content-type", "text/plain");
        response.body = "h3-over-udp";
    });

    atomic<bool> server_done{false};
    exception_ptr server_error;
    shared_ptr<quic_udp_transport> server_transport;
    thread server_thread([&] {
        try {
            server_transport = server.accept(io_timeout);
            if (server_transport == nullptr) {
                return;
            }
            http3_server h3(*server_transport, router);
            h3.start();
            while (!server_done) {
                this_thread::sleep_for(milliseconds(10));
            }
        } catch (...) {
            server_error = current_exception();
            server_done = true;
        }
    });
    server_thread_guard guard{server_done, server_thread};
    this_thread::sleep_for(milliseconds(50));

    auto client_transport = quic_udp_client::connect("127.0.0.1", server.port(), false, io_timeout);
    ASSERT_NE(client_transport, nullptr);
    http3_client client(*client_transport);
    client.start();

    http_client_request request;
    request.method = http_method::GET();
    request.scheme = "https";
    request.host = "localhost";
    request.path = "/hello";
    const auto response = client.request(request, io_timeout);

    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "h3-over-udp");
    EXPECT_EQ(response.header("content-type"), "text/plain");

    EXPECT_FALSE(client_transport->migrate(0));
    ASSERT_TRUE(client_transport->connected());
    const auto second = client.request(request, io_timeout);
    EXPECT_EQ(second.status, 200u);
    EXPECT_EQ(second.body, "h3-over-udp");
}

TEST(QuicUdpReceiveLimitsTest, AcceptsDatagramsThroughAdvertisedPayloadLimit) {
    namespace receive = neforce::http::inner;
    EXPECT_FALSE(receive::quic_udp_payload_allowed(0));
    EXPECT_TRUE(receive::quic_udp_payload_allowed(quic_min_initial_udp_payload_size));
    EXPECT_TRUE(receive::quic_udp_payload_allowed(receive::quic_udp_max_payload));
    EXPECT_FALSE(receive::quic_udp_payload_allowed(receive::quic_udp_max_payload + 1));
}

TEST(QuicUdpReceiveLimitsTest, ReassemblesOutOfOrderCryptoAtExactLimit) {
    using neforce::http::inner::quic_crypto_max_reassembly;
    neforce::http::inner::quic_crypto_reassembly reassembly;
    const byte_vector prefix(quic_crypto_max_reassembly.bytes() - 2, 0x5a);
    const byte_vector tail{0x5a, 0x7b, 0x9c};
    ASSERT_TRUE(reassembly.add(prefix.size() - 1, tail));
    EXPECT_TRUE(reassembly.contiguous().empty());
    ASSERT_TRUE(reassembly.add(0, prefix));
    ASSERT_EQ(reassembly.contiguous().size(), quic_crypto_max_reassembly);
    EXPECT_EQ(reassembly.contiguous()[prefix.size()], 0x7b);
    EXPECT_EQ(reassembly.contiguous().back(), 0x9c);
    EXPECT_TRUE(reassembly.add(prefix.size() - 1, tail));
    EXPECT_FALSE(reassembly.add(quic_crypto_max_reassembly.bytes(), byte_vector{0x01}));
    EXPECT_EQ(reassembly.contiguous().size(), quic_crypto_max_reassembly);
}

TEST(QuicUdpDeadlineTest, IdleExpiryUsesNegotiatedTimeoutWithThreePtoFloor) {
    using neforce::http::inner::quic_udp_idle_expired;
    EXPECT_FALSE(quic_udp_idle_expired(milliseconds(999), milliseconds(1000), milliseconds(100)));
    EXPECT_TRUE(quic_udp_idle_expired(milliseconds(1000), milliseconds(1000), milliseconds(100)));
    EXPECT_FALSE(quic_udp_idle_expired(milliseconds(299), milliseconds(200), milliseconds(100)));
    EXPECT_TRUE(quic_udp_idle_expired(milliseconds(300), milliseconds(200), milliseconds(100)));
}

TEST(QuicUdpDeadlineTest, TimedOutHandshakeRouteAcceptsSameClientsRetry) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    quic_udp_proxy proxy(server.port());
    proxy.drop_server_packets(true);
    shared_ptr<quic_udp_transport> client;
    thread connecting(
            [&] { client = quic_udp_client::connect("127.0.0.1", proxy.port(), false, milliseconds(10000)); });
    atomic<bool> done{false};
    server_thread_guard guard{done, connecting};
    const auto expired = server.accept(milliseconds(900));
    EXPECT_EQ(expired, nullptr);
    EXPECT_TRUE(proxy.saw_server_packet());

    proxy.drop_server_packets(false);
    const auto accepted = server.accept(milliseconds(6500));
    guard.join();
    ASSERT_NE(accepted, nullptr);
    ASSERT_NE(client, nullptr);
    EXPECT_TRUE(accepted->connected());
    EXPECT_TRUE(client->connected());
}

TEST(QuicUdpRecoveryTest, BothPeersCanInitiateKeyUpdateAndDrainStream) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    shared_ptr<quic_udp_transport> client;
    shared_ptr<quic_udp_transport> accepted;
    establish_direct(server, server.port(), client, accepted);
    ASSERT_NE(client, nullptr);
    ASSERT_NE(accepted, nullptr);
    atomic<size_t> client_received{0};
    atomic<size_t> server_received{0};
    client->set_receive_handler(
            [&](uint64_t, bool, const byte_t*, size_t size, bool) { client_received.fetch_add(size); });
    accepted->set_receive_handler(
            [&](uint64_t, bool, const byte_t*, size_t size, bool) { server_received.fetch_add(size); });
    const auto exchange = [&](quic_udp_transport& sender) {
        const auto id = sender.open_bidirectional();
        const byte_t value = 0x5a;
        EXPECT_EQ(sender.send_stream(id, false, &value, 1, true), http3_send_result::accepted);
        EXPECT_TRUE(sender.drain(milliseconds(5000)));
    };
    exchange(*client);
    EXPECT_TRUE(client->request_key_update());
    exchange(*client);
    exchange(*accepted);
    EXPECT_TRUE(accepted->request_key_update());
    exchange(*accepted);
    exchange(*client);
    client->close_connection(http3_error::no_error);
    const auto deadline = steady_clock::now() + milliseconds(2000);
    while (accepted->connected() && steady_clock::now() < deadline) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_FALSE(client->connected());
    EXPECT_FALSE(accepted->connected());
    client->set_receive_handler({});
    accepted->set_receive_handler({});
    EXPECT_EQ(client_received.load(), 2u);
    EXPECT_EQ(server_received.load(), 3u);
}

TEST(QuicUdpRecoveryTest, AckReducesBytesInFlightAndGrowsCwnd) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    shared_ptr<quic_udp_transport> client;
    shared_ptr<quic_udp_transport> accepted;
    establish_direct(server, server.port(), client, accepted);
    ASSERT_NE(client, nullptr);
    ASSERT_NE(accepted, nullptr);
    ASSERT_TRUE(wait_settled(client));

    const uint64_t acked_before = client->acked_packets();
    const uint64_t cwnd_before = client->cwnd();
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, static_cast<uint64_t>(-1));
    byte_vector data(4096, 0x61);
    ASSERT_EQ(client->send_stream(stream_id, false, data.data(), data.size(), false), http3_send_result::accepted);

    bool completed = false;
    const auto deadline = steady_clock::now() + milliseconds(3000);
    while (steady_clock::now() < deadline) {
        if (client->acked_packets() > acked_before && client->bytes_in_flight() == 0) {
            completed = true;
            break;
        }
        this_thread::sleep_for(milliseconds(5));
    }
    EXPECT_TRUE(completed);
    EXPECT_GT(client->cwnd(), cwnd_before);
}

TEST(QuicUdpRecoveryTest, LargeWriteResumesAfterFlowControlAndPreservesFinOrdering) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    shared_ptr<quic_udp_transport> client;
    shared_ptr<quic_udp_transport> accepted;
    establish_direct(server, server.port(), client, accepted);
    ASSERT_NE(client, nullptr);
    ASSERT_NE(accepted, nullptr);
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, static_cast<uint64_t>(-1));

    byte_vector payload(1100 * 1024);
    for (size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<byte_t>((i / 31) % 251);
    }
    byte_vector received;
    atomic<bool> complete{false};
    atomic<bool> too_large{false};
    accepted->set_receive_handler([&](uint64_t id, bool, const byte_t* data, size_t len, bool fin) {
        if (id == stream_id) {
            if (len != 0) {
                received.insert(received.end(), data, data + len);
                if (received.size() > payload.size()) {
                    too_large = true;
                }
            }
            if (fin) {
                complete = true;
            }
        }
    });
    const auto first = client->send_stream(stream_id, false, payload.data(), payload.size() - 7, false);
    const auto last = client->send_stream(stream_id, false, payload.data() + payload.size() - 7, 7, true);
    const auto after_fin = client->send_stream(stream_id, false, payload.data(), 1, false);
    const auto deadline = steady_clock::now() + io_timeout;
    while (!complete && client->connected() && steady_clock::now() < deadline &&
           client->retransmitted_packets() < 1000) {
        this_thread::sleep_for(milliseconds(5));
    }
    accepted->set_receive_handler({});
    EXPECT_EQ(first, http3_send_result::accepted);
    EXPECT_EQ(last, http3_send_result::accepted);
    EXPECT_EQ(after_fin, http3_send_result::failed);
    EXPECT_TRUE(complete) << received.size() << " bytes received, " << client->acked_packets() << " ACKed packets, "
                          << client->retransmitted_packets() << " retransmissions, " << client->bytes_in_flight()
                          << " bytes in flight";
    EXPECT_FALSE(too_large);
    EXPECT_TRUE(received == payload);
}

TEST(QuicUdpFlowControlTest, ManualCreditAndCancellationPreserveOtherStreams) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    shared_ptr<quic_udp_transport> client;
    shared_ptr<quic_udp_transport> accepted;
    establish_direct(server, server.port(), client, accepted);
    ASSERT_NE(client, nullptr);
    ASSERT_NE(accepted, nullptr);
    const auto cancelled = client->open_bidirectional();
    const auto retained = client->open_bidirectional();
    const byte_vector body(320 * 1024, 0x55);
    atomic<size_t> cancelled_bytes{0};
    atomic<size_t> retained_bytes{0};
    atomic<bool> retained_fin{false};
    atomic<uint64_t> peer_error{0};

    accepted->set_manual_receive_credit(true);
    accepted->set_stream_error_handler([&](uint64_t id, uint64_t error) {
        if (id == cancelled) {
            peer_error = error;
        }
    });
    accepted->set_receive_handler([&](uint64_t id, bool, const byte_t*, size_t size, bool fin) {
        if (id == cancelled) {
            cancelled_bytes.fetch_add(size);
        } else if (id == retained) {
            retained_bytes.fetch_add(size);
            retained_fin = fin;
        }
    });
    const auto wait_for = [](const auto& condition) {
        const auto deadline = steady_clock::now() + io_timeout;
        while (!condition() && steady_clock::now() < deadline) {
            this_thread::sleep_for(milliseconds(5));
        }
        return condition();
    };
    EXPECT_EQ(client->send_stream(cancelled, false, body.data(), body.size(), false), http3_send_result::accepted);
    EXPECT_EQ(client->send_stream(retained, false, body.data(), body.size(), true), http3_send_result::accepted);
    EXPECT_TRUE(wait_for([&] { return cancelled_bytes >= 256 * 1024 && retained_bytes >= 256 * 1024; }));
    EXPECT_EQ(cancelled_bytes.load(), 256 * 1024);
    EXPECT_EQ(retained_bytes.load(), 256 * 1024);
    EXPECT_FALSE(retained_fin.load());

    client->cancel_stream(cancelled, http3_error::request_cancelled);
    EXPECT_TRUE(wait_for([&] { return peer_error == static_cast<uint64_t>(http3_error::request_cancelled); }));
    EXPECT_EQ(client->send_stream(cancelled, false, body.data(), 1, false), http3_send_result::failed);
    accepted->consume_stream_data(retained, 256 * 1024);
    EXPECT_TRUE(wait_for([&] { return retained_fin.load(); }));
    EXPECT_EQ(retained_bytes.load(), body.size());
    EXPECT_TRUE(client->connected());
    EXPECT_TRUE(accepted->connected());
    accepted->set_receive_handler({});
    accepted->set_stream_error_handler({});
}

TEST(QuicUdpRecoveryTest, LostPacketsAreDetectedAndRetransmitted) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    quic_udp_proxy proxy(server.port());
    shared_ptr<quic_udp_transport> client;
    shared_ptr<quic_udp_transport> accepted;
    establish_direct(server, proxy.port(), client, accepted);
    ASSERT_NE(client, nullptr);
    ASSERT_NE(accepted, nullptr);
    ASSERT_TRUE(wait_settled(client));
    this_thread::sleep_for(milliseconds(50));

    const uint64_t lost_before = client->lost_packets();
    const uint64_t retransmitted_before = client->retransmitted_packets();
    proxy.drop_next_client_packets(5);

    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, static_cast<uint64_t>(-1));
    byte_vector data(16, 0x42);
    for (int index = 0; index < 6; ++index) {
        client->send_stream(stream_id, false, data.data(), data.size(), index == 5);
    }

    bool detected = false;
    const auto deadline = steady_clock::now() + milliseconds(3000);
    while (steady_clock::now() < deadline) {
        if (client->lost_packets() > lost_before && client->retransmitted_packets() > retransmitted_before) {
            detected = true;
            break;
        }
        this_thread::sleep_for(milliseconds(5));
    }
    EXPECT_TRUE(detected);
}

TEST(QuicUdpRecoveryTest, PtoRetransmitsWhenAckIsWithheld) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    quic_udp_proxy proxy(server.port());
    shared_ptr<quic_udp_transport> client;
    shared_ptr<quic_udp_transport> accepted;
    establish_direct(server, proxy.port(), client, accepted);
    ASSERT_NE(client, nullptr);
    ASSERT_NE(accepted, nullptr);
    ASSERT_TRUE(wait_settled(client));
    this_thread::sleep_for(milliseconds(50));

    const uint64_t lost_before = client->lost_packets();
    const uint64_t retransmitted_before = client->retransmitted_packets();
    proxy.drop_next_client_packets(1000);

    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, static_cast<uint64_t>(-1));
    byte_vector data(8, 0x43);
    client->send_stream(stream_id, false, data.data(), data.size(), true);

    bool retransmitted = false;
    const auto deadline = steady_clock::now() + milliseconds(3000);
    while (steady_clock::now() < deadline) {
        if (client->retransmitted_packets() > retransmitted_before) {
            retransmitted = true;
            break;
        }
        this_thread::sleep_for(milliseconds(5));
    }
    EXPECT_TRUE(retransmitted);
    EXPECT_EQ(client->lost_packets(), lost_before);
}
