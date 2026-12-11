#include <NeForce/network/ssl/ssl_exception.hpp>
NEFORCE_BEGIN_NAMESPACE__

string ssl_error_category::message(const int32_t ev) const {
    if (ev == 0) {
        return "";
    }
    return tls_category().message(ev);
}

const error_category& ssl_category() noexcept {
    static ssl_error_category instance;
    return instance;
}

error_code ssl_exception::last_ssl_error() noexcept { return {0, ssl_category()}; }

string tls_error_category::message(const int32_t ev) const {
    switch (static_cast<tls_errc>(ev)) {
        case tls_errc::protocol_error:
            return "TLS protocol error";
        case tls_errc::unexpected_message:
            return "TLS unexpected handshake message";
        case tls_errc::decode_error:
            return "TLS decode error";
        case tls_errc::decrypt_error:
            return "TLS decrypt error";
        case tls_errc::bad_record_mac:
            return "TLS record authentication failed";
        case tls_errc::record_overflow:
            return "TLS record overflow";
        case tls_errc::handshake_failure:
            return "TLS handshake failure";
        case tls_errc::bad_certificate:
            return "TLS bad certificate";
        case tls_errc::certificate_expired:
            return "TLS certificate expired";
        case tls_errc::unknown_ca:
            return "TLS unknown CA";
        case tls_errc::hostname_mismatch:
            return "TLS hostname mismatch";
        case tls_errc::no_application_protocol:
            return "TLS no application protocol";
        case tls_errc::unsupported_version:
            return "TLS unsupported version";
        case tls_errc::unsupported_cipher:
            return "TLS unsupported cipher suite";
        case tls_errc::unsupported_group:
            return "TLS unsupported key exchange group";
        case tls_errc::would_block:
            return "TLS operation would block";
        case tls_errc::closed:
            return "TLS connection closed";
        default:
            return "Unknown TLS error";
    }
}

const error_category& tls_category() noexcept {
    static tls_error_category instance;
    return instance;
}

error_code ssl_exception::last_tls_error() noexcept { return last_ssl_error(); }

NEFORCE_END_NAMESPACE__
