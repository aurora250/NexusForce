#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/ftp/ftp_server.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

ftp_server::ftp_server() = default;

ftp_server::ftp_server(ftp_server&&) noexcept = default;

ftp_server& ftp_server::operator=(ftp_server&&) noexcept = default;

ftp_server::~ftp_server() = default;

void ftp_server::set_session_config(ftp_session::config cfg) { session_config_ = move(cfg); }

void ftp_server::set_authenticator(ftp_session::authenticator_handler auth) { authenticator_ = move(auth); }

void ftp_server::set_tls_context(const ssl_context& ctx) noexcept { tls_ctx_ = &ctx; }

void ftp_server::set_implicit_tls(bool enable) noexcept { implicit_tls_ = enable; }

void ftp_server::listen(const ip_address& endpoint, const int backlog) { acceptor_.open(endpoint, backlog); }

ftp_session ftp_server::accept() {
    ftp_session session{acceptor_.accept()};
    session.set_config(session_config_);
    session.set_authenticator(authenticator_);
    if (tls_ctx_ != nullptr) {
        session.set_tls_context(*tls_ctx_);
        if (implicit_tls_) {
            session.start_implicit_tls();
        }
    }
    return move(session);
}

optional<ftp_session> ftp_server::accept_nonblock() {
    auto sock = acceptor_.accept_nonblock();
    if (!sock) {
        return {};
    }
    ftp_session session{move(*sock)};
    session.set_config(session_config_);
    session.set_authenticator(authenticator_);
    if (tls_ctx_ != nullptr) {
        session.set_tls_context(*tls_ctx_);
        if (implicit_tls_) {
            session.start_implicit_tls();
        }
    }
    return move(session);
}

#ifdef NEFORCE_STANDARD_20
task<result<ftp_session>> ftp_server::async_accept(cancellation_slot slot) {
    auto sock = co_await acceptor_.async_accept(slot);
    if (!sock) {
        co_return unexpected(sock.error());
    }
    ftp_session session{move(*sock)};
    session.set_config(session_config_);
    session.set_authenticator(authenticator_);
    if (tls_ctx_ != nullptr) {
        session.set_tls_context(*tls_ctx_);
        if (implicit_tls_) {
            const auto handshake = co_await session.async_start_implicit_tls(slot);
            if (!handshake) {
                co_return unexpected(handshake.error());
            }
        }
    }
    co_return move(session);
}
#endif

bool ftp_server::set_nonblocking(bool enable) noexcept { return acceptor_.set_nonblocking(enable); }

bool ftp_server::is_listening() const noexcept { return acceptor_.is_open(); }

optional<ip_address> ftp_server::local_endpoint() const { return acceptor_.local_endpoint(); }

void ftp_server::close() noexcept { acceptor_.close(); }

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
