#include <NeForce/network/udp_socket.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include "core/async/execution/reactor_wait.hpp"
NEFORCE_BEGIN_NAMESPACE__

udp_socket::udp_socket() = default;

udp_socket::~udp_socket() = default;

udp_socket::udp_socket(udp_socket&&) noexcept = default;

udp_socket& udp_socket::operator=(udp_socket&&) noexcept = default;

void udp_socket::open(const ip_family f) { open_ip(f, type::dgram, protocol::udp); }

ssize_t udp_socket::send_to(memory_view<const char> data, const ip_address& endpoint, const int flags) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }

    if (!endpoint.is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid destination endpoint for UDP send"));
    }
    if (data.empty()) {
        return 0;
    }

    const ssize_t result =
            ::sendto(fd_, data.data(), static_cast<int>(data.size()), flags, endpoint.data(), endpoint.size());

    if (result < 0) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        const int err = ::WSAGetLastError();
        if (socket_exception::is_would_block(err)) {
            return 0;
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to send UDP datagram to specified endpoint",
                                                 error_code(err, system_category())));
#else
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to send UDP datagram to specified endpoint"));
#endif
    }
    return result;
}

ssize_t udp_socket::send(memory_view<const char> data, const int flags) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid socket fd for UDP send"));
    }

    const ssize_t result = ::send(fd_, data.data(), static_cast<int>(data.size()), flags);
    if (result < 0) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        const int err = ::WSAGetLastError();
        if (socket_exception::is_would_block(err)) {
            return 0;
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to send UDP datagram to connected endpoint",
                                                 error_code(err, system_category())));
#else
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to send UDP datagram to connected endpoint"));
#endif
    }
    return result;
}

pair<ssize_t, ip_address> udp_socket::receive_from(memory_view<char> buffer, const int flags) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid socket fd for UDP receive"));
    }

    if (buffer.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Receive buffer cannot be empty"));
    }

    ::sockaddr_storage addr_storage;
    ::socklen_t addrlen = sizeof(addr_storage);

    ssize_t result = ::recvfrom(fd_, buffer.data(), static_cast<int>(buffer.size()), flags,
                                reinterpret_cast<struct sockaddr*>(&addr_storage), &addrlen);

    if (result < 0) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        const int err = ::WSAGetLastError();
        if (socket_exception::is_would_block(err)) {
            return {0, ip_address{}};
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to receive UDP datagram", error_code(err, system_category())));
#else
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return {0, ip_address{}};
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to receive UDP datagram"));
#endif
    }

    ip_address sender;
    if (addr_storage.ss_family == AF_INET) {
        sender = ip_address(*reinterpret_cast<const sockaddr_in*>(&addr_storage));
    } else if (addr_storage.ss_family == AF_INET6) {
        sender = ip_address(*reinterpret_cast<const sockaddr_in6*>(&addr_storage));
    } else {
        NEFORCE_THROW_EXCEPTION(socket_exception("Unsupport socket type"));
    }

    return {result, move(sender)};
}

ssize_t udp_socket::receive(memory_view<char> buffer, const int flags) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid socket fd for UDP receive"));
    }

    if (buffer.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Receive buffer cannot be empty"));
    }

    const ssize_t result = ::recv(fd_, buffer.data(), static_cast<int>(buffer.size()), flags);
    if (result < 0) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        const int err = ::WSAGetLastError();
        if (socket_exception::is_would_block(err)) {
            return 0;
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to receive UDP datagram from connected endpoint",
                                                 error_code(err, system_category())));
#else
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to receive UDP datagram from connected endpoint"));
#endif
    }
    return result;
}

#ifdef NEFORCE_STANDARD_20
task<result<pair<size_t, ip_address>>> udp_socket::async_receive_from(memory_view<char> buffer,
                                                                      cancellation_slot slot) {
    if (!is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (buffer.empty()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    reactor* ctx = co_await inner::current_reactor{};
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    if (!ensure_nonblocking()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    bool waited = false;
    while (true) {
        if (waited) {
            const auto ready = co_await inner::reactor_wait_awaiter{ctx, native_handle(), io_event::readable, slot};
            if (!ready) {
                co_return unexpected(ready.error());
            }
        }

        ::sockaddr_storage storage{};
        ::socklen_t length = sizeof(storage);
        const ssize_t received = ::recvfrom(fd_, buffer.data(), static_cast<int>(buffer.size()), 0,
                                            reinterpret_cast<::sockaddr*>(&storage), &length);
        if (received >= 0) {
            ip_address sender;
            if (storage.ss_family == AF_INET) {
                sender = ip_address(*reinterpret_cast<const sockaddr_in*>(&storage));
            } else if (storage.ss_family == AF_INET6) {
                sender = ip_address(*reinterpret_cast<const sockaddr_in6*>(&storage));
            } else {
                co_return unexpected(make_error_code(errc::address_family_not_supported));
            }
            co_return make_pair(static_cast<size_t>(received), move(sender));
        }

        const int error = network_exception::last_error().value();
        if (!socket_exception::is_would_block(error)) {
            co_return unexpected(error_code(error, error_category::system()));
        }
        waited = true;
    }
}

task<result<size_t>> udp_socket::async_send_to(memory_view<const char> data, ip_address endpoint,
                                               cancellation_slot slot) {
    if (!is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (!endpoint.is_valid()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    reactor* ctx = co_await inner::current_reactor{};
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    if (!ensure_nonblocking()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    bool waited = false;
    while (true) {
        if (waited) {
            const auto ready = co_await inner::reactor_wait_awaiter{ctx, native_handle(), io_event::writable, slot};
            if (!ready) {
                co_return unexpected(ready.error());
            }
        }

        const ssize_t sent =
                ::sendto(fd_, data.data(), static_cast<int>(data.size()), 0, endpoint.data(), endpoint.size());
        if (sent >= 0) {
            co_return static_cast<size_t>(sent);
        }

        const int error = network_exception::last_error().value();
        if (!socket_exception::is_would_block(error)) {
            co_return unexpected(error_code(error, error_category::system()));
        }
        waited = true;
    }
}
#endif

NEFORCE_END_NAMESPACE__
