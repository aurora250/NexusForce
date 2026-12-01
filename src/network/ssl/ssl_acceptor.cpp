#include <NeForce/network/ssl/ssl_acceptor.hpp>
NEFORCE_BEGIN_NAMESPACE__

ssl_acceptor::ssl_acceptor() = default;

void ssl_acceptor::set_ssl_context(ssl_context ctx) {
    if (!ctx.is_valid()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Invalid SSL context"));
    }
    ctx_ = move(ctx);
}

ssl_context& ssl_acceptor::context() noexcept { return ctx_; }

const ssl_context& ssl_acceptor::context() const noexcept { return ctx_; }

ssl_socket ssl_acceptor::accept_ssl() {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Acceptor socket is not open"));
    }
    if (!ctx_.is_valid()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is invalid"));
    }

    tcp_socket client = tcp_acceptor::accept();
    if (!client.is_open()) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to accept client connection"));
    }
    ssl_socket ssl_client(client.release());

    try {
        ssl_client.init_server_ssl(ctx_);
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
    if (!ctx_.is_valid()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is invalid"));
    }

    auto client = tcp_acceptor::accept_nonblock();
    if (!client) {
        return none;
    }

    ssl_socket ssl_client(client->release());

    try {
        ssl_client.init_server_ssl(ctx_);
    } catch (...) {
        ssl_client.close();
        throw;
    }

    return ssl_client;
}

#ifdef NEFORCE_STANDARD_20
task<result<ssl_socket>> ssl_acceptor::async_accept(cancellation_slot slot) {
    if (!ctx_.is_valid()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    auto accepted = co_await tcp_acceptor::async_accept(slot);
    if (!accepted) {
        co_return unexpected(accepted.error());
    }

    ssl_socket client(move(*accepted));
    client.set_nonblocking(true);
    try {
        client.prepare_server_ssl(ctx_);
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
