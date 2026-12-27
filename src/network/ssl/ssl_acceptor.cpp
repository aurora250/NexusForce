#include <NeForce/network/ssl/ssl_acceptor.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/utility/byte_size.hpp>
#include <NeForce/core/utility/optional.hpp>
#include "ssl_internal.hpp"
#include "tls_crypto.hpp"
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <winsock2.h>
#else
#    include <sys/select.h>
#    include <sys/socket.h>
#    include <cerrno>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    using inner::extension_server_name;
    using inner::handshake_client_hello;
    using inner::max_record_size;

    constexpr auto max_client_hello_size = 16_KB;
    constexpr auto tls_content_type_handshake = static_cast<uint8_t>(tls_content_type::handshake);

    bool wait_readable(const native_socket_type fd, const milliseconds ms) {
        ::fd_set set;
        FD_ZERO(&set);
        FD_SET(fd, &set);
        ::timeval timeout{};
        timeout.tv_sec = static_cast<long>(ms.count()) / 1000;
        timeout.tv_usec = static_cast<long>((ms.count() % 1000) * 1000);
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
        byte_reader reader(body);
        const optional<uint16_t> version = reader.read_be16();
        const optional<const_byte_view> random = reader.read_bytes(32);
        const optional<uint8_t> session_length = reader.read_u8();
        if (!version || !random || !session_length) {
            return false;
        }
        const optional<const_byte_view> session = reader.read_bytes(*session_length);
        const optional<uint16_t> suites_length = reader.read_be16();
        if (!session || !suites_length) {
            return false;
        }
        const optional<const_byte_view> suites = reader.read_bytes(*suites_length);
        const optional<uint8_t> compression_length = reader.read_u8();
        if (!suites || !compression_length) {
            return false;
        }
        const optional<const_byte_view> compression = reader.read_bytes(*compression_length);
        const optional<uint16_t> extensions_length = reader.read_be16();
        if (!compression || !extensions_length) {
            return false;
        }
        const optional<const_byte_view> extensions = reader.read_bytes(*extensions_length);
        if (!extensions || !reader.exhausted()) {
            return false;
        }
        const optional<vector<tls_extension>> parsed = tls_parse_extensions(*extensions);
        if (!parsed) {
            return false;
        }
        const_byte_view value{};
        if (!tls_find_extension(*parsed, extension_server_name, value) || value.size() < 2) {
            return true;
        }
        const auto list_length = static_cast<uint16_t>((value[0] << 8) | value[1]);
        if (list_length + 2U > value.size() || list_length < 3) {
            return true;
        }
        const byte_t name_type = value[2];
        const auto name_length = static_cast<uint16_t>((value[3] << 8) | value[4]);
        if (name_type == 0 && 5U + name_length <= value.size()) {
            name = string(reinterpret_cast<const char*>(value.data() + 5), name_length);
        }
        return true;
    }

    optional<string> peek_client_hello_server_name(const native_socket_type fd, const bool wait) {
        static constexpr auto wait_timeout = milliseconds(5000);
        const milliseconds deadline = steady_clock::now_milliseconds() + wait_timeout;

        byte_vector buffer(static_cast<size_t>(max_client_hello_size.bytes()), byte_t{0});
        while (true) {
            if (wait) {
                const milliseconds remaining = deadline - steady_clock::now_milliseconds();
                if (remaining.count() <= 0) {
                    return none;
                }
                const milliseconds slice = remaining.count() > 100 ? 100 : remaining;
                if (!wait_readable(fd, slice)) {
                    continue;
                }
            } else if (!wait_readable(fd, 0)) {
                return none;
            }
            const int available = peek_bytes(fd, buffer.data(), static_cast<int>(buffer.size()));
            if (available <= 0) {
                if (available < 0 && peek_would_block()) {
                    if (!wait) {
                        return none;
                    }
                    this_thread::sleep_for_ms(1);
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
                if (handshake.size() + length <= max_client_hello_size.bytes()) {
                    handshake.insert(handshake.end(),
                                     buffer.begin() + static_cast<byte_vector::difference_type>(offset + 5),
                                     buffer.begin() + static_cast<byte_vector::difference_type>(offset + 5 + length));
                }
                offset += 5 + length;
                if (handshake.size() >= 4) {
                    const size_t message_length = (static_cast<size_t>(handshake[1]) << 16) |
                                                  (static_cast<size_t>(handshake[2]) << 8) | handshake[3];
                    if (message_length > max_client_hello_size.bytes()) {
                        return none;
                    }
                    if (handshake.size() >= 4 + message_length) {
                        if (handshake[0] != handshake_client_hello) {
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
            if (!wait) {
                return none;
            }
            // A partial TLS record already makes the socket readable.
            // Yield briefly so the rest of the ClientHello can arrive instead of spinning on the same bytes.
            this_thread::sleep_for_ms(1);
        }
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
