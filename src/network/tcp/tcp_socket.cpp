#include <NeForce/network/tcp/tcp_socket.hpp>
#include "core/async/execution/reactor_wait.hpp"
#ifdef NEFORCE_PLATFORM_POSIX
#    include <cerrno>
#    include <fcntl.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    bool wait_for_write(native_socket_type fd, const milliseconds timeout) {
        ::fd_set write_fds;
        FD_ZERO(&write_fds);
        FD_SET(fd, &write_fds);

        ::timeval tv{};
        tv.tv_sec = static_cast<long>(timeout.count() / 1000);
        tv.tv_usec = static_cast<long>((timeout.count() % 1000) * 1000);

#ifdef NEFORCE_PLATFORM_WINDOWS
        return ::select(0, nullptr, &write_fds, nullptr, &tv) > 0;
#else
        return ::select(fd + 1, nullptr, &write_fds, nullptr, &tv) > 0;
#endif
    }
} // namespace


void tcp_socket::open(const ip_family f) { open_ip(f, type::stream, protocol::tcp); }

bool tcp_socket::connect(const ip_address& endpoint, const milliseconds timeout, bool was_blocking) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }

    if (!endpoint.is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid endpoint"));
    }

#ifndef NEFORCE_PLATFORM_WINDOWS
    if (fd_ >= FD_SETSIZE) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Socket fd exceeds FD_SETSIZE"));
    }
#endif

#ifdef NEFORCE_PLATFORM_WINDOWS
    if (is_nonblocking()) {
        was_blocking = false;
    }
    unsigned long mode = 1;
    ::ioctlsocket(fd_, FIONBIO, &mode);
#else
    const int flags = ::fcntl(fd_, F_GETFL, 0);
    if (flags == -1) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to get socket flags"));
    }

    if ((flags & O_NONBLOCK) != 0) {
        was_blocking = false;
    } else {
        if (::fcntl(fd_, F_SETFL, flags | O_NONBLOCK) == -1) {
            NEFORCE_THROW_EXCEPTION(socket_exception("Failed to set non-blocking mode"));
        }
    }
#endif

    int result = ::connect(fd_, endpoint.data(), endpoint.size());
    if (result == 0) {
        if (was_blocking) {
            ignore = set_nonblocking(false);
        }
        return true;
    }

    int error = network_exception::last_error().value();
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (error != WSAEWOULDBLOCK) {
        if (was_blocking) {
            ignore = set_nonblocking(false);
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Connection failed with unexpected error"));
    }
#else
    if (error != EINPROGRESS) {
        if (was_blocking) {
            ignore = set_nonblocking(false);
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Connection failed with unexpected error"));
    }
#endif

    ::fd_set write_fds;
    ::fd_set except_fds;
    FD_ZERO(&write_fds);
    FD_ZERO(&except_fds);
    FD_SET(fd_, &write_fds);
#ifdef NEFORCE_PLATFORM_WINDOWS
    FD_SET(fd_, &except_fds);
#endif

    ::timeval tv{};
    tv.tv_sec = static_cast<long>(timeout.count() / 1000);
    tv.tv_usec = static_cast<long>((timeout.count() % 1000) * 1000);

#ifdef NEFORCE_PLATFORM_WINDOWS
    result = ::select(0, nullptr, &write_fds, &except_fds, &tv);
#else
    result = ::select(fd_ + 1, nullptr, &write_fds, nullptr, &tv);
#endif

    if (result < 0) {
        if (was_blocking) {
            ignore = set_nonblocking(false);
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Select operation failed during connection"));
    }

    if (result == 0) {
        if (was_blocking) {
            ignore = set_nonblocking(false);
        }
        return false;
    }

    int optval = 0;
    ::socklen_t optlen = sizeof(optval);
    if (!get_option(socket_level::socket, SO_ERROR, &optval, &optlen) || optval != 0) {
        if (was_blocking) {
            ignore = set_nonblocking(false);
        }
        const auto code = error_code{optval != 0 ? optval : network_exception::last_error().value(), system_category()};
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to get socket options or socket error occurred", code));
    }

    if (was_blocking) {
        ignore = set_nonblocking(false);
    }
    return true;
}

void tcp_socket::reset_close() noexcept {
    ::linger option{1, 0};
    ::setsockopt(fd_, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&option), sizeof(option));
    close();
}

ssize_t tcp_socket::send(const memory_view<const char> data, const int flags) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }
    if (data.empty()) {
        return 0;
    }

#ifdef NEFORCE_PLATFORM_LINUX
    const int send_flags = flags | MSG_NOSIGNAL;
#else
    const int send_flags = flags;
#endif

    ssize_t result = 0;
    do {
        result = ::send(fd_, data.data(), static_cast<int>(data.size()), send_flags);
#ifdef NEFORCE_PLATFORM_WINDOWS
    } while (false);
#else
    } while (result < 0 && errno == EINTR);
#endif
    if (result < 0) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to send data"));
    }
    return result;
}

ssize_t tcp_socket::send(const memory_view<const char> data, const milliseconds timeout, const int flags) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }
    if (data.empty()) {
        return 0;
    }

    if (timeout.count() > 0) {
        if (!wait_for_write(fd_, timeout)) {
            NEFORCE_THROW_EXCEPTION(socket_exception("Send timeout"));
        }
    }

#ifdef NEFORCE_PLATFORM_LINUX
    const int send_flags = flags | MSG_NOSIGNAL;
#else
    const int send_flags = flags;
#endif

    ssize_t result = 0;
    do {
        result = ::send(fd_, data.data(), static_cast<int>(data.size()), send_flags);
#ifdef NEFORCE_PLATFORM_WINDOWS
    } while (false);
#else
    } while (result < 0 && errno == EINTR);
#endif
    if (result < 0) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to send data"));
    }
    return result;
}

ssize_t tcp_socket::receive(memory_view<char> buffer, const int flags) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }
    if (buffer.empty()) {
        return 0;
    }
    return receive_tcp(buffer, flags).value_or(0);
}

optional<ssize_t> tcp_socket::receive_with_status(memory_view<char> buffer, const int flags) {
    if (!is_open() || is_ssl() || buffer.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Receive status requires an open plain TCP socket and a buffer"));
    }
    return receive_tcp(buffer, flags);
}

optional<ssize_t> tcp_socket::receive_tcp(memory_view<char> buffer, const int flags) {
    ssize_t result = 0;
    do {
        result = ::recv(fd_, buffer.data(), static_cast<int>(buffer.size()), flags);
#ifdef NEFORCE_PLATFORM_WINDOWS
    } while (false);
#else
    } while (result < 0 && errno == EINTR);
#endif
    if (result < 0) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        const int err = ::WSAGetLastError();
        if (socket_exception::is_would_block(err)) {
            return none;
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to receive data", error_code(err, system_category())));
#else
        if (errno == EAGAIN || socket_exception::is_would_block(errno)) {
            return none;
        }
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to receive data"));
#endif
    }
    return result;
}

void tcp_socket::send_all(memory_view<const char> data) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }

    size_t total_sent = 0;
    while (total_sent < data.size()) {
        const ssize_t sent = send(data.view(total_sent));
        if (sent <= 0) {
            NEFORCE_THROW_EXCEPTION(socket_exception("Failed to send all data - connection may be closed"));
        }
        total_sent += sent;
    }
}

vector<char> tcp_socket::receive_all(const size_t expected_size) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }

    vector<char> buffer(expected_size);
    size_t total_received = 0;

    while (total_received < expected_size) {
        const ssize_t received =
                receive(memory_view<char>(buffer.data() + total_received, expected_size - total_received));

        if (received == 0) {
            break;
        }
        if (received < 0) {
            NEFORCE_THROW_EXCEPTION(socket_exception("Failed to receive all data"));
        }
        total_received += received;
    }

    buffer.resize(total_received);
    return buffer;
}

#ifdef NEFORCE_STANDARD_20

task<result<void>> tcp_socket::async_connect(ip_address endpoint, cancellation_slot slot) {
    if (!is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (!endpoint.is_valid()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    reactor* ctx = get_reactor();
    if (ctx == nullptr) {
        ctx = co_await inner::current_reactor{};
    }
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    if (!ensure_nonblocking()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    io_request request{};
    request.type = io_request::kind::connect;
    request.handle = native_handle();
    request.address = endpoint.data();
    request.address_length = static_cast<int32_t>(endpoint.size());

    const auto connected = co_await ctx->async_submit(request, move(slot));
    if (!connected) {
        co_return unexpected(connected.error());
    }
    co_return result<void>{};
}

task<result<size_t>> tcp_socket::async_read_some(memory_view<char> buffer, cancellation_slot slot) {
    if (!is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (buffer.empty()) {
        co_return 0;
    }

    reactor* ctx = get_reactor();
    if (ctx == nullptr) {
        ctx = co_await inner::current_reactor{};
    }
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    if (!ensure_nonblocking()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    if (ctx->kind() == reactor::backend::completion) {
        io_request request{};
        request.type = io_request::kind::read;
        request.handle = native_handle();
        request.data = buffer.data();
        request.size = buffer.size();
        co_return co_await ctx->async_submit(request, move(slot));
    }

    bool waited = false;
    while (true) {
        if (waited) {
            const auto ready = co_await inner::reactor_wait_awaiter{ctx, native_handle(), io_event::readable, slot};
            if (!ready) {
                co_return unexpected(ready.error());
            }
        }

        const ssize_t received = ::recv(fd_, buffer.data(), static_cast<int>(buffer.size()), 0);
        if (received >= 0) {
            co_return static_cast<size_t>(received);
        }

        const int error = network_exception::last_error().value();
        if (!socket_exception::is_would_block(error)) {
            co_return unexpected(error_code(error, error_category::system()));
        }
        waited = true;
    }
}

task<result<size_t>> tcp_socket::async_write_some(memory_view<const char> buffer, cancellation_slot slot) {
    if (!is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (buffer.empty()) {
        co_return 0;
    }

    reactor* ctx = get_reactor();
    if (ctx == nullptr) {
        ctx = co_await inner::current_reactor{};
    }
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    if (!ensure_nonblocking()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    if (ctx->kind() == reactor::backend::completion) {
        io_request request{};
        request.type = io_request::kind::write;
        request.handle = native_handle();
        request.data = const_cast<char*>(buffer.data());
        request.size = buffer.size();
        co_return co_await ctx->async_submit(request, move(slot));
    }

    bool waited = false;
    while (true) {
        if (waited) {
            const auto ready = co_await inner::reactor_wait_awaiter{ctx, native_handle(), io_event::writable, slot};
            if (!ready) {
                co_return unexpected(ready.error());
            }
        }

#    ifdef NEFORCE_PLATFORM_WINDOWS
        const int sent = ::send(static_cast<SOCKET>(fd_), buffer.data(), static_cast<int>(buffer.size()), 0);
#    else
        const ssize_t sent = ::send(fd_, buffer.data(), buffer.size(),
#        ifdef NEFORCE_PLATFORM_LINUX
                                    MSG_NOSIGNAL
#        else
                                    0
#        endif
        );
#    endif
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

result<size_t> tcp_socket::try_read_some(memory_view<char> buffer) {
    if (!is_open()) {
        return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (buffer.empty()) {
        return 0;
    }
    if (!ensure_nonblocking()) {
        return unexpected(make_error_code(errc::invalid_argument));
    }

    const ssize_t received = ::recv(fd_, buffer.data(), static_cast<int>(buffer.size()), 0);
    if (received >= 0) {
        return static_cast<size_t>(received);
    }

    const int error = network_exception::last_error().value();
    if (socket_exception::is_would_block(error)) {
        return unexpected(make_error_code(errc::operation_would_block));
    }
    return unexpected(error_code(error, error_category::system()));
}

result<size_t> tcp_socket::try_write_some(memory_view<const char> buffer) {
    if (!is_open()) {
        return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (buffer.empty()) {
        return 0;
    }
    if (!ensure_nonblocking()) {
        return unexpected(make_error_code(errc::invalid_argument));
    }

#    ifdef NEFORCE_PLATFORM_WINDOWS
    const int sent = ::send(static_cast<SOCKET>(fd_), buffer.data(), static_cast<int>(buffer.size()), 0);
#    else
    const ssize_t sent = ::send(fd_, buffer.data(), buffer.size(),
#        ifdef NEFORCE_PLATFORM_LINUX
                                MSG_NOSIGNAL
#        else
                                0
#        endif
    );
#    endif
    if (sent >= 0) {
        return static_cast<size_t>(sent);
    }

    const int error = network_exception::last_error().value();
    if (socket_exception::is_would_block(error)) {
        return unexpected(make_error_code(errc::operation_would_block));
    }
    return unexpected(error_code(error, error_category::system()));
}

task<result<size_t>> tcp_socket::read_into(registered_buffer& buffer, cancellation_slot slot) {
    if (!is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }

    reactor* ctx = get_reactor();
    if (ctx == nullptr) {
        ctx = co_await inner::current_reactor{};
    }
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    if (buffer.owner() != ctx) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    if (ctx->kind() != reactor::backend::completion || !ctx->has_registered_buffers()) {
        co_return co_await async_read_some(buffer.bytes(), move(slot));
    }
    if (!ensure_nonblocking()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    io_request request{};
    request.type = io_request::kind::read;
    request.handle = native_handle();
    request.data = buffer.bytes().data();
    request.size = buffer.bytes().size();
    request.buffer_index = buffer.index();
    request.fixed_buffer = true;
    co_return co_await ctx->async_submit(request, move(slot));
}

io_model tcp_socket::model() const noexcept {
    const reactor* ctx = get_reactor();
    if (ctx != nullptr && ctx->kind() == reactor::backend::completion) {
        return io_model::completion;
    }
    return io_model::readiness;
}

#endif

NEFORCE_END_NAMESPACE__
