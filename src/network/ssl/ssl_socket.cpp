#include <NeForce/network/ssl/ssl_socket.hpp>
#include <openssl/ssl.h>
#include <openssl/x509.h>
NEFORCE_BEGIN_NAMESPACE__

ssl_socket::ssl_socket() = default;

ssl_socket::~ssl_socket() = default;

ssl_socket::ssl_socket(ssl_socket&& other) noexcept = default;

ssl_socket& ssl_socket::operator=(ssl_socket&& other) noexcept = default;

ssl_socket::ssl_socket(const native_socket_type fd) :
tcp_socket(fd) {}

ssl_socket::ssl_socket(tcp_socket sock) :
tcp_socket(move(sock)) {}

bool ssl_socket::close() noexcept {
    if (ssl_.has_value()) {
        ssl_->close();
        ssl_.reset();
    }
    return tcp_socket::close();
}

bool ssl_socket::is_ssl() const noexcept { return ssl_.has_value(); }

void ssl_socket::prepare_server_ssl(const ssl_context& ctx) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }
    if (!ctx.is_valid()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Invalid SSL context"));
    }

    ssl_.emplace(ctx);
    ssl_->set_fd(native_handle());
    ::SSL_set_accept_state(static_cast<::SSL*>(ssl_->native_handle()));
}

void ssl_socket::prepare_client_ssl(const ssl_context& ctx, const string& hostname) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }
    if (!ctx.is_valid()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Invalid SSL context"));
    }

    ssl_.emplace(ctx);
    ssl_->set_fd(native_handle());
    if (!hostname.empty()) {
        ssl_->set_sni_hostname(hostname);
    }
    ::SSL_set_connect_state(static_cast<::SSL*>(ssl_->native_handle()));
}

void ssl_socket::init_server_ssl(const ssl_context& ctx) {
    try {
        prepare_server_ssl(ctx);
        ssl_->accept();
    } catch (...) {
        ssl_.reset();
        throw;
    }
}

void ssl_socket::init_client_ssl(const ssl_context& ctx, const string& hostname, void* session) {
    try {
        prepare_client_ssl(ctx, hostname);
        ssl_->import_session(session);
        ssl_->connect();
    } catch (...) {
        ssl_.reset();
        throw;
    }
}

#ifdef NEFORCE_STANDARD_20
task<result<void>> ssl_socket::async_handshake(cancellation_slot slot) {
    if (!ssl_ || !ssl_->is_valid()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    co_return co_await ssl_->async_handshake(move(slot));
}
#endif

string ssl_socket::peer_certificate_info() const {
    if (!ssl_ || !ssl_->is_valid()) {
        return "";
    }

    const auto cert = ssl_->peer_certificate();
    if (!cert.is_valid()) {
        return "";
    }

    string result;

    const string subject = cert.subject_name();
    const string issuer = cert.issuer_name();

    if (!subject.empty()) {
        result = "Subject: " + move(subject) + "\n";
    }
    if (!issuer.empty()) {
        result += "Issuer: " + move(issuer);
    }

    return move(result);
}

string ssl_socket::get_alpn_negotiated() const {
    if (!ssl_ || !ssl_->is_valid()) {
        return "";
    }
    return ssl_->alpn_negotiated();
}

void ssl_socket::drain_session_tickets() {
    if (!ssl_ || !ssl_->is_valid()) {
        return;
    }
    char discard = 0;
    const bool was_nonblocking = is_nonblocking();
    set_nonblocking(true);
    static_cast<void>(ssl_->read(&discard, 1));
    set_nonblocking(was_nonblocking);
}

ssl_stream& ssl_socket::get_ssl_stream() {
    if (!ssl_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL stream not initialized"));
    }
    return *ssl_;
}

const ssl_stream& ssl_socket::get_ssl_stream() const {
    if (!ssl_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL stream not initialized"));
    }
    return *ssl_;
}

ssize_t ssl_socket::send(memory_view<const char> data, const int flags) {
    if (ssl_ && ssl_->is_valid()) {
        if (data.empty()) {
            return 0;
        }
        return ssl_->write(data.data(), data.size());
    }
    return tcp_socket::send(data, flags);
}

bool ssl_socket::read_would_block() const noexcept {
    return ssl_.has_value() && ssl_->last_error() == "SSL_read would block";
}

bool ssl_socket::session_reused() const noexcept { return ssl_.has_value() && ssl_->session_reused(); }

ssize_t ssl_socket::receive(memory_view<char> buffer, const int flags) {
    if (ssl_ && ssl_->is_valid()) {
        if (buffer.empty()) {
            return 0;
        }
        return ssl_->read(buffer.data(), buffer.size());
    }
    return tcp_socket::receive(buffer, flags);
}

#ifdef NEFORCE_STANDARD_20
task<result<size_t>> ssl_socket::async_read_some(memory_view<char> buffer, cancellation_slot slot) {
    if (ssl_ && ssl_->is_valid()) {
        co_return co_await ssl_->async_read_some(buffer, move(slot));
    }
    co_return co_await tcp_socket::async_read_some(buffer, move(slot));
}

task<result<size_t>> ssl_socket::async_write_some(memory_view<const char> buffer, cancellation_slot slot) {
    if (ssl_ && ssl_->is_valid()) {
        co_return co_await ssl_->async_write_some(buffer, move(slot));
    }
    co_return co_await tcp_socket::async_write_some(buffer, move(slot));
}

io_model ssl_socket::model() const noexcept { return io_model::readiness; }

task<result<size_t>> ssl_socket::read_into(registered_buffer& buffer, cancellation_slot slot) {
    if (buffer.owner() != get_reactor()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    co_return co_await async_read_some(buffer.bytes(), move(slot));
}
#endif

NEFORCE_END_NAMESPACE__
