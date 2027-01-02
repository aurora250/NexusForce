#ifndef NEFORCE_NETWORK_SSL_DTLS13_CONNECTION_HPP__
#define NEFORCE_NETWORK_SSL_DTLS13_CONNECTION_HPP__
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/network/ssl/tls/tls_types.hpp>
#include "dtls13_record.hpp"
#include "dtls_interface.hpp"
#include "tls_connection.hpp"
NEFORCE_BEGIN_NAMESPACE__

class ssl_context::dtls13_connection : public ssl_context::dtls_interface {
public:
    dtls13_connection() = default;
    dtls13_connection(shared_ptr<tls_context_config> config, native_fd_type fd);

    void reset(shared_ptr<tls_context_config> config, native_fd_type fd);
    void set_sni_hostname(const string& hostname) override;
    void set_peer_identity(const string& identity) override;
    void accept() override;
    NEFORCE_NODISCARD bool connect() override;
    NEFORCE_NODISCARD ssize_t read(void* buffer, size_t size) override;
    NEFORCE_NODISCARD ssize_t write(const void* buffer, size_t size) override;
    NEFORCE_NODISCARD int pending() const noexcept override;
    void shutdown() noexcept override;
    void close() noexcept override;
    NEFORCE_NODISCARD x509_cert peer_certificate() const override;
    NEFORCE_NODISCARD bool verify_peer() const noexcept override;
    NEFORCE_NODISCARD string cipher_name() const override;
    NEFORCE_NODISCARD string version_name() const override;
    NEFORCE_NODISCARD tls_version protocol_version() const noexcept override;
    NEFORCE_NODISCARD string alpn_negotiated() const override;
    NEFORCE_NODISCARD bool session_reused() const noexcept override;
    NEFORCE_NODISCARD bool session_resumable() const noexcept override;
    NEFORCE_NODISCARD shared_ptr<tls_session> session() const override;
    void set_session(shared_ptr<tls_session> session) override;
    void poll_session_tickets() override;
    NEFORCE_NODISCARD const string& last_error() const noexcept override;
    NEFORCE_NODISCARD void* native_handle() noexcept override;
    NEFORCE_NODISCARD bool is_valid() const noexcept override;
    NEFORCE_NODISCARD bool is_established() const noexcept override;
    NEFORCE_NODISCARD bool is_dtls13() const noexcept override { return true; }
    NEFORCE_NODISCARD bool early_data_accepted() const noexcept override { return early_data_accepted_; }
    bool write_early_data(const void* buffer, size_t size) override;

    void set_retransmit_timeout(milliseconds ms);
    void set_max_retransmissions(size_t count);
    void set_fragment_size(size_t size);
    void set_handshake_timeout(milliseconds ms);
    void set_early_data_age_tolerance(milliseconds ms);
    void set_early_data_age_offset(milliseconds ms);

private:
    struct flight_record {
        tls_content_type type{tls_content_type::handshake};
        uint16_t epoch{0};
        byte_vector payload;
    };

    NEFORCE_NODISCARD bool fail(string_view message);
    NEFORCE_NODISCARD bool handshake_client();
    NEFORCE_NODISCARD bool handshake_server();
    NEFORCE_NODISCARD bool receive_handshake(uint8_t& type, uint16_t& sequence, byte_vector& body);
    NEFORCE_NODISCARD bool wait_for_handshake_data(bool& duplicate);
    NEFORCE_NODISCARD bool process_datagram(const_byte_view datagram, bool& duplicate, bool& ack_received);
    NEFORCE_NODISCARD bool process_handshake_message(uint8_t type, const byte_vector& body, bool& duplicate);
    void begin_flight();
    void add_handshake(uint8_t type, const_byte_view body, uint16_t epoch);
    void add_record(tls_content_type type, uint16_t epoch, const_byte_view payload);
    NEFORCE_NODISCARD bool send_flight(bool timed);
    NEFORCE_NODISCARD bool resend_flight();
    NEFORCE_NODISCARD bool retransmit_flight();
    NEFORCE_NODISCARD bool respond_to_duplicate();
    void cancel_flight() noexcept;
    NEFORCE_NODISCARD bool send_ack();
    void remember_ack(uint64_t epoch, uint64_t sequence);
    NEFORCE_NODISCARD bool send_alert(uint8_t level, uint8_t description);
    NEFORCE_NODISCARD bool send_datagram(const byte_vector& datagram, bool transient_ok = false);
    NEFORCE_NODISCARD int wait_datagram(byte_vector& datagram, milliseconds timeout);
    NEFORCE_NODISCARD bool install_epoch(uint16_t epoch, const byte_vector& secret, dtls13_record_layer& layer);
    NEFORCE_NODISCARD bool apply_psk_binder(byte_vector& hello);
    NEFORCE_NODISCARD shared_ptr<tls_session> lookup_ticket(const_byte_view ticket);
    void store_ticket(const_byte_view ticket, const byte_vector& psk, uint32_t age_add, uint32_t lifetime,
                      const_byte_view client_certificate_fingerprint, const vector<x509_cert>& client_chain);
    NEFORCE_NODISCARD bool send_new_session_ticket();
    void collect_session_ticket(milliseconds timeout);
    NEFORCE_NODISCARD bool parse_new_session_ticket(const_byte_view body);
    NEFORCE_NODISCARD bool process_post_handshake();
    NEFORCE_NODISCARD bool handle_key_update(const_byte_view body);
    NEFORCE_NODISCARD bool send_key_update(uint8_t request_update);
    NEFORCE_NODISCARD bool update_application_keys(bool write_side);
    NEFORCE_NODISCARD vector<tls_cipher_suite> configured_suites() const;
    NEFORCE_NODISCARD const string& verification_identity() const noexcept;
    NEFORCE_NODISCARD byte_vector current_client_certificate_fingerprint() const;
    NEFORCE_NODISCARD bool cached_session_usable() const;
    NEFORCE_NODISCARD tls_session attach_session_metadata(tls_session session) const;
    NEFORCE_NODISCARD bool verify_server_certificate();

    NEFORCE_NODISCARD byte_vector make_client_hello();
    NEFORCE_NODISCARD byte_vector make_server_hello() const;
    NEFORCE_NODISCARD byte_vector transcript_hash() const;
    NEFORCE_NODISCARD tls_hash suite_hash() const;
    void append_transcript(uint8_t type, const_byte_view body);
    void append_received(uint8_t type, uint16_t sequence, const_byte_view body);
    NEFORCE_NODISCARD byte_vector finished_verify_data(const byte_vector& finished_key) const;
    NEFORCE_NODISCARD bool verify_certificate_verify(const_byte_view body, const x509_cert& certificate,
                                                     const char* context);
    NEFORCE_NODISCARD bool parse_certificate(const_byte_view body, vector<x509_cert>& chain);
    NEFORCE_NODISCARD byte_vector cookie_for(const_byte_view client_hello) const;

    shared_ptr<tls_context_config> config_;
    native_fd_type fd_{invalid_fd};
    bool is_server_{false};
    bool established_{false};
    bool peer_verified_{false};
    tls_version version_{tls_version::tls_1_3};
    tls_cipher_suite suite_{tls_cipher_suite::tls_aes_128_gcm_sha256};
    string sni_hostname_;
    string peer_identity_;
    string alpn_;
    string last_error_;
    vector<x509_cert> peer_chain_;
    byte_vector resumed_client_cert_fingerprint_;
    byte_vector transcript_;
    byte_vector read_buffer_;
    byte_vector client_random_;
    byte_vector server_random_;
    byte_vector cookie_;
    byte_vector client_private_;
    byte_vector client_public_;
    byte_vector server_private_;
    byte_vector server_public_;
    byte_vector early_secret_;
    byte_vector handshake_secret_;
    byte_vector master_secret_;
    byte_vector client_handshake_secret_;
    byte_vector server_handshake_secret_;
    byte_vector client_application_secret_;
    byte_vector server_application_secret_;
    byte_vector client_verify_data_;
    byte_vector server_verify_data_;
    dtls13_record_layer handshake_read_;
    dtls13_record_layer handshake_write_;
    dtls13_record_layer application_read_;
    dtls13_record_layer application_write_;
    dtls13_record_layer early_write_;
    dtls13_record_layer early_read_;
    bool early_data_accepted_{false};
    bool early_keys_ready_{false};
    vector<byte_vector> pending_early_records_;
    size_t pending_early_buffer_bytes_{0};
    bool early_candidate_{false};
    milliseconds early_offer_age_{0};
    byte_vector early_offer_ticket_;
    shared_ptr<tls_session> early_ticket_session_;
    byte_vector client_hello_transcript_;
    byte_vector client_early_secret_;
    size_t early_bytes_{0};
    uint32_t early_data_limit_{4096};
    milliseconds early_data_age_tolerance_{60000};
    milliseconds early_data_age_offset_{0};
    bool client_certificate_requested_{false};
    bool client_certificate_sent_{false};
    byte_vector client_certificate_context_;
    bool early_data_sent_{false};
    bool handshake_keys_ready_{false};
    bool application_keys_ready_{false};
    dtls_handshake_reassembler reassembler_;
    uint16_t next_send_sequence_{0};
    uint64_t plain_sequence_{0};
    vector<flight_record> flight_;
    bool flight_active_{false};
    bool flight_timed_{false};
    bool awaiting_response_{false};
    size_t retransmit_count_{0};
    milliseconds flight_deadline_{0};
    milliseconds last_resend_{0};
    milliseconds retransmit_initial_{1000};
    milliseconds retransmit_max_{8000};
    size_t max_retransmissions_{6};
    milliseconds handshake_timeout_{60000};
    milliseconds read_timeout_{30000};
    size_t fragment_size_{1024};
    bool close_notify_received_{false};
    bool close_notify_sent_{false};
    shared_ptr<tls_session> session_;
    byte_vector psk_ticket_;
    bool session_reused_{false};
    byte_vector psk_;
    bool psk_mode_{false};
    byte_vector resumption_master_secret_;
    uint32_t ticket_age_add_{0};
    bool early_data_offered_{false};
    uint32_t early_data_max_{0};
    size_t psk_binder_offset_{0};
    bool hrr_sent_{false};
    bool hrr_received_{false};
    bool acked_{false};
    vector<dtls13_record_number> pending_acks_;
};

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_DTLS13_CONNECTION_HPP__
