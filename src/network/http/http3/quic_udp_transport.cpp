#include <NeForce/network/http/http3/quic_udp_transport.hpp>
#include <NeForce/network/http/http3/quic_packet_protection.hpp>
#include <NeForce/network/http/http3/quic_protocol.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr size_t crypto_chunk = 900;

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

    vector<quic_frame> decode_payload(const byte_vector& payload) {
        try {
            return quic_decode_frames(const_byte_view(payload.data(), payload.size()));
        } catch (...) {
            return {};
        }
    }

    byte_vector crypto_payload(const byte_vector& data, const byte_size offset) {
        quic_frame frame;
        frame.type = quic_frame_type::crypto;
        frame.offset = offset;
        frame.data = data;
        return quic_encode_frame(frame);
    }
} // namespace


struct quic_udp_transport::impl {
    udp_socket socket;
    ip_address peer;
    bool client = false;
    bool connected = false;
    bool socket_connected = false;
    byte_vector dcid;
    byte_vector scid;
    quic_packet_keys initial_send;
    quic_packet_keys initial_receive;
    quic_packet_keys handshake_send;
    quic_packet_keys handshake_receive;
    quic_packet_keys application_send;
    quic_packet_keys application_receive;
    unique_ptr<quic_tls13_client> tls_client;
    unique_ptr<quic_tls13_server> tls_server;
    uint64_t initial_pn = 0;
    uint64_t handshake_pn = 0;
    uint64_t application_pn = 0;
    uint64_t next_bidi = 0;
    uint64_t next_uni = 2;
    flat_unordered_map<uint64_t, byte_size> send_offsets;
    flat_unordered_map<uint64_t, uint64_t> crypto_receive_offsets;
    receive_handler handler;
    mutex send_mutex;
    mutex handler_mutex;
    thread reader;
    atomic<bool> stop{false};

    ~impl() { stop_reader(); }

    void stop_reader() {
        stop = true;
        if (reader.joinable()) {
            reader.join();
        }
    }

    bool send_datagram(const byte_vector& bytes) {
        try {
            if (socket_connected) {
                socket.send(memory_view<const char>(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
            } else {
                socket.send_to(memory_view<const char>(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                               peer);
            }
            return true;
        } catch (...) {
            return false;
        }
    }

    bool send_packet(const quic_packet_keys& keys, const bool long_header, const uint8_t long_type,
                     const byte_vector& payload) {
        lock<mutex> lock(send_mutex);
        uint64_t& pn = long_header ? (long_type == 0 ? initial_pn : handshake_pn) : application_pn;
        byte_vector actual_payload = payload;
        if (long_header && long_type == 0 && actual_payload.size() < 1100) {
            actual_payload.resize(1100, 0);
        }
        const byte_vector packet = quic_protect_packet(keys, long_header, long_type, dcid, scid, pn++, actual_payload);
        return !packet.empty() && send_datagram(packet);
    }

    bool send_crypto(const bool handshake, const byte_vector& data) {
        size_t offset = 0;
        while (offset < data.size()) {
            const size_t chunk = min(crypto_chunk, data.size() - offset);
            byte_vector part(data.begin() + static_cast<ptrdiff_t>(offset),
                             data.begin() + static_cast<ptrdiff_t>(offset + chunk));
            const byte_vector payload = crypto_payload(part, byte_size{offset});
            if (!send_packet(handshake ? handshake_send : initial_send, true, handshake ? 2 : 0, payload)) {
                return false;
            }
            offset += chunk;
        }
        return true;
    }

    bool receive_datagram(byte_vector& packet, ip_address* from = nullptr) {
        byte_t buffer[65536] = {};
        try {
            if (from != nullptr) {
                auto result = socket.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
                if (result.first <= 0) {
                    return false;
                }
                packet.assign(buffer, buffer + result.first);
                *from = result.second;
                return true;
            }
            const auto bytes = socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
            if (bytes <= 0) {
                return false;
            }
            packet.assign(buffer, buffer + bytes);
            return true;
        } catch (...) {
            return false;
        }
    }

    void handle_application_packet(const byte_vector& packet) {
        bool long_header = true;
        uint8_t long_type = 0;
        byte_vector parsed_dcid;
        byte_vector parsed_scid;
        uint64_t pn = 0;
        byte_vector payload;
        if (!quic_unprotect_packet(application_receive, const_byte_view(packet.data(), packet.size()), long_header,
                                   long_type, parsed_dcid, parsed_scid, pn, payload)) {
            return;
        }
        const auto frames = decode_payload(payload);
        for (const auto& frame: frames) {
            if (frame.type == quic_frame_type::stream && handler) {
                handler(frame.stream_id, false, frame.data.data(), frame.data.size(), frame.fin);
            } else if (frame.type == quic_frame_type::path_challenge) {
                quic_frame response;
                response.type = quic_frame_type::path_response;
                response.data = frame.data;
                const auto bytes = quic_encode_frame(response);
                send_packet(application_send, false, 0, bytes);
            }
        }
    }

    void reader_loop() {
        while (!stop) {
            byte_vector packet;
            ip_address from;
            if (!receive_datagram(packet, &from)) {
                continue;
            }
            if (!client) {
                peer = from;
            }
            if (!packet.empty() && (packet[0] & 0x80) == 0) {
                handle_application_packet(packet);
            }
        }
    }
};

quic_udp_transport::quic_udp_transport() :
impl_(make_unique<impl>()) {}

quic_udp_transport::~quic_udp_transport() = default;

bool quic_udp_transport::connected() const noexcept { return impl_ != nullptr && impl_->connected; }

void quic_udp_transport::set_receive_handler(receive_handler handler) {
    lock<mutex> lock(impl_->handler_mutex);
    impl_->handler = move(handler);
}

uint64_t quic_udp_transport::open_bidirectional() {
    const uint64_t id = impl_->next_bidi;
    impl_->next_bidi += 4;
    return id;
}

uint64_t quic_udp_transport::open_unidirectional() {
    const uint64_t id = impl_->next_uni;
    impl_->next_uni += 4;
    return id;
}

void quic_udp_transport::send_stream(const uint64_t stream_id, const bool /*unidirectional*/, const byte_t* data,
                                     const size_t len, const bool fin) {
    quic_frame frame;
    frame.type = quic_frame_type::stream;
    frame.stream_id = stream_id;
    frame.offset = impl_->send_offsets[stream_id];
    frame.has_offset = !frame.offset.is_zero();
    frame.has_length = true;
    frame.fin = fin;
    if (data != nullptr && len > 0) {
        frame.data.assign(data, data + len);
    }
    impl_->send_offsets[stream_id] += byte_size{len};
    const auto payload = quic_encode_frame(frame);
    impl_->send_packet(impl_->application_send, false, 0, payload);
}

bool quic_udp_transport::migrate(const uint16_t new_port) {
    try {
        impl_->stop = true;
        if (impl_->reader.joinable()) {
            impl_->reader.join();
        }
        udp_socket replacement;
        replacement.open(ip_family::inet4);
        replacement.set_receive_timeout(milliseconds(100));
        replacement.bind(ip_address::parse("0.0.0.0", ports(new_port)).value());
        replacement.connect(impl_->peer);
        {
            lock<mutex> lock(impl_->send_mutex);
            impl_->socket = move(replacement);
            impl_->connected = true;
            impl_->socket_connected = true;
        }
        impl_->stop = false;
        impl_->reader = thread([state = impl_.get()] { state->reader_loop(); });

        quic_frame challenge;
        challenge.type = quic_frame_type::path_challenge;
        challenge.data.assign(8, 0x42);
        impl_->send_packet(impl_->application_send, false, 0, quic_encode_frame(challenge));
        return true;
    } catch (...) {
        impl_->stop = false;
        return false;
    }
}

shared_ptr<quic_udp_transport> quic_udp_client::connect(const string& host, uint16_t port, bool verify_peer,
                                                        milliseconds timeout) {
    auto transport = make_shared<quic_udp_transport>();
    auto& state = *transport->impl_;
    state.client = true;
    state.dcid = {0x83, 0x94, 0xc8, 0xf0, 0x3e, 0x51, 0x57, 0x08};
    state.scid = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    state.peer = ip_address::parse(host, ports(port)).value();
    quic_derive_initial_keys(state.dcid, state.initial_send, state.initial_receive);
    quic_tls13_config config;
    config.verify_peer = verify_peer;
    config.server_name = host;
    if (verify_peer) {
        static_cast<void>(config.trust_store.load_default_paths());
    }
    state.tls_client = make_unique<quic_tls13_client>(config);
    try {
        state.socket.open(ip_family::inet4);
        state.socket.set_receive_timeout(milliseconds(100));
        state.socket.connect(state.peer);
        state.connected = true;
        state.socket_connected = true;
    } catch (...) {
        return {};
    }

    const byte_vector client_hello = state.tls_client->make_client_hello();
    if (!state.send_crypto(false, client_hello)) {
        return {};
    }
    const auto deadline = steady_clock::now() + milliseconds(timeout.count());
    byte_vector server_hello;
    byte_vector flight;
    bool application_ready = false;
    while (steady_clock::now() < deadline && !application_ready) {
        byte_vector packet;
        if (!state.receive_datagram(packet)) {
            continue;
        }
        bool long_header = false;
        uint8_t type = 0;
        byte_vector dcid;
        byte_vector scid;
        uint64_t pn = 0;
        byte_vector payload;
        const quic_packet_keys& receive_keys =
                packet.size() > 1 && (packet[0] & 0x30) == 0x20 ? state.handshake_receive : state.initial_receive;
        if (!quic_unprotect_packet(receive_keys, const_byte_view(packet.data(), packet.size()), long_header, type, dcid,
                                   scid, pn, payload)) {
            continue;
        }
        type = static_cast<uint8_t>((packet[0] >> 4) & 0x03);
        for (const auto& frame: decode_payload(payload)) {
            if (frame.type != quic_frame_type::crypto) {
                continue;
            }
            if (type == 0) {
                server_hello.insert(server_hello.end(), frame.data.begin(), frame.data.end());
            } else {
                flight.insert(flight.end(), frame.data.begin(), frame.data.end());
            }
        }
        if (!state.tls_client->hello_complete() && !server_hello.empty()) {
            state.tls_client->accept_server_hello(
                    string_view(reinterpret_cast<const char*>(server_hello.data()), server_hello.size()));
            state.handshake_send = state.tls_client->client_handshake_keys();
            state.handshake_receive = state.tls_client->server_handshake_keys();
        }
        if (state.tls_client->hello_complete() && !flight.empty() && !state.tls_client->complete()) {
            byte_vector client_finished;
            if (state.tls_client->accept_server_flight(
                        string_view(reinterpret_cast<const char*>(flight.data()), flight.size()), client_finished)) {
                state.send_crypto(true, client_finished);
                state.application_send = state.tls_client->client_application_keys();
                state.application_receive = state.tls_client->server_application_keys();
                application_ready = true;
            }
        }
    }
    if (!application_ready) {
        return {};
    }
    state.reader = thread([&state] { state.reader_loop(); });
    return transport;
}

struct quic_udp_server::impl {
    udp_socket socket;
    uint16_t port = 0;
    string certificate_pem;
    string private_key_pem;
};

quic_udp_server::quic_udp_server(uint16_t port, string certificate_pem, string private_key_pem) :
impl_(new impl) {
    impl_->certificate_pem = move(certificate_pem);
    impl_->private_key_pem = move(private_key_pem);
    impl_->socket.open(ip_family::inet4);
    impl_->socket.set_receive_timeout(milliseconds(100));
    impl_->socket.bind(ip_address::parse("127.0.0.1", ports(port)).value());
    impl_->port = impl_->socket.local_endpoint().value().port().value();
}

quic_udp_server::~quic_udp_server() = default;

uint16_t quic_udp_server::port() const noexcept { return impl_->port; }

shared_ptr<quic_udp_transport> quic_udp_server::accept(milliseconds timeout) {
    byte_t buffer[65536] = {};
    byte_vector initial_packet;
    ip_address client_address;
    const auto deadline = steady_clock::now() + milliseconds(timeout.count());
    while (steady_clock::now() < deadline) {
        try {
            auto result =
                    impl_->socket.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
            if (result.first > 0) {
                initial_packet.assign(buffer, buffer + result.first);
                client_address = result.second;
                break;
            }
        } catch (...) {
            continue;
        }
    }
    if (initial_packet.empty()) {
        return {};
    }

    auto transport = make_shared<quic_udp_transport>();
    auto& state = *transport->impl_;
    state.socket = move(impl_->socket);
    state.client = false;
    state.dcid = extract_dcid(const_byte_view(initial_packet.data(), initial_packet.size()));
    state.scid = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff, 0x00, 0x11};
    state.peer = client_address;
    quic_packet_keys client_initial;
    quic_packet_keys server_initial;
    quic_derive_initial_keys(state.dcid, client_initial, server_initial);
    state.initial_receive = client_initial;
    state.initial_send = server_initial;

    quic_tls13_config config;
    config.certificate_pem = impl_->certificate_pem;
    config.private_key_pem = impl_->private_key_pem;
    state.tls_server = make_unique<quic_tls13_server>(config);

    byte_vector payload;
    bool long_header = true;
    uint8_t type = 0;
    byte_vector dcid;
    byte_vector scid;
    uint64_t pn = 0;
    if (!quic_unprotect_packet(client_initial, const_byte_view(initial_packet.data(), initial_packet.size()),
                               long_header, type, dcid, scid, pn, payload)) {
        return {};
    }
    byte_vector client_hello;
    for (const auto& frame: decode_payload(payload)) {
        if (frame.type == quic_frame_type::crypto) {
            client_hello.insert(client_hello.end(), frame.data.begin(), frame.data.end());
        }
    }
    if (client_hello.empty()) {
        return {};
    }
    byte_vector server_hello;
    byte_vector flight;
    if (!state.tls_server->accept_client_hello(
                string_view(reinterpret_cast<const char*>(client_hello.data()), client_hello.size()), server_hello,
                flight)) {
        return {};
    }
    state.handshake_send = state.tls_server->server_handshake_keys();
    state.handshake_receive = state.tls_server->client_handshake_keys();
    const bool sent_hello = state.send_crypto(false, server_hello);
    const bool sent_flight = state.send_crypto(true, flight);

    const auto read_deadline = steady_clock::now() + milliseconds(timeout.count());
    while (steady_clock::now() < read_deadline) {
        byte_vector packet;
        if (!state.receive_datagram(packet)) {
            continue;
        }
        if (!quic_unprotect_packet(state.handshake_receive, const_byte_view(packet.data(), packet.size()), long_header,
                                   type, dcid, scid, pn, payload)) {
            continue;
        }
        byte_vector finished;
        for (const auto& frame: decode_payload(payload)) {
            if (frame.type == quic_frame_type::crypto) {
                finished.insert(finished.end(), frame.data.begin(), frame.data.end());
            }
        }
        if (!finished.empty() && state.tls_server->accept_client_finished(string_view(
                                         reinterpret_cast<const char*>(finished.data()), finished.size()))) {
            state.application_send = state.tls_server->server_application_keys();
            state.application_receive = state.tls_server->client_application_keys();
            state.connected = true;
            state.reader = thread([&state] { state.reader_loop(); });
            return transport;
        }
    }
    return {};
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
