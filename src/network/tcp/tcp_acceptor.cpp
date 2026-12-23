#include <NeForce/network/tcp/tcp_acceptor.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <WinSock2.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

void tcp_acceptor::open(const ip_address& endpoint, const int backlog) {
    if (!endpoint.is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid endpoint for TCP acceptor"));
    }

    open_ip(endpoint.address_family(), type::stream, protocol::tcp);

    if (!set_reuse_address(true)) {
        close();
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to set SO_REUSEADDR on acceptor socket"));
    }

    if (::bind(fd_, endpoint.data(), endpoint.size()) < 0) {
        close();
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to bind acceptor socket to endpoint"));
    }

    if (::listen(fd_, backlog) < 0) {
        close();
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to listen on acceptor socket"));
    }
}

tcp_socket tcp_acceptor::accept() {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Acceptor socket is not open"));
    }

    ::sockaddr_storage client_storage{};
    ::socklen_t addrlen = sizeof(client_storage);

    const native_socket_type client_fd = ::accept(fd_, reinterpret_cast<::sockaddr*>(&client_storage), &addrlen);
    if (client_fd == invalid_socket) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to accept incoming connection"));
    }

    return tcp_socket(client_fd);
}

optional<tcp_socket> tcp_acceptor::accept_nonblock() {
    if (!is_open()) {
        return none;
    }

    ::sockaddr_storage client_storage{};
    ::socklen_t addrlen = sizeof(client_storage);

    const native_socket_type client_fd = ::accept(fd_, reinterpret_cast<::sockaddr*>(&client_storage), &addrlen);
    if (client_fd == invalid_socket) {
        const int error = network_exception::last_error().value();
        if (socket_exception::is_would_block(error)) {
            return none;
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to accept incoming connection in non-blocking mode"));
    }

    tcp_socket accepted(client_fd);
#ifdef NEFORCE_PLATFORM_WINDOWS
    ::WSAEventSelect(accepted.native_handle(), nullptr, 0);
#endif
    if (!accepted.set_nonblocking(false)) {
        accepted.close();
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to switch accepted socket into blocking mode"));
    }
    return accepted;
}

#ifdef NEFORCE_STANDARD_20
task<result<tcp_socket>> tcp_acceptor::async_accept(cancellation_slot slot) {
    if (!is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }

    reactor* ctx = co_await inner::current_reactor{};
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    if (!is_nonblocking() && !set_nonblocking(true)) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    io_request request{};
    request.type = io_request::kind::accept;
    request.handle = native_handle();

    const auto accepted = co_await ctx->async_submit(request, _NEFORCE move(slot));
    if (!accepted) {
        co_return unexpected(accepted.error());
    }

    tcp_socket client(static_cast<native_socket_type>(*accepted));
    client.set_nonblocking(true);
    client.bind_reactor(*ctx);
    co_return client;
}
#endif

NEFORCE_END_NAMESPACE__
