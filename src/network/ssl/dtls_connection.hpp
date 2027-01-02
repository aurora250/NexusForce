#ifndef NEFORCE_NETWORK_SSL_DTLS_CONNECTION_HPP__
#define NEFORCE_NETWORK_SSL_DTLS_CONNECTION_HPP__
#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/time/duration.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/network/ssl/tls/tls_types.hpp>
#include "dtls_interface.hpp"
#include "dtls_record.hpp"
#include "tls_connection.hpp"
NEFORCE_BEGIN_NAMESPACE__

class ssl_context::dtls_connection : public ssl_context::dtls_interface {
public:
    dtls_connection() = default;
    dtls_connection(shared_ptr<tls_context_config> config, native_fd_type fd);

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
    void poll_session_tickets() override;
    NEFORCE_NODISCARD const string& last_error() const noexcept override;
    NEFORCE_NODISCARD void* native_handle() noexcept override;
    NEFORCE_NODISCARD bool is_valid() const noexcept override;
    NEFORCE_NODISCARD bool is_established() const noexcept override;

    void set_retransmit_timeout(milliseconds ms);
    void set_max_retransmissions(size_t count);
    void set_fragment_size(size_t size);
    void set_handshake_timeout(milliseconds ms);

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
    void append_received(uint8_t type, uint16_t sequence, const_byte_view body);
    NEFORCE_NODISCARD bool wait_ccs();
    NEFORCE_NODISCARD bool wait_for_handshake_data(bool& duplicate);
    NEFORCE_NODISCARD bool process_datagram(const_byte_view datagram, bool& duplicate);
    NEFORCE_NODISCARD bool process_record(const dtls_record_header& header, const_byte_view record,
                                          const_byte_view raw_record, bool& duplicate);
    NEFORCE_NODISCARD bool process_payload(tls_content_type type, const byte_vector& payload, bool& duplicate);

    void begin_flight();
    void add_handshake(uint8_t type, const_byte_view body, bool encrypted, bool hash_transcript = true);
    void add_record(tls_content_type type, uint16_t epoch, const_byte_view payload);
    NEFORCE_NODISCARD bool send_flight(bool timed);
    NEFORCE_NODISCARD bool retransmit_flight();
    NEFORCE_NODISCARD bool resend_flight();
    NEFORCE_NODISCARD bool respond_to_duplicate();
    void rearm_flight() noexcept;
    void cancel_flight() noexcept;
    NEFORCE_NODISCARD bool send_alert(uint8_t level, uint8_t description) noexcept;
    NEFORCE_NODISCARD bool send_datagram(const byte_vector& datagram, bool transient_ok = false);
    NEFORCE_NODISCARD int wait_datagram(byte_vector& datagram, milliseconds timeout);

    NEFORCE_NODISCARD byte_vector make_client_hello() const;
    NEFORCE_NODISCARD byte_vector cookie_context(const_byte_view client_hello) const;
    NEFORCE_NODISCARD byte_vector compute_cookie(const_byte_view client_hello) const;
    NEFORCE_NODISCARD byte_vector transcript_hash() const;
    NEFORCE_NODISCARD tls_hash suite_hash() const;
    NEFORCE_NODISCARD bool parse_server_hello(const_byte_view body);
    NEFORCE_NODISCARD bool parse_certificate(const_byte_view body, vector<x509_cert>& chain);
    NEFORCE_NODISCARD bool verify_client_certificate(const vector<x509_cert>& chain);
    NEFORCE_NODISCARD bool install_read_keys(const byte_vector& master, const byte_vector& client_random,
                                             const byte_vector& server_random);
    NEFORCE_NODISCARD bool install_write_keys(const byte_vector& master, const byte_vector& client_random,
                                              const byte_vector& server_random);

    shared_ptr<tls_context_config> config_;
    native_fd_type fd_{invalid_fd};
    bool is_server_{false};
    bool established_{false};
    bool peer_verified_{false};
    tls_version version_{tls_version::tls_1_2};
    tls_cipher_suite suite_{tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256};
    string sni_hostname_;
    string peer_identity_;
    string alpn_;
    string last_error_;
    vector<x509_cert> peer_chain_;
    vector<x509_cert> requested_chain_;
    byte_vector transcript_;
    byte_vector read_buffer_;
    byte_vector client_random_;
    byte_vector server_random_;
    byte_vector cookie_;
    byte_vector master_secret_;
    byte_vector client_verify_data_;
    byte_vector server_verify_data_;

    dtls_record_layer plain_read_;
    dtls_record_layer secure_read_;
    dtls_record_layer plain_write_;
    dtls_record_layer secure_write_;
    bool read_keys_ready_{false};
    bool write_keys_ready_{false};
    bool peer_ccs_received_{false};
    vector<byte_vector> pending_secure_records_;
    size_t pending_secure_buffer_bytes_{0};

    dtls_handshake_reassembler reassembler_;
    uint16_t next_send_sequence_{0};
    vector<flight_record> flight_;
    bool flight_active_{false};
    bool flight_timed_{false};
    bool awaiting_response_{false};
    milliseconds last_resend_{0};
    size_t retransmit_count_{0};
    milliseconds flight_deadline_{0};
    milliseconds retransmit_initial_{1000};
    milliseconds retransmit_max_{8000};
    size_t max_retransmissions_{6};
    milliseconds handshake_timeout_{60000};
    milliseconds read_timeout_{30000};
    size_t fragment_size_{1024};

    bool client_cert_requested_{false};
    bool client_certificate_sent_{false};
    bool extended_master_secret_{false};
    bool close_notify_received_{false};
    bool close_notify_sent_{false};
};

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_DTLS_CONNECTION_HPP__
