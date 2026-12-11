#include <NeForce/network/ssl/ssl_acceptor.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/utility/optional.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <winsock2.h>
#else
#    include <sys/select.h>
#    include <sys/socket.h>
#    include <cerrno>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t max_client_hello_size = 16 * 1024;
    constexpr size_t max_record_size = 18432;
    constexpr uint8_t tls_content_type_handshake = 22;
    constexpr uint8_t tls_handshake_client_hello = 1;
    constexpr uint16_t tls_measurement_extension_server_name = 0x0000;

    bool wait_readable(const native_socket_type fd, const int milliseconds) {
        ::fd_set set;
        FD_ZERO(&set);
        FD_SET(fd, &set);
        ::timeval timeout{};
        timeout.tv_sec = milliseconds / 1000;
        timeout.tv_usec = static_cast<long>((milliseconds % 1000) * 1000);
#ifdef NEFORCE_PLATFORM_WINDOWS
        return ::select(0, &set, nullptr, nullptr, &timeout) > 0;
#else
        return ::select(fd + 1, &set, nullptr, nullptr, &timeout) > 0;
#endif
    }

    int peek_bytes(const native_socket_type fd, void* buffer, const int size) noexcept {
        const auto result = ::recv(fd, static_cast<char*>(buffer), size, MSG_PEEK);
        return static_cast<int>(result);
    }

    bool peek_would_block() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return ::WSAGetLastError() == WSAEWOULDBLOCK;
#else
        return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
    }

    bool parse_client_hello_server_name(const const_byte_view body, string& name) {
        if (body.size() < 2 + 32 + 1) {
            return false;
        }
        size_t offset = 2 + 32;
        const uint8_t session_length = body[offset++];
        if (offset + session_length > body.size()) {
            return false;
        }
        offset += session_length;
        if (offset + 2 > body.size()) {
            return false;
        }
        const auto suites_length = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
        offset += 2;
        if (offset + suites_length > body.size()) {
            return false;
        }
        offset += suites_length;
        if (offset + 1 > body.size()) {
            return false;
        }
        const uint8_t compression_length = body[offset++];
        if (offset + compression_length > body.size()) {
            return false;
        }
        offset += compression_length;
        if (offset + 2 > body.size()) {
            return false;
        }
        const auto extensions_length = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
        offset += 2;
        if (offset + extensions_length != body.size()) {
            return false;
        }
        const size_t end = offset + extensions_length;
        while (offset + 4 <= end) {
            const auto type = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
            const auto length = static_cast<uint16_t>((body[offset + 2] << 8) | body[offset + 3]);
            offset += 4;
            if (offset + length > end) {
                return false;
            }
            if (type == tls_measurement_extension_server_name && length >= 2) {
                const auto extension_end = offset + length;
                const auto list_length = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
                const auto list_begin = offset + 2;
                if (list_begin + list_length <= extension_end && list_length >= 3) {
                    const auto name_type = body[list_begin];
                    const auto name_length = static_cast<uint16_t>((body[list_begin + 1] << 8) | body[list_begin + 2]);
                    if (name_type == 0 && list_begin + 3 + name_length <= extension_end) {
                        name = string(reinterpret_cast<const char*>(body.data() + list_begin + 3), name_length);
                    }
                }
            }
            offset += length;
        }
        return true;
    }

    optional<string> peek_client_hello_server_name(const native_socket_type fd, const bool wait) {
        static constexpr int wait_slices = 50;
        byte_vector buffer(max_client_hello_size, 0);
        for (int attempt = 0; attempt < (wait ? wait_slices : 1); ++attempt) {
            if (!wait_readable(fd, wait ? 100 : 0)) {
                continue;
            }
            const int available = peek_bytes(fd, buffer.data(), static_cast<int>(buffer.size()));
            if (available <= 0) {
                if (available < 0 && peek_would_block()) {
                    continue;
                }
                return none;
            }
            byte_vector handshake;
            size_t offset = 0;
            while (offset + 5 <= static_cast<size_t>(available)) {
                if (buffer[offset] != tls_content_type_handshake) {
                    return none;
                }
                const size_t length = (static_cast<size_t>(buffer[offset + 3]) << 8) | buffer[offset + 4];
                if (length == 0 || length > max_record_size || offset + 5 + length > static_cast<size_t>(available)) {
                    break;
                }
                if (handshake.size() + length <= max_client_hello_size) {
                    handshake.insert(handshake.end(),
                                     buffer.begin() + static_cast<byte_vector::difference_type>(offset + 5),
                                     buffer.begin() + static_cast<byte_vector::difference_type>(offset + 5 + length));
                }
                offset += 5 + length;
                if (handshake.size() >= 4) {
                    const size_t message_length = (static_cast<size_t>(handshake[1]) << 16) |
                                                  (static_cast<size_t>(handshake[2]) << 8) | handshake[3];
                    if (message_length > max_client_hello_size) {
                        return none;
                    }
                    if (handshake.size() >= 4 + message_length) {
                        if (handshake[0] != tls_handshake_client_hello) {
                            return none;
                        }
                        string name;
                        if (!parse_client_hello_server_name(const_byte_view(handshake.data() + 4, message_length),
                                                            name)) {
                            return none;
                        }
                        return name;
                    }
                }
            }
        }
        return none;
    }
} // namespace


ssl_acceptor::ssl_acceptor() = default;

void ssl_acceptor::set_ssl_context(ssl_context ctx) {
    if (!ctx.is_valid()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Invalid SSL context"));
    }
    ctx_ = move(ctx);
}

ssl_context& ssl_acceptor::context() noexcept { return ctx_; }

const ssl_context& ssl_acceptor::context() const noexcept { return ctx_; }

void ssl_acceptor::set_sni_manager(shared_ptr<sni_manager> manager) { sni_manager_ = move(manager); }

void ssl_acceptor::clear_sni_manager() noexcept { sni_manager_.reset(); }

bool ssl_acceptor::has_sni_manager() const noexcept { return sni_manager_ != nullptr; }

const ssl_context& ssl_acceptor::select_ssl_context(const native_socket_type fd) {
    if (!sni_manager_) {
        return ctx_;
    }
    const optional<string> server_name = peek_client_hello_server_name(fd, true);
    if (!server_name) {
        return ctx_;
    }
    const ssl_context* selected = sni_manager_->select_context(*server_name);
    if (selected == nullptr || !selected->is_valid()) {
        return ctx_;
    }
    return *selected;
}

ssl_socket ssl_acceptor::accept_ssl() {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Acceptor socket is not open"));
    }
    if (!ctx_.is_valid() && !sni_manager_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is invalid"));
    }

    tcp_socket client = tcp_acceptor::accept();
    if (!client.is_open()) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to accept client connection"));
    }
    const ssl_context& context = select_ssl_context(client.native_handle());
    ssl_socket ssl_client(client.release());

    try {
        ssl_client.init_server_ssl(context);
    } catch (...) {
        ssl_client.close();
        throw;
    }

    return ssl_client;
}

optional<ssl_socket> ssl_acceptor::accept_ssl_nonblock() {
    if (!is_open()) {
        return none;
    }
    if (!ctx_.is_valid() && !sni_manager_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is invalid"));
    }

    auto client = tcp_acceptor::accept_nonblock();
    if (!client) {
        return none;
    }

    const ssl_context& context = select_ssl_context(client->native_handle());
    ssl_socket ssl_client(client->release());

    try {
        ssl_client.init_server_ssl(context);
    } catch (...) {
        ssl_client.close();
        throw;
    }

    return ssl_client;
}

#ifdef NEFORCE_STANDARD_20
task<result<ssl_socket>> ssl_acceptor::async_accept(cancellation_slot slot) {
    if (!ctx_.is_valid() && !sni_manager_) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    auto accepted = co_await tcp_acceptor::async_accept(slot);
    if (!accepted) {
        co_return unexpected(accepted.error());
    }

    ssl_socket client(move(*accepted));
    client.set_nonblocking(true);
    const ssl_context* context = &ctx_;
    if (sni_manager_) {
        const optional<string> server_name = peek_client_hello_server_name(client.native_handle(), false);
        if (server_name) {
            const ssl_context* selected = sni_manager_->select_context(*server_name);
            if (selected != nullptr && selected->is_valid()) {
                context = selected;
            }
        }
    }
    try {
        client.prepare_server_ssl(*context);
    } catch (const system_exception& e) {
        co_return unexpected(e.code());
    } catch (const exception&) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    const auto handshake = co_await client.async_handshake(move(slot));
    if (!handshake) {
        co_return unexpected(handshake.error());
    }
    co_return client;
}
#endif

NEFORCE_END_NAMESPACE__
