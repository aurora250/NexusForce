#include <NeForce/network/ssl/ssl_socket.hpp>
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

bool ssl_socket::is_dtls() const noexcept { return ssl_.has_value() && ssl_->is_dtls(); }

void ssl_socket::prepare_server_ssl(const ssl_context& ctx) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not open"));
    }
    if (!ctx.is_valid()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Invalid SSL context"));
    }

    ssl_.emplace(ctx);
    ssl_->set_fd(native_handle());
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
        ssl_->set_peer_identity(hostname);
        if (!ip_address::parse(hostname)) {
            ssl_->set_sni_hostname(hostname);
        }
    }
}

void ssl_socket::init_server_ssl(const ssl_context& ctx) { init_server_ssl(ctx, milliseconds(5000)); }

void ssl_socket::init_server_ssl(const ssl_context& ctx, const milliseconds timeout, const sni_manager* sni,
                                 const atomic<bool>* running) {
    const bool was_nonblocking = is_nonblocking();
    try {
        prepare_server_ssl(ctx);
        ssl_->set_server_sni(sni);
        if (!ssl_->is_dtls() && !set_nonblocking(true)) {
            NEFORCE_THROW_EXCEPTION(ssl_exception("Cannot enable TLS handshake deadline"));
        }
        ssl_->set_io_deadline(steady_clock::now() + timeout, running);
        ssl_->accept();
        ssl_->set_server_sni(nullptr);
        ssl_->set_io_deadline(none);
        if (!set_nonblocking(was_nonblocking)) {
            NEFORCE_THROW_EXCEPTION(ssl_exception("Cannot restore socket mode after TLS handshake"));
        }
    } catch (...) {
        ssl_.reset();
        tcp_socket::close();
        throw;
    }
}

void ssl_socket::init_client_ssl(const ssl_context& ctx, const string& hostname, shared_ptr<tls_session> session) {
    init_client_ssl(ctx, hostname, move(session), milliseconds(5000));
}

void ssl_socket::init_client_ssl(const ssl_context& ctx, const string& hostname, shared_ptr<tls_session> session,
                                 const milliseconds timeout, const string& sni_override) {
    const bool was_nonblocking = is_nonblocking();
    try {
        prepare_client_ssl(ctx, hostname);
        ssl_->set_session(move(session));
        if (!sni_override.empty()) {
            ssl_->set_sni_hostname(sni_override);
        }
        if (!ssl_->is_dtls() && !set_nonblocking(true)) {
            NEFORCE_THROW_EXCEPTION(ssl_exception("Cannot enable TLS handshake deadline"));
        }
        ssl_->set_io_deadline(steady_clock::now() + timeout);
        if (!ssl_->connect()) {
            NEFORCE_THROW_EXCEPTION(ssl_exception("TLS client handshake failed: " + ssl_->last_error()));
        }
        ssl_->set_io_deadline(none);
        if (!set_nonblocking(was_nonblocking)) {
            NEFORCE_THROW_EXCEPTION(ssl_exception("Cannot restore socket mode after TLS handshake"));
        }
    } catch (...) {
        ssl_.reset();
        tcp_socket::close();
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

    const string subject = cert.subject().to_string();
    const string issuer = cert.issuer().to_string();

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

vector<ocsp_response> ssl_socket::peer_ocsp_responses() const {
    if (!ssl_) {
        return vector<ocsp_response>();
    }
    return ssl_->peer_ocsp_responses();
}

byte_vector ssl_socket::export_keying_material(const string_view label, const const_byte_view context,
                                               const size_t length) const {
    if (!ssl_ || !ssl_->is_valid()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL stream not initialized"));
    }
    return ssl_->export_keying_material(label, context, length);
}

void ssl_socket::drain_session_tickets() {
    if (!ssl_ || !ssl_->is_valid()) {
        return;
    }
    ssl_->poll_session_tickets();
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

bool ssl_socket::read_would_block() const noexcept { return false; }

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

result<size_t> ssl_socket::try_read_some(memory_view<char> buffer) {
    if (ssl_ && ssl_->is_valid()) {
        return unexpected(make_error_code(errc::operation_not_supported));
    }
    return tcp_socket::try_read_some(buffer);
}

result<size_t> ssl_socket::try_write_some(memory_view<const char> buffer) {
    if (ssl_ && ssl_->is_valid()) {
        return unexpected(make_error_code(errc::operation_not_supported));
    }
    return tcp_socket::try_write_some(buffer);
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
