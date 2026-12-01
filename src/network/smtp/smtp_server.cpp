#include <NeForce/network/smtp/smtp_server.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
NEFORCE_BEGIN_NAMESPACE__

smtp_server::smtp_server(const ports port, reactor& ctx, const size_t worker_count) :
tcp_server_base(port, ctx, worker_count) {
    set_client_handler([this](unique_ptr<tcp_socket> client) { handle_client(move(client)); });
}

bool smtp_server::set_config(config cfg) {
    if (is_running()) {
        return false;
    }
    config_ = move(cfg);
    return true;
}

bool smtp_server::set_tls_context(ssl_context ctx) {
    if (is_running()) {
        return false;
    }
    tls_ctx_ = move(ctx);
    return true;
}

bool smtp_server::set_implicit_tls(bool enable) noexcept {
    if (is_running()) {
        return false;
    }
    implicit_tls_ = enable;
    return true;
}

void smtp_server::set_authenticator(smtp_session::authenticator_handler auth) noexcept { authenticator_ = move(auth); }

void smtp_server::set_message_handler(smtp_session::message_handler handler) noexcept {
    message_handler_ = move(handler);
}

void smtp_server::set_message_filter(smtp_session::message_filter filter) noexcept { message_filter_ = move(filter); }

bool smtp_server::start(const int backlog) noexcept {
    if (implicit_tls_ && !tls_ctx_.is_valid()) {
        return false;
    }
    if (config_.session.require_client_certificate && tls_ctx_.is_valid()) {
        tls_ctx_.set_verify_mode(ssl_verify::peer | ssl_verify::fail_if_no_peer_cert);
    }
    return tcp_server_base::start(backlog);
}

size_t smtp_server::active_sessions() const noexcept { return active_sessions_.load(); }

void smtp_server::create_acceptor(const ip_address& endpoint, const int backlog) {
    auto acceptor = make_unique<tcp_acceptor>();
    acceptor->open(endpoint, backlog);
    acceptor_ = move(acceptor);
}

optional<unique_ptr<tcp_socket>> smtp_server::accept_one() {
    auto client = acceptor_->accept_nonblock();
    if (!client) {
        return none;
    }
    return optional<unique_ptr<tcp_socket>>{make_unique<tcp_socket>(move(*client))};
}

bool smtp_server::prepare_client(tcp_socket& /* client */) { return true; }

void smtp_server::handle_client(unique_ptr<tcp_socket> client) {
    const size_t current = active_sessions_.fetch_add(1);
    if (current >= config_.max_sessions) {
        active_sessions_.fetch_sub(1);
        try {
            constexpr string_view busy = "421 4.3.2 Too many connections, try again later\r\n";
            client->send_all(memory_view<const char>(busy.data(), busy.size()));
        } catch (...) {
            // NOLINTNEXTLINE(bugprone-empty-catch)
        }
        client->close();
        return;
    }

    try {
        smtp_session session(move(*client), config_.session, &ctx_);
        if (tls_ctx_.is_valid()) {
            session.set_tls_context(&tls_ctx_);
        }
        if (authenticator_) {
            session.set_authenticator_handler(authenticator_);
        }
        if (message_handler_) {
            session.set_message_handler(message_handler_);
        }
        if (message_filter_) {
            session.set_message_filter(message_filter_);
        }
        if (implicit_tls_) {
            session.start_implicit_tls();
        }
        session.run();
    } catch (const exception& e) {
        if (exception_handler_) {
            exception_handler_(e);
        }
    }
    active_sessions_.fetch_sub(1);
}

NEFORCE_END_NAMESPACE__
