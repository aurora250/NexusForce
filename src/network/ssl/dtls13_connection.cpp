#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/time/duration.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/socket_base.hpp>
#include "dtls13_connection.hpp"
#include "dtls_io.hpp"
#include "ssl_session_helpers.hpp"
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
    using inner::contains_suite;
    using inner::dtls13_version;
    using inner::dtls_datagram_buffer_size;
    using inner::dtls_max_pending_buffer;
    using inner::dtls_max_pending_records;
    using inner::extension_alpn;
    using inner::extension_cookie;
    using inner::extension_early_data;
    using inner::extension_key_share;
    using inner::extension_server_name;
    using inner::extension_signature_algorithms;
    using inner::extension_supported_groups;
    using inner::extension_supported_versions;
    using inner::find_extension;
    using inner::handshake_certificate;
    using inner::handshake_certificate_verify;
    using inner::handshake_client_hello;
    using inner::handshake_encrypted_extensions;
    using inner::handshake_finished;
    using inner::handshake_key_update;
    using inner::handshake_message_hash;
    using inner::handshake_new_session_ticket;
    using inner::handshake_server_hello;
    using inner::has_extension;
    using inner::hash_for_suite;
    using inner::hello_retry_random;
    using inner::is_transient_datagram_error;
    using inner::last_datagram_error;
    using inner::make_certificate13;
    using inner::make_certificate_verify_content;
    using inner::make_extension;
    using inner::max_ticket_lifetime;
    using inner::preferred_signature_code;
    using inner::random_fill;

    vector<byte_vector> peer_chain_to_der(const vector<x509_cert>& chain) {
        vector<byte_vector> encoded;
        encoded.reserve(chain.size());
        for (const x509_cert& certificate: chain) {
            byte_vector der = certificate.der();
            if (der.empty()) {
                return {};
            }
            encoded.push_back(move(der));
        }
        return encoded;
    }

    tls_session attach_peer_certificates(tls_session session, const vector<x509_cert>& chain) {
        if (!session.is_valid() || chain.empty()) {
            return session;
        }
        const vector<byte_vector> encoded = peer_chain_to_der(chain);
        if (encoded.empty()) {
            return tls_session();
        }
        return session.with_peer_certificates(encoded);
    }

    bool parse_peer_chain_der(const vector<byte_vector>& encoded, vector<x509_cert>& chain) {
        vector<x509_cert> parsed;
        parsed.reserve(encoded.size());
        for (const byte_vector& der: encoded) {
            const optional<x509_cert> certificate = x509_cert::parse(const_byte_view(der.data(), der.size()));
            if (!certificate) {
                return false;
            }
            parsed.push_back(*certificate);
        }
        chain = move(parsed);
        return true;
    }

    bool supported_dtls13_suite(const tls_cipher_suite suite) noexcept {
        return suite == tls_cipher_suite::tls_aes_128_gcm_sha256 || suite == tls_cipher_suite::tls_aes_256_gcm_sha384;
    }

    bool suite_offered(const const_byte_view suites, const tls_cipher_suite suite) noexcept {
        for (size_t index = 0; index + 1 < suites.size(); index += 2) {
            const auto offered = static_cast<uint16_t>((suites[index] << 8) | suites[index + 1]);
            if (offered == static_cast<uint16_t>(suite)) {
                return true;
            }
        }
        return false;
    }

    uint16_t select_dtls13_suite(const vector<tls_cipher_suite>& configured, const const_byte_view offered) noexcept {
        for (const tls_cipher_suite candidate: configured) {
            if (suite_offered(offered, candidate)) {
                return static_cast<uint16_t>(candidate);
            }
        }
        return 0;
    }

    bool parse_signature_header(const const_byte_view body, uint16_t& scheme, const_byte_view& signature) {
        byte_reader input(body);
        const optional<uint16_t> scheme_code = input.read_be16();
        const optional<uint16_t> length = input.read_be16();
        if (!scheme_code || !length) {
            return false;
        }
        const optional<const_byte_view> data = input.read_bytes(*length);
        if (!data) {
            return false;
        }
        scheme = *scheme_code;
        signature = *data;
        return true;
    }

    struct client_hello_view {
        uint16_t version{0};
        const_byte_view random;
        const_byte_view session_id;
        const_byte_view cookie;
        const_byte_view suites;
        const_byte_view compression;
        const_byte_view extensions;
    };

    bool parse_client_hello(const const_byte_view body, client_hello_view& view) {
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
        view.version = *version;
        view.random = *random;
        view.session_id = *session_id;
        view.cookie = *cookie;
        view.suites = *suites;
        view.compression = *compression;
        view.extensions = *extensions;
        return true;
    }

    struct psk_offer {
        bool valid{false};
        const_byte_view ticket;
        const_byte_view binder;
        size_t binder_offset{0};
        uint32_t age{0};
    };

    psk_offer locate_psk(const const_byte_view body, const const_byte_view extensions) {
        psk_offer offer;
        const_byte_view value{};
        if (!find_extension(extensions, 0x0029, value)) {
            return offer;
        }
        byte_reader input(value);
        const optional<uint16_t> identities_length = input.read_be16();
        if (!identities_length) {
            return offer;
        }
        const optional<const_byte_view> identities = input.read_bytes(*identities_length);
        const optional<uint16_t> binders_length = input.read_be16();
        if (!identities || !binders_length) {
            return offer;
        }
        const optional<uint8_t> binder_length = input.read_u8();
        if (!binder_length) {
            return offer;
        }
        const optional<const_byte_view> binder = input.read_bytes(*binder_length);
        if (!binder) {
            return offer;
        }
        byte_reader identity(*identities);
        const optional<uint16_t> ticket_length = identity.read_be16();
        if (!ticket_length) {
            return offer;
        }
        const optional<const_byte_view> ticket = identity.read_bytes(*ticket_length);
        const optional<const_byte_view> age_bytes = identity.read_bytes(4);
        if (!ticket || !age_bytes) {
            return offer;
        }
        uint32_t age = 0;
        for (size_t index = 0; index < 4; ++index) {
            age = (age << 8) | (*age_bytes)[index];
        }
        offer.valid = true;
        offer.age = age;
        offer.ticket = *ticket;
        offer.binder = *binder;
        offer.binder_offset = static_cast<size_t>(binder->data() - body.data()) - 3;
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

    byte_vector message_hash_transcript(const tls_hash hash, const byte_vector& transcript) {
        const byte_vector digest = tls_hash_digest(hash, transcript.view());
        byte_vector out;
        byte_writer writer(out);
        writer.write_u8(handshake_message_hash);
        writer.write_u8(0);
        writer.write_u8(0);
        writer.write_u8(static_cast<uint8_t>(digest.size()));
        writer.write_bytes(digest);
        return out;
    }
} // namespace


ssl_context::dtls13_connection::dtls13_connection(shared_ptr<tls_context_config> config, const native_fd_type fd) :
config_(move(config)),
fd_(fd) {}

void ssl_context::dtls13_connection::reset(shared_ptr<tls_context_config> config, const native_fd_type fd) {
    config_ = move(config);
    fd_ = fd;
    is_server_ = false;
    established_ = false;
    peer_verified_ = false;
    version_ = tls_version::tls_1_3;
    suite_ = tls_cipher_suite::tls_aes_128_gcm_sha256;
    sni_hostname_.clear();
    peer_identity_.clear();
    alpn_.clear();
    last_error_.clear();
    peer_chain_.clear();
    resumed_client_cert_fingerprint_.clear();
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
    early_read_ = dtls13_record_layer();
    early_write_ = dtls13_record_layer();
    handshake_keys_ready_ = false;
    application_keys_ready_ = false;
    early_data_accepted_ = false;
    early_keys_ready_ = false;
    early_data_sent_ = false;
    early_candidate_ = false;
    early_offer_age_ = 0;
    early_offer_ticket_.clear();
    early_ticket_session_.reset();
    client_hello_transcript_.clear();
    client_early_secret_.clear();
    early_bytes_ = 0;
    pending_early_records_.clear();
    pending_early_buffer_bytes_ = 0;
    reassembler_.reset();
    next_send_sequence_ = 0;
    plain_sequence_ = 0;
    flight_.clear();
    flight_active_ = false;
    flight_timed_ = false;
    awaiting_response_ = false;
    retransmit_count_ = 0;
    flight_deadline_ = 0;
    last_resend_ = 0;
    close_notify_received_ = false;
    close_notify_sent_ = false;
    hrr_sent_ = false;
    hrr_received_ = false;
    client_certificate_requested_ = false;
    client_certificate_sent_ = false;
    client_certificate_context_.clear();
    acked_ = false;
    pending_acks_.clear();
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

void ssl_context::dtls13_connection::set_peer_identity(const string& identity) { peer_identity_ = identity; }

const string& ssl_context::dtls13_connection::verification_identity() const noexcept {
    if (!peer_identity_.empty()) {
        return peer_identity_;
    }
    if (!sni_hostname_.empty()) {
        return sni_hostname_;
    }
    return config_ ? config_->sni : peer_identity_;
}

byte_vector ssl_context::dtls13_connection::current_client_certificate_fingerprint() const {
    if (config_ == nullptr || config_->certificate_chain.empty() || !config_->certificate_key.is_valid()) {
        return {};
    }
    const byte_vector der = config_->certificate_chain.front().der();
    if (der.empty()) {
        return {};
    }
    return SHA256::hash(der.view());
}

tls_session ssl_context::dtls13_connection::attach_session_metadata(tls_session session) const {
    if (!session.is_valid() || config_ == nullptr) {
        return session;
    }
    return inner::attach_session_verification(session, verification_identity().view(), config_->verify_peer,
                                              config_->verify_depth, config_->revocation_policy, config_->ocsp_stapling,
                                              config_->require_ocsp_stapling);
}

bool ssl_context::dtls13_connection::cached_session_usable() const {
    if (config_ == nullptr || !config_->session_reuse || session_ == nullptr || !session_->resumable()) {
        return false;
    }
    const string& identity = verification_identity();
    if (config_->verify_peer && identity.empty()) {
        return false;
    }
    if (!inner::session_verification_usable(*session_, identity.view(), config_->verify_peer, config_->verify_depth,
                                            config_->revocation_policy, config_->ocsp_stapling,
                                            config_->require_ocsp_stapling, config_->trust_store)) {
        return false;
    }
    if (!session_->client_certificate_fingerprint().empty()) {
        const byte_vector current = current_client_certificate_fingerprint();
        if (current.size() != session_->client_certificate_fingerprint().size() ||
            !constant_time_equal(current.view(), session_->client_certificate_fingerprint())) {
            return false;
        }
    }
    return true;
}

bool ssl_context::dtls13_connection::verify_server_certificate() {
    if (config_ == nullptr || peer_chain_.empty()) {
        return fail("server certificate is missing");
    }
    const string& identity = verification_identity();
    if (config_->verify_peer && identity.empty()) {
        return fail("server certificate identity is required");
    }
    const x509_verify_result verified =
            config_->trust_store.verify(peer_chain_, identity.view(), config_->verify_depth, x509_purpose::server_auth);
    if (inner::certificate_requires_ocsp_stapling(peer_chain_.front())) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::bad_certificate_status_response));
        return fail("server certificate requires OCSP stapling which DTLS does not support");
    }
    if (!verified) {
        const bool revocation_error = verified.message.find("revocation") != string::npos;
        (void) send_alert(2,
                          static_cast<uint8_t>(verified.error == x509_verify_error::revoked
                                                       ? tls_alert::certificate_revoked
                                                       : (revocation_error ? tls_alert::bad_certificate_status_response
                                                                           : tls_alert::bad_certificate)));
        return fail(verified.error == x509_verify_error::revoked
                            ? "server certificate has been revoked"
                            : (revocation_error ? "server certificate revocation verification failed"
                                                : "server certificate verification failed"));
    }
    return true;
}

void ssl_context::dtls13_connection::set_retransmit_timeout(const milliseconds ms) {
    retransmit_initial_ = ms.count() == 0 ? 1 : ms;
}

void ssl_context::dtls13_connection::set_max_retransmissions(const size_t count) { max_retransmissions_ = count; }

void ssl_context::dtls13_connection::set_fragment_size(const size_t size) {
    fragment_size_ = size == 0 ? 1024 : (size > 16000 ? 16000 : size);
}

void ssl_context::dtls13_connection::set_handshake_timeout(const milliseconds ms) {
    handshake_timeout_ = ms.count() == 0 ? 1 : ms;
}

void ssl_context::dtls13_connection::set_early_data_age_tolerance(const milliseconds ms) {
    early_data_age_tolerance_ = ms;
}

void ssl_context::dtls13_connection::set_early_data_age_offset(const milliseconds ms) { early_data_age_offset_ = ms; }

bool ssl_context::dtls13_connection::fail(const string_view message) {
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
    if (!config_ || !config_->early_data_enabled || !cached_session_usable() ||
        session_->version() != tls_version::tls_1_3) {
        return false;
    }
    if (!supported_dtls13_suite(session_->cipher_suite()) ||
        !contains_suite(configured_suites(), session_->cipher_suite())) {
        return fail("configured cipher suites do not allow session resumption");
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
    if (hello.empty() || !apply_psk_binder(hello)) {
        return false;
    }
    add_handshake(handshake_client_hello, hello.view(), 0);
    client_hello_transcript_ = transcript_;
    if (!send_flight(true)) {
        return false;
    }
    const tls_hash hash = suite_hash();
    const size_t hash_length = tls_hash_size(hash);
    const byte_vector zeros(hash_length, 0);
    early_secret_ = tls_hkdf_extract(hash, zeros.view(), psk_.view());
    client_early_secret_ =
            tls13_derive_secret(hash, early_secret_.view(), "c e traffic", client_hello_transcript_.view());
    if (!install_epoch(1, client_early_secret_, early_write_)) {
        return false;
    }
    early_keys_ready_ = true;
    early_data_sent_ = true;
    const byte_vector record = early_write_.seal(tls_content_type::application_data,
                                                 const_byte_view(static_cast<const byte_t*>(buffer), size));
    return !record.empty() && send_datagram(record);
}

bool ssl_context::dtls13_connection::send_datagram(const byte_vector& datagram, const bool transient_ok) {
    if (datagram.empty()) {
        return fail("empty DTLS datagram");
    }
    const int sent = static_cast<int>(
            ::send(fd_, reinterpret_cast<const char*>(datagram.data()), static_cast<int>(datagram.size()), 0));
    if (sent < 0) {
        if (transient_ok && is_transient_datagram_error(last_datagram_error())) {
            // The datagram is lost; DTLS retransmission is responsible for recovery.
            return true;
        }
        return fail("send failed");
    }
    return true;
}

int ssl_context::dtls13_connection::wait_datagram(byte_vector& datagram, const milliseconds timeout) {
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
        const int received =
                static_cast<int>(::recv(fd_, reinterpret_cast<char*>(buffer), static_cast<int>(sizeof(buffer)), 0));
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

tls_hash ssl_context::dtls13_connection::suite_hash() const { return hash_for_suite(suite_); }

vector<tls_cipher_suite> ssl_context::dtls13_connection::configured_suites() const {
    vector<tls_cipher_suite> suites;
    if (config_ == nullptr || config_->suites.empty()) {
        suites.push_back(tls_cipher_suite::tls_aes_128_gcm_sha256);
        suites.push_back(tls_cipher_suite::tls_aes_256_gcm_sha384);
        return suites;
    }
    for (const tls_cipher_suite candidate: config_->suites) {
        if (!supported_dtls13_suite(candidate) || contains_suite(suites, candidate)) {
            continue;
        }
        suites.push_back(candidate);
    }
    return suites;
}

byte_vector ssl_context::dtls13_connection::transcript_hash() const {
    return tls_hash_digest(suite_hash(), transcript_.view());
}

void ssl_context::dtls13_connection::append_transcript(const uint8_t type, const const_byte_view body) {
    byte_writer writer(transcript_);
    writer.write_u8(type);
    writer.write_be24(static_cast<uint32_t>(body.size()));
    writer.write_bytes(body);
}

void ssl_context::dtls13_connection::append_received(const uint8_t type, const uint16_t /*sequence*/,
                                                     const const_byte_view body) {
    append_transcript(type, body);
}

byte_vector ssl_context::dtls13_connection::finished_verify_data(const byte_vector& finished_key) const {
    const byte_vector hash = transcript_hash();
    return tls_hmac(suite_hash(), finished_key.view(), hash.view());
}

bool ssl_context::dtls13_connection::install_epoch(const uint16_t epoch, const byte_vector& secret,
                                                   dtls13_record_layer& layer) {
    const tls_hash hash = suite_hash();
    const size_t key_length = suite_ == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 32 : 16;
    const byte_vector key = tls_hkdf_expand_label(hash, secret.view(), "key", const_byte_view(), key_length);
    const byte_vector iv = tls_hkdf_expand_label(hash, secret.view(), "iv", const_byte_view(), 12);
    if (key.empty() || iv.empty()) {
        return fail("failed to derive DTLS 1.3 traffic keys");
    }
    layer.init(epoch, suite_, secret.view(), key.view(), iv.view());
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
        const byte_vector encoded = dtls_serialize_handshake(type, sequence, body);
        add_record(tls_content_type::handshake, epoch, encoded.view());
        return;
    }
    for (size_t offset = 0; offset < body.size(); offset += fragment) {
        const size_t remaining = body.size() - offset;
        const size_t length = remaining < fragment ? remaining : fragment;
        const byte_vector encoded = dtls_serialize_fragment(type, sequence, body, offset, length);
        add_record(tls_content_type::handshake, epoch, encoded.view());
    }
}

bool ssl_context::dtls13_connection::send_flight(const bool timed) {
    for (const flight_record& record: flight_) {
        byte_vector datagram;
        if (record.epoch == 0) {
            datagram = dtls13_seal_plaintext(record.type, 0, plain_sequence_++, record.payload.view());
        } else if (record.epoch == 2) {
            if (!handshake_keys_ready_) {
                return fail("DTLS 1.3 handshake keys are not ready");
            }
            datagram = handshake_write_.seal(record.type, record.payload.view());
        } else {
            if (!application_keys_ready_) {
                return fail("DTLS 1.3 application keys are not ready");
            }
            datagram = application_write_.seal(record.type, record.payload.view());
        }
        if (datagram.empty() || !send_datagram(datagram)) {
            return fail("failed to send DTLS 1.3 flight");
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

bool ssl_context::dtls13_connection::resend_flight() {
    for (const flight_record& record: flight_) {
        byte_vector datagram;
        if (record.epoch == 0) {
            datagram = dtls13_seal_plaintext(record.type, 0, plain_sequence_++, record.payload.view());
        } else if (record.epoch == 2) {
            if (!handshake_keys_ready_) {
                return false;
            }
            datagram = handshake_write_.seal(record.type, record.payload.view());
        } else {
            if (!application_keys_ready_) {
                return false;
            }
            datagram = application_write_.seal(record.type, record.payload.view());
        }
        if (datagram.empty() || !send_datagram(datagram, true)) {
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

bool ssl_context::dtls13_connection::respond_to_duplicate() {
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

void ssl_context::dtls13_connection::cancel_flight() noexcept { flight_active_ = false; }

void ssl_context::dtls13_connection::remember_ack(const uint64_t epoch, const uint64_t sequence) {
    constexpr size_t max_pending_acks = 64;
    if (pending_acks_.size() >= max_pending_acks) {
        return;
    }
    for (const dtls13_record_number& existing: pending_acks_) {
        if (existing.epoch == epoch && existing.sequence == sequence) {
            return;
        }
    }
    dtls13_record_number number;
    number.epoch = epoch;
    number.sequence = sequence;
    pending_acks_.push_back(number);
}

bool ssl_context::dtls13_connection::send_ack() {
    if (pending_acks_.empty()) {
        return true;
    }
    const byte_vector body = dtls13_record_layer::serialize_ack(pending_acks_);
    const byte_vector record = dtls13_seal_plaintext(static_cast<tls_content_type>(dtls13_content_type_ack), 3,
                                                     plain_sequence_++, body.view());
    pending_acks_.clear();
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
            if (dtls13_record_layer::parse_ack(payload.view())) {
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
            if (established_) {
                // RFC 9147 4.2.1: once the handshake is complete only unencrypted ACK records are acceptable;
                // any other plaintext record is unauthenticated, so drop it.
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
                        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
                        return fail("invalid DTLS 1.3 handshake fragment");
                    }
                    if (result == dtls_handshake_reassembler::feed_result::duplicate) {
                        duplicate = true;
                    }
                    position += message_size;
                }
                remember_ack(epoch, sequence);
            } else if (type == tls_content_type::alert) {
                remember_ack(epoch, sequence);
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
                    const auto length = static_cast<uint16_t>((rest[record_size] << 8) | rest[record_size + 1]);
                    record_size += 2 + length;
                } else {
                    record_size = rest.size();
                }
                if (record_size > rest.size()) {
                    return true;
                }
                if (pending_early_records_.size() >= dtls_max_pending_records ||
                    record_size > dtls_max_pending_buffer.bytes() ||
                    pending_early_buffer_bytes_ > dtls_max_pending_buffer.bytes() - record_size) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
                    return fail("DTLS 1.3 pending early record limit exceeded");
                }
                pending_early_records_.push_back(
                        byte_vector(rest.begin(), rest.begin() + static_cast<ptrdiff_t>(record_size)));
                pending_early_buffer_bytes_ += record_size;
                offset += record_size;
                continue;
            }
            bool opened = false;
            size_t consumed = 0;
            auto inner = tls_content_type::application_data;
            byte_vector payload;
            uint64_t record_number = 0;
            uint64_t record_epoch = 0;
            if (handshake_keys_ready_) {
                const optional<byte_vector> value = handshake_read_.open(rest, consumed, inner, &record_number);
                if (value) {
                    opened = true;
                    record_epoch = handshake_read_.epoch();
                    payload = *value;
                }
            }
            if (!opened && early_keys_ready_ && early_data_accepted_ && !established_) {
                size_t early_consumed = 0;
                auto early_inner = tls_content_type::application_data;
                const optional<byte_vector> value = early_read_.open(rest, early_consumed, early_inner, &record_number);
                if (value) {
                    opened = true;
                    consumed = early_consumed;
                    inner = early_inner;
                    record_epoch = early_read_.epoch();
                    payload = *value;
                }
            }
            if (!opened && application_keys_ready_) {
                size_t app_consumed = 0;
                auto app_inner = tls_content_type::application_data;
                const optional<byte_vector> value =
                        application_read_.open(rest, app_consumed, app_inner, &record_number);
                if (value) {
                    opened = true;
                    consumed = app_consumed;
                    inner = app_inner;
                    record_epoch = application_read_.epoch();
                    payload = *value;
                }
            }
            if (!opened) {
                const size_t skip = [&]() -> size_t {
                    if (rest.empty()) {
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
                        const auto length = static_cast<uint16_t>((rest[size] << 8) | rest[size + 1]);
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
            if (inner == tls_content_type::handshake || inner == tls_content_type::alert) {
                remember_ack(record_epoch, record_number);
            }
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
                        (void) send_alert(2, static_cast<uint8_t>(tls_alert::decode_error));
                        return fail("invalid encrypted DTLS 1.3 fragment");
                    }
                    if (result == dtls_handshake_reassembler::feed_result::duplicate) {
                        duplicate = true;
                    }
                    position += message_size;
                }
                if (established_ && !process_post_handshake()) {
                    return false;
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
            return fail("DTLS 1.3 handshake timeout");
        }
        bool ack_received = false;
        return process_datagram(datagram.view(), duplicate, ack_received);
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
        const int status = wait_datagram(datagram, read_timeout_);
        if (status < 0) {
            return -1;
        }
        if (status == 0) {
            (void) fail("DTLS 1.3 read timeout");
            return -1;
        }
        bool duplicate = false;
        bool ack_received = false;
        if (!process_datagram(datagram.view(), duplicate, ack_received)) {
            return -1;
        }
        if (established_ && !process_post_handshake()) {
            return -1;
        }
        if (duplicate && !respond_to_duplicate()) {
            return -1;
        }
        (void) send_ack();
        if (close_notify_received_) {
            return 0;
        }
    }
    const size_t count = read_buffer_.size() < size ? read_buffer_.size() : size;
    memory_copy(buffer, read_buffer_.data(), count);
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
        constexpr size_t limit = inner::dtls_max_application_record_size.bytes();
        const size_t chunk = remaining > limit ? limit : remaining;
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
    pending_acks_.clear();
    pending_early_records_.clear();
    pending_early_buffer_bytes_ = 0;
    reassembler_.reset();
}

bool ssl_context::dtls13_connection::connect() {
    if (!is_valid()) {
        return fail("connection is not initialized");
    }
    is_server_ = false;
    if (config_->verify_peer && peer_identity_.empty() && sni_hostname_.empty() && config_->sni.empty()) {
        return fail("server certificate identity is required");
    }
    if (!handshake_client()) {
        pending_early_records_.clear();
        pending_early_buffer_bytes_ = 0;
        reassembler_.reset();
        return false;
    }
    return true;
}

void ssl_context::dtls13_connection::accept() {
    if (!is_valid()) {
        (void) fail("connection is not initialized");
        return;
    }
    is_server_ = true;
    if (!handshake_server()) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
        pending_early_records_.clear();
        pending_early_buffer_bytes_ = 0;
        reassembler_.reset();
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
    return tls_hmac(tls_hash::sha256, key.view(), context.view());
}

byte_vector ssl_context::dtls13_connection::make_client_hello() {
    const vector<tls_cipher_suite> offered_suites = configured_suites();
    if (offered_suites.empty()) {
        (void) fail("no supported DTLS 1.3 cipher suite configured");
        return {};
    }
    psk_binder_offset_ = 0;
    const bool offer_psk = !psk_.empty() && contains_suite(offered_suites, suite_);
    byte_vector body;
    byte_writer body_writer(body);
    body_writer.write_be16(dtls13_legacy_version);
    body_writer.write_bytes(client_random_);
    body_writer.write_u8(0);
    body_writer.write_u8(static_cast<uint8_t>(cookie_.size()));
    body_writer.write_bytes(cookie_);
    body_writer.write_be16(static_cast<uint16_t>(offered_suites.size() * 2));
    for (const tls_cipher_suite candidate: offered_suites) {
        body_writer.write_be16(static_cast<uint16_t>(candidate));
    }
    body_writer.write_u8(1);
    body_writer.write_u8(0);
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
        data_writer.write_u8(2);
        data_writer.write_be16(dtls13_version);
        extensions_writer.write_bytes(make_extension(extension_supported_versions, data));
    }
    {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(2);
        data_writer.write_be16(0x001d);
        extensions_writer.write_bytes(make_extension(extension_supported_groups, data));
    }
    {
        const uint16_t schemes[] = {0x0804, 0x0805, 0x0403, 0x0503, 0x0401, 0x0501};
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(sizeof(schemes)));
        for (const uint16_t scheme: schemes) {
            data_writer.write_be16(scheme);
        }
        extensions_writer.write_bytes(make_extension(extension_signature_algorithms, data));
    }
    {
        byte_vector exchange;
        byte_writer exchange_writer(exchange);
        exchange_writer.write_be16(0x001d);
        exchange_writer.write_be16(32);
        exchange_writer.write_bytes(client_public_);
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(exchange.size()));
        data_writer.write_bytes(exchange);
        extensions_writer.write_bytes(make_extension(extension_key_share, data));
    }
    if (!cookie_.empty()) {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(cookie_.size()));
        data_writer.write_bytes(cookie_);
        extensions_writer.write_bytes(make_extension(extension_cookie, data));
    }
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
    size_t psk_hash_length = 0;
    if (offer_psk) {
        byte_vector modes;
        byte_writer modes_writer(modes);
        modes_writer.write_u8(1);
        modes_writer.write_u8(1);
        extensions_writer.write_bytes(make_extension(0x002d, modes));
        if (early_data_offered_) {
            extensions_writer.write_bytes(make_extension(0x002a, byte_vector()));
        }
        psk_hash_length = tls_hash_size(hash_for_suite(suite_));
        byte_vector identities;
        byte_writer identities_writer(identities);
        identities_writer.write_be16(static_cast<uint16_t>(psk_ticket_.size()));
        identities_writer.write_bytes(psk_ticket_);
        milliseconds obfuscated_age = 0;
        if (session_ && session_->is_valid()) {
            const nanoseconds elapsed = system_clock::now() - session_->created();
            obfuscated_age = time_cast<milliseconds>(elapsed) + session_->age_add() + early_data_age_offset_;
        }
        identities_writer.write_be32(obfuscated_age.count());
        byte_vector binders;
        byte_writer binders_writer(binders);
        binders_writer.write_u8(static_cast<uint8_t>(psk_hash_length));
        binders.resize(binders.size() + psk_hash_length, 0);
        byte_vector psk_data;
        byte_writer psk_data_writer(psk_data);
        psk_data_writer.write_be16(static_cast<uint16_t>(identities.size()));
        psk_data_writer.write_bytes(identities);
        psk_data_writer.write_be16(static_cast<uint16_t>(binders.size()));
        psk_data_writer.write_bytes(binders);
        extensions_writer.write_bytes(make_extension(0x0029, psk_data));
    }
    body_writer.write_be16(static_cast<uint16_t>(extensions.size()));
    body_writer.write_bytes(extensions);
    if (offer_psk) {
        psk_binder_offset_ = body.size() - psk_hash_length - 3;
    }
    return body;
}

byte_vector ssl_context::dtls13_connection::make_server_hello() const {
    byte_vector extensions;
    byte_writer extensions_writer(extensions);
    {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(dtls13_version);
        extensions_writer.write_bytes(make_extension(extension_supported_versions, data));
    }
    {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(0x001d);
        data_writer.write_be16(32);
        data_writer.write_bytes(server_public_);
        extensions_writer.write_bytes(make_extension(extension_key_share, data));
    }
    if (psk_mode_) {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(0);
        extensions_writer.write_bytes(make_extension(0x0029, data));
    }
    byte_vector body;
    byte_writer body_writer(body);
    body_writer.write_be16(dtls13_legacy_version);
    body_writer.write_bytes(server_random_);
    body_writer.write_u8(0);
    body_writer.write_be16(static_cast<uint16_t>(suite_));
    body_writer.write_u8(0);
    body_writer.write_be16(static_cast<uint16_t>(extensions.size()));
    body_writer.write_bytes(extensions);
    return body;
}

bool ssl_context::dtls13_connection::parse_certificate(const const_byte_view body, vector<x509_cert>& chain) {
    byte_reader input(body);
    const optional<uint8_t> context_length = input.read_u8();
    if (!context_length) {
        return fail("malformed DTLS 1.3 Certificate");
    }
    const optional<const_byte_view> context = input.read_bytes(*context_length);
    const optional<uint32_t> list_length = input.read_be24();
    if (!context || !list_length) {
        return fail("malformed DTLS 1.3 Certificate");
    }
    const optional<const_byte_view> list = input.read_bytes(*list_length);
    if (!list) {
        return fail("malformed DTLS 1.3 Certificate");
    }
    byte_reader certificates(*list);
    vector<x509_cert> parsed;
    while (!certificates.exhausted()) {
        const optional<uint32_t> length = certificates.read_be24();
        if (!length) {
            return fail("malformed DTLS 1.3 certificate list");
        }
        const optional<const_byte_view> der = certificates.read_bytes(*length);
        const optional<uint16_t> extension_length = certificates.read_be16();
        if (!der || !extension_length) {
            return fail("malformed DTLS 1.3 certificate list");
        }
        if (!certificates.skip(*extension_length)) {
            return fail("malformed DTLS 1.3 certificate list");
        }
        const optional<x509_cert> certificate = x509_cert::parse(*der);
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
    const byte_vector hash = transcript_hash();
    const byte_vector content = make_certificate_verify_content(context, hash.view());
    const public_key leaf = certificate.subject_public_key();
    if (!leaf.is_valid() || !leaf.verify(*algorithm, content.view(), signature)) {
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
        if (config_->session_reuse && session_ && cached_session_usable() &&
            session_->version() == tls_version::tls_1_3 && !session_->secret().empty() && !session_->ticket().empty() &&
            supported_dtls13_suite(session_->cipher_suite()) &&
            contains_suite(configured_suites(), session_->cipher_suite())) {
            psk_.assign(session_->secret().begin(), session_->secret().end());
            psk_ticket_.assign(session_->ticket().begin(), session_->ticket().end());
            psk_mode_ = true;
            suite_ = session_->cipher_suite();
        }
    }
    if (psk_mode_ && !contains_suite(configured_suites(), suite_)) {
        psk_.clear();
        psk_ticket_.clear();
        psk_mode_ = false;
        session_reused_ = false;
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
            if (hello.empty() || !apply_psk_binder(hello)) {
                return false;
            }
            add_handshake(handshake_client_hello, hello.view(), 0);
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
        if (body.size() >= 34 && memory_compare(body.data() + 2, hello_retry_random, 32) == 0) {
            if (hrr_received_) {
                return fail("unexpected second HelloRetryRequest");
            }
            hrr_received_ = true;
            // RFC 8446 4.1.4: a second ClientHello must not offer early_data and 0-RTT keys are discarded.
            early_data_offered_ = false;
            early_data_accepted_ = false;
            early_keys_ready_ = false;
            early_read_ = dtls13_record_layer();
            early_write_ = dtls13_record_layer();
            client_early_secret_.clear();
            pending_early_records_.clear();
            pending_early_buffer_bytes_ = 0;
            byte_reader input(body.view());
            const optional<uint16_t> legacy = input.read_be16();
            const optional<const_byte_view> random = input.read_bytes(32);
            const optional<uint8_t> session_length = input.read_u8();
            if (!legacy || !random || !session_length) {
                return fail("malformed HelloRetryRequest");
            }
            const optional<const_byte_view> session = input.read_bytes(*session_length);
            const optional<uint16_t> cipher = input.read_be16();
            const optional<uint8_t> compression = input.read_u8();
            const optional<uint16_t> extensions_length = input.read_be16();
            if (!session || !cipher || !compression || !extensions_length) {
                return fail("malformed HelloRetryRequest");
            }
            const optional<const_byte_view> extensions = input.read_bytes(*extensions_length);
            if (!extensions) {
                return fail("malformed HelloRetryRequest");
            }
            const auto selected_hrr_suite = static_cast<tls_cipher_suite>(*cipher);
            if (!supported_dtls13_suite(selected_hrr_suite)) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
                return fail("server selected an unsupported DTLS 1.3 cipher suite");
            }
            if (!contains_suite(configured_suites(), selected_hrr_suite)) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
                return fail("server selected a cipher suite we did not offer");
            }
            if (psk_mode_ && suite_ != selected_hrr_suite) {
                psk_.clear();
                psk_ticket_.clear();
                psk_mode_ = false;
                session_reused_ = false;
            }
            suite_ = selected_hrr_suite;
            const_byte_view cookie_value{};
            if (!find_extension(*extensions, extension_cookie, cookie_value) || cookie_value.size() < 3) {
                return fail("HelloRetryRequest is missing a cookie");
            }
            const auto cookie_length = static_cast<uint16_t>((cookie_value[0] << 8) | cookie_value[1]);
            if (cookie_value.size() < 2 + cookie_length || cookie_length == 0) {
                return fail("malformed HelloRetryRequest cookie");
            }
            cookie_.assign(cookie_value.data() + 2, cookie_value.data() + 2 + cookie_length);
            transcript_ = message_hash_transcript(suite_hash(), transcript_);
            append_received(type, sequence, body.view());
            begin_flight();
            {
                byte_vector hello = make_client_hello();
                if (hello.empty() || !apply_psk_binder(hello)) {
                    return false;
                }
                add_handshake(handshake_client_hello, hello.view(), 0);
            }
            if (!send_flight(true)) {
                return false;
            }
            continue;
        }
        append_received(type, sequence, body.view());
        byte_reader input(body.view());
        const optional<uint16_t> legacy = input.read_be16();
        const optional<const_byte_view> random = input.read_bytes(32);
        const optional<uint8_t> session_length = input.read_u8();
        if (!legacy || !random || !session_length) {
            return fail("malformed ServerHello");
        }
        const optional<const_byte_view> session = input.read_bytes(*session_length);
        const optional<uint16_t> cipher = input.read_be16();
        const optional<uint8_t> compression = input.read_u8();
        const optional<uint16_t> extensions_length = input.read_be16();
        if (!session || !cipher || !compression || !extensions_length) {
            return fail("malformed ServerHello");
        }
        const optional<const_byte_view> extensions = input.read_bytes(*extensions_length);
        if (!extensions) {
            return fail("malformed ServerHello");
        }
        const auto selected_suite = static_cast<tls_cipher_suite>(*cipher);
        if (!supported_dtls13_suite(selected_suite)) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("server selected an unsupported DTLS 1.3 cipher suite");
        }
        if (!contains_suite(configured_suites(), selected_suite)) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("server selected a cipher suite we did not offer");
        }
        suite_ = selected_suite;
        const_byte_view versions{};
        if (!find_extension(*extensions, extension_supported_versions, versions) || versions.size() != 2 ||
            static_cast<uint16_t>((versions[0] << 8) | versions[1]) != dtls13_version) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
            return fail("server did not select DTLS 1.3");
        }
        const_byte_view key_share{};
        if (!find_extension(*extensions, extension_key_share, key_share) || key_share.size() != 36 ||
            static_cast<uint16_t>((key_share[0] << 8) | key_share[1]) != 0x001d ||
            static_cast<uint16_t>((key_share[2] << 8) | key_share[3]) != 32) {
            return fail("unsupported server key share");
        }
        const_byte_view psk_selected{};
        if (!find_extension(*extensions, 0x0029, psk_selected)) {
            psk_mode_ = false;
            psk_.clear();
            psk_ticket_.clear();
            early_data_offered_ = false;
            early_data_accepted_ = false;
            early_keys_ready_ = false;
            early_read_ = dtls13_record_layer();
            early_write_ = dtls13_record_layer();
        } else if (!psk_mode_) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::illegal_parameter));
            return fail("server selected an unoffered pre_shared_key");
        } else {
            if (session_ != nullptr && suite_ != session_->cipher_suite()) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::illegal_parameter));
                return fail("server selected a cipher suite inconsistent with pre_shared_key");
            }
            session_reused_ = true;
        }
        server_random_.assign(random->begin(), random->end());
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
    const const_byte_view psk_ikm = psk_mode_ ? const_byte_view(psk_.view()) : const_byte_view(zeros.view());
    early_secret_ = tls_hkdf_extract(hash, zeros.view(), psk_ikm);
    const byte_vector derived =
            tls_hkdf_expand_label(hash, early_secret_.view(), "derived", const_byte_view(), hash_length);
    handshake_secret_ = tls_hkdf_extract(hash, derived.view(), pre_master.view());
    client_handshake_secret_ = tls13_derive_secret(hash, handshake_secret_.view(), "c hs traffic", transcript_.view());
    server_handshake_secret_ = tls13_derive_secret(hash, handshake_secret_.view(), "s hs traffic", transcript_.view());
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
            byte_reader input(body.view());
            const optional<uint16_t> extensions_length = input.read_be16();
            if (!extensions_length) {
                return fail("malformed EncryptedExtensions");
            }
            const optional<const_byte_view> extensions = input.read_bytes(*extensions_length);
            if (!extensions) {
                return fail("malformed EncryptedExtensions");
            }
            const_byte_view alpn{};
            if (find_extension(*extensions, extension_alpn, alpn) && alpn.size() >= 3) {
                const uint8_t length = alpn[2];
                if (alpn.size() >= static_cast<size_t>(3 + length)) {
                    alpn_ = string(reinterpret_cast<const char*>(alpn.data() + 3), length);
                }
            }
            const_byte_view early_extension{};
            if (find_extension(*extensions, 0x002a, early_extension)) {
                if (!early_data_offered_ || !early_data_sent_ || !psk_mode_) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::illegal_parameter));
                    return fail("server sent an unsolicited early_data extension");
                }
                early_data_accepted_ = true;
            }
            append_received(type, sequence, body.view());
        } else if (type == handshake_certificate) {
            if (!parse_certificate(body.view(), peer_chain_)) {
                return false;
            }
            got_certificate = true;
            append_received(type, sequence, body.view());
        } else if (type == handshake_certificate_verify) {
            if (!got_certificate) {
                return fail("CertificateVerify before Certificate");
            }
            if (!verify_certificate_verify(body.view(), peer_chain_.front(), "server")) {
                return false;
            }
            got_certificate_verify = true;
            append_received(type, sequence, body.view());
        } else if (type == 13) {
            client_certificate_requested_ = true;
            byte_reader request(body.view());
            const optional<uint8_t> context_length = request.read_u8();
            if (!context_length) {
                return fail("malformed CertificateRequest");
            }
            const optional<const_byte_view> request_context = request.read_bytes(*context_length);
            if (!request_context) {
                return fail("malformed CertificateRequest");
            }
            client_certificate_context_.assign(request_context->begin(), request_context->end());
            append_received(type, sequence, body.view());
        } else if (type == handshake_finished) {
            const byte_vector finished_key = tls_hkdf_expand_label(hash, server_handshake_secret_.view(), "finished",
                                                                   const_byte_view(), hash_length);
            const byte_vector expected = finished_verify_data(finished_key);
            if (!constant_time_equal(expected.view(), body.view())) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
                return fail("server Finished verification failed");
            }
            server_verify_data_ = body;
            append_received(type, sequence, body.view());
            break;
        } else {
            return fail("unexpected DTLS 1.3 handshake message");
        }
    }
    if (!psk_mode_ && (!got_certificate || !got_certificate_verify)) {
        return fail("incomplete DTLS 1.3 server flight");
    }
    if (config_->verify_peer && !psk_mode_) {
        if (!verify_server_certificate()) {
            return false;
        }
    }
    if (psk_mode_) {
        vector<x509_cert> cached_chain;
        if (session_ != nullptr && parse_peer_chain_der(session_->peer_certificates(), cached_chain)) {
            peer_chain_ = move(cached_chain);
        } else if (config_->verify_peer) {
            return fail("invalid cached peer certificate chain");
        }
    }

    const byte_vector derived_two =
            tls_hkdf_expand_label(hash, handshake_secret_.view(), "derived", const_byte_view(), hash_length);
    master_secret_ = tls_hkdf_extract(hash, derived_two.view(), zeros.view());
    client_application_secret_ = tls13_derive_secret(hash, master_secret_.view(), "c ap traffic", transcript_.view());
    server_application_secret_ = tls13_derive_secret(hash, master_secret_.view(), "s ap traffic", transcript_.view());
    if (!install_epoch(3, server_application_secret_, application_read_) ||
        !install_epoch(3, client_application_secret_, application_write_)) {
        return false;
    }
    application_keys_ready_ = true;

    const byte_vector client_finished_key =
            tls_hkdf_expand_label(hash, client_handshake_secret_.view(), "finished", const_byte_view(), hash_length);
    const byte_vector client_verify = finished_verify_data(client_finished_key);
    client_verify_data_ = client_verify;
    begin_flight();
    if (client_certificate_requested_) {
        const bool have_certificate = !config_->certificate_chain.empty() && config_->certificate_key.is_valid();
        client_certificate_sent_ = have_certificate;
        byte_vector certificate;
        byte_writer certificate_writer(certificate);
        certificate_writer.write_u8(static_cast<uint8_t>(client_certificate_context_.size()));
        certificate_writer.write_bytes(client_certificate_context_);
        const byte_vector body_certificates = make_certificate13(
                const_byte_view(), have_certificate ? config_->certificate_chain : vector<x509_cert>());
        certificate_writer.write_bytes(const_byte_view(body_certificates.data() + 1, body_certificates.size() - 1));
        add_handshake(handshake_certificate, certificate.view(), 2);
        if (have_certificate) {
            const uint16_t scheme_code = preferred_signature_code(config_->certificate_key);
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
            const byte_vector transcript = transcript_hash();
            const byte_vector content = make_certificate_verify_content("client", transcript.view());
            const byte_vector signature = config_->certificate_key.sign(*algorithm, content.view());
            byte_vector certificate_verify;
            byte_writer verify_writer(certificate_verify);
            verify_writer.write_be16(scheme_code);
            verify_writer.write_be16(static_cast<uint16_t>(signature.size()));
            verify_writer.write_bytes(signature);
            add_handshake(handshake_certificate_verify, certificate_verify.view(), 2);
        }
    }
    add_handshake(handshake_finished, client_verify.view(), 2);
    if (!send_flight(true)) {
        return false;
    }
    resumption_master_secret_ = tls13_derive_secret(hash, master_secret_.view(), "res master", transcript_.view());
    // Acknowledge the server handshake flight so it can stop retransmitting before the client
    // waits for a NewSessionTicket.
    (void) send_ack();
    collect_session_ticket(300);
    peer_verified_ = true;
    established_ = true;
    flight_timed_ = false;
    reassembler_.discard_out_of_order();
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
    if (!parse_client_hello(body.view(), first)) {
        return fail("malformed ClientHello");
    }
    if (first.version != dtls13_legacy_version) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::protocol_version));
        return fail("unsupported DTLS version");
    }
    append_received(type, sequence, body.view());
    const_byte_view versions{};
    bool offers13 = false;
    if (find_extension(first.extensions, extension_supported_versions, versions) && !versions.empty()) {
        const size_t count = versions[0];
        for (size_t index = 1; index + 1 < versions.size() && index <= count; index += 2) {
            if (static_cast<uint16_t>((versions[index] << 8) | versions[index + 1]) == dtls13_version) {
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
        const psk_offer offer = locate_psk(body.view(), first.extensions);
        if (offer.valid && config_->session_reuse) {
            const shared_ptr<tls_session> cached = lookup_ticket(offer.ticket);
            if (cached != nullptr && supported_dtls13_suite(cached->cipher_suite()) &&
                contains_suite(configured_suites(), cached->cipher_suite()) &&
                suite_offered(first.suites, cached->cipher_suite())) {
                const tls_hash psk_hash = hash_for_suite(cached->cipher_suite());
                const byte_vector finished_key = tls_hkdf_expand_label(psk_hash, cached->secret(), "finished",
                                                                       const_byte_view(), tls_hash_size(psk_hash));
                const byte_vector partial =
                        tls_hash_digest(psk_hash, const_byte_view(body.data(), offer.binder_offset));
                const byte_vector expected = tls_hmac(psk_hash, finished_key.view(), partial.view());
                const bool client_auth_expected = config_->require_client_certificate || config_->verify_peer;
                const bool bound_to_client_certificate = !cached->client_certificate_fingerprint().empty();
                const bool cached_identity_usable =
                        !client_auth_expected ||
                        inner::cached_client_chain_usable(*cached, config_->trust_store, config_->verify_depth,
                                                          x509_purpose::client_auth);
                if (client_auth_expected == bound_to_client_certificate && cached_identity_usable &&
                    constant_time_equal(expected.view(), offer.binder)) {
                    psk_.assign(cached->secret().begin(), cached->secret().end());
                    psk_mode_ = true;
                    suite_ = cached->cipher_suite();
                    session_reused_ = true;
                    resumed_client_cert_fingerprint_.assign(cached->client_certificate_fingerprint().begin(),
                                                            cached->client_certificate_fingerprint().end());
                    if (has_extension(first.extensions, 0x002a)) {
                        early_candidate_ = true;
                        early_offer_age_ = offer.age;
                        early_offer_ticket_.assign(offer.ticket.begin(), offer.ticket.end());
                        early_ticket_session_ = cached;
                        client_hello_transcript_ = transcript_;
                    }
                }
            }
        }
    }
    const byte_vector expected_cookie = cookie_for(body.view());
    if (expected_cookie.empty()) {
        return fail("failed to compute the DTLS 1.3 cookie");
    }
    bool cookie_ok = psk_mode_ || (first.cookie.size() == expected_cookie.size() &&
                                   constant_time_equal(first.cookie, expected_cookie.view()));
    client_hello_view hello = first;
    if (!cookie_ok) {
        const uint16_t chosen = select_dtls13_suite(configured_suites(), first.suites);
        if (chosen == 0) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("no common DTLS 1.3 cipher suite");
        }
        suite_ = static_cast<tls_cipher_suite>(chosen);
        psk_.clear();
        psk_ticket_.clear();
        psk_mode_ = false;
        session_reused_ = false;
        early_candidate_ = false;
        early_offer_age_ = 0;
        early_offer_ticket_.clear();
        early_ticket_session_.reset();
        client_hello_transcript_.clear();
        pending_early_records_.clear();
        pending_early_buffer_bytes_ = 0;
        byte_vector extensions;
        byte_writer extensions_writer(extensions);
        {
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(dtls13_version);
            extensions_writer.write_bytes(make_extension(extension_supported_versions, data));
        }
        {
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(static_cast<uint16_t>(expected_cookie.size()));
            data_writer.write_bytes(expected_cookie);
            extensions_writer.write_bytes(make_extension(extension_cookie, data));
        }
        byte_vector hrr;
        byte_writer hrr_writer(hrr);
        hrr_writer.write_be16(dtls13_legacy_version);
        hrr_writer.write_bytes(const_byte_view(hello_retry_random, 32));
        hrr_writer.write_u8(static_cast<uint8_t>(first.session_id.size()));
        hrr_writer.write_bytes(first.session_id);
        hrr_writer.write_be16(chosen);
        hrr_writer.write_u8(0);
        hrr_writer.write_be16(static_cast<uint16_t>(extensions.size()));
        hrr_writer.write_bytes(extensions);
        transcript_ = message_hash_transcript(suite_hash(), transcript_);
        begin_flight();
        add_handshake(handshake_server_hello, hrr.view(), 0);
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
        if (!parse_client_hello(body.view(), second)) {
            return fail("malformed ClientHello");
        }
        if (has_extension(second.extensions, extension_early_data)) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::illegal_parameter));
            return fail("early_data is not allowed after HelloRetryRequest");
        }
        if (second.cookie.size() != expected_cookie.size() ||
            !constant_time_equal(second.cookie, expected_cookie.view())) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("DTLS 1.3 cookie verification failed");
        }
        append_received(type, sequence, body.view());
        hello = second;
    }
    if (!hrr_sent_ && !psk_mode_) {
        const uint16_t chosen = select_dtls13_suite(configured_suites(), hello.suites);
        if (chosen == 0) {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::handshake_failure));
            return fail("no common DTLS 1.3 cipher suite");
        }
        suite_ = static_cast<tls_cipher_suite>(chosen);
    }

    if (!psk_mode_) {
        const psk_offer offer = locate_psk(body.view(), hello.extensions);
        if (offer.valid && config_->session_reuse) {
            const shared_ptr<tls_session> cached = lookup_ticket(offer.ticket);
            if (cached != nullptr && supported_dtls13_suite(cached->cipher_suite()) &&
                contains_suite(configured_suites(), cached->cipher_suite()) &&
                suite_offered(hello.suites, cached->cipher_suite()) &&
                (!hrr_sent_ || cached->cipher_suite() == suite_)) {
                const tls_hash psk_hash = hash_for_suite(cached->cipher_suite());
                const byte_vector finished_key = tls_hkdf_expand_label(psk_hash, cached->secret(), "finished",
                                                                       const_byte_view(), tls_hash_size(psk_hash));
                const byte_vector partial =
                        tls_hash_digest(psk_hash, const_byte_view(body.data(), offer.binder_offset));
                const byte_vector expected = tls_hmac(psk_hash, finished_key.view(), partial.view());
                const bool client_auth_expected = config_->require_client_certificate || config_->verify_peer;
                const bool bound_to_client_certificate = !cached->client_certificate_fingerprint().empty();
                const bool cached_identity_usable =
                        !client_auth_expected ||
                        inner::cached_client_chain_usable(*cached, config_->trust_store, config_->verify_depth,
                                                          x509_purpose::client_auth);
                if (client_auth_expected == bound_to_client_certificate && cached_identity_usable &&
                    constant_time_equal(expected.view(), offer.binder)) {
                    psk_.assign(cached->secret().begin(), cached->secret().end());
                    psk_mode_ = true;
                    suite_ = cached->cipher_suite();
                    session_reused_ = true;
                    resumed_client_cert_fingerprint_.assign(cached->client_certificate_fingerprint().begin(),
                                                            cached->client_certificate_fingerprint().end());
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
            const auto list_length = static_cast<uint16_t>((alpn_value[0] << 8) | alpn_value[1]);
            if (alpn_value.size() >= 2 + list_length) {
                byte_reader protocols(const_byte_view(alpn_value.data() + 2, list_length));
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
    const byte_vector server_hello = make_server_hello();
    add_handshake(handshake_server_hello, server_hello.view(), 0);
    x25519_public_key peer_key{};
    for (size_t index = 0; index < 32; ++index) {
        peer_key[index] = key_share[6 + index];
    }
    const x25519_public_key shared = x25519::exchange(server_private, peer_key);
    const byte_vector pre_master(shared.begin(), shared.end());
    const tls_hash hash = suite_hash();
    const size_t hash_length = tls_hash_size(hash);
    const byte_vector zeros(hash_length, 0);
    const const_byte_view psk_ikm = psk_mode_ ? const_byte_view(psk_.view()) : const_byte_view(zeros.view());
    early_secret_ = tls_hkdf_extract(hash, zeros.view(), psk_ikm);
    const byte_vector derived =
            tls_hkdf_expand_label(hash, early_secret_.view(), "derived", const_byte_view(), hash_length);
    handshake_secret_ = tls_hkdf_extract(hash, derived.view(), pre_master.view());
    client_handshake_secret_ = tls13_derive_secret(hash, handshake_secret_.view(), "c hs traffic", transcript_.view());
    server_handshake_secret_ = tls13_derive_secret(hash, handshake_secret_.view(), "s hs traffic", transcript_.view());
    if (!install_epoch(2, server_handshake_secret_, handshake_write_) ||
        !install_epoch(2, client_handshake_secret_, handshake_read_)) {
        return false;
    }
    handshake_keys_ready_ = true;
    if (early_candidate_ && psk_mode_ && early_ticket_session_ != nullptr) {
        bool accepted = true;
        const nanoseconds elapsed = system_clock::now() - early_ticket_session_->created();
        const milliseconds expected_age = time_cast<milliseconds>(elapsed) + early_ticket_session_->age_add();
        const milliseconds difference = early_offer_age_ - expected_age;
        if (difference > early_data_age_tolerance_ || difference < -early_data_age_tolerance_) {
            accepted = false;
        }
        if (!config_->early_data_enabled) {
            accepted = false;
        }
        const string replay_key = session_key(early_offer_ticket_.view(), sni_hostname_, alpn_);
        const system_clock::time_point now_system = system_clock::now();
        const system_clock::time_point replay_expires = early_ticket_session_->expires();
        const steady_clock::time_point now_steady = steady_clock::now();
        {
            lock<mutex> guard(config_->early_data_replay_mutex);
            auto& used = config_->early_data_replay_used;
            auto iter = used.begin();
            while (iter != used.end()) {
                if (iter->second.expires <= now_system) {
                    iter = used.erase(iter);
                } else {
                    ++iter;
                }
            }
            if (used.contains(replay_key)) {
                accepted = false;
            }
            if (accepted) {
                if (used.size() >= config_->early_data_replay_capacity) {
                    // Never evict a still-valid replay record. Reject the new 0-RTT attempt and
                    // let the connection continue with a normal 1-RTT PSK handshake instead.
                    accepted = false;
                } else {
                    used[replay_key] = tls_context_config::early_data_replay_entry{now_steady, replay_expires};
                }
            }
        }
        if (accepted) {
            early_data_accepted_ = true;
            client_early_secret_ =
                    tls13_derive_secret(hash, early_secret_.view(), "c e traffic", client_hello_transcript_.view());
            if (install_epoch(1, client_early_secret_, early_read_)) {
                early_keys_ready_ = true;
            } else {
                early_data_accepted_ = false;
            }
        }
    }

    if (!pending_early_records_.empty()) {
        vector<byte_vector> pending = move(pending_early_records_);
        pending_early_buffer_bytes_ = 0;
        for (const byte_vector& record: pending) {
            bool duplicate = false;
            bool ack_received = false;
            if (!process_datagram(record.view(), duplicate, ack_received)) {
                return false;
            }
        }
    }
    byte_vector ee_extensions;
    byte_writer ee_extensions_writer(ee_extensions);
    if (!alpn_.empty()) {
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_u8(static_cast<uint8_t>(alpn_.size()));
        list_writer.write_string(alpn_.view());
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(list.size()));
        data_writer.write_bytes(list);
        ee_extensions_writer.write_bytes(make_extension(extension_alpn, data));
    }
    if (early_data_accepted_) {
        ee_extensions_writer.write_bytes(make_extension(0x002a, byte_vector()));
    }
    byte_vector ee;
    byte_writer ee_writer(ee);
    ee_writer.write_be16(static_cast<uint16_t>(ee_extensions.size()));
    ee_writer.write_bytes(ee_extensions);
    add_handshake(handshake_encrypted_extensions, ee.view(), 2);
    if (config_->require_client_certificate || config_->verify_peer) {
        client_certificate_requested_ = true;
        byte_vector request;
        byte_writer request_writer(request);
        request_writer.write_u8(0);
        request_writer.write_be16(0);
        add_handshake(13, request.view(), 2);
    }
    if (!psk_mode_) {
        if (config_->certificate_chain.empty() || !config_->certificate_key.is_valid()) {
            return fail("server certificate is not configured");
        }
        {
            const byte_vector certificate = make_certificate13(const_byte_view(), config_->certificate_chain);
            add_handshake(handshake_certificate, certificate.view(), 2);
        }
        {
            const uint16_t scheme_code = preferred_signature_code(config_->certificate_key);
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
            const byte_vector transcript = transcript_hash();
            const byte_vector content = make_certificate_verify_content("server", transcript.view());
            const byte_vector signature = config_->certificate_key.sign(*algorithm, content.view());
            byte_vector certificate_verify;
            byte_writer verify_writer(certificate_verify);
            verify_writer.write_be16(scheme_code);
            verify_writer.write_be16(static_cast<uint16_t>(signature.size()));
            verify_writer.write_bytes(signature);
            add_handshake(handshake_certificate_verify, certificate_verify.view(), 2);
        }
    }
    {
        const byte_vector finished_key = tls_hkdf_expand_label(hash, server_handshake_secret_.view(), "finished",
                                                               const_byte_view(), hash_length);
        const byte_vector verify = finished_verify_data(finished_key);
        server_verify_data_ = verify;
        add_handshake(handshake_finished, verify.view(), 2);
    }
    const byte_vector derived_two =
            tls_hkdf_expand_label(hash, handshake_secret_.view(), "derived", const_byte_view(), hash_length);
    master_secret_ = tls_hkdf_extract(hash, derived_two.view(), zeros.view());
    client_application_secret_ = tls13_derive_secret(hash, master_secret_.view(), "c ap traffic", transcript_.view());
    server_application_secret_ = tls13_derive_secret(hash, master_secret_.view(), "s ap traffic", transcript_.view());
    if (!install_epoch(3, client_application_secret_, application_read_) ||
        !install_epoch(3, server_application_secret_, application_write_)) {
        return false;
    }
    application_keys_ready_ = true;
    if (!send_flight(true)) {
        return false;
    }

    const byte_vector client_finished_key =
            tls_hkdf_expand_label(hash, client_handshake_secret_.view(), "finished", const_byte_view(), hash_length);
    const byte_vector expected = finished_verify_data(client_finished_key);
    while (true) {
        if (!receive_handshake(type, sequence, body)) {
            return false;
        }
        if (type == handshake_certificate) {
            if (!client_certificate_requested_) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
                return fail("unexpected client Certificate");
            }
            vector<x509_cert> chain;
            if (!parse_certificate(body.view(), chain)) {
                return false;
            }
            if (chain.empty()) {
                if (config_->require_client_certificate) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::certificate_required));
                    return fail("client certificate is required");
                }
                if (psk_mode_ && !resumed_client_cert_fingerprint_.empty()) {
                    (void) send_alert(2, static_cast<uint8_t>(tls_alert::bad_certificate));
                    return fail("client certificate does not match the resumed session");
                }
            } else {
                const x509_verify_result verified = config_->trust_store.verify(
                        chain, string_view(), config_->verify_depth, x509_purpose::client_auth);
                if (!verified) {
                    const bool revocation_error = verified.message.find("revocation") != string::npos;
                    (void) send_alert(2,
                                      static_cast<uint8_t>(
                                              verified.error == x509_verify_error::revoked
                                                      ? tls_alert::certificate_revoked
                                                      : (revocation_error ? tls_alert::bad_certificate_status_response
                                                                          : tls_alert::bad_certificate)));
                    return fail(revocation_error ? "client certificate revocation verification failed"
                                                 : "client certificate verification failed");
                }
                if (psk_mode_ && !resumed_client_cert_fingerprint_.empty()) {
                    const byte_vector fingerprint = SHA256::hash(chain.front().der().view());
                    if (!constant_time_equal(fingerprint.view(), resumed_client_cert_fingerprint_.view())) {
                        (void) send_alert(2, static_cast<uint8_t>(tls_alert::bad_certificate));
                        return fail("client certificate does not match the resumed session");
                    }
                }
                peer_chain_ = chain;
            }
            append_received(type, sequence, body.view());
        } else if (type == handshake_certificate_verify) {
            if (peer_chain_.empty()) {
                return fail("CertificateVerify without client certificate");
            }
            if (!verify_certificate_verify(body.view(), peer_chain_.front(), "client")) {
                return false;
            }
            append_received(type, sequence, body.view());
        } else if (type == handshake_finished) {
            if (!constant_time_equal(expected.view(), body.view())) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::decrypt_error));
                return fail("client Finished verification failed");
            }
            client_verify_data_ = body;
            append_received(type, sequence, body.view());
            break;
        } else {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
            return fail("unexpected client handshake message");
        }
    }
    peer_verified_ = true;
    established_ = true;
    flight_timed_ = false;
    resumption_master_secret_ = tls13_derive_secret(hash, master_secret_.view(), "res master", transcript_.view());
    (void) send_new_session_ticket();
    (void) send_ack();
    reassembler_.discard_out_of_order();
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
    const byte_vector finished_key =
            tls_hkdf_expand_label(hash, psk_.view(), "finished", const_byte_view(), hash_length);
    const byte_vector partial = tls_hash_digest(hash, const_byte_view(hello.data(), psk_binder_offset_));
    const byte_vector binder = tls_hmac(hash, finished_key.view(), partial.view());
    memory_copy(hello.data() + psk_binder_offset_ + 3, binder.data(), hash_length);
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
                                                  const uint32_t age_add, const uint32_t lifetime,
                                                  const_byte_view client_certificate_fingerprint,
                                                  const vector<x509_cert>& client_chain) {
    if (!config_ || ticket.empty() || psk.empty()) {
        return;
    }
    const optional<tls_session> session = tls_session::create(
            tls_version::tls_1_3, suite_, const_byte_view(), psk.view(), ticket, system_clock::now(),
            seconds(static_cast<int64_t>(lifetime)), false, age_add, client_certificate_fingerprint);
    if (!session) {
        return;
    }
    const tls_session stored = attach_peer_certificates(*session, client_chain);
    if (!stored.is_valid()) {
        return;
    }
    const string key = session_key(ticket, sni_hostname_, alpn_);
    lock<mutex> guard(config_->session_mutex);
    config_->session_ids[key] = make_shared<tls_session>(stored);
    const auto limit = config_->session_cache_size > 0 ? config_->session_cache_size : 4_KB;
    while (config_->session_ids.size() > limit && !config_->session_ids.empty()) {
        config_->session_ids.erase(config_->session_ids.begin());
    }
}

bool ssl_context::dtls13_connection::send_new_session_ticket() {
    if (!config_ || !config_->session_reuse || resumption_master_secret_.empty() || !application_keys_ready_) {
        return false;
    }
    byte_vector ticket;
    random_fill(ticket, 32);
    byte_vector nonce;
    random_fill(nonce, 8);
    const tls_hash hash = suite_hash();
    const size_t hash_length = tls_hash_size(hash);
    const byte_vector psk =
            tls_hkdf_expand_label(hash, resumption_master_secret_.view(), "resumption", nonce.view(), hash_length);
    const auto age_add = static_cast<uint32_t>(secret::next_uint64() & 0xFFFFFFFFULL);
    const auto configured = config_->session_timeout;
    const seconds lifetime_value = configured.count() <= 0
                                           ? seconds(300)
                                           : (configured > max_ticket_lifetime ? max_ticket_lifetime : configured);
    const auto lifetime = static_cast<uint32_t>(lifetime_value.count());
    byte_vector fingerprint;
    if (!peer_chain_.empty()) {
        fingerprint = SHA256::hash(peer_chain_.front().der().view());
    }
    store_ticket(ticket.view(), psk, age_add, lifetime, fingerprint.view(), peer_chain_);
    byte_vector body;
    byte_writer body_writer(body);
    body_writer.write_be32(lifetime);
    body_writer.write_be32(age_add);
    body_writer.write_u8(static_cast<uint8_t>(nonce.size()));
    body_writer.write_bytes(nonce);
    body_writer.write_be16(static_cast<uint16_t>(ticket.size()));
    body_writer.write_bytes(ticket);
    byte_vector ticket_extensions;
    byte_writer ticket_extensions_writer(ticket_extensions);
    {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be32(early_data_limit_);
        ticket_extensions_writer.write_bytes(make_extension(0x002a, data));
    }
    body_writer.write_be16(static_cast<uint16_t>(ticket_extensions.size()));
    body_writer.write_bytes(ticket_extensions);
    const byte_vector encoded = dtls_serialize_handshake(4, next_send_sequence_++, body.view());
    const byte_vector record = application_write_.seal(tls_content_type::handshake, encoded.view());
    return !record.empty() && send_datagram(record);
}

bool ssl_context::dtls13_connection::parse_new_session_ticket(const const_byte_view body) {
    if (resumption_master_secret_.empty()) {
        return true;
    }
    byte_reader input(body);
    const optional<const_byte_view> lifetime_bytes = input.read_bytes(4);
    const optional<const_byte_view> age_add_bytes = input.read_bytes(4);
    const optional<uint8_t> nonce_length = input.read_u8();
    if (!lifetime_bytes || !age_add_bytes || !nonce_length) {
        return fail("malformed NewSessionTicket");
    }
    const optional<const_byte_view> nonce = input.read_bytes(*nonce_length);
    const optional<uint16_t> ticket_length = input.read_be16();
    if (!nonce || !ticket_length) {
        return fail("malformed NewSessionTicket");
    }
    const optional<const_byte_view> ticket = input.read_bytes(*ticket_length);
    const optional<uint16_t> extensions_length = input.read_be16();
    if (!ticket || !extensions_length) {
        return fail("malformed NewSessionTicket");
    }
    if (!input.skip(*extensions_length)) {
        return fail("malformed NewSessionTicket");
    }
    uint32_t lifetime = 0;
    uint32_t age_add = 0;
    for (size_t index = 0; index < 4; ++index) {
        lifetime = (lifetime << 8) | (*lifetime_bytes)[index];
        age_add = (age_add << 8) | (*age_add_bytes)[index];
    }
    if (lifetime == 0 || ticket->empty()) {
        return true;
    }
    if (!config_->session_reuse) {
        return true;
    }
    const tls_hash hash = suite_hash();
    const byte_vector psk =
            tls_hkdf_expand_label(hash, resumption_master_secret_.view(), "resumption", *nonce, tls_hash_size(hash));
    byte_vector client_fingerprint;
    if (client_certificate_sent_) {
        client_fingerprint = current_client_certificate_fingerprint();
    }
    const optional<tls_session> session = tls_session::create(
            tls_version::tls_1_3, suite_, const_byte_view(), psk.view(), *ticket, system_clock::now(),
            seconds(static_cast<int64_t>(lifetime)), false, age_add, client_fingerprint.view());
    if (session) {
        const tls_session stored = attach_peer_certificates(*session, peer_chain_);
        if (stored.is_valid()) {
            session_ = make_shared<tls_session>(attach_session_metadata(stored));
        }
    }
    return true;
}

bool ssl_context::dtls13_connection::process_post_handshake() {
    while (true) {
        optional<dtls_handshake_message> message = reassembler_.next();
        if (!message) {
            break;
        }
        if (message->type == handshake_new_session_ticket) {
            if (is_server_) {
                (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
                return fail("unexpected NewSessionTicket from client");
            }
            if (!parse_new_session_ticket(message->body.view())) {
                return false;
            }
        } else if (message->type == handshake_key_update) {
            if (!handle_key_update(message->body.view())) {
                return false;
            }
        } else {
            (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
            return fail("unexpected post-handshake message");
        }
    }
    return true;
}

bool ssl_context::dtls13_connection::handle_key_update(const const_byte_view body) {
    uint8_t request_update = 0;
    if (!dtls13_parse_key_update(body, request_update)) {
        (void) send_alert(2, static_cast<uint8_t>(tls_alert::unexpected_message));
        return fail("malformed KeyUpdate");
    }
    if (!update_application_keys(false)) {
        return false;
    }
    if (request_update == 1) {
        if (!send_key_update(0)) {
            return false;
        }
        if (!update_application_keys(true)) {
            return false;
        }
    }
    return true;
}

bool ssl_context::dtls13_connection::send_key_update(const uint8_t request_update) {
    if (!application_keys_ready_) {
        return fail("DTLS 1.3 application keys are not ready");
    }
    const byte_t body[1] = {request_update};
    const byte_vector encoded =
            dtls_serialize_handshake(handshake_key_update, next_send_sequence_++, const_byte_view(body, 1));
    const byte_vector record = application_write_.seal(tls_content_type::handshake, encoded.view());
    if (record.empty() || !send_datagram(record)) {
        return fail("failed to send DTLS 1.3 KeyUpdate");
    }
    return true;
}

bool ssl_context::dtls13_connection::update_application_keys(const bool write_side) {
    byte_vector& secret = write_side ? (is_server_ ? server_application_secret_ : client_application_secret_)
                                     : (is_server_ ? client_application_secret_ : server_application_secret_);
    dtls13_record_layer& layer = write_side ? application_write_ : application_read_;
    if (secret.empty()) {
        return fail("application traffic secret is missing");
    }
    const byte_vector updated = dtls13_update_traffic_secret(suite_, secret.view());
    if (updated.empty()) {
        return fail("failed to update DTLS 1.3 traffic secret");
    }
    if (!layer.rekey(updated.view())) {
        return fail("failed to update DTLS 1.3 traffic keys");
    }
    secret = updated;
    return true;
}

void ssl_context::dtls13_connection::collect_session_ticket(const milliseconds timeout) {
    if (config_ == nullptr || !config_->session_reuse) {
        return;
    }
    const milliseconds deadline = steady_clock::now_milliseconds() + timeout;
    while (session_ == nullptr && steady_clock::now_milliseconds() < deadline) {
        const milliseconds remaining = deadline - steady_clock::now_milliseconds();
        if (remaining.count() <= 0) {
            break;
        }
        if (flight_active_ && flight_timed_ && steady_clock::now_milliseconds() >= flight_deadline_) {
            (void) retransmit_flight();
        }
        byte_vector datagram;
        const int status = wait_datagram(datagram, remaining);
        if (status <= 0) {
            break;
        }
        bool duplicate = false;
        bool ack_received = false;
        if (!process_datagram(datagram.view(), duplicate, ack_received)) {
            return;
        }
        if (!process_post_handshake()) {
            return;
        }
        if (duplicate) {
            (void) respond_to_duplicate();
        }
        // Acknowledge the NewSessionTicket (and any retransmitted handshake records).
        (void) send_ack();
    }
}

NEFORCE_END_NAMESPACE__
