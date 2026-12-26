#include <NeForce/core/container/deque.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/sync/condition_variable.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/http/http3/quic_protocol.hpp>
#include <NeForce/network/http/http3/quic_udp_transport.hpp>
#include <NeForce/network/udp_socket.hpp>
#include "quic_connection.hpp"
#include "quic_packet_protection.hpp"
#include "quic_recovery.hpp"
#include "quic_tls13.hpp"
#include "quic_udp_receive.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    byte_vector extract_dcid(const_byte_view packet);

    constexpr auto max_udp_routes = 128_B;
    constexpr auto max_route_datagrams = 64_B;
    constexpr auto max_initial_datagrams = 64_B;
    constexpr auto max_queued_packets = 512_B;
    constexpr auto max_sent_records = 4_KB;
    constexpr milliseconds max_handshake_timeout{10000};
    constexpr milliseconds local_idle_timeout{30000};
    constexpr uint64_t key_update_packet_threshold = uint64_t{1} << 22;
    constexpr uint64_t key_packet_limit = uint64_t{1} << 23;

    struct queued_datagram {
        byte_vector bytes;
        ip_address peer;
        steady_clock::time_point received_at_;
    };

    struct udp_peer_route {
        ip_address peer;
        vector<byte_vector> connection_ids;
        deque<queued_datagram> packets;
    };

    class quic_udp_endpoint {
        udp_socket socket_;
        mutable mutex mutex_;
        mutex send_mutex_;
        condition_variable changed_;
        deque<queued_datagram> pending_initials_;
        vector<shared_ptr<udp_peer_route>> routes_;
        atomic<bool> stopping_{false};
        thread receiver_;

        static bool is_initial(const byte_vector& bytes) {
            return bytes.size() >= quic_min_initial_udp_payload_size && (bytes[0] & 0xc0) == 0xc0 &&
                   (bytes[0] & 0x30) == 0;
        }

        static bool has_connection_id(const byte_vector& bytes, const byte_vector& cid) {
            if (cid.empty() || bytes.empty()) {
                return false;
            }
            if ((bytes[0] & 0x80) != 0) {
                if (bytes.size() < 6 || bytes[5] != cid.size() || 6 + cid.size() > bytes.size()) {
                    return false;
                }
                return memory_compare(bytes.data() + 6, cid.data(), cid.size()) == 0;
            }
            return cid.size() == 8 && bytes.size() >= 9 && memory_compare(bytes.data() + 1, cid.data(), 8) == 0;
        }

        void receive_loop() {
            byte_t buffer[65536] = {};
            while (!stopping_) {
                try {
                    auto received =
                            socket_.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
                    if (!inner::quic_udp_payload_allowed(static_cast<size_t>(received.first))) {
                        continue;
                    }
                    queued_datagram packet;
                    packet.bytes.assign(buffer, buffer + received.first);
                    packet.peer = received.second;
                    packet.received_at_ = steady_clock::now();
                    lock<mutex> guard(mutex_);
                    shared_ptr<udp_peer_route> route;
                    for (const auto& candidate: routes_) {
                        for (const auto& cid: candidate->connection_ids) {
                            if (has_connection_id(packet.bytes, cid) &&
                                (cid == candidate->connection_ids.front() || packet.peer == candidate->peer)) {
                                route = candidate;
                                break;
                            }
                        }
                        if (route != nullptr) {
                            break;
                        }
                    }
                    if (route != nullptr) {
                        if (packet.peer == route->peer && route->packets.size() < max_route_datagrams.bytes()) {
                            route->packets.push_back(move(packet));
                            changed_.notify_all();
                        }
                    } else if (is_initial(packet.bytes)) {
                        expire_initials_locked(packet.received_at_);
                        if (pending_initials_.size() < max_initial_datagrams.bytes()) {
                            pending_initials_.push_back(move(packet));
                            changed_.notify_all();
                        }
                    }
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // ignore
                }
            }
        }

        void expire_initials_locked(const steady_clock::time_point now) {
            while (!pending_initials_.empty() &&
                   now - pending_initials_.front().received_at_ >= max_handshake_timeout) {
                pending_initials_.pop_front();
            }
        }

    public:
        quic_udp_endpoint(ports port) {
            socket_.open(ip_family::inet4);
            socket_.set_receive_timeout(milliseconds(50));
            socket_.bind(ip_address::parse("0.0.0.0", port).value());
            receiver_ = thread([this] { receive_loop(); });
        }

        ~quic_udp_endpoint() {
            stopping_ = true;
            changed_.notify_all();
            if (receiver_.joinable()) {
                receiver_.join();
            }
        }

        ports port() const { return socket_.local_endpoint().value().port(); }

        bool accept_initial(queued_datagram& packet, milliseconds timeout, const byte_vector& server_cid,
                            byte_vector& original_cid, shared_ptr<udp_peer_route>& registered) {
            unique_lock<mutex> guard(mutex_);
            const auto deadline = steady_clock::now() + timeout;
            if (!changed_.wait_until(guard, deadline,
                                     [this] {
                                         expire_initials_locked(steady_clock::now());
                                         return stopping_ ||
                                                (!pending_initials_.empty() && routes_.size() < max_udp_routes.bytes());
                                     }) ||
                stopping_) {
                return false;
            }
            packet = move(pending_initials_.front());
            pending_initials_.pop_front();
            original_cid = extract_dcid(const_byte_view(packet.bytes.data(), packet.bytes.size()));
            if (original_cid.size() < 8 || original_cid.size() > 20) {
                return false;
            }
            auto route = make_shared<udp_peer_route>();
            route->peer = packet.peer;
            route->connection_ids.push_back(server_cid);
            route->connection_ids.push_back(original_cid);
            for (auto it = pending_initials_.begin(); it != pending_initials_.end();) {
                if (it->peer == packet.peer && has_connection_id(it->bytes, original_cid)) {
                    route->packets.push_back(move(*it));
                    it = pending_initials_.erase(it);
                } else {
                    ++it;
                }
            }
            routes_.push_back(route);
            registered = move(route);
            return true;
        }

        void remove_peer(const shared_ptr<udp_peer_route>& route) {
            if (route == nullptr) {
                return;
            }
            lock<mutex> guard(mutex_);
            for (auto it = routes_.begin(); it != routes_.end();) {
                if (*it == route) {
                    it = routes_.erase(it);
                } else {
                    ++it;
                }
            }
            route->packets.clear();
            changed_.notify_all();
        }

        bool receive(const shared_ptr<udp_peer_route>& route, queued_datagram& packet, milliseconds timeout) {
            unique_lock<mutex> guard(mutex_);
            const auto deadline = steady_clock::now() + timeout;
            if (!changed_.wait_until(guard, deadline, [&] { return stopping_ || !route->packets.empty(); }) ||
                stopping_) {
                return false;
            }
            packet = move(route->packets.front());
            route->packets.pop_front();
            return true;
        }

        bool send(const byte_vector& bytes, const ip_address& peer) {
            lock<mutex> guard(send_mutex_);
            try {
                return socket_.send_to(
                               memory_view<const char>(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                               peer) == static_cast<ssize_t>(bytes.size());
            } catch (...) {
                return false;
            }
        }
    };

    constexpr size_t crypto_chunk = 900;
    constexpr auto local_max_data = 1_MB;
    constexpr auto local_max_stream_data = 256_KB;

    // Streams are reclaimed by refresh_max_streams_locked after delivery,
    // which raises MAX_STREAMS so long-lived HTTP/3 connections can keep opening request streams.

    constexpr auto local_max_streams = 4_KB;
    constexpr auto send_size_slack = 128_B;
    constexpr auto stream_chunk = quic_min_initial_udp_payload_size - send_size_slack;
    constexpr auto max_pending_stream_bytes = 16_MB;
    constexpr auto max_pending_stream_writes = 4_KB;
    constexpr auto receive_credit_threshold = 16_KB;
    constexpr size_t stream_burst_packets = 8;
    constexpr milliseconds timer_granularity = 5;
    constexpr milliseconds reader_timeout = 10;

    milliseconds current_time() { return steady_clock::now().since_epoch().to_milli(); }

    byte_vector new_connection_id() {
        const uint64_t random = secret::next_uint64();
        byte_vector cid(sizeof(random));
        memory_copy(cid.data(), &random, sizeof(random));
        return cid;
    }

    constexpr uint16_t tls_extension_quic_transport_parameters = 0x0039;
    constexpr uint8_t tls_handshake_client_hello = 1;
    constexpr uint8_t tls_handshake_encrypted_extensions = 8;

    uint16_t read_u16(const byte_t* data) {
        return static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | static_cast<uint16_t>(data[1]));
    }

    uint32_t read_u24(const byte_t* data) {
        return (static_cast<uint32_t>(data[0]) << 16) | (static_cast<uint32_t>(data[1]) << 8) |
               static_cast<uint32_t>(data[2]);
    }

    bool find_tls_extension(const byte_t* extensions, const size_t length, byte_vector& output) {
        size_t offset = 0;
        while (offset + 4 <= length) {
            const uint16_t type = read_u16(extensions + offset);
            const uint16_t extension_length = read_u16(extensions + offset + 2);
            offset += 4;
            if (offset + extension_length > length) {
                return false;
            }
            if (type == tls_extension_quic_transport_parameters) {
                output.assign(extensions + offset, extensions + offset + extension_length);
                return true;
            }
            offset += extension_length;
        }
        return false;
    }

    bool extract_client_hello_transport_parameters(const byte_vector& message, byte_vector& output) {
        if (message.size() < 4 || message[0] != tls_handshake_client_hello) {
            return false;
        }
        const size_t body_length = read_u24(message.data() + 1);
        if (body_length + 4 != message.size() || body_length < 2 + 32 + 1) {
            return false;
        }
        const byte_t* body = message.data() + 4;
        size_t offset = 2 + 32;
        const size_t session_id_length = body[offset++];
        if (offset + session_id_length + 2 + 1 > body_length) {
            return false;
        }
        offset += session_id_length;
        const size_t cipher_length = read_u16(body + offset);
        offset += 2;
        if (offset + cipher_length + 1 > body_length) {
            return false;
        }
        offset += cipher_length;
        const size_t compression_length = body[offset++];
        if (offset + compression_length + 2 > body_length) {
            return false;
        }
        offset += compression_length;
        const size_t extensions_length = read_u16(body + offset);
        offset += 2;
        if (offset + extensions_length > body_length) {
            return false;
        }
        return find_tls_extension(body + offset, extensions_length, output);
    }

    bool extract_server_flight_transport_parameters(const byte_vector& flight, byte_vector& output) {
        size_t offset = 0;
        while (offset + 4 <= flight.size()) {
            const uint8_t type = flight[offset];
            const size_t length = read_u24(flight.data() + offset + 1);
            if (offset + 4 + length > flight.size()) {
                return false;
            }
            if (type == tls_handshake_encrypted_extensions) {
                if (length < 2) {
                    return false;
                }
                const byte_t* body = flight.data() + offset + 4;
                const size_t extensions_length = read_u16(body);
                if (2 + extensions_length > length) {
                    return false;
                }
                return find_tls_extension(body + 2, extensions_length, output);
            }
            offset += 4 + length;
        }
        return false;
    }

    byte_vector extract_dcid(const_byte_view packet) {
        if (packet.size() < 7 || (packet[0] & 0x80) == 0) {
            return {};
        }
        const uint8_t dcid_length = packet[5];
        if (6 + dcid_length > packet.size()) {
            return {};
        }
        return byte_vector(packet.data() + 6, packet.data() + 6 + dcid_length);
    }

    bool decode_payload(const byte_vector& payload, vector<quic_frame>& frames) {
        try {
            frames = quic_decode_frames(const_byte_view(payload.data(), payload.size()));
            return true;
        } catch (...) {
            return false;
        }
    }

    bool frame_allowed_in_space(const quic_packet_space space, const quic_frame_type type) noexcept {
        if (space == quic_packet_space::application) {
            return true;
        }
        switch (type) {
            case quic_frame_type::padding:
            case quic_frame_type::ping:
            case quic_frame_type::ack:
            case quic_frame_type::ack_ecn:
            case quic_frame_type::crypto:
            case quic_frame_type::connection_close_transport:
            case quic_frame_type::connection_close_application:
                return true;
            default:
                return false;
        }
    }

    uint64_t transport_error_code(const quic_connection_error error) noexcept {
        switch (error) {
            case quic_connection_error::stream_limit:
                return 0x04;
            case quic_connection_error::stream_flow_control:
            case quic_connection_error::connection_flow_control:
                return 0x03;
            case quic_connection_error::invalid_stream:
            case quic_connection_error::stream_state:
                return 0x05;
            case quic_connection_error::final_size:
                return 0x06;
            case quic_connection_error::frame_error:
                return 0x07;
            default:
                return 0;
        }
    }

    bool acked_by_ranges(const uint64_t packet_number, const vector<quic_ack_range>& ranges) {
        for (const quic_ack_range& range: ranges) {
            if (packet_number >= range.smallest && packet_number <= range.largest) {
                return true;
            }
        }
        return false;
    }

    bool frame_is_ack_eliciting(const quic_frame_type type) {
        return type != quic_frame_type::ack && type != quic_frame_type::ack_ecn && type != quic_frame_type::padding &&
               type != quic_frame_type::connection_close_transport &&
               type != quic_frame_type::connection_close_application;
    }

    struct stream_delivery {
        uint64_t stream_id = 0;
        bool unidirectional = false;
        byte_vector data;
        bool fin = false;
        optional<uint64_t> error_;
    };
} // namespace


struct quic_udp_transport::impl {
    struct sent_record {
        quic_packet_space space = quic_packet_space::initial;
        uint64_t packet_number = 0;
        milliseconds sent_time{0};
        uint64_t size = 0;
        vector<quic_frame> retransmittable;
    };

    struct queued_packet {
        quic_packet_space space = quic_packet_space::application;
        byte_vector payload;
        vector<quic_frame> retransmittable;
    };

    struct stream_write {
        byte_vector data_;
        size_t offset_{0};
        bool fin_{false};
    };

    struct pending_stream {
        deque<stream_write> writes_;
        bool fin_queued_{false};
    };

    udp_socket socket;
    shared_ptr<quic_udp_endpoint> endpoint;
    shared_ptr<udp_peer_route> peer_route;
    ip_address peer;
    uint64_t pre_validation_received_{0};
    uint64_t pre_validation_sent_{0};
    milliseconds idle_timeout_{local_idle_timeout};
    milliseconds last_activity_{0};
    atomic<bool> connected{false};
    bool client{false};
    bool handshake_confirmed_{false};
    bool path_validated_{false};
    bool handshake_complete_{false};
    bool sent_since_receive_{false};
    bool socket_connected{false};
    bool peer_cid_known_{false};
    byte_vector dcid;
    byte_vector scid;
    byte_vector original_dcid_;
    byte_vector retry_scid_;
    byte_vector retry_token_;
    byte_vector coalesced_tail_;
    ip_address coalesced_peer_;
    optional<uint64_t> initial_largest_;
    optional<uint64_t> handshake_largest_;
    optional<uint64_t> application_largest_;
    optional<uint64_t> initial_largest_sent_;
    optional<uint64_t> handshake_largest_sent_;
    optional<uint64_t> application_largest_sent_;
    quic_packet_keys initial_send;
    quic_packet_keys initial_receive;
    quic_packet_keys handshake_send;
    quic_packet_keys handshake_receive;
    quic_packet_keys application_send;
    quic_packet_keys application_receive;
    quic_packet_keys previous_receive_;
    quic_packet_keys next_receive_;
    byte_vector send_secret_;
    byte_vector receive_secret_;
    byte_vector next_receive_secret_;
    uint64_t send_generation_{0};
    uint64_t receive_generation_{0};
    uint64_t first_send_phase_packet_{0};
    uint64_t first_receive_phase_packet_{0};
    uint64_t receive_phase_floor_{0};
    milliseconds previous_receive_until_{0};
    byte_vector close_datagram_;
    optional<milliseconds> closing_deadline_;
    milliseconds next_close_send_{0};
    unique_ptr<quic_tls13_client> tls_client;
    unique_ptr<quic_tls13_server> tls_server;
    unique_ptr<quic_connection> connection;
    quic_transport_parameters local_parameters;
    quic_transport_parameters peer_parameters;
    uint64_t peer_ack_delay_exponent = quic_default_ack_delay_exponent;
    milliseconds peer_max_ack_delay = quic_default_max_ack_delay;
    byte_size peer_initial_max_data = local_max_data;
    byte_size peer_max_stream_data_bidi_local = local_max_stream_data;
    byte_size peer_max_stream_data_bidi_remote = local_max_stream_data;
    byte_size peer_max_stream_data_uni = local_max_stream_data;
    byte_size send_max_streams_bidi = local_max_streams;
    byte_size send_max_streams_uni = local_max_streams;
    flat_unordered_map<uint64_t, uint64_t> stream_send_limits;
    uint64_t opened_bidi = 0;
    uint64_t opened_uni = 0;
    quic_loss_detector loss_initial;
    quic_loss_detector loss_handshake;
    quic_loss_detector loss_application;
    quic_congestion_control congestion;
    uint64_t initial_pn = 0;
    uint64_t handshake_pn = 0;
    uint64_t application_pn = 0;
    flat_unordered_map<uint64_t, sent_record> sent_records;
    vector<queued_packet> send_queue;
    flat_unordered_map<uint64_t, pending_stream> pending_streams_;
    deque<uint64_t> active_streams_;
    size_t pending_stream_bytes_{0};
    size_t pending_stream_writes_{0};
    milliseconds pto_deadline{0};
    uint64_t pto_count = 0;
    milliseconds last_ack_time_{0};
    milliseconds next_queue_flush_at_{0};
    inner::quic_crypto_reassembly crypto_initial_rx;
    inner::quic_crypto_reassembly crypto_handshake_rx;
    atomic<milliseconds> smoothed_rtt{0};
    atomic<uint64_t> cwnd_bytes{12000};
    atomic<uint64_t> in_flight_bytes{0};
    atomic<uint64_t> lost_count{0};
    atomic<uint64_t> acked_count{0};
    atomic<uint64_t> retransmit_count{0};
    receive_handler handler;
    stream_error_handler error_handler_;
    vector<stream_delivery> pending_deliveries_;
    flat_unordered_map<uint64_t, size_t> delivered_since_credit_;
    flat_unordered_map<uint64_t, size_t> unconsumed_bytes_;
    mutex send_mutex;
    condition_variable send_changed_;
    mutex handler_mutex;
    thread reader;
    thread timer;
    bool send_phase_acked_{false};
    bool peer_parameters_received{false};
    bool pto_armed = false;
    bool manual_receive_credit_{false};
    bool handler_installed_{false};
    atomic<bool> stop{false};

    ~impl() {
        stop_threads();
        if (endpoint != nullptr) {
            endpoint->remove_peer(peer_route);
        }
    }

    void stop_threads() {
        stop = true;
        if (reader.joinable()) {
            reader.join();
        }
        if (timer.joinable()) {
            timer.join();
        }
    }

    void start_threads() {
        handshake_complete_ = true;
        crypto_initial_rx = {};
        crypto_handshake_rx = {};
        tls_client.reset();
        tls_server.reset();
        last_activity_ = current_time();
        stop = false;
        if (endpoint == nullptr) {
            // Windows discards queued UDP datagrams when a blocking recv times out,
            // which intermittently loses ACK/control packets. Poll a non-blocking socket instead.
            socket.set_nonblocking(true);
        }
        // TODO: P3 QUIC currently creates a reader and timer thread per connection; move these loops onto a shared
        // reactor/timer wheel so thousands of idle HTTP/3 connections do not scale threads linearly.
        reader = thread([this] { reader_loop(); });
        timer = thread([this] { timer_loop(); });
    }

    quic_loss_detector& loss_for(const quic_packet_space space) {
        if (space == quic_packet_space::initial) {
            return loss_initial;
        }
        return space == quic_packet_space::handshake ? loss_handshake : loss_application;
    }

    const quic_packet_keys& send_keys(const quic_packet_space space) const {
        if (space == quic_packet_space::initial) {
            return initial_send;
        }
        return space == quic_packet_space::handshake ? handshake_send : application_send;
    }

    uint64_t& packet_number_for(const quic_packet_space space) {
        if (space == quic_packet_space::initial) {
            return initial_pn;
        }
        return space == quic_packet_space::handshake ? handshake_pn : application_pn;
    }

    static bool is_long_header_space(const quic_packet_space space) { return space != quic_packet_space::application; }

    static uint8_t long_type_for(const quic_packet_space space) { return space == quic_packet_space::initial ? 0 : 2; }

    static uint64_t sent_record_key(const quic_packet_space space, const uint64_t packet_number) {
        return (static_cast<uint64_t>(space) << 62) | packet_number;
    }

    bool send_datagram(const byte_vector& bytes) {
        if (endpoint != nullptr) {
            return endpoint->send(bytes, peer);
        }
        try {
            const memory_view<const char> datagram(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            if (socket_connected) {
                for (int attempt = 0; attempt < 50; ++attempt) {
                    const ssize_t sent = socket.send(datagram);
                    if (sent == static_cast<ssize_t>(bytes.size())) {
                        return true;
                    }
                    if (sent != 0) {
                        return false;
                    }
                    this_thread::sleep_for_ms(1);
                }
                return false;
            }
            for (int attempt = 0; attempt < 50; ++attempt) {
                const ssize_t sent = socket.send_to(datagram, peer);
                if (sent == static_cast<ssize_t>(bytes.size())) {
                    return true;
                }
                if (sent != 0) {
                    return false;
                }
                this_thread::sleep_for_ms(1);
            }
            return false;
        } catch (const exception& e) {
            return false;
        } catch (...) {
            return false;
        }
    }

    void abort_connection_locked(const uint64_t error, const bool application) {
        if (!stop && !closing_deadline_) {
            const auto space = application_send.valid ? quic_packet_space::application
                               : handshake_send.valid ? quic_packet_space::handshake
                                                      : quic_packet_space::initial;
            quic_frame frame;
            frame.type = application && space == quic_packet_space::application
                                 ? quic_frame_type::connection_close_application
                                 : quic_frame_type::connection_close_transport;
            frame.error_code = application && space != quic_packet_space::application ? 0x0c : error;
            const auto payload = quic_encode_frame(frame);
            if (space == quic_packet_space::application && handshake_complete_) {
                close_datagram_ = quic_protect_packet(application_send, false, 0, dcid, scid, application_pn++, payload,
                                                      (send_generation_ & 1U) != 0);
                if (!close_datagram_.empty()) {
                    static_cast<void>(send_datagram(close_datagram_));
                }
                enter_draining_locked();
            } else {
                static_cast<void>(send_packet_locked(space, payload, false, {}));
                stop = true;
            }
        }
        connected = false;
        send_changed_.notify_all();
    }

    void abort_connection_error_locked(const quic_connection_error error) {
        const uint64_t code = transport_error_code(error);
        if (code == 0) {
            return;
        }
        abort_connection_locked(code, false);
    }

    void enter_draining_locked() {
        const auto now = current_time();
        const auto pto = pto_for(quic_packet_space::application);
        next_close_send_ = now + pto;
        closing_deadline_ = now + 3 * pto;
        connected = false;
        send_changed_.notify_all();
    }

    static quic_packet_keys advance_key(byte_vector& secret, const quic_packet_keys& old) {
        secret = quic_hkdf_expand_label(secret, "quic ku", {}, 32);
        auto keys = quic_derive_packet_keys(secret);
        memory_copy(keys.hp, old.hp, sizeof(keys.hp));
        return keys;
    }

    void install_application_secrets(const quic_tls13_key_schedule& schedule) {
        send_secret_ = client ? schedule.client_ap_secret : schedule.server_ap_secret;
        receive_secret_ = client ? schedule.server_ap_secret : schedule.client_ap_secret;
        application_send = quic_derive_packet_keys(send_secret_);
        application_receive = quic_derive_packet_keys(receive_secret_);
        next_receive_secret_ = receive_secret_;
        next_receive_ = advance_key(next_receive_secret_, application_receive);
    }

    void advance_send_phase_locked() {
        application_send = advance_key(send_secret_, application_send);
        ++send_generation_;
        first_send_phase_packet_ = application_pn;
        send_phase_acked_ = false;
    }

    bool request_key_update_locked() {
        if (!connected || !handshake_complete_ || !send_phase_acked_ || send_generation_ > receive_generation_) {
            return false;
        }
        advance_send_phase_locked();
        quic_frame ping;
        ping.type = quic_frame_type::ping;
        return send_packet_locked(quic_packet_space::application, quic_encode_frame(ping), true, {ping});
    }

    void abort_stream_send_locked(quic_stream& stream, const uint64_t error, vector<quic_frame>& frames) {
        if (stream.fin_sent || (!stream.bidirectional && !stream.locally_initiated)) {
            return;
        }
        const auto id = stream.stream_id;
        const auto pending = pending_streams_.find(id);
        if (pending != pending_streams_.end()) {
            for (const auto& write: pending->second.writes_) {
                pending_stream_bytes_ -= write.data_.size();
                --pending_stream_writes_;
            }
            pending_streams_.erase(pending);
            for (auto it = active_streams_.begin(); it != active_streams_.end(); ++it) {
                if (*it == id) {
                    active_streams_.erase(it);
                    break;
                }
            }
        }
        for (auto& entry: sent_records) {
            auto& outstanding = entry.second.retransmittable;
            for (auto it = outstanding.begin(); it != outstanding.end();) {
                if (it->type == quic_frame_type::stream && it->stream_id == id) {
                    it = outstanding.erase(it);
                } else {
                    ++it;
                }
            }
        }
        quic_frame frame;
        frame.type = quic_frame_type::reset_stream;
        frame.stream_id = id;
        frame.application_error_code = error;
        frame.final_size = stream.send_offset;
        frames.push_back(move(frame));
        stream.fin_sent = true;
        stream.state = stream.fin_received || !stream.bidirectional ? quic_stream_state::closed
                                                                    : quic_stream_state::half_closed_local;
    }

    void send_control_locked(const vector<quic_frame>& frames) {
        if (frames.empty() || stop) {
            return;
        }
        byte_vector payload;
        for (const auto& frame: frames) {
            quic_encode_frame(payload, frame);
        }
        // Control frames (MAX_DATA/MAX_STREAMS/RESET_STREAM)
        // are tiny and must not be blocked by the congestion window or a full data send queue.
        // A transient send failure must not tear down the connection:
        // flow-control updates are re-sent on later progress.
        static_cast<void>(send_packet_locked(quic_packet_space::application, payload, true, frames, true));
    }

    void release_discarded_credit_locked(quic_stream& stream) {
        stream.buffered_data.clear();
        stream.out_of_order_segments.clear();
        if (!stream.fin_received) {
            return;
        }
        stream.receive_offset = stream.final_size;
        delivered_since_credit_.erase(stream.stream_id);
        unconsumed_bytes_.erase(stream.stream_id);
        grant_credit_locked(stream.stream_id, (stream.final_size - stream.receive_consumed_).bytes(), true);
    }

    void cancel_stream_locked(const uint64_t id, const uint64_t error) {
        auto* stream = connection != nullptr ? connection->find_stream(id) : nullptr;
        if (!connected || stream == nullptr) {
            return;
        }
        vector<quic_frame> frames;
        abort_stream_send_locked(*stream, error, frames);
        if (!stream->discard_receive_ && (stream->bidirectional || !stream->locally_initiated)) {
            stream->discard_receive_ = true;
            if (!stream->fin_received) {
                quic_frame frame;
                frame.type = quic_frame_type::stop_sending;
                frame.stream_id = id;
                frame.application_error_code = error;
                frames.push_back(move(frame));
            }
            release_discarded_credit_locked(*stream);
        }
        send_control_locked(frames);
        flush_streams_locked();
    }

    void update_stats() {
        smoothed_rtt = loss_for(quic_packet_space::application).rtt.initialized
                               ? loss_for(quic_packet_space::application).rtt.smoothed_rtt
                               : (loss_for(quic_packet_space::handshake).rtt.initialized
                                          ? loss_for(quic_packet_space::handshake).rtt.smoothed_rtt
                                          : 0);
        cwnd_bytes = congestion.cwnd;
        in_flight_bytes = congestion.bytes_in_flight;
    }

    milliseconds pto_for(const quic_packet_space space) {
        const quic_loss_detector& detector = loss_for(space);
        if (space == quic_packet_space::application && !detector.rtt.initialized) {
            if (loss_handshake.rtt.initialized) {
                return loss_handshake.rtt.pto(peer_max_ack_delay);
            }
            if (loss_initial.rtt.initialized) {
                return loss_initial.rtt.pto(peer_max_ack_delay);
            }
        }
        return detector.pto(space == quic_packet_space::application ? peer_max_ack_delay : milliseconds{0});
    }

    milliseconds pto_duration_for(const quic_packet_space space) {
        const milliseconds base = pto_for(space);
        const auto shift = min<uint64_t>(pto_count, 6);
        const auto factor = static_cast<int64_t>(static_cast<uint64_t>(1) << shift);
        return base * factor;
    }

    void arm_pto(const milliseconds now) {
        milliseconds deadline{0};
        bool armed = false;
        constexpr quic_packet_space spaces[] = {quic_packet_space::initial, quic_packet_space::handshake,
                                                quic_packet_space::application};
        for (const quic_packet_space space: spaces) {
            if (loss_for(space).in_flight_packets() == 0) {
                continue;
            }
            const milliseconds candidate = now + pto_duration_for(space);
            if (!armed || candidate < deadline) {
                deadline = candidate;
                armed = true;
            }
        }
        pto_armed = armed;
        if (armed) {
            pto_deadline = deadline;
        }
    }

    static uint64_t estimate_packet_size(const queued_packet& packet) {
        const auto payload_size = static_cast<uint64_t>(packet.payload.size());
        const auto padded = packet.space == quic_packet_space::initial
                                    ? max<uint64_t>(payload_size, quic_min_initial_udp_payload_size)
                                    : payload_size;
        return padded + send_size_slack.bytes();
    }

    bool send_packet_locked(const quic_packet_space space, const byte_vector& payload, const bool ack_eliciting,
                            const vector<quic_frame>& retransmittable, const bool bypass_cwnd = false,
                            bool* budget_blocked = nullptr) {
        if (stop) {
            return false;
        }
        const auto enqueue = [&] {
            if (send_queue.size() >= max_queued_packets.bytes()) {
                return false;
            }
            queued_packet queued;
            queued.space = space;
            queued.payload = payload;
            queued.retransmittable = retransmittable;
            send_queue.push_back(move(queued));
            return true;
        };
        // TODO: P2 add safe pacing/token-bucket scheduling (and RFC 9002 persistent-congestion refinements);
        // the prior burst implementation was reverted because it starved ACK/control frames and could loop.
        if (ack_eliciting && !bypass_cwnd) {
            queued_packet estimate;
            estimate.space = space;
            estimate.payload = payload;
            if (congestion.available() < estimate_packet_size(estimate)) {
                return enqueue();
            }
        }

        const bool long_header = is_long_header_space(space);
        const uint8_t long_type = long_type_for(space);
        byte_vector actual_payload = payload;
        const uint64_t packet_number = packet_number_for(space);
        if (space == quic_packet_space::application && handshake_complete_) {
            const auto packets_in_phase = packet_number - first_send_phase_packet_;
            if (packets_in_phase >= key_update_packet_threshold && send_phase_acked_ &&
                send_generation_ <= receive_generation_) {
                advance_send_phase_locked();
            } else if (packets_in_phase >= key_packet_limit - 1) {
                abort_connection_locked(0x0f, false);
                return false;
            }
        }
        const auto protect = [&] {
            return quic_protect_packet(send_keys(space), long_header, long_type, dcid, scid, packet_number,
                                       actual_payload, !long_header && (send_generation_ & 1U) != 0, retry_token_);
        };
        auto packet = protect();
        if (space == quic_packet_space::initial && !packet.empty() &&
            packet.size() < quic_min_initial_udp_payload_size) {
            actual_payload.resize(actual_payload.size() + quic_min_initial_udp_payload_size - packet.size(), 0);
            packet = protect();
        }
        if (packet.empty()) {
            return false;
        }
        if (!client && !path_validated_ && packet.size() > pre_validation_received_ * 3 - pre_validation_sent_) {
            if (budget_blocked != nullptr) {
                *budget_blocked = true;
                return true;
            }
            return !ack_eliciting || enqueue();
        }
        if (ack_eliciting && sent_records.size() >= max_sent_records.bytes()) {
            return false;
        }
        if (!send_datagram(packet)) {
            return false;
        }
        if (space == quic_packet_space::initial) {
            initial_largest_sent_ = initial_largest_sent_ ? max(*initial_largest_sent_, packet_number) : packet_number;
        } else if (space == quic_packet_space::handshake) {
            handshake_largest_sent_ =
                    handshake_largest_sent_ ? max(*handshake_largest_sent_, packet_number) : packet_number;
        } else {
            application_largest_sent_ =
                    application_largest_sent_ ? max(*application_largest_sent_, packet_number) : packet_number;
        }
        ++packet_number_for(space);
        if (!client && !path_validated_) {
            pre_validation_sent_ += packet.size();
        }
        if (ack_eliciting && !sent_since_receive_) {
            sent_since_receive_ = true;
            last_activity_ = current_time();
        }
        if (ack_eliciting) {
            if (bypass_cwnd) {
                congestion.bytes_in_flight += packet.size();
            } else {
                static_cast<void>(congestion.on_packet_sent(packet.size()));
            }
            sent_record record;
            record.space = space;
            record.packet_number = packet_number;
            record.sent_time = current_time();
            record.size = packet.size();
            record.retransmittable = retransmittable;
            const milliseconds sent_time = record.sent_time;
            const uint64_t sent_size = record.size;
            sent_records[sent_record_key(space, packet_number)] = move(record);

            quic_sent_packet sent;
            sent.packet_number = packet_number;
            sent.sent_time = sent_time;
            sent.size = sent_size;
            sent.ack_eliciting = true;
            sent.in_flight = true;
            loss_for(space).on_packet_sent(sent);
            arm_pto(sent_time);
        }
        update_stats();
        return true;
    }

    void retransmit_frames_locked(const quic_packet_space space, vector<quic_frame> frames) {
        if (frames.empty()) {
            quic_frame ping;
            ping.type = quic_frame_type::ping;
            frames.push_back(move(ping));
        }
        byte_vector payload;
        for (const quic_frame& frame: frames) {
            quic_encode_frame(payload, frame);
        }
        if (send_packet_locked(space, payload, true, frames)) {
            ++retransmit_count;
        }
    }

    void flush_queue_locked() {
        if (stop || send_queue.empty()) {
            return;
        }
        const milliseconds now = current_time();
        if (now < next_queue_flush_at_) {
            return;
        }
        // The head packet must fit the congestion budget before anything is flushed.
        // Queued packets are admitted while the window is blocked and are sent with bypass_cwnd,
        // so once the gate passes the whole backlog is drained deterministically
        // (a single ACK must be able to release every pending response;
        // otherwise the amount drained would depend on transient cwnd growth).
        if (congestion.available() < estimate_packet_size(send_queue.front())) {
            return;
        }
        // Pace the drain so the peer's UDP receive buffer is not overflowed by a huge burst.
        constexpr size_t flush_burst_packets = 8;
        size_t sent_count = 0;
        while (!stop && !send_queue.empty() && sent_count < flush_burst_packets) {
            queued_packet packet = move(send_queue.front());
            send_queue.erase(send_queue.begin());
            bool budget_blocked = false;
            const bool sent = send_packet_locked(packet.space, packet.payload, true, packet.retransmittable, true,
                                                 &budget_blocked);
            if (!sent || budget_blocked) {
                // Leave the packet at the front for the next timer tick instead of aborting.
                send_queue.insert(send_queue.begin(), move(packet));
                break;
            }
            ++sent_count;
        }
        if (!send_queue.empty()) {
            next_queue_flush_at_ = current_time() + milliseconds{1};
        }
    }

    bool send_stream_fragment_locked(const uint64_t stream_id, stream_write& write, const size_t length) {
        const byte_t empty = 0;
        const auto* data = length == 0 ? &empty : write.data_.data() + write.offset_;
        const bool fin = write.fin_ && length == write.data_.size() - write.offset_;
        auto error = quic_connection_error::none;
        quic_frame frame;
        if (!connection->send_stream(stream_id, data, length, fin, frame, error)) {
            return false;
        }
        const byte_vector payload = quic_encode_frame(frame);
        vector<quic_frame> copies;
        copies.push_back(move(frame));
        if (!send_packet_locked(quic_packet_space::application, payload, true, copies, true)) {
            return false;
        }
        write.offset_ += length;
        return true;
    }

    void flush_streams_locked() {
        size_t blocked = 0;
        size_t sent_packets = 0;
        while (connected && !active_streams_.empty() && blocked < active_streams_.size() &&
               sent_packets < stream_burst_packets) {
            const uint64_t available = congestion.available();
            if (!send_queue.empty() || available <= send_size_slack.bytes()) {
                return;
            }
            const uint64_t id = active_streams_.front();
            const auto queued = pending_streams_.find(id);
            if (queued == pending_streams_.end() || queued->second.writes_.empty()) {
                active_streams_.pop_front();
                continue;
            }
            auto& write = queued->second.writes_.front();
            const auto* stream = connection->find_stream(id);
            if (stream == nullptr) {
                active_streams_.pop_front();
                continue;
            }
            const auto offset = stream->send_offset;
            const auto sent = connection->total_sent();
            const auto limit = byte_size{stream_send_limit(id)};
            const auto left = byte_size{write.data_.size() - write.offset_};
            const auto stream_credit = offset < limit ? limit - offset : 0_B;
            const auto connection_credit = sent < peer_initial_max_data ? peer_initial_max_data - sent : 0_B;
            const auto chunk = min(min(left, stream_chunk),
                                   min(min(stream_credit, connection_credit), available - send_size_slack));
            active_streams_.pop_front();
            if (chunk.is_zero() && !left.is_zero()) {
                active_streams_.push_back(id);
                ++blocked;
                continue;
            }
            if (!send_stream_fragment_locked(id, write, chunk.bytes())) {
                connected = false;
                stop = true;
                return;
            }
            ++sent_packets;
            blocked = 0;
            if (write.offset_ == write.data_.size()) {
                pending_stream_bytes_ -= write.data_.size();
                --pending_stream_writes_;
                queued->second.writes_.pop_front();
            }
            if (queued->second.writes_.empty()) {
                pending_streams_.erase(queued);
            } else {
                active_streams_.push_back(id);
            }
        }
    }

    http3_send_result queue_stream_locked(const uint64_t id, const bool unidirectional, const byte_t* data,
                                          const size_t len, const bool fin) {
        if (!connected || connection == nullptr || (data == nullptr && len != 0)) {
            return http3_send_result::failed;
        }
        const auto* stream = connection->find_stream(id);
        if (stream == nullptr || stream->bidirectional == unidirectional ||
            (unidirectional && !stream->locally_initiated) || stream->fin_sent ||
            stream->state == quic_stream_state::closed) {
            return http3_send_result::failed;
        }
        const auto queued = pending_streams_.find(id);
        if (queued != pending_streams_.end() && queued->second.fin_queued_) {
            return http3_send_result::failed;
        }
        if (len == 0 && !fin) {
            return http3_send_result::accepted;
        }
        if (len > max_pending_stream_bytes.bytes()) {
            return http3_send_result::failed;
        }
        if (len > max_pending_stream_bytes.bytes() - pending_stream_bytes_ ||
            pending_stream_writes_ >= max_pending_stream_writes.bytes()) {
            return http3_send_result::would_block;
        }
        stream_write write;
        if (len != 0) {
            write.data_.assign(data, data + len);
        }
        write.fin_ = fin;
        auto& pending = pending_streams_[id];
        const bool activate = pending.writes_.empty();
        pending.writes_.push_back(move(write));
        if (activate) {
            active_streams_.push_back(id);
        }
        pending.fin_queued_ = fin;
        pending_stream_bytes_ += len;
        ++pending_stream_writes_;
        flush_streams_locked();
        return connected ? http3_send_result::accepted : http3_send_result::failed;
    }

    milliseconds ack_delay_of(const quic_frame& frame) const {
        if (frame.ack_delay == 0) {
            return milliseconds{0};
        }
        const uint64_t shift = min<uint64_t>(peer_ack_delay_exponent, 20);
        constexpr uint64_t limit = static_cast<uint64_t>(1) << 62;
        const microseconds microseconds = frame.ack_delay > (limit >> shift) ? limit : (frame.ack_delay << shift);
        return time_cast<milliseconds>(microseconds);
    }

    void process_ack_locked(const quic_packet_space space, const quic_frame& frame, const milliseconds now) {
        const optional<uint64_t>& largest_sent = space == quic_packet_space::initial     ? initial_largest_sent_
                                                 : space == quic_packet_space::handshake ? handshake_largest_sent_
                                                                                         : application_largest_sent_;
        if (!largest_sent || frame.largest_acknowledged > *largest_sent) {
            abort_connection_locked(0x0a, false);
            return;
        }
        const vector<quic_ack_range>& ranges = frame.ack_ranges;
        uint64_t acked_bytes = 0;
        loss_for(space).on_ack(ranges, now, ack_delay_of(frame), acked_bytes);

        uint64_t acked = 0;
        uint64_t largest_acked_packet = 0;
        milliseconds largest_sent_time{0};
        bool has_largest_sent = false;
        for (auto it = sent_records.begin(); it != sent_records.end();) {
            sent_record& record = it->second;
            if (record.space == space && acked_by_ranges(record.packet_number, ranges)) {
                if (space == quic_packet_space::application && record.packet_number >= first_send_phase_packet_) {
                    send_phase_acked_ = true;
                }
                ++acked;
                if (!has_largest_sent || record.packet_number >= largest_acked_packet) {
                    largest_acked_packet = record.packet_number;
                    largest_sent_time = record.sent_time;
                    has_largest_sent = true;
                }
                it = sent_records.erase(it);
            } else {
                ++it;
            }
        }
        congestion.on_packet_acked(acked_bytes, largest_sent_time, now);
        if (acked > 0) {
            last_ack_time_ = now;
        }
        acked_count += acked;
        if (acked > 0) {
            pto_count = 0;
        }
        flush_queue_locked();
        arm_pto(now);
        detect_lost_locked(space, now);
        update_stats();
    }

    void detect_lost_locked(const quic_packet_space space, const milliseconds now) {
        vector<quic_sent_packet> lost;
        const uint64_t lost_bytes = loss_for(space).detect_lost(now, lost);
        if (lost.empty()) {
            return;
        }
        congestion.on_packet_lost(lost_bytes, now);
        // RFC 9002 §7.6: a period longer than the persistent congestion duration without
        // any acknowledged packet collapses the congestion window to the minimum.
        milliseconds oldest_lost{0};
        bool has_oldest = false;
        for (const quic_sent_packet& packet: lost) {
            if (!has_oldest || packet.sent_time < oldest_lost) {
                oldest_lost = packet.sent_time;
                has_oldest = true;
            }
        }
        if (has_oldest) {
            const milliseconds persistent_duration = pto_for(space) * 3;
            if (now > oldest_lost + persistent_duration && last_ack_time_ > milliseconds{0} &&
                last_ack_time_ < oldest_lost) {
                congestion.on_persistent_congestion(now);
            }
        }
        lost_count += lost.size();
        for (const quic_sent_packet& packet: lost) {
            const auto it = sent_records.find(sent_record_key(space, packet.packet_number));
            if (it == sent_records.end()) {
                continue;
            }
            vector<quic_frame> frames = move(it->second.retransmittable);
            sent_records.erase(it);
            retransmit_frames_locked(space, move(frames));
        }
        update_stats();
    }

    void on_pto_timeout_locked(const milliseconds now) {
        bool has_in_flight = false;
        const quic_packet_space spaces[] = {quic_packet_space::initial, quic_packet_space::handshake,
                                            quic_packet_space::application};
        for (const quic_packet_space space: spaces) {
            if (loss_for(space).in_flight_packets() > 0) {
                has_in_flight = true;
                break;
            }
        }
        if (!has_in_flight) {
            pto_armed = false;
            return;
        }
        ++pto_count;

        uint64_t oldest_key = 0;
        bool has_oldest = false;
        milliseconds oldest_sent{0};
        for (const auto& entry: sent_records) {
            if (!has_oldest || entry.second.sent_time < oldest_sent) {
                oldest_sent = entry.second.sent_time;
                oldest_key = entry.first;
                has_oldest = true;
            }
        }
        if (has_oldest) {
            const auto oldest_it = sent_records.find(oldest_key);
            if (oldest_it == sent_records.end()) {
                arm_pto(now);
                return;
            }
            const quic_packet_space space = oldest_it->second.space;
            vector<quic_frame> frames = oldest_it->second.retransmittable;
            if (frames.empty()) {
                quic_frame ping;
                ping.type = quic_frame_type::ping;
                frames.push_back(move(ping));
            }
            byte_vector payload;
            for (const quic_frame& frame: frames) {
                quic_encode_frame(payload, frame);
            }
            bool budget_blocked = false;
            const bool sent = send_packet_locked(space, payload, true, frames, true, &budget_blocked);
            if (sent && !budget_blocked) {
                ++retransmit_count;
                // Keep the original record's retransmittable frames: if the probe itself is lost,
                // the oldest record must still be able to retransmit the data frames (RFC 9002).
            }
        } else {
            quic_frame ping;
            ping.type = quic_frame_type::ping;
            const byte_vector payload = quic_encode_frame(ping);
            vector<quic_frame> frames;
            frames.push_back(ping);
            if (send_packet_locked(quic_packet_space::application, payload, true, frames, true)) {
                ++retransmit_count;
            }
        }
        arm_pto(now);
        update_stats();
    }

    void refresh_max_streams_locked() {
        if (!connected || connection == nullptr || stop || closing_deadline_) {
            return;
        }
        // A stream whose local FIN was queued is already "closed" in the connection state machine,
        // but its queued writes or unacknowledged STREAM frames may still be in flight.
        // Keep such streams alive until all outgoing data has been acknowledged or drained.
        const auto has_outgoing_data = [this](const uint64_t stream_id) {
            if (pending_streams_.contains(stream_id)) {
                return true;
            }
            for (const auto& entry: sent_records) {
                for (const quic_frame& frame: entry.second.retransmittable) {
                    if (frame.type == quic_frame_type::stream && frame.stream_id == stream_id) {
                        return true;
                    }
                }
            }
            for (const queued_packet& packet: send_queue) {
                for (const quic_frame& frame: packet.retransmittable) {
                    if (frame.type == quic_frame_type::stream && frame.stream_id == stream_id) {
                        return true;
                    }
                }
            }
            return false;
        };
        uint64_t bidi_limit = 0;
        uint64_t uni_limit = 0;
        if (!connection->reclaim_closed_streams(bidi_limit, uni_limit, has_outgoing_data)) {
            return;
        }
        vector<quic_frame> frames;
        if (bidi_limit != 0) {
            quic_frame frame;
            frame.type = quic_frame_type::max_streams_bidi;
            frame.maximum_streams = bidi_limit;
            frames.push_back(move(frame));
        }
        if (uni_limit != 0) {
            quic_frame frame;
            frame.type = quic_frame_type::max_streams_uni;
            frame.maximum_streams = uni_limit;
            frames.push_back(move(frame));
        }
        if (!frames.empty()) {
            send_control_locked(frames);
        }
    }

    void refresh_max_streams() {
        lock<mutex> guard(send_mutex);
        refresh_max_streams_locked();
    }

    void service_timers() {
        lock<mutex> guard(send_mutex);
        const milliseconds now = current_time();
        if (stop || (handshake_complete_ && inner::quic_udp_idle_expired(now - last_activity_, idle_timeout_,
                                                                         pto_for(quic_packet_space::application)))) {
            connected = false;
            stop = true;
            send_changed_.notify_all();
            return;
        }
        if (closing_deadline_) {
            if (now >= *closing_deadline_) {
                stop = true;
            }
            return;
        }
        if (previous_receive_.valid && now >= previous_receive_until_) {
            previous_receive_ = {};
        }
        flush_queue_locked();
        flush_streams_locked();
        if (pto_armed && !(now < pto_deadline)) {
            pto_armed = false;
            on_pto_timeout_locked(now);
        }
        update_stats();
        send_changed_.notify_all();
    }

    void timer_loop() {
        while (!stop) {
            this_thread::sleep_for(timer_granularity);
            if (stop) {
                break;
            }
            try {
                service_timers();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
        }
    }

    uint64_t stream_send_limit(const uint64_t stream_id) const {
        const auto it = stream_send_limits.find(stream_id);
        if (it != stream_send_limits.end()) {
            return it->second;
        }
        if ((stream_id & 0x02U) != 0) {
            return peer_max_stream_data_uni.bytes();
        }
        const bool local = (stream_id & 0x01U) ==
                           static_cast<uint64_t>(client ? quic_endpoint_role::client : quic_endpoint_role::server);
        return local ? peer_max_stream_data_bidi_remote.bytes() : peer_max_stream_data_bidi_local.bytes();
    }

    quic_transport_parameters make_local_parameters() const {
        quic_transport_parameters parameters;
        parameters.max_idle_timeout = local_idle_timeout;
        parameters.max_udp_payload_size = inner::quic_udp_max_payload;
        parameters.disable_active_migration = true;
        parameters.initial_max_data = local_max_data;
        parameters.initial_max_stream_data_bidi_local = local_max_stream_data;
        parameters.initial_max_stream_data_bidi_remote = local_max_stream_data;
        parameters.initial_max_stream_data_uni = local_max_stream_data;
        parameters.initial_max_streams_bidi = local_max_streams;
        parameters.initial_max_streams_uni = local_max_streams;
        parameters.ack_delay_exponent = quic_default_ack_delay_exponent;
        parameters.max_ack_delay = quic_default_max_ack_delay;
        parameters.active_connection_id_limit = quic_default_active_connection_id_limit;
        parameters.initial_source_connection_id = scid;
        if (!client) {
            parameters.original_destination_connection_id = original_dcid_;
        }
        return parameters;
    }

    void apply_peer_parameters() {
        if (!peer_parameters_received) {
            return;
        }
        peer_ack_delay_exponent = peer_parameters.ack_delay_exponent;
        if (peer_parameters.max_idle_timeout > milliseconds{0}) {
            idle_timeout_ = min(local_idle_timeout, peer_parameters.max_idle_timeout);
        }
        peer_max_ack_delay = peer_parameters.max_ack_delay;
        peer_initial_max_data = peer_parameters.initial_max_data;
        peer_max_stream_data_bidi_local = peer_parameters.initial_max_stream_data_bidi_local;
        peer_max_stream_data_bidi_remote = peer_parameters.initial_max_stream_data_bidi_remote;
        peer_max_stream_data_uni = peer_parameters.initial_max_stream_data_uni;
        send_max_streams_bidi = peer_parameters.initial_max_streams_bidi;
        send_max_streams_uni = peer_parameters.initial_max_streams_uni;
        if (connection != nullptr) {
            static_cast<void>(connection->set_initial_peer_credit(peer_parameters));
        }
    }

    static bool tls_message_complete(const byte_vector& data) noexcept {
        if (data.size() < 4) {
            return false;
        }
        size_t offset = 0;
        while (offset < data.size()) {
            if (offset + 4 > data.size()) {
                return false;
            }
            const size_t length = (static_cast<size_t>(data[offset + 1]) << 16) |
                                  (static_cast<size_t>(data[offset + 2]) << 8) | data[offset + 3];
            if (offset + 4 + length > data.size()) {
                return false;
            }
            offset += 4 + length;
        }
        return true;
    }

    bool parse_peer_parameters(const byte_vector& message, const bool from_client_hello) {
        byte_vector encoded;
        const bool found = from_client_hello ? extract_client_hello_transport_parameters(message, encoded)
                                             : extract_server_flight_transport_parameters(message, encoded);
        if (!found) {
            lock<mutex> guard(send_mutex);
            abort_connection_locked(0x128, false);
            return false;
        }
        try {
            peer_parameters = quic_decode_transport_parameters(encoded.view());
            bool valid = peer_parameters.initial_source_connection_id == dcid;
            if (from_client_hello) {
                valid = valid && peer_parameters.original_destination_connection_id.empty() &&
                        !peer_parameters.has_preferred_address && peer_parameters.retry_source_connection_id.empty() &&
                        peer_parameters.stateless_reset_token.empty();
            } else {
                valid = valid && peer_parameters.original_destination_connection_id == original_dcid_ &&
                        peer_parameters.retry_source_connection_id == retry_scid_;
            }
            if (!valid) {
                peer_parameters_received = false;
                lock<mutex> guard(send_mutex);
                abort_connection_locked(0x08, false);
                return false;
            }
            peer_parameters_received = true;
            apply_peer_parameters();
            return true;
        } catch (...) {
            peer_parameters_received = false;
            lock<mutex> guard(send_mutex);
            abort_connection_locked(0x08, false);
            return false;
        }
    }

    bool accept_retry(const byte_vector& packet) {
        if (!client || !retry_token_.empty() || peer_cid_known_ || packet.empty() || (packet[0] & 0xf0) != 0xf0) {
            return false;
        }
        try {
            byte_reader cursor(packet.data(), packet.size());
            auto header = quic_decode_long_header(cursor);
            if (header.version != 1 || header.destination_connection_id != scid ||
                header.source_connection_id.empty() || header.source_connection_id == original_dcid_ ||
                header.retry_token.empty() ||
                !quic_verify_retry_integrity(const_byte_view(packet.data(), packet.size()), original_dcid_)) {
                return false;
            }
            retry_scid_ = move(header.source_connection_id);
            retry_token_ = move(header.retry_token);
            dcid = retry_scid_;
            quic_derive_initial_keys(dcid, initial_send, initial_receive);
            send_queue.clear();
            sent_records.clear();
            loss_initial = {};
            congestion = {};
            pto_armed = false;
            pto_count = 0;
            return true;
        } catch (...) {
            return false;
        }
    }

    void handle_crypto_frame(const quic_packet_space space, const quic_frame& frame) {
        inner::quic_crypto_reassembly* buffer = nullptr;
        if (space == quic_packet_space::initial) {
            buffer = &crypto_initial_rx;
        } else if (space == quic_packet_space::handshake) {
            buffer = &crypto_handshake_rx;
        }
        if (space == quic_packet_space::application) {
            if (!frame.data.empty() && frame.data[0] == 24) {
                abort_connection_locked(0x128, false);
            }
            return;
        }
        if (!handshake_complete_ && buffer != nullptr && !buffer->add(frame.offset.bytes(), frame.data)) {
            abort_connection_locked(0x0d, false);
        }
    }

    void handle_max_streams(const quic_frame& frame, const bool bidirectional) {
        if (frame.maximum_streams > quic_max_stream_count) {
            abort_connection_locked(0x07, false);
            return;
        }
        if (bidirectional) {
            send_max_streams_bidi = max(send_max_streams_bidi, byte_size{frame.maximum_streams});
        } else {
            send_max_streams_uni = max(send_max_streams_uni, byte_size{frame.maximum_streams});
        }
        if (connection != nullptr) {
            static_cast<void>(connection->receive_max_streams(bidirectional, frame.maximum_streams));
        }
    }

    vector<stream_delivery> process_frames(const quic_packet_space space, const uint64_t packet_number,
                                           const vector<quic_frame>& frames) {
        lock<mutex> guard(send_mutex);
        vector<stream_delivery> deliveries;
        if (connection == nullptr || stop || closing_deadline_) {
            return deliveries;
        }
        connection->on_packet_received(space, packet_number);
        const milliseconds now = current_time();
        last_activity_ = now;
        sent_since_receive_ = false;
        bool ack_eliciting = false;
        for (const quic_frame& frame: frames) {
            if (frame.type == quic_frame_type::unknown) {
                abort_connection_locked(0x07, false);
                return {};
            }
            if (!frame_allowed_in_space(space, frame.type)) {
                abort_connection_locked(0x0a, false);
                return {};
            }
            switch (frame.type) {
                case quic_frame_type::ack:
                case quic_frame_type::ack_ecn:
                    process_ack_locked(space, frame, now);
                    if (stop || closing_deadline_) {
                        return {};
                    }
                    break;
                case quic_frame_type::padding:
                    break;
                case quic_frame_type::connection_close_transport:
                case quic_frame_type::connection_close_application:
                    close_datagram_.clear();
                    if (handshake_complete_) {
                        enter_draining_locked();
                    } else {
                        connected = false;
                        stop = true;
                    }
                    return {};
                case quic_frame_type::stream: {
                    if (space != quic_packet_space::application) {
                        break;
                    }
                    auto error = quic_connection_error::none;
                    if (!connection->receive_stream(frame, error)) {
                        abort_connection_error_locked(error);
                        return {};
                    }
                    auto* stream = connection->find_stream(frame.stream_id);
                    if (stream == nullptr) {
                        // A duplicate STREAM frame for a closed and reclaimed local stream is ignored.
                        break;
                    }
                    if (stream->discard_receive_) {
                        release_discarded_credit_locked(*stream);
                        break;
                    }
                    auto limit_error = quic_connection_error::none;
                    if (!connection->receive_max_stream_data(
                                frame.stream_id, byte_size{stream_send_limit(frame.stream_id)}, limit_error)) {
                        abort_connection_error_locked(limit_error);
                        return {};
                    }
                    byte_vector output;
                    bool fin = false;
                    if (connection->read_stream(frame.stream_id, output, fin, error)) {
                        stream_delivery delivery;
                        delivery.stream_id = frame.stream_id;
                        delivery.unidirectional = (frame.stream_id & 0x02U) != 0;
                        delivery.data = move(output);
                        delivery.fin = fin;
                        if (!delivery.data.empty() || delivery.fin) {
                            deliveries.push_back(move(delivery));
                        }
                    }
                    break;
                }
                case quic_frame_type::reset_stream: {
                    if (space != quic_packet_space::application) {
                        break;
                    }
                    auto error = quic_connection_error::none;
                    const auto* previous = connection->find_stream(frame.stream_id);
                    if (previous == nullptr && connection->is_reclaimed_bidirectional_stream(frame.stream_id)) {
                        break;
                    }
                    const bool ended = previous != nullptr && previous->fin_received;
                    if (!connection->receive_reset_stream(frame, error)) {
                        abort_connection_error_locked(error);
                        return {};
                    }
                    auto* stream = connection->find_stream(frame.stream_id);
                    if (stream == nullptr) {
                        abort_connection_locked(0x07, false);
                        return {};
                    }
                    if (!ended) {
                        if (!stream->discard_receive_) {
                            stream_delivery report;
                            report.stream_id = frame.stream_id;
                            report.error_ = frame.application_error_code;
                            deliveries.push_back(move(report));
                        }
                        stream->discard_receive_ = true;
                        release_discarded_credit_locked(*stream);
                    }
                    break;
                }
                case quic_frame_type::stop_sending: {
                    if (space != quic_packet_space::application) {
                        break;
                    }
                    auto* stream = connection->find_stream(frame.stream_id);
                    if (connection->is_reclaimed_bidirectional_stream(frame.stream_id)) {
                        break;
                    }
                    if (stream == nullptr || (!stream->bidirectional && !stream->locally_initiated)) {
                        abort_connection_locked(0x05, false);
                        return {};
                    }
                    if (!stream->fin_sent && (stream->bidirectional || stream->locally_initiated)) {
                        vector<quic_frame> reset;
                        abort_stream_send_locked(*stream, frame.application_error_code, reset);
                        send_control_locked(reset);
                        stream_delivery report;
                        report.stream_id = frame.stream_id;
                        report.error_ = frame.application_error_code;
                        deliveries.push_back(move(report));
                    }
                    break;
                }
                case quic_frame_type::max_data:
                    peer_initial_max_data = max(peer_initial_max_data, byte_size{frame.maximum_data});
                    static_cast<void>(connection->receive_max_data(byte_size{frame.maximum_data}));
                    break;
                case quic_frame_type::max_stream_data: {
                    const auto* stream = connection->find_stream(frame.stream_id);
                    if (connection->is_reclaimed_bidirectional_stream(frame.stream_id)) {
                        break;
                    }
                    if (stream == nullptr || (!stream->bidirectional && !stream->locally_initiated)) {
                        abort_connection_locked(0x05, false);
                        return {};
                    }
                    const uint64_t limit = max(stream_send_limit(frame.stream_id), frame.maximum_stream_data);
                    auto error = quic_connection_error::none;
                    if (!connection->receive_max_stream_data(frame.stream_id, byte_size{limit}, error)) {
                        abort_connection_error_locked(error);
                        return {};
                    }
                    stream_send_limits[frame.stream_id] = limit;
                    break;
                }
                case quic_frame_type::max_streams_bidi:
                    handle_max_streams(frame, true);
                    break;
                case quic_frame_type::max_streams_uni:
                    handle_max_streams(frame, false);
                    break;
                case quic_frame_type::handshake_done:
                    if (client && space == quic_packet_space::application) {
                        handshake_confirmed_ = true;
                    } else {
                        abort_connection_locked(0x0a, false);
                        return {};
                    }
                    break;
                case quic_frame_type::new_token:
                    if (!client) {
                        abort_connection_locked(0x0a, false);
                        return {};
                    }
                    break;
                case quic_frame_type::streams_blocked_bidi:
                case quic_frame_type::streams_blocked_uni:
                    if (frame.streams_limit > quic_max_stream_count) {
                        abort_connection_locked(0x04, false);
                        return {};
                    }
                    break;
                case quic_frame_type::retire_connection_id:
                    if (frame.sequence_number > 0) {
                        abort_connection_locked(0x0a, false);
                        return {};
                    }
                    break;
                case quic_frame_type::crypto:
                    handle_crypto_frame(space, frame);
                    if (stop) {
                        return {};
                    }
                    break;
                case quic_frame_type::path_challenge: {
                    quic_frame response;
                    response.type = quic_frame_type::path_response;
                    response.data = frame.data;
                    const byte_vector payload = quic_encode_frame(response);
                    vector<quic_frame> copies;
                    copies.push_back(response);
                    static_cast<void>(send_packet_locked(quic_packet_space::application, payload, true, copies));
                    break;
                }
                default:
                    break;
            }
            if (frame_is_ack_eliciting(frame.type)) {
                ack_eliciting = true;
            }
        }
        if (ack_eliciting) {
            // TODO: P2 delayed ACK/coalescing was reverted after H3/QUIC queue regressions; reintroduce ACK delay
            // (max_ack_delay bound + immediate ACK for second ack-eliciting packet) with the QUIC queue tests.
            const quic_frame ack = connection->make_ack(space);
            const byte_vector payload = quic_encode_frame(ack);
            static_cast<void>(send_packet_locked(space, payload, false, {}));
        }
        flush_queue_locked();
        flush_streams_locked();
        update_stats();
        send_changed_.notify_all();
        return deliveries;
    }

    void grant_credit_locked(const uint64_t id, const uint64_t bytes, const bool finished) {
        quic_frame connection_credit;
        quic_frame stream_credit;
        const auto consumed = byte_size(bytes);
        if (consumed.is_zero() || !connection->extend_receive_credit(id, consumed, connection_credit, stream_credit)) {
            return;
        }
        vector<quic_frame> frames;
        if (connection_credit.type == quic_frame_type::max_data) {
            frames.push_back(move(connection_credit));
        }
        if (!finished && stream_credit.type == quic_frame_type::max_stream_data) {
            frames.push_back(move(stream_credit));
        }
        send_control_locked(frames);
    }

    void consume_locked(const uint64_t id, const size_t size) {
        const auto pending = unconsumed_bytes_.find(id);
        auto* stream = connection != nullptr ? connection->find_stream(id) : nullptr;
        if (size == 0 || pending == unconsumed_bytes_.end() || size > pending->second || stream == nullptr ||
            stream->discard_receive_) {
            return;
        }
        pending->second -= size;
        if (pending->second == 0) {
            unconsumed_bytes_.erase(pending);
        }
        grant_credit_locked(id, size, stream->fin_received);
    }

    void deliver_locked(const vector<stream_delivery>& deliveries) {
        for (const stream_delivery& delivery: deliveries) {
            if (delivery.error_) {
                if (error_handler_) {
                    error_handler_(delivery.stream_id, *delivery.error_);
                }
                continue;
            }
            if (!handler) {
                continue;
            }
            {
                lock<mutex> guard(send_mutex);
                const auto* stream = connection->find_stream(delivery.stream_id);
                if (stop || (stream != nullptr && stream->discard_receive_)) {
                    continue;
                }
                if (manual_receive_credit_ && stream != nullptr && !delivery.data.empty()) {
                    unconsumed_bytes_[delivery.stream_id] += delivery.data.size();
                }
            }
            handler(delivery.stream_id, delivery.unidirectional, delivery.data.data(), delivery.data.size(),
                    delivery.fin);
            if (!manual_receive_credit_) {
                lock<mutex> guard(send_mutex);
                const auto* stream = connection->find_stream(delivery.stream_id);
                if (stream != nullptr && !stream->discard_receive_) {
                    auto& bytes = delivered_since_credit_[delivery.stream_id];
                    bytes += delivery.data.size();
                    if (bytes >= receive_credit_threshold.bytes() || delivery.fin) {
                        const auto consumed = bytes;
                        delivered_since_credit_.erase(delivery.stream_id);
                        grant_credit_locked(delivery.stream_id, consumed, delivery.fin);
                    }
                }
            }
        }
    }

    void deliver(vector<stream_delivery> deliveries) {
        if (deliveries.empty()) {
            return;
        }
        lock<mutex> guard(handler_mutex);
        if (!handler_installed_) {
            for (auto& delivery: deliveries) {
                pending_deliveries_.push_back(move(delivery));
            }
        } else {
            deliver_locked(deliveries);
        }
    }

    bool decrypt_packet(const byte_vector& packet, const ip_address* from, quic_packet_space& space,
                        uint64_t& packet_number, byte_vector& payload, bool& reserved_bits_invalid) {
        reserved_bits_invalid = false;
        if (packet.empty()) {
            return false;
        }
        bool long_header = (packet[0] & 0x80) != 0;
        uint8_t long_type = long_header ? static_cast<uint8_t>((packet[0] >> 4) & 0x03) : 0;
        const quic_packet_keys* keys = nullptr;
        if (!long_header) {
            keys = &application_receive;
        } else if (long_type == 0) {
            keys = &initial_receive;
        } else if (long_type == 2) {
            keys = &handshake_receive;
        } else if (long_type == 1) {
            keys = &application_receive;
        } else {
            return false;
        }
        byte_vector parsed_dcid;
        byte_vector parsed_scid;
        if (!long_header) {
            space = quic_packet_space::application;
        } else if (long_type == 0) {
            space = quic_packet_space::initial;
        } else if (long_type == 2) {
            space = quic_packet_space::handshake;
        } else {
            space = quic_packet_space::application;
        }
        if (from != nullptr && *from != peer) {
            return false;
        }
        lock<mutex> guard(send_mutex);
        if (!keys->valid || stop || (closing_deadline_ && close_datagram_.empty())) {
            return false;
        }
        auto& largest = space == quic_packet_space::initial     ? initial_largest_
                        : space == quic_packet_space::handshake ? handshake_largest_
                                                                : application_largest_;
        size_t consumed = 0;
        bool phase = false;
        const auto open = [&](const quic_packet_keys& candidate) {
            return quic_unprotect_packet(candidate, const_byte_view(packet.data(), packet.size()), long_header,
                                         long_type, parsed_dcid, parsed_scid, packet_number, payload, largest,
                                         &consumed, scid.size(), &phase, &reserved_bits_invalid);
        };
        bool opened = open(*keys);
        bool advance_receive = false;
        if (!long_header) {
            const bool current_phase = (receive_generation_ & 1U) != 0;
            if (opened) {
                opened = phase == current_phase && (receive_generation_ == 0 || packet_number >= receive_phase_floor_);
            } else {
                opened = previous_receive_.valid && open(previous_receive_) && phase != current_phase &&
                         packet_number < first_receive_phase_packet_;
                if (!opened && next_receive_.valid && open(next_receive_) && phase != current_phase &&
                    (!largest || packet_number > *largest) && handshake_complete_) {
                    opened = true;
                    advance_receive = true;
                }
            }
        }
        if (consumed != 0 && consumed < packet.size()) {
            coalesced_tail_.assign(packet.begin() + static_cast<ptrdiff_t>(consumed), packet.end());
            if (from != nullptr) {
                coalesced_peer_ = *from;
            }
        }
        if (!opened ||
            (parsed_dcid != scid && (client || space != quic_packet_space::initial || parsed_dcid != original_dcid_))) {
            return false;
        }
        if (closing_deadline_) {
            const auto now = current_time();
            if (now >= next_close_send_) {
                static_cast<void>(send_datagram(close_datagram_));
                next_close_send_ = now + pto_for(quic_packet_space::application);
            }
            return false;
        }
        if (advance_receive) {
            previous_receive_ = application_receive;
            previous_receive_until_ =
                    current_time() + milliseconds{3 * pto_for(quic_packet_space::application).count()};
            application_receive = next_receive_;
            receive_phase_floor_ = largest ? *largest + 1 : 0;
            first_receive_phase_packet_ = packet_number;
            ++receive_generation_;
            next_receive_ = advance_key(next_receive_secret_, application_receive);
            if (send_generation_ < receive_generation_) {
                advance_send_phase_locked();
            }
        } else if (!long_header && phase == ((receive_generation_ & 1U) != 0)) {
            first_receive_phase_packet_ = min(first_receive_phase_packet_, packet_number);
        }
        if (!largest || packet_number > *largest) {
            largest = packet_number;
        }
        if (!peer_cid_known_ && long_header && space == quic_packet_space::initial) {
            dcid = move(parsed_scid);
            peer_cid_known_ = true;
        }
        if (!client && space == quic_packet_space::handshake) {
            path_validated_ = true;
        }
        return true;
    }

    void account_datagram(const size_t size) {
        lock<mutex> guard(send_mutex);
        if (!client && !path_validated_) {
            pre_validation_received_ = min(numeric_traits<uint64_t>::max() / 3, pre_validation_received_ + size);
        }
    }

    void handle_incoming(const byte_vector& packet, const ip_address* from = nullptr) {
        try {
            auto space = quic_packet_space::application;
            uint64_t packet_number = 0;
            byte_vector payload;
            bool reserved_bits_invalid = false;
            if (!decrypt_packet(packet, from, space, packet_number, payload, reserved_bits_invalid)) {
                if (reserved_bits_invalid) {
                    lock<mutex> guard(send_mutex);
                    abort_connection_locked(0x0a, false);
                }
                return;
            }
            vector<quic_frame> frames;
            if (!decode_payload(payload, frames)) {
                lock<mutex> guard(send_mutex);
                abort_connection_locked(0x07, false);
                return;
            }
            if (frames.empty()) {
                lock<mutex> guard(send_mutex);
                abort_connection_locked(0x0a, false);
                return;
            }
            deliver(process_frames(space, packet_number, frames));
            refresh_max_streams();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
    }

    bool receive_datagram(byte_vector& packet, ip_address* from = nullptr) {
        if (!coalesced_tail_.empty()) {
            packet = move(coalesced_tail_);
            coalesced_tail_.clear();
            if (from != nullptr) {
                *from = coalesced_peer_;
            }
            return true;
        }
        byte_t buffer[65536] = {};
        if (endpoint != nullptr) {
            queued_datagram datagram;
            if (!endpoint->receive(peer_route, datagram, reader_timeout)) {
                return false;
            }
            packet = move(datagram.bytes);
            account_datagram(packet.size());
            if (from != nullptr) {
                *from = datagram.peer;
            }
            return true;
        }
        try {
            if (from != nullptr) {
                auto result = socket.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
                if (!inner::quic_udp_payload_allowed(static_cast<size_t>(result.first))) {
                    return false;
                }
                packet.assign(buffer, buffer + result.first);
                *from = result.second;
                return true;
            }
            const auto bytes = socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
            if (!inner::quic_udp_payload_allowed(static_cast<size_t>(bytes))) {
                return false;
            }
            packet.assign(buffer, buffer + bytes);
            return true;
        } catch (...) {
            return false;
        }
    }

    void reader_loop() {
        while (!stop) {
            byte_vector packet;
            ip_address from;
            if (!receive_datagram(packet, &from)) {
                this_thread::sleep_for_ms(1);
                continue;
            }
            handle_incoming(packet, &from);
            service_timers();
        }
        if (endpoint != nullptr) {
            endpoint->remove_peer(peer_route);
        }
    }

    bool send_crypto(const bool handshake, const byte_vector& data) {
        const quic_packet_space space = handshake ? quic_packet_space::handshake : quic_packet_space::initial;
        size_t offset = 0;
        while (offset < data.size()) {
            const size_t chunk = min(crypto_chunk, data.size() - offset);
            quic_frame frame;
            frame.type = quic_frame_type::crypto;
            frame.offset = byte_size{offset};
            frame.data.assign(data.begin() + static_cast<ptrdiff_t>(offset),
                              data.begin() + static_cast<ptrdiff_t>(offset + chunk));
            const byte_vector payload = quic_encode_frame(frame);
            vector<quic_frame> copies;
            copies.push_back(frame);
            lock<mutex> guard(send_mutex);
            if (!send_packet_locked(space, payload, true, copies)) {
                return false;
            }
            offset += chunk;
        }
        return true;
    }

    bool open_stream(const bool bidirectional, uint64_t& stream_id) {
        lock<mutex> guard(send_mutex);
        if (!connected || connection == nullptr) {
            return false;
        }
        uint64_t& opened = bidirectional ? opened_bidi : opened_uni;
        const byte_size limit = bidirectional ? send_max_streams_bidi : send_max_streams_uni;
        if (opened >= limit.bytes()) {
            return false;
        }
        quic_connection_error error = quic_connection_error::none;
        if (!connection->open_stream(bidirectional, stream_id, error)) {
            return false;
        }
        ++opened;
        quic_connection_error limit_error = quic_connection_error::none;
        static_cast<void>(
                connection->receive_max_stream_data(stream_id, byte_size{stream_send_limit(stream_id)}, limit_error));
        return true;
    }
};

quic_udp_transport::quic_udp_transport() :
impl_(make_unique<impl>()) {}

quic_udp_transport::~quic_udp_transport() = default;

bool quic_udp_transport::connected() const noexcept { return impl_ != nullptr && impl_->connected; }

milliseconds quic_udp_transport::smoothed_rtt() const noexcept {
    return milliseconds{impl_ != nullptr ? impl_->smoothed_rtt.load() : 0};
}

uint64_t quic_udp_transport::cwnd() const noexcept { return impl_ != nullptr ? impl_->cwnd_bytes.load() : 0; }

uint64_t quic_udp_transport::bytes_in_flight() const noexcept {
    return impl_ != nullptr ? impl_->in_flight_bytes.load() : 0;
}

uint64_t quic_udp_transport::lost_packets() const noexcept { return impl_ != nullptr ? impl_->lost_count.load() : 0; }

uint64_t quic_udp_transport::acked_packets() const noexcept { return impl_ != nullptr ? impl_->acked_count.load() : 0; }

uint64_t quic_udp_transport::retransmitted_packets() const noexcept {
    return impl_ != nullptr ? impl_->retransmit_count.load() : 0;
}

void quic_udp_transport::set_receive_handler(receive_handler handler) {
    lock<mutex> guard(impl_->handler_mutex);
    impl_->handler = move(handler);
    impl_->handler_installed_ = true;
    vector<stream_delivery> deliveries;
    deliveries.swap(impl_->pending_deliveries_);
    if (impl_->handler) {
        impl_->deliver_locked(deliveries);
    }
}

void quic_udp_transport::set_manual_receive_credit(const bool enabled) {
    lock<mutex> guard(impl_->handler_mutex);
    if (!impl_->handler_installed_) {
        impl_->manual_receive_credit_ = enabled;
    }
}

void quic_udp_transport::consume_stream_data(const uint64_t stream_id, const size_t size) {
    lock<mutex> guard(impl_->send_mutex);
    impl_->consume_locked(stream_id, size);
}

void quic_udp_transport::cancel_stream(const uint64_t stream_id, const http3_error error) {
    lock<mutex> guard(impl_->send_mutex);
    impl_->cancel_stream_locked(stream_id, static_cast<uint64_t>(error));
}

void quic_udp_transport::close_connection(const http3_error error) {
    lock<mutex> guard(impl_->send_mutex);
    impl_->abort_connection_locked(static_cast<uint64_t>(error), true);
}

bool quic_udp_transport::drain(const milliseconds timeout) {
    unique_lock<mutex> guard(impl_->send_mutex);
    const auto settled = [this] {
        if (!impl_->pending_streams_.empty()) {
            return false;
        }
        for (const auto& queued: impl_->send_queue) {
            if (queued.space == quic_packet_space::application) {
                return false;
            }
        }
        for (const auto& entry: impl_->sent_records) {
            if (entry.second.space == quic_packet_space::application) {
                for (const auto& frame: entry.second.retransmittable) {
                    if (frame.type == quic_frame_type::stream) {
                        return false;
                    }
                }
            }
        }
        return true;
    };
    impl_->send_changed_.wait_for(guard, timeout, [&] { return !impl_->connected || settled(); });
    return impl_->connected && settled();
}

bool quic_udp_transport::request_key_update() {
    lock<mutex> guard(impl_->send_mutex);
    return impl_->request_key_update_locked();
}

void quic_udp_transport::set_stream_error_handler(stream_error_handler handler) {
    lock<mutex> guard(impl_->handler_mutex);
    impl_->error_handler_ = move(handler);
}

uint64_t quic_udp_transport::open_bidirectional() {
    uint64_t stream_id = 0;
    return impl_->open_stream(true, stream_id) ? stream_id : numeric_traits<uint64_t>::max();
}

uint64_t quic_udp_transport::open_unidirectional() {
    uint64_t stream_id = 0;
    return impl_->open_stream(false, stream_id) ? stream_id : numeric_traits<uint64_t>::max();
}

http3_send_result quic_udp_transport::send_stream(const uint64_t stream_id, const bool unidirectional,
                                                  const byte_t* data, const size_t len, const bool fin) {
    lock<mutex> guard(impl_->send_mutex);
    return impl_->queue_stream_locked(stream_id, unidirectional, data, len, fin);
}

bool quic_udp_transport::migrate(ports /*unused*/) { return false; }

shared_ptr<quic_udp_transport> quic_udp_client::connect(const string& host, ports port, bool verify_peer,
                                                        milliseconds timeout, const string& certificate_pem,
                                                        const string& private_key_pem,
                                                        shared_ptr<const x509_store> trust_store) {
    if (certificate_pem.empty() != private_key_pem.empty()) {
        return {};
    }
    auto transport = make_shared<quic_udp_transport>();
    auto& state = *transport->impl_;
    state.client = true;
    state.dcid = new_connection_id();
    state.original_dcid_ = state.dcid;
    state.scid = new_connection_id();
    state.connection = make_unique<quic_connection>(quic_endpoint_role::client, local_max_data, local_max_stream_data,
                                                    local_max_streams.bytes());
    state.local_parameters = state.make_local_parameters();
    if (const auto address = ip_address::parse(host, port)) {
        state.peer = *address;
    } else {
        try {
            dns::dns_resolver resolver;
            const auto addresses = resolver.resolve_host(host.view(), port);
            if (addresses.empty()) {
                return {};
            }
            state.peer = addresses.front();
            for (const auto& address: addresses) {
                if (address.address_family() == ip_family::inet4) {
                    state.peer = address;
                    break;
                }
            }
        } catch (...) {
            return {};
        }
    }

    quic_derive_initial_keys(state.dcid, state.initial_send, state.initial_receive);
    quic_tls13_config config;
    config.verify_peer = verify_peer;
    config.certificate_pem = certificate_pem;
    config.private_key_pem = private_key_pem;
    config.server_name = host;
    config.transport_parameters = quic_encode_transport_parameters(state.local_parameters);
    if (trust_store != nullptr) {
        config.trust_store = *trust_store;
    } else if (verify_peer) {
        static_cast<void>(config.trust_store.load_default_paths());
    }
    state.tls_client = make_unique<quic_tls13_client>(move(config));
    try {
        state.socket.open(state.peer.address_family());
        state.socket.connect(state.peer);
        state.socket.set_nonblocking(true);
        state.connected = true;
        state.socket_connected = true;
    } catch (...) {
        return {};
    }

    const byte_vector client_hello = state.tls_client->make_client_hello();
    if (!state.send_crypto(false, client_hello)) {
        return {};
    }
    const auto deadline = steady_clock::now() + min(timeout, max_handshake_timeout);
    bool application_ready = false;
    while (steady_clock::now() < deadline && state.connected && !state.handshake_confirmed_) {
        state.service_timers();
        byte_vector packet;
        if (!state.receive_datagram(packet)) {
            this_thread::sleep_for_ms(1);
            continue;
        }
        if (state.accept_retry(packet)) {
            if (!state.send_crypto(false, client_hello)) {
                return {};
            }
            continue;
        }
        state.handle_incoming(packet);

        if (!state.tls_client->hello_complete() && !state.crypto_initial_rx.contiguous().empty()) {
            const byte_vector& hello = state.crypto_initial_rx.contiguous();
            if (state.tls_client->accept_server_hello(
                        string_view(reinterpret_cast<const char*>(hello.data()), hello.size()))) {
                state.handshake_send = state.tls_client->client_handshake_keys();
                state.handshake_receive = state.tls_client->server_handshake_keys();
            }
        }
        if (state.tls_client->hello_complete() && !state.tls_client->complete() &&
            !state.crypto_handshake_rx.contiguous().empty()) {
            const byte_vector& flight = state.crypto_handshake_rx.contiguous();
            byte_vector client_finished;
            if (state.tls_client->accept_server_flight(
                        string_view(reinterpret_cast<const char*>(flight.data()), flight.size()), client_finished)) {
                if (!state.parse_peer_parameters(flight, false)) {
                    return {};
                }
                if (!state.send_crypto(true, client_finished)) {
                    return {};
                }
                state.install_application_secrets(state.tls_client->key_schedule());
                application_ready = true;
            }
        }
    }
    if (!application_ready || !state.handshake_confirmed_ || !state.connected) {
        return {};
    }
    state.start_threads();
    return transport;
}

struct quic_udp_server::impl {
    shared_ptr<quic_udp_endpoint> endpoint;
    ports port;
    string certificate_pem;
    string private_key_pem;
    bool require_client_certificate = false;
    shared_ptr<const x509_store> client_trust_store;
};

quic_udp_server::quic_udp_server(ports port, string certificate_pem, string private_key_pem,
                                 bool require_client_certificate, shared_ptr<const x509_store> client_trust_store) :
impl_(new impl) {
    if (require_client_certificate && client_trust_store == nullptr) {
        NEFORCE_THROW_EXCEPTION(value_exception("HTTP/3 client authentication requires a trust store"));
    }
    impl_->certificate_pem = move(certificate_pem);
    impl_->private_key_pem = move(private_key_pem);
    impl_->require_client_certificate = require_client_certificate;
    impl_->client_trust_store = move(client_trust_store);
    impl_->endpoint = make_shared<quic_udp_endpoint>(port);
    impl_->port = impl_->endpoint->port();
}

quic_udp_server::~quic_udp_server() = default;

ports quic_udp_server::port() const noexcept { return impl_->port; }

shared_ptr<quic_udp_transport> quic_udp_server::accept(milliseconds timeout) {
    auto transport = make_shared<quic_udp_transport>();
    auto& state = *transport->impl_;
    state.endpoint = impl_->endpoint;
    state.client = false;
    state.scid = new_connection_id();
    queued_datagram initial;
    if (!state.endpoint->accept_initial(initial, timeout, state.scid, state.original_dcid_, state.peer_route)) {
        return {};
    }
    ip_address client_address = initial.peer;
    state.peer = client_address;
    quic_packet_keys client_initial;
    quic_packet_keys server_initial;
    quic_derive_initial_keys(state.original_dcid_, client_initial, server_initial);
    state.initial_receive = client_initial;
    state.initial_send = server_initial;
    state.connection = make_unique<quic_connection>(quic_endpoint_role::server, local_max_data, local_max_stream_data,
                                                    local_max_streams.bytes());
    state.local_parameters = state.make_local_parameters();

    quic_tls13_config config;
    config.certificate_pem = impl_->certificate_pem;
    config.private_key_pem = impl_->private_key_pem;
    config.require_client_certificate = impl_->require_client_certificate;
    if (impl_->client_trust_store != nullptr) {
        config.trust_store = *impl_->client_trust_store;
    }
    config.transport_parameters = quic_encode_transport_parameters(state.local_parameters);
    state.tls_server = make_unique<quic_tls13_server>(move(config));

    state.account_datagram(initial.bytes.size());
    state.handle_incoming(initial.bytes, &client_address);

    const auto handshake_deadline = steady_clock::now() + min(timeout, max_handshake_timeout);
    bool hello_sent = false;
    bool complete = false;
    while (!complete && !state.stop && steady_clock::now() < handshake_deadline) {
        state.service_timers();
        if (!hello_sent && !state.crypto_initial_rx.contiguous().empty()) {
            const byte_vector& hello = state.crypto_initial_rx.contiguous();
            byte_vector server_hello;
            byte_vector flight;
            if (state.tls_message_complete(hello)) {
                if (state.tls_server->accept_client_hello(
                            string_view(reinterpret_cast<const char*>(hello.data()), hello.size()), server_hello,
                            flight)) {
                    if (!state.parse_peer_parameters(hello, true)) {
                        return {};
                    }
                    state.handshake_send = state.tls_server->server_handshake_keys();
                    state.handshake_receive = state.tls_server->client_handshake_keys();
                    if (!state.send_crypto(false, server_hello) || !state.send_crypto(true, flight)) {
                        return {};
                    }
                    hello_sent = true;
                } else {
                    lock<mutex> guard(state.send_mutex);
                    state.abort_connection_locked(0x128, false);
                    return {};
                }
            }
        }
        if (hello_sent && !state.crypto_handshake_rx.contiguous().empty()) {
            const byte_vector& flight = state.crypto_handshake_rx.contiguous();
            if (state.tls_message_complete(flight)) {
                if (state.tls_server->accept_client_finished(
                            string_view(reinterpret_cast<const char*>(flight.data()), flight.size()))) {
                    state.install_application_secrets(state.tls_server->key_schedule());
                    state.connected = true;
                    quic_frame confirmed;
                    confirmed.type = quic_frame_type::handshake_done;
                    const vector<quic_frame> frames{confirmed};
                    if (!state.send_packet_locked(quic_packet_space::application, quic_encode_frame(confirmed), true,
                                                  frames)) {
                        return {};
                    }
                    complete = true;
                    break;
                } else {
                    lock<mutex> guard(state.send_mutex);
                    state.abort_connection_locked(0x128, false);
                    return {};
                }
            }
        }
        byte_vector packet;
        if (!state.receive_datagram(packet, &client_address)) {
            continue;
        }
        state.handle_incoming(packet, &client_address);
    }
    if (!complete) {
        return {};
    }
    state.start_threads();
    return transport;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
