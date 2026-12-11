#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/time/duration.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/socket_base.hpp>
#include "dtls13_connection.hpp"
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
    constexpr uint8_t handshake_client_hello = 1;
    constexpr uint8_t handshake_server_hello = 2;
    constexpr uint8_t handshake_encrypted_extensions = 8;
    constexpr uint8_t handshake_certificate = 11;
    constexpr uint8_t handshake_certificate_verify = 15;
    constexpr uint8_t handshake_finished = 20;
    constexpr uint8_t handshake_message_hash = 254;
    constexpr uint16_t extension_server_name = 0x0000;
    constexpr uint16_t extension_supported_groups = 0x000a;
    constexpr uint16_t extension_signature_algorithms = 0x000d;
    constexpr uint16_t extension_alpn = 0x0010;
    constexpr uint16_t extension_supported_versions = 0x002b;
    constexpr uint16_t extension_cookie = 0x002c;
    constexpr uint16_t extension_key_share = 0x0033;
    constexpr uint16_t dtls13_version_extension = 0xFEFC;
    constexpr size_t dtls13_datagram_buffer_size = 65535;

    const byte_t hello_retry_random[32] = {0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C,
                                           0x02, 0x1E, 0x65, 0xB8, 0x91, 0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB,
                                           0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C};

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
    void put_bytes(byte_vector& out, const const_byte_view data) { out.insert(out.end(), data.begin(), data.end()); }
    void put_bytes(byte_vector& out, const string_view text) {
        out.insert(out.end(), reinterpret_cast<const byte_t*>(text.data()),
                   reinterpret_cast<const byte_t*>(text.data()) + text.size());
    }
    const_byte_view view_of(const byte_vector& data) { return const_byte_view(data.data(), data.size()); }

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
            const uint16_t current = static_cast<uint16_t>((extensions[position] << 8) | extensions[position + 1]);
            const uint16_t length = static_cast<uint16_t>((extensions[position + 2] << 8) | extensions[position + 3]);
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

    void put_u32(byte_vector& out, const uint32_t value) {
        out.push_back(static_cast<byte_t>((value >> 24) & 0xFFU));
        out.push_back(static_cast<byte_t>((value >> 16) & 0xFFU));
        out.push_back(static_cast<byte_t>((value >> 8) & 0xFFU));
        out.push_back(static_cast<byte_t>(value & 0xFFU));
    }

    byte_vector make_certificate13(const vector<x509_cert>& chain) {
        byte_vector list;
        for (const x509_cert& certificate: chain) {
            const byte_vector der = certificate.der();
            put_u24(list, static_cast<uint32_t>(der.size()));
            put_bytes(list, view_of(der));
            put_u16(list, 0);
        }
        byte_vector body;
        put_u8(body, 0);
        put_u24(body, static_cast<uint32_t>(list.size()));
        put_bytes(body, view_of(list));
        return body;
    }

    byte_vector make_signature_content(const char* context, const_byte_view transcript_hash) {
        byte_vector content(64, 0x20);
        const size_t context_length = std::strlen(context);
        content.insert(content.end(), context, context + context_length);
        content.push_back(0);
        put_bytes(content, transcript_hash);
        return content;
    }

    uint16_t preferred_signature_scheme(const private_key& key) {
        switch (key.type()) {
            case public_key::algorithm::rsa:
                return 0x0804;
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
        return 0x0804;
    }

    bool parse_signature_header(const const_byte_view body, uint16_t& scheme, const_byte_view& signature) {
        reader input(body.data(), body.size());
        uint16_t length = 0;
        if (!input.u16(scheme) || !input.u16(length) || !input.bytes(length, signature)) {
            return false;
        }
        return true;
    }

    int64_t steady_milliseconds() noexcept {
        return time_cast<milliseconds>(steady_clock::now().since_epoch()).count();
    }

    tls_hash hash_for_suite(const tls_cipher_suite suite) noexcept {
        return suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
    }

    struct client_hello_view {
        uint16_t version{0};
        const_byte_view random{};
        const_byte_view session_id{};
        const_byte_view cookie{};
        const_byte_view suites{};
        const_byte_view compression{};
        const_byte_view extensions{};
    };

    bool parse_client_hello(const const_byte_view body, client_hello_view& view) {
        reader input(body.data(), body.size());
        uint8_t session_length = 0;
        uint8_t cookie_length = 0;
        uint16_t suites_length = 0;
        uint8_t compression_length = 0;
        uint16_t extensions_length = 0;
        return input.u16(view.version) && input.bytes(32, view.random) && input.u8(session_length) &&
               input.bytes(session_length, view.session_id) && input.u8(cookie_length) &&
               input.bytes(cookie_length, view.cookie) && input.u16(suites_length) &&
               input.bytes(suites_length, view.suites) && input.u8(compression_length) &&
               input.bytes(compression_length, view.compression) && input.u16(extensions_length) &&
               input.bytes(extensions_length, view.extensions);
    }
} // namespace

namespace {
    struct psk_offer {
        bool valid{false};
        const_byte_view ticket{};
        const_byte_view binder{};
        size_t binder_offset{0};
        uint32_t age{0};
    };

    psk_offer locate_psk(const const_byte_view body, const const_byte_view extensions) {
        psk_offer offer;
        const_byte_view value{};
        if (!find_extension(extensions, 0x0029, value)) {
            return offer;
        }
        const size_t base = static_cast<size_t>(value.data() - body.data());
        reader input(value.data(), value.size());
        uint16_t identities_length = 0;
        const_byte_view identities{};
        uint16_t binders_length = 0;
        uint8_t binder_length = 0;
        const_byte_view binder{};
        if (!input.u16(identities_length) || !input.bytes(identities_length, identities)) {
            return offer;
        }
        if (!input.u16(binders_length) || !input.u8(binder_length) || !input.bytes(binder_length, binder)) {
            return offer;
        }
        reader identity(identities.data(), identities.size());
        uint16_t ticket_length = 0;
        const_byte_view ticket{};
        const_byte_view age_bytes{};
        if (!identity.u16(ticket_length) || !identity.bytes(ticket_length, ticket) || !identity.bytes(4, age_bytes)) {
            return offer;
        }
        uint32_t age = 0;
        for (size_t index = 0; index < 4; ++index) {
            age = (age << 8) | age_bytes[index];
        }
        offer.valid = true;
        offer.age = age;
        offer.ticket = ticket;
        offer.binder = binder;
        offer.binder_offset = static_cast<size_t>(binder.data() - body.data()) - 3;
        return offer;
    }

    string session_key(const const_byte_view ticket, const string& sni, const string& alpn) {
        string key(reinterpret_cast<const char*>(ticket.data()), ticket.size());
        key.push_back('\0');
        key += sni;
        key.push_back('\0');
        key += alpn;
        return key;
    }

    mutex early_replay_mutex;
    flat_unordered_map<string, int64_t> early_replay_used;

    byte_vector expand_label(const tls_hash hash, const const_byte_view secret, const char* label,
                             const const_byte_view context, const size_t length) {
        return tls_hkdf_expand_label(hash, secret, string_view(label), context, length);
    }

    byte_vector hkdf_extract(const tls_hash hash, const const_byte_view salt, const const_byte_view ikm) {
        return tls_hkdf_extract(hash, salt, ikm);
    }

    byte_vector message_hash_transcript(const tls_hash hash, const byte_vector& transcript) {
        const byte_vector digest = tls_hash_digest(hash, transcript.view());
        byte_vector out;
        out.push_back(handshake_message_hash);
        out.push_back(0);
        out.push_back(0);
        out.push_back(static_cast<byte_t>(digest.size()));
        out.insert(out.end(), digest);
        return out;
    }
} // namespace


ssl_context::dtls13_connection::dtls13_connection(shared_ptr<tls_context_config> config, const int fd) :
config_(move(config)),
fd_(fd) {}

void ssl_context::dtls13_connection::reset(shared_ptr<tls_context_config> config, const int fd) {
    config_ = move(config);
    fd_ = fd;
    is_server_ = false;
    established_ = false;
    peer_verified_ = false;
    version_ = tls_version::tls_1_3;
    suite_ = tls_cipher_suite::tls_aes_128_gcm_sha256;
    sni_hostname_.clear();
    alpn_.clear();
    last_error_.clear();
    peer_chain_.clear();
    transcript_.clear();
    read_buffer_.clear();
    client_random_.clear();
    server_random_.clear();
    cookie_.clear();
    client_private_.clear();
    client_public_.clear();
    server_private_.clear();
    server_public_.clear();
    early_secret_.clear();
    handshake_secret_.clear();
    master_secret_.clear();
    client_handshake_secret_.clear();
    server_handshake_secret_.clear();
    client_application_secret_.clear();
    server_application_secret_.clear();
    client_verify_data_.clear();
    server_verify_data_.clear();
    handshake_read_ = dtls13_record_layer();
    handshake_write_ = dtls13_record_layer();
    application_read_ = dtls13_record_layer();
    application_write_ = dtls13_record_layer();
    handshake_keys_ready_ = false;
    application_keys_ready_ = false;
    reassembler_.reset();
    next_send_sequence_ = 0;
    plain_sequence_ = 0;
    flight_.clear();
    flight_active_ = false;
    flight_timed_ = false;
    awaiting_response_ = false;
    retransmit_count_ = 0;
    flight_deadline_ms_ = 0;
    last_resend_ms_ = 0;
    close_notify_received_ = false;
    close_notify_sent_ = false;
    hrr_sent_ = false;
    hrr_received_ = false;
    acked_ = false;
    session_.reset();
    psk_ticket_.clear();
    psk_.clear();
    psk_mode_ = false;
    session_reused_ = false;
    resumption_master_secret_.clear();
    ticket_age_add_ = 0;
    early_data_offered_ = false;
    early_data_max_ = 0;
    psk_binder_offset_ = 0;
}

void ssl_context::dtls13_connection::set_sni_hostname(const string& hostname) { sni_hostname_ = hostname; }

void ssl_context::dtls13_connection::set_retransmit_timeout(const unsigned int milliseconds) {
    retransmit_initial_ms_ = milliseconds == 0 ? 1 : milliseconds;
}

void ssl_context::dtls13_connection::set_max_retransmissions(const size_t count) { max_retransmissions_ = count; }

void ssl_context::dtls13_connection::set_fragment_size(const size_t size) {
    fragment_size_ = size == 0 ? 1024 : (size > 16000 ? 16000 : size);
}

void ssl_context::dtls13_connection::set_handshake_timeout(const unsigned int milliseconds) {
    handshake_timeout_ms_ = milliseconds == 0 ? 1 : milliseconds;
}

void ssl_context::dtls13_connection::set_early_data_age_tolerance(const int64_t milliseconds) {
    early_data_age_tolerance_ms_ = milliseconds;
}

void ssl_context::dtls13_connection::set_early_data_age_offset(const int64_t milliseconds) {
    early_data_age_offset_ms_ = milliseconds;
}

bool ssl_context::dtls13_connection::fail(const char* message) {
    if (last_error_.empty()) {
        last_error_ = message;
    }
    return false;
}

bool ssl_context::dtls13_connection::is_valid() const noexcept { return config_ != nullptr && fd_ >= 0; }

bool ssl_context::dtls13_connection::is_established() const noexcept { return established_; }

const string& ssl_context::dtls13_connection::last_error() const noexcept { return last_error_; }

void* ssl_context::dtls13_connection::native_handle() noexcept { return this; }

int ssl_context::dtls13_connection::pending() const noexcept { return static_cast<int>(read_buffer_.size()); }

x509_cert ssl_context::dtls13_connection::peer_certificate() const {
    return peer_chain_.empty() ? x509_cert() : peer_chain_.front();
}

bool ssl_context::dtls13_connection::verify_peer() const noexcept { return peer_verified_; }

string ssl_context::dtls13_connection::cipher_name() const { return string(cipher_suite_name(suite_)); }

string ssl_context::dtls13_connection::version_name() const { return string("DTLSv1.3"); }

tls_version ssl_context::dtls13_connection::protocol_version() const noexcept { return tls_version::tls_1_3; }

string ssl_context::dtls13_connection::alpn_negotiated() const { return alpn_; }

bool ssl_context::dtls13_connection::session_reused() const noexcept { return session_reused_; }

bool ssl_context::dtls13_connection::session_resumable() const noexcept {
    return session_ != nullptr && session_->resumable();
}
shared_ptr<tls_session> ssl_context::dtls13_connection::session() const { return session_; }

void ssl_context::dtls13_connection::set_session(shared_ptr<tls_session> session) { session_ = move(session); }

void ssl_context::dtls13_connection::poll_session_tickets() {}

bool ssl_context::dtls13_connection::write_early_data(const void* buffer, const size_t size) {
    if (established_ || early_data_sent_ || buffer == nullptr || size == 0 || size > early_data_limit_) {
        return false;
    }
    if (session_ == nullptr || !session_->resumable() || session_->version() != tls_version::tls_1_3) {
        return false;
    }
    if (client_random_.empty()) {
        random_fill(client_random_, 32);
    }
    if (client_private_.empty()) {
        const x25519_private_key generated_private = x25519::generate_private();
        const x25519_public_key generated_public = x25519::public_from_private(generated_private);
        client_private_.assign(generated_private.data(), generated_private.data() + generated_private.size());
        client_public_.assign(generated_public.data(), generated_public.data() + generated_public.size());
    }
    psk_.assign(session_->secret().begin(), session_->secret().end());
    psk_ticket_.assign(session_->ticket().begin(), session_->ticket().end());
    psk_mode_ = true;
    suite_ = session_->cipher_suite();
    early_data_offered_ = true;
    begin_flight();
    byte_vector hello = make_client_hello();
    if (!apply_psk_binder(hello)) {
        return false;
    }
    add_handshake(handshake_client_hello, view_of(hello), 0);
    client_hello_transcript_ = transcript_;
    if (!send_flight(true)) {
        return false;
    }
    const tls_hash hash = suite_hash();
    const size_t hash_length = tls_hash_size(hash);
    const byte_vector zeros(hash_length, 0);
    early_secret_ = tls_hkdf_extract(hash, view_of(zeros), view_of(psk_));
    client_early_secret_ =
            tls13_derive_secret(hash, view_of(early_secret_), "c e traffic", view_of(client_hello_transcript_));
    if (!install_epoch(1, client_early_secret_, early_write_)) {
        return false;
    }
    early_keys_ready_ = true;
    early_data_sent_ = true;
    const byte_vector record = early_write_.seal(tls_content_type::application_data,
                                                 const_byte_view(static_cast<const byte_t*>(buffer), size));
    return !record.empty() && send_datagram(record);
}

bool ssl_context::dtls13_connection::send_datagram(const byte_vector& datagram) {
    if (datagram.empty()) {
        return fail("empty DTLS datagram");
    }
    const int sent = ::send(fd_, reinterpret_cast<const char*>(datagram.data()), static_cast<int>(datagram.size()), 0);
    if (sent < 0) {
        return fail("send failed");
    }
    return true;
}

int ssl_context::dtls13_connection::wait_datagram(byte_vector& datagram, const unsigned int timeout_ms) {
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(fd_, &read_set);
    timeval timeout{};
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
    byte_t buffer[dtls13_datagram_buffer_size];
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

tls_hash ssl_context::dtls13_connection::suite_hash() const { return hash_for_suite(suite_); }

byte_vector ssl_context::dtls13_connection::transcript_hash() const {
    return tls_hash_digest(suite_hash(), view_of(transcript_));
}

void ssl_context::dtls13_connection::append_transcript(const uint8_t type, const const_byte_view body) {
    transcript_.push_back(type);
    put_u24(transcript_, static_cast<uint32_t>(body.size()));
    put_bytes(transcript_, body);
}

void ssl_context::dtls13_connection::append_received(const uint8_t type, const uint16_t /*sequence*/,
                                                     const const_byte_view body) {
    append_transcript(type, body);
}

byte_vector ssl_context::dtls13_connection::finished_verify_data(const byte_vector& finished_key) const {
    return tls_hmac(suite_hash(), view_of(finished_key), view_of(transcript_hash()));
}

bool ssl_context::dtls13_connection::install_epoch(const uint16_t epoch, const byte_vector& secret,
                                                   dtls13_record_layer& layer) {
    const tls_hash hash = suite_hash();
    const size_t key_length = suite_ == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 32 : 16;
    const byte_vector key = tls_hkdf_expand_label(hash, view_of(secret), "key", const_byte_view(), key_length);
    const byte_vector iv = tls_hkdf_expand_label(hash, view_of(secret), "iv", const_byte_view(), 12);
    if (key.empty() || iv.empty()) {
        return fail("failed to derive DTLS 1.3 traffic keys");
    }
    layer.init(epoch, suite_, view_of(secret), view_of(key), view_of(iv));
    return true;
}

bool ssl_context::dtls13_connection::send_alert(const uint8_t level, const uint8_t description) {
    try {
        const byte_t alert[2] = {level, description};
        byte_vector record;
        if (application_keys_ready_) {
            record = application_write_.seal(tls_content_type::alert, const_byte_view(alert, 2));
        } else if (handshake_keys_ready_) {
            record = handshake_write_.seal(tls_content_type::alert, const_byte_view(alert, 2));
        } else {
            record = dtls13_seal_plaintext(tls_content_type::alert, 0, 0, const_byte_view(alert, 2));
        }
        if (record.empty()) {
            return false;
        }
        return send_datagram(record);
    } catch (...) {
        return false;
    }
}

void ssl_context::dtls13_connection::begin_flight() { flight_.clear(); }

void ssl_context::dtls13_connection::add_record(const tls_content_type type, const uint16_t epoch,
                                                const const_byte_view payload) {
    flight_record record;
    record.type = type;
    record.epoch = epoch;
    record.payload.assign(payload.begin(), payload.end());
    flight_.push_back(move(record));
}

void ssl_context::dtls13_connection::add_handshake(const uint8_t type, const const_byte_view body,
                                                   const uint16_t epoch) {
    const uint16_t sequence = next_send_sequence_++;
    append_transcript(type, body);
    size_t fragment = fragment_size_ == 0 ? 1024 : fragment_size_;
    if (body.empty()) {
        add_record(tls_content_type::handshake, epoch, view_of(dtls_serialize_handshake(type, sequence, body)));
        return;
    }
    for (size_t offset = 0; offset < body.size(); offset += fragment) {
        const size_t remaining = body.size() - offset;
        const size_t length = remaining < fragment ? remaining : fragment;
        const byte_vector encoded = dtls_serialize_fragment(type, sequence, body, offset, length);
        add_record(tls_content_type::handshake, epoch, view_of(encoded));
    }
}

bool ssl_context::dtls13_connection::send_flight(const bool timed) {
    for (const flight_record& record: flight_) {
        byte_vector datagram;
        if (record.epoch == 0) {
            datagram = dtls13_seal_plaintext(record.type, 0, plain_sequence_++, view_of(record.payload));
        } else if (record.epoch == 2) {
            if (!handshake_keys_ready_) {
                return fail("DTLS 1.3 handshake keys are not ready");
            }
            datagram = handshake_write_.seal(record.type, view_of(record.payload));
        } else {
            if (!application_keys_ready_) {
                return fail("DTLS 1.3 application keys are not ready");
            }
            datagram = application_write_.seal(record.type, view_of(record.payload));
        }
        if (datagram.empty() || !send_datagram(datagram)) {
            return fail("failed to send DTLS 1.3 flight");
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

bool ssl_context::dtls13_connection::resend_flight() {
    for (const flight_record& record: flight_) {
        byte_vector datagram;
        if (record.epoch == 0) {
            datagram = dtls13_seal_plaintext(record.type, 0, plain_sequence_++, view_of(record.payload));
        } else if (record.epoch == 2) {
            if (!handshake_keys_ready_) {
                return false;
            }
            datagram = handshake_write_.seal(record.type, view_of(record.payload));
        } else {
            if (!application_keys_ready_) {
                return false;
            }
            datagram = application_write_.seal(record.type, view_of(record.payload));
        }
        if (datagram.empty() || !send_datagram(datagram)) {
            return fail("failed to resend DTLS 1.3 flight");
        }
    }
    return true;
}

bool ssl_context::dtls13_connection::retransmit_flight() {
    if (flight_.empty()) {
        return true;
    }
    if (retransmit_count_ >= max_retransmissions_) {
        return fail("DTLS 1.3 handshake retransmission limit reached");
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

bool ssl_context::dtls13_connection::respond_to_duplicate() {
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

void ssl_context::dtls13_connection::cancel_flight() noexcept { flight_active_ = false; }

bool ssl_context::dtls13_connection::send_ack() {
    const byte_vector body = dtls13_record_layer::serialize_ack(vector<dtls13_record_number>());
    const byte_vector record = dtls13_seal_plaintext(static_cast<tls_content_type>(dtls13_content_type_ack), 3,
                                                     plain_sequence_++, view_of(body));
    if (record.empty()) {
        return false;
    }
    return send_datagram(record);
}

bool ssl_context::dtls13_connection::process_datagram(const const_byte_view datagram, bool& duplicate,
                                                      bool& ack_received) {
    size_t offset = 0;
    while (offset < datagram.size()) {
        const byte_t first = datagram[offset];
        const const_byte_view rest(datagram.data() + offset, datagram.size() - offset);
        if (first == dtls13_content_type_ack) {
            size_t consumed = 0;
            tls_content_type type{};
            uint16_t epoch = 0;
            uint64_t sequence = 0;
            byte_vector payload;
            if (!dtls13_open_plaintext(rest, consumed, type, epoch, sequence, payload)) {
                return true;
            }
            if (dtls13_record_layer::parse_ack(view_of(payload))) {
                ack_received = true;
                flight_active_ = false;
                awaiting_response_ = false;
            }
            offset += consumed;
            continue;
        }
        if (first == 20 || first == 21 || first == 22 || first == 23 || first == 24) {
            size_t consumed = 0;
            tls_content_type type{};
            uint16_t epoch = 0;
            uint64_t sequence = 0;
            byte_vector payload;
            if (!dtls13_open_plaintext(rest, consumed, type, epoch, sequence, payload)) {
                return true;
            }
            offset += consumed;
            if (epoch != 0) {
                continue;
            }
            if (type == tls_content_type::handshake) {
                size_t position = 0;
                while (position < payload.size()) {
                    if (payload.size() - position < 12) {
                        return fail("malformed DTLS 1.3 handshake record");
                    }
                    const uint32_t fragment = (static_cast<uint32_t>(payload[position + 9]) << 16) |
                                              (static_cast<uint32_t>(payload[position + 10]) << 8) |
                                              payload[position + 11];
                    const size_t message_size = 12 + fragment;
                    if (position + message_size > payload.size()) {
                        return fail("truncated DTLS 1.3 fragment");
                    }
                    const dtls_handshake_reassembler::feed_result result =
                            reassembler_.feed(const_byte_view(payload.data() + position, message_size));
                    if (result == dtls_handshake_reassembler::feed_result::invalid) {
                        return fail("invalid DTLS 1.3 handshake fragment");
                    }
                    if (result == dtls_handshake_reassembler::feed_result::duplicate) {
                        duplicate = true;
                    }
                    position += message_size;
                }
            } else if (type == tls_content_type::alert) {
                if (payload.size() == 2) {
                    if (payload[1] == static_cast<uint8_t>(tls_alert::close_notify)) {
                        close_notify_received_ = true;
                        established_ = false;
                    } else if (payload[0] == 2) {
                        return fail("peer sent a fatal DTLS 1.3 alert");
                    }
                }
            }
            continue;
        }
        if ((first & 0xE0U) == 0x20U) {
            if (early_candidate_ && !early_keys_ready_ && ((first & 0x03U) == 1)) {
                const size_t sequence_size = (first & 0x08U) != 0 ? 2 : 1;
                size_t record_size = 1 + sequence_size;
                if ((first & 0x10U) != 0) {
                    record_size = rest.size();
                } else if ((first & 0x04U) != 0) {
                    if (rest.size() < record_size + 2) {
                        return true;
                    }
                    const uint16_t length = static_cast<uint16_t>((rest[record_size] << 8) | rest[record_size + 1]);
                    record_size += 2 + length;
                } else {
                    record_size = rest.size();
                }
                if (record_size > rest.size()) {
                    return true;
                }
                pending_early_records_.push_back(byte_vector(rest.begin(), rest.begin() + record_size));
                offset += record_size;
                continue;
            }
            bool opened = false;
            size_t consumed = 0;
            auto inner = tls_content_type::application_data;
            byte_vector payload;
            if (handshake_keys_ready_) {
                const optional<byte_vector> value = handshake_read_.open(rest, consumed, inner);
                if (value) {
                    opened = true;
                    payload = *value;
                }
            }
            if (!opened && early_keys_ready_ && early_data_accepted_ && !established_) {
                size_t early_consumed = 0;
                auto early_inner = tls_content_type::application_data;
                const optional<byte_vector> value = early_read_.open(rest, early_consumed, early_inner);
                if (value) {
                    opened = true;
                    consumed = early_consumed;
                    inner = early_inner;
                    payload = *value;
                }
            }
            if (!opened && application_keys_ready_) {
                size_t app_consumed = 0;
                auto app_inner = tls_content_type::application_data;
                const optional<byte_vector> value = application_read_.open(rest, app_consumed, app_inner);
                if (value) {
                    opened = true;
                    consumed = app_consumed;
                    inner = app_inner;
                    payload = *value;
                }
            }
            if (!opened) {
                const size_t skip = [&]() -> size_t {
                    if (rest.size() < 1) {
                        return rest.size();
                    }
                    const uint8_t flags = rest[0];
                    const size_t sequence_size = (flags & 0x08U) != 0 ? 2 : 1;
                    size_t size = 1 + sequence_size;
                    if ((flags & 0x10U) != 0) {
                        return rest.size();
                    }
                    if ((flags & 0x04U) != 0) {
                        if (rest.size() < size + 2) {
                            return rest.size();
                        }
                        const uint16_t length = static_cast<uint16_t>((rest[size] << 8) | rest[size + 1]);
                        size += 2 + length;
                    } else {
                        size = rest.size();
                    }
                    return size > rest.size() ? rest.size() : size;
                }();
                offset += skip;
                continue;
            }
            offset += consumed;
            if (inner == tls_content_type::handshake) {
                size_t position = 0;
                while (position < payload.size()) {
                    if (payload.size() - position < 12) {
                        return fail("malformed encrypted DTLS 1.3 handshake");
                    }
                    const uint32_t fragment = (static_cast<uint32_t>(payload[position + 9]) << 16) |
                                              (static_cast<uint32_t>(payload[position + 10]) << 8) |
                                              payload[position + 11];
                    const size_t message_size = 12 + fragment;
                    if (position + message_size > payload.size()) {
                        return fail("truncated encrypted fragment");
                    }
                    const dtls_handshake_reassembler::feed_result result =
                            reassembler_.feed(const_byte_view(payload.data() + position, message_size));
                    if (result == dtls_handshake_reassembler::feed_result::invalid) {
                        return fail("invalid encrypted DTLS 1.3 fragment");
                    }
                    if (result == dtls_handshake_reassembler::feed_result::duplicate) {
                        duplicate = true;
                    }
                    position += message_size;
                }
            } else if (inner == tls_content_type::alert) {
                if (payload.size() == 2) {
                    if (payload[1] == static_cast<uint8_t>(tls_alert::close_notify)) {
                        close_notify_received_ = true;
                        established_ = false;
                    } else if (payload[0] == 2) {
                        return fail("peer sent a fatal DTLS 1.3 alert");
                    }
                }
            } else if (inner == tls_content_type::application_data) {
                if (established_) {
                    read_buffer_.insert(read_buffer_.end(), payload.begin(), payload.end());
                } else if (early_data_accepted_) {
                    if (early_bytes_ + payload.size() > early_data_limit_) {
                        early_data_accepted_ = false;
                        read_buffer_.clear();
                    } else {
                        early_bytes_ += payload.size();
                        read_buffer_.insert(read_buffer_.end(), payload.begin(), payload.end());
                    }
                }
            }
            continue;
        }
        return true;
    }
    return true;
}

bool ssl_context::dtls13_connection::wait_for_handshake_data(bool& duplicate) {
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
            return fail("DTLS 1.3 handshake timeout");
        }
        bool ack_received = false;
        if (!process_datagram(view_of(datagram), duplicate, ack_received)) {
            return false;
        }
        return true;
    }
}

bool ssl_context::dtls13_connection::receive_handshake(uint8_t& type, uint16_t& sequence, byte_vector& body) {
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

ssize_t ssl_context::dtls13_connection::read(void* buffer, const size_t size) {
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
            (void) fail("DTLS 1.3 read timeout");
            return -1;
        }
        bool duplicate = false;
        bool ack_received = false;
        if (!process_datagram(view_of(datagram), duplicate, ack_received)) {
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
    std::memcpy(buffer, read_buffer_.data(), count);
    read_buffer_.erase(read_buffer_.begin(), read_buffer_.begin() + static_cast<byte_vector::difference_type>(count));
    return static_cast<ssize_t>(count);
}

ssize_t ssl_context::dtls13_connection::write(const void* buffer, const size_t size) {
    if (!established_ || !application_keys_ready_ || buffer == nullptr || size == 0) {
        return -1;
    }
    size_t offset = 0;
    while (offset < size) {
        const size_t remaining = size - offset;
        const size_t chunk = remaining > dtls13_max_plaintext ? dtls13_max_plaintext : remaining;
        const byte_vector record =
                application_write_.seal(tls_content_type::application_data,
                                        const_byte_view(static_cast<const byte_t*>(buffer) + offset, chunk));
        if (record.empty() || !send_datagram(record)) {
            return -1;
        }
        offset += chunk;
    }
    return static_cast<ssize_t>(size);
}

void ssl_context::dtls13_connection::shutdown() noexcept {
    if (!established_) {
        return;
    }
    if (!close_notify_sent_) {
        close_notify_sent_ = true;
        (void) send_alert(1, static_cast<uint8_t>(tls_alert::close_notify));
    }
    established_ = false;
}

void ssl_context::dtls13_connection::close() noexcept {
    established_ = false;
    flight_active_ = false;
    read_buffer_.clear();
    reassembler_.reset();
}

bool ssl_context::dtls13_connection::connect() {
    if (!is_valid()) {
        return fail("connection is not initialized");
    }
    is_server_ = false;
    return handshake_client();
}

void ssl_context::dtls13_connection::accept() {
    if (!is_valid()) {
        (void) fail("connection is not initialized");
        return;
    }
    is_server_ = true;
    if (!handshake_server()) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
    }
}

byte_vector ssl_context::dtls13_connection::cookie_for(const const_byte_view client_hello) const {
    client_hello_view view;
    if (!parse_client_hello(client_hello, view)) {
        return {};
    }
    const_byte_view key_share{};
    if (!find_extension(view.extensions, extension_key_share, key_share)) {
        return {};
    }
    byte_vector context(view.random.begin(), view.random.end());
    context.insert(context.end(), key_share.begin(), key_share.end());
    byte_vector key = config_ ? config_->ticket_key : byte_vector();
    if (key.empty()) {
        key.resize(32, 0x5AU);
    }
    return tls_hmac(tls_hash::sha256, view_of(key), view_of(context));
}

byte_vector ssl_context::dtls13_connection::make_client_hello() {
    byte_vector body;
    put_u16(body, dtls13_legacy_version);
    put_bytes(body, view_of(client_random_));
    put_u8(body, 0);
    put_u8(body, static_cast<uint8_t>(cookie_.size()));
    put_bytes(body, view_of(cookie_));
    put_u16(body, 4);
    put_u16(body, static_cast<uint16_t>(tls_cipher_suite::tls_aes_128_gcm_sha256));
    put_u16(body, static_cast<uint16_t>(tls_cipher_suite::tls_aes_256_gcm_sha384));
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
        const byte_vector ext = make_extension(extension_server_name, list);
        extensions.insert(extensions.end(), ext.begin(), ext.end());
    }
    {
        byte_vector data;
        put_u8(data, 2);
        put_u16(data, dtls13_version_extension);
        const byte_vector ext = make_extension(extension_supported_versions, data);
        extensions.insert(extensions.end(), ext.begin(), ext.end());
    }
    {
        byte_vector data;
        put_u16(data, 2);
        put_u16(data, 0x001d);
        const byte_vector ext = make_extension(extension_supported_groups, data);
        extensions.insert(extensions.end(), ext.begin(), ext.end());
    }
    {
        const uint16_t schemes[] = {0x0804, 0x0805, 0x0403, 0x0503, 0x0401, 0x0501};
        byte_vector data;
        put_u16(data, static_cast<uint16_t>(sizeof(schemes)));
        for (const uint16_t scheme: schemes) {
            put_u16(data, scheme);
        }
        const byte_vector ext = make_extension(extension_signature_algorithms, data);
        extensions.insert(extensions.end(), ext.begin(), ext.end());
    }
    {
        byte_vector exchange;
        put_u16(exchange, 0x001d);
        put_u16(exchange, 32);
        put_bytes(exchange, view_of(client_public_));
        byte_vector data;
        put_u16(data, static_cast<uint16_t>(exchange.size()));
        put_bytes(data, view_of(exchange));
        const byte_vector ext = make_extension(extension_key_share, data);
        extensions.insert(extensions.end(), ext.begin(), ext.end());
    }
    if (!cookie_.empty()) {
        byte_vector data;
        put_u16(data, static_cast<uint16_t>(cookie_.size()));
        put_bytes(data, view_of(cookie_));
        const byte_vector ext = make_extension(extension_cookie, data);
        extensions.insert(extensions.end(), ext.begin(), ext.end());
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
        const byte_vector ext = make_extension(extension_alpn, data);
        extensions.insert(extensions.end(), ext.begin(), ext.end());
    }
    size_t psk_hash_length = 0;
    if (!psk_.empty()) {
        byte_vector modes;
        put_u8(modes, 1);
        put_u8(modes, 1);
        const byte_vector modes_ext = make_extension(0x002d, modes);
        extensions.insert(extensions.end(), modes_ext.begin(), modes_ext.end());
        if (early_data_offered_) {
            const byte_vector early_ext = make_extension(0x002a, byte_vector());
            extensions.insert(extensions.end(), early_ext.begin(), early_ext.end());
        }
        psk_hash_length = tls_hash_size(hash_for_suite(suite_));
        byte_vector identities;
        put_u16(identities, static_cast<uint16_t>(psk_ticket_.size()));
        put_bytes(identities, view_of(psk_ticket_));
        uint32_t obfuscated_age = 0;
        if (session_ && session_->is_valid()) {
            const auto elapsed = system_clock::now() - session_->created();
            obfuscated_age = static_cast<uint32_t>(elapsed.count() / 1000000) + session_->age_add() +
                             static_cast<uint32_t>(early_data_age_offset_ms_);
        }
        put_u32(identities, obfuscated_age);
        byte_vector binders;
        put_u8(binders, static_cast<uint8_t>(psk_hash_length));
        binders.resize(binders.size() + psk_hash_length, 0);
        byte_vector psk_data;
        put_u16(psk_data, static_cast<uint16_t>(identities.size()));
        put_bytes(psk_data, view_of(identities));
        put_u16(psk_data, static_cast<uint16_t>(binders.size()));
        put_bytes(psk_data, view_of(binders));
        const byte_vector psk_ext = make_extension(0x0029, psk_data);
        extensions.insert(extensions.end(), psk_ext.begin(), psk_ext.end());
    }
    put_u16(body, static_cast<uint16_t>(extensions.size()));
    put_bytes(body, view_of(extensions));
    if (!psk_.empty()) {
        psk_binder_offset_ = body.size() - psk_hash_length - 3;
    }
    return body;
}

byte_vector ssl_context::dtls13_connection::make_server_hello() const {
    byte_vector extensions;
    {
        byte_vector data;
        put_u16(data, dtls13_version_extension);
        const byte_vector ext = make_extension(extension_supported_versions, data);
        extensions.insert(extensions.end(), ext.begin(), ext.end());
    }
    {
        byte_vector data;
        put_u16(data, 0x001d);
        put_u16(data, 32);
        put_bytes(data, view_of(server_public_));
        const byte_vector ext = make_extension(extension_key_share, data);
        extensions.insert(extensions.end(), ext.begin(), ext.end());
    }
    if (psk_mode_) {
        byte_vector data;
        put_u16(data, 0);
        const byte_vector ext = make_extension(0x0029, data);
        extensions.insert(extensions.end(), ext.begin(), ext.end());
    }
    byte_vector body;
    put_u16(body, dtls13_legacy_version);
    put_bytes(body, view_of(server_random_));
    put_u8(body, 0);
    put_u16(body, static_cast<uint16_t>(suite_));
    put_u8(body, 0);
    put_u16(body, static_cast<uint16_t>(extensions.size()));
    put_bytes(body, view_of(extensions));
    return body;
}

bool ssl_context::dtls13_connection::parse_certificate(const const_byte_view body, vector<x509_cert>& chain) {
    reader input(body.data(), body.size());
    uint8_t context_length = 0;
    const_byte_view context{};
    uint32_t list_length = 0;
    const_byte_view list{};
    if (!input.u8(context_length) || !input.bytes(context_length, context) || !input.u24(list_length) ||
        !input.bytes(list_length, list)) {
        return fail("malformed DTLS 1.3 Certificate");
    }
    reader certificates(list.data(), list.size());
    vector<x509_cert> parsed;
    while (!certificates.at_end()) {
        uint32_t length = 0;
        const_byte_view der{};
        uint16_t extension_length = 0;
        if (!certificates.u24(length) || !certificates.bytes(length, der) || !certificates.u16(extension_length) ||
            !certificates.skip(extension_length)) {
            return fail("malformed DTLS 1.3 certificate list");
        }
        const optional<x509_cert> certificate = x509_cert::parse(der);
        if (!certificate) {
            return fail("failed to parse peer certificate");
        }
        parsed.push_back(*certificate);
    }
    if (parsed.empty()) {
        return fail("peer certificate list is empty");
    }
    chain = move(parsed);
    return true;
}

bool ssl_context::dtls13_connection::verify_certificate_verify(const const_byte_view body, const x509_cert& certificate,
                                                               const char* context) {
    uint16_t scheme = 0;
    const_byte_view signature{};
    if (!parse_signature_header(body, scheme, signature)) {
        return fail("malformed CertificateVerify");
    }
    const optional<signature_algorithm> algorithm = [&]() -> optional<signature_algorithm> {
        switch (scheme) {
            case 0x0804:
                return signature_algorithm::rsa_pss_rsae_sha256;
            case 0x0805:
                return signature_algorithm::rsa_pss_rsae_sha384;
            case 0x0403:
                return signature_algorithm::ecdsa_secp256r1_sha256;
            case 0x0503:
                return signature_algorithm::ecdsa_secp384r1_sha384;
            default:
                return none;
        }
    }();
    if (!algorithm) {
        return fail("unsupported CertificateVerify signature scheme");
    }
    const byte_vector content = make_signature_content(context, view_of(transcript_hash()));
    const public_key leaf = certificate.subject_public_key();
    if (!leaf.is_valid() || !leaf.verify(*algorithm, view_of(content), signature)) {
        return fail("CertificateVerify signature verification failed");
    }
    return true;
}

bool ssl_context::dtls13_connection::handshake_client() {
    if (client_random_.empty()) {
        random_fill(client_random_, 32);
    }
    cookie_.clear();
    if (!psk_mode_) {
        psk_.clear();
        psk_ticket_.clear();
        session_reused_ = false;
        if (session_ && session_->resumable() && session_->version() == tls_version::tls_1_3 &&
            session_->secret().size() > 0 && session_->ticket().size() > 0) {
            psk_.assign(session_->secret().begin(), session_->secret().end());
            psk_ticket_.assign(session_->ticket().begin(), session_->ticket().end());
            psk_mode_ = true;
            suite_ = session_->cipher_suite();
        }
    }
    if (client_private_.empty()) {
        const x25519_private_key client_private = x25519::generate_private();
        const x25519_public_key client_public = x25519::public_from_private(client_private);
        client_private_.assign(client_private.data(), client_private.data() + client_private.size());
        client_public_.assign(client_public.data(), client_public.data() + client_public.size());
    }
    if (!early_data_sent_) {
        begin_flight();
        {
            byte_vector hello = make_client_hello();
            if (!apply_psk_binder(hello)) {
                return false;
            }
            add_handshake(handshake_client_hello, view_of(hello), 0);
            client_hello_transcript_ = transcript_;
        }
        if (!send_flight(true)) {
            return false;
        }
    }

    uint8_t type = 0;
    uint16_t sequence = 0;
    byte_vector body;
    while (true) {
        if (!receive_handshake(type, sequence, body)) {
            return false;
        }
        if (type != handshake_server_hello) {
            return fail("expected DTLS 1.3 ServerHello");
        }
        if (body.size() >= 34 && std::memcmp(body.data() + 2, hello_retry_random, 32) == 0) {
            if (hrr_received_) {
                return fail("unexpected second HelloRetryRequest");
            }
            hrr_received_ = true;
            reader input(body.data(), body.size());
            uint16_t legacy = 0;
            const_byte_view random{};
            uint8_t session_length = 0;
            const_byte_view session{};
            uint16_t cipher = 0;
            uint8_t compression = 0;
            uint16_t extensions_length = 0;
            const_byte_view extensions{};
            if (!input.u16(legacy) || !input.bytes(32, random) || !input.u8(session_length) ||
                !input.bytes(session_length, session) || !input.u16(cipher) || !input.u8(compression) ||
                !input.u16(extensions_length) || !input.bytes(extensions_length, extensions)) {
                return fail("malformed HelloRetryRequest");
            }
            suite_ = static_cast<tls_cipher_suite>(cipher);
            if (suite_ != tls_cipher_suite::tls_aes_128_gcm_sha256 &&
                suite_ != tls_cipher_suite::tls_aes_256_gcm_sha384) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
                return fail("server selected an unsupported DTLS 1.3 cipher suite");
            }
            const_byte_view cookie_value{};
            if (!find_extension(extensions, extension_cookie, cookie_value) || cookie_value.size() < 3) {
                return fail("HelloRetryRequest is missing a cookie");
            }
            const uint16_t cookie_length = static_cast<uint16_t>((cookie_value[0] << 8) | cookie_value[1]);
            if (cookie_value.size() < 2 + cookie_length || cookie_length == 0) {
                return fail("malformed HelloRetryRequest cookie");
            }
            cookie_.assign(cookie_value.data() + 2, cookie_value.data() + 2 + cookie_length);
            transcript_ = message_hash_transcript(suite_hash(), transcript_);
            append_received(type, sequence, view_of(body));
            begin_flight();
            {
                byte_vector hello = make_client_hello();
                if (!apply_psk_binder(hello)) {
                    return false;
                }
                add_handshake(handshake_client_hello, view_of(hello), 0);
            }
            if (!send_flight(true)) {
                return false;
            }
            continue;
        }
        append_received(type, sequence, view_of(body));
        reader input(body.data(), body.size());
        uint16_t legacy = 0;
        const_byte_view random{};
        uint8_t session_length = 0;
        const_byte_view session{};
        uint16_t cipher = 0;
        uint8_t compression = 0;
        uint16_t extensions_length = 0;
        const_byte_view extensions{};
        if (!input.u16(legacy) || !input.bytes(32, random) || !input.u8(session_length) ||
            !input.bytes(session_length, session) || !input.u16(cipher) || !input.u8(compression) ||
            !input.u16(extensions_length) || !input.bytes(extensions_length, extensions)) {
            return fail("malformed ServerHello");
        }
        suite_ = static_cast<tls_cipher_suite>(cipher);
        if (suite_ != tls_cipher_suite::tls_aes_128_gcm_sha256 && suite_ != tls_cipher_suite::tls_aes_256_gcm_sha384) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("server selected an unsupported DTLS 1.3 cipher suite");
        }
        const_byte_view versions{};
        if (!find_extension(extensions, extension_supported_versions, versions) || versions.size() != 2 ||
            static_cast<uint16_t>((versions[0] << 8) | versions[1]) != dtls13_version_extension) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
            return fail("server did not select DTLS 1.3");
        }
        const_byte_view key_share{};
        if (!find_extension(extensions, extension_key_share, key_share) || key_share.size() != 36 ||
            static_cast<uint16_t>((key_share[0] << 8) | key_share[1]) != 0x001d ||
            static_cast<uint16_t>((key_share[2] << 8) | key_share[3]) != 32) {
            return fail("unsupported server key share");
        }
        const_byte_view psk_selected{};
        if (!find_extension(extensions, 0x0029, psk_selected)) {
            psk_mode_ = false;
            psk_.clear();
            psk_ticket_.clear();
        } else {
            session_reused_ = true;
        }
        server_random_.assign(random.begin(), random.end());
        server_public_.assign(key_share.data() + 4, key_share.data() + 36);
        break;
    }

    x25519_public_key peer_key{};
    for (size_t index = 0; index < 32; ++index) {
        peer_key[index] = server_public_[index];
    }
    x25519_private_key private_key{};
    for (size_t index = 0; index < 32; ++index) {
        private_key[index] = client_private_[index];
    }
    const x25519_public_key shared = x25519::exchange(private_key, peer_key);
    const byte_vector pre_master(shared.begin(), shared.end());
    const tls_hash hash = suite_hash();
    const size_t hash_length = tls_hash_size(hash);
    const byte_vector zeros(hash_length, 0);
    const const_byte_view psk_ikm = psk_mode_ ? view_of(psk_) : view_of(zeros);
    early_secret_ = tls_hkdf_extract(hash, view_of(zeros), psk_ikm);
    const byte_vector derived = expand_label(hash, view_of(early_secret_), "derived", const_byte_view(), hash_length);
    handshake_secret_ = tls_hkdf_extract(hash, view_of(derived), view_of(pre_master));
    client_handshake_secret_ =
            tls13_derive_secret(hash, view_of(handshake_secret_), "c hs traffic", view_of(transcript_));
    server_handshake_secret_ =
            tls13_derive_secret(hash, view_of(handshake_secret_), "s hs traffic", view_of(transcript_));
    if (!install_epoch(2, server_handshake_secret_, handshake_read_) ||
        !install_epoch(2, client_handshake_secret_, handshake_write_)) {
        return false;
    }
    handshake_keys_ready_ = true;

    bool got_certificate = false;
    bool got_certificate_verify = false;
    while (true) {
        if (!receive_handshake(type, sequence, body)) {
            return false;
        }
        if (type == handshake_encrypted_extensions) {
            reader input(body.data(), body.size());
            uint16_t extensions_length = 0;
            const_byte_view extensions{};
            if (!input.u16(extensions_length) || !input.bytes(extensions_length, extensions)) {
                return fail("malformed EncryptedExtensions");
            }
            const_byte_view alpn{};
            if (find_extension(extensions, extension_alpn, alpn) && alpn.size() >= 3) {
                const uint8_t length = alpn[2];
                if (alpn.size() >= static_cast<size_t>(3 + length)) {
                    alpn_ = string(reinterpret_cast<const char*>(alpn.data() + 3), length);
                }
            }
            const_byte_view early_extension{};
            if (find_extension(extensions, 0x002a, early_extension)) {
                early_data_accepted_ = true;
            }
            append_received(type, sequence, view_of(body));
        } else if (type == handshake_certificate) {
            if (!parse_certificate(view_of(body), peer_chain_)) {
                return false;
            }
            got_certificate = true;
            append_received(type, sequence, view_of(body));
        } else if (type == handshake_certificate_verify) {
            if (!got_certificate) {
                return fail("CertificateVerify before Certificate");
            }
            if (!verify_certificate_verify(view_of(body), peer_chain_.front(), "TLS 1.3, server CertificateVerify")) {
                return false;
            }
            got_certificate_verify = true;
            append_received(type, sequence, view_of(body));
        } else if (type == 13) {
            client_certificate_requested_ = true;
            reader request(body.data(), body.size());
            uint8_t context_length = 0;
            const_byte_view request_context{};
            if (!request.u8(context_length) || !request.bytes(context_length, request_context)) {
                return fail("malformed CertificateRequest");
            }
            client_certificate_context_.assign(request_context.begin(), request_context.end());
            append_received(type, sequence, view_of(body));
        } else if (type == handshake_finished) {
            const byte_vector finished_key =
                    expand_label(hash, view_of(server_handshake_secret_), "finished", const_byte_view(), hash_length);
            const byte_vector expected = finished_verify_data(finished_key);
            if (!constant_time_equal(view_of(expected), view_of(body))) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
                return fail("server Finished verification failed");
            }
            server_verify_data_ = body;
            append_received(type, sequence, view_of(body));
            break;
        } else {
            return fail("unexpected DTLS 1.3 handshake message");
        }
    }
    if (!psk_mode_ && (!got_certificate || !got_certificate_verify)) {
        return fail("incomplete DTLS 1.3 server flight");
    }
    if (config_->verify_peer && !psk_mode_) {
        const x509_verify_result result = config_->trust_store.verify(
                peer_chain_, sni_hostname_.empty() ? config_->sni.view() : sni_hostname_.view(), config_->verify_depth,
                x509_purpose::server_auth);
        if (!result) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::bad_certificate));
            return fail("server certificate verification failed");
        }
    }

    const byte_vector derived_two =
            expand_label(hash, view_of(handshake_secret_), "derived", const_byte_view(), hash_length);
    master_secret_ = tls_hkdf_extract(hash, view_of(derived_two), view_of(zeros));
    client_application_secret_ =
            tls13_derive_secret(hash, view_of(master_secret_), "c ap traffic", view_of(transcript_));
    server_application_secret_ =
            tls13_derive_secret(hash, view_of(master_secret_), "s ap traffic", view_of(transcript_));
    if (!install_epoch(3, server_application_secret_, application_read_) ||
        !install_epoch(3, client_application_secret_, application_write_)) {
        return false;
    }
    application_keys_ready_ = true;

    const byte_vector client_finished_key =
            expand_label(hash, view_of(client_handshake_secret_), "finished", const_byte_view(), hash_length);
    const byte_vector client_verify = finished_verify_data(client_finished_key);
    client_verify_data_ = client_verify;
    begin_flight();
    if (client_certificate_requested_) {
        const bool have_certificate = !config_->certificate_chain.empty() && config_->certificate_key.is_valid();
        byte_vector certificate;
        put_u8(certificate, static_cast<uint8_t>(client_certificate_context_.size()));
        put_bytes(certificate, view_of(client_certificate_context_));
        const byte_vector body_certificates =
                make_certificate13(have_certificate ? config_->certificate_chain : vector<x509_cert>());
        certificate.insert(certificate.end(), body_certificates.begin() + 1, body_certificates.end());
        add_handshake(handshake_certificate, view_of(certificate), 2);
        if (have_certificate) {
            const uint16_t scheme_code = preferred_signature_scheme(config_->certificate_key);
            optional<signature_algorithm> algorithm;
            switch (scheme_code) {
                case 0x0804:
                    algorithm = signature_algorithm::rsa_pss_rsae_sha256;
                    break;
                case 0x0805:
                    algorithm = signature_algorithm::rsa_pss_rsae_sha384;
                    break;
                case 0x0403:
                    algorithm = signature_algorithm::ecdsa_secp256r1_sha256;
                    break;
                case 0x0503:
                    algorithm = signature_algorithm::ecdsa_secp384r1_sha384;
                    break;
                default:
                    break;
            }
            if (!algorithm) {
                return fail("unsupported client signature scheme");
            }
            const byte_vector content =
                    make_signature_content("TLS 1.3, client CertificateVerify", view_of(transcript_hash()));
            const byte_vector signature = config_->certificate_key.sign(*algorithm, view_of(content));
            byte_vector certificate_verify;
            put_u16(certificate_verify, scheme_code);
            put_u16(certificate_verify, static_cast<uint16_t>(signature.size()));
            put_bytes(certificate_verify, view_of(signature));
            add_handshake(handshake_certificate_verify, view_of(certificate_verify), 2);
        }
    }
    add_handshake(handshake_finished, view_of(client_verify), 2);
    if (!send_flight(true)) {
        return false;
    }
    resumption_master_secret_ = tls13_derive_secret(hash, view_of(master_secret_), "res master", view_of(transcript_));
    collect_session_ticket(300);
    peer_verified_ = true;
    established_ = true;
    flight_timed_ = false;
    return true;
}

bool ssl_context::dtls13_connection::handshake_server() {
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
    client_hello_view first;
    if (!parse_client_hello(view_of(body), first)) {
        return fail("malformed ClientHello");
    }
    if (first.version != dtls13_legacy_version) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("unsupported DTLS version");
    }
    append_received(type, sequence, view_of(body));
    const_byte_view versions{};
    bool offers13 = false;
    if (find_extension(first.extensions, extension_supported_versions, versions) && versions.size() >= 1) {
        const size_t count = versions[0];
        for (size_t index = 1; index + 1 < versions.size() && index <= count; index += 2) {
            if (static_cast<uint16_t>((versions[index] << 8) | versions[index + 1]) == dtls13_version_extension) {
                offers13 = true;
                break;
            }
        }
    }
    if (!offers13) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("DTLS 1.3 was not offered");
    }
    {
        const psk_offer offer = locate_psk(view_of(body), first.extensions);
        if (offer.valid) {
            const shared_ptr<tls_session> cached = lookup_ticket(offer.ticket);
            if (cached != nullptr) {
                const tls_hash psk_hash = hash_for_suite(cached->cipher_suite());
                const byte_vector finished_key = expand_label(psk_hash, cached->secret(), "finished", const_byte_view(),
                                                              tls_hash_size(psk_hash));
                const byte_vector partial =
                        tls_hash_digest(psk_hash, const_byte_view(body.data(), offer.binder_offset));
                const byte_vector expected = tls_hmac(psk_hash, view_of(finished_key), view_of(partial));
                if (constant_time_equal(view_of(expected), offer.binder)) {
                    psk_.assign(cached->secret().begin(), cached->secret().end());
                    psk_mode_ = true;
                    suite_ = cached->cipher_suite();
                    session_reused_ = true;
                    early_candidate_ = has_extension(first.extensions, 0x002a);
                    early_offer_age_ = offer.age;
                    early_offer_ticket_.assign(offer.ticket.begin(), offer.ticket.end());
                    early_ticket_session_ = cached;
                    client_hello_transcript_ = transcript_;
                }
            }
        }
    }
    const byte_vector expected_cookie = cookie_for(view_of(body));
    if (expected_cookie.empty()) {
        return fail("failed to compute the DTLS 1.3 cookie");
    }
    bool cookie_ok = psk_mode_ || (first.cookie.size() == expected_cookie.size() &&
                                   constant_time_equal(first.cookie, view_of(expected_cookie)));
    client_hello_view hello = first;
    if (!cookie_ok) {
        uint16_t chosen = 0;
        for (size_t index = 0; index + 1 < first.suites.size() && chosen == 0; index += 2) {
            const uint16_t offered = static_cast<uint16_t>((first.suites[index] << 8) | first.suites[index + 1]);
            if (offered == static_cast<uint16_t>(tls_cipher_suite::tls_aes_128_gcm_sha256)) {
                chosen = offered;
            }
        }
        for (size_t index = 0; index + 1 < first.suites.size() && chosen == 0; index += 2) {
            const uint16_t offered = static_cast<uint16_t>((first.suites[index] << 8) | first.suites[index + 1]);
            if (offered == static_cast<uint16_t>(tls_cipher_suite::tls_aes_256_gcm_sha384)) {
                chosen = offered;
            }
        }
        if (chosen == 0) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("no common DTLS 1.3 cipher suite");
        }
        suite_ = static_cast<tls_cipher_suite>(chosen);
        byte_vector extensions;
        {
            byte_vector data;
            put_u16(data, dtls13_version_extension);
            const byte_vector ext = make_extension(extension_supported_versions, data);
            extensions.insert(extensions.end(), ext.begin(), ext.end());
        }
        {
            byte_vector data;
            put_u16(data, static_cast<uint16_t>(expected_cookie.size()));
            put_bytes(data, view_of(expected_cookie));
            const byte_vector ext = make_extension(extension_cookie, data);
            extensions.insert(extensions.end(), ext.begin(), ext.end());
        }
        byte_vector hrr;
        put_u16(hrr, dtls13_legacy_version);
        hrr.insert(hrr.end(), hello_retry_random, hello_retry_random + 32);
        put_u8(hrr, static_cast<uint8_t>(first.session_id.size()));
        put_bytes(hrr, first.session_id);
        put_u16(hrr, chosen);
        put_u8(hrr, 0);
        put_u16(hrr, static_cast<uint16_t>(extensions.size()));
        put_bytes(hrr, view_of(extensions));
        transcript_ = message_hash_transcript(suite_hash(), transcript_);
        begin_flight();
        add_handshake(handshake_server_hello, view_of(hrr), 0);
        hrr_sent_ = true;
        if (!send_flight(false)) {
            return false;
        }
        if (!receive_handshake(type, sequence, body)) {
            return false;
        }
        if (type != handshake_client_hello) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
            return fail("expected ClientHello with cookie");
        }
        client_hello_view second;
        if (!parse_client_hello(view_of(body), second)) {
            return fail("malformed ClientHello");
        }
        if (second.cookie.size() != expected_cookie.size() ||
            !constant_time_equal(second.cookie, view_of(expected_cookie))) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("DTLS 1.3 cookie verification failed");
        }
        append_received(type, sequence, view_of(body));
        hello = second;
    }
    if (!hrr_sent_ && !psk_mode_) {
        uint16_t chosen = 0;
        for (size_t index = 0; index + 1 < hello.suites.size() && chosen == 0; index += 2) {
            const uint16_t offered = static_cast<uint16_t>((hello.suites[index] << 8) | hello.suites[index + 1]);
            if (offered == static_cast<uint16_t>(tls_cipher_suite::tls_aes_128_gcm_sha256)) {
                chosen = offered;
            }
        }
        for (size_t index = 0; index + 1 < hello.suites.size() && chosen == 0; index += 2) {
            const uint16_t offered = static_cast<uint16_t>((hello.suites[index] << 8) | hello.suites[index + 1]);
            if (offered == static_cast<uint16_t>(tls_cipher_suite::tls_aes_256_gcm_sha384)) {
                chosen = offered;
            }
        }
        if (chosen == 0) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("no common DTLS 1.3 cipher suite");
        }
        suite_ = static_cast<tls_cipher_suite>(chosen);
    }

    if (!psk_mode_) {
        const psk_offer offer = locate_psk(view_of(body), hello.extensions);
        if (offer.valid) {
            const shared_ptr<tls_session> cached = lookup_ticket(offer.ticket);
            if (cached != nullptr) {
                const tls_hash psk_hash = hash_for_suite(cached->cipher_suite());
                const byte_vector finished_key = expand_label(psk_hash, cached->secret(), "finished", const_byte_view(),
                                                              tls_hash_size(psk_hash));
                const byte_vector partial =
                        tls_hash_digest(psk_hash, const_byte_view(body.data(), offer.binder_offset));
                const byte_vector expected = tls_hmac(psk_hash, view_of(finished_key), view_of(partial));
                if (constant_time_equal(view_of(expected), offer.binder)) {
                    psk_.assign(cached->secret().begin(), cached->secret().end());
                    psk_mode_ = true;
                    suite_ = cached->cipher_suite();
                    session_reused_ = true;
                }
            }
        }
    }
    client_random_.assign(hello.random.begin(), hello.random.end());
    const_byte_view key_share{};
    if (!find_extension(hello.extensions, extension_key_share, key_share) || key_share.size() < 38 ||
        static_cast<uint16_t>((key_share[0] << 8) | key_share[1]) != 36 ||
        static_cast<uint16_t>((key_share[2] << 8) | key_share[3]) != 0x001d ||
        static_cast<uint16_t>((key_share[4] << 8) | key_share[5]) != 32) {
        return fail("unsupported client key share");
    }
    const x25519_private_key server_private = x25519::generate_private();
    const x25519_public_key server_public = x25519::public_from_private(server_private);
    server_private_.assign(server_private.data(), server_private.data() + server_private.size());
    server_public_.assign(server_public.data(), server_public.data() + server_public.size());
    random_fill(server_random_, 32);

    if (config_ && !config_->alpn.empty()) {
        const_byte_view alpn_value{};
        if (find_extension(hello.extensions, extension_alpn, alpn_value) && alpn_value.size() >= 2) {
            const uint16_t list_length = static_cast<uint16_t>((alpn_value[0] << 8) | alpn_value[1]);
            if (alpn_value.size() >= 2 + list_length) {
                reader protocols(alpn_value.data() + 2, list_length);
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

    begin_flight();
    add_handshake(handshake_server_hello, view_of(make_server_hello()), 0);
    x25519_public_key peer_key{};
    for (size_t index = 0; index < 32; ++index) {
        peer_key[index] = key_share[6 + index];
    }
    const x25519_public_key shared = x25519::exchange(server_private, peer_key);
    const byte_vector pre_master(shared.begin(), shared.end());
    const tls_hash hash = suite_hash();
    const size_t hash_length = tls_hash_size(hash);
    const byte_vector zeros(hash_length, 0);
    const const_byte_view psk_ikm = psk_mode_ ? view_of(psk_) : view_of(zeros);
    early_secret_ = tls_hkdf_extract(hash, view_of(zeros), psk_ikm);
    const byte_vector derived = expand_label(hash, view_of(early_secret_), "derived", const_byte_view(), hash_length);
    handshake_secret_ = tls_hkdf_extract(hash, view_of(derived), view_of(pre_master));
    client_handshake_secret_ =
            tls13_derive_secret(hash, view_of(handshake_secret_), "c hs traffic", view_of(transcript_));
    server_handshake_secret_ =
            tls13_derive_secret(hash, view_of(handshake_secret_), "s hs traffic", view_of(transcript_));
    if (!install_epoch(2, server_handshake_secret_, handshake_write_) ||
        !install_epoch(2, client_handshake_secret_, handshake_read_)) {
        return false;
    }
    handshake_keys_ready_ = true;
    if (early_candidate_ && psk_mode_ && early_ticket_session_ != nullptr) {
        bool accepted = true;
        const auto elapsed = system_clock::now() - early_ticket_session_->created();
        const uint64_t expected_age =
                static_cast<uint64_t>(elapsed.count() / 1000000) + early_ticket_session_->age_add();
        const int64_t difference = static_cast<int64_t>(early_offer_age_) - static_cast<int64_t>(expected_age);
        if (difference > early_data_age_tolerance_ms_ || difference < -early_data_age_tolerance_ms_) {
            accepted = false;
        }
        const string replay_key = session_key(view_of(early_offer_ticket_), sni_hostname_, alpn_);
        {
            lock<mutex> guard(early_replay_mutex);
            if (early_replay_used.find(replay_key) != early_replay_used.end()) {
                accepted = false;
            }
            if (accepted) {
                early_replay_used[replay_key] = steady_milliseconds();
            }
        }
        if (accepted) {
            early_data_accepted_ = true;
            client_early_secret_ =
                    tls13_derive_secret(hash, view_of(early_secret_), "c e traffic", view_of(client_hello_transcript_));
            if (install_epoch(1, client_early_secret_, early_read_)) {
                early_keys_ready_ = true;
            } else {
                early_data_accepted_ = false;
            }
        }
    }

    if (!pending_early_records_.empty()) {
        vector<byte_vector> pending = move(pending_early_records_);
        for (const byte_vector& record: pending) {
            bool duplicate = false;
            bool ack_received = false;
            if (!process_datagram(view_of(record), duplicate, ack_received)) {
                return false;
            }
        }
    }
    byte_vector ee_extensions;
    if (!alpn_.empty()) {
        byte_vector list;
        put_u8(list, static_cast<uint8_t>(alpn_.size()));
        put_bytes(list, alpn_.view());
        byte_vector data;
        put_u16(data, static_cast<uint16_t>(list.size()));
        put_bytes(data, view_of(list));
        const byte_vector ext = make_extension(extension_alpn, data);
        ee_extensions.insert(ee_extensions.end(), ext.begin(), ext.end());
    }
    if (early_data_accepted_) {
        const byte_vector early_ext = make_extension(0x002a, byte_vector());
        ee_extensions.insert(ee_extensions.end(), early_ext.begin(), early_ext.end());
    }
    byte_vector ee;
    put_u16(ee, static_cast<uint16_t>(ee_extensions.size()));
    put_bytes(ee, view_of(ee_extensions));
    add_handshake(handshake_encrypted_extensions, view_of(ee), 2);
    if (!psk_mode_ && (config_->require_client_certificate || config_->verify_peer)) {
        client_certificate_requested_ = true;
        byte_vector request;
        put_u8(request, 0);
        put_u16(request, 0);
        add_handshake(13, view_of(request), 2);
    }
    if (!psk_mode_) {
        if (config_->certificate_chain.empty() || !config_->certificate_key.is_valid()) {
            return fail("server certificate is not configured");
        }
        {
            const byte_vector certificate = make_certificate13(config_->certificate_chain);
            add_handshake(handshake_certificate, view_of(certificate), 2);
        }
        {
            const uint16_t scheme_code = preferred_signature_scheme(config_->certificate_key);
            optional<signature_algorithm> algorithm;
            switch (scheme_code) {
                case 0x0804:
                    algorithm = signature_algorithm::rsa_pss_rsae_sha256;
                    break;
                case 0x0805:
                    algorithm = signature_algorithm::rsa_pss_rsae_sha384;
                    break;
                case 0x0403:
                    algorithm = signature_algorithm::ecdsa_secp256r1_sha256;
                    break;
                case 0x0503:
                    algorithm = signature_algorithm::ecdsa_secp384r1_sha384;
                    break;
                default:
                    break;
            }
            if (!algorithm) {
                return fail("unsupported server signature scheme");
            }
            const byte_vector content =
                    make_signature_content("TLS 1.3, server CertificateVerify", view_of(transcript_hash()));
            const byte_vector signature = config_->certificate_key.sign(*algorithm, view_of(content));
            byte_vector certificate_verify;
            put_u16(certificate_verify, scheme_code);
            put_u16(certificate_verify, static_cast<uint16_t>(signature.size()));
            put_bytes(certificate_verify, view_of(signature));
            add_handshake(handshake_certificate_verify, view_of(certificate_verify), 2);
        }
    }
    {
        const byte_vector finished_key =
                expand_label(hash, view_of(server_handshake_secret_), "finished", const_byte_view(), hash_length);
        const byte_vector verify = finished_verify_data(finished_key);
        server_verify_data_ = verify;
        add_handshake(handshake_finished, view_of(verify), 2);
    }
    const byte_vector derived_two =
            expand_label(hash, view_of(handshake_secret_), "derived", const_byte_view(), hash_length);
    master_secret_ = tls_hkdf_extract(hash, view_of(derived_two), view_of(zeros));
    client_application_secret_ =
            tls13_derive_secret(hash, view_of(master_secret_), "c ap traffic", view_of(transcript_));
    server_application_secret_ =
            tls13_derive_secret(hash, view_of(master_secret_), "s ap traffic", view_of(transcript_));
    if (!install_epoch(3, client_application_secret_, application_read_) ||
        !install_epoch(3, server_application_secret_, application_write_)) {
        return false;
    }
    application_keys_ready_ = true;
    if (!send_flight(true)) {
        return false;
    }

    const byte_vector client_finished_key =
            expand_label(hash, view_of(client_handshake_secret_), "finished", const_byte_view(), hash_length);
    const byte_vector expected = finished_verify_data(client_finished_key);
    while (true) {
        if (!receive_handshake(type, sequence, body)) {
            return false;
        }
        if (type == handshake_certificate) {
            vector<x509_cert> chain;
            if (!parse_certificate(view_of(body), chain)) {
                return false;
            }
            if (chain.empty()) {
                if (config_->require_client_certificate) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::certificate_required));
                    return fail("client certificate is required");
                }
            } else {
                if (!config_->trust_store.verify(chain, string_view(), config_->verify_depth,
                                                 x509_purpose::client_auth)) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::bad_certificate));
                    return fail("client certificate verification failed");
                }
                peer_chain_ = chain;
            }
            append_received(type, sequence, view_of(body));
        } else if (type == handshake_certificate_verify) {
            if (peer_chain_.empty()) {
                return fail("CertificateVerify without client certificate");
            }
            if (!verify_certificate_verify(view_of(body), peer_chain_.front(), "TLS 1.3, client CertificateVerify")) {
                return false;
            }
            append_received(type, sequence, view_of(body));
        } else if (type == handshake_finished) {
            if (!constant_time_equal(view_of(expected), view_of(body))) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
                return fail("client Finished verification failed");
            }
            client_verify_data_ = body;
            append_received(type, sequence, view_of(body));
            break;
        } else {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
            return fail("unexpected client handshake message");
        }
    }
    peer_verified_ = true;
    established_ = true;
    flight_timed_ = false;
    resumption_master_secret_ = tls13_derive_secret(hash, view_of(master_secret_), "res master", view_of(transcript_));
    (void) send_new_session_ticket();
    (void) send_ack();
    return true;
}

bool ssl_context::dtls13_connection::apply_psk_binder(byte_vector& hello) {
    if (psk_.empty() || psk_binder_offset_ == 0 || psk_binder_offset_ + 3 > hello.size()) {
        return true;
    }
    const tls_hash hash = suite_hash();
    const size_t hash_length = tls_hash_size(hash);
    if (psk_binder_offset_ + 3 + hash_length > hello.size()) {
        return fail("invalid PSK binder offset");
    }
    const byte_vector finished_key = expand_label(hash, view_of(psk_), "finished", const_byte_view(), hash_length);
    const byte_vector partial = tls_hash_digest(hash, const_byte_view(hello.data(), psk_binder_offset_));
    const byte_vector binder = tls_hmac(hash, view_of(finished_key), view_of(partial));
    std::memcpy(hello.data() + psk_binder_offset_ + 3, binder.data(), hash_length);
    return true;
}

shared_ptr<tls_session> ssl_context::dtls13_connection::lookup_ticket(const const_byte_view ticket) {
    if (!config_ || ticket.empty()) {
        return shared_ptr<tls_session>();
    }
    const string key = session_key(ticket, sni_hostname_, alpn_);
    lock<mutex> guard(config_->session_mutex);
    const auto found = config_->session_ids.find(key);
    if (found == config_->session_ids.end()) {
        return shared_ptr<tls_session>();
    }
    shared_ptr<tls_session> session = found->second;
    if (!session || !session->resumable() || session->version() != tls_version::tls_1_3) {
        config_->session_ids.erase(found);
        return shared_ptr<tls_session>();
    }
    return session;
}

void ssl_context::dtls13_connection::store_ticket(const const_byte_view ticket, const byte_vector& psk,
                                                  const uint32_t age_add, const uint32_t lifetime) {
    if (!config_ || ticket.empty() || psk.empty()) {
        return;
    }
    const optional<tls_session> session =
            tls_session::create(tls_version::tls_1_3, suite_, const_byte_view(), view_of(psk), ticket,
                                system_clock::now(), seconds(static_cast<int64_t>(lifetime)), false, age_add);
    if (!session) {
        return;
    }
    const string key = session_key(ticket, sni_hostname_, alpn_);
    lock<mutex> guard(config_->session_mutex);
    config_->session_ids[key] = make_shared<tls_session>(*session);
    const size_t limit = config_->session_cache_size > 0 ? static_cast<size_t>(config_->session_cache_size)
                                                         : static_cast<size_t>(4096);
    while (config_->session_ids.size() > limit && !config_->session_ids.empty()) {
        config_->session_ids.erase(config_->session_ids.begin());
    }
}

bool ssl_context::dtls13_connection::send_new_session_ticket() {
    if (resumption_master_secret_.empty() || !application_keys_ready_) {
        return false;
    }
    byte_vector ticket;
    random_fill(ticket, 32);
    byte_vector nonce;
    random_fill(nonce, 8);
    const tls_hash hash = suite_hash();
    const size_t hash_length = tls_hash_size(hash);
    const byte_vector psk =
            expand_label(hash, view_of(resumption_master_secret_), "resumption", view_of(nonce), hash_length);
    const uint32_t age_add = static_cast<uint32_t>(secret::next_uint64() & 0xFFFFFFFFULL);
    const uint32_t lifetime = 300;
    store_ticket(view_of(ticket), psk, age_add, lifetime);
    byte_vector body;
    put_u32(body, lifetime);
    put_u32(body, age_add);
    put_u8(body, static_cast<uint8_t>(nonce.size()));
    put_bytes(body, view_of(nonce));
    put_u16(body, static_cast<uint16_t>(ticket.size()));
    put_bytes(body, view_of(ticket));
    byte_vector ticket_extensions;
    {
        byte_vector data;
        put_u32(data, early_data_limit_);
        const byte_vector ext = make_extension(0x002a, data);
        ticket_extensions.insert(ticket_extensions.end(), ext.begin(), ext.end());
    }
    put_u16(body, static_cast<uint16_t>(ticket_extensions.size()));
    put_bytes(body, view_of(ticket_extensions));
    const byte_vector encoded = dtls_serialize_handshake(4, next_send_sequence_++, view_of(body));
    const byte_vector record = application_write_.seal(tls_content_type::handshake, view_of(encoded));
    return !record.empty() && send_datagram(record);
}

bool ssl_context::dtls13_connection::parse_new_session_ticket(const const_byte_view body) {
    if (resumption_master_secret_.empty()) {
        return true;
    }
    reader input(body.data(), body.size());
    const_byte_view lifetime_bytes{};
    const_byte_view age_add_bytes{};
    uint8_t nonce_length = 0;
    const_byte_view nonce{};
    uint16_t ticket_length = 0;
    const_byte_view ticket{};
    uint16_t extensions_length = 0;
    if (!input.bytes(4, lifetime_bytes) || !input.bytes(4, age_add_bytes) || !input.u8(nonce_length) ||
        !input.bytes(nonce_length, nonce) || !input.u16(ticket_length) || !input.bytes(ticket_length, ticket) ||
        !input.u16(extensions_length) || !input.skip(extensions_length)) {
        return fail("malformed NewSessionTicket");
    }
    uint32_t lifetime = 0;
    uint32_t age_add = 0;
    for (size_t index = 0; index < 4; ++index) {
        lifetime = (lifetime << 8) | lifetime_bytes[index];
        age_add = (age_add << 8) | age_add_bytes[index];
    }
    if (lifetime == 0 || ticket.empty()) {
        return true;
    }
    const tls_hash hash = suite_hash();
    const byte_vector psk =
            expand_label(hash, view_of(resumption_master_secret_), "resumption", nonce, tls_hash_size(hash));
    const optional<tls_session> session =
            tls_session::create(tls_version::tls_1_3, suite_, const_byte_view(), view_of(psk), ticket,
                                system_clock::now(), seconds(static_cast<int64_t>(lifetime)), false, age_add);
    if (session) {
        session_ = make_shared<tls_session>(*session);
    }
    return true;
}

void ssl_context::dtls13_connection::collect_session_ticket(const unsigned int timeout_ms) {
    const int64_t deadline = steady_milliseconds() + static_cast<int64_t>(timeout_ms);
    while (session_ == nullptr && steady_milliseconds() < deadline) {
        const int64_t remaining = deadline - steady_milliseconds();
        if (remaining <= 0) {
            break;
        }
        byte_vector datagram;
        const int status = wait_datagram(datagram, static_cast<unsigned int>(remaining));
        if (status <= 0) {
            break;
        }
        bool duplicate = false;
        bool ack_received = false;
        if (!process_datagram(view_of(datagram), duplicate, ack_received)) {
            return;
        }
        while (true) {
            optional<dtls_handshake_message> message = reassembler_.next();
            if (!message) {
                break;
            }
            if (message->type == 4 && !is_server_) {
                (void) parse_new_session_ticket(view_of(message->body));
            }
        }
    }
}

NEFORCE_END_NAMESPACE__
