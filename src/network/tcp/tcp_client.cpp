#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    struct session_guard {
        explicit session_guard(void* value) noexcept :
        value_(value) {}
        ~session_guard() { ssl_stream::free_session(value_); }
        session_guard(const session_guard&) = delete;
        session_guard& operator=(const session_guard&) = delete;

    private:
        void* value_;
    };
} // namespace


void tcp_client_base::ensure_dns() const {
    if (!dns_) {
        dns_ = make_unique<dns::dns_resolver>(dns_config_, *dns_ctx_, dns_use_tcp_);
    }
}

bool tcp_client_base::try_connect_to_ip(const string& ip, ports port) {
    const bool is_ipv6_conn = ip.contains(':');

    try {
        auto sock = create_socket();
        if (!sock) {
            return false;
        }

        sock->open(is_ipv6_conn ? ip_family::inet6 : ip_family::inet4);
        sock->set_tcp_nodelay(true);

        if (!sock->set_send_timeout(send_timeout_) || !sock->set_receive_timeout(recv_timeout_)) {
            sock->close();
            return false;
        }

        auto endpoint = ip_address::parse(ip, port);
        if (!endpoint) {
            sock->close();
            return false;
        }

        if (!sock->connect(*endpoint, connect_timeout_)) {
            sock->close();
            return false;
        }

        socket_ = move(sock);

        if (!post_connect()) {
            socket_.reset();
            return false;
        }

        return true;
    } catch (const exception& e) {
        handle_exception(e);
        return false;
    }
}

bool tcp_client_base::reconnect_if_needed() {
    if (!auto_reconnect_ || connected_host_.empty()) {
        return false;
    }
    if (is_reconnecting_.exchange(true)) {
        return false;
    }

    bool success = false;
    current_reconnect_attempt_ = 0;
    const string host = connected_host_;
    const ports port = connected_port_;

    for (int i = 0; i < reconnect_attempts_; ++i) {
        current_reconnect_attempt_ = i + 1;

        try {
            if (connect(host, port)) {
                success = true;
                break;
            }
        } catch (const exception& e) {
            if (exception_handler_) {
                exception_handler_(e);
            }
        }

        if (i < reconnect_attempts_ - 1) {
            this_thread::sleep_for(reconnect_delay_ * (i + 1));
        }
    }

    is_reconnecting_ = false;
    current_reconnect_attempt_ = 0;
    return success;
}

void tcp_client_base::set_connect_timeout(const milliseconds timeout) {
    if (timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Connect timeout must be positive"));
    }
    connect_timeout_ = timeout;
}

milliseconds tcp_client_base::connect_timeout() const noexcept { return connect_timeout_; }

void tcp_client_base::set_send_timeout(const milliseconds timeout) {
    if (timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Send timeout must be positive"));
    }
    send_timeout_ = timeout;
}

milliseconds tcp_client_base::send_timeout() const noexcept { return send_timeout_; }

void tcp_client_base::set_recv_timeout(const milliseconds timeout) {
    if (timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Receive timeout must be positive"));
    }
    recv_timeout_ = timeout;
}

milliseconds tcp_client_base::recv_timeout() const noexcept { return recv_timeout_; }

void tcp_client_base::set_auto_reconnect(const bool enable, const int max_attempts) {
    if (max_attempts <= 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("Reconnect attempts must be positive"));
    }
    auto_reconnect_ = enable;
    reconnect_attempts_ = max_attempts;
}

bool tcp_client_base::is_auto_reconnect() const noexcept { return auto_reconnect_; }

int tcp_client_base::reconnect_attempts() const noexcept { return reconnect_attempts_; }

int tcp_client_base::current_reconnect_attempt() const noexcept { return current_reconnect_attempt_; }

void tcp_client_base::set_reconnect_delay(const milliseconds delay) {
    if (delay < milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Reconnect delay cannot be negative"));
    }
    reconnect_delay_ = delay;
}

milliseconds tcp_client_base::reconnect_delay() const noexcept { return reconnect_delay_; }

void tcp_client_base::set_prefer_ipv6(bool prefer) noexcept { prefer_ipv6_ = prefer; }

bool tcp_client_base::prefer_ipv6() const noexcept { return prefer_ipv6_; }

void tcp_client_base::set_dns_server(dns::dns_resolver::config cfg) {
    dns_config_ = move(cfg);
    ensure_dns();
    dns_->set_config(dns_config_);
}

void tcp_client_base::set_exception_handler(exception_handler handler) { exception_handler_ = move(handler); }

void tcp_client_base::set_connect_callback(connect_callback callback) { connect_callback_ = move(callback); }

void tcp_client_base::set_disconnect_callback(disconnect_callback callback) { disconnect_callback_ = move(callback); }

bool tcp_client_base::connect(const string& host, ports port) {
    if (host.empty()) {
        handle_exception(value_exception("Host cannot be empty"));
        return false;
    }
    if (!port) {
        handle_exception(value_exception("Port cannot be zero"));
        return false;
    }

    disconnect();

    vector<string> ips;
    const auto addr = ip_address::parse(host, port);

    if (addr.has_value()) {
        if (addr->is_ipv4() || addr->is_ipv6()) {
            ips.push_back(host);
        }
    } else {
        try {
            ensure_dns();
            vector<string> ipv4s, ipv6s;

            const auto saved_timeout = dns_->timeout();
            const auto saved_retries = dns_->max_udp_retries();
            const auto parse_deadline = steady_clock::now() + connect_timeout_;
            const auto budget_for_query = [&parse_deadline]() -> milliseconds {
                const auto left = time_cast<milliseconds>(parse_deadline - steady_clock::now());
                if (left <= milliseconds(0)) {
                    return milliseconds(0);
                }
                return left / 4;
            };

            dns_->set_max_udp_retries(0);
            try {
                dns_->set_timeout(budget_for_query());
                ipv4s = dns_->resolve_a(host.view());
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
            }
            try {
                dns_->set_timeout(budget_for_query());
                ipv6s = dns_->resolve_aaaa(host.view());
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
            }

            dns_->set_timeout(saved_timeout);
            dns_->set_max_udp_retries(saved_retries);

            if (prefer_ipv6_) {
                ips.insert(ips.end(), ipv6s.begin(), ipv6s.end());
                ips.insert(ips.end(), ipv4s.begin(), ipv4s.end());
            } else {
                ips.insert(ips.end(), ipv4s.begin(), ipv4s.end());
                ips.insert(ips.end(), ipv6s.begin(), ipv6s.end());
            }
        } catch (const exception& e) {
            handle_exception(e);
            return false;
        }
    }

    if (ips.empty()) {
        handle_exception(network_exception(("Failed to resolve host: " + host).data()));
        return false;
    }

    // post_connect() (notably the TLS session cache) needs the logical endpoint
    // before the TCP connection is established.
    connected_host_ = host;
    connected_port_ = port;

    for (const auto& ip: ips) {
        if (try_connect_to_ip(ip, port)) {
            if (connect_callback_) {
                connect_callback_(host, ports(port));
            }
            return true;
        }
    }

    handle_exception(network_exception(("Failed to connect to any resolved address for host: " + host).data()));
    return false;
}

void tcp_client_base::close_connection() noexcept {
    if (!socket_) {
        return;
    }

    try {
        if (disconnect_callback_) {
            disconnect_callback_();
        }
        socket_->close();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }

    socket_.reset();
    connected_host_.clear();
    connected_port_ = ports::undef;
}

void tcp_client_base::handle_exception(const exception& e) const {
    if (exception_handler_) {
        exception_handler_(e);
    }
}

tcp_client_base::tcp_client_base(reactor& ctx) :
dns_ctx_(&ctx) {}

tcp_client_base::tcp_client_base(dns::dns_resolver::config cfg, reactor& ctx, bool use_tcp) :
dns_ctx_(&ctx),
dns_config_(move(cfg)),
dns_use_tcp_(use_tcp) {}

tcp_client_base::~tcp_client_base() { close_connection(); }

void tcp_client_base::disconnect() noexcept {
    if (!socket_) {
        return;
    }

    try {
        pre_disconnect();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }

    close_connection();
}

ssize_t tcp_client_base::send(const void* data, size_t length) {
    if (data == nullptr && length > 0) {
        handle_exception(value_exception("Invalid data pointer"));
        return -1;
    }
    if (length == 0) {
        return 0;
    }

    if (!is_connected()) {
        if (!reconnect_if_needed()) {
            return -1;
        }
    }

    try {
        const ssize_t sent = socket_->send(memory_view<const char>(static_cast<const char*>(data), length));
        if (sent < 0 && auto_reconnect_) {
            disconnect();
        }
        return sent;
    } catch (const exception& e) {
        handle_exception(e);
        if (auto_reconnect_) {
            disconnect();
        }
        return -1;
    }
}

bool tcp_client_base::send_all(const void* data, size_t length) {
    if (data == nullptr && length > 0) {
        handle_exception(value_exception("Invalid data pointer"));
        return false;
    }
    if (length == 0) {
        return true;
    }

    size_t total_sent = 0;
    const auto* ptr = static_cast<const char*>(data);
    while (total_sent < length) {
        const ssize_t sent = send(ptr + total_sent, length - total_sent);
        if (sent <= 0) {
            return false;
        }
        total_sent += sent;
    }
    return true;
}

bool tcp_client_base::send_all(string_view data) { return send_all(data.data(), data.size()); }

ssize_t tcp_client_base::receive(void* buffer, size_t length) {
    if (buffer == nullptr && length > 0) {
        handle_exception(value_exception("Invalid buffer pointer"));
        return -1;
    }
    if (length == 0) {
        return 0;
    }

    if (!is_connected()) {
        if (!reconnect_if_needed()) {
            return -1;
        }
    }

    try {
        const ssize_t received = socket_->receive(memory_view<char>(static_cast<char*>(buffer), length));
        if (received < 0 && auto_reconnect_) {
            disconnect();
        }
        return received;
    } catch (const exception& e) {
        handle_exception(e);
        if (auto_reconnect_) {
            disconnect();
        }
        return -1;
    }
}

vector<char> tcp_client_base::receive_all(size_t max_size) {
    if (!is_connected()) {
        if (!reconnect_if_needed()) {
            return {};
        }
    }

    try {
        vector<char> result;
        if (max_size > 0) {
            result.reserve(max_size);
        }

        char buffer[8192];
        while (true) {
            const ssize_t n = socket_->receive(memory_view<char>(buffer));
            if (n < 0) {
                if (auto_reconnect_) {
                    disconnect();
                }
                break;
            }
            if (n == 0) {
                break;
            }

            result.insert(result.end(), buffer, buffer + n);
            if (max_size > 0 && result.size() >= max_size) {
                result.resize(max_size);
                break;
            }
        }
        return result;
    } catch (const exception& e) {
        handle_exception(e);
        if (auto_reconnect_) {
            disconnect();
        }
        return {};
    }
}

bool tcp_client_base::receive_exact(memory_view<char> buffer) {
    if (buffer.empty()) {
        return true;
    }
    if (!is_connected()) {
        if (!reconnect_if_needed()) {
            return false;
        }
    }

    size_t total = 0;
    while (total < buffer.size()) {
        try {
            const ssize_t n = socket_->receive(buffer.view(total));
            if (n <= 0) {
                if (auto_reconnect_) {
                    disconnect();
                }
                return false;
            }
            total += n;
        } catch (const exception& e) {
            handle_exception(e);
            if (auto_reconnect_) {
                disconnect();
            }
            return false;
        }
    }
    return true;
}

optional<string> tcp_client_base::receive_line(size_t max_length) {
    if (!is_connected()) {
        if (!reconnect_if_needed()) {
            return none;
        }
    }

    try {
        string line;
        line.reserve(128);
        char ch = 0;
        while (line.size() < max_length) {
            const ssize_t n = socket_->receive(memory_view<char>(&ch, 1));
            if (n <= 0) {
                if (auto_reconnect_) {
                    disconnect();
                }
                return none;
            }
            if (ch == '\n') {
                break;
            }
            line += ch;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        return line;
    } catch (const exception& e) {
        handle_exception(e);
        if (auto_reconnect_) {
            disconnect();
        }
        return none;
    }
}

bool tcp_client_base::is_connected() const noexcept { return socket_ && socket_->is_open(); }

tcp_socket& tcp_client_base::socket() {
    if (!socket_) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not connected"));
    }
    return *socket_;
}

const tcp_socket& tcp_client_base::socket() const {
    if (!socket_) {
        NEFORCE_THROW_EXCEPTION(value_exception("Socket is not connected"));
    }
    return *socket_;
}

dns::dns_resolver& tcp_client_base::get_dns_resolver() {
    ensure_dns();
    return *dns_;
}

const dns::dns_resolver& tcp_client_base::get_dns_resolver() const {
    ensure_dns();
    return *dns_;
}

bool tcp_client_base::upgrade_to_ssl(ssl_context ctx, const string& hostname, const bool verify_peer) {
    ctx.set_verify_mode(verify_peer ? ssl_verify::peer : ssl_verify::none);
    return upgrade_to_ssl_for_origin(move(ctx), hostname);
}

bool tcp_client_base::upgrade_to_ssl_for_origin(ssl_context ctx, const string& origin_host) {
    if (!socket_ || !socket_->is_open()) {
        return false;
    }
    if (origin_host.empty() || !ctx.is_valid() || socket_->is_ssl()) {
        disconnect();
        return false;
    }

    const auto receive_timeout = socket_->get_receive_timeout();
    const auto send_timeout = socket_->get_send_timeout();

    try {
        auto ssl = make_unique<ssl_socket>(move(*socket_));
        if (receive_timeout.has_value()) {
            ssl->set_receive_timeout(receive_timeout.value());
        }
        if (send_timeout.has_value()) {
            ssl->set_send_timeout(send_timeout.value());
        }
        ssl->set_tcp_nodelay(true);
        ssl->init_client_ssl(ctx, origin_host, nullptr, connect_timeout());
        socket_ = move(ssl);
        return true;
    } catch (const exception&) {
        socket_.reset();
        return false;
    }
}

bool tcp_client_base::is_reconnecting() const noexcept { return is_reconnecting_; }

const string& tcp_client_base::connected_host() const noexcept { return connected_host_; }

ports tcp_client_base::connected_port() const noexcept { return connected_port_; }

unique_ptr<tcp_socket> ssl_client::create_socket() { return make_unique<ssl_socket>(); }

bool ssl_client::post_connect() {
    if (!ssl_ctx_) {
        return true;
    }
    if (!ssl_ctx_->is_valid()) {
        handle_exception(ssl_exception("SSL context is invalid"));
        return false;
    }

    try {
        socket_->set_tcp_nodelay(true);

        const string& hostname = connected_host();
        void* previous_session = nullptr;
        if (session_cache_) {
            if (!verify_peer_ && sni_hostname_.empty()) {
                previous_session = session_cache_->acquire(hostname, connected_port());
            }
        }
        session_guard session_holder(previous_session);

        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
        auto* ssl_sock = static_cast<ssl_socket*>(socket_.get());
        ssl_sock->init_client_ssl(*ssl_ctx_, hostname, previous_session, connect_timeout(), sni_hostname_);

        if (verify_peer_) {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
            if (!static_cast<ssl_socket*>(socket_.get())->get_ssl_stream().verify_peer()) {
                handle_exception(ssl_exception("Peer certificate verification failed"));
                return false;
            }
        }

        ssl_initialized_ = true;
        return true;
    } catch (const exception& e) {
        handle_exception(e);
        return false;
    }
}

unique_ptr<tcp_socket> tcp_client::create_socket() { return make_unique<tcp_socket>(); }

ssl_client::ssl_client(reactor& ioc, ssl_context ctx) :
tcp_client_base(ioc),
ssl_ctx_(move(ctx)) {
    if (ssl_ctx_ && ssl_ctx_->is_valid()) {
        ssl_ctx_->set_verify_mode(verify_peer_ ? ssl_verify::peer : ssl_verify::none);
    }
}

void ssl_client::clear_ssl_context() {
    if (is_connected()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Cannot clear SSL context while connected"));
    }
    ssl_ctx_.reset();
    ssl_initialized_ = false;
}

void ssl_client::set_ssl_context(ssl_context ctx) {
    if (is_connected()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Cannot set SSL context while connected"));
    }
    if (!ctx.is_valid()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Invalid SSL context"));
    }
    ssl_ctx_ = move(ctx);
    ssl_ctx_->set_verify_mode(verify_peer_ ? ssl_verify::peer : ssl_verify::none);
}

void ssl_client::set_verify_peer(bool verify) {
    if (is_connected()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Cannot change verification mode while connected"));
    }
    verify_peer_ = verify;
    if (ssl_ctx_ && ssl_ctx_->is_valid()) {
        ssl_ctx_->set_verify_mode(verify ? ssl_verify::peer : ssl_verify::none);
    }
}

bool ssl_client::get_verify_peer() const noexcept { return verify_peer_; }

void ssl_client::set_sni_hostname(string hostname) {
    if (is_connected()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Cannot set SNI hostname while connected"));
    }
    sni_hostname_ = move(hostname);
}

const string& ssl_client::sni_hostname() const noexcept { return sni_hostname_; }

bool ssl_client::load_ca_file(const path& ca_file) {
    if (!ssl_ctx_) {
        ssl_ctx_ = ssl_context(ssl_method::tls_client);
        ssl_ctx_->set_verify_mode(verify_peer_ ? ssl_verify::peer : ssl_verify::none);
    }
    return ssl_ctx_->load_verify_locations(ca_file, path{});
}

bool ssl_client::load_ca_path(const path& ca_path) {
    if (!ssl_ctx_) {
        ssl_ctx_ = ssl_context(ssl_method::tls_client);
        ssl_ctx_->set_verify_mode(verify_peer_ ? ssl_verify::peer : ssl_verify::none);
    }
    return ssl_ctx_->load_verify_locations(path{}, ca_path);
}

string ssl_client::peer_certificate_info() const {
    if (!is_connected() || !ssl_initialized_) {
        return "";
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    return static_cast<const ssl_socket*>(socket_.get())->peer_certificate_info();
}

string ssl_client::cipher_name() const {
    if (!is_connected() || !ssl_initialized_) {
        return "";
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    return static_cast<const ssl_socket*>(socket_.get())->get_ssl_stream().cipher_name();
}

string ssl_client::protocol_version() const {
    if (!is_connected() || !ssl_initialized_) {
        return "";
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    return static_cast<const ssl_socket*>(socket_.get())->get_ssl_stream().version();
}

bool ssl_client::has_ssl_context() const noexcept { return ssl_ctx_.has_value() && ssl_ctx_->is_valid(); }

bool ssl_client::is_ssl_initialized() const noexcept { return ssl_initialized_; }

void ssl_client::set_session_cache(shared_ptr<ssl_session_cache> cache) { session_cache_ = move(cache); }

ssl_socket& ssl_client::get_ssl_socket() {
    if (!socket_ || !ssl_initialized_) {
        NEFORCE_THROW_EXCEPTION(value_exception("SSL socket is not available"));
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    return *static_cast<ssl_socket*>(socket_.get());
}

const ssl_socket& ssl_client::get_ssl_socket() const {
    if (!socket_ || !ssl_initialized_) {
        NEFORCE_THROW_EXCEPTION(value_exception("SSL socket is not available"));
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    return *static_cast<const ssl_socket*>(socket_.get());
}

#ifdef NEFORCE_STANDARD_20

#    ifdef NEFORCE_COMPILER_CLANG_CL
// clang-cl 19 crashes in the jump-threading pass on this coroutine's resume function.
#        pragma clang optimize off
#    endif

task<result<void>> tcp_client_base::async_connect(ip_address endpoint, cancellation_slot slot) {
    if (!endpoint.is_valid()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    unique_ptr<tcp_socket> sock;
    try {
        sock = create_socket();
        sock->open(endpoint.address_family());
        if (!sock->set_send_timeout(send_timeout_) || !sock->set_receive_timeout(recv_timeout_)) {
            co_return unexpected(make_error_code(errc::invalid_argument));
        }
    } catch (const system_exception& e) {
        co_return unexpected(e.code());
    } catch (const exception&) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    const auto connected = co_await sock->async_connect(endpoint, slot);
    if (!connected) {
        co_return unexpected(connected.error());
    }

    const auto prepared = co_await async_post_connect(sock.get());
    if (!prepared) {
        co_return unexpected(prepared.error());
    }

    socket_ = move(sock);
    connected_host_.clear();
    connected_port_ = endpoint.port();
    co_return result<void>{};
}

#    ifdef NEFORCE_COMPILER_CLANG_CL
#        pragma clang optimize on
#    endif

task<result<size_t>> tcp_client_base::async_read_some(memory_view<char> buffer, cancellation_slot slot) {
    if (!socket_) {
        co_return unexpected(make_error_code(errc::not_connected));
    }
    co_return co_await socket_->async_read_some(buffer, move(slot));
}

task<result<size_t>> tcp_client_base::async_write_some(memory_view<const char> buffer, cancellation_slot slot) {
    if (!socket_) {
        co_return unexpected(make_error_code(errc::not_connected));
    }
    co_return co_await socket_->async_write_some(buffer, move(slot));
}
#endif

void ssl_client::pre_disconnect() {
    cache_session();
    ssl_initialized_ = false;
}

void ssl_client::cache_session() {
    if (!session_cache_ || !socket_ || !ssl_initialized_ || verify_peer_ || !sni_hostname_.empty()) {
        return;
    }
    auto* ssl_sock = dynamic_cast<ssl_socket*>(socket_.get());
    if (ssl_sock == nullptr || !ssl_sock->is_ssl()) {
        return;
    }
    if (!ssl_sock->get_ssl_stream().session_resumable()) {
        return;
    }
    const string& hostname = sni_hostname_.empty() ? connected_host() : sni_hostname_;
    if (void* session = ssl_sock->get_ssl_stream().export_session()) {
        session_cache_->store(hostname, connected_port(), session);
    }
}

#ifdef NEFORCE_STANDARD_20
task<result<void>> ssl_client::async_post_connect(tcp_socket* sock) {
    if (!ssl_ctx_) {
        co_return result<void>{};
    }

    ssl_ctx_->set_verify_mode(verify_peer_ ? ssl_verify::peer : ssl_verify::none);

    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto* ssl_sock = static_cast<ssl_socket*>(sock);
    try {
        const auto endpoint = sock->remote_endpoint();
        if (!endpoint) {
            co_return unexpected(make_error_code(errc::not_connected));
        }
        ssl_sock->init_client_ssl(*ssl_ctx_, endpoint->to_ip_string(), nullptr, connect_timeout(), sni_hostname_);
    } catch (const system_exception& e) {
        co_return unexpected(e.code());
    } catch (const exception&) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    if (verify_peer_ && !ssl_sock->get_ssl_stream().verify_peer()) {
        co_return unexpected(make_error_code(errc::permission_denied));
    }
    ssl_initialized_ = true;
    co_return result<void>{};
}
#endif

NEFORCE_END_NAMESPACE__
