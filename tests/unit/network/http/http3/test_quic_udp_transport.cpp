#include "../../../../../src/network/http/http3/quic_connection.hpp"
#include "../../../../../src/network/http/http3/quic_crypto.hpp"
#include "../../../../../src/network/http/http3/quic_packet_protection.hpp"
#include "../../../../../src/network/http/http3/quic_recovery.hpp"
#include "../../../../../src/network/http/http3/quic_tls13.hpp"
#include "../../../../../src/network/http/http3/quic_udp_receive.hpp"
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/thread/scope_thread.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/network/http/http3/quic_protocol.hpp>
#include <NeForce/network/http/http3/quic_udp_transport.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
#include <helper/http_helpers.hpp>
#include <helper/valgrind.hpp>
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

    void establish_direct(quic_udp_server& server, const ports connect_port, shared_ptr<quic_udp_transport>& client,
                          shared_ptr<quic_udp_transport>& accepted) {
        scope_thread accept_thread([&server, &accepted] { accepted = server.accept(milliseconds(5000)); });
        this_thread::sleep_for(milliseconds(50));
        client = quic_udp_client::connect("127.0.0.1", connect_port, false, milliseconds(5000));
        accept_thread.join();
    }

    bool wait_settled(const shared_ptr<quic_udp_transport>& transport,
                      const milliseconds timeout = milliseconds(2000)) {
        const auto deadline = steady_clock::now() + neforce::test::slow_timeout(timeout);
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
        explicit quic_udp_proxy(const ports target_port) :
        target_(ip_address::parse("127.0.0.1", target_port).value()) {
            socket_.open(ip_family::inet4);
            // Non-blocking receive avoids Windows discarding queued UDP datagrams on a 1ms recv timeout.
            socket_.set_nonblocking(true);
            socket_.bind(ip_address::parse("127.0.0.1", ports(0)).value());
            port_ = socket_.local_endpoint().value().port();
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

        NEFORCE_NODISCARD ports port() const noexcept { return port_; }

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
        ports port_;
        atomic<uint64_t> drop_count_{0};
        atomic<bool> drop_server_packets_{false};
        atomic<bool> saw_server_packet_{false};
        atomic<bool> stop_{false};
        thread worker_;
    };

    quic_transport_parameters default_peer_parameters() {
        quic_transport_parameters parameters;
        parameters.max_idle_timeout = milliseconds(30000);
        parameters.max_udp_payload_size = neforce::http::inner::quic_udp_max_payload;
        parameters.disable_active_migration = true;
        parameters.initial_max_data = 1_MB;
        parameters.initial_max_stream_data_bidi_local = 256_KB;
        parameters.initial_max_stream_data_bidi_remote = 256_KB;
        parameters.initial_max_stream_data_uni = 256_KB;
        parameters.initial_max_streams_bidi = 4_KB;
        parameters.initial_max_streams_uni = 4_KB;
        parameters.ack_delay_exponent = quic_default_ack_delay_exponent;
        parameters.max_ack_delay = quic_default_max_ack_delay;
        parameters.active_connection_id_limit = quic_default_active_connection_id_limit;
        return parameters;
    }

    bool load_identity(string& certificate_pem, string& private_key_pem) {
        path certificate;
        path key;
        if (!resolve_test_certificate(certificate, key)) {
            return false;
        }
        certificate_pem = read_text_file(certificate);
        private_key_pem = read_text_file(key);
        return true;
    }

    template <typename Predicate>
    bool wait_condition(Predicate&& predicate, const milliseconds timeout = milliseconds(5000)) {
        const auto deadline = steady_clock::now() + neforce::test::slow_timeout(timeout);
        while (steady_clock::now() < deadline) {
            if (predicate()) {
                return true;
            }
            this_thread::sleep_for(milliseconds(2));
        }
        return predicate();
    }

    struct raw_peer_packet {
        quic_packet_space space = quic_packet_space::application;
        uint64_t packet_number = 0;
        vector<quic_frame> frames;
    };

    quic_packet_keys next_packet_keys(byte_vector& secret, const quic_packet_keys& old) {
        secret = quic_hkdf_expand_label(secret, "quic ku", {}, 32);
        auto keys = quic_derive_packet_keys(secret);
        for (size_t index = 0; index < sizeof(keys.hp); ++index) {
            keys.hp[index] = old.hp[index];
        }
        return keys;
    }

    byte_vector fixed_connection_id(const byte_t seed) {
        byte_vector id(8);
        for (size_t index = 0; index < id.size(); ++index) {
            id[index] = static_cast<byte_t>(seed + index);
        }
        return id;
    }

    bool frames_require_ack(const vector<quic_frame>& frames) {
        for (const quic_frame& frame: frames) {
            if (frame.type != quic_frame_type::ack && frame.type != quic_frame_type::ack_ecn &&
                frame.type != quic_frame_type::padding && frame.type != quic_frame_type::connection_close_transport &&
                frame.type != quic_frame_type::connection_close_application) {
                return true;
            }
        }
        return false;
    }

    class raw_quic_server {
    public:
        enum class retry_mode {
            none,
            valid,
            corrupt_tag,
            bad_version,
            wrong_dcid,
            empty_token,
            empty_scid,
            original_scid,
            truncated
        };

        struct options {
            string certificate_pem;
            string private_key_pem;
            quic_transport_parameters parameters = default_peer_parameters();
            bool include_parameters = true;
            bool raw_parameters = false;
            byte_vector encoded_parameters;
            byte_vector extra_parameters;
            bool wrong_initial_source_cid = false;
            bool wrong_original_dcid = false;
            bool send_handshake_done = true;
            bool close_after_flight = false;
            bool bogus_server_hello = false;
            bool bogus_server_flight = false;
            bool inject_early_garbage = false;
            bool corrupt_handshake_crypto = false;
            bool coalesce_server_flight = false;
            bool send_late_retry = false;
            bool auto_ack = true;
            retry_mode retry = retry_mode::none;
        };

        explicit raw_quic_server(options opts) :
        options_(move(opts)) {
            auto_ack_ = options_.auto_ack;
            server_scid_ = fixed_connection_id(0x51);
            socket_.open(ip_family::inet4);
            // A blocking recv with a short timeout can drop queued datagrams on Windows;
            // poll a non-blocking socket so ACKs and control frames are never lost.
            socket_.set_nonblocking(true);
            socket_.bind(ip_address::parse("127.0.0.1", ports(0)).value());
            port_ = socket_.local_endpoint().value().port();
            worker_ = thread([this] { run(); });
        }

        ~raw_quic_server() {
            stop_ = true;
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        raw_quic_server(const raw_quic_server&) = delete;
        raw_quic_server& operator=(const raw_quic_server&) = delete;

        ports port() const noexcept { return port_; }

        bool established() const {
            lock<mutex> guard(state_mutex_);
            return established_;
        }

        void set_auto_ack(const bool enabled) {
            lock<mutex> guard(state_mutex_);
            auto_ack_ = enabled;
        }

        byte_vector client_connection_id() const {
            lock<mutex> guard(state_mutex_);
            return client_scid_;
        }

        byte_vector server_connection_id() const {
            lock<mutex> guard(state_mutex_);
            return server_scid_;
        }

        quic_packet_keys application_send_keys() const {
            lock<mutex> guard(state_mutex_);
            return app_send_;
        }

        quic_packet_keys previous_application_send_keys() const {
            lock<mutex> guard(state_mutex_);
            return previous_app_send_;
        }

        uint64_t first_send_phase_packet() const {
            lock<mutex> guard(state_mutex_);
            return first_new_phase_pn_;
        }

        uint64_t allocate_application_packet_number() {
            lock<mutex> guard(state_mutex_);
            return app_send_pn_++;
        }

        void advance_send_key() {
            lock<mutex> guard(state_mutex_);
            previous_app_send_ = app_send_;
            first_new_phase_pn_ = app_send_pn_;
            app_send_ = next_packet_keys(send_secret_, app_send_);
            ++send_generation_;
        }

        void send_datagram(const byte_vector& bytes) { send_raw(bytes); }

        void send_payload(const byte_vector& payload) {
            lock<mutex> guard(state_mutex_);
            send_application_payload_locked(payload);
        }

        void send_frames(const vector<quic_frame>& frames) {
            lock<mutex> guard(state_mutex_);
            byte_vector payload;
            for (const quic_frame& frame: frames) {
                quic_encode_frame(payload, frame);
            }
            send_application_payload_locked(payload);
        }

        void send_payload_in_next_phase(const byte_vector& payload) {
            lock<mutex> guard(state_mutex_);
            previous_app_send_ = app_send_;
            first_new_phase_pn_ = app_send_pn_;
            app_send_ = next_packet_keys(send_secret_, app_send_);
            ++send_generation_;
            send_application_payload_locked(payload);
        }

        void send_payload_in_previous_phase(const byte_vector& payload) {
            lock<mutex> guard(state_mutex_);
            if (first_new_phase_pn_ == 0) {
                return;
            }
            const uint64_t packet_number = first_new_phase_pn_ - 1;
            const auto packet = quic_protect_packet(previous_app_send_, false, 0, client_scid_, {}, packet_number,
                                                    payload, ((send_generation_ - 1) & 1U) != 0, {});
            send_raw_locked(packet);
        }

        byte_vector build_application_packet(const byte_vector& payload, const bool corrupt_reserved = false,
                                             const bool wrong_destination = false, const bool long_header = false,
                                             const uint8_t long_type = 0) {
            lock<mutex> guard(state_mutex_);
            const uint64_t packet_number = app_send_pn_++;
            const byte_vector destination = wrong_destination ? fixed_connection_id(0xa1) : client_scid_;
            auto packet = quic_protect_packet(app_send_, long_header, long_type, destination,
                                              long_header ? server_scid_ : byte_vector{}, packet_number, payload,
                                              (send_generation_ & 1U) != 0, {});
            if (corrupt_reserved && !packet.empty()) {
                packet[0] ^= 0x08;
            }
            return packet;
        }

        void send_handshake_payload(const byte_vector& payload) {
            lock<mutex> guard(state_mutex_);
            if (!handshake_send_.valid) {
                return;
            }
            const auto packet = quic_protect_packet(handshake_send_, true, 2, client_scid_, server_scid_,
                                                    handshake_send_pn_, payload);
            if (!packet.empty()) {
                ++handshake_send_pn_;
                send_raw_locked(packet);
            }
        }

        void send_handshake_frames(const vector<quic_frame>& frames) {
            byte_vector payload;
            for (const quic_frame& frame: frames) {
                quic_encode_frame(payload, frame);
            }
            send_handshake_payload(payload);
        }

        byte_vector build_application_packet_at(const quic_packet_keys& keys, const uint64_t packet_number,
                                                const byte_vector& payload, const bool key_phase) {
            lock<mutex> guard(state_mutex_);
            return quic_protect_packet(keys, false, 0, client_scid_, {}, packet_number, payload, key_phase, {});
        }

        vector<raw_peer_packet> received_frames() const {
            lock<mutex> guard(state_mutex_);
            return received_;
        }

        void clear_received() {
            lock<mutex> guard(state_mutex_);
            received_.clear();
        }

    private:
        void send_raw(const byte_vector& bytes) {
            lock<mutex> guard(send_mutex_);
            if (!client_known_) {
                return;
            }
            try {
                const memory_view<const char> view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                for (int attempt = 0; attempt < 100; ++attempt) {
                    const ssize_t sent = socket_.send_to(view, client_addr_);
                    if (sent == static_cast<ssize_t>(bytes.size())) {
                        break;
                    }
                    if (sent != 0) {
                        break;
                    }
                    this_thread::sleep_for_ms(1);
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
        }

        void send_raw_locked(const byte_vector& bytes) { send_raw(bytes); }

        void run() {
            byte_t buffer[65536] = {};
            while (!stop_) {
                try {
                    auto received =
                            socket_.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
                    if (received.first <= 0) {
                        this_thread::sleep_for_ms(1);
                        continue;
                    }
                    const byte_vector packet(buffer, buffer + received.first);
                    handle_datagram(packet, received.second);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // ignore
                }
            }
        }

        void handle_datagram(const byte_vector& packet, const ip_address& from) {
            lock<mutex> guard(state_mutex_);
            client_addr_ = from;
            client_known_ = true;
            if (!got_first_) {
                if (!setup_initial_locked(packet)) {
                    return;
                }
            }
            if (packet.size() >= 2 && (packet[0] & 0x80) != 0) {
                const uint8_t long_type = static_cast<uint8_t>((packet[0] >> 4) & 0x03);
                if (long_type == 0) {
                    process_initial_locked(packet);
                } else if (long_type == 2) {
                    process_handshake_locked(packet);
                }
                return;
            }
            if (established_) {
                process_application_locked(packet);
            }
        }

        bool setup_initial_locked(const byte_vector& packet) {
            if (packet.size() < 7 || (packet[0] & 0x80) == 0 || ((packet[0] >> 4) & 0x03) != 0) {
                return false;
            }
            const size_t dcid_length = packet[5];
            if (6 + dcid_length + 1 > packet.size()) {
                return false;
            }
            const byte_vector packet_dcid(packet.begin() + 6, packet.begin() + 6 + static_cast<ptrdiff_t>(dcid_length));
            const size_t scid_offset = 6 + dcid_length;
            const size_t scid_length = packet[scid_offset];
            if (scid_offset + 1 + scid_length > packet.size()) {
                return false;
            }
            byte_vector packet_scid(packet.begin() + scid_offset + 1,
                                    packet.begin() + scid_offset + 1 + static_cast<ptrdiff_t>(scid_length));
            size_t token_offset = scid_offset + 1 + scid_length;
            const auto token_length = quic_varint_decode(const_byte_view(packet.data(), packet.size()), token_offset);
            if (!token_length) {
                return false;
            }
            const bool has_token = *token_length != 0;
            if (options_.retry != retry_mode::none) {
                if (!retry_sent_) {
                    original_dcid_ = packet_dcid;
                    client_scid_ = packet_scid;
                    retry_sent_ = true;
                    const auto retry_packet = build_retry_packet(options_.retry);
                    if (retry_packet.empty()) {
                        return false;
                    }
                    retry_target_ = fixed_connection_id(0x71);
                    send_raw_locked(retry_packet);
                    return false;
                }
                if (options_.retry != retry_mode::valid || !has_token) {
                    return false;
                }
                retry_scid_ = retry_target_;
            } else {
                original_dcid_ = packet_dcid;
                client_scid_ = packet_scid;
            }
            quic_derive_initial_keys(packet_dcid, initial_receive_, initial_send_);
            quic_transport_parameters parameters = options_.parameters;
            if (!options_.raw_parameters) {
                parameters.initial_source_connection_id =
                        options_.wrong_initial_source_cid ? fixed_connection_id(0x91) : server_scid_;
                parameters.original_destination_connection_id =
                        options_.wrong_original_dcid ? fixed_connection_id(0x81) : original_dcid_;
                if (!retry_scid_.empty()) {
                    parameters.retry_source_connection_id = retry_scid_;
                }
            }
            quic_tls13_config config;
            config.certificate_pem = options_.certificate_pem;
            config.private_key_pem = options_.private_key_pem;
            config.verify_peer = false;
            config.alpn = "h3";
            if (options_.include_parameters) {
                config.transport_parameters = options_.raw_parameters ? options_.encoded_parameters
                                                                      : quic_encode_transport_parameters(parameters);
                config.transport_parameters.insert(config.transport_parameters.end(), options_.extra_parameters.begin(),
                                                   options_.extra_parameters.end());
            }
            tls_server_ = make_unique<quic_tls13_server>(move(config));
            got_first_ = true;
            return true;
        }

        byte_vector build_retry_packet(const retry_mode mode) const {
            if (mode == retry_mode::truncated) {
                return byte_vector{0xf0};
            }
            const byte_vector destination = mode == retry_mode::wrong_dcid ? fixed_connection_id(0xa1) : client_scid_;
            byte_vector source = fixed_connection_id(0x71);
            if (mode == retry_mode::empty_scid) {
                source.clear();
            } else if (mode == retry_mode::original_scid) {
                source = original_dcid_;
            }
            byte_vector token{'r', 'e', 't', 'r', 'y'};
            if (mode == retry_mode::empty_token) {
                token.clear();
            }
            byte_vector packet;
            packet.push_back(0xf0);
            packet.push_back(0);
            packet.push_back(0);
            packet.push_back(0);
            packet.push_back(static_cast<byte_t>(mode == retry_mode::bad_version ? 2 : 1));
            packet.push_back(static_cast<byte_t>(destination.size()));
            packet.insert(packet.end(), destination.begin(), destination.end());
            packet.push_back(static_cast<byte_t>(source.size()));
            packet.insert(packet.end(), source.begin(), source.end());
            packet.insert(packet.end(), token.begin(), token.end());
            const byte_t key[16] = {0xbe, 0x0c, 0x69, 0x0b, 0x9f, 0x66, 0x57, 0x5a,
                                    0x1d, 0x76, 0x6b, 0x54, 0xe3, 0x68, 0xc8, 0x4e};
            const byte_t nonce[12] = {0x46, 0x15, 0x99, 0xd3, 0x5d, 0x63, 0x2b, 0xf2, 0x23, 0x98, 0x25, 0xbb};
            byte_vector aad{static_cast<byte_t>(original_dcid_.size())};
            aad.insert(aad.end(), original_dcid_.begin(), original_dcid_.end());
            aad.insert(aad.end(), packet.begin(), packet.end());
            byte_vector ciphertext;
            byte_t tag[16] = {};
            if (!quic_aead_encrypt(key, nonce, aad, {}, ciphertext, tag)) {
                return {};
            }
            if (mode == retry_mode::corrupt_tag) {
                tag[0] ^= 0x01;
            }
            packet.insert(packet.end(), tag, tag + 16);
            return packet;
        }

        void process_initial_locked(const byte_vector& packet) {
            if (!initial_receive_.valid) {
                return;
            }
            bool long_header = false;
            uint8_t long_type = 0;
            byte_vector destination;
            byte_vector source;
            uint64_t packet_number = 0;
            byte_vector payload;
            if (!quic_unprotect_packet(initial_receive_, const_byte_view(packet.data(), packet.size()), long_header,
                                       long_type, destination, source, packet_number, payload)) {
                return;
            }
            vector<quic_frame> frames;
            try {
                frames = quic_decode_frames(const_byte_view(payload.data(), payload.size()));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                return;
            }
            if (!has_initial_received_ || packet_number > largest_initial_received_) {
                largest_initial_received_ = packet_number;
                has_initial_received_ = true;
            }
            if (!hello_accepted_) {
                for (const quic_frame& frame: frames) {
                    if (frame.type == quic_frame_type::crypto) {
                        static_cast<void>(crypto_initial_rx_.add(frame.offset.bytes(), frame.data));
                    }
                }
            }
            if (frames_require_ack(frames)) {
                send_ack_locked(quic_packet_space::initial, largest_initial_received_);
            }
            if (hello_accepted_ || tls_server_ == nullptr) {
                return;
            }
            const byte_vector& hello = crypto_initial_rx_.contiguous();
            if (hello.empty()) {
                return;
            }
            byte_vector server_hello;
            byte_vector flight;
            if (!tls_server_->accept_client_hello(
                        string_view(reinterpret_cast<const char*>(hello.data()), hello.size()), server_hello, flight)) {
                return;
            }
            hello_accepted_ = true;
            if (options_.inject_early_garbage) {
                send_raw_locked(byte_vector(8, 0x40));
            }
            if (options_.bogus_server_hello) {
                send_crypto_locked(quic_packet_space::initial, byte_vector{0x00, 0x00, 0x00, 0x00});
                return;
            }
            handshake_send_ = tls_server_->server_handshake_keys();
            handshake_receive_ = tls_server_->client_handshake_keys();
            if (options_.coalesce_server_flight && !options_.bogus_server_flight && !flight.empty()) {
                quic_frame hello_frame;
                hello_frame.type = quic_frame_type::crypto;
                hello_frame.offset = byte_size{0};
                hello_frame.data = server_hello;
                auto hello_packet = quic_protect_packet(initial_send_, true, 0, client_scid_, server_scid_,
                                                        initial_send_pn_, quic_encode_frame(hello_frame));
                if (!hello_packet.empty()) {
                    ++initial_send_pn_;
                }
                const size_t first_chunk = min<size_t>(900, flight.size());
                quic_frame first;
                first.type = quic_frame_type::crypto;
                first.offset = byte_size{0};
                first.data.assign(flight.begin(), flight.begin() + static_cast<ptrdiff_t>(first_chunk));
                auto first_packet = quic_protect_packet(handshake_send_, true, 2, client_scid_, server_scid_,
                                                        handshake_send_pn_, quic_encode_frame(first));
                if (!first_packet.empty()) {
                    ++handshake_send_pn_;
                }
                hello_packet.insert(hello_packet.end(), first_packet.begin(), first_packet.end());
                send_raw_locked(hello_packet);
                if (flight.size() > first_chunk) {
                    send_crypto_locked(quic_packet_space::handshake, flight, first_chunk);
                }
            } else {
                send_crypto_locked(quic_packet_space::initial, server_hello);
                if (options_.bogus_server_flight) {
                    send_crypto_locked(quic_packet_space::handshake, byte_vector{0x08, 0x00, 0x00, 0x00});
                } else {
                    send_crypto_locked(quic_packet_space::handshake, flight);
                }
            }
            if (options_.corrupt_handshake_crypto) {
                send_crypto_locked(quic_packet_space::handshake, byte_vector{'b', 'a', 'd'});
            }
            if (options_.send_late_retry) {
                const auto late_retry = build_retry_packet(retry_mode::valid);
                if (!late_retry.empty()) {
                    send_raw_locked(late_retry);
                }
            }
            if (options_.close_after_flight) {
                send_close_locked(quic_packet_space::handshake);
            }
        }

        void process_handshake_locked(const byte_vector& packet) {
            if (!handshake_receive_.valid) {
                return;
            }
            bool long_header = false;
            uint8_t long_type = 0;
            byte_vector destination;
            byte_vector source;
            uint64_t packet_number = 0;
            byte_vector payload;
            if (!quic_unprotect_packet(handshake_receive_, const_byte_view(packet.data(), packet.size()), long_header,
                                       long_type, destination, source, packet_number, payload)) {
                return;
            }
            vector<quic_frame> frames;
            try {
                frames = quic_decode_frames(const_byte_view(payload.data(), payload.size()));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                return;
            }
            if (!has_handshake_received_ || packet_number > largest_handshake_received_) {
                largest_handshake_received_ = packet_number;
                has_handshake_received_ = true;
            }
            if (!finished_accepted_) {
                for (const quic_frame& frame: frames) {
                    if (frame.type == quic_frame_type::crypto) {
                        static_cast<void>(crypto_handshake_rx_.add(frame.offset.bytes(), frame.data));
                    }
                }
            }
            if (frames_require_ack(frames)) {
                send_ack_locked(quic_packet_space::handshake, largest_handshake_received_);
            }
            if (finished_accepted_ || tls_server_ == nullptr) {
                return;
            }
            const byte_vector& flight = crypto_handshake_rx_.contiguous();
            if (flight.empty()) {
                return;
            }
            if (!tls_server_->accept_client_finished(
                        string_view(reinterpret_cast<const char*>(flight.data()), flight.size()))) {
                return;
            }
            finished_accepted_ = true;
            const quic_tls13_key_schedule& schedule = tls_server_->key_schedule();
            send_secret_ = schedule.server_ap_secret;
            receive_secret_ = schedule.client_ap_secret;
            app_send_ = tls_server_->server_application_keys();
            app_receive_ = tls_server_->client_application_keys();
            if (!options_.send_handshake_done) {
                return;
            }
            quic_frame done;
            done.type = quic_frame_type::handshake_done;
            send_application_payload_locked(quic_encode_frame(done));
            established_ = true;
        }

        void process_application_locked(const byte_vector& packet) {
            if (packet.empty() || (packet[0] & 0x80) != 0 || !app_receive_.valid) {
                return;
            }
            bool opened = false;
            bool long_header = false;
            byte_vector payload;
            uint64_t packet_number = 0;
            auto try_open = [&](const quic_packet_keys& keys) {
                bool parsed_long = false;
                uint8_t parsed_type = 0;
                byte_vector parsed_destination;
                byte_vector parsed_source;
                uint64_t parsed_number = 0;
                byte_vector parsed_payload;
                bool phase = false;
                bool reserved = false;
                if (!quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), parsed_long,
                                           parsed_type, parsed_destination, parsed_source, parsed_number,
                                           parsed_payload, none, nullptr, server_scid_.size(), &phase, &reserved)) {
                    return false;
                }
                long_header = parsed_long;
                payload = move(parsed_payload);
                packet_number = parsed_number;
                return true;
            };
            opened = try_open(app_receive_);
            if (!opened) {
                byte_vector candidate_secret = receive_secret_;
                auto candidate = next_packet_keys(candidate_secret, app_receive_);
                if (try_open(candidate)) {
                    app_receive_ = candidate;
                    receive_secret_ = candidate_secret;
                    ++receive_generation_;
                    opened = true;
                }
            }
            if (!opened || long_header) {
                return;
            }
            vector<quic_frame> frames;
            try {
                frames = quic_decode_frames(const_byte_view(payload.data(), payload.size()));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                return;
            }
            raw_peer_packet record;
            record.space = quic_packet_space::application;
            record.packet_number = packet_number;
            record.frames = frames;
            received_.push_back(move(record));
            if (auto_ack_ && frames_require_ack(frames)) {
                send_ack_locked(quic_packet_space::application, packet_number);
            }
        }

        void send_application_payload_locked(const byte_vector& payload) {
            const uint64_t packet_number = app_send_pn_;
            const auto packet = quic_protect_packet(app_send_, false, 0, client_scid_, {}, packet_number, payload,
                                                    (send_generation_ & 1U) != 0, {});
            if (packet.empty()) {
                return;
            }
            ++app_send_pn_;
            send_raw_locked(packet);
        }

        void send_ack_locked(const quic_packet_space space, const uint64_t largest) {
            quic_frame ack;
            ack.type = quic_frame_type::ack;
            ack.largest_acknowledged = largest;
            const byte_vector payload = quic_encode_frame(ack);
            byte_vector packet;
            if (space == quic_packet_space::initial) {
                packet = quic_protect_packet(initial_send_, true, 0, client_scid_, server_scid_, initial_send_pn_,
                                             payload, false, {});
                if (!packet.empty()) {
                    ++initial_send_pn_;
                }
            } else if (space == quic_packet_space::handshake) {
                packet = quic_protect_packet(handshake_send_, true, 2, client_scid_, server_scid_, handshake_send_pn_,
                                             payload, false, {});
                if (!packet.empty()) {
                    ++handshake_send_pn_;
                }
            } else if (app_send_.valid) {
                packet = quic_protect_packet(app_send_, false, 0, client_scid_, {}, app_send_pn_, payload,
                                             (send_generation_ & 1U) != 0, {});
                if (!packet.empty()) {
                    ++app_send_pn_;
                }
            }
            if (!packet.empty()) {
                send_raw_locked(packet);
            }
        }

        void send_crypto_locked(const quic_packet_space space, const byte_vector& data, const size_t start_offset = 0) {
            const size_t chunk_size = 900;
            size_t offset = start_offset;
            while (offset < data.size()) {
                const size_t chunk = min(chunk_size, data.size() - offset);
                quic_frame frame;
                frame.type = quic_frame_type::crypto;
                frame.offset = byte_size{offset};
                frame.data.assign(data.begin() + static_cast<ptrdiff_t>(offset),
                                  data.begin() + static_cast<ptrdiff_t>(offset + chunk));
                const byte_vector payload = quic_encode_frame(frame);
                byte_vector packet;
                if (space == quic_packet_space::initial) {
                    packet = quic_protect_packet(initial_send_, true, 0, client_scid_, server_scid_, initial_send_pn_,
                                                 payload);
                    if (!packet.empty()) {
                        ++initial_send_pn_;
                    }
                } else {
                    packet = quic_protect_packet(handshake_send_, true, 2, client_scid_, server_scid_,
                                                 handshake_send_pn_, payload);
                    if (!packet.empty()) {
                        ++handshake_send_pn_;
                    }
                }
                if (packet.empty()) {
                    return;
                }
                send_raw_locked(packet);
                offset += chunk;
            }
        }

        void send_close_locked(const quic_packet_space space) {
            quic_frame frame;
            frame.type = quic_frame_type::connection_close_transport;
            frame.error_code = 0x0a;
            const byte_vector payload = quic_encode_frame(frame);
            if (space == quic_packet_space::handshake) {
                auto packet = quic_protect_packet(handshake_send_, true, 2, client_scid_, server_scid_,
                                                  handshake_send_pn_, payload);
                if (!packet.empty()) {
                    ++handshake_send_pn_;
                    send_raw_locked(packet);
                }
            } else {
                send_application_payload_locked(payload);
            }
        }

        options options_;
        udp_socket socket_;
        mutable mutex state_mutex_;
        mutex send_mutex_;
        ports port_;
        ip_address client_addr_;
        bool client_known_ = false;
        atomic<bool> stop_{false};
        thread worker_;
        byte_vector server_scid_;
        byte_vector client_scid_;
        byte_vector original_dcid_;
        byte_vector retry_target_;
        byte_vector retry_scid_;
        bool got_first_ = false;
        bool retry_sent_ = false;
        bool hello_accepted_ = false;
        bool finished_accepted_ = false;
        bool established_ = false;
        bool auto_ack_ = true;
        unique_ptr<quic_tls13_server> tls_server_;
        quic_packet_keys initial_send_;
        quic_packet_keys initial_receive_;
        quic_packet_keys handshake_send_;
        quic_packet_keys handshake_receive_;
        quic_packet_keys app_send_;
        quic_packet_keys app_receive_;
        quic_packet_keys previous_app_send_;
        byte_vector send_secret_;
        byte_vector receive_secret_;
        uint64_t send_generation_ = 0;
        uint64_t receive_generation_ = 0;
        uint64_t initial_send_pn_ = 0;
        uint64_t handshake_send_pn_ = 0;
        uint64_t app_send_pn_ = 0;
        uint64_t first_new_phase_pn_ = 0;
        uint64_t largest_initial_received_ = 0;
        uint64_t largest_handshake_received_ = 0;
        bool has_initial_received_ = false;
        bool has_handshake_received_ = false;
        neforce::http::inner::quic_crypto_reassembly crypto_initial_rx_;
        neforce::http::inner::quic_crypto_reassembly crypto_handshake_rx_;
        vector<raw_peer_packet> received_;
    };

    quic_frame stream_frame(const uint64_t stream_id, const uint64_t offset, const byte_vector& data,
                            const bool fin = false) {
        quic_frame frame;
        frame.type = quic_frame_type::stream;
        frame.stream_id = stream_id;
        frame.offset = byte_size{offset};
        frame.has_offset = offset != 0;
        frame.has_length = true;
        frame.fin = fin;
        frame.data = data;
        return frame;
    }

    quic_frame reset_frame(const uint64_t stream_id, const uint64_t error, const uint64_t final_size) {
        quic_frame frame;
        frame.type = quic_frame_type::reset_stream;
        frame.stream_id = stream_id;
        frame.application_error_code = error;
        frame.final_size = byte_size{final_size};
        return frame;
    }

    quic_frame ping_frame() {
        quic_frame frame;
        frame.type = quic_frame_type::ping;
        return frame;
    }

    byte_vector encode_frames(const vector<quic_frame>& frames) {
        byte_vector payload;
        for (const quic_frame& frame: frames) {
            quic_encode_frame(payload, frame);
        }
        return payload;
    }

    raw_quic_server::options server_options(const string& certificate_pem, const string& private_key_pem) {
        raw_quic_server::options options;
        options.certificate_pem = certificate_pem;
        options.private_key_pem = private_key_pem;
        return options;
    }

    size_t received_frame_count(const raw_quic_server& server, const quic_frame_type type) {
        size_t count = 0;
        for (const raw_peer_packet& packet: server.received_frames()) {
            for (const quic_frame& frame: packet.frames) {
                if (frame.type == type) {
                    ++count;
                }
            }
        }
        return count;
    }

    class raw_quic_client {
    public:
        struct options {
            string alpn = "h3";
            quic_transport_parameters parameters = default_peer_parameters();
            bool include_parameters = true;
            bool raw_parameters = false;
            byte_vector encoded_parameters;
            byte_vector override_client_hello;
            size_t dcid_length = 8;
            bool corrupt_finished = false;
            bool truncate_finished = false;
        };

        explicit raw_quic_client(options opts) :
        options_(move(opts)) {
            client_dcid_.resize(options_.dcid_length);
            for (size_t index = 0; index < client_dcid_.size(); ++index) {
                client_dcid_[index] = static_cast<byte_t>(0x31 + index);
            }
            client_scid_ = fixed_connection_id(0x21);
            socket_.open(ip_family::inet4);
            // Windows discards queued UDP datagrams when a blocking recv hits a 1ms timeout.
            // Poll non-blockingly in the test harness so handshake packets are not lost.
            socket_.set_nonblocking(true);
            socket_.bind(ip_address::parse("127.0.0.1", ports(0)).value());
            quic_transport_parameters parameters = options_.parameters;
            if (!options_.raw_parameters) {
                parameters.initial_source_connection_id = client_scid_;
            }
            quic_tls13_config config;
            config.alpn = options_.alpn;
            config.verify_peer = false;
            if (options_.include_parameters) {
                config.transport_parameters = options_.raw_parameters ? options_.encoded_parameters
                                                                      : quic_encode_transport_parameters(parameters);
            }
            tls_client_ = make_unique<quic_tls13_client>(move(config));
            hello_ = options_.override_client_hello.empty() ? tls_client_->make_client_hello()
                                                            : options_.override_client_hello;
            use_tls_ = options_.override_client_hello.empty();
            quic_derive_initial_keys(client_dcid_, initial_send_, initial_receive_);
        }

        raw_quic_client(const raw_quic_client&) = delete;
        raw_quic_client& operator=(const raw_quic_client&) = delete;

        byte_vector connection_id() const { return client_scid_; }

        bool perform(const ports server_port, const milliseconds timeout, const bool wait_for_done = true) {
            server_ = ip_address::parse("127.0.0.1", server_port).value();
            send_initial_hello();
            const auto deadline = steady_clock::now() + timeout;
            while (steady_clock::now() < deadline) {
                if (closed_) {
                    break;
                }
                if (!pump_once()) {
                    this_thread::sleep_for_ms(1);
                    continue;
                }
                if (wait_for_done && handshake_done_) {
                    return true;
                }
                if (!wait_for_done && finished_sent_) {
                    return true;
                }
            }
            return wait_for_done ? handshake_done_ : finished_sent_;
        }

        bool handshake_done() const noexcept { return handshake_done_; }

        bool closed() const noexcept { return closed_; }

        uint64_t close_error() const noexcept { return close_error_; }

        void send_frames(const vector<quic_frame>& frames) {
            byte_vector payload;
            for (const quic_frame& frame: frames) {
                quic_encode_frame(payload, frame);
            }
            send_application_payload(payload);
        }

        void send_payload(const byte_vector& payload) { send_application_payload(payload); }

    private:
        void send_to_server(const byte_vector& bytes) {
            socket_.send_to(memory_view<const char>(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                            server_);
        }

        void send_initial_hello() {
            quic_frame frame;
            frame.type = quic_frame_type::crypto;
            frame.offset = byte_size{0};
            frame.data = hello_;
            byte_vector payload = quic_encode_frame(frame);
            if (payload.size() < quic_min_initial_udp_payload_size) {
                payload.resize(quic_min_initial_udp_payload_size, 0);
            }
            const auto packet = quic_protect_packet(initial_send_, true, 0, client_dcid_, client_scid_,
                                                    initial_send_pn_++, payload);
            if (!packet.empty()) {
                send_to_server(packet);
            }
        }

        void send_application_payload(const byte_vector& payload) {
            if (!app_send_.valid) {
                return;
            }
            const auto packet =
                    quic_protect_packet(app_send_, false, 0, server_scid_, {}, app_send_pn_++, payload, false, {});
            if (!packet.empty()) {
                send_to_server(packet);
            }
        }

        void send_crypto_payload(const quic_packet_space space, const byte_vector& data) {
            const size_t chunk_size = 900;
            size_t offset = 0;
            while (offset < data.size()) {
                const size_t chunk = min(chunk_size, data.size() - offset);
                quic_frame frame;
                frame.type = quic_frame_type::crypto;
                frame.offset = byte_size{offset};
                frame.data.assign(data.begin() + static_cast<ptrdiff_t>(offset),
                                  data.begin() + static_cast<ptrdiff_t>(offset + chunk));
                const byte_vector payload = quic_encode_frame(frame);
                byte_vector packet;
                if (space == quic_packet_space::initial) {
                    packet = quic_protect_packet(initial_send_, true, 0, server_scid_, client_scid_, initial_send_pn_++,
                                                 payload);
                } else {
                    packet = quic_protect_packet(handshake_send_, true, 2, server_scid_, client_scid_,
                                                 handshake_send_pn_++, payload);
                }
                if (!packet.empty()) {
                    send_to_server(packet);
                }
                offset += chunk;
            }
        }

        void send_ack(const quic_packet_space space, const uint64_t largest) {
            quic_frame ack;
            ack.type = quic_frame_type::ack;
            ack.largest_acknowledged = largest;
            const byte_vector payload = quic_encode_frame(ack);
            byte_vector packet;
            if (space == quic_packet_space::initial) {
                packet = quic_protect_packet(initial_send_, true, 0, server_scid_, client_scid_, initial_send_pn_++,
                                             payload);
            } else if (space == quic_packet_space::handshake) {
                packet = quic_protect_packet(handshake_send_, true, 2, server_scid_, client_scid_, handshake_send_pn_++,
                                             payload);
            } else if (app_send_.valid) {
                packet = quic_protect_packet(app_send_, false, 0, server_scid_, {}, app_send_pn_++, payload, false, {});
            }
            if (!packet.empty()) {
                send_to_server(packet);
            }
        }

        bool pump_once() {
            byte_t buffer[65536] = {};
            try {
                auto received =
                        socket_.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
                if (received.first <= 0) {
                    return false;
                }
                const byte_vector packet(buffer, buffer + received.first);
                process_packet(packet);
                return true;
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                return false;
            }
        }

        void process_packet(const byte_vector& packet) {
            if (packet.empty()) {
                return;
            }
            if ((packet[0] & 0x80) != 0) {
                const uint8_t long_type = static_cast<uint8_t>((packet[0] >> 4) & 0x03);
                if (long_type == 0) {
                    process_space(packet, quic_packet_space::initial, initial_receive_);
                } else if (long_type == 2 && handshake_receive_.valid) {
                    process_space(packet, quic_packet_space::handshake, handshake_receive_);
                } else if (long_type == 1 && app_receive_.valid) {
                    process_space(packet, quic_packet_space::application, app_receive_);
                }
            } else if (app_receive_.valid) {
                process_space(packet, quic_packet_space::application, app_receive_);
            }
        }

        void process_space(const byte_vector& packet, const quic_packet_space space, const quic_packet_keys& keys) {
            bool long_header = false;
            uint8_t long_type = 0;
            byte_vector destination;
            byte_vector source;
            uint64_t packet_number = 0;
            byte_vector payload;
            const size_t short_cid_length = server_scid_.empty() ? 8 : server_scid_.size();
            if (!quic_unprotect_packet(keys, const_byte_view(packet.data(), packet.size()), long_header, long_type,
                                       destination, source, packet_number, payload, none, nullptr, short_cid_length)) {
                return;
            }
            if (long_header && !source.empty()) {
                server_scid_ = source;
            }
            vector<quic_frame> frames;
            try {
                frames = quic_decode_frames(const_byte_view(payload.data(), payload.size()));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                return;
            }
            for (const quic_frame& frame: frames) {
                if (frame.type == quic_frame_type::connection_close_transport ||
                    frame.type == quic_frame_type::connection_close_application) {
                    closed_ = true;
                    close_error_ = frame.error_code;
                } else if (frame.type == quic_frame_type::handshake_done) {
                    handshake_done_ = true;
                } else if (frame.type == quic_frame_type::crypto) {
                    if (space == quic_packet_space::initial) {
                        static_cast<void>(crypto_initial_.add(frame.offset.bytes(), frame.data));
                    } else if (space == quic_packet_space::handshake) {
                        static_cast<void>(crypto_handshake_.add(frame.offset.bytes(), frame.data));
                    }
                }
            }
            if (frames_require_ack(frames)) {
                send_ack(space, packet_number);
            }
            if (space == quic_packet_space::initial && use_tls_ && !hello_complete_ &&
                !crypto_initial_.contiguous().empty()) {
                const byte_vector& hello = crypto_initial_.contiguous();
                if (tls_client_->accept_server_hello(
                            string_view(reinterpret_cast<const char*>(hello.data()), hello.size()))) {
                    hello_complete_ = true;
                    handshake_send_ = tls_client_->client_handshake_keys();
                    handshake_receive_ = tls_client_->server_handshake_keys();
                }
            }
            if (space == quic_packet_space::handshake && use_tls_ && hello_complete_ && !finished_sent_ &&
                !crypto_handshake_.contiguous().empty()) {
                const byte_vector& flight = crypto_handshake_.contiguous();
                byte_vector client_finished;
                if (tls_client_->accept_server_flight(
                            string_view(reinterpret_cast<const char*>(flight.data()), flight.size()),
                            client_finished)) {
                    handshake_send_ = tls_client_->client_handshake_keys();
                    handshake_receive_ = tls_client_->server_handshake_keys();
                    app_send_ = tls_client_->client_application_keys();
                    app_receive_ = tls_client_->server_application_keys();
                    if (options_.corrupt_finished && !client_finished.empty()) {
                        client_finished.back() ^= 0x01;
                    }
                    if (options_.truncate_finished && client_finished.size() > 3) {
                        client_finished.resize(3);
                    }
                    send_crypto_payload(quic_packet_space::handshake, client_finished);
                    finished_sent_ = true;
                }
            }
        }

        options options_;
        udp_socket socket_;
        ports port_;
        ip_address server_;
        unique_ptr<quic_tls13_client> tls_client_;
        byte_vector hello_;
        bool use_tls_ = true;
        byte_vector client_dcid_;
        byte_vector client_scid_;
        byte_vector server_scid_;
        quic_packet_keys initial_send_;
        quic_packet_keys initial_receive_;
        quic_packet_keys handshake_send_;
        quic_packet_keys handshake_receive_;
        quic_packet_keys app_send_;
        quic_packet_keys app_receive_;
        uint64_t initial_send_pn_ = 0;
        uint64_t handshake_send_pn_ = 0;
        uint64_t app_send_pn_ = 0;
        bool hello_complete_ = false;
        bool finished_sent_ = false;
        bool handshake_done_ = false;
        bool closed_ = false;
        uint64_t close_error_ = 0;
        neforce::http::inner::quic_crypto_reassembly crypto_initial_;
        neforce::http::inner::quic_crypto_reassembly crypto_handshake_;
    };

    byte_vector make_client_hello_with_empty_transport_parameters() {
        quic_tls13_config config;
        config.verify_peer = false;
        config.transport_parameters = byte_vector{0x04, 0x01, 0x01};
        quic_tls13_client client(config);
        byte_vector hello = client.make_client_hello();
        const size_t session_length_offset = 4 + 2 + 32;
        size_t offset = session_length_offset + 1 + hello[session_length_offset];
        const size_t cipher_length = (static_cast<size_t>(hello[offset]) << 8) | hello[offset + 1];
        offset += 2 + cipher_length;
        offset += 1 + hello[offset];
        const size_t extensions_length_offset = offset;
        const size_t extensions_offset = offset + 2;
        const size_t extensions_length =
                (static_cast<size_t>(hello[extensions_length_offset]) << 8) | hello[extensions_length_offset + 1];
        size_t cursor = extensions_offset;
        while (cursor + 4 <= extensions_offset + extensions_length) {
            const uint16_t type = static_cast<uint16_t>((hello[cursor] << 8) | hello[cursor + 1]);
            const size_t length = (static_cast<size_t>(hello[cursor + 2]) << 8) | hello[cursor + 3];
            if (type == 0x0039) {
                hello.resize(cursor + 4);
                hello[cursor + 2] = 0;
                hello[cursor + 3] = 0;
                const size_t new_length = hello.size() - extensions_offset;
                hello[extensions_length_offset] = static_cast<byte_t>(new_length >> 8);
                hello[extensions_length_offset + 1] = static_cast<byte_t>(new_length & 0xffU);
                const size_t body_length = hello.size() - 4;
                hello[1] = static_cast<byte_t>((body_length >> 16) & 0xffU);
                hello[2] = static_cast<byte_t>((body_length >> 8) & 0xffU);
                hello[3] = static_cast<byte_t>(body_length & 0xffU);
                return hello;
            }
            cursor += 4 + length;
        }
        return {};
    }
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

    EXPECT_FALSE(client_transport->migrate(ports{}));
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
    const byte_vector prefix(static_cast<size_t>(quic_crypto_max_reassembly.bytes() - 2), 0x5a);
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
    const milliseconds connect_timeout =
            neforce::test::running_on_valgrind() ? milliseconds(60000) : milliseconds(16000);
    const milliseconds retry_accept_timeout =
            neforce::test::running_on_valgrind() ? milliseconds(60000) : milliseconds(14000);
    thread connecting([&] { client = quic_udp_client::connect("127.0.0.1", proxy.port(), false, connect_timeout); });
    atomic<bool> done{false};
    server_thread_guard guard{done, connecting};
    const auto expired = server.accept(milliseconds(900));
    EXPECT_EQ(expired, nullptr);
    EXPECT_TRUE(proxy.saw_server_packet());

    proxy.drop_server_packets(false);
    const auto accepted = server.accept(retry_accept_timeout);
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
    const auto deadline = steady_clock::now() + neforce::test::slow_timeout(milliseconds(3000));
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

TEST(QuicUdpTransportLifecycleTest, DisconnectedTransportRejectsOperations) {
    quic_udp_transport transport;
    EXPECT_FALSE(transport.connected());
    EXPECT_EQ(transport.open_bidirectional(), numeric_traits<uint64_t>::max());
    EXPECT_EQ(transport.open_unidirectional(), numeric_traits<uint64_t>::max());
    EXPECT_EQ(transport.send_stream(0, false, nullptr, 0, false), http3_send_result::failed);
    EXPECT_FALSE(transport.request_key_update());
    EXPECT_FALSE(transport.drain(milliseconds{10}));
    EXPECT_FALSE(transport.migrate(ports{}));
    transport.set_manual_receive_credit(true);
    transport.consume_stream_data(0, 1);
    transport.cancel_stream(0, http3_error::no_error);
    transport.set_stream_error_handler({});
    transport.set_receive_handler({});
    EXPECT_EQ(transport.smoothed_rtt(), milliseconds{0});
    EXPECT_GT(transport.cwnd(), 0u);
    EXPECT_EQ(transport.bytes_in_flight(), 0u);
    EXPECT_EQ(transport.lost_packets(), 0u);
    EXPECT_EQ(transport.acked_packets(), 0u);
    EXPECT_EQ(transport.retransmitted_packets(), 0u);
}

TEST(QuicUdpHandshakeTest, RejectsHalfConfiguredClientCertificateAndServerTrustRequirement) {
    EXPECT_EQ(quic_udp_client::connect("127.0.0.1", ports(1), false, milliseconds{10}, "certificate", ""), nullptr);
    EXPECT_EQ(quic_udp_client::connect("127.0.0.1", ports(1), false, milliseconds{10}, "", "private-key"), nullptr);
    EXPECT_THROW(static_cast<void>(quic_udp_server(ports{}, string(), string(), true, {})), value_exception);
}

TEST(QuicUdpHandshakeTest, AcceptReturnsNullWhenNoClientArrives) {
    quic_udp_server server(ports{}, string(), string());
    EXPECT_EQ(server.accept(milliseconds{50}), nullptr);
}

TEST(RawQuicPeerTest, HandshakeWithInjectedRawServer) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server::options options;
    options.certificate_pem = read_text_file(cert);
    options.private_key_pem = read_text_file(key);
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    EXPECT_TRUE(server.established());
    EXPECT_TRUE(client->connected());
}

TEST(RawQuicPeerTest, HandshakeWithInjectedRawClient) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, read_text_file(cert), read_text_file(key));
    shared_ptr<quic_udp_transport> accepted;
    scope_thread accept_thread([&] { accepted = server.accept(milliseconds(5000)); });
    raw_quic_client client(raw_quic_client::options{});
    const bool done = client.perform(server.port(), milliseconds(5000));
    accept_thread.join();
    EXPECT_TRUE(done);
    ASSERT_NE(accepted, nullptr);
    EXPECT_TRUE(accepted->connected());
}

TEST(QuicUdpRawServerTest, RetryHandshakeUpdatesConnectionIdAndCompletes) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.retry = raw_quic_server::retry_mode::valid;
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    EXPECT_TRUE(client->connected());
    EXPECT_TRUE(server.established());
}

TEST(QuicUdpRawServerTest, InvalidRetryVariantsAreRejected) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const raw_quic_server::retry_mode modes[] = {
            raw_quic_server::retry_mode::corrupt_tag, raw_quic_server::retry_mode::bad_version,
            raw_quic_server::retry_mode::wrong_dcid,  raw_quic_server::retry_mode::empty_token,
            raw_quic_server::retry_mode::empty_scid,  raw_quic_server::retry_mode::original_scid};
    for (const auto mode: modes) {
        auto options = server_options(cert, key);
        options.retry = mode;
        raw_quic_server server(move(options));
        const auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(100));
        EXPECT_EQ(client, nullptr);
    }
}

TEST(QuicUdpRawServerTest, IgnoresUndecryptableDatagramDuringHandshake) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.inject_early_garbage = true;
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    EXPECT_TRUE(client->connected());
    EXPECT_TRUE(server.established());
}

TEST(QuicUdpRawServerTest, StreamExchangeSettlesAndPreservesFin) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    ASSERT_TRUE(wait_condition([&] { return client->bytes_in_flight() == 0 && client->acked_packets() > 0; }));
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    const byte_vector body{'h', 'e', 'l', 'l', 'o'};
    EXPECT_EQ(client->send_stream(stream_id, false, body.data(), body.size(), true), http3_send_result::accepted);
    EXPECT_TRUE(client->drain(milliseconds(2000)));
    bool saw_body = false;
    for (const raw_peer_packet& packet: server.received_frames()) {
        for (const quic_frame& frame: packet.frames) {
            if (frame.type == quic_frame_type::stream && frame.stream_id == stream_id && frame.data == body &&
                frame.fin) {
                saw_body = true;
            }
        }
    }
    EXPECT_TRUE(saw_body);
    const uint64_t empty_stream = client->open_bidirectional();
    ASSERT_NE(empty_stream, numeric_traits<uint64_t>::max());
    EXPECT_EQ(client->send_stream(empty_stream, false, nullptr, 0, true), http3_send_result::accepted);
    EXPECT_TRUE(client->drain(milliseconds(2000)));
    bool saw_empty_fin = false;
    for (const raw_peer_packet& packet: server.received_frames()) {
        for (const quic_frame& frame: packet.frames) {
            if (frame.type == quic_frame_type::stream && frame.stream_id == empty_stream && frame.data.empty() &&
                frame.fin) {
                saw_empty_fin = true;
            }
        }
    }
    EXPECT_TRUE(saw_empty_fin);
}

TEST(QuicUdpRawServerTest, RejectsInvalidStreamWritesAndRemoteUnidirectional) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    const uint64_t bidi = client->open_bidirectional();
    const uint64_t uni = client->open_unidirectional();
    ASSERT_NE(bidi, numeric_traits<uint64_t>::max());
    ASSERT_NE(uni, numeric_traits<uint64_t>::max());
    const byte_t value = 0x42;
    EXPECT_EQ(client->send_stream(1000000, false, &value, 1, false), http3_send_result::failed);
    EXPECT_EQ(client->send_stream(bidi, true, &value, 1, false), http3_send_result::failed);
    EXPECT_EQ(client->send_stream(uni, false, &value, 1, false), http3_send_result::failed);
    EXPECT_EQ(client->send_stream(bidi, false, nullptr, 1, false), http3_send_result::failed);
    EXPECT_EQ(client->send_stream(bidi, false, nullptr, 0, false), http3_send_result::accepted);
    EXPECT_EQ(client->send_stream(bidi, false, &value, 16 * 1024 * 1024 + 1, false), http3_send_result::failed);
    atomic<size_t> remote_bytes{0};
    client->set_receive_handler([&](uint64_t id, bool, const byte_t*, size_t size, bool) {
        if (id == 3) {
            remote_bytes.fetch_add(size);
        }
    });
    server.send_frames({stream_frame(3, 0, byte_vector{'z'})});
    ASSERT_TRUE(wait_condition([&] { return remote_bytes.load() > 0; }));
    EXPECT_EQ(client->send_stream(3, true, &value, 1, false), http3_send_result::failed);
    EXPECT_EQ(client->send_stream(3, false, &value, 1, false), http3_send_result::failed);
    EXPECT_EQ(client->send_stream(bidi, false, &value, 1, true), http3_send_result::accepted);
    EXPECT_EQ(client->send_stream(bidi, false, &value, 1, false), http3_send_result::failed);
    EXPECT_TRUE(client->drain(milliseconds(2000)));
    client->set_receive_handler({});
}

TEST(QuicUdpRawServerTest, StreamFrameViolationsAbortConnection) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    vector<byte_vector> payloads;
    payloads.push_back(encode_frames({stream_frame(0, 0, byte_vector{'x'})}));
    payloads.push_back(encode_frames({stream_frame(4 * 4096 + 1, 0, byte_vector{'x'})}));
    payloads.push_back(encode_frames({stream_frame(1, 256 * 1024, byte_vector{'x'})}));
    payloads.push_back(
            encode_frames({stream_frame(1, 0, byte_vector{'a'}, true), stream_frame(1, 0, byte_vector{'a', 'b'})}));
    payloads.push_back(
            encode_frames({stream_frame(1, 250000, byte_vector{'x'}), stream_frame(5, 250000, byte_vector{'x'}),
                           stream_frame(9, 250000, byte_vector{'x'}), stream_frame(13, 250000, byte_vector{'x'}),
                           stream_frame(17, 250000, byte_vector{'x'})}));
    for (size_t index = 0; index < payloads.size(); ++index) {
        SCOPED_TRACE(index);
        raw_quic_server server(server_options(cert, key));
        auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
        ASSERT_NE(client, nullptr);
        server.send_payload(payloads[index]);
        EXPECT_TRUE(wait_condition([&] { return !client->connected(); }, milliseconds(2000)));
        EXPECT_TRUE(wait_condition(
                [&] { return received_frame_count(server, quic_frame_type::connection_close_transport) > 0; },
                milliseconds(1000)));
    }
}

TEST(QuicUdpRawServerTest, ControlFrameViolationsAbortConnection) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    vector<byte_vector> payloads;
    payloads.push_back(encode_frames({reset_frame(0, 0, 0)}));
    payloads.push_back(encode_frames({reset_frame(1, 0, 256 * 1024 + 1)}));
    payloads.push_back(encode_frames({stream_frame(1, quic_varint_max, byte_vector{'x'})}));
    {
        quic_frame frame;
        frame.type = quic_frame_type::stop_sending;
        frame.stream_id = 99;
        frame.application_error_code = 1;
        payloads.push_back(encode_frames({frame}));
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::max_stream_data;
        frame.stream_id = 99;
        frame.maximum_stream_data = 100;
        payloads.push_back(encode_frames({frame}));
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::max_stream_data;
        frame.stream_id = 3;
        frame.maximum_stream_data = 100;
        payloads.push_back(encode_frames({stream_frame(3, 0, byte_vector{'u'}), frame}));
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::stop_sending;
        frame.stream_id = 3;
        frame.application_error_code = 1;
        payloads.push_back(encode_frames({stream_frame(3, 0, byte_vector{'u'}), frame}));
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::max_streams_bidi;
        frame.maximum_streams = (uint64_t{1} << 60) + 1;
        payloads.push_back(encode_frames({frame}));
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::streams_blocked_bidi;
        frame.streams_limit = (uint64_t{1} << 60) + 1;
        payloads.push_back(encode_frames({frame}));
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::crypto;
        frame.data = byte_vector{24};
        payloads.push_back(encode_frames({frame}));
    }
    payloads.push_back(byte_vector{0x20});
    payloads.push_back(byte_vector{0x0f});
    for (const byte_vector& payload: payloads) {
        raw_quic_server server(server_options(cert, key));
        auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
        ASSERT_NE(client, nullptr);
        server.send_payload(payload);
        EXPECT_TRUE(wait_condition([&] { return !client->connected(); }, milliseconds(2000)));
    }
    {
        raw_quic_server server(server_options(cert, key));
        auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
        ASSERT_NE(client, nullptr);
        server.send_handshake_frames({stream_frame(0, 0, byte_vector{'x'})});
        EXPECT_TRUE(wait_condition([&] { return !client->connected(); }, milliseconds(2000)));
    }
}

TEST(QuicUdpRawServerTest, IgnoresNonAbortingControlFramesAndAnswersPathChallenge) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    const uint64_t bidi = client->open_bidirectional();
    ASSERT_NE(bidi, numeric_traits<uint64_t>::max());
    const byte_vector challenge{'c', 'h', 'a', 'l', 'e', 'n', 'g', 'e'};
    vector<quic_frame> frames;
    frames.push_back(ping_frame());
    {
        quic_frame frame;
        frame.type = quic_frame_type::ack_ecn;
        frame.largest_acknowledged = 0;
        frame.ack_ranges = {quic_ack_range{0, 0}};
        frame.ect0 = 1;
        frame.ect1 = 2;
        frame.ce = 3;
        frames.push_back(frame);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::new_token;
        frame.data = byte_vector{'t', 'o', 'k'};
        frames.push_back(frame);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::path_challenge;
        frame.data = challenge;
        frames.push_back(frame);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::retire_connection_id;
        frame.sequence_number = 0;
        frames.push_back(frame);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::streams_blocked_bidi;
        frame.streams_limit = 10;
        frames.push_back(frame);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::streams_blocked_uni;
        frame.streams_limit = 10;
        frames.push_back(frame);
    }
    for (const uint64_t maximum: {uint64_t{2} << 20, uint64_t{1024}}) {
        quic_frame frame;
        frame.type = quic_frame_type::max_data;
        frame.maximum_data = maximum;
        frames.push_back(frame);
    }
    for (const uint64_t maximum: {uint64_t{100}, uint64_t{512} << 10}) {
        quic_frame frame;
        frame.type = quic_frame_type::max_stream_data;
        frame.stream_id = bidi;
        frame.maximum_stream_data = maximum;
        frames.push_back(frame);
    }
    for (const uint64_t maximum: {uint64_t{1000}, uint64_t{5000}}) {
        quic_frame frame;
        frame.type = quic_frame_type::max_streams_bidi;
        frame.maximum_streams = maximum;
        frames.push_back(frame);
    }
    for (const uint64_t maximum: {uint64_t{5000}, uint64_t{1000}}) {
        quic_frame frame;
        frame.type = quic_frame_type::max_streams_uni;
        frame.maximum_streams = maximum;
        frames.push_back(frame);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::crypto;
        frame.data = byte_vector{0x00};
        frames.push_back(frame);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::crypto;
        frames.push_back(frame);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::padding;
        frame.padding_count = 3;
        frames.push_back(frame);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::datagram;
        frame.data = byte_vector{1, 2, 3};
        frames.push_back(frame);
    }
    server.send_frames(frames);
    EXPECT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::path_response) > 0; },
                               milliseconds(2000)));
    bool echoed = false;
    for (const raw_peer_packet& packet: server.received_frames()) {
        for (const quic_frame& frame: packet.frames) {
            if (frame.type == quic_frame_type::path_response && frame.data == challenge) {
                echoed = true;
            }
        }
    }
    EXPECT_TRUE(echoed);
    EXPECT_TRUE(client->connected());
    quic_frame handshake_crypto;
    handshake_crypto.type = quic_frame_type::crypto;
    handshake_crypto.data = byte_vector{0x00};
    server.send_handshake_frames({handshake_crypto});
    this_thread::sleep_for(milliseconds(20));
    EXPECT_TRUE(client->connected());
    const size_t acks_before_remote = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({stream_frame(1, 0, byte_vector{'i'})});
    ASSERT_TRUE(
            wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before_remote; }));
    const byte_t value = 0x61;
    EXPECT_EQ(client->send_stream(1, false, &value, 1, true), http3_send_result::accepted);
    EXPECT_EQ(client->send_stream(bidi, false, &value, 1, true), http3_send_result::accepted);
    const uint64_t uni = client->open_unidirectional();
    ASSERT_NE(uni, numeric_traits<uint64_t>::max());
    EXPECT_EQ(client->send_stream(uni, true, &value, 1, true), http3_send_result::accepted);
    EXPECT_TRUE(client->drain(milliseconds(2000)));
    quic_frame retire;
    retire.type = quic_frame_type::retire_connection_id;
    retire.sequence_number = 1;
    server.send_frames({retire});
    EXPECT_TRUE(wait_condition([&] { return !client->connected(); }, milliseconds(1000)));
}

TEST(QuicUdpRawServerTest, AckProcessingCoversDelaysRangesAndMismatchAbort) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    server.set_auto_ack(false);
    const uint64_t first_stream = client->open_bidirectional();
    const uint64_t second_stream = client->open_bidirectional();
    ASSERT_NE(first_stream, numeric_traits<uint64_t>::max());
    ASSERT_NE(second_stream, numeric_traits<uint64_t>::max());
    const byte_t value = 0x61;
    ASSERT_EQ(client->send_stream(first_stream, false, &value, 1, false), http3_send_result::accepted);
    uint64_t first_packet = 0;
    ASSERT_TRUE(wait_condition([&] {
        for (const raw_peer_packet& packet: server.received_frames()) {
            for (const quic_frame& frame: packet.frames) {
                if (frame.type == quic_frame_type::stream && frame.stream_id == first_stream) {
                    first_packet = packet.packet_number;
                    return true;
                }
            }
        }
        return false;
    }));
    const size_t acks_before = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({ping_frame()});
    uint64_t second_packet = 0;
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before; }));
    ASSERT_EQ(client->send_stream(second_stream, false, &value, 1, false), http3_send_result::accepted);
    ASSERT_TRUE(wait_condition([&] {
        for (const raw_peer_packet& packet: server.received_frames()) {
            for (const quic_frame& frame: packet.frames) {
                if (frame.type == quic_frame_type::stream && frame.stream_id == second_stream) {
                    second_packet = packet.packet_number;
                    return true;
                }
            }
        }
        return false;
    }));
    ASSERT_GE(second_packet, first_packet + 2);
    const uint64_t acked_before = client->acked_packets();
    quic_frame ack;
    ack.type = quic_frame_type::ack;
    ack.largest_acknowledged = second_packet;
    ack.ack_ranges = {quic_ack_range{second_packet, second_packet}, quic_ack_range{first_packet, first_packet}};
    server.send_frames({ack});
    EXPECT_TRUE(wait_condition([&] { return client->acked_packets() >= acked_before + 2; }));
    const auto drain_deadline = steady_clock::now() + milliseconds(2000);
    while (steady_clock::now() < drain_deadline && client->bytes_in_flight() != 0) {
        uint64_t largest = 0;
        bool any = false;
        for (const raw_peer_packet& packet: server.received_frames()) {
            if (packet.space == quic_packet_space::application) {
                largest = any ? max(largest, packet.packet_number) : packet.packet_number;
                any = true;
            }
        }
        if (!any) {
            this_thread::sleep_for_ms(1);
            continue;
        }
        quic_frame drain_ack;
        drain_ack.type = quic_frame_type::ack;
        drain_ack.largest_acknowledged = largest;
        drain_ack.ack_ranges = {quic_ack_range{0, largest}};
        server.send_frames({drain_ack});
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(client->bytes_in_flight(), 0u);
    ack.ack_delay = 1;
    ack.largest_acknowledged = first_packet;
    ack.ack_ranges = {quic_ack_range{first_packet, first_packet}};
    server.send_frames({ack});
    ack.ack_delay = quic_varint_max;
    ack.largest_acknowledged = second_packet;
    ack.ack_ranges = {quic_ack_range{second_packet, second_packet}};
    server.send_frames({ack});
    const auto still_connected = client->connected();
    ack.ack_delay = 0;
    ack.largest_acknowledged = second_packet + 100000;
    ack.ack_ranges = {quic_ack_range{second_packet + 100000, second_packet + 100000}};
    server.send_frames({ack});
    EXPECT_TRUE(wait_condition([&] { return !client->connected(); }, milliseconds(2000)));
    EXPECT_TRUE(still_connected);
    EXPECT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::connection_close_transport) > 0; },
            milliseconds(1000)));
}

TEST(QuicUdpRawServerTest, KeyUpdateRequiresAckAndPeerPhase) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    EXPECT_FALSE(client->request_key_update());
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    const byte_t value = 0x51;
    ASSERT_EQ(client->send_stream(stream_id, false, &value, 1, true), http3_send_result::accepted);
    ASSERT_TRUE(client->drain(milliseconds(2000)));
    EXPECT_TRUE(client->request_key_update());
    EXPECT_FALSE(client->request_key_update());
    ASSERT_TRUE(wait_condition([&] { return client->bytes_in_flight() == 0; }));
    const size_t acks_before_server_phase = received_frame_count(server, quic_frame_type::ack);
    server.send_payload_in_next_phase(encode_frames({ping_frame()}));
    ASSERT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::ack) > acks_before_server_phase; }));
    EXPECT_TRUE(client->request_key_update());
    EXPECT_FALSE(client->request_key_update());
    EXPECT_TRUE(client->connected());
}

TEST(QuicUdpRawServerTest, ServerKeyUpdatePhasesExerciseReceiveWindow) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    server.clear_received();
    server.send_payload_in_next_phase(encode_frames({ping_frame()}));
    const uint64_t new_phase_packet = server.first_send_phase_packet();
    ASSERT_TRUE(wait_condition([&] {
        for (const raw_peer_packet& packet: server.received_frames()) {
            for (const quic_frame& frame: packet.frames) {
                if (frame.type == quic_frame_type::ack && frame.largest_acknowledged >= new_phase_packet) {
                    return true;
                }
            }
        }
        return false;
    }));
    const size_t acks_before = received_frame_count(server, quic_frame_type::ack);
    server.send_payload_in_previous_phase(encode_frames({ping_frame()}));
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before; }));
    auto previous = server.previous_application_send_keys();
    const auto stale = quic_protect_packet(previous, false, 0, server.client_connection_id(), {},
                                           server.first_send_phase_packet(), encode_frames({ping_frame()}), false, {});
    server.send_datagram(stale);
    this_thread::sleep_for(milliseconds(20));
    EXPECT_TRUE(client->connected());
    const size_t acks_after_stale = received_frame_count(server, quic_frame_type::ack);
    const auto current = server.application_send_keys();
    const auto live =
            quic_protect_packet(current, false, 0, server.client_connection_id(), {},
                                server.allocate_application_packet_number(), encode_frames({ping_frame()}), true, {});
    server.send_datagram(live);
    EXPECT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_after_stale; },
                               milliseconds(2000)));
}

TEST(QuicUdpRawServerTest, DrainTimesOutUntilAcknowledgedThenCloses) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    EXPECT_TRUE(client->drain(milliseconds(100)));
    server.set_auto_ack(false);
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    const byte_t value = 0x52;
    ASSERT_EQ(client->send_stream(stream_id, false, &value, 1, false), http3_send_result::accepted);
    EXPECT_FALSE(client->drain(milliseconds(20)));
    uint64_t packet_number = 0;
    ASSERT_TRUE(wait_condition([&] {
        for (const raw_peer_packet& packet: server.received_frames()) {
            for (const quic_frame& frame: packet.frames) {
                if (frame.type == quic_frame_type::stream && frame.stream_id == stream_id) {
                    packet_number = packet.packet_number;
                    return true;
                }
            }
        }
        return false;
    }));
    (void) packet_number;
    const auto ack_deadline = steady_clock::now() + milliseconds(2000);
    while (steady_clock::now() < ack_deadline && client->bytes_in_flight() != 0) {
        uint64_t largest = 0;
        bool any = false;
        for (const raw_peer_packet& packet: server.received_frames()) {
            if (packet.space == quic_packet_space::application) {
                largest = any ? max(largest, packet.packet_number) : packet.packet_number;
                any = true;
            }
        }
        if (!any) {
            this_thread::sleep_for_ms(1);
            continue;
        }
        quic_frame ack;
        ack.type = quic_frame_type::ack;
        ack.largest_acknowledged = largest;
        ack.ack_ranges = {quic_ack_range{0, largest}};
        server.send_frames({ack});
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(client->bytes_in_flight(), 0u);
    EXPECT_TRUE(client->drain(milliseconds(2000)));
    server.clear_received();
    client->close_connection(http3_error::no_error);
    EXPECT_FALSE(client->connected());
    EXPECT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::connection_close_application) > 0; },
            milliseconds(1000)));
    client->close_connection(http3_error::no_error);
    EXPECT_FALSE(client->connected());
    EXPECT_FALSE(client->drain(milliseconds(10)));
    EXPECT_FALSE(client->request_key_update());
    EXPECT_EQ(client->open_bidirectional(), numeric_traits<uint64_t>::max());
    EXPECT_EQ(client->send_stream(stream_id, false, &value, 1, false), http3_send_result::failed);
    client->cancel_stream(stream_id, http3_error::no_error);
    client->consume_stream_data(stream_id, 1);
}

TEST(QuicUdpRawServerTest, ClosingConnectionRetransmitsCloseAndStops) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    const byte_t value = 0x53;
    ASSERT_EQ(client->send_stream(stream_id, false, &value, 1, true), http3_send_result::accepted);
    ASSERT_TRUE(client->drain(milliseconds(2000)));
    server.clear_received();
    client->close_connection(http3_error::no_error);
    ASSERT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::connection_close_application) > 0; },
            milliseconds(1000)));
    const auto deadline = steady_clock::now() + milliseconds(3000);
    while (steady_clock::now() < deadline &&
           received_frame_count(server, quic_frame_type::connection_close_application) < 2) {
        server.send_payload(encode_frames({ping_frame()}));
        this_thread::sleep_for(milliseconds(5));
    }
    EXPECT_GE(received_frame_count(server, quic_frame_type::connection_close_application), 2u);
}

TEST(QuicUdpRawServerTest, PeerCloseEntersDrainingAndIgnoresLaterPackets) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    quic_frame close;
    close.type = quic_frame_type::connection_close_application;
    close.error_code = 0x10;
    server.send_frames({close});
    EXPECT_TRUE(wait_condition([&] { return !client->connected(); }, milliseconds(1000)));
    server.send_frames({ping_frame()});
    this_thread::sleep_for(milliseconds(20));
    EXPECT_FALSE(client->connected());
    EXPECT_FALSE(client->drain(milliseconds(10)));
}

TEST(QuicUdpRawServerTest, CoalescedAndSpecialPacketsAreHandled) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    const auto ping_payload = encode_frames({ping_frame()});
    const size_t acks_before = received_frame_count(server, quic_frame_type::ack);
    server.send_datagram(server.build_application_packet(ping_payload, false, true));
    this_thread::sleep_for(milliseconds(20));
    EXPECT_TRUE(client->connected());
    server.send_datagram(server.build_application_packet(ping_payload, false, false, true, 1));
    EXPECT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before; },
                               milliseconds(2000)));
    server.send_datagram(byte_vector{0xf0});
    const size_t acks_before_coalesced = received_frame_count(server, quic_frame_type::ack);
    vector<byte_t> coalesced;
    const auto first = server.build_application_packet(ping_payload, false, false, true, 1);
    const auto second = server.build_application_packet(ping_payload);
    coalesced.insert(coalesced.end(), first.begin(), first.end());
    coalesced.insert(coalesced.end(), second.begin(), second.end());
    server.send_datagram(coalesced);
    EXPECT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::ack) >= acks_before_coalesced + 2; },
            milliseconds(2000)));
    server.clear_received();
    server.send_datagram(server.build_application_packet(ping_payload, true));
    EXPECT_TRUE(wait_condition([&] { return !client->connected(); }, milliseconds(2000)));
    EXPECT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::connection_close_transport) > 0; },
            milliseconds(1000)));
}

TEST(QuicUdpRawServerTest, ReceiveHandlersDeliverPendingFramesAndSwallowThrows) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    const size_t acks_before_pending = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({stream_frame(1, 0, byte_vector{'p', 'e', 'n', 'd'})});
    ASSERT_TRUE(
            wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before_pending; }));
    byte_vector delivered;
    atomic<bool> pending_delivered{false};
    client->set_receive_handler([&](uint64_t id, bool, const byte_t* data, size_t size, bool) {
        if (id == 1) {
            delivered.assign(data, data + size);
            pending_delivered.store(true);
        }
    });
    ASSERT_TRUE(wait_condition([&] { return pending_delivered.load(); }, milliseconds(2000)));
    EXPECT_EQ(delivered, byte_vector({'p', 'e', 'n', 'd'}));
    client->set_receive_handler({});
    const size_t acks_before_dropped = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({stream_frame(5, 0, byte_vector{'d', 'r', 'o', 'p'})});
    ASSERT_TRUE(
            wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before_dropped; }));
    const size_t acks_after_dropped = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({ping_frame()});
    ASSERT_TRUE(
            wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_after_dropped; }));
    atomic<size_t> delivered_after_drop{0};
    client->set_receive_handler([&](uint64_t, bool, const byte_t*, size_t, bool) { ++delivered_after_drop; });
    EXPECT_EQ(delivered_after_drop.load(), 0u);
    atomic<size_t> throwing_calls{0};
    client->set_receive_handler([&](uint64_t, bool, const byte_t*, size_t, bool) {
        throwing_calls.fetch_add(1);
        NEFORCE_THROW_EXCEPTION(value_exception("handler failure"));
    });
    server.send_frames({stream_frame(9, 0, byte_vector{'b', 'o', 'o', 'm'})});
    ASSERT_TRUE(wait_condition([&] { return throwing_calls.load() > 0; }));
    byte_vector after_throw;
    atomic<bool> after_throw_received{false};
    client->set_receive_handler([&](uint64_t id, bool, const byte_t* data, size_t size, bool) {
        if (id == 9) {
            after_throw.assign(data, data + size);
            after_throw_received.store(true);
        }
    });
    server.send_frames({stream_frame(9, 4, byte_vector{'a', 'f', 't', 'e', 'r'})});
    ASSERT_TRUE(wait_condition([&] { return after_throw_received.load(); }, milliseconds(2000)));
    EXPECT_EQ(after_throw, byte_vector({'a', 'f', 't', 'e', 'r'}));
    const size_t acks_before_reset = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({reset_frame(13, 0x11, 0)});
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before_reset; }));
    const size_t acks_before_discard = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({stream_frame(13, 0, byte_vector{})});
    ASSERT_TRUE(
            wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before_discard; }));
    EXPECT_TRUE(client->connected());
    atomic<uint64_t> reported_id{0};
    atomic<uint64_t> reported_error{0};
    client->set_stream_error_handler([&](uint64_t id, uint64_t error) {
        reported_id.store(id);
        reported_error.store(error);
    });
    server.send_frames({reset_frame(17, 0x33, 5)});
    ASSERT_TRUE(wait_condition([&] { return reported_id.load() != 0; }));
    EXPECT_EQ(reported_id.load(), 17u);
    EXPECT_EQ(reported_error.load(), 0x33u);
    const size_t acks_before_ended = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({stream_frame(21, 0, byte_vector{'f'}, true)});
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before_ended; }));
    const size_t acks_before_ended_reset = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({reset_frame(21, 0, 1)});
    ASSERT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::ack) > acks_before_ended_reset; }));
    this_thread::sleep_for(milliseconds(20));
    EXPECT_EQ(reported_id.load(), 17u);
    EXPECT_TRUE(client->connected());
}

TEST(QuicUdpRawServerTest, ManualReceiveCreditConsumesAndGrantsFrames) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    client->set_manual_receive_credit(true);
    atomic<size_t> delivered{0};
    atomic<bool> fin{false};
    client->set_receive_handler([&](uint64_t id, bool, const byte_t*, size_t size, bool finished) {
        if (id == 0) {
            delivered.fetch_add(size);
            if (finished) {
                fin = true;
            }
        }
    });
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_EQ(stream_id, 0u);
    server.clear_received();
    const byte_vector chunk(1024, 0x61);
    for (size_t offset = 0; offset < 32768; offset += chunk.size()) {
        server.send_frames({stream_frame(stream_id, offset, chunk)});
    }
    ASSERT_TRUE(wait_condition([&] { return delivered.load() == 32768u; }));
    EXPECT_EQ(received_frame_count(server, quic_frame_type::max_data), 0u);
    EXPECT_EQ(received_frame_count(server, quic_frame_type::max_stream_data), 0u);
    client->set_manual_receive_credit(false);
    client->consume_stream_data(stream_id, 0);
    client->consume_stream_data(stream_id, 32769);
    client->consume_stream_data(999, 1);
    client->consume_stream_data(stream_id, 1000);
    ASSERT_TRUE(wait_condition([&] {
        return received_frame_count(server, quic_frame_type::max_data) > 0 &&
               received_frame_count(server, quic_frame_type::max_stream_data) > 0;
    }));
    uint64_t maximum_data = 0;
    uint64_t maximum_stream_data = 0;
    for (const raw_peer_packet& packet: server.received_frames()) {
        for (const quic_frame& frame: packet.frames) {
            if (frame.type == quic_frame_type::max_data) {
                maximum_data = frame.maximum_data;
            } else if (frame.type == quic_frame_type::max_stream_data && frame.stream_id == stream_id) {
                maximum_stream_data = frame.maximum_stream_data;
            }
        }
    }
    EXPECT_EQ(maximum_data, byte_size{1024 * 1024}.bytes() + 1000u);
    EXPECT_EQ(maximum_stream_data, byte_size{256 * 1024}.bytes() + 1000u);
    client->consume_stream_data(stream_id, 31768);
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::max_data) >= 2; }));
    maximum_data = 0;
    maximum_stream_data = 0;
    for (const raw_peer_packet& packet: server.received_frames()) {
        for (const quic_frame& frame: packet.frames) {
            if (frame.type == quic_frame_type::max_data) {
                maximum_data = frame.maximum_data;
            } else if (frame.type == quic_frame_type::max_stream_data && frame.stream_id == stream_id) {
                maximum_stream_data = frame.maximum_stream_data;
            }
        }
    }
    EXPECT_EQ(maximum_data, byte_size{1024 * 1024}.bytes() + 32768u);
    EXPECT_EQ(maximum_stream_data, byte_size{256 * 1024}.bytes() + 32768u);
    client->consume_stream_data(stream_id, 1);
    server.send_frames({stream_frame(stream_id, 32768, byte_vector(1000, 0x62), true)});
    ASSERT_TRUE(wait_condition([&] { return fin.load(); }));
    const size_t stream_credit_before = received_frame_count(server, quic_frame_type::max_stream_data);
    const size_t data_credit_before = received_frame_count(server, quic_frame_type::max_data);
    client->consume_stream_data(stream_id, 1000);
    ASSERT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::max_data) > data_credit_before; }));
    EXPECT_EQ(received_frame_count(server, quic_frame_type::max_stream_data), stream_credit_before);
    client->cancel_stream(stream_id, http3_error::no_error);
    const uint64_t second = client->open_bidirectional();
    ASSERT_NE(second, numeric_traits<uint64_t>::max());
    client->cancel_stream(second, http3_error::request_cancelled);
    EXPECT_TRUE(client->connected());
    client->set_receive_handler({});
}

TEST(QuicUdpRawServerTest, PendingStreamWritesBecomeWouldBlock) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.parameters.initial_max_data = byte_size{0};
    options.parameters.initial_max_stream_data_bidi_local = byte_size{0};
    options.parameters.initial_max_stream_data_bidi_remote = byte_size{0};
    options.parameters.initial_max_stream_data_uni = byte_size{0};
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    const byte_t value = 0x54;
    for (size_t index = 0; index < 4096; ++index) {
        ASSERT_EQ(client->send_stream(stream_id, false, &value, 1, false), http3_send_result::accepted);
    }
    EXPECT_EQ(client->send_stream(stream_id, false, &value, 1, false), http3_send_result::would_block);
    EXPECT_FALSE(client->drain(milliseconds(20)));
}

TEST(QuicUdpRawServerTest, PeerStreamCountLimitsAreEnforced) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.parameters.max_idle_timeout = milliseconds(0);
    options.parameters.initial_max_streams_bidi = byte_size{2};
    options.parameters.initial_max_streams_uni = byte_size{1};
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    EXPECT_NE(client->open_bidirectional(), numeric_traits<uint64_t>::max());
    EXPECT_NE(client->open_bidirectional(), numeric_traits<uint64_t>::max());
    EXPECT_EQ(client->open_bidirectional(), numeric_traits<uint64_t>::max());
    EXPECT_NE(client->open_unidirectional(), numeric_traits<uint64_t>::max());
    EXPECT_EQ(client->open_unidirectional(), numeric_traits<uint64_t>::max());
}

TEST(QuicUdpRawServerTest, PeerIdleTimeoutClosesTransport) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.parameters.max_idle_timeout = milliseconds(50);
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    EXPECT_TRUE(wait_condition([&] { return !client->connected(); }, milliseconds(3000)));
}

TEST(QuicUdpRawServerTest, StopSendingAndCancellationTearDownStreams) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.parameters.initial_max_data = byte_size{100};
    options.parameters.initial_max_stream_data_bidi_remote = byte_size{10};
    options.auto_ack = false;
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    atomic<size_t> error_count{0};
    atomic<uint64_t> last_stream{0};
    atomic<uint64_t> last_error{0};
    client->set_stream_error_handler([&](uint64_t id, uint64_t error) {
        last_stream.store(id);
        last_error.store(error);
        error_count.fetch_add(1);
    });
    client->set_receive_handler({});
    const uint64_t first = client->open_bidirectional();
    const uint64_t second = client->open_bidirectional();
    const uint64_t third = client->open_bidirectional();
    const uint64_t uni = client->open_unidirectional();
    const uint64_t uni_second = client->open_unidirectional();
    ASSERT_NE(first, numeric_traits<uint64_t>::max());
    ASSERT_NE(second, numeric_traits<uint64_t>::max());
    ASSERT_NE(third, numeric_traits<uint64_t>::max());
    ASSERT_NE(uni, numeric_traits<uint64_t>::max());
    ASSERT_NE(uni_second, numeric_traits<uint64_t>::max());
    const byte_vector body(100, 0x55);
    ASSERT_EQ(client->send_stream(first, false, body.data(), body.size(), false), http3_send_result::accepted);
    ASSERT_EQ(client->send_stream(third, false, body.data(), 1, true), http3_send_result::accepted);
    const auto stop = [](const uint64_t stream_id, const uint64_t error) {
        quic_frame frame;
        frame.type = quic_frame_type::stop_sending;
        frame.stream_id = stream_id;
        frame.application_error_code = error;
        return frame;
    };
    server.send_frames({stop(first, 0x77)});
    ASSERT_TRUE(wait_condition([&] { return error_count.load() > 0; }));
    EXPECT_EQ(last_stream.load(), first);
    EXPECT_EQ(last_error.load(), 0x77u);
    server.send_frames({stop(second, 0x78)});
    ASSERT_TRUE(wait_condition([&] { return error_count.load() > 1; }));
    EXPECT_EQ(last_stream.load(), second);
    server.send_frames({stop(uni, 0x79)});
    ASSERT_TRUE(wait_condition([&] { return error_count.load() > 2; }));
    EXPECT_EQ(last_stream.load(), uni);
    server.send_frames({stop(first, 0x7a)});
    this_thread::sleep_for(milliseconds(20));
    EXPECT_EQ(error_count.load(), 3u);
    const size_t acks_before_remote_bidi = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({stream_frame(1, 0, byte_vector{'b'})});
    ASSERT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::ack) > acks_before_remote_bidi; }));
    server.send_frames({stop(1, 0x7b)});
    ASSERT_TRUE(wait_condition([&] { return error_count.load() > 3; }));
    EXPECT_EQ(last_stream.load(), 1u);
    EXPECT_EQ(last_error.load(), 0x7bu);
    client->cancel_stream(third, http3_error::request_cancelled);
    client->cancel_stream(third, http3_error::request_cancelled);
    client->cancel_stream(uni_second, http3_error::request_cancelled);
    client->cancel_stream(12345, http3_error::request_cancelled);
    const size_t acks_before_discarded_reset = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({reset_frame(third, 0, 1)});
    ASSERT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::ack) > acks_before_discarded_reset; }));
    EXPECT_EQ(error_count.load(), 4u);
    EXPECT_TRUE(client->connected());
    const size_t acks_before = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({stream_frame(3, 0, byte_vector{'r'})});
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before; }));
    client->cancel_stream(3, http3_error::request_cancelled);
    EXPECT_TRUE(client->connected());
    EXPECT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::stop_sending) > 0; }));
    vector<uint64_t> reset_streams;
    for (const raw_peer_packet& packet: server.received_frames()) {
        for (const quic_frame& frame: packet.frames) {
            if (frame.type == quic_frame_type::reset_stream) {
                bool seen = false;
                for (const uint64_t id: reset_streams) {
                    seen = seen || id == frame.stream_id;
                }
                if (!seen) {
                    reset_streams.push_back(frame.stream_id);
                }
            }
        }
    }
    EXPECT_EQ(reset_streams.size(), 5u);
    for (const uint64_t id: {uint64_t{0}, uint64_t{4}, uint64_t{2}, uint64_t{1}, uint64_t{6}}) {
        bool seen = false;
        for (const uint64_t got: reset_streams) {
            seen = seen || got == id;
        }
        EXPECT_TRUE(seen) << id;
    }
    client->set_stream_error_handler({});
}

TEST(QuicUdpServerEndpointTest, IgnoresMalformedDatagramsAndRejectsShortDestinationIds) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, cert, key);
    udp_socket peer;
    peer.open(ip_family::inet4);
    peer.set_receive_timeout(milliseconds(10));
    peer.bind(ip_address::parse("127.0.0.1", ports(0)).value());
    const auto target = ip_address::parse("127.0.0.1", server.port()).value();
    const auto send_datagram = [&](const byte_vector& bytes) {
        peer.send_to(memory_view<const char>(reinterpret_cast<const char*>(bytes.data()), bytes.size()), target);
    };
    send_datagram(byte_vector(1473, 0x00));
    send_datagram(byte_vector(100, 0xc0));
    byte_vector bad_bits(1200, 0x00);
    bad_bits[0] = 0xd0;
    send_datagram(bad_bits);
    byte_vector short_header(1200, 0x00);
    short_header[0] = 0x40;
    send_datagram(short_header);
    byte_vector short_dcid(1200, 0x00);
    short_dcid[0] = 0xc0;
    short_dcid[5] = 5;
    send_datagram(short_dcid);
    EXPECT_EQ(server.accept(milliseconds(300)), nullptr);
    byte_vector long_dcid(1200, 0x00);
    long_dcid[0] = 0xc1;
    long_dcid[5] = 21;
    send_datagram(long_dcid);
    EXPECT_EQ(server.accept(milliseconds(300)), nullptr);
}

TEST(QuicUdpServerEndpointTest, ScansPendingInitialsByConnectionIdAndPeer) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, cert, key);
    udp_socket first_peer;
    udp_socket second_peer;
    for (udp_socket* peer: {&first_peer, &second_peer}) {
        peer->open(ip_family::inet4);
        peer->set_receive_timeout(milliseconds(10));
        peer->bind(ip_address::parse("127.0.0.1", ports(0)).value());
    }
    const auto target = ip_address::parse("127.0.0.1", server.port()).value();
    const auto send_initial = [&](udp_socket& peer, const byte_t id) {
        byte_vector packet(1200, 0x00);
        packet[0] = 0xc0;
        packet[5] = 8;
        for (size_t index = 0; index < 8; ++index) {
            packet[6 + index] = static_cast<byte_t>(id + index);
        }
        peer.send_to(memory_view<const char>(reinterpret_cast<const char*>(packet.data()), packet.size()), target);
    };
    const auto send_odd = [&](udp_socket& peer) {
        byte_vector packet(1200, 0x00);
        packet[0] = 0xc0;
        packet[5] = 9;
        peer.send_to(memory_view<const char>(reinterpret_cast<const char*>(packet.data()), packet.size()), target);
    };
    send_initial(first_peer, 0x10);
    send_initial(first_peer, 0x10);
    send_odd(first_peer);
    send_initial(first_peer, 0x20);
    send_initial(second_peer, 0x10);
    this_thread::sleep_for(milliseconds(100));
    EXPECT_EQ(server.accept(milliseconds(200)), nullptr);
}

TEST(QuicUdpConnectTest, RejectsInvalidEndpointsAndTrustSettings) {
    EXPECT_EQ(quic_udp_client::connect("255.255.255.255", ports(1), false, milliseconds(20)), nullptr);
    EXPECT_EQ(quic_udp_client::connect("fe80::1", ports(1), false, milliseconds(20)), nullptr);
    EXPECT_EQ(quic_udp_client::connect("127.0.0.1", ports(1), true, milliseconds(20)), nullptr);
    auto store = make_shared<x509_store>();
    EXPECT_EQ(quic_udp_client::connect("127.0.0.1", ports(1), true, milliseconds(20), "", "", store), nullptr);
    EXPECT_EQ(quic_udp_client::connect("127.0.0.1", ports(1), false, milliseconds(20), "", "", store), nullptr);
}

TEST(QuicUdpConnectTest, ResolvesHostnameThroughDns) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("localhost", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    EXPECT_TRUE(client->connected());
}

TEST(QuicUdpRawClientTest, ServerRejectsClientHelloWithoutTransportParameters) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, cert, key);
    shared_ptr<quic_udp_transport> accepted;
    scope_thread accept_thread([&] { accepted = server.accept(milliseconds(1500)); });
    raw_quic_client::options options;
    options.include_parameters = false;
    raw_quic_client client(move(options));
    EXPECT_FALSE(client.perform(server.port(), milliseconds(1000)));
    accept_thread.join();
    EXPECT_EQ(accepted, nullptr);
}

TEST(QuicUdpRawClientTest, ServerRejectsInvalidClientTransportParameters) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const auto run_rejected = [&](raw_quic_client::options options) {
        quic_udp_server server(ports{}, cert, key);
        shared_ptr<quic_udp_transport> accepted;
        scope_thread accept_thread([&] { accepted = server.accept(milliseconds(250)); });
        raw_quic_client client(move(options));
        client.perform(server.port(), milliseconds(100), false);
        accept_thread.join();
        EXPECT_EQ(accepted, nullptr);
    };
    const auto base_parameters = [] {
        auto parameters = default_peer_parameters();
        parameters.initial_source_connection_id = fixed_connection_id(0x21);
        return parameters;
    };
    {
        auto parameters = base_parameters();
        parameters.initial_source_connection_id = fixed_connection_id(0x91);
        raw_quic_client::options options;
        options.raw_parameters = true;
        options.encoded_parameters = quic_encode_transport_parameters(parameters);
        run_rejected(move(options));
    }
    {
        auto parameters = base_parameters();
        parameters.original_destination_connection_id = fixed_connection_id(0x81);
        raw_quic_client::options options;
        options.raw_parameters = true;
        options.encoded_parameters = quic_encode_transport_parameters(parameters);
        run_rejected(move(options));
    }
    {
        auto parameters = base_parameters();
        parameters.has_preferred_address = true;
        parameters.preferred_address.connection_id = fixed_connection_id(0x61);
        parameters.preferred_address.stateless_reset_token = byte_vector(16, 0x11);
        raw_quic_client::options options;
        options.raw_parameters = true;
        options.encoded_parameters = quic_encode_transport_parameters(parameters);
        run_rejected(move(options));
    }
    {
        auto parameters = base_parameters();
        parameters.retry_source_connection_id = fixed_connection_id(0x71);
        raw_quic_client::options options;
        options.raw_parameters = true;
        options.encoded_parameters = quic_encode_transport_parameters(parameters);
        run_rejected(move(options));
    }
    {
        auto parameters = base_parameters();
        parameters.stateless_reset_token = byte_vector(16, 0x22);
        raw_quic_client::options options;
        options.raw_parameters = true;
        options.encoded_parameters = quic_encode_transport_parameters(parameters);
        run_rejected(move(options));
    }
    {
        raw_quic_client::options options;
        options.raw_parameters = true;
        options.encoded_parameters = byte_vector{0x04, 0x03, 0x7f};
        run_rejected(move(options));
    }
}

TEST(QuicUdpRawClientTest, ServerRejectsIncompleteOrInvalidClientHello) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const auto run_rejected = [&](raw_quic_client::options options) {
        quic_udp_server server(ports{}, cert, key);
        shared_ptr<quic_udp_transport> accepted;
        scope_thread accept_thread([&] { accepted = server.accept(milliseconds(200)); });
        raw_quic_client client(move(options));
        client.perform(server.port(), milliseconds(100), false);
        accept_thread.join();
        EXPECT_EQ(accepted, nullptr);
    };
    {
        raw_quic_client::options options;
        options.override_client_hello = byte_vector{0x01, 0x00};
        run_rejected(move(options));
    }
    {
        raw_quic_client::options options;
        options.override_client_hello = byte_vector{0x01, 0x00, 0x00, 0x08, 0x00, 0x01};
        run_rejected(move(options));
    }
    {
        raw_quic_client::options options;
        options.override_client_hello = byte_vector{0x01, 0x00, 0x00, 0x00};
        run_rejected(move(options));
    }
    {
        quic_tls13_config config;
        config.alpn = "h3";
        config.verify_peer = false;
        quic_tls13_client tls(config);
        byte_vector hello = tls.make_client_hello();
        hello.push_back(0x00);
        hello.push_back(0x00);
        raw_quic_client::options options;
        options.override_client_hello = move(hello);
        run_rejected(move(options));
    }
    {
        raw_quic_client::options options;
        options.alpn = "h2";
        run_rejected(move(options));
    }
}

TEST(QuicUdpRawClientTest, ServerRejectsCorruptedClientFinished) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, cert, key);
    shared_ptr<quic_udp_transport> accepted;
    scope_thread accept_thread([&] { accepted = server.accept(milliseconds(3000)); });
    raw_quic_client::options options;
    options.corrupt_finished = true;
    raw_quic_client client(move(options));
    EXPECT_TRUE(client.perform(server.port(), milliseconds(3000), false));
    accept_thread.join();
    EXPECT_EQ(accepted, nullptr);
}

TEST(QuicUdpServerOptionsTest, AcceptHonorsExplicitClientTrustStore) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto store = make_shared<x509_store>();
    quic_udp_server server(ports{}, cert, key, false, store);
    EXPECT_EQ(server.accept(milliseconds(20)), nullptr);
}

TEST(QuicUdpRawClientTest, ServerRejectsHandshakeDoneAndNewToken) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    for (const auto type: {quic_frame_type::handshake_done, quic_frame_type::new_token}) {
        quic_udp_server server(ports{}, cert, key);
        shared_ptr<quic_udp_transport> accepted;
        scope_thread accept_thread([&] { accepted = server.accept(milliseconds(8000)); });
        raw_quic_client client(raw_quic_client::options{});
        ASSERT_TRUE(client.perform(server.port(), milliseconds(8000)));
        accept_thread.join();
        ASSERT_NE(accepted, nullptr);
        quic_frame frame;
        frame.type = type;
        if (type == quic_frame_type::new_token) {
            frame.data = byte_vector{'t'};
        }
        client.send_frames({frame});
        EXPECT_TRUE(wait_condition([&] { return !accepted->connected(); }, milliseconds(1000)));
    }
}

TEST(QuicUdpRawServerTest, RejectsInvalidServerTransportParameters) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const auto run_rejected = [&](raw_quic_server::options options) {
        raw_quic_server server(move(options));
        const auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(1000));
        EXPECT_EQ(client, nullptr);
    };
    {
        auto options = server_options(cert, key);
        options.include_parameters = false;
        run_rejected(move(options));
    }
    {
        auto options = server_options(cert, key);
        options.wrong_initial_source_cid = true;
        run_rejected(move(options));
    }
    {
        auto options = server_options(cert, key);
        options.wrong_original_dcid = true;
        run_rejected(move(options));
    }
    {
        auto options = server_options(cert, key);
        options.parameters.retry_source_connection_id = fixed_connection_id(0x71);
        run_rejected(move(options));
    }
    {
        auto options = server_options(cert, key);
        options.raw_parameters = true;
        options.encoded_parameters = byte_vector{0x04, 0x03, 0x7f};
        run_rejected(move(options));
    }
}

TEST(QuicUdpRawServerTest, HandshakeFailureModesReturnNull) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const auto run = [&](raw_quic_server::options options, const milliseconds timeout) {
        raw_quic_server server(move(options));
        const auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, timeout);
        EXPECT_EQ(client, nullptr);
    };
    {
        auto options = server_options(cert, key);
        options.close_after_flight = true;
        run(move(options), milliseconds(1000));
    }
    {
        auto options = server_options(cert, key);
        options.bogus_server_hello = true;
        run(move(options), milliseconds(200));
    }
    {
        auto options = server_options(cert, key);
        options.bogus_server_flight = true;
        run(move(options), milliseconds(200));
    }
    {
        auto options = server_options(cert, key);
        options.send_handshake_done = false;
        run(move(options), milliseconds(200));
    }
    {
        auto options = server_options(cert, key);
        options.corrupt_handshake_crypto = true;
        run(move(options), milliseconds(1000));
    }
}

TEST(QuicUdpTransportLifecycleTest, DisconnectedCloseUsesInitialSpace) {
    quic_udp_transport transport;
    transport.close_connection(http3_error::no_error);
    EXPECT_FALSE(transport.connected());
    transport.close_connection(http3_error::request_cancelled);
    EXPECT_FALSE(transport.connected());
    EXPECT_FALSE(transport.drain(milliseconds(10)));
}

TEST(QuicUdpRawServerTest, BlockedPathChallengeResponsesFillSendQueueWithoutAborting) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    server.set_auto_ack(false);
    const byte_vector chunk(1072, 0x61);
    for (size_t index = 0; index < 11; ++index) {
        const uint64_t stream_id = client->open_bidirectional();
        ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
        ASSERT_EQ(client->send_stream(stream_id, false, chunk.data(), chunk.size(), true), http3_send_result::accepted);
    }
    this_thread::sleep_for(milliseconds(100));
    server.clear_received();
    quic_frame challenge;
    challenge.type = quic_frame_type::path_challenge;
    challenge.data = byte_vector(8, 0x61);
    const size_t baseline = received_frame_count(server, quic_frame_type::ack);
    size_t sent = 0;
    while (received_frame_count(server, quic_frame_type::ack) < baseline + 513 && sent < 800) {
        for (size_t index = 0; index < 8; ++index) {
            server.send_frames({challenge});
            ++sent;
        }
        ASSERT_TRUE(
                wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) >= baseline + sent; },
                               milliseconds(2000)));
    }
    EXPECT_GE(received_frame_count(server, quic_frame_type::ack), baseline + 513);
    EXPECT_FALSE(client->drain(milliseconds(20)));
    EXPECT_TRUE(client->connected());
}

TEST(QuicUdpRawServerTest, RejectsApplicationPacketsOutsideReceivePhaseWindow) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    server.set_auto_ack(false);
    ASSERT_TRUE(
            wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > 0; }, milliseconds(2000)));
    server.clear_received();
    server.advance_send_key();
    const auto keys = server.application_send_keys();
    const uint64_t floor = server.first_send_phase_packet();
    const auto payload = encode_frames({ping_frame()});
    const size_t acks_before = received_frame_count(server, quic_frame_type::ack);
    server.send_datagram(server.build_application_packet_at(keys, floor - 1, payload, true));
    this_thread::sleep_for(milliseconds(20));
    EXPECT_TRUE(client->connected());
    EXPECT_EQ(received_frame_count(server, quic_frame_type::ack), acks_before);
    server.send_datagram(server.build_application_packet_at(keys, floor, payload, true));
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_before; },
                               milliseconds(2000)));
    const size_t acks_after_valid = received_frame_count(server, quic_frame_type::ack);
    server.send_datagram(server.build_application_packet_at(keys, floor - 1, payload, true));
    this_thread::sleep_for(milliseconds(20));
    EXPECT_TRUE(client->connected());
    EXPECT_EQ(received_frame_count(server, quic_frame_type::ack), acks_after_valid);
    server.send_datagram(server.build_application_packet_at(keys, floor + 1, payload, true));
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_after_valid; },
                               milliseconds(2000)));
}

TEST(QuicUdpRawClientTest, ServerRejectsIncompleteClientFinished) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, cert, key);
    shared_ptr<quic_udp_transport> accepted;
    scope_thread accept_thread([&] { accepted = server.accept(milliseconds(2000)); });
    raw_quic_client::options options;
    options.truncate_finished = true;
    raw_quic_client client(move(options));
    EXPECT_TRUE(client.perform(server.port(), milliseconds(8000), false));
    accept_thread.join();
    EXPECT_EQ(accepted, nullptr);
}

TEST(QuicUdpRawServerTest, ReceiveHandlerCancellingStreamSkipsPostDeliveryCredit) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    atomic<size_t> calls{0};
    client->set_receive_handler([&](uint64_t id, bool, const byte_t*, size_t, bool) {
        if (id == stream_id) {
            calls.fetch_add(1);
            client->cancel_stream(stream_id, http3_error::request_cancelled);
        }
    });
    server.send_frames({stream_frame(stream_id, 0, byte_vector(1024, 0x61))});
    ASSERT_TRUE(wait_condition([&] { return calls.load() > 0; }));
    this_thread::sleep_for(milliseconds(20));
    EXPECT_TRUE(client->connected());
    client->set_receive_handler({});
}

TEST(QuicUdpRawServerTest, ManualReceiveCreditHandlesFinOnlyDelivery) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    client->set_manual_receive_credit(true);
    atomic<bool> fin{false};
    client->set_receive_handler([&](uint64_t, bool, const byte_t*, size_t, bool finished) { fin = finished; });
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    server.send_frames({stream_frame(stream_id, 0, byte_vector{}, true)});
    ASSERT_TRUE(wait_condition([&] { return fin.load(); }));
    client->consume_stream_data(stream_id, 1);
    client->cancel_stream(stream_id, http3_error::no_error);
    EXPECT_TRUE(client->connected());
    client->set_receive_handler({});
}

TEST(QuicUdpRawServerTest, CoalescedHandshakeDatagramIsReassembled) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.coalesce_server_flight = true;
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    EXPECT_TRUE(client->connected());
    EXPECT_TRUE(server.established());
}

TEST(QuicUdpRawServerTest, RepeatedServerKeyUpdatesAdvanceReceiveGenerations) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    server.set_auto_ack(false);
    this_thread::sleep_for(milliseconds(100));
    server.clear_received();
    const auto payload = encode_frames({ping_frame()});
    server.advance_send_key();
    const auto phase_one = server.application_send_keys();
    const uint64_t floor = server.first_send_phase_packet();
    server.send_datagram(server.build_application_packet_at(phase_one, floor, payload, true));
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) >= 1; },
                               milliseconds(2000)));
    server.advance_send_key();
    const auto phase_two = server.application_send_keys();
    server.send_datagram(server.build_application_packet_at(phase_two, floor + 1, payload, false));
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) >= 2; },
                               milliseconds(2000)));
    server.send_datagram(server.build_application_packet_at(phase_one, floor, payload, true));
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) >= 3; },
                               milliseconds(2000)));
    server.send_datagram(server.build_application_packet_at(phase_two, floor + 2, payload, false));
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) >= 4; },
                               milliseconds(2000)));
    EXPECT_TRUE(client->connected());
}

TEST(QuicUdpRawServerTest, LateRetryPacketsAreIgnoredAfterServerParameters) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    {
        auto options = server_options(cert, key);
        options.send_late_retry = true;
        raw_quic_server server(move(options));
        auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
        ASSERT_NE(client, nullptr);
        EXPECT_TRUE(client->connected());
    }
    {
        auto options = server_options(cert, key);
        options.retry = raw_quic_server::retry_mode::valid;
        options.send_late_retry = true;
        raw_quic_server server(move(options));
        auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
        ASSERT_NE(client, nullptr);
        EXPECT_TRUE(client->connected());
    }
}

TEST(QuicUdpHandshakeTest, AcceptsTwentyByteClientDestinationConnectionId) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, cert, key);
    shared_ptr<quic_udp_transport> accepted;
    scope_thread accept_thread([&] { accepted = server.accept(milliseconds(5000)); });
    raw_quic_client::options options;
    options.dcid_length = 20;
    raw_quic_client client(move(options));
    EXPECT_TRUE(client.perform(server.port(), milliseconds(5000)));
    accept_thread.join();
    ASSERT_NE(accepted, nullptr);
    EXPECT_TRUE(accepted->connected());
}

TEST(QuicUdpHandshakeTest, RejectsEmptyTrailingTransportParameterExtensionWithProtocolError) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, cert, key);
    shared_ptr<quic_udp_transport> accepted;
    scope_thread accept_thread([&] { accepted = server.accept(milliseconds(4000)); });
    raw_quic_client::options options;
    options.override_client_hello = make_client_hello_with_empty_transport_parameters();
    ASSERT_FALSE(options.override_client_hello.empty());
    raw_quic_client client(move(options));
    EXPECT_FALSE(client.perform(server.port(), milliseconds(8000)));
    accept_thread.join();
    EXPECT_EQ(accepted, nullptr);
    EXPECT_TRUE(client.closed());
    EXPECT_EQ(client.close_error(), 0x08u);
}

TEST(QuicUdpHandshakeTest, MatchesAckRangeInclusiveBoundaries) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    server.set_auto_ack(false);
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    const byte_t value = 0x61;
    ASSERT_EQ(client->send_stream(stream_id, false, &value, 1, false), http3_send_result::accepted);
    uint64_t packet_number = 0;
    ASSERT_TRUE(wait_condition([&] {
        for (const raw_peer_packet& packet: server.received_frames()) {
            for (const quic_frame& frame: packet.frames) {
                if (frame.type == quic_frame_type::stream && frame.stream_id == stream_id) {
                    packet_number = packet.packet_number;
                    return true;
                }
            }
        }
        return false;
    }));
    const uint64_t acked_before = client->acked_packets();
    quic_frame ack;
    ack.type = quic_frame_type::ack;
    ack.largest_acknowledged = packet_number;
    ack.ack_ranges = {quic_ack_range{packet_number, packet_number}};
    server.send_frames({ack});
    ASSERT_TRUE(wait_condition([&] { return client->acked_packets() > acked_before; }, milliseconds(2000)));
    EXPECT_EQ(client->acked_packets(), acked_before + 1);
}

TEST(QuicUdpHandshakeTest, KeyUpdateRequiresCurrentPhaseAcknowledgedAtGenerationEquality) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    const byte_t value = 0x62;
    ASSERT_EQ(client->send_stream(stream_id, false, &value, 1, false), http3_send_result::accepted);
    ASSERT_TRUE(client->drain(milliseconds(2000)));
    ASSERT_TRUE(wait_condition([&] { return client->bytes_in_flight() == 0; }));
    EXPECT_TRUE(client->request_key_update());
    ASSERT_TRUE(wait_condition([&] { return client->bytes_in_flight() == 0; }));
    server.send_payload_in_next_phase(encode_frames({ping_frame()}));
    const uint64_t new_phase_packet = server.first_send_phase_packet();
    ASSERT_TRUE(wait_condition(
            [&] {
                for (const raw_peer_packet& packet: server.received_frames()) {
                    for (const quic_frame& frame: packet.frames) {
                        if (frame.type == quic_frame_type::ack && frame.largest_acknowledged >= new_phase_packet) {
                            return true;
                        }
                    }
                }
                return false;
            },
            milliseconds(2000)));
    EXPECT_TRUE(client->request_key_update());
}

TEST(QuicUdpHandshakeTest, RejectsPhasePacketsOutsideKeyPhaseWindowBoundaries) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    server.set_auto_ack(false);
    ASSERT_TRUE(
            wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > 0; }, milliseconds(2000)));
    server.clear_received();
    server.advance_send_key();
    const auto keys = server.application_send_keys();
    const uint64_t floor = server.first_send_phase_packet();
    ASSERT_GE(floor, 1u);
    const auto payload = encode_frames({ping_frame()});
    server.send_datagram(server.build_application_packet_at(keys, floor - 1, payload, true));
    EXPECT_FALSE(
            wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > 0; }, milliseconds(300)));
    server.send_datagram(server.build_application_packet_at(keys, floor, payload, true));
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) >= 1; },
                               milliseconds(2000)));
    const size_t acks_after_first = received_frame_count(server, quic_frame_type::ack);
    server.send_datagram(server.build_application_packet_at(keys, floor, payload, true));
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_after_first; },
                               milliseconds(2000)));
    const size_t acks_after_second = received_frame_count(server, quic_frame_type::ack);
    const auto previous = server.previous_application_send_keys();
    server.send_datagram(server.build_application_packet_at(previous, floor, payload, false));
    EXPECT_FALSE(wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > acks_after_second; },
                                milliseconds(300)));
    EXPECT_TRUE(client->connected());
}

TEST(QuicUdpHandshakeTest, StreamControlMaximumValuesDoNotCloseConnection) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    quic_frame max_bidi;
    max_bidi.type = quic_frame_type::max_streams_bidi;
    max_bidi.maximum_streams = quic_max_stream_count;
    quic_frame max_uni;
    max_uni.type = quic_frame_type::max_streams_uni;
    max_uni.maximum_streams = quic_max_stream_count;
    quic_frame blocked_bidi;
    blocked_bidi.type = quic_frame_type::streams_blocked_bidi;
    blocked_bidi.streams_limit = quic_max_stream_count;
    quic_frame blocked_uni;
    blocked_uni.type = quic_frame_type::streams_blocked_uni;
    blocked_uni.streams_limit = quic_max_stream_count;
    quic_frame retire;
    retire.type = quic_frame_type::retire_connection_id;
    retire.sequence_number = 0;
    const size_t acks_before = received_frame_count(server, quic_frame_type::ack);
    server.send_frames({max_bidi, max_uni, blocked_bidi, blocked_uni, retire});
    ASSERT_TRUE(wait_condition(
            [&] { return received_frame_count(server, quic_frame_type::ack) > acks_before || !client->connected(); },
            milliseconds(2000)));
    EXPECT_TRUE(client->connected());
}

TEST(QuicUdpHandshakeTest, RejectsClientHelloCompletenessAtEqualityBoundaries) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const auto run_rejected = [&](byte_vector hello) {
        quic_udp_server server(ports{}, cert, key);
        shared_ptr<quic_udp_transport> accepted;
        scope_thread accept_thread([&] { accepted = server.accept(milliseconds(400)); });
        raw_quic_client::options options;
        options.override_client_hello = move(hello);
        raw_quic_client client(move(options));
        client.perform(server.port(), milliseconds(800));
        accept_thread.join();
        EXPECT_EQ(accepted, nullptr);
        EXPECT_TRUE(client.closed());
        EXPECT_EQ(client.close_error(), 0x128u);
    };
    run_rejected(byte_vector{0x01, 0x00, 0x00, 0x00});
    quic_tls13_config config;
    quic_tls13_client tls(config);
    byte_vector hello = tls.make_client_hello();
    hello.insert(hello.end(), 4, static_cast<byte_t>(0x00));
    run_rejected(move(hello));
}

TEST(QuicUdpServerEndpointTest, CapsPendingInitialDatagramsAtCapacity) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, cert, key);
    udp_socket junk;
    junk.open(ip_family::inet4);
    junk.set_receive_timeout(milliseconds(10));
    junk.bind(ip_address::parse("127.0.0.1", ports(0)).value());
    const auto target = ip_address::parse("127.0.0.1", server.port()).value();
    byte_vector junk_packet(1200, 0x00);
    junk_packet[0] = 0xc0;
    junk_packet[5] = 5;
    for (size_t index = 0; index < 64; ++index) {
        junk.send_to(memory_view<const char>(reinterpret_cast<const char*>(junk_packet.data()), junk_packet.size()),
                     target);
    }
    this_thread::sleep_for(milliseconds(200));
    raw_quic_client client(raw_quic_client::options{});
    atomic<bool> client_ok{false};
    thread client_thread([&] { client_ok = client.perform(server.port(), milliseconds(1000)); });
    this_thread::sleep_for(milliseconds(200));
    for (size_t index = 0; index < 64; ++index) {
        EXPECT_EQ(server.accept(milliseconds(100)), nullptr);
    }
    const auto accepted = server.accept(milliseconds(1000));
    client_thread.join();
    EXPECT_EQ(accepted, nullptr);
    EXPECT_FALSE(client_ok.load());
}

TEST(QuicUdpFlowControlTest, GrantsCreditAtExactReceiveThreshold) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    raw_quic_server server(server_options(cert, key));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    atomic<size_t> delivered{0};
    client->set_receive_handler([&](uint64_t id, bool, const byte_t*, size_t size, bool) {
        if (id == 0) {
            delivered.fetch_add(size);
        }
    });
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_EQ(stream_id, 0u);
    const byte_vector chunk(1024, 0x61);
    for (size_t offset = 0; offset < 16384; offset += chunk.size()) {
        server.send_frames({stream_frame(stream_id, offset, chunk)});
    }
    ASSERT_TRUE(wait_condition([&] { return delivered.load() == 16384u; }, milliseconds(5000)));
    EXPECT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::max_data) > 0; },
                               milliseconds(500)));
    EXPECT_TRUE(client->connected());
}

TEST(QuicUdpFlowControlTest, AcceptsExactPendingStreamByteLimit) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.parameters.initial_max_data = byte_size{0};
    options.parameters.initial_max_stream_data_bidi_local = byte_size{0};
    options.parameters.initial_max_stream_data_bidi_remote = byte_size{0};
    options.parameters.initial_max_stream_data_uni = byte_size{0};
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    byte_vector data(16 * 1024 * 1024, 0x61);
    ASSERT_EQ(client->send_stream(stream_id, false, data.data(), data.size(), false), http3_send_result::accepted);
    EXPECT_EQ(client->send_stream(stream_id, false, nullptr, 0, true), http3_send_result::accepted);
    EXPECT_FALSE(client->drain(milliseconds(10)));
}

TEST(QuicUdpFlowControlTest, RejectsPendingWriteAtExactCountLimit) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.parameters.initial_max_data = byte_size{0};
    options.parameters.initial_max_stream_data_bidi_local = byte_size{0};
    options.parameters.initial_max_stream_data_bidi_remote = byte_size{0};
    options.parameters.initial_max_stream_data_uni = byte_size{0};
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    const uint64_t stream_id = client->open_bidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    const byte_t value = 0x62;
    for (size_t index = 0; index < 4096; ++index) {
        ASSERT_EQ(client->send_stream(stream_id, false, &value, 1, false), http3_send_result::accepted);
    }
    EXPECT_EQ(client->send_stream(stream_id, false, &value, 1, false), http3_send_result::would_block);
}

TEST(QuicUdpFlowControlTest, PathResponseSendsAtExactCongestionBudgetBoundary) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.parameters.max_ack_delay = milliseconds(16383);
    options.auto_ack = false;
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    ASSERT_TRUE(wait_condition([&] { return client->bytes_in_flight() == 0; }, milliseconds(2000)));
    ASSERT_TRUE(
            wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > 0; }, milliseconds(2000)));
    const uint64_t cwnd = client->cwnd();
    ASSERT_GT(cwnd, 137u);
    const uint64_t target = cwnd - 137u;
    size_t stream_count = 0;
    uint64_t min_total = 0;
    uint64_t max_total = 0;
    for (size_t candidate = 1; candidate <= 64; ++candidate) {
        const uint64_t stream_id = 4 * (candidate - 1);
        const uint64_t overhead = 28 + static_cast<uint64_t>(quic_varint_encoded_size(stream_id)) + 2;
        min_total += overhead + 64;
        max_total += overhead + 1072;
        if (min_total <= target && target <= max_total) {
            stream_count = candidate;
            break;
        }
    }
    ASSERT_GT(stream_count, 0u);
    vector<size_t> lengths(stream_count, 64);
    uint64_t remaining = target - min_total;
    for (size_t index = 0; index < stream_count && remaining > 0; ++index) {
        const uint64_t extra = min<uint64_t>(remaining, 1008);
        lengths[index] += static_cast<size_t>(extra);
        remaining -= extra;
    }
    ASSERT_EQ(remaining, 0u);
    const byte_vector chunk(1072, 0x61);
    for (size_t index = 0; index < stream_count; ++index) {
        const uint64_t stream_id = client->open_bidirectional();
        ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
        ASSERT_EQ(client->send_stream(stream_id, false, chunk.data(), lengths[index], false),
                  http3_send_result::accepted);
    }
    ASSERT_EQ(client->bytes_in_flight(), target);
    server.clear_received();
    quic_frame challenge;
    challenge.type = quic_frame_type::path_challenge;
    challenge.data = byte_vector(8, 0x63);
    server.send_frames({challenge});
    size_t response_index = numeric_traits<size_t>::max();
    size_t ack_index = numeric_traits<size_t>::max();
    ASSERT_TRUE(wait_condition(
            [&] {
                const auto packets = server.received_frames();
                for (size_t index = 0; index < packets.size(); ++index) {
                    for (const quic_frame& frame: packets[index].frames) {
                        if (frame.type == quic_frame_type::path_response &&
                            response_index == numeric_traits<size_t>::max()) {
                            response_index = index;
                        }
                        if (frame.type == quic_frame_type::ack && ack_index == numeric_traits<size_t>::max()) {
                            ack_index = index;
                        }
                    }
                }
                return response_index != numeric_traits<size_t>::max() && ack_index != numeric_traits<size_t>::max();
            },
            milliseconds(2000)));
    EXPECT_LT(response_index, ack_index);
}


TEST(QuicUdpHandshakeTest, ConnectionStreamBoundaryFailuresReportExpectedTransportErrors) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const auto wait_close_code = [](raw_quic_server& server) {
        uint64_t code = numeric_traits<uint64_t>::max();
        static_cast<void>(wait_condition(
                [&] {
                    for (const raw_peer_packet& packet: server.received_frames()) {
                        for (const quic_frame& frame: packet.frames) {
                            if (frame.type == quic_frame_type::connection_close_transport ||
                                frame.type == quic_frame_type::connection_close_application) {
                                code = frame.error_code;
                                return true;
                            }
                        }
                    }
                    return false;
                },
                milliseconds(2000)));
        return code;
    };
    const auto run = [&](const quic_frame& frame, const uint64_t expected, const bool expect_connected) {
        raw_quic_server server(server_options(cert, key));
        auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
        ASSERT_NE(client, nullptr);
        server.set_auto_ack(false);
        server.clear_received();
        server.send_frames({frame});
        EXPECT_EQ(wait_close_code(server), expected);
        if (expect_connected) {
            EXPECT_TRUE(client->connected());
        } else {
            EXPECT_TRUE(wait_condition([&] { return !client->connected(); }, milliseconds(2000)));
        }
    };
    run(stream_frame(quic_varint_max, 0, byte_vector{0x61}), 0x04u, false);
    run(stream_frame(1, quic_varint_max, byte_vector{}), 0x03u, false);
    run(reset_frame(1, 0, quic_varint_max), 0x03u, false);
}

TEST(QuicUdpHandshakeTest, RouteDatagramCapacityBoundaryDropsExtraPacket) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    quic_udp_server server(ports{}, cert, key);
    shared_ptr<quic_udp_transport> accepted;
    scope_thread accept_thread([&] { accepted = server.accept(milliseconds(5000)); });
    raw_quic_client client(raw_quic_client::options{});
    ASSERT_TRUE(client.perform(server.port(), milliseconds(5000)));
    accept_thread.join();
    ASSERT_NE(accepted, nullptr);
    atomic<bool> first{true};
    atomic<bool> entered{false};
    atomic<bool> release{false};
    atomic<bool> queued_delivered{false};
    accepted->set_receive_handler([&](uint64_t, bool, const byte_t*, const size_t size, bool) {
        if (first.exchange(false)) {
            entered.store(true);
            while (!release.load()) {
                this_thread::sleep_for(milliseconds(1));
            }
            return;
        }
        if (size == 6) {
            queued_delivered.store(true);
        }
    });
    const byte_vector blocking{0x62, 0x6c, 0x6f, 0x63, 0x6b};
    client.send_frames({stream_frame(0, 0, blocking)});
    ASSERT_TRUE(wait_condition([&] { return entered.load(); }, milliseconds(2000)));
    for (size_t index = 0; index < 64; ++index) {
        client.send_frames({ping_frame()});
    }
    this_thread::sleep_for(milliseconds(200));
    const byte_vector queued{0x71, 0x75, 0x65, 0x75, 0x65, 0x64};
    client.send_frames({stream_frame(0, 5, queued)});
    this_thread::sleep_for(milliseconds(100));
    release.store(true);
    EXPECT_FALSE(wait_condition([&] { return queued_delivered.load(); }, milliseconds(500)));
}

TEST(QuicUdpHandshakeTest, PtoBackoffSurvivesNonAckingAckFrame) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.auto_ack = false;
    options.parameters.max_ack_delay = milliseconds(200);
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    ASSERT_TRUE(wait_condition([&] { return client->bytes_in_flight() == 0; }, milliseconds(2000)));
    ASSERT_TRUE(
            wait_condition([&] { return received_frame_count(server, quic_frame_type::ack) > 0; }, milliseconds(2000)));
    server.clear_received();
    quic_frame challenge;
    challenge.type = quic_frame_type::path_challenge;
    challenge.data = byte_vector(8, 0x63);
    const auto challenge_sent = steady_clock::now();
    server.send_frames({challenge});
    bool have_response = false;
    uint64_t response_packet = 0;
    ASSERT_TRUE(wait_condition(
            [&] {
                for (const raw_peer_packet& packet: server.received_frames()) {
                    for (const quic_frame& frame: packet.frames) {
                        if (frame.type == quic_frame_type::path_response && !have_response) {
                            have_response = true;
                            response_packet = packet.packet_number;
                        }
                    }
                }
                return have_response;
            },
            milliseconds(2000)));
    const uint64_t gap = response_packet + 1;
    ASSERT_TRUE(wait_condition(
            [&] {
                for (const raw_peer_packet& packet: server.received_frames()) {
                    if (packet.space != quic_packet_space::application || packet.packet_number != gap) {
                        continue;
                    }
                    for (const quic_frame& frame: packet.frames) {
                        if (frame.type == quic_frame_type::ack) {
                            return true;
                        }
                    }
                }
                return false;
            },
            milliseconds(2000)));
    const uint64_t retransmissions_before = client->retransmitted_packets();
    ASSERT_TRUE(wait_condition([&] { return client->retransmitted_packets() > retransmissions_before; },
                               milliseconds(2000)));
    const uint64_t first_retransmissions = client->retransmitted_packets();
    const auto first_interval = steady_clock::now() - challenge_sent;
    quic_frame ack;
    ack.type = quic_frame_type::ack;
    ack.largest_acknowledged = gap;
    ack.ack_ranges = {quic_ack_range{gap, gap}};
    const auto started = steady_clock::now();
    server.send_frames({ack});
    ASSERT_TRUE(wait_condition([&] { return client->retransmitted_packets() > first_retransmissions; },
                               milliseconds(2000)));
    const auto second_interval = steady_clock::now() - started;
    EXPECT_GT(second_interval.count(), first_interval.count() * 3 / 2);
}

TEST(QuicUdpHandshakeTest, CongestionControlBoundarySemantics) {
    quic_congestion_control sender;
    sender.cwnd = 12000;
    sender.ssthresh = 0xFFFFFFFFU;
    sender.bytes_in_flight = 0;
    EXPECT_TRUE(sender.on_packet_sent(12000));
    EXPECT_EQ(sender.bytes_in_flight, 12000u);

    quic_congestion_control slow_start_boundary;
    slow_start_boundary.cwnd = 12000;
    slow_start_boundary.ssthresh = 12000;
    slow_start_boundary.bytes_in_flight = 1200;
    slow_start_boundary.on_packet_acked(1200);
    EXPECT_EQ(slow_start_boundary.cwnd, 12120u);
    EXPECT_EQ(slow_start_boundary.bytes_in_flight, 0u);
}

TEST(QuicUdpHandshakeTest, LossDetectorPacketThresholdEquality) {
    quic_loss_detector detector;
    quic_sent_packet lower;
    lower.packet_number = 1;
    lower.sent_time = milliseconds{1000};
    lower.size = 90;
    detector.on_packet_sent(lower);
    quic_sent_packet higher;
    higher.packet_number = 4;
    higher.sent_time = milliseconds{1000};
    higher.size = 110;
    detector.on_packet_sent(higher);
    const vector<quic_ack_range> ranges{quic_ack_range{4, 4}};
    uint64_t acked_bytes = 0;
    detector.on_ack(ranges, milliseconds{1000}, milliseconds{0}, acked_bytes);
    EXPECT_EQ(acked_bytes, 110u);
    vector<quic_sent_packet> lost;
    const uint64_t lost_bytes = detector.detect_lost(milliseconds{1000}, lost);
    EXPECT_EQ(lost_bytes, 90u);
    ASSERT_EQ(lost.size(), 1u);
    EXPECT_EQ(lost.front().packet_number, 1u);
}

TEST(QuicUdpHandshakeTest, LossDetectorTimeLossAtLargestAckedEquality) {
    quic_loss_detector detector;
    quic_sent_packet packet;
    packet.packet_number = 7;
    packet.sent_time = milliseconds{100};
    packet.size = 77;
    detector.on_packet_sent(packet);
    const vector<quic_ack_range> ranges{quic_ack_range{7, 7}};
    uint64_t acked_bytes = 0;
    detector.on_ack(ranges, milliseconds{100}, milliseconds{0}, acked_bytes);
    EXPECT_EQ(acked_bytes, 77u);
    detector.on_packet_sent(packet);
    vector<quic_sent_packet> lost;
    const uint64_t lost_bytes = detector.detect_lost(milliseconds{1000}, lost);
    EXPECT_EQ(lost_bytes, 77u);
    ASSERT_EQ(lost.size(), 1u);
    EXPECT_EQ(lost.front().packet_number, 7u);
}


TEST(QuicUdpHandshakeTest, StreamFinWaitsAtExactSendSlackBoundary) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.auto_ack = false;
    options.parameters.max_ack_delay = milliseconds(16383);
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    ASSERT_TRUE(wait_condition([&] { return client->bytes_in_flight() == 0; }, milliseconds(2000)));
    const uint64_t cwnd = client->cwnd();
    ASSERT_GT(cwnd, 128u);
    const uint64_t reduction = cwnd - 128u;
    const uint64_t q = reduction / 1103u;
    const uint64_t remainder = reduction % 1103u;
    ASSERT_GE(q, 1u);
    vector<size_t> packet_sizes;
    if (remainder == 0) {
        for (uint64_t index = 0; index < q; ++index) {
            packet_sizes.push_back(1103);
        }
    } else if (remainder == 94 || remainder < 31) {
        ASSERT_GE(q, 1u);
        for (uint64_t index = 0; index + 1 < q; ++index) {
            packet_sizes.push_back(1103);
        }
        if (remainder == 94) {
            packet_sizes.push_back(1102);
            packet_sizes.push_back(95);
        } else {
            packet_sizes.push_back(1072);
            packet_sizes.push_back(static_cast<size_t>(31 + remainder));
        }
    } else {
        for (uint64_t index = 0; index < q; ++index) {
            packet_sizes.push_back(1103);
        }
        packet_sizes.push_back(static_cast<size_t>(remainder));
    }
    const byte_vector buffer(1072, 0x61);
    for (const size_t packet_size: packet_sizes) {
        const bool short_data = packet_size <= 93;
        const size_t data_length = short_data ? packet_size - 30 : packet_size - 31;
        ASSERT_GT(data_length, 0u);
        ASSERT_LE(data_length, 1072u);
        const uint64_t stream_id = client->open_bidirectional();
        ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
        ASSERT_EQ(client->send_stream(stream_id, false, buffer.data(), data_length, false),
                  http3_send_result::accepted);
    }
    EXPECT_EQ(client->cwnd() - client->bytes_in_flight(), 128u);
    const uint64_t fin_stream = client->open_bidirectional();
    ASSERT_NE(fin_stream, numeric_traits<uint64_t>::max());
    ASSERT_EQ(client->send_stream(fin_stream, false, nullptr, 0, true), http3_send_result::accepted);
    const auto has_fin = [&] {
        for (const raw_peer_packet& packet: server.received_frames()) {
            for (const quic_frame& frame: packet.frames) {
                if (frame.type == quic_frame_type::stream && frame.fin) {
                    return true;
                }
            }
        }
        return false;
    };
    EXPECT_FALSE(wait_condition(has_fin, milliseconds(500)));
}


namespace {
    bool reduce_client_available(quic_udp_transport& client, const uint64_t target) {
        const uint64_t available = client.cwnd() - min(client.cwnd(), client.bytes_in_flight());
        if (available <= target) {
            return false;
        }
        const uint64_t reduction = available - target;
        const uint64_t q = reduction / 1103u;
        const uint64_t remainder = reduction % 1103u;
        vector<size_t> packet_sizes;
        if (remainder == 0) {
            for (uint64_t index = 0; index < q; ++index) {
                packet_sizes.push_back(1103);
            }
        } else if (remainder == 94 || remainder < 31) {
            if (q == 0) {
                return false;
            }
            for (uint64_t index = 0; index + 1 < q; ++index) {
                packet_sizes.push_back(1103);
            }
            if (remainder == 94) {
                packet_sizes.push_back(1102);
                packet_sizes.push_back(95);
            } else {
                packet_sizes.push_back(1072);
                packet_sizes.push_back(static_cast<size_t>(31 + remainder));
            }
        } else {
            for (uint64_t index = 0; index < q; ++index) {
                packet_sizes.push_back(1103);
            }
            packet_sizes.push_back(static_cast<size_t>(remainder));
        }
        const byte_vector buffer(1072, 0x61);
        for (const size_t packet_size: packet_sizes) {
            const bool short_data = packet_size <= 93;
            const size_t data_length = short_data ? packet_size - 30 : packet_size - 31;
            const uint64_t stream_id = client.open_bidirectional();
            if (stream_id == numeric_traits<uint64_t>::max()) {
                return false;
            }
            if (client.send_stream(stream_id, false, buffer.data(), data_length, false) !=
                http3_send_result::accepted) {
                return false;
            }
        }
        return client.cwnd() - client.bytes_in_flight() == target;
    }
} // namespace

TEST(QuicUdpHandshakeTest, AckTrackerKeepsMaximumRangeAtCapacityBoundary) {
    quic_ack_tracker tracker;
    for (uint64_t packet_number = 0; packet_number < 63; ++packet_number) {
        tracker.receive(packet_number * 2);
    }
    ASSERT_EQ(tracker.ranges().size(), 63u);
    tracker.receive(1000);
    EXPECT_EQ(tracker.ranges().size(), 64u);
    EXPECT_EQ(tracker.ranges().front().largest, 1000u);
}

TEST(QuicUdpHandshakeTest, SendQueueCapacityBoundaryDropsExtraQueuedPacket) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.auto_ack = false;
    options.parameters.max_ack_delay = milliseconds(16383);
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    ASSERT_TRUE(wait_condition([&] { return client->bytes_in_flight() == 0; }, milliseconds(2000)));
    ASSERT_TRUE(reduce_client_available(*client, 128));
    const auto application_acks = [&] {
        size_t count = 0;
        for (const raw_peer_packet& packet: server.received_frames()) {
            if (packet.space != quic_packet_space::application) {
                continue;
            }
            for (const quic_frame& frame: packet.frames) {
                if (frame.type == quic_frame_type::ack) {
                    ++count;
                }
            }
        }
        return count;
    };
    ASSERT_TRUE(wait_condition([&] { return application_acks() > 0; }, milliseconds(2000)));
    server.clear_received();
    quic_frame challenge;
    challenge.type = quic_frame_type::path_challenge;
    challenge.data = byte_vector(8, 0x63);
    size_t sent_challenges = 0;
    while (sent_challenges < 513) {
        const size_t batch = min<size_t>(8, 513 - sent_challenges);
        for (size_t index = 0; index < batch; ++index) {
            server.send_frames({challenge});
        }
        sent_challenges += batch;
        ASSERT_TRUE(wait_condition([&] { return application_acks() >= sent_challenges; }, milliseconds(5000)));
    }
    uint64_t largest_client_packet = 0;
    for (const raw_peer_packet& packet: server.received_frames()) {
        if (packet.space == quic_packet_space::application) {
            largest_client_packet = max(largest_client_packet, packet.packet_number);
        }
    }
    quic_frame ack;
    ack.type = quic_frame_type::ack;
    ack.largest_acknowledged = largest_client_packet;
    ack.ack_ranges = {quic_ack_range{0, largest_client_packet}};
    server.send_frames({ack});
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::path_response) >= 512; },
                               milliseconds(2000)));
    EXPECT_FALSE(wait_condition([&] { return received_frame_count(server, quic_frame_type::path_response) > 512; },
                                milliseconds(500)));
}


TEST(QuicUdpHandshakeTest, FlushQueueSendsAtExactCongestionBudgetBoundary) {
    string cert;
    string key;
    if (!load_identity(cert, key)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    auto options = server_options(cert, key);
    options.auto_ack = false;
    options.parameters.max_ack_delay = milliseconds(16383);
    raw_quic_server server(move(options));
    auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
    ASSERT_NE(client, nullptr);
    ASSERT_TRUE(wait_condition([&] { return client->bytes_in_flight() == 0; }, milliseconds(2000)));
    const auto application_ack_count = [&] {
        size_t count = 0;
        for (const raw_peer_packet& packet: server.received_frames()) {
            if (packet.space != quic_packet_space::application) {
                continue;
            }
            for (const quic_frame& frame: packet.frames) {
                if (frame.type == quic_frame_type::ack) {
                    ++count;
                }
            }
        }
        return count;
    };
    ASSERT_TRUE(wait_condition([&] { return application_ack_count() > 0; }, milliseconds(2000)));
    server.clear_received();
    const byte_t low_value = 0x61;
    const uint64_t low_stream = client->open_bidirectional();
    ASSERT_NE(low_stream, numeric_traits<uint64_t>::max());
    ASSERT_EQ(client->send_stream(low_stream, false, &low_value, 1, false), http3_send_result::accepted);
    server.send_frames({ping_frame()});
    server.send_frames({ping_frame()});
    ASSERT_TRUE(wait_condition([&] { return application_ack_count() >= 2; }, milliseconds(2000)));
    const byte_t high_value = 0x62;
    const uint64_t high_stream = client->open_bidirectional();
    ASSERT_NE(high_stream, numeric_traits<uint64_t>::max());
    ASSERT_EQ(client->send_stream(high_stream, false, &high_value, 1, false), http3_send_result::accepted);
    uint64_t high_packet = 0;
    ASSERT_TRUE(wait_condition(
            [&] {
                for (const raw_peer_packet& packet: server.received_frames()) {
                    for (const quic_frame& frame: packet.frames) {
                        if (frame.type == quic_frame_type::stream && frame.stream_id == high_stream) {
                            high_packet = packet.packet_number;
                            return true;
                        }
                    }
                }
                return false;
            },
            milliseconds(2000)));
    quic_frame challenge;
    challenge.type = quic_frame_type::path_challenge;
    challenge.data = byte_vector(8, 0x63);
    server.send_frames({challenge});
    uint64_t early_response = 0;
    ASSERT_TRUE(wait_condition(
            [&] {
                for (const raw_peer_packet& packet: server.received_frames()) {
                    for (const quic_frame& frame: packet.frames) {
                        if (frame.type == quic_frame_type::path_response) {
                            early_response = packet.packet_number;
                            return true;
                        }
                    }
                }
                return false;
            },
            milliseconds(2000)));
    const uint64_t retransmissions_before = client->retransmitted_packets();
    quic_frame high_ack;
    high_ack.type = quic_frame_type::ack;
    high_ack.largest_acknowledged = high_packet;
    high_ack.ack_ranges = {quic_ack_range{high_packet, high_packet}};
    server.send_frames({high_ack});
    ASSERT_TRUE(wait_condition([&] { return client->retransmitted_packets() > retransmissions_before; },
                               milliseconds(2000)));
    ASSERT_TRUE(reduce_client_available(*client, 101));
    server.send_frames({challenge});
    this_thread::sleep_for(milliseconds(20));
    quic_frame response_ack;
    response_ack.type = quic_frame_type::ack;
    response_ack.largest_acknowledged = early_response;
    response_ack.ack_ranges = {quic_ack_range{early_response, early_response}};
    server.send_frames({response_ack});
    ASSERT_TRUE(wait_condition([&] { return received_frame_count(server, quic_frame_type::path_response) >= 2; },
                               milliseconds(1000)));
}

TEST(QuicUdpReceiveLimitsTest, QueuedUnidirectionalFinDeliveredAfterStreamReclaimed) {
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

    const auto stream_id = client->open_unidirectional();
    ASSERT_NE(stream_id, numeric_traits<uint64_t>::max());
    const string payload = "\x00\x04\x00";
    ASSERT_EQ(
            client->send_stream(stream_id, true, reinterpret_cast<const byte_t*>(payload.data()), payload.size(), true),
            http3_send_result::accepted);
    ASSERT_TRUE(wait_settled(client));

    this_thread::sleep_for_ms(50);
    string received;
    bool finished = false;
    accepted->set_receive_handler(
            [&](const uint64_t id, const bool, const byte_t* data, const size_t size, const bool fin) {
                if (id == stream_id) {
                    received.append(reinterpret_cast<const char*>(data), size);
                    finished = finished || fin;
                }
            });
    EXPECT_EQ(received, payload);
    EXPECT_TRUE(finished);
    accepted->set_receive_handler({});
}
