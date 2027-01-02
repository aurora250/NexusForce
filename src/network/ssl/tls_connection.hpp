#ifndef NEFORCE_NETWORK_SSL_TLS_CONNECTION_HPP__
#define NEFORCE_NETWORK_SSL_TLS_CONNECTION_HPP__
#include <NeForce/core/container/flat_unordered_map.hpp>
#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/ocsp.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/byte_size.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include "tls_crypto.hpp"
NEFORCE_BEGIN_NAMESPACE__

class sni_manager;

struct ssl_context::tls_context_config {
    struct credential {
        vector<x509_cert> certificate_chain;
        private_key certificate_key;
        vector<byte_vector> ocsp_responses;
    };
    struct early_data_replay_entry {
        steady_clock::time_point recorded;
        system_clock::time_point expires;
    };

    tls_version min_version{tls_version::tls_1_2};
    tls_version max_version{tls_version::tls_1_3};
    bool verify_peer{true};
    bool require_client_certificate{false};
    size_t verify_depth{8};
    vector<tls_cipher_suite> suites;
    vector<string> alpn;
    vector<string> groups;
    vector<byte_vector> ocsp_responses;
    vector<x509_cert> certificate_chain;
    private_key certificate_key;
    vector<credential> additional_certificates;
    x509_store trust_store;
    vector<crl> crls;
    vector<ocsp_response> trust_store_ocsp_responses;
    byte_vector ticket_key;
    string sni;
    bool session_reuse{true};
    bool ocsp_stapling{false};
    bool require_ocsp_stapling{false};
    ssl_revocation_policy revocation_policy{ssl_revocation_policy::required};
    bool early_data_enabled{false};
    bool tls12_short_connection_acceleration{false};
    seconds session_timeout{300};
    byte_size session_cache_size{4_KB};
    flat_unordered_map<string, early_data_replay_entry> early_data_replay_used;
    mutex early_data_replay_mutex;
    size_t early_data_replay_capacity{4096};
    mutex session_mutex;
    flat_unordered_map<string, shared_ptr<tls_session>> session_ids;
};

class ssl_context::tls_connection {
public:
    tls_connection() = default;
    tls_connection(shared_ptr<tls_context_config> config, native_fd_type fd);

    void reset(shared_ptr<tls_context_config> config, native_fd_type fd);
    void set_sni_hostname(const string& hostname);
    void set_peer_identity(const string& identity);
    void set_io_deadline(optional<steady_clock::time_point> deadline, const atomic<bool>* running);
    void set_server_sni(const sni_manager* manager) noexcept { sni_manager_ = manager; }

    void accept();
    NEFORCE_NODISCARD bool connect();
    NEFORCE_NODISCARD ssize_t read(void* buffer, size_t size);
    NEFORCE_NODISCARD ssize_t write(const void* buffer, size_t size);
    NEFORCE_NODISCARD int pending() const noexcept;
    void shutdown();
    void close() noexcept;

    NEFORCE_NODISCARD x509_cert peer_certificate() const;
    NEFORCE_NODISCARD vector<ocsp_response> peer_ocsp_responses() const;
    NEFORCE_NODISCARD bool verify_peer() const noexcept;
    NEFORCE_NODISCARD string cipher_name() const;
    NEFORCE_NODISCARD string version_name() const;
    NEFORCE_NODISCARD tls_version protocol_version() const noexcept;
    NEFORCE_NODISCARD string alpn_negotiated() const;

    NEFORCE_NODISCARD byte_vector export_keying_material(string_view label, const_byte_view context,
                                                         size_t length) const;

    NEFORCE_NODISCARD bool session_reused() const noexcept;
    NEFORCE_NODISCARD bool session_resumable() const noexcept;
    NEFORCE_NODISCARD shared_ptr<tls_session> session() const;
    void set_session(shared_ptr<tls_session> session);
    void poll_session_tickets();
    NEFORCE_NODISCARD const string& last_error() const noexcept;
    NEFORCE_NODISCARD void* native_handle() noexcept;
    NEFORCE_NODISCARD bool is_valid() const noexcept;
    NEFORCE_NODISCARD bool is_established() const noexcept;

private:
    NEFORCE_NODISCARD bool accept_impl();
    NEFORCE_NODISCARD bool handshake13_client();
    NEFORCE_NODISCARD bool handshake13_server();
    NEFORCE_NODISCARD bool handshake12_client();
    NEFORCE_NODISCARD bool handshake12_client_flight(const x25519_private_key& client_private,
                                                     const x25519_public_key& client_public,
                                                     const byte_vector& client_random);
    NEFORCE_NODISCARD bool handshake12_server();
    NEFORCE_NODISCARD bool read_record(tls_content_type& type, byte_vector& payload);
    NEFORCE_NODISCARD bool write_record(tls_content_type type, const_byte_view payload);
    NEFORCE_NODISCARD bool read_exact(void* buffer, size_t size);
    NEFORCE_NODISCARD bool write_all(const void* buffer, size_t size);
    NEFORCE_NODISCARD bool wait_io(bool writing);
    void select_server_credentials();
    bool select_server_certificate(bool tls13);
    NEFORCE_NODISCARD const tls_context_config& server_credentials() const noexcept;
    NEFORCE_NODISCARD const vector<x509_cert>& server_certificate_chain() const noexcept;
    NEFORCE_NODISCARD const private_key& server_certificate_key() const noexcept;
    NEFORCE_NODISCARD const vector<byte_vector>& server_ocsp_responses() const noexcept;
    NEFORCE_NODISCARD bool parse_client_signature_algorithms(const vector<tls_extension>& extensions);
    NEFORCE_NODISCARD bool validate_client_hello_extensions(const vector<tls_extension>& extensions);
    NEFORCE_NODISCARD bool select_server_signature_scheme(bool tls13, uint16_t& scheme_code,
                                                          signature_algorithm& algorithm) const;
    NEFORCE_NODISCARD bool read_handshake_message(byte_t& type, byte_vector& body);
    void append_transcript(const_byte_view message);
    void append_transcript(const byte_vector& message);
    NEFORCE_NODISCARD byte_vector transcript_hash() const;
    NEFORCE_NODISCARD const string& verification_identity() const noexcept;
    NEFORCE_NODISCARD byte_vector current_client_certificate_fingerprint() const;
    NEFORCE_NODISCARD bool verify_server_certificate();
    NEFORCE_NODISCARD bool cached_session_usable() const;
    NEFORCE_NODISCARD tls_session attach_session_metadata(tls_session session) const;
    NEFORCE_NODISCARD bool validate_server_ocsp_responses() const;
    NEFORCE_NODISCARD bool send_handshake(byte_t type, const_byte_view body, bool encrypted);
    NEFORCE_NODISCARD bool send_post_handshake(byte_t type, const_byte_view body);
    NEFORCE_NODISCARD bool fail(string_view message, uint8_t alert = 0);
    NEFORCE_NODISCARD vector<tls_cipher_suite> tls12_client_suites() const;
    NEFORCE_NODISCARD vector<tls_cipher_suite> tls12_server_suites(const private_key& key) const;

    NEFORCE_NODISCARD bool record_available() const;
    NEFORCE_NODISCARD bool collect_post_handshake();
    bool consume_post_handshake_messages();
    NEFORCE_NODISCARD bool handle_new_session_ticket(const_byte_view body);
    NEFORCE_NODISCARD bool handle_key_update(const_byte_view body);
    NEFORCE_NODISCARD bool update_application_keys(bool write_side);
    void send_alert(uint8_t level, uint8_t description) noexcept;
    NEFORCE_NODISCARD bool issue_session_ticket();
    NEFORCE_NODISCARD byte_vector seal_ticket(const byte_vector& psk, uint32_t age_add,
                                              const_byte_view client_certificate_fingerprint,
                                              const vector<x509_cert>& client_chain) const;
    NEFORCE_NODISCARD optional<tls_session> open_ticket(const_byte_view ticket) const;
    void store_tls12_session(const_byte_view id, const_byte_view master_secret, bool extended_master_secret,
                             const_byte_view client_certificate_fingerprint, const vector<x509_cert>& peer_chain);
    NEFORCE_NODISCARD shared_ptr<tls_session> lookup_tls12_session(const_byte_view id);
    NEFORCE_NODISCARD bool send_client_certificate13();
    NEFORCE_NODISCARD bool verify_client_certificate(const vector<x509_cert>& chain);
    NEFORCE_NODISCARD bool select_client_certificate_signature(uint16_t& scheme_code,
                                                               signature_algorithm& algorithm) const;

    shared_ptr<tls_context_config> config_;
    shared_ptr<tls_context_config> selected_credentials_;
    const sni_manager* sni_manager_{nullptr};
    native_fd_type fd_{invalid_fd};
    string sni_hostname_;
    string peer_identity_;
    optional<steady_clock::time_point> io_deadline_;
    const atomic<bool>* io_running_{nullptr};
    string alpn_;
    string last_error_;
    vector<x509_cert> peer_chain_;
    vector<ocsp_response> peer_ocsp_responses_;
    vector<x509_cert> requested_chain_;
    byte_vector transcript_;
    byte_vector handshake_buffer_;
    byte_vector read_buffer_;
    shared_ptr<tls_session> session_;
    tls_record_layer read_layer_;
    tls_record_layer write_layer_;
    byte_vector prefetched_message_;
    byte_vector pre_shared_key_;
    byte_vector offered_session_id_;
    byte_vector negotiated_session_id_;
    byte_vector master_secret_;
    byte_vector resumption_master_secret_;
    byte_vector exporter_master_secret_;
    byte_vector client_random_;
    byte_vector server_random_;
    byte_vector read_app_secret_;
    byte_vector write_app_secret_;
    byte_vector client_cert_context_;
    bool client_cert_requested_{false};
    bool client_certificate_sent_{false};
    bool close_notify_received_{false};
    bool close_notify_sent_{false};
    uint32_t ccs_count_{0};
    vector<uint16_t> client_cert_signature_algorithms_;
    byte_vector client_cert_fingerprint_;
    byte_vector resumed_client_cert_fingerprint_;
    byte_t prefetched_type_{0};
    uint8_t failure_alert_{static_cast<uint8_t>(tls_alert::handshake_failure)};
    vector<tls_cipher_suite> offered_suites_;
    const tls_context_config::credential* selected_server_credential_{nullptr};
    vector<uint16_t> client_signature_algorithms_;
    vector<uint16_t> client_signature_algorithms_cert_;
    bool client_signature_algorithms_present_{false};
    bool client_signature_algorithms_cert_present_{false};
    tls_version version_{tls_version::tls_1_3};
    tls_cipher_suite suite_{tls_cipher_suite::tls_aes_128_gcm_sha256};
    bool is_server_{false};
    bool established_{false};
    bool peer_verified_{false};
    bool session_reused_{false};
    bool encrypted_read_{false};
    bool has_prefetched_{false};
    bool handshake_message_seen_{false};
    bool psk_accepted_{false};
    bool ocsp_requested_{false};
    bool extended_master_secret_{false};
    bool offered_tls13_{false};
};

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_TLS_CONNECTION_HPP__
