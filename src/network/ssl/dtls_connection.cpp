#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/network/socket_base.hpp>
#include "dtls_connection.hpp"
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
    constexpr uint16_t dtls_version_wire = 0xFEFD;
    constexpr uint16_t dtls_legacy_version = 0xFEFF;
    constexpr uint8_t handshake_client_hello = 1;
    constexpr uint8_t handshake_server_hello = 2;
    constexpr uint8_t handshake_hello_verify_request = 3;
    constexpr uint8_t handshake_certificate = 11;
    constexpr uint8_t handshake_server_key_exchange = 12;
    constexpr uint8_t handshake_certificate_request = 13;
    constexpr uint8_t handshake_server_hello_done = 14;
    constexpr uint8_t handshake_certificate_verify = 15;
    constexpr uint8_t handshake_client_key_exchange = 16;
    constexpr uint8_t handshake_finished = 20;
    constexpr uint16_t extension_server_name = 0x0000;
    constexpr uint16_t extension_supported_groups = 0x000a;
    constexpr uint16_t extension_ec_point_formats = 0x000b;
    constexpr uint16_t extension_signature_algorithms = 0x000d;
    constexpr uint16_t extension_alpn = 0x0010;
    constexpr uint16_t extension_extended_master_secret = 0x0017;
    constexpr uint16_t extension_session_ticket = 0x0023;
    constexpr uint16_t extension_supported_versions = 0x002b;
    constexpr uint16_t extension_renegotiation_info = 0xff01;
    constexpr size_t dtls_fixed_iv_size = 4;
    constexpr size_t dtls_datagram_buffer_size = 65535;

    constexpr tls_cipher_suite dtls_suites[] = {
            tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
            tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384, tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384};

    bool is_dtls_suite(const tls_cipher_suite suite) noexcept {
        for (const tls_cipher_suite candidate: dtls_suites) {
            if (candidate == suite) {
                return true;
            }
        }
        return false;
    }

    bool contains_suite(const vector<tls_cipher_suite>& suites, const tls_cipher_suite suite) {
        return find(suites.begin(), suites.end(), suite) != suites.end();
    }

    void put_u8(byte_vector& out, const uint8_t value) { out.push_back(static_cast<byte_t>(value)); }

    void put_u16(byte_vector& out, const uint16_t value) {
        out.push_back(static_cast<byte_t>((value >> 8) & 0xFFU));
        out.push_back(static_cast<byte_t>(value & 0xFFU));
    }

    void put_u24(byte_vector& out, const uint32_t value) {
        out.push_back(static_cast<byte_t>((value >> 16) & 0xFFU));
        out.push_back(static_cast<byte_t>((value >> 8) & 0xFFU));
        out.push_back(static_cast<byte_t>(value & 0xFFU));
    }

    void put_bytes(byte_vector& out, const const_byte_view data) { out.insert(out.end(), data); }

    void put_bytes(byte_vector& out, const string_view text) {
        out.insert(out.end(), reinterpret_cast<const byte_t*>(text.data()),
                   reinterpret_cast<const byte_t*>(text.data()) + text.size());
    }

    const_byte_view view_of(const byte_vector& data) { return data.view(); }

    void random_fill(byte_vector& out, const size_t size) {
        out.resize(size);
        size_t offset = 0;
        while (offset < size) {
            const uint64_t value = secret::next_uint64();
            for (size_t index = 0; index < 8 && offset < size; ++index, ++offset) {
                out[offset] = static_cast<byte_t>((value >> (8 * index)) & 0xFFU);
            }
        }
    }

    struct reader {
        reader(const byte_t* pointer, const size_t length) noexcept :
        value(pointer, length) {}

        NEFORCE_NODISCARD bool u8(uint8_t& out) {
            const optional<uint8_t> result = value.read_u8();
            if (!result) {
                return false;
            }
            out = *result;
            return true;
        }
        NEFORCE_NODISCARD bool u16(uint16_t& out) {
            const optional<uint16_t> result = value.read_be16();
            if (!result) {
                return false;
            }
            out = *result;
            return true;
        }
        NEFORCE_NODISCARD bool u24(uint32_t& out) {
            const optional<uint32_t> result = value.read_be24();
            if (!result) {
                return false;
            }
            out = *result;
            return true;
        }
        NEFORCE_NODISCARD bool bytes(const size_t length, const_byte_view& out) {
            const optional<const_byte_view> result = value.read_bytes(length);
            if (!result) {
                return false;
            }
            out = *result;
            return true;
        }
        NEFORCE_NODISCARD bool skip(const size_t length) { return value.skip(length); }
        NEFORCE_NODISCARD bool at_end() const { return value.exhausted(); }

    private:
        byte_reader value;
    };

    bool constant_time_equal(const const_byte_view lhs, const const_byte_view rhs) {
        if (lhs.size() != rhs.size()) {
            return false;
        }
        byte_t difference = 0;
        for (size_t index = 0; index < lhs.size(); ++index) {
            difference = static_cast<byte_t>(difference | (lhs[index] ^ rhs[index]));
        }
        return difference == 0;
    }

    bool find_extension(const const_byte_view extensions, const uint16_t type, const_byte_view& value) {
        size_t position = 0;
        while (position + 4 <= extensions.size()) {
            const auto current = static_cast<uint16_t>((extensions[position] << 8) | extensions[position + 1]);
            const auto length = static_cast<uint16_t>((extensions[position + 2] << 8) | extensions[position + 3]);
            position += 4;
            if (position + length > extensions.size()) {
                return false;
            }
            if (current == type) {
                value = const_byte_view(extensions.data() + position, length);
                return true;
            }
            position += length;
        }
        return false;
    }

    bool has_extension(const const_byte_view extensions, const uint16_t type) {
        const_byte_view value{};
        return find_extension(extensions, type, value);
    }

    byte_vector make_extension(const uint16_t type, const byte_vector& data) {
        byte_vector out;
        put_u16(out, type);
        put_u16(out, static_cast<uint16_t>(data.size()));
        put_bytes(out, view_of(data));
        return out;
    }

    byte_vector make_certificate12(const vector<x509_cert>& chain) {
        byte_vector list;
        for (const x509_cert& certificate: chain) {
            const byte_vector der = certificate.der();
            put_u24(list, static_cast<uint32_t>(der.size()));
            put_bytes(list, view_of(der));
        }
        byte_vector body;
        put_u24(body, static_cast<uint32_t>(list.size()));
        put_bytes(body, view_of(list));
        return body;
    }

    optional<signature_algorithm> signature_from_code(const uint16_t code) {
        switch (code) {
            case 0x0401:
                return signature_algorithm::rsa_pkcs1_sha256;
            case 0x0501:
                return signature_algorithm::rsa_pkcs1_sha384;
            case 0x0601:
                return signature_algorithm::rsa_pkcs1_sha512;
            case 0x0403:
                return signature_algorithm::ecdsa_secp256r1_sha256;
            case 0x0503:
                return signature_algorithm::ecdsa_secp384r1_sha384;
            case 0x0603:
                return signature_algorithm::ecdsa_secp521r1_sha512;
            case 0x0804:
                return signature_algorithm::rsa_pss_rsae_sha256;
            case 0x0805:
                return signature_algorithm::rsa_pss_rsae_sha384;
            case 0x0806:
                return signature_algorithm::rsa_pss_rsae_sha512;
            case 0x0807:
                return signature_algorithm::ed25519;
            default:
                return none;
        }
    }

    uint16_t preferred_tls12_signature_code(const private_key& key) {
        switch (key.type()) {
            case public_key::algorithm::rsa:
                return 0x0401;
            case public_key::algorithm::ec: {
                const optional<ec_public_key> ec = key.corresponding_public_key().as_ec();
                if (ec && ec->curve() == ec_curve::secp384r1) {
                    return 0x0503;
                }
                return 0x0403;
            }
            case public_key::algorithm::ed25519:
                return 0x0807;
        }
        return 0x0403;
    }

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
        reader input(body.data(), body.size());
        uint8_t session_length = 0;
        uint8_t cookie_length = 0;
        uint16_t suites_length = 0;
        uint8_t compression_length = 0;
        uint16_t extensions_length = 0;
        return input.u16(info.version) && input.bytes(32, info.random) && input.u8(session_length) &&
               input.bytes(session_length, info.session_id) && input.u8(cookie_length) &&
               input.bytes(cookie_length, info.cookie) && input.u16(suites_length) &&
               input.bytes(suites_length, info.suites) && input.u8(compression_length) &&
               input.bytes(compression_length, info.compression) && input.u16(extensions_length) &&
               input.bytes(extensions_length, info.extensions);
    }

    int64_t steady_milliseconds() { return time_cast<milliseconds>(steady_clock::now().since_epoch()).count(); }

    tls_hash hash_for_suite(const tls_cipher_suite suite) noexcept {
        return suite == tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384 ||
                               suite == tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384
                       ? tls_hash::sha384
                       : tls_hash::sha256;
    }

    bool derive_traffic_keys(const tls_cipher_suite suite, const byte_vector& master, const byte_vector& client_random,
                             const byte_vector& server_random, dtls_traffic_keys& client_keys,
                             dtls_traffic_keys& server_keys) {
        const tls_cipher_traits traits = cipher_traits(suite);
        if (traits.key_length == 0) {
            return false;
        }
        byte_vector seed(server_random);
        seed.insert(seed.end(), client_random);
        const byte_vector block = tls12_prf(hash_for_suite(suite), view_of(master), "key expansion", view_of(seed),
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

    bool contains_string(const vector<string>& values, const string& candidate) {
        for (const string& value: values) {
            if (value == candidate) {
                return true;
            }
        }
        return false;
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
    reassembler_.reset();
    next_send_sequence_ = 0;
    flight_.clear();
    flight_active_ = false;
    flight_timed_ = false;
    awaiting_response_ = false;
    last_resend_ms_ = 0;
    retransmit_count_ = 0;
    flight_deadline_ms_ = 0;
    client_cert_requested_ = false;
    client_certificate_sent_ = false;
    extended_master_secret_ = false;
    close_notify_received_ = false;
    close_notify_sent_ = false;
}

void ssl_context::dtls_connection::set_sni_hostname(const string& hostname) { sni_hostname_ = hostname; }

void ssl_context::dtls_connection::set_retransmit_timeout(const unsigned int milliseconds) {
    retransmit_initial_ms_ = milliseconds == 0 ? 1 : milliseconds;
}

void ssl_context::dtls_connection::set_max_retransmissions(const size_t count) { max_retransmissions_ = count; }

void ssl_context::dtls_connection::set_fragment_size(const size_t size) {
    fragment_size_ = size == 0 ? 1024 : (size > dtls_max_record_size - 12 ? dtls_max_record_size - 12 : size);
}

void ssl_context::dtls_connection::set_handshake_timeout(const unsigned int milliseconds) {
    handshake_timeout_ms_ = milliseconds == 0 ? 1 : milliseconds;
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

bool ssl_context::dtls_connection::send_datagram(const byte_vector& datagram) {
    if (datagram.empty()) {
        return fail("empty DTLS datagram");
    }
    const int sent = ::send(fd_, reinterpret_cast<const char*>(datagram.data()), static_cast<int>(datagram.size()), 0);
    if (sent < 0) {
        return fail("send failed");
    }
    return true;
}

int ssl_context::dtls_connection::wait_datagram(byte_vector& datagram, const unsigned int timeout_ms) {
    ::fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(fd_, &read_set);
    ::timeval timeout{};
    timeout.tv_sec = static_cast<long>(timeout_ms / 1000);
    timeout.tv_usec = static_cast<long>((timeout_ms % 1000) * 1000);
    const int ready = ::select(fd_ + 1, &read_set, nullptr, nullptr, &timeout);
    if (ready == 0) {
        return 0;
    }
    if (ready < 0) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        if (::WSAGetLastError() == WSAEINTR) {
            return 0;
        }
#else
        if (errno == EINTR) {
            return 0;
        }
#endif
        (void) fail("select failed");
        return -1;
    }
    byte_t buffer[dtls_datagram_buffer_size];
    const int received = ::recv(fd_, reinterpret_cast<char*>(buffer), static_cast<int>(sizeof(buffer)), 0);
    if (received < 0) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        if (::WSAGetLastError() == WSAEWOULDBLOCK) {
            return 0;
        }
#else
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
#endif
        (void) fail("recv failed");
        return -1;
    }
    if (received == 0) {
        return 0;
    }
    datagram.assign(buffer, buffer + received);
    return 1;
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
    if (fragment > dtls_max_record_size - 12) {
        fragment = dtls_max_record_size - 12;
    }
    if (body.empty()) {
        add_record(tls_content_type::handshake, epoch, view_of(canonical));
        return;
    }
    for (size_t offset = 0; offset < body.size(); offset += fragment) {
        const size_t remaining = body.size() - offset;
        const size_t length = remaining < fragment ? remaining : fragment;
        const byte_vector fragment_bytes = dtls_serialize_fragment(type, sequence, body, offset, length);
        add_record(tls_content_type::handshake, epoch, view_of(fragment_bytes));
    }
}

bool ssl_context::dtls_connection::send_flight(const bool timed) {
    for (const flight_record& record: flight_) {
        dtls_record_layer& layer = record.epoch == 0 ? plain_write_ : secure_write_;
        if (record.epoch == 1 && !write_keys_ready_) {
            return fail("DTLS write keys are not ready");
        }
        const byte_vector sealed = layer.seal(record.type, view_of(record.payload));
        if (sealed.empty() || !send_datagram(sealed)) {
            return fail("failed to send DTLS flight");
        }
    }
    flight_active_ = true;
    flight_timed_ = timed;
    awaiting_response_ = true;
    last_resend_ms_ = steady_milliseconds();
    retransmit_count_ = 0;
    flight_deadline_ms_ = last_resend_ms_ + static_cast<int64_t>(retransmit_initial_ms_);
    return true;
}

bool ssl_context::dtls_connection::resend_flight() {
    for (const flight_record& record: flight_) {
        dtls_record_layer& layer = record.epoch == 0 ? plain_write_ : secure_write_;
        if (record.epoch == 1 && !write_keys_ready_) {
            return fail("DTLS write keys are not ready");
        }
        const byte_vector sealed = layer.seal(record.type, view_of(record.payload));
        if (sealed.empty() || !send_datagram(sealed)) {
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
    unsigned int timeout = retransmit_initial_ms_;
    for (size_t index = 0; index < retransmit_count_ && timeout < retransmit_max_ms_; ++index) {
        timeout = timeout > retransmit_max_ms_ / 2 ? retransmit_max_ms_ : timeout * 2;
    }
    flight_active_ = true;
    awaiting_response_ = true;
    last_resend_ms_ = steady_milliseconds();
    flight_deadline_ms_ = last_resend_ms_ + static_cast<int64_t>(timeout);
    return true;
}

bool ssl_context::dtls_connection::respond_to_duplicate() {
    if (!awaiting_response_ || flight_.empty()) {
        return true;
    }
    const int64_t now = steady_milliseconds();
    if (now - last_resend_ms_ < static_cast<int64_t>(retransmit_initial_ms_)) {
        return true;
    }
    if (!resend_flight()) {
        return false;
    }
    last_resend_ms_ = now;
    return true;
}

void ssl_context::dtls_connection::cancel_flight() noexcept { flight_active_ = false; }

byte_vector ssl_context::dtls_connection::transcript_hash() const {
    return tls_hash_digest(suite_hash(), view_of(transcript_));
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
    if (header.version != dtls_version_wire && header.version != dtls_legacy_version) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("unsupported DTLS version");
    }
    if (header.length > dtls_max_ciphertext_size) {
        return true;
    }
    if (header.epoch == 1 && (!read_keys_ready_ || !peer_ccs_received_)) {
        pending_secure_records_.push_back(raw_record);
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
        unsigned int timeout = handshake_timeout_ms_;
        if (flight_active_ && flight_timed_) {
            const int64_t now = steady_milliseconds();
            if (now >= flight_deadline_ms_) {
                if (!retransmit_flight()) {
                    return false;
                }
                continue;
            }
            const int64_t remaining = flight_deadline_ms_ - now;
            timeout = remaining > static_cast<int64_t>(handshake_timeout_ms_) ? handshake_timeout_ms_
                                                                              : static_cast<unsigned int>(remaining);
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
        if (!process_datagram(view_of(datagram), duplicate)) {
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
        const int status = wait_datagram(datagram, read_timeout_ms_);
        if (status < 0) {
            return -1;
        }
        if (status == 0) {
            (void) fail("DTLS read timeout");
            return -1;
        }
        bool duplicate = false;
        if (!process_datagram(view_of(datagram), duplicate)) {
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
        const size_t chunk = remaining > dtls_max_record_size ? dtls_max_record_size : remaining;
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
    put_u16(context, info.version);
    put_bytes(context, info.random);
    put_u8(context, static_cast<uint8_t>(info.session_id.size()));
    put_bytes(context, info.session_id);
    put_u16(context, static_cast<uint16_t>(info.suites.size()));
    put_bytes(context, info.suites);
    put_u8(context, static_cast<uint8_t>(info.compression.size()));
    put_bytes(context, info.compression);
    put_u16(context, static_cast<uint16_t>(info.extensions.size()));
    put_bytes(context, info.extensions);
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
    return tls_hmac(tls_hash::sha256, view_of(key), view_of(context));
}

byte_vector ssl_context::dtls_connection::make_client_hello() const {
    byte_vector body;
    put_u16(body, dtls_version_wire);
    put_bytes(body, view_of(client_random_));
    put_u8(body, 0);
    put_u8(body, static_cast<uint8_t>(cookie_.size()));
    put_bytes(body, view_of(cookie_));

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
    put_u16(body, static_cast<uint16_t>(suites.size() * 2));
    for (const tls_cipher_suite candidate: suites) {
        put_u16(body, static_cast<uint16_t>(candidate));
    }
    put_u8(body, 1);
    put_u8(body, 0);

    byte_vector extensions;
    const string& hostname = !sni_hostname_.empty() ? sni_hostname_ : (config_ ? config_->sni : string());
    if (!hostname.empty()) {
        byte_vector name;
        put_u8(name, 0);
        put_u16(name, static_cast<uint16_t>(hostname.size()));
        put_bytes(name, hostname.view());
        byte_vector list;
        put_u16(list, static_cast<uint16_t>(name.size()));
        put_bytes(list, view_of(name));
        const byte_vector extension = make_extension(extension_server_name, list);
        extensions.insert(extensions.end(), extension.begin(), extension.end());
    }
    {
        byte_vector data;
        put_u16(data, 6);
        put_u16(data, 0x001d);
        put_u16(data, 0x0017);
        put_u16(data, 0x0018);
        const byte_vector extension = make_extension(extension_supported_groups, data);
        extensions.insert(extensions.end(), extension.begin(), extension.end());
    }
    {
        byte_vector data;
        put_u16(data, 8);
        put_u16(data, 0x0401);
        put_u16(data, 0x0403);
        put_u16(data, 0x0501);
        put_u16(data, 0x0503);
        const byte_vector extension = make_extension(extension_signature_algorithms, data);
        extensions.insert(extensions.end(), extension.begin(), extension.end());
    }
    {
        const byte_t formats[2] = {1, 0};
        const byte_vector extension = make_extension(extension_ec_point_formats, byte_vector(formats, formats + 2));
        extensions.insert(extensions.end(), extension.begin(), extension.end());
    }
    {
        const byte_vector extension = make_extension(extension_extended_master_secret, byte_vector());
        extensions.insert(extensions.end(), extension.begin(), extension.end());
    }
    {
        const byte_vector extension = make_extension(extension_renegotiation_info, byte_vector(1, 0));
        extensions.insert(extensions.end(), extension.begin(), extension.end());
    }
    if (config_ && !config_->alpn.empty()) {
        byte_vector list;
        for (const string& protocol: config_->alpn) {
            put_u8(list, static_cast<uint8_t>(protocol.size()));
            put_bytes(list, protocol.view());
        }
        byte_vector data;
        put_u16(data, static_cast<uint16_t>(list.size()));
        put_bytes(data, view_of(list));
        const byte_vector extension = make_extension(extension_alpn, data);
        extensions.insert(extensions.end(), extension.begin(), extension.end());
    }
    put_u16(body, static_cast<uint16_t>(extensions.size()));
    put_bytes(body, view_of(extensions));
    return body;
}

bool ssl_context::dtls_connection::parse_server_hello(const const_byte_view body) {
    reader input(body.data(), body.size());
    uint16_t version = 0;
    const_byte_view random{};
    uint8_t session_length = 0;
    const_byte_view session{};
    uint16_t cipher = 0;
    uint8_t compression = 0;
    uint16_t extensions_length = 0;
    const_byte_view extensions{};
    if (!input.u16(version) || !input.bytes(32, random) || !input.u8(session_length) ||
        !input.bytes(session_length, session) || !input.u16(cipher) || !input.u8(compression) ||
        !input.u16(extensions_length) || !input.bytes(extensions_length, extensions)) {
        return fail("malformed DTLS ServerHello");
    }
    if (version != dtls_version_wire) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("server selected an unsupported DTLS version");
    }
    if (compression != 0) {
        return fail("server selected a non-null compression method");
    }
    suite_ = static_cast<tls_cipher_suite>(cipher);
    if (!is_dtls_suite(suite_)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        return fail("server selected an unsupported DTLS cipher suite");
    }
    if (config_ && !config_->suites.empty() && !contains_suite(config_->suites, suite_)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        return fail("server selected a cipher suite we did not offer");
    }
    server_random_.assign(random.begin(), random.end());

    extended_master_secret_ = false;
    alpn_.clear();
    size_t position = 0;
    while (position + 4 <= extensions.size()) {
        const uint16_t type = static_cast<uint16_t>((extensions[position] << 8) | extensions[position + 1]);
        const uint16_t length = static_cast<uint16_t>((extensions[position + 2] << 8) | extensions[position + 3]);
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
    reader input(body.data(), body.size());
    uint32_t list_length = 0;
    const_byte_view list{};
    if (!input.u24(list_length) || !input.bytes(list_length, list)) {
        return fail("malformed DTLS Certificate message");
    }
    reader certificates(list.data(), list.size());
    vector<x509_cert> parsed_chain;
    while (!certificates.at_end()) {
        uint32_t length = 0;
        const_byte_view der{};
        if (!certificates.u24(length) || !certificates.bytes(length, der)) {
            return fail("malformed DTLS certificate list");
        }
        const optional<x509_cert> parsed = x509_cert::parse(der);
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
    return handshake_client();
}

void ssl_context::dtls_connection::accept() {
    if (!is_valid()) {
        (void) fail("connection is not initialized");
        return;
    }
    is_server_ = true;
    if (!handshake_server()) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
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
        add_handshake(handshake_client_hello, view_of(hello), false);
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
            reader input(body.data(), body.size());
            uint16_t version = 0;
            uint8_t cookie_length = 0;
            const_byte_view cookie{};
            if (!input.u16(version) || !input.u8(cookie_length) || !input.bytes(cookie_length, cookie) ||
                (version != dtls_version_wire && version != dtls_legacy_version) || cookie_length == 0) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
                return fail("malformed HelloVerifyRequest");
            }
            transcript_.clear();
            cookie_.assign(cookie.begin(), cookie.end());
            begin_flight();
            {
                const byte_vector hello = make_client_hello();
                add_handshake(handshake_client_hello, view_of(hello), false);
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
        append_received(type, sequence, view_of(body));
        if (!parse_server_hello(view_of(body))) {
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
            if (!parse_certificate(view_of(body), peer_chain_)) {
                return false;
            }
            got_certificate = true;
            append_received(type, sequence, view_of(body));
        } else if (type == handshake_server_key_exchange) {
            server_key_exchange = body;
            got_key_exchange = true;
            append_received(type, sequence, view_of(body));
        } else if (type == handshake_certificate_request) {
            client_cert_requested_ = true;
            append_received(type, sequence, view_of(body));
        } else if (type == handshake_server_hello_done) {
            append_received(type, sequence, view_of(body));
            break;
        } else {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
            return fail("unexpected DTLS handshake message");
        }
    }
    if (!got_certificate || !got_key_exchange) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        return fail("incomplete DTLS server flight");
    }

    reader key_exchange(server_key_exchange.data(), server_key_exchange.size());
    uint8_t curve_type = 0;
    uint16_t named_curve = 0;
    uint8_t public_length = 0;
    const_byte_view server_public{};
    uint16_t signature_scheme = 0;
    uint16_t signature_length = 0;
    const_byte_view signature{};
    if (!key_exchange.u8(curve_type) || !key_exchange.u16(named_curve) || !key_exchange.u8(public_length) ||
        !key_exchange.bytes(public_length, server_public) || !key_exchange.u16(signature_scheme) ||
        !key_exchange.u16(signature_length) || !key_exchange.bytes(signature_length, signature)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
        return fail("malformed ServerKeyExchange");
    }
    if (curve_type != 3 || named_curve != 0x001d || public_length != 32) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::insufficient_security));
        return fail("unsupported DTLS ECDHE group");
    }
    const optional<signature_algorithm> scheme = signature_from_code(signature_scheme);
    if (!scheme) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        return fail("unsupported ServerKeyExchange signature algorithm");
    }
    byte_vector signed_params;
    put_u8(signed_params, curve_type);
    put_u16(signed_params, named_curve);
    put_u8(signed_params, public_length);
    put_bytes(signed_params, server_public);
    byte_vector signed_data(client_random_.begin(), client_random_.end());
    signed_data.insert(signed_data.end(), server_random_.begin(), server_random_.end());
    signed_data.insert(signed_data.end(), signed_params.begin(), signed_params.end());
    const public_key leaf_key = peer_chain_.front().subject_public_key();
    if (!leaf_key.is_valid() || !leaf_key.verify(*scheme, view_of(signed_data), signature)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
        return fail("ServerKeyExchange signature verification failed");
    }
    x25519_public_key peer_key{};
    for (size_t index = 0; index < 32; ++index) {
        peer_key[index] = server_public[index];
    }
    const x25519_public_key shared = x25519::exchange(client_private, peer_key);
    const byte_vector pre_master(shared.begin(), shared.end());

    begin_flight();
    const bool have_certificate = !config_->certificate_chain.empty() && config_->certificate_key.is_valid();
    if (client_cert_requested_) {
        const byte_vector certificate =
                make_certificate12(have_certificate ? config_->certificate_chain : vector<x509_cert>());
        add_handshake(handshake_certificate, view_of(certificate), false);
        client_certificate_sent_ = have_certificate;
    }
    byte_vector client_key_exchange;
    put_u8(client_key_exchange, 32);
    put_bytes(client_key_exchange, const_byte_view(client_public.data(), client_public.size()));
    add_handshake(handshake_client_key_exchange, view_of(client_key_exchange), false);
    const byte_vector ems_session_hash = extended_master_secret_ ? transcript_hash() : byte_vector();
    if (client_certificate_sent_) {
        const uint16_t scheme_code = preferred_tls12_signature_code(config_->certificate_key);
        const optional<signature_algorithm> algorithm = signature_from_code(scheme_code);
        if (!algorithm) {
            return fail("unsupported client certificate signature algorithm");
        }
        const byte_vector signature_bytes = config_->certificate_key.sign(*algorithm, view_of(transcript_));
        byte_vector certificate_verify;
        put_u16(certificate_verify, scheme_code);
        put_u16(certificate_verify, static_cast<uint16_t>(signature_bytes.size()));
        put_bytes(certificate_verify, view_of(signature_bytes));
        add_handshake(handshake_certificate_verify, view_of(certificate_verify), false);
    }
    byte_vector master_seed(client_random_.begin(), client_random_.end());
    master_seed.insert(master_seed.end(), server_random_.begin(), server_random_.end());
    const byte_vector master =
            extended_master_secret_
                    ? tls12_prf(suite_hash(), view_of(pre_master), "extended master secret", view_of(ems_session_hash),
                                48)
                    : tls12_prf(suite_hash(), view_of(pre_master), "master secret", view_of(master_seed), 48);
    master_secret_ = master;
    const byte_t change_cipher_spec = 1;
    add_record(tls_content_type::change_cipher_spec, 0, const_byte_view(&change_cipher_spec, 1));
    if (!install_write_keys(master, client_random_, server_random_)) {
        return false;
    }
    const byte_vector client_verify =
            tls12_prf(suite_hash(), view_of(master), "client finished", view_of(transcript_hash()), 12);
    client_verify_data_ = client_verify;
    add_handshake(handshake_finished, view_of(client_verify), true);
    if (!send_flight(true)) {
        return false;
    }

    const byte_vector expected_server_verify =
            tls12_prf(suite_hash(), view_of(master), "server finished", view_of(transcript_hash()), 12);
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
        return fail("expected server Finished");
    }
    if (!constant_time_equal(view_of(expected_server_verify), view_of(body))) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
        return fail("server Finished verification failed");
    }
    append_received(type, sequence, view_of(body));
    server_verify_data_ = body;
    if (config_->verify_peer) {
        if (peer_chain_.empty()) {
            return fail("server certificate is missing");
        }
        const x509_verify_result result = config_->trust_store.verify(
                peer_chain_, sni_hostname_.empty() ? config_->sni.view() : sni_hostname_.view(), config_->verify_depth,
                x509_purpose::server_auth);
        if (!result) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::bad_certificate));
            return fail("server certificate verification failed");
        }
    }
    peer_verified_ = true;
    established_ = true;
    flight_timed_ = false;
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
    if (!parse_client_hello(view_of(body), initial)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
        return fail("malformed ClientHello");
    }
    if (initial.version != dtls_version_wire) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("unsupported DTLS version");
    }
    if (has_extension(initial.extensions, extension_supported_versions)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("DTLS 1.3 is not supported");
    }
    append_received(type, sequence, view_of(body));

    const byte_vector expected_cookie = compute_cookie(view_of(body));
    if (expected_cookie.empty()) {
        return fail("failed to compute the DTLS cookie");
    }
    bool cookie_accepted = initial.cookie.size() == expected_cookie.size() &&
                           constant_time_equal(initial.cookie, view_of(expected_cookie));
    if (!cookie_accepted) {
        byte_vector hello_verify;
        put_u16(hello_verify, dtls_version_wire);
        put_u8(hello_verify, static_cast<uint8_t>(expected_cookie.size()));
        put_bytes(hello_verify, view_of(expected_cookie));
        begin_flight();
        add_handshake(handshake_hello_verify_request, view_of(hello_verify), false, false);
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
            if (!parse_client_hello(view_of(body), retry)) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
                return fail("malformed ClientHello");
            }
            if (retry.version != dtls_version_wire) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
                return fail("unsupported DTLS version");
            }
            cookie_accepted = retry.cookie.size() == expected_cookie.size() &&
                              constant_time_equal(retry.cookie, view_of(expected_cookie));
            if (!cookie_accepted) {
                begin_flight();
                add_handshake(handshake_hello_verify_request, view_of(hello_verify), false, false);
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
        append_received(type, sequence, view_of(body));
    }

    client_hello_info hello;
    if (!parse_client_hello(view_of(body), hello)) {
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
        reader sni(server_name.data(), server_name.size());
        uint16_t list_length = 0;
        uint8_t name_type = 0;
        uint16_t name_length = 0;
        const_byte_view name{};
        if (sni.u16(list_length) && sni.u8(name_type) && sni.u16(name_length) && sni.bytes(name_length, name) &&
            name_type == 0 && name_length > 0) {
            sni_hostname_ = string(reinterpret_cast<const char*>(name.data()), name.size());
        }
    }
    if (config_ && !config_->alpn.empty()) {
        const_byte_view alpn_value{};
        if (find_extension(hello.extensions, extension_alpn, alpn_value)) {
            reader alpn(alpn_value.data(), alpn_value.size());
            uint16_t list_length = 0;
            const_byte_view list{};
            if (alpn.u16(list_length) && alpn.bytes(list_length, list)) {
                reader protocols(list.data(), list.size());
                while (!protocols.at_end() && alpn_.empty()) {
                    uint8_t length = 0;
                    const_byte_view protocol{};
                    if (!protocols.u8(length) || !protocols.bytes(length, protocol)) {
                        break;
                    }
                    const string candidate(reinterpret_cast<const char*>(protocol.data()), protocol.size());
                    for (const string& configured: config_->alpn) {
                        if (configured == candidate) {
                            alpn_ = candidate;
                            break;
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
            const uint16_t offered = static_cast<uint16_t>((hello.suites[index] << 8) | hello.suites[index + 1]);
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
    if (extended_master_secret_) {
        const byte_vector extension = make_extension(extension_extended_master_secret, byte_vector());
        server_extensions.insert(server_extensions.end(), extension.begin(), extension.end());
    }
    if (has_extension(hello.extensions, extension_renegotiation_info)) {
        const byte_vector extension = make_extension(extension_renegotiation_info, byte_vector(1, 0));
        server_extensions.insert(server_extensions.end(), extension.begin(), extension.end());
    }
    if (!alpn_.empty()) {
        byte_vector list;
        put_u8(list, static_cast<uint8_t>(alpn_.size()));
        put_bytes(list, alpn_.view());
        byte_vector data;
        put_u16(data, static_cast<uint16_t>(list.size()));
        put_bytes(data, view_of(list));
        const byte_vector extension = make_extension(extension_alpn, data);
        server_extensions.insert(server_extensions.end(), extension.begin(), extension.end());
    }
    byte_vector server_hello;
    put_u16(server_hello, dtls_version_wire);
    put_bytes(server_hello, view_of(server_random_));
    put_u8(server_hello, 0);
    put_u16(server_hello, static_cast<uint16_t>(suite_));
    put_u8(server_hello, 0);
    put_u16(server_hello, static_cast<uint16_t>(server_extensions.size()));
    put_bytes(server_hello, view_of(server_extensions));
    add_handshake(handshake_server_hello, view_of(server_hello), false);
    {
        const byte_vector certificate = make_certificate12(config_->certificate_chain);
        add_handshake(handshake_certificate, view_of(certificate), false);
    }
    byte_vector params;
    put_u8(params, 3);
    put_u16(params, 0x001d);
    put_u8(params, 32);
    put_bytes(params, const_byte_view(server_public.data(), server_public.size()));
    byte_vector signed_data(client_random_.begin(), client_random_.end());
    signed_data.insert(signed_data.end(), server_random_.begin(), server_random_.end());
    signed_data.insert(signed_data.end(), params.begin(), params.end());
    const uint16_t scheme_code = rsa ? 0x0401 : 0x0403;
    const optional<signature_algorithm> scheme = signature_from_code(scheme_code);
    if (!scheme) {
        return fail("unsupported server signature algorithm");
    }
    const byte_vector signature = config_->certificate_key.sign(*scheme, view_of(signed_data));
    byte_vector server_key_exchange = params;
    put_u16(server_key_exchange, scheme_code);
    put_u16(server_key_exchange, static_cast<uint16_t>(signature.size()));
    put_bytes(server_key_exchange, view_of(signature));
    add_handshake(handshake_server_key_exchange, view_of(server_key_exchange), false);

    const bool request_client_certificate = config_->require_client_certificate || config_->verify_peer;
    if (request_client_certificate) {
        client_cert_requested_ = true;
        byte_vector certificate_request;
        byte_vector types;
        put_u8(types, 2);
        put_u8(types, 1);
        put_u8(types, 64);
        put_u8(certificate_request, static_cast<uint8_t>(types.size()));
        put_bytes(certificate_request, view_of(types));
        byte_vector algorithms;
        put_u16(algorithms, 8);
        put_u16(algorithms, 0x0401);
        put_u16(algorithms, 0x0403);
        put_u16(algorithms, 0x0501);
        put_u16(algorithms, 0x0503);
        put_u16(certificate_request, static_cast<uint16_t>(algorithms.size()));
        put_bytes(certificate_request, view_of(algorithms));
        put_u16(certificate_request, 0);
        add_handshake(handshake_certificate_request, view_of(certificate_request), false);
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
            if (!parse_certificate(view_of(body), chain)) {
                return false;
            }
            if (!verify_client_certificate(chain)) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::bad_certificate));
                return false;
            }
            client_chain = _NEFORCE move(chain);
            client_certificate_seen = true;
            append_received(type, sequence, view_of(body));
        } else if (type == handshake_client_key_exchange) {
            client_key_exchange = body;
            got_key_exchange = true;
            append_received(type, sequence, view_of(body));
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
    reader key_exchange(client_key_exchange.data(), client_key_exchange.size());
    uint8_t public_length = 0;
    const_byte_view client_public_view{};
    if (!key_exchange.u8(public_length) || !key_exchange.bytes(public_length, client_public_view) ||
        public_length != 32) {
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
        reader certificate_verify(body.data(), body.size());
        uint16_t client_scheme_code = 0;
        uint16_t client_signature_length = 0;
        const_byte_view client_signature{};
        if (!certificate_verify.u16(client_scheme_code) || !certificate_verify.u16(client_signature_length) ||
            !certificate_verify.bytes(client_signature_length, client_signature)) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
            return fail("malformed client CertificateVerify");
        }
        const optional<signature_algorithm> client_algorithm = signature_from_code(client_scheme_code);
        if (!client_algorithm) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("unsupported client CertificateVerify algorithm");
        }
        const public_key leaf_key = client_chain.front().subject_public_key();
        if (!leaf_key.is_valid() || !leaf_key.verify(*client_algorithm, view_of(transcript_), client_signature)) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
            return fail("client CertificateVerify signature verification failed");
        }
        append_received(type, sequence, view_of(body));
    }
    x25519_public_key client_public_key{};
    for (size_t index = 0; index < 32; ++index) {
        client_public_key[index] = client_public_view[index];
    }
    const x25519_public_key shared = x25519::exchange(server_private, client_public_key);
    const byte_vector pre_master(shared.begin(), shared.end());
    byte_vector master_seed(client_random_.begin(), client_random_.end());
    master_seed.insert(master_seed.end(), server_random_.begin(), server_random_.end());
    const byte_vector master =
            extended_master_secret_
                    ? tls12_prf(suite_hash(), view_of(pre_master), "extended master secret", view_of(ems_session_hash),
                                48)
                    : tls12_prf(suite_hash(), view_of(pre_master), "master secret", view_of(master_seed), 48);
    master_secret_ = master;
    const byte_vector expected_client_verify =
            tls12_prf(suite_hash(), view_of(master), "client finished", view_of(transcript_hash()), 12);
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
    if (!constant_time_equal(view_of(expected_client_verify), view_of(body))) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
        return fail("client Finished verification failed");
    }
    append_received(type, sequence, view_of(body));
    client_verify_data_ = body;

    begin_flight();
    const byte_t change_cipher_spec = 1;
    add_record(tls_content_type::change_cipher_spec, 0, const_byte_view(&change_cipher_spec, 1));
    if (!install_write_keys(master, client_random_, server_random_)) {
        return false;
    }
    const byte_vector server_verify =
            tls12_prf(suite_hash(), view_of(master), "server finished", view_of(transcript_hash()), 12);
    server_verify_data_ = server_verify;
    add_handshake(handshake_finished, view_of(server_verify), true);
    if (!send_flight(true)) {
        return false;
    }
    flight_timed_ = false;
    established_ = true;
    peer_verified_ = true;
    return true;
}

NEFORCE_END_NAMESPACE__
