#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/socket_base.hpp>
#include "dtls13_connection.hpp"
#include "dtls_connection.hpp"
#include "dtls_interface.hpp"
#include "ssl_internal.hpp"
#include "tls_connection.hpp"
NEFORCE_BEGIN_NAMESPACE__

ssl_stream::ssl_stream() = default;

ssl_stream::ssl_stream(ssl_stream&& other) noexcept = default;

ssl_stream& ssl_stream::operator=(ssl_stream&& other) noexcept = default;

ssl_stream::~ssl_stream() { close(); }

ssl_stream::ssl_stream(const ssl_context& ctx) { reset(ctx); }

void ssl_stream::reset(const ssl_context& ctx) {
    if (!ctx.config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    config_ = ctx.config_;
    is_dtls_ = ctx.method_ == ssl_method::dtls_server || ctx.method_ == ssl_method::dtls_client;
    is_dtls13_ = is_dtls_ && config_ && config_->max_version == tls_version::tls_1_3;
    is_server_ = ctx.method_ == ssl_method::tls_server || ctx.method_ == ssl_method::dtls_server;
    if (is_dtls_) {
        connection_.reset();
        if (is_dtls13_) {
            dtls_.reset(new ssl_context::dtls13_connection(config_, -1));
        } else {
            dtls_.reset(new ssl_context::dtls_connection(config_, -1));
        }
    } else {
        dtls_.reset();
        if (connection_) {
            connection_->reset(config_, -1);
        } else {
            connection_.reset(new ssl_context::tls_connection(config_, -1));
        }
    }
    last_error_.clear();
}

void ssl_stream::set_fd(const native_socket_type fd) {
    if (fd == invalid_socket) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid socket descriptor"));
    }
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    if (is_dtls_) {
        connection_.reset();
        if (is_dtls13_) {
            dtls_.reset(new ssl_context::dtls13_connection(config_, static_cast<int>(fd)));
        } else {
            dtls_.reset(new ssl_context::dtls_connection(config_, static_cast<int>(fd)));
        }
    } else {
        dtls_.reset();
        if (connection_) {
            connection_->reset(config_, static_cast<int>(fd));
        } else {
            connection_.reset(new ssl_context::tls_connection(config_, static_cast<int>(fd)));
        }
    }
    last_error_.clear();
}

void ssl_stream::accept() {
    if (dtls_) {
        dtls_->accept();
        last_error_ = dtls_->last_error();
        if (!dtls_->is_established()) {
            NEFORCE_THROW_EXCEPTION(ssl_exception(last_error_.empty() ? string("DTLS handshake failed") : last_error_));
        }
        return;
    }
    if (!connection_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL stream is not initialized"));
    }
    connection_->accept();
    last_error_ = connection_->last_error();
    if (!connection_->is_established()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception(last_error_.empty() ? string("TLS handshake failed") : last_error_));
    }
}

bool ssl_stream::connect() {
    if (dtls_) {
        const bool result = dtls_->connect();
        last_error_ = dtls_->last_error();
        return result;
    }
    if (!connection_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL stream is not initialized"));
    }
    const bool result = connection_->connect();
    last_error_ = connection_->last_error();
    return result;
}

void ssl_stream::close() noexcept {
    if (dtls_) {
        dtls_->close();
        dtls_.reset();
    }
    if (connection_) {
        connection_->close();
        connection_.reset();
    }
}

void ssl_stream::shutdown() noexcept {
    if (dtls_) {
        dtls_->shutdown();
    } else if (connection_) {
        connection_->shutdown();
    }
}

ssize_t ssl_stream::read(void* buffer, const size_t size) {
    if (size == 0) {
        return 0;
    }
    if (dtls_) {
        const ssize_t result = dtls_->read(buffer, size);
        last_error_ = dtls_->last_error();
        return result;
    }
    if (!connection_) {
        last_error_ = "SSL stream is not initialized";
        return -1;
    }
    const ssize_t result = connection_->read(buffer, size);
    last_error_ = connection_->last_error();
    return result;
}

ssize_t ssl_stream::write(const void* buffer, const size_t size) {
    if (size == 0) {
        return 0;
    }
    if (dtls_) {
        const ssize_t result = dtls_->write(buffer, size);
        last_error_ = dtls_->last_error();
        return result;
    }
    if (!connection_) {
        last_error_ = "SSL stream is not initialized";
        return -1;
    }
    const ssize_t result = connection_->write(buffer, size);
    last_error_ = connection_->last_error();
    return result;
}

vector<char> ssl_stream::read_all(const size_t max_size) {
    if (!dtls_ && !connection_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL stream is not initialized"));
    }
    vector<char> buffer;
    buffer.resize(max_size);
    const ssize_t count = read(buffer.data(), buffer.size());
    if (count <= 0) {
        return {};
    }
    buffer.resize(static_cast<size_t>(count));
    return buffer;
}

bool ssl_stream::write_all(const void* data, const size_t size) {
    size_t offset = 0;
    while (offset < size) {
        const ssize_t written = write(static_cast<const byte_t*>(data) + offset, size - offset);
        if (written <= 0) {
            return false;
        }
        offset += static_cast<size_t>(written);
    }
    return true;
}

int ssl_stream::pending() const {
    if (dtls_) {
        return dtls_->pending();
    }
    return connection_ ? connection_->pending() : 0;
}

void ssl_stream::set_sni_hostname(const string& hostname) {
    if (!dtls_ && !connection_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL stream is not initialized"));
    }
    if (hostname.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SNI hostname is empty"));
    }
    if (!inner::is_valid_sni_hostname(hostname.view())) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid SNI hostname"));
    }
    if (dtls_) {
        dtls_->set_sni_hostname(hostname);
    } else {
        connection_->set_sni_hostname(hostname);
    }
}

void ssl_stream::set_peer_identity(const string& identity) {
    if (dtls_) {
        dtls_->set_peer_identity(identity);
    } else if (connection_) {
        connection_->set_peer_identity(identity);
    }
}

void ssl_stream::set_io_deadline(optional<steady_clock::time_point> deadline) {
    set_io_deadline(move(deadline), nullptr);
}

void ssl_stream::set_io_deadline(optional<steady_clock::time_point> deadline, const atomic<bool>* running) {
    if (connection_) {
        connection_->set_io_deadline(move(deadline), running);
    }
}

void ssl_stream::set_server_sni(const sni_manager* manager) {
    if (connection_) {
        connection_->set_server_sni(manager);
    }
}

x509_cert ssl_stream::peer_certificate() const {
    if (dtls_) {
        return dtls_->peer_certificate();
    }
    return connection_ ? connection_->peer_certificate() : x509_cert();
}

bool ssl_stream::verify_peer() const {
    if (dtls_) {
        return dtls_->verify_peer();
    }
    return connection_ ? connection_->verify_peer() : false;
}

vector<ocsp_response> ssl_stream::peer_ocsp_responses() const {
    if (connection_) {
        return connection_->peer_ocsp_responses();
    }
    return vector<ocsp_response>();
}

string ssl_stream::cipher_name() const {
    if (dtls_) {
        return dtls_->cipher_name();
    }
    return connection_ ? connection_->cipher_name() : string();
}

string ssl_stream::version() const {
    if (dtls_) {
        return dtls_->version_name();
    }
    return connection_ ? connection_->version_name() : string();
}

tls_version ssl_stream::protocol_version() const {
    if (dtls_) {
        return dtls_->protocol_version();
    }
    if (connection_) {
        return connection_->protocol_version();
    }
    return config_ ? config_->max_version : tls_version::tls_1_2;
}

string ssl_stream::alpn_negotiated() const {
    if (dtls_) {
        return dtls_->alpn_negotiated();
    }
    return connection_ ? connection_->alpn_negotiated() : string();
}

byte_vector ssl_stream::export_keying_material(const string_view label, const const_byte_view context,
                                               const size_t length) const {
    if (dtls_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("DTLS keying material export is not supported"));
    }
    if (!connection_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL stream is not initialized"));
    }
    return connection_->export_keying_material(label, context, length);
}

const string& ssl_stream::last_error() const { return last_error_; }

bool ssl_stream::is_valid() const noexcept { return dtls_ != nullptr || connection_ != nullptr; }

bool ssl_stream::is_dtls() const noexcept { return dtls_ != nullptr; }

bool ssl_stream::is_dtls13() const noexcept { return is_dtls13_ && dtls_ != nullptr; }

bool ssl_stream::write_early_data(const void* buffer, const size_t size) {
    if (dtls_ && is_dtls13_) {
        return dtls_->write_early_data(buffer, size);
    }
    return false;
}

bool ssl_stream::early_data_accepted() const noexcept { return is_dtls13_ && dtls_ && dtls_->early_data_accepted(); }

ssl_stream::operator bool() const noexcept { return is_valid(); }

void* ssl_stream::native_handle() const noexcept {
    if (dtls_) {
        return dtls_->native_handle();
    }
    return connection_ ? connection_->native_handle() : nullptr;
}

void* ssl_stream::release() noexcept {
    if (dtls_) {
        return dtls_.release();
    }
    return connection_.release();
}

void ssl_stream::destroy_released(void* handle) noexcept {
    if (handle == nullptr) {
        return;
    }
    if (is_dtls_) {
        delete static_cast<ssl_context::dtls_interface*>(handle);
    } else {
        delete static_cast<ssl_context::tls_connection*>(handle);
    }
}

shared_ptr<tls_session> ssl_stream::session() const {
    if (dtls_) {
        return dtls_->session();
    }
    if (!connection_) {
        return shared_ptr<tls_session>();
    }
    return connection_->session();
}

void ssl_stream::set_session(shared_ptr<tls_session> session) {
    if (dtls_) {
        dtls_->set_session(move(session));
        return;
    }
    if (connection_) {
        connection_->set_session(move(session));
    }
}

void ssl_stream::poll_session_tickets() {
    if (dtls_) {
        dtls_->poll_session_tickets();
        return;
    }
    if (connection_) {
        connection_->poll_session_tickets();
    }
}

bool ssl_stream::session_reused() const noexcept {
    if (dtls_) {
        return dtls_->session_reused();
    }
    return connection_ && connection_->session_reused();
}

bool ssl_stream::session_resumable() const noexcept {
    if (dtls_) {
        return dtls_->session_resumable();
    }
    return connection_ && connection_->session_resumable();
}

#ifdef NEFORCE_STANDARD_20

task<result<void>> ssl_stream::async_handshake(cancellation_slot /*slot*/) {
    if (dtls_) {
        if (is_server_) {
            dtls_->accept();
        } else {
            (void) dtls_->connect();
        }
        last_error_ = dtls_->last_error();
        if (!dtls_->is_established()) {
            co_return unexpected(error_code(static_cast<int>(tls_errc::handshake_failure), tls_category()));
        }
        co_return result<void>{};
    }
    if (!connection_) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    if (is_server_) {
        connection_->accept();
    } else {
        (void) connection_->connect();
    }
    last_error_ = connection_->last_error();
    if (!connection_->is_established()) {
        co_return unexpected(error_code(static_cast<int>(tls_errc::handshake_failure), tls_category()));
    }
    co_return result<void>{};
}

task<result<size_t>> ssl_stream::async_read_some(memory_view<char> buffer, cancellation_slot /*slot*/) {
    if (!dtls_ && !connection_) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    if (buffer.empty()) {
        co_return 0;
    }
    const ssize_t count =
            dtls_ ? dtls_->read(buffer.data(), buffer.size()) : connection_->read(buffer.data(), buffer.size());
    if (count < 0) {
        last_error_ = dtls_ ? dtls_->last_error() : connection_->last_error();
        co_return unexpected(error_code(static_cast<int>(tls_errc::protocol_error), tls_category()));
    }
    co_return static_cast<size_t>(count);
}

task<result<size_t>> ssl_stream::async_write_some(memory_view<const char> buffer, cancellation_slot /*slot*/) {
    if (!dtls_ && !connection_) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    if (buffer.empty()) {
        co_return 0;
    }
    const ssize_t count =
            dtls_ ? dtls_->write(buffer.data(), buffer.size()) : connection_->write(buffer.data(), buffer.size());
    if (count < 0) {
        last_error_ = dtls_ ? dtls_->last_error() : connection_->last_error();
        co_return unexpected(error_code(static_cast<int>(tls_errc::protocol_error), tls_category()));
    }
    co_return static_cast<size_t>(count);
}

#endif

NEFORCE_END_NAMESPACE__
