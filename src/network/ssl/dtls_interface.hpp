#ifndef NEFORCE_NETWORK_SSL_DTLS_INTERFACE_HPP__
#define NEFORCE_NETWORK_SSL_DTLS_INTERFACE_HPP__
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
NEFORCE_BEGIN_NAMESPACE__

class ssl_context::dtls_interface {
public:
    virtual ~dtls_interface() = default;
    virtual void set_sni_hostname(const string& hostname) = 0;
    virtual void set_peer_identity(const string& identity) = 0;
    virtual void accept() = 0;
    NEFORCE_NODISCARD virtual bool connect() = 0;
    virtual ssize_t read(void* buffer, size_t size) = 0;
    virtual ssize_t write(const void* buffer, size_t size) = 0;
    NEFORCE_NODISCARD virtual int pending() const noexcept = 0;
    virtual void shutdown() noexcept = 0;
    virtual void close() noexcept = 0;
    NEFORCE_NODISCARD virtual x509_cert peer_certificate() const = 0;
    NEFORCE_NODISCARD virtual bool verify_peer() const noexcept = 0;
    NEFORCE_NODISCARD virtual string cipher_name() const = 0;
    NEFORCE_NODISCARD virtual string version_name() const = 0;
    NEFORCE_NODISCARD virtual tls_version protocol_version() const noexcept = 0;
    NEFORCE_NODISCARD virtual string alpn_negotiated() const = 0;
    NEFORCE_NODISCARD virtual bool session_reused() const noexcept = 0;
    NEFORCE_NODISCARD virtual bool session_resumable() const noexcept = 0;
    NEFORCE_NODISCARD virtual shared_ptr<tls_session> session() const = 0;
    virtual void set_session(shared_ptr<tls_session> session) { (void) session; }
    virtual void poll_session_tickets() = 0;
    NEFORCE_NODISCARD virtual const string& last_error() const noexcept = 0;
    virtual void* native_handle() noexcept = 0;
    NEFORCE_NODISCARD virtual bool is_valid() const noexcept = 0;
    NEFORCE_NODISCARD virtual bool is_established() const noexcept = 0;
    NEFORCE_NODISCARD virtual bool is_dtls13() const noexcept { return false; }
    NEFORCE_NODISCARD virtual bool early_data_accepted() const noexcept { return false; }
    virtual bool write_early_data(const void* buffer, size_t size) {
        (void) buffer;
        (void) size;
        return false;
    }
};

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_DTLS_INTERFACE_HPP__
