#include <NeForce/network/ip_socket.hpp>
NEFORCE_BEGIN_NAMESPACE__

void ip_socket::open_ip(const ip_family f, const type t, const protocol p) {
    if (f != ip_family::inet4 && f != ip_family::inet6) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid address family: only INET4 / INET6 are supported"));
    }

    close();

    fd_ = ::socket(static_cast<int>(f), static_cast<int>(t), static_cast<int>(p));
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to create IP socket"));
    }

    family_ = f;
}

ip_socket::ip_socket() = default;

ip_socket::ip_socket(const native_socket_type fd) noexcept :
socket_base(fd) {
    if (!is_open()) {
        return;
    }

    ::sockaddr_storage storage{};
    ::socklen_t length = sizeof(storage);
    if (::getsockname(fd_, reinterpret_cast<::sockaddr*>(&storage), &length) == 0) {
        if (storage.ss_family == AF_INET) {
            family_ = ip_family::inet4;
        } else if (storage.ss_family == AF_INET6) {
            family_ = ip_family::inet6;
        }
    }
}

ip_socket::ip_socket(ip_socket&&) noexcept = default;
ip_socket& ip_socket::operator=(ip_socket&&) noexcept = default;

ip_family ip_socket::address_family() const noexcept { return family_; }

bool ip_socket::is_ipv4() const noexcept { return family_ == ip_family::inet4; }

bool ip_socket::is_ipv6() const noexcept { return family_ == ip_family::inet6; }

void ip_socket::connect(const ip_address& endpoint) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }
    if (!endpoint.is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid endpoint"));
    }
    if (::connect(fd_, endpoint.data(), endpoint.size()) < 0) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to connect to remote endpoint"));
    }
}

bool ip_socket::close() noexcept {
    family_ = ip_family::undef;
    return socket_base::close();
}

NEFORCE_END_NAMESPACE__
