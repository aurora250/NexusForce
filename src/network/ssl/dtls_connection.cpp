#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/network/socket_base.hpp>
#include "dtls_connection.hpp"
#include "dtls_io.hpp"
#include "ssl_revocation.hpp"
#include "ssl_internal.hpp"
#include "tls_crypto.hpp"
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <winsock2.h>
#else
#    include <sys/select.h>
#    include <sys/socket.h>
#    include <cerrno>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    using inner::contains_string;
    using inner::contains_suite;
    using inner::dtls10_version;
    using inner::dtls_datagram_buffer_size;
    using inner::dtls_max_pending_buffer;
    using inner::dtls_max_pending_records;
    using inner::dtls_suites;
    using inner::ec_point_formats_allow_uncompressed;
    using inner::extension_alpn;
    using inner::extension_ec_point_formats;
    using inner::extension_extended_master_secret;
    using inner::extension_renegotiation_info;
    using inner::extension_server_name;
    using inner::extension_session_ticket;
    using inner::extension_signature_algorithms;
    using inner::extension_supported_groups;
    using inner::extension_supported_versions;
    using inner::find_extension;
    using inner::handshake_certificate;
    using inner::handshake_certificate_request;
    using inner::handshake_certificate_verify;
    using inner::handshake_client_hello;
    using inner::handshake_client_key_exchange;
    using inner::handshake_finished;
    using inner::handshake_hello_request;
    using inner::handshake_hello_verify_request;
    using inner::handshake_server_hello;
    using inner::handshake_server_hello_done;
    using inner::handshake_server_key_exchange;
    using inner::has_extension;
    using inner::hash_for_suite;
    using inner::is_dtls_suite;
    using inner::is_transient_datagram_error;
    using inner::last_datagram_error;
    using inner::make_certificate12;
    using inner::make_extension;
    using inner::preferred_tls12_signature_code;
    using inner::random_fill;
    using inner::signature_from_code;

    constexpr size_t dtls_fixed_iv_size = 4;

    struct client_hello_info {
        uint16_t version{0};
        const_byte_view random;
        const_byte_view session_id;
        const_byte_view cookie;
        const_byte_view suites;
        const_byte_view compression;
        const_byte_view extensions;
    };

    bool parse_client_hello(const const_byte_view body, client_hello_info& info) {
        byte_reader input(body);
        const optional<uint16_t> version = input.read_be16();
        const optional<const_byte_view> random = input.read_bytes(32);
        const optional<uint8_t> session_length = input.read_u8();
        if (!version || !random || !session_length) {
            return false;
        }
        const optional<const_byte_view> session_id = input.read_bytes(*session_length);
        const optional<uint8_t> cookie_length = input.read_u8();
        if (!session_id || !cookie_length) {
            return false;
        }
        const optional<const_byte_view> cookie = input.read_bytes(*cookie_length);
        const optional<uint16_t> suites_length = input.read_be16();
        if (!cookie || !suites_length) {
            return false;
        }
        const optional<const_byte_view> suites = input.read_bytes(*suites_length);
        const optional<uint8_t> compression_length = input.read_u8();
        if (!suites || !compression_length) {
            return false;
        }
        const optional<const_byte_view> compression = input.read_bytes(*compression_length);
        const optional<uint16_t> extensions_length = input.read_be16();
        if (!compression || !extensions_length) {
            return false;
        }
        const optional<const_byte_view> extensions = input.read_bytes(*extensions_length);
        if (!extensions) {
            return false;
        }
        info.version = *version;
        info.random = *random;
        info.session_id = *session_id;
        info.cookie = *cookie;
        info.suites = *suites;
        info.compression = *compression;
        info.extensions = *extensions;
        return true;
    }

    bool derive_traffic_keys(const tls_cipher_suite suite, const byte_vector& master, const byte_vector& client_random,
                             const byte_vector& server_random, dtls_traffic_keys& client_keys,
                             dtls_traffic_keys& server_keys) {
        const tls_cipher_traits traits = cipher_traits(suite);
        if (traits.key_length == 0) {
            return false;
        }
        byte_vector seed;
        byte_writer seed_writer(seed);
        seed_writer.write_bytes(server_random);
        seed_writer.write_bytes(client_random);
        const byte_vector block = tls12_prf(hash_for_suite(suite), master.view(), "key expansion", seed.view(),
                                            traits.key_length * 2 + dtls_fixed_iv_size * 2);
        client_keys = dtls_traffic_keys();
        server_keys = dtls_traffic_keys();
        client_keys.suite = suite;
        server_keys.suite = suite;
        size_t offset = 0;
        client_keys.key.assign(block.begin(),
                               block.begin() + static_cast<byte_vector::difference_type>(offset + traits.key_length));
        offset += traits.key_length;
        server_keys.key.assign(block.begin() + static_cast<byte_vector::difference_type>(offset),
                               block.begin() + static_cast<byte_vector::difference_type>(offset + traits.key_length));
        offset += traits.key_length;
        client_keys.iv.assign(block.begin() + static_cast<byte_vector::difference_type>(offset),
                              block.begin() + static_cast<byte_vector::difference_type>(offset + dtls_fixed_iv_size));
        offset += dtls_fixed_iv_size;
        server_keys.iv.assign(block.begin() + static_cast<byte_vector::difference_type>(offset),
                              block.begin() + static_cast<byte_vector::difference_type>(offset + dtls_fixed_iv_size));
        return client_keys.key.size() == traits.key_length && server_keys.key.size() == traits.key_length;
    }
} // namespace


ssl_context::ssl_context::dtls_connection::dtls_connection(shared_ptr<tls_context_config> config,
                                                           const native_fd_type fd) :
config_(move(config)),
fd_(fd) {
    plain_read_.init_plaintext(0);
    plain_write_.init_plaintext(0);
}

void ssl_context::dtls_connection::reset(shared_ptr<tls_context_config> config, const native_fd_type fd) {
    config_ = move(config);
    fd_ = fd;
    is_server_ = false;
    established_ = false;
    peer_verified_ = false;
    version_ = tls_version::tls_1_2;
    suite_ = tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256;
    sni_hostname_.clear();
    peer_identity_.clear();
    alpn_.clear();
    last_error_.clear();
    peer_chain_.clear();
    requested_chain_.clear();
    transcript_.clear();
    read_buffer_.clear();
    client_random_.clear();
    server_random_.clear();
    cookie_.clear();
    master_secret_.clear();
    client_verify_data_.clear();
    server_verify_data_.clear();
    plain_read_.init_plaintext(0);
    plain_write_.init_plaintext(0);
    secure_read_.reset();
    secure_write_.reset();
    read_keys_ready_ = false;
    write_keys_ready_ = false;
    peer_ccs_received_ = false;
    pending_secure_records_.clear();
    pending_secure_buffer_bytes_ = 0;
    reassembler_.reset();
    next_send_sequence_ = 0;
    flight_.clear();
    flight_active_ = false;
    flight_timed_ = false;
    awaiting_response_ = false;
    last_resend_ = 0;
    retransmit_count_ = 0;
    flight_deadline_ = 0;
    client_cert_requested_ = false;
    client_certificate_sent_ = false;
    extended_master_secret_ = false;
    close_notify_received_ = false;
    close_notify_sent_ = false;
}

void ssl_context::dtls_connection::set_sni_hostname(const string& hostname) { sni_hostname_ = hostname; }

void ssl_context::dtls_connection::set_peer_identity(const string& identity) { peer_identity_ = identity; }

void ssl_context::dtls_connection::set_retransmit_timeout(const milliseconds ms) {
    retransmit_initial_ = ms.count() == 0 ? 1 : ms;
}

void ssl_context::dtls_connection::set_max_retransmissions(const size_t count) { max_retransmissions_ = count; }

void ssl_context::dtls_connection::set_fragment_size(const size_t size) {
    fragment_size_ =
            size == 0 ? 1024 : (size > dtls_max_record_size.bytes() - 12 ? dtls_max_record_size.bytes() - 12 : size);
}

void ssl_context::dtls_connection::set_handshake_timeout(const milliseconds ms) {
    handshake_timeout_ = ms.count() == 0 ? 1 : ms;
}

bool ssl_context::dtls_connection::fail(const string_view message) {
    if (last_error_.empty()) {
        last_error_ = message;
    }
    return false;
}

bool ssl_context::dtls_connection::is_valid() const noexcept { return config_ != nullptr && fd_ >= 0; }

bool ssl_context::dtls_connection::is_established() const noexcept { return established_; }

const string& ssl_context::dtls_connection::last_error() const noexcept { return last_error_; }

void* ssl_context::dtls_connection::native_handle() noexcept { return this; }

int ssl_context::dtls_connection::pending() const noexcept { return static_cast<int>(read_buffer_.size()); }

x509_cert ssl_context::dtls_connection::peer_certificate() const {
    if (!peer_chain_.empty()) {
        return peer_chain_.front();
    }
    if (!requested_chain_.empty()) {
        return requested_chain_.front();
    }
    return x509_cert();
}

bool ssl_context::dtls_connection::verify_peer() const noexcept { return peer_verified_; }

string ssl_context::dtls_connection::cipher_name() const { return string(cipher_suite_name(suite_)); }

string ssl_context::dtls_connection::version_name() const { return string("DTLSv1.2"); }

tls_version ssl_context::dtls_connection::protocol_version() const noexcept { return tls_version::tls_1_2; }

string ssl_context::dtls_connection::alpn_negotiated() const { return alpn_; }

bool ssl_context::dtls_connection::session_reused() const noexcept { return false; }

bool ssl_context::dtls_connection::session_resumable() const noexcept { return false; }

shared_ptr<tls_session> ssl_context::dtls_connection::session() const { return shared_ptr<tls_session>(); }

void ssl_context::dtls_connection::poll_session_tickets() {}

bool ssl_context::dtls_connection::send_datagram(const byte_vector& datagram, const bool transient_ok) {
    if (datagram.empty()) {
        return fail("empty DTLS datagram");
    }
    const auto sent = ::send(fd_, reinterpret_cast<const char*>(datagram.data()), static_cast<int>(datagram.size()), 0);
    if (sent < 0) {
        if (transient_ok && is_transient_datagram_error(last_datagram_error())) {
            // The datagram is lost; DTLS retransmission is responsible for recovery.
            return true;
        }
        return fail("send failed");
    }
    return true;
}

int ssl_context::dtls_connection::wait_datagram(byte_vector& datagram, const milliseconds timeout) {
    const milliseconds deadline = steady_clock::now_milliseconds() + timeout;
    while (true) {
        const milliseconds remaining = deadline - steady_clock::now_milliseconds();
        if (remaining.count() <= 0) {
            return 0;
        }
        ::fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(fd_, &read_set);
        ::timeval select_timeout{};
        select_timeout.tv_sec = static_cast<long>(remaining.count() / 1000);
        select_timeout.tv_usec = static_cast<long>((remaining.count() % 1000) * 1000);
        const int ready = ::select(fd_ + 1, &read_set, nullptr, nullptr, &select_timeout);
        if (ready == 0) {
            return 0;
        }
        if (ready < 0) {
            if (is_transient_datagram_error(last_datagram_error())) {
                continue;
            }
            (void) fail("select failed");
            return -1;
        }
        byte_t buffer[dtls_datagram_buffer_size];
        const ssize_t received = ::recv(fd_, reinterpret_cast<char*>(buffer), static_cast<int>(sizeof(buffer)), 0);
        if (received < 0) {
            if (is_transient_datagram_error(last_datagram_error())) {
                // A stray ICMP error (e.g. ECONNREFUSED) must not tear the handshake down.
                continue;
            }
            (void) fail("recv failed");
            return -1;
        }
        if (received == 0) {
            continue;
        }
        datagram.assign(buffer, buffer + received);
        return 1;
    }
}

bool ssl_context::dtls_connection::send_alert(const uint8_t level, const uint8_t description) noexcept {
    try {
        const byte_t alert[2] = {level, description};
        dtls_record_layer& layer = write_keys_ready_ ? secure_write_ : plain_write_;
        const byte_vector sealed = layer.seal(tls_content_type::alert, const_byte_view(alert, 2));
        if (sealed.empty()) {
            return false;
        }
        return send_datagram(sealed);
    } catch (...) {
        return false;
    }
}

void ssl_context::dtls_connection::begin_flight() { flight_.clear(); }

void ssl_context::dtls_connection::add_record(const tls_content_type type, const uint16_t epoch,
                                              const const_byte_view payload) {
    flight_record record;
    record.type = type;
    record.epoch = epoch;
    record.payload.assign(payload);
    flight_.push_back(move(record));
}

void ssl_context::dtls_connection::add_handshake(const uint8_t type, const const_byte_view body, const bool encrypted,
                                                 const bool hash_transcript) {
    const uint16_t sequence = next_send_sequence_++;
    const byte_vector canonical = dtls_serialize_handshake(type, sequence, body);
    if (hash_transcript) {
        transcript_.insert(transcript_.end(), canonical);
    }
    const uint16_t epoch = encrypted ? static_cast<uint16_t>(1) : static_cast<uint16_t>(0);
    size_t fragment = fragment_size_ == 0 ? 1024 : fragment_size_;
    fragment = min(fragment, static_cast<size_t>(dtls_max_record_size.bytes() - 12));
    if (body.empty()) {
        add_record(tls_content_type::handshake, epoch, canonical.view());
        return;
    }
    for (size_t offset = 0; offset < body.size(); offset += fragment) {
        const size_t remaining = body.size() - offset;
        const size_t length = remaining < fragment ? remaining : fragment;
        const byte_vector fragment_bytes = dtls_serialize_fragment(type, sequence, body, offset, length);
        add_record(tls_content_type::handshake, epoch, fragment_bytes.view());
    }
}

bool ssl_context::dtls_connection::send_flight(const bool timed) {
    for (const flight_record& record: flight_) {
        dtls_record_layer& layer = record.epoch == 0 ? plain_write_ : secure_write_;
        if (record.epoch == 1 && !write_keys_ready_) {
            return fail("DTLS write keys are not ready");
        }
        const byte_vector sealed = layer.seal(record.type, record.payload.view());
        if (sealed.empty() || !send_datagram(sealed)) {
            return fail("failed to send DTLS flight");
        }
    }
    flight_active_ = true;
    flight_timed_ = timed;
    awaiting_response_ = true;
    last_resend_ = steady_clock::now_milliseconds();
    retransmit_count_ = 0;
    flight_deadline_ = last_resend_ + retransmit_initial_;
    return true;
}

bool ssl_context::dtls_connection::resend_flight() {
    for (const flight_record& record: flight_) {
        dtls_record_layer& layer = record.epoch == 0 ? plain_write_ : secure_write_;
        if (record.epoch == 1 && !write_keys_ready_) {
            return fail("DTLS write keys are not ready");
        }
        const byte_vector sealed = layer.seal(record.type, record.payload.view());
        if (sealed.empty() || !send_datagram(sealed, true)) {
            return fail("failed to retransmit DTLS flight");
        }
    }
    return true;
}

bool ssl_context::dtls_connection::retransmit_flight() {
    if (flight_.empty()) {
        return true;
    }
    if (retransmit_count_ >= max_retransmissions_) {
        return fail("DTLS handshake retransmission limit reached");
    }
    ++retransmit_count_;
    if (!resend_flight()) {
        return false;
    }
    milliseconds timeout = retransmit_initial_;
    for (size_t index = 0; index < retransmit_count_ && timeout < retransmit_max_; ++index) {
        timeout = timeout > retransmit_max_ / 2 ? retransmit_max_ : timeout * 2;
    }
    flight_active_ = true;
    awaiting_response_ = true;
    last_resend_ = steady_clock::now_milliseconds();
    flight_deadline_ = last_resend_ + timeout;
    return true;
}

bool ssl_context::dtls_connection::respond_to_duplicate() {
    if (!awaiting_response_ || flight_.empty()) {
        return true;
    }
    const milliseconds now = steady_clock::now_milliseconds();
    if (now - last_resend_ < retransmit_initial_) {
        return true;
    }
    if (!resend_flight()) {
        return false;
    }
    last_resend_ = now;
    return true;
}

void ssl_context::dtls_connection::cancel_flight() noexcept { flight_active_ = false; }

void ssl_context::dtls_connection::rearm_flight() noexcept {
    if (flight_.empty() || !flight_timed_) {
        return;
    }
    const milliseconds now = steady_clock::now_milliseconds();
    flight_active_ = true;
    awaiting_response_ = true;
    if (flight_deadline_ <= now) {
        last_resend_ = now;
        flight_deadline_ = now + retransmit_initial_;
    }
}

byte_vector ssl_context::dtls_connection::transcript_hash() const {
    return tls_hash_digest(suite_hash(), transcript_.view());
}

tls_hash ssl_context::dtls_connection::suite_hash() const { return hash_for_suite(suite_); }

void ssl_context::dtls_connection::append_received(const uint8_t type, const uint16_t sequence,
                                                   const const_byte_view body) {
    const byte_vector canonical = dtls_serialize_handshake(type, sequence, body);
    transcript_.insert(transcript_.end(), canonical);
}

bool ssl_context::dtls_connection::process_datagram(const const_byte_view datagram, bool& duplicate) {
    size_t offset = 0;
    while (offset < datagram.size()) {
        if (datagram.size() - offset < dtls_record_header_size) {
            return true;
        }
        const optional<dtls_record_header> parsed =
                dtls_parse_record_header(const_byte_view(datagram.data() + offset, datagram.size() - offset));
        if (!parsed) {
            return true;
        }
        const size_t record_size = dtls_record_header_size + parsed->length;
        if (offset + record_size > datagram.size()) {
            return true;
        }
        const const_byte_view raw(datagram.data() + offset, record_size);
        const const_byte_view body(datagram.data() + offset + dtls_record_header_size, parsed->length);
        offset += record_size;
        if (!process_record(*parsed, body, raw, duplicate)) {
            return false;
        }
    }
    while (read_keys_ready_ && peer_ccs_received_ && !pending_secure_records_.empty()) {
        pending_secure_buffer_bytes_ -= pending_secure_records_.front().size();
        byte_vector raw = move(pending_secure_records_.front());
        pending_secure_records_.erase(pending_secure_records_.begin());
        const optional<dtls_record_header> parsed = dtls_parse_record_header(raw.view());
        if (!parsed || raw.size() < dtls_record_header_size + parsed->length) {
            continue;
        }
        const const_byte_view body(raw.data() + dtls_record_header_size, parsed->length);
        if (!process_record(*parsed, body, raw.view(), duplicate)) {
            return false;
        }
    }
    return true;
}

bool ssl_context::dtls_connection::process_record(const dtls_record_header& header, const const_byte_view record,
                                                  const const_byte_view raw_record, bool& duplicate) {
    if (header.version != dtls12_version && header.version != dtls10_version) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("unsupported DTLS version");
    }
    if (header.length > dtls_max_ciphertext_size) {
        return true;
    }
    if (header.epoch == 1 && (!read_keys_ready_ || !peer_ccs_received_)) {
        if (pending_secure_records_.size() >= dtls_max_pending_records ||
            raw_record.size() > dtls_max_pending_buffer.bytes() ||
            pending_secure_buffer_bytes_ > dtls_max_pending_buffer.bytes() - raw_record.size()) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
            return fail("DTLS pending record limit exceeded");
        }
        pending_secure_records_.push_back(raw_record);
        pending_secure_buffer_bytes_ += raw_record.size();
        return true;
    }
    tls_content_type type = tls_content_type::application_data;
    optional<byte_vector> payload;
    if (header.epoch == 0) {
        payload = plain_read_.open(header, record, type);
    } else if (header.epoch == 1) {
        payload = secure_read_.open(header, record, type);
    } else {
        return true;
    }
    if (!payload) {
        return true;
    }
    if (type == tls_content_type::change_cipher_spec) {
        if (header.epoch != 0 || payload->size() != 1 || (*payload)[0] != 1) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
            return fail("invalid ChangeCipherSpec");
        }
        peer_ccs_received_ = true;
        return true;
    }
    return process_payload(type, *payload, duplicate);
}

bool ssl_context::dtls_connection::process_payload(const tls_content_type type, const byte_vector& payload,
                                                   bool& duplicate) {
    switch (type) {
        case tls_content_type::handshake: {
            size_t offset = 0;
            while (offset < payload.size()) {
                if (payload.size() - offset < 12) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
                    return fail("malformed DTLS handshake record");
                }
                const uint32_t fragment_length = (static_cast<uint32_t>(payload[offset + 9]) << 16) |
                                                 (static_cast<uint32_t>(payload[offset + 10]) << 8) |
                                                 payload[offset + 11];
                const size_t message_size = 12 + fragment_length;
                if (offset + message_size > payload.size()) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
                    return fail("truncated DTLS handshake fragment");
                }
                const dtls_handshake_reassembler::feed_result result =
                        reassembler_.feed(const_byte_view(payload.data() + offset, message_size));
                if (result == dtls_handshake_reassembler::feed_result::invalid) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
                    return fail("invalid DTLS handshake fragment");
                }
                if (result == dtls_handshake_reassembler::feed_result::duplicate) {
                    duplicate = true;
                }
                offset += message_size;
            }
            return true;
        }
        case tls_content_type::alert: {
            if (payload.size() != 2) {
                return true;
            }
            const uint8_t level = payload[0];
            const uint8_t description = payload[1];
            if (description == static_cast<uint8_t>(tls_alert::close_notify)) {
                close_notify_received_ = true;
                established_ = false;
                return true;
            }
            if (level == 1) {
                return true;
            }
            return fail("peer sent a fatal DTLS alert");
        }
        case tls_content_type::application_data: {
            if (!established_) {
                return true;
            }
            read_buffer_.insert(read_buffer_.end(), payload);
            return true;
        }
        default:
            return true;
    }
}

bool ssl_context::dtls_connection::wait_for_handshake_data(bool& duplicate) {
    duplicate = false;
    while (true) {
        milliseconds timeout = handshake_timeout_;
        if (flight_active_ && flight_timed_) {
            const milliseconds now = steady_clock::now_milliseconds();
            if (now >= flight_deadline_) {
                if (!retransmit_flight()) {
                    return false;
                }
                continue;
            }
            const milliseconds remaining = flight_deadline_ - now;
            timeout = remaining > handshake_timeout_ ? handshake_timeout_ : remaining;
        }
        byte_vector datagram;
        const int status = wait_datagram(datagram, timeout);
        if (status < 0) {
            return false;
        }
        if (status == 0) {
            if (flight_active_ && flight_timed_) {
                continue;
            }
            return fail("DTLS handshake timeout");
        }
        if (!process_datagram(datagram.view(), duplicate)) {
            return false;
        }
        return true;
    }
}

bool ssl_context::dtls_connection::receive_handshake(uint8_t& type, uint16_t& sequence, byte_vector& body) {
    while (true) {
        optional<dtls_handshake_message> message = reassembler_.next();
        if (message) {
            cancel_flight();
            awaiting_response_ = false;
            type = message->type;
            sequence = message->sequence;
            body = move(message->body);
            return true;
        }
        bool duplicate = false;
        if (!wait_for_handshake_data(duplicate)) {
            return false;
        }
        if (duplicate && !respond_to_duplicate()) {
            return false;
        }
    }
}

bool ssl_context::dtls_connection::wait_ccs() {
    while (!peer_ccs_received_) {
        bool duplicate = false;
        if (!wait_for_handshake_data(duplicate)) {
            return false;
        }
        if (duplicate && !respond_to_duplicate()) {
            return false;
        }
    }
    return true;
}

ssize_t ssl_context::dtls_connection::read(void* buffer, const size_t size) {
    if (close_notify_received_) {
        return 0;
    }
    if (!established_ || buffer == nullptr || size == 0) {
        return -1;
    }
    while (read_buffer_.empty()) {
        byte_vector datagram;
        const int status = wait_datagram(datagram, read_timeout_);
        if (status < 0) {
            return -1;
        }
        if (status == 0) {
            (void) fail("DTLS read timeout");
            return -1;
        }
        bool duplicate = false;
        if (!process_datagram(datagram.view(), duplicate)) {
            return -1;
        }
        if (duplicate && !respond_to_duplicate()) {
            return -1;
        }
        if (close_notify_received_) {
            return 0;
        }
    }
    const size_t count = read_buffer_.size() < size ? read_buffer_.size() : size;
    memory_copy(buffer, read_buffer_.data(), count);
    read_buffer_.erase(read_buffer_.begin(), read_buffer_.begin() + static_cast<byte_vector::difference_type>(count));
    return static_cast<ssize_t>(count);
}

ssize_t ssl_context::dtls_connection::write(const void* buffer, const size_t size) {
    if (!established_ || buffer == nullptr || size == 0) {
        return -1;
    }
    size_t offset = 0;
    while (offset < size) {
        const size_t remaining = size - offset;
        constexpr size_t limit = inner::dtls_max_application_record_size.bytes();
        const size_t chunk = remaining > limit ? limit : remaining;
        const byte_t* data = static_cast<const byte_t*>(buffer) + offset;
        if (!write_keys_ready_) {
            (void) fail("DTLS write keys are not ready");
            return -1;
        }
        const byte_vector record = secure_write_.seal(tls_content_type::application_data, const_byte_view(data, chunk));
        if (record.empty() || !send_datagram(record)) {
            return -1;
        }
        offset += chunk;
    }
    return static_cast<ssize_t>(size);
}

void ssl_context::dtls_connection::shutdown() noexcept {
    if (!established_) {
        return;
    }
    if (!close_notify_sent_) {
        close_notify_sent_ = true;
        (void) send_alert(1, static_cast<uint8_t>(tls_alert::close_notify));
    }
    established_ = false;
}

void ssl_context::dtls_connection::close() noexcept {
    established_ = false;
    flight_active_ = false;
    read_buffer_.clear();
    pending_secure_records_.clear();
    pending_secure_buffer_bytes_ = 0;
    reassembler_.reset();
}

bool ssl_context::dtls_connection::install_read_keys(const byte_vector& master, const byte_vector& client_random,
                                                     const byte_vector& server_random) {
    dtls_traffic_keys client_keys;
    dtls_traffic_keys server_keys;
    if (!derive_traffic_keys(suite_, master, client_random, server_random, client_keys, server_keys)) {
        return fail("failed to derive DTLS read keys");
    }
    secure_read_.init(1, is_server_ ? client_keys : server_keys);
    read_keys_ready_ = true;
    return true;
}

bool ssl_context::dtls_connection::install_write_keys(const byte_vector& master, const byte_vector& client_random,
                                                      const byte_vector& server_random) {
    dtls_traffic_keys client_keys;
    dtls_traffic_keys server_keys;
    if (!derive_traffic_keys(suite_, master, client_random, server_random, client_keys, server_keys)) {
        return fail("failed to derive DTLS write keys");
    }
    secure_write_.init(1, is_server_ ? server_keys : client_keys);
    write_keys_ready_ = true;
    return true;
}

byte_vector ssl_context::dtls_connection::cookie_context(const const_byte_view client_hello) const {
    client_hello_info info;
    if (!parse_client_hello(client_hello, info)) {
        return {};
    }
    byte_vector context;
    byte_writer writer(context);
    writer.write_be16(info.version);
    writer.write_bytes(info.random);
    writer.write_u8(static_cast<uint8_t>(info.session_id.size()));
    writer.write_bytes(info.session_id);
    writer.write_be16(static_cast<uint16_t>(info.suites.size()));
    writer.write_bytes(info.suites);
    writer.write_u8(static_cast<uint8_t>(info.compression.size()));
    writer.write_bytes(info.compression);
    writer.write_be16(static_cast<uint16_t>(info.extensions.size()));
    writer.write_bytes(info.extensions);
    return context;
}

byte_vector ssl_context::dtls_connection::compute_cookie(const const_byte_view client_hello) const {
    const byte_vector context = cookie_context(client_hello);
    if (context.empty()) {
        return {};
    }
    byte_vector key = config_ ? config_->ticket_key : byte_vector();
    if (key.empty()) {
        key.resize(32, 0x5AU);
    }
    return tls_hmac(tls_hash::sha256, key.view(), context.view());
}

byte_vector ssl_context::dtls_connection::make_client_hello() const {
    byte_vector body;
    byte_writer writer(body);
    writer.write_be16(dtls12_version);
    writer.write_bytes(client_random_);
    writer.write_u8(0);
    writer.write_u8(static_cast<uint8_t>(cookie_.size()));
    writer.write_bytes(cookie_);

    vector<tls_cipher_suite> suites;
    for (const tls_cipher_suite candidate: dtls_suites) {
        if (config_ && !config_->suites.empty() && !contains_suite(config_->suites, candidate)) {
            continue;
        }
        suites.push_back(candidate);
    }
    if (suites.empty()) {
        for (const tls_cipher_suite candidate: dtls_suites) {
            suites.push_back(candidate);
        }
    }
    writer.write_be16(static_cast<uint16_t>(suites.size() * 2));
    for (const tls_cipher_suite candidate: suites) {
        writer.write_be16(static_cast<uint16_t>(candidate));
    }
    writer.write_u8(1);
    writer.write_u8(0);

    byte_vector extensions;
    byte_writer extensions_writer(extensions);
    const string& hostname = !sni_hostname_.empty() ? sni_hostname_ : (config_ ? config_->sni : string());
    if (!hostname.empty()) {
        byte_vector name;
        byte_writer name_writer(name);
        name_writer.write_u8(0);
        name_writer.write_be16(static_cast<uint16_t>(hostname.size()));
        name_writer.write_string(hostname.view());
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_be16(static_cast<uint16_t>(name.size()));
        list_writer.write_bytes(name);
        extensions_writer.write_bytes(make_extension(extension_server_name, list));
    }
    {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(6);
        data_writer.write_be16(0x001d);
        data_writer.write_be16(0x0017);
        data_writer.write_be16(0x0018);
        extensions_writer.write_bytes(make_extension(extension_supported_groups, data));
    }
    {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(8);
        data_writer.write_be16(0x0401);
        data_writer.write_be16(0x0403);
        data_writer.write_be16(0x0501);
        data_writer.write_be16(0x0503);
        extensions_writer.write_bytes(make_extension(extension_signature_algorithms, data));
    }
    {
        const byte_t formats[2] = {1, 0};
        extensions_writer.write_bytes(make_extension(extension_ec_point_formats, const_byte_view(formats, 2)));
    }
    extensions_writer.write_bytes(make_extension(extension_extended_master_secret, byte_vector()));
    extensions_writer.write_bytes(make_extension(extension_renegotiation_info, byte_vector(1, 0)));
    if (config_ && !config_->alpn.empty()) {
        byte_vector list;
        byte_writer list_writer(list);
        for (const string& protocol: config_->alpn) {
            list_writer.write_u8(static_cast<uint8_t>(protocol.size()));
            list_writer.write_string(protocol.view());
        }
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(list.size()));
        data_writer.write_bytes(list);
        extensions_writer.write_bytes(make_extension(extension_alpn, data));
    }
    writer.write_be16(static_cast<uint16_t>(extensions.size()));
    writer.write_bytes(extensions);
    return body;
}

bool ssl_context::dtls_connection::parse_server_hello(const const_byte_view body) {
    byte_reader input(body);
    const optional<uint16_t> version = input.read_be16();
    const optional<const_byte_view> random = input.read_bytes(32);
    const optional<uint8_t> session_length = input.read_u8();
    if (!version || !random || !session_length) {
        return fail("malformed DTLS ServerHello");
    }
    const optional<const_byte_view> session = input.read_bytes(*session_length);
    const optional<uint16_t> cipher = input.read_be16();
    const optional<uint8_t> compression = input.read_u8();
    if (!session || !cipher || !compression) {
        return fail("malformed DTLS ServerHello");
    }
    const optional<uint16_t> extensions_length = input.read_be16();
    if (!extensions_length) {
        return fail("malformed DTLS ServerHello");
    }
    const optional<const_byte_view> extension_block = input.read_bytes(*extensions_length);
    if (!extension_block) {
        return fail("malformed DTLS ServerHello");
    }
    const const_byte_view& extensions = *extension_block;
    if (*version != dtls12_version) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("server selected an unsupported DTLS version");
    }
    if (*compression != 0) {
        return fail("server selected a non-null compression method");
    }
    suite_ = static_cast<tls_cipher_suite>(*cipher);
    if (!is_dtls_suite(suite_)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        return fail("server selected an unsupported DTLS cipher suite");
    }
    if (config_ && !config_->suites.empty() && !contains_suite(config_->suites, suite_)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        return fail("server selected a cipher suite we did not offer");
    }
    server_random_.assign(random->begin(), random->end());

    extended_master_secret_ = false;
    alpn_.clear();
    size_t position = 0;
    while (position + 4 <= extensions.size()) {
        const auto type = static_cast<uint16_t>((extensions[position] << 8) | extensions[position + 1]);
        const auto length = static_cast<uint16_t>((extensions[position + 2] << 8) | extensions[position + 3]);
        position += 4;
        if (position + length > extensions.size()) {
            return fail("malformed DTLS ServerHello extensions");
        }
        const const_byte_view value(extensions.data() + position, length);
        switch (type) {
            case extension_extended_master_secret:
                extended_master_secret_ = true;
                break;
            case extension_alpn: {
                if (value.size() < 3) {
                    return fail("malformed ALPN extension");
                }
                const uint8_t protocol_length = value[2];
                if (value.size() < static_cast<size_t>(3 + protocol_length)) {
                    return fail("malformed ALPN extension");
                }
                const string selected(reinterpret_cast<const char*>(value.data() + 3), protocol_length);
                if (!config_ || !contains_string(config_->alpn, selected)) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::no_application_protocol));
                    return fail("server selected an ALPN protocol we did not offer");
                }
                alpn_ = selected;
                break;
            }
            case extension_ec_point_formats:
                if (!ec_point_formats_allow_uncompressed(value)) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::illegal_parameter));
                    return fail("server ec_point_formats does not include uncompressed");
                }
                break;
            case extension_renegotiation_info:
            case extension_session_ticket:
                break;
            case extension_supported_versions:
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
                return fail("DTLS 1.3 is not supported");
            default:
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::unsupported_extension));
                return fail("server sent an unsupported extension");
        }
        position += length;
    }
    if (position != extensions.size()) {
        return fail("malformed DTLS ServerHello extensions");
    }
    return true;
}

bool ssl_context::dtls_connection::parse_certificate(const const_byte_view body, vector<x509_cert>& chain) {
    byte_reader input(body);
    const optional<uint32_t> list_length = input.read_be24();
    if (!list_length) {
        return fail("malformed DTLS Certificate message");
    }
    const optional<const_byte_view> list = input.read_bytes(*list_length);
    if (!list) {
        return fail("malformed DTLS Certificate message");
    }
    byte_reader certificates(*list);
    vector<x509_cert> parsed_chain;
    while (!certificates.exhausted()) {
        const optional<uint32_t> length = certificates.read_be24();
        if (!length) {
            return fail("malformed DTLS certificate list");
        }
        const optional<const_byte_view> der = certificates.read_bytes(*length);
        if (!der) {
            return fail("malformed DTLS certificate list");
        }
        const optional<x509_cert> parsed = x509_cert::parse(*der);
        if (!parsed) {
            return fail("failed to parse peer certificate");
        }
        parsed_chain.push_back(*parsed);
    }
    if (parsed_chain.empty()) {
        return fail("peer certificate list is empty");
    }
    chain = move(parsed_chain);
    return true;
}

bool ssl_context::dtls_connection::verify_client_certificate(const vector<x509_cert>& chain) {
    if (chain.empty()) {
        return !config_->require_client_certificate;
    }
    const x509_verify_result result =
            config_->trust_store.verify(chain, string_view(), config_->verify_depth, x509_purpose::client_auth);
    if (!result) {
        if (result.error == x509_verify_error::revoked) {
            return fail("client certificate has been revoked");
        }
        if (result.message.contains("revocation")) {
            return fail("client certificate revocation verification failed");
        }
        return fail("client certificate verification failed");
    }
    requested_chain_ = chain;
    return true;
}

bool ssl_context::dtls_connection::connect() {
    if (!is_valid()) {
        return fail("connection is not initialized");
    }
    is_server_ = false;
    if (config_->verify_peer && peer_identity_.empty() && sni_hostname_.empty() && config_->sni.empty()) {
        return fail("server certificate identity is required");
    }
    if (!handshake_client()) {
        pending_secure_records_.clear();
        pending_secure_buffer_bytes_ = 0;
        reassembler_.reset();
        return false;
    }
    return true;
}

void ssl_context::dtls_connection::accept() {
    if (!is_valid()) {
        (void) fail("connection is not initialized");
        return;
    }
    is_server_ = true;
    if (!handshake_server()) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        pending_secure_records_.clear();
        pending_secure_buffer_bytes_ = 0;
        reassembler_.reset();
    }
}

bool ssl_context::dtls_connection::handshake_client() {
    random_fill(client_random_, 32);
    cookie_.clear();
    alpn_.clear();
    const x25519_private_key client_private = x25519::generate_private();
    const x25519_public_key client_public = x25519::public_from_private(client_private);

    begin_flight();
    {
        const byte_vector hello = make_client_hello();
        add_handshake(handshake_client_hello, hello.view(), false);
    }
    if (!send_flight(true)) {
        return false;
    }

    uint8_t type = 0;
    uint16_t sequence = 0;
    byte_vector body;
    int verify_requests = 0;
    while (true) {
        if (!receive_handshake(type, sequence, body)) {
            return false;
        }
        if (type == handshake_hello_request) {
            // RFC 6347 4.2.2: HelloRequest is order independent while a handshake is running.
            // Keep the pending flight armed so a lost server flight is still retransmitted.
            rearm_flight();
            continue;
        }
        if (type == handshake_hello_verify_request) {
            ++verify_requests;
            if (verify_requests > 4) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
                return fail("DTLS cookie verification failed");
            }
            if (!cookie_.empty()) {
                if (!retransmit_flight()) {
                    return false;
                }
                continue;
            }
            byte_reader input(body.view());
            const optional<uint16_t> version = input.read_be16();
            const optional<uint8_t> cookie_length = input.read_u8();
            if (!version || !cookie_length) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
                return fail("malformed HelloVerifyRequest");
            }
            const optional<const_byte_view> cookie = input.read_bytes(*cookie_length);
            if (!cookie || (*version != dtls12_version && *version != dtls10_version) || *cookie_length == 0) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
                return fail("malformed HelloVerifyRequest");
            }
            transcript_.clear();
            cookie_.assign(cookie->begin(), cookie->end());
            begin_flight();
            {
                const byte_vector hello = make_client_hello();
                add_handshake(handshake_client_hello, hello.view(), false);
            }
            if (!send_flight(true)) {
                return false;
            }
            continue;
        }
        if (type != handshake_server_hello) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
            return fail("expected ServerHello");
        }
        append_received(type, sequence, body.view());
        if (!parse_server_hello(body.view())) {
            return false;
        }
        break;
    }

    byte_vector server_key_exchange;
    bool got_certificate = false;
    bool got_key_exchange = false;
    while (true) {
        if (!receive_handshake(type, sequence, body)) {
            return false;
        }
        if (type == handshake_certificate) {
            if (got_certificate) {
                return fail("duplicate DTLS Certificate");
            }
            if (!parse_certificate(body.view(), peer_chain_)) {
                return false;
            }
            got_certificate = true;
            append_received(type, sequence, body.view());
        } else if (type == handshake_server_key_exchange) {
            server_key_exchange = body;
            got_key_exchange = true;
            append_received(type, sequence, body.view());
        } else if (type == handshake_certificate_request) {
            client_cert_requested_ = true;
            append_received(type, sequence, body.view());
        } else if (type == handshake_server_hello_done) {
            append_received(type, sequence, body.view());
            break;
        } else if (type == handshake_hello_request) {
            continue;
        } else {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
            return fail("unexpected DTLS handshake message");
        }
    }
    if (!got_certificate || !got_key_exchange) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        return fail("incomplete DTLS server flight");
    }

    byte_reader key_exchange(server_key_exchange.view());
    const optional<uint8_t> curve_type = key_exchange.read_u8();
    const optional<uint16_t> named_curve = key_exchange.read_be16();
    const optional<uint8_t> public_length = key_exchange.read_u8();
    if (!curve_type || !named_curve || !public_length) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
        return fail("malformed ServerKeyExchange");
    }
    const optional<const_byte_view> server_public = key_exchange.read_bytes(*public_length);
    const optional<uint16_t> signature_scheme = key_exchange.read_be16();
    if (!server_public || !signature_scheme) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
        return fail("malformed ServerKeyExchange");
    }
    const optional<uint16_t> signature_length = key_exchange.read_be16();
    if (!signature_length) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
        return fail("malformed ServerKeyExchange");
    }
    const optional<const_byte_view> signature = key_exchange.read_bytes(*signature_length);
    if (!signature) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
        return fail("malformed ServerKeyExchange");
    }
    if (*curve_type != 3 || *named_curve != 0x001d || *public_length != 32) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::insufficient_security));
        return fail("unsupported DTLS ECDHE group");
    }
    const optional<signature_algorithm> scheme = signature_from_code(*signature_scheme);
    if (!scheme) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        return fail("unsupported ServerKeyExchange signature algorithm");
    }
    byte_vector signed_params;
    byte_writer params_writer(signed_params);
    params_writer.write_u8(*curve_type);
    params_writer.write_be16(*named_curve);
    params_writer.write_u8(*public_length);
    params_writer.write_bytes(*server_public);
    byte_vector signed_data;
    byte_writer signed_writer(signed_data);
    signed_writer.write_bytes(client_random_);
    signed_writer.write_bytes(server_random_);
    signed_writer.write_bytes(signed_params);
    const public_key leaf_key = peer_chain_.front().subject_public_key();
    if (!leaf_key.is_valid() || !leaf_key.verify(*scheme, signed_data.view(), *signature)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
        return fail("ServerKeyExchange signature verification failed");
    }
    x25519_public_key peer_key{};
    for (size_t index = 0; index < 32; ++index) {
        peer_key[index] = (*server_public)[index];
    }
    const x25519_public_key shared = x25519::exchange(client_private, peer_key);
    const byte_vector pre_master(shared.begin(), shared.end());

    begin_flight();
    const bool have_certificate = !config_->certificate_chain.empty() && config_->certificate_key.is_valid();
    if (client_cert_requested_) {
        const byte_vector certificate =
                make_certificate12(have_certificate ? config_->certificate_chain : vector<x509_cert>());
        add_handshake(handshake_certificate, certificate.view(), false);
        client_certificate_sent_ = have_certificate;
    }
    byte_vector client_key_exchange;
    byte_writer exchange_writer(client_key_exchange);
    exchange_writer.write_u8(32);
    exchange_writer.write_bytes(const_byte_view(client_public));
    add_handshake(handshake_client_key_exchange, client_key_exchange.view(), false);
    const byte_vector ems_session_hash = extended_master_secret_ ? transcript_hash() : byte_vector();
    if (client_certificate_sent_) {
        const uint16_t scheme_code = preferred_tls12_signature_code(config_->certificate_key);
        const optional<signature_algorithm> algorithm = signature_from_code(scheme_code);
        if (!algorithm) {
            return fail("unsupported client certificate signature algorithm");
        }
        const byte_vector signature_bytes = config_->certificate_key.sign(*algorithm, transcript_.view());
        byte_vector certificate_verify;
        byte_writer verify_writer(certificate_verify);
        verify_writer.write_be16(scheme_code);
        verify_writer.write_be16(static_cast<uint16_t>(signature_bytes.size()));
        verify_writer.write_bytes(signature_bytes);
        add_handshake(handshake_certificate_verify, certificate_verify.view(), false);
    }
    byte_vector master_seed;
    byte_writer seed_writer(master_seed);
    seed_writer.write_bytes(client_random_);
    seed_writer.write_bytes(server_random_);
    const byte_vector master =
            extended_master_secret_
                    ? tls12_prf(suite_hash(), pre_master.view(), "extended master secret", ems_session_hash.view(), 48)
                    : tls12_prf(suite_hash(), pre_master.view(), "master secret", master_seed.view(), 48);
    master_secret_ = master;
    const byte_t change_cipher_spec = 1;
    add_record(tls_content_type::change_cipher_spec, 0, const_byte_view(&change_cipher_spec, 1));
    if (!install_write_keys(master, client_random_, server_random_)) {
        return false;
    }
    const byte_vector client_verify =
            tls12_prf(suite_hash(), master.view(), "client finished", transcript_hash().view(), 12);
    client_verify_data_ = client_verify;
    add_handshake(handshake_finished, client_verify.view(), true);
    if (!send_flight(true)) {
        return false;
    }

    const byte_vector expected_server_verify =
            tls12_prf(suite_hash(), master.view(), "server finished", transcript_hash().view(), 12);
    if (!install_read_keys(master, client_random_, server_random_)) {
        return false;
    }
    if (!wait_ccs()) {
        return false;
    }
    if (!receive_handshake(type, sequence, body)) {
        return false;
    }
    while (type == handshake_hello_request) {
        if (!receive_handshake(type, sequence, body)) {
            return false;
        }
    }
    if (type != handshake_finished) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
        return fail("expected server Finished");
    }
    if (!constant_time_equal(expected_server_verify.view(), body.view())) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
        return fail("server Finished verification failed");
    }
    append_received(type, sequence, body.view());
    server_verify_data_ = body;
    if (config_->verify_peer) {
        if (peer_chain_.empty()) {
            return fail("server certificate is missing");
        }
        const string& identity =
                !peer_identity_.empty() ? peer_identity_ : (!sni_hostname_.empty() ? sni_hostname_ : config_->sni);
        const x509_verify_result result = config_->trust_store.verify(peer_chain_, identity.view(),
                                                                      config_->verify_depth, x509_purpose::server_auth);
        if (inner::certificate_requires_ocsp_stapling(peer_chain_.front())) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::bad_certificate_status_response));
            return fail("server certificate requires OCSP stapling which DTLS does not support");
        }
        if (!result) {
            const bool revocation_error = result.message.contains("revocation");
            (void) send_alert(
                    2, static_cast<uint8_t>(result.error == x509_verify_error::revoked
                                                    ? tls_alert::certificate_revoked
                                                    : (revocation_error ? tls_alert::bad_certificate_status_response
                                                                        : tls_alert::bad_certificate)));
            return fail(revocation_error ? "server certificate revocation verification failed"
                                         : "server certificate verification failed");
        }
    }
    peer_verified_ = true;
    established_ = true;
    flight_timed_ = false;
    reassembler_.discard_out_of_order();
    return true;
}

bool ssl_context::dtls_connection::handshake_server() {
    uint8_t type = 0;
    uint16_t sequence = 0;
    byte_vector body;
    if (!receive_handshake(type, sequence, body)) {
        return false;
    }
    if (type != handshake_client_hello) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
        return fail("expected ClientHello");
    }
    client_hello_info initial;
    if (!parse_client_hello(body.view(), initial)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
        return fail("malformed ClientHello");
    }
    if (initial.version != dtls12_version) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("unsupported DTLS version");
    }
    if (has_extension(initial.extensions, extension_supported_versions)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("DTLS 1.3 is not supported");
    }
    append_received(type, sequence, body.view());

    const byte_vector expected_cookie = compute_cookie(body.view());
    if (expected_cookie.empty()) {
        return fail("failed to compute the DTLS cookie");
    }
    bool cookie_accepted = initial.cookie.size() == expected_cookie.size() &&
                           constant_time_equal(initial.cookie, expected_cookie.view());
    if (!cookie_accepted) {
        byte_vector hello_verify;
        byte_writer verify_writer(hello_verify);
        verify_writer.write_be16(dtls12_version);
        verify_writer.write_u8(static_cast<uint8_t>(expected_cookie.size()));
        verify_writer.write_bytes(expected_cookie);
        begin_flight();
        add_handshake(handshake_hello_verify_request, hello_verify.view(), false, false);
        if (!send_flight(false)) {
            return false;
        }
        for (int attempt = 0; attempt < 3 && !cookie_accepted; ++attempt) {
            if (!receive_handshake(type, sequence, body)) {
                return false;
            }
            if (type != handshake_client_hello) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
                return fail("expected ClientHello with cookie");
            }
            client_hello_info retry;
            if (!parse_client_hello(body.view(), retry)) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
                return fail("malformed ClientHello");
            }
            if (retry.version != dtls12_version) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
                return fail("unsupported DTLS version");
            }
            cookie_accepted = retry.cookie.size() == expected_cookie.size() &&
                              constant_time_equal(retry.cookie, expected_cookie.view());
            if (!cookie_accepted) {
                begin_flight();
                add_handshake(handshake_hello_verify_request, hello_verify.view(), false, false);
                if (!send_flight(false)) {
                    return false;
                }
            }
        }
        if (!cookie_accepted) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("DTLS cookie verification failed");
        }
        transcript_.clear();
        append_received(type, sequence, body.view());
    }

    client_hello_info hello;
    if (!parse_client_hello(body.view(), hello)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
        return fail("malformed ClientHello");
    }
    if (hello.session_id.size() > 32) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::illegal_parameter));
        return fail("client session id is too long");
    }
    bool null_compression = false;
    for (size_t index = 0; index < hello.compression.size(); ++index) {
        if (hello.compression[index] == 0) {
            null_compression = true;
            break;
        }
    }
    if (!null_compression) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        return fail("client does not offer null compression");
    }
    client_random_.assign(hello.random.begin(), hello.random.end());
    extended_master_secret_ = has_extension(hello.extensions, extension_extended_master_secret);

    const_byte_view server_name{};
    if (find_extension(hello.extensions, extension_server_name, server_name)) {
        byte_reader sni(server_name);
        const optional<uint16_t> list_length = sni.read_be16();
        const optional<uint8_t> name_type = sni.read_u8();
        const optional<uint16_t> name_length = sni.read_be16();
        if (list_length && name_type && name_length) {
            const optional<const_byte_view> name = sni.read_bytes(*name_length);
            if (name && *name_type == 0 && *name_length > 0) {
                sni_hostname_ = string(reinterpret_cast<const char*>(name->data()), name->size());
            }
        }
    }
    if (config_ && !config_->alpn.empty()) {
        const_byte_view alpn_value{};
        if (find_extension(hello.extensions, extension_alpn, alpn_value)) {
            byte_reader alpn(alpn_value);
            const optional<uint16_t> list_length = alpn.read_be16();
            if (list_length) {
                const optional<const_byte_view> list = alpn.read_bytes(*list_length);
                if (list) {
                    byte_reader protocols(*list);
                    while (!protocols.exhausted() && alpn_.empty()) {
                        const optional<uint8_t> length = protocols.read_u8();
                        if (!length) {
                            break;
                        }
                        const optional<const_byte_view> protocol = protocols.read_bytes(*length);
                        if (!protocol) {
                            break;
                        }
                        const string candidate(reinterpret_cast<const char*>(protocol->data()), protocol->size());
                        if (contains_string(config_->alpn, candidate)) {
                            alpn_ = candidate;
                        }
                    }
                }
            }
        }
    }

    const bool rsa = config_->certificate_key.type() == public_key::algorithm::rsa;
    const tls_cipher_suite candidates[] = {rsa ? tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256
                                               : tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256,
                                           rsa ? tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384
                                               : tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384};
    bool selected = false;
    for (const tls_cipher_suite candidate: candidates) {
        if (config_ && !config_->suites.empty() && !contains_suite(config_->suites, candidate)) {
            continue;
        }
        for (size_t index = 0; index + 1 < hello.suites.size(); index += 2) {
            const auto offered = static_cast<uint16_t>((hello.suites[index] << 8) | hello.suites[index + 1]);
            if (offered == static_cast<uint16_t>(candidate)) {
                suite_ = candidate;
                selected = true;
                break;
            }
        }
        if (selected) {
            break;
        }
    }
    if (!selected) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        return fail("no common DTLS 1.2 cipher suite");
    }
    if (config_->certificate_chain.empty() || !config_->certificate_key.is_valid()) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::internal_error));
        return fail("server certificate is not configured");
    }
    if (server_random_.size() != 32) {
        random_fill(server_random_, 32);
    }
    const x25519_private_key server_private = x25519::generate_private();
    const x25519_public_key server_public = x25519::public_from_private(server_private);

    begin_flight();
    byte_vector server_extensions;
    byte_writer extensions_writer(server_extensions);
    if (extended_master_secret_) {
        extensions_writer.write_bytes(make_extension(extension_extended_master_secret, byte_vector()));
    }
    if (has_extension(hello.extensions, extension_renegotiation_info)) {
        extensions_writer.write_bytes(make_extension(extension_renegotiation_info, byte_vector(1, 0)));
    }
    if (!alpn_.empty()) {
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_u8(static_cast<uint8_t>(alpn_.size()));
        list_writer.write_string(alpn_.view());
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(list.size()));
        data_writer.write_bytes(list);
        extensions_writer.write_bytes(make_extension(extension_alpn, data));
    }
    byte_vector server_hello;
    byte_writer hello_writer(server_hello);
    hello_writer.write_be16(dtls12_version);
    hello_writer.write_bytes(server_random_);
    hello_writer.write_u8(0);
    hello_writer.write_be16(static_cast<uint16_t>(suite_));
    hello_writer.write_u8(0);
    hello_writer.write_be16(static_cast<uint16_t>(server_extensions.size()));
    hello_writer.write_bytes(server_extensions);
    add_handshake(handshake_server_hello, server_hello.view(), false);
    {
        const byte_vector certificate = make_certificate12(config_->certificate_chain);
        add_handshake(handshake_certificate, certificate.view(), false);
    }
    byte_vector params;
    byte_writer params_writer(params);
    params_writer.write_u8(3);
    params_writer.write_be16(0x001d);
    params_writer.write_u8(32);
    params_writer.write_bytes(const_byte_view(server_public));
    byte_vector signed_data;
    byte_writer signed_writer(signed_data);
    signed_writer.write_bytes(client_random_);
    signed_writer.write_bytes(server_random_);
    signed_writer.write_bytes(params);
    const uint16_t scheme_code = rsa ? 0x0401 : 0x0403;
    const optional<signature_algorithm> scheme = signature_from_code(scheme_code);
    if (!scheme) {
        return fail("unsupported server signature algorithm");
    }
    const byte_vector signature = config_->certificate_key.sign(*scheme, signed_data.view());
    byte_vector server_key_exchange = params;
    byte_writer exchange_writer(server_key_exchange);
    exchange_writer.write_be16(scheme_code);
    exchange_writer.write_be16(static_cast<uint16_t>(signature.size()));
    exchange_writer.write_bytes(signature);
    add_handshake(handshake_server_key_exchange, server_key_exchange.view(), false);

    const bool request_client_certificate = config_->require_client_certificate || config_->verify_peer;
    if (request_client_certificate) {
        client_cert_requested_ = true;
        byte_vector certificate_request;
        byte_vector types;
        byte_writer types_writer(types);
        types_writer.write_u8(2);
        types_writer.write_u8(1);
        types_writer.write_u8(64);
        byte_writer request_writer(certificate_request);
        request_writer.write_u8(static_cast<uint8_t>(types.size()));
        request_writer.write_bytes(types);
        byte_vector algorithms;
        byte_writer algorithms_writer(algorithms);
        algorithms_writer.write_be16(8);
        algorithms_writer.write_be16(0x0401);
        algorithms_writer.write_be16(0x0403);
        algorithms_writer.write_be16(0x0501);
        algorithms_writer.write_be16(0x0503);
        request_writer.write_be16(static_cast<uint16_t>(algorithms.size()));
        request_writer.write_bytes(algorithms);
        request_writer.write_be16(0);
        add_handshake(handshake_certificate_request, certificate_request.view(), false);
    }
    add_handshake(handshake_server_hello_done, const_byte_view(), false);
    if (!send_flight(true)) {
        return false;
    }

    vector<x509_cert> client_chain;
    bool client_certificate_seen = false;
    bool got_key_exchange = false;
    byte_vector client_key_exchange;
    while (!got_key_exchange) {
        if (!receive_handshake(type, sequence, body)) {
            return false;
        }
        if (type == handshake_certificate) {
            if (!request_client_certificate) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
                return fail("unexpected client Certificate");
            }
            vector<x509_cert> chain;
            if (!parse_certificate(body.view(), chain)) {
                return false;
            }
            if (!verify_client_certificate(chain)) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::bad_certificate));
                return false;
            }
            client_chain = _NEFORCE move(chain);
            client_certificate_seen = true;
            append_received(type, sequence, body.view());
        } else if (type == handshake_client_key_exchange) {
            client_key_exchange = body;
            got_key_exchange = true;
            append_received(type, sequence, body.view());
        } else {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
            return fail("unexpected client handshake message");
        }
    }
    if (request_client_certificate && !client_certificate_seen) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::certificate_required));
        return fail("client certificate is required");
    }
    const byte_vector ems_session_hash = extended_master_secret_ ? transcript_hash() : byte_vector();
    byte_reader key_exchange(client_key_exchange.view());
    const optional<uint8_t> public_length = key_exchange.read_u8();
    if (!public_length) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
        return fail("malformed ClientKeyExchange");
    }
    const optional<const_byte_view> client_public_view = key_exchange.read_bytes(*public_length);
    if (!client_public_view || *public_length != 32) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
        return fail("malformed ClientKeyExchange");
    }
    if (!client_chain.empty()) {
        if (!receive_handshake(type, sequence, body)) {
            return false;
        }
        if (type != handshake_certificate_verify) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
            return fail("expected client CertificateVerify");
        }
        byte_reader certificate_verify(body.view());
        const optional<uint16_t> client_scheme_code = certificate_verify.read_be16();
        const optional<uint16_t> client_signature_length = certificate_verify.read_be16();
        if (!client_scheme_code || !client_signature_length) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
            return fail("malformed client CertificateVerify");
        }
        const optional<const_byte_view> client_signature = certificate_verify.read_bytes(*client_signature_length);
        if (!client_signature) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
            return fail("malformed client CertificateVerify");
        }
        const optional<signature_algorithm> client_algorithm = signature_from_code(*client_scheme_code);
        if (!client_algorithm) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("unsupported client CertificateVerify algorithm");
        }
        const public_key leaf_key = client_chain.front().subject_public_key();
        if (!leaf_key.is_valid() || !leaf_key.verify(*client_algorithm, transcript_.view(), *client_signature)) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
            return fail("client CertificateVerify signature verification failed");
        }
        append_received(type, sequence, body.view());
    }
    x25519_public_key client_public_key{};
    for (size_t index = 0; index < 32; ++index) {
        client_public_key[index] = (*client_public_view)[index];
    }
    const x25519_public_key shared = x25519::exchange(server_private, client_public_key);
    const byte_vector pre_master(shared.begin(), shared.end());
    byte_vector master_seed;
    byte_writer seed_writer(master_seed);
    seed_writer.write_bytes(client_random_);
    seed_writer.write_bytes(server_random_);
    const byte_vector master =
            extended_master_secret_
                    ? tls12_prf(suite_hash(), pre_master.view(), "extended master secret", ems_session_hash.view(), 48)
                    : tls12_prf(suite_hash(), pre_master.view(), "master secret", master_seed.view(), 48);
    master_secret_ = master;
    const byte_vector expected_client_verify =
            tls12_prf(suite_hash(), master.view(), "client finished", transcript_hash().view(), 12);
    if (!install_read_keys(master, client_random_, server_random_)) {
        return false;
    }
    if (!wait_ccs()) {
        return false;
    }
    if (!receive_handshake(type, sequence, body)) {
        return false;
    }
    if (type != handshake_finished) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
        return fail("expected client Finished");
    }
    if (!constant_time_equal(expected_client_verify.view(), body.view())) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
        return fail("client Finished verification failed");
    }
    append_received(type, sequence, body.view());
    client_verify_data_ = body;

    begin_flight();
    const byte_t change_cipher_spec = 1;
    add_record(tls_content_type::change_cipher_spec, 0, const_byte_view(&change_cipher_spec, 1));
    if (!install_write_keys(master, client_random_, server_random_)) {
        return false;
    }
    const byte_vector server_verify =
            tls12_prf(suite_hash(), master.view(), "server finished", transcript_hash().view(), 12);
    server_verify_data_ = server_verify;
    add_handshake(handshake_finished, server_verify.view(), true);
    if (!send_flight(true)) {
        return false;
    }
    flight_timed_ = false;
    established_ = true;
    peer_verified_ = true;
    reassembler_.discard_out_of_order();
    return true;
}

NEFORCE_END_NAMESPACE__
