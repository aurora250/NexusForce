#ifndef NEFORCE_SRC_NETWORK_SSL_DTLS_IO_HPP__
#define NEFORCE_SRC_NETWORK_SSL_DTLS_IO_HPP__
#include <NeForce/core/config/c++config.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <winsock2.h>
#else
#    include <cerrno>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

// Last socket error of the current thread, in the platform error domain.
inline int last_datagram_error() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    return ::WSAGetLastError();
#else
    return errno;
#endif
}

// Transient datagram errors: the datagram is lost, which DTLS already models,
// so the caller must drop it and keep waiting instead of failing the connection.
inline bool is_transient_datagram_error(const int error_code) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
    return error_code == WSAECONNRESET || error_code == WSAECONNREFUSED || error_code == WSAEINTR ||
           error_code == WSAEWOULDBLOCK || error_code == WSAEMSGSIZE || error_code == WSAENETUNREACH ||
           error_code == WSAEHOSTUNREACH;
#else
    return error_code == ECONNREFUSED || error_code == EINTR || error_code == EAGAIN || error_code == EWOULDBLOCK ||
           error_code == EMSGSIZE || error_code == ENETUNREACH || error_code == EHOSTUNREACH;
#endif
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_SRC_NETWORK_SSL_DTLS_IO_HPP__
