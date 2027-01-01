#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/ftp/ftp_data_channel.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

namespace {
    bool parse_number(const string_view token, uint32_t& value, const uint32_t max_value) {
        if (token.empty()) {
            return false;
        }
        uint32_t parsed = 0;
        for (size_t i = 0; i < token.size(); ++i) {
            const char ch = token[i];
            if (ch < '0' || ch > '9') {
                return false;
            }
            parsed = parsed * 10 + static_cast<uint32_t>(ch - '0');
            if (parsed > max_value) {
                return false;
            }
        }
        value = parsed;
        return true;
    }

    bool parse_pasv_tokens(const string_view inner, uint32_t (&values)[6]) {
        size_t pos = 0;
        for (size_t i = 0; i < 6; ++i) {
            const size_t comma = inner.find(',', pos);
            const string_view token = comma == string_view::npos ? inner.tail(pos) : inner.view(pos, comma - pos);
            if (!parse_number(token, values[i], 255)) {
                return false;
            }
            if (comma == string_view::npos) {
                return i == 5;
            }
            pos = comma + 1;
        }
        return false;
    }

    bool parse_parenthesized(const string_view message, string_view& inner) {
        const size_t left = message.rfind('(');
        const size_t right = message.rfind(')');
        if (left == string_view::npos || right == string_view::npos || right <= left + 1) {
            return false;
        }
        inner = message.view(left + 1, right - left - 1);
        return true;
    }
} // namespace

optional<ports> parse_pasv_port(const string_view message) {
    string_view inner;
    if (!parse_parenthesized(message, inner)) {
        return {};
    }

    uint32_t values[6] = {};
    if (!parse_pasv_tokens(inner, values)) {
        return {};
    }
    const uint32_t port = values[4] * 256 + values[5];
    if (port == 0 || port > 65535) {
        return {};
    }
    return ports{static_cast<uint16_t>(port)};
}

optional<ports> parse_epsv_port(const string_view message) {
    string_view inner;
    if (!parse_parenthesized(message, inner) || inner.size() < 5) {
        return {};
    }

    const char delimiter = inner[0];
    if (delimiter < 33 || delimiter > 126) {
        return {};
    }
    if (inner[1] != delimiter || inner[2] != delimiter || inner.back() != delimiter) {
        return {};
    }

    uint32_t port = 0;
    if (!parse_number(inner.view(3, inner.size() - 4), port, 65535) || port == 0) {
        return {};
    }
    return ports{static_cast<uint16_t>(port)};
}

string format_port_argument(const ip_address& address, const ports port) {
    if (!address.is_valid() || !address.is_ipv4()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("PORT requires a valid IPv4 address"));
    }
    if (port.value() == 0) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("PORT requires a non-zero port"));
    }

    string host = address.to_ip_string();
    for (char& ch: host) {
        if (ch == '.') {
            ch = ',';
        }
    }
    return host + "," + to_string(port.value() >> 8) + "," + to_string(port.value() & 0xFF);
}

string format_eprt_argument(const ip_address& address, const ports port) {
    if (!address.is_valid()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("EPRT requires a valid address"));
    }
    if (port.value() == 0) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("EPRT requires a non-zero port"));
    }

    const int family = address.is_ipv6() ? 2 : 1;
    return "|" + to_string(family) + "|" + address.to_ip_string() + "|" + to_string(port.value()) + "|";
}

bool parse_port_argument(const string_view argument, ip_address& address) {
    uint32_t values[6] = {};
    if (!parse_pasv_tokens(argument, values)) {
        return false;
    }
    const uint32_t port = values[4] * 256 + values[5];
    if (port == 0 || port > 65535) {
        return false;
    }

    const string host =
            to_string(values[0]) + "." + to_string(values[1]) + "." + to_string(values[2]) + "." + to_string(values[3]);
    const auto parsed = ip_address::parse(host, ports{static_cast<uint16_t>(port)});
    if (!parsed) {
        return false;
    }
    address = *parsed;
    return true;
}

bool parse_eprt_argument(const string_view argument, ip_address& address) {
    if (argument.size() < 5) {
        return false;
    }
    const char delimiter = argument[0];
    if (delimiter < 33 || delimiter > 126) {
        return false;
    }

    string_view fields[3];
    size_t pos = 1;
    for (size_t i = 0; i < 3; ++i) {
        const size_t next = argument.find(delimiter, pos);
        if (next == string_view::npos) {
            return false;
        }
        fields[i] = argument.view(pos, next - pos);
        pos = next + 1;
    }
    if (pos != argument.size()) {
        return false;
    }

    if (fields[0].size() != 1 || (fields[0][0] != '1' && fields[0][0] != '2')) {
        return false;
    }
    uint32_t port = 0;
    if (!parse_number(fields[2], port, 65535) || port == 0) {
        return false;
    }

    const auto parsed = ip_address::parse(string{fields[1]}, ports{static_cast<uint16_t>(port)});
    if (!parsed) {
        return false;
    }
    const bool want_v6 = fields[0][0] == '2';
    if (parsed->is_ipv6() != want_v6) {
        return false;
    }
    address = *parsed;
    return true;
}

ftp_data_channel::ftp_data_channel() = default;

ftp_data_channel::ftp_data_channel(tcp_socket&& sock) noexcept :
socket_(move(sock)),
open_(true) {}

ftp_data_channel::ftp_data_channel(ftp_data_channel&& other) noexcept :
socket_(move(other.socket_)),
tls_(move(other.tls_)),
tls_fd_(exchange(other.tls_fd_, invalid_socket)),
tls_active_(other.tls_active_),
open_(other.open_) {
    other.tls_active_ = false;
    other.open_ = false;
}

ftp_data_channel& ftp_data_channel::operator=(ftp_data_channel&& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }
    close();
    socket_ = move(other.socket_);
    tls_ = move(other.tls_);
    tls_fd_ = exchange(other.tls_fd_, invalid_socket);
    tls_active_ = other.tls_active_;
    open_ = other.open_;
    other.tls_active_ = false;
    other.open_ = false;
    return *this;
}

ftp_data_channel::~ftp_data_channel() { close(); }

void ftp_data_channel::start_tls_client(const ssl_context& ctx, const string& sni_hostname,
                                        shared_ptr<tls_session> session) {
    if (!socket_.is_open()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Data channel is not connected"));
    }
    const native_socket_type fd = socket_.release();
    try {
        tls_.reset(ctx);
        tls_.set_fd(fd);
        if (session) {
            tls_.set_session(move(session));
        }
        if (!sni_hostname.empty()) {
            tls_.set_sni_hostname(sni_hostname);
        }
        tls_.connect();
    } catch (...) {
        tls_.close();
        tcp_socket reclaim{fd};
        throw;
    }
    tls_fd_ = fd;
    tls_active_ = true;
    open_ = true;
}

void ftp_data_channel::start_tls_server(const ssl_context& ctx, shared_ptr<tls_session> session) {
    if (!socket_.is_open()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Data channel is not connected"));
    }
    const native_socket_type fd = socket_.release();
    try {
        tls_.reset(ctx);
        tls_.set_fd(fd);
        if (session) {
            tls_.set_session(move(session));
        }
        tls_.accept();
    } catch (...) {
        tls_.close();
        tcp_socket reclaim{fd};
        throw;
    }
    tls_fd_ = fd;
    tls_active_ = true;
    open_ = true;
}

vector<char> ftp_data_channel::read_all(const byte_size max_size) {
    vector<char> result;
    char buffer[8192];
    while (true) {
        const ssize_t received = tls_active_ ? tls_.read(buffer, sizeof(buffer))
                                             : socket_.receive(memory_view<char>(buffer, sizeof(buffer)));
        if (received <= 0) {
            break;
        }
        if (!max_size.is_zero() && result.size() + static_cast<size_t>(received) > max_size.bytes()) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP data exceeds the configured maximum size"));
        }
        result.insert(result.end(), buffer, buffer + received);
    }
    return result;
}

void ftp_data_channel::write_all(const char* data, const size_t len) {
    size_t sent = 0;
    while (sent < len) {
        const ssize_t written = tls_active_ ? tls_.write(data + sent, len - sent)
                                            : socket_.send(memory_view<const char>(data + sent, len - sent));
        if (written <= 0) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP data channel write failed"));
        }
        sent += static_cast<size_t>(written);
    }
}

void ftp_data_channel::close() noexcept {
    if (tls_active_) {
        tls_.shutdown();
        tls_active_ = false;
    }
    if (tls_fd_ != invalid_socket) {
        tcp_socket reclaim{tls_fd_};
        tls_fd_ = invalid_socket;
    }
    if (socket_.is_open()) {
        socket_.close();
    }
    open_ = false;
}

ftp_data_listener::ftp_data_listener() = default;

ftp_data_listener::ftp_data_listener(ftp_data_listener&& other) noexcept = default;

ftp_data_listener& ftp_data_listener::operator=(ftp_data_listener&& other) noexcept = default;

void ftp_data_listener::open(const ip_family family, const ip_address& bind_address) {
    family_ = family;
    const ip_address endpoint = bind_address.is_valid() ? bind_address : ip_address::any(ports{0}, family);
    acceptor_.open(endpoint);
    acceptor_.set_nonblocking(true);
}

ports ftp_data_listener::local_port() const {
    const auto endpoint = acceptor_.local_endpoint();
    return endpoint ? endpoint->port() : ports{};
}

optional<ftp_data_channel> ftp_data_listener::accept(const milliseconds timeout) {
    if (!acceptor_.is_open()) {
        return {};
    }
    const auto deadline = steady_clock::now() + timeout;
    while (true) {
        auto sock = acceptor_.accept_nonblock();
        if (sock) {
            return ftp_data_channel(move(*sock));
        }
        if (steady_clock::now() >= deadline) {
            return {};
        }
        this_thread::sleep_for_ms(10);
    }
}

void ftp_data_listener::close() noexcept { acceptor_.close(); }

bool ftp_data_listener::is_open() const noexcept { return acceptor_.is_open(); }

#ifdef NEFORCE_STANDARD_20
task<result<void>> ftp_data_channel::async_start_tls_client(const ssl_context& ctx, const string& sni_hostname,
                                                            shared_ptr<tls_session> session, cancellation_slot slot) {
    if (!socket_.is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    auto* reactor_ctx = co_await _NEFORCE inner::current_reactor{};
    if (reactor_ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }

    const native_socket_type fd = socket_.release();
    tcp_socket handshake_socket{fd};
    handshake_socket.set_nonblocking(false);
    tls_.reset(ctx);
    tls_.set_fd(fd);
    tls_.bind_reactor(*reactor_ctx);
    if (session) {
        tls_.set_session(move(session));
    }
    if (!sni_hostname.empty()) {
        tls_.set_sni_hostname(sni_hostname);
    }
    const auto handshake = co_await tls_.async_handshake(slot);
    if (!handshake) {
        tls_.close();
        (void) handshake_socket.release();
        tcp_socket reclaim{fd};
        co_return unexpected(handshake.error());
    }
    handshake_socket.set_nonblocking(true);
    (void) handshake_socket.release();
    tls_fd_ = fd;
    tls_active_ = true;
    open_ = true;
    co_return result<void>{};
}

task<result<void>> ftp_data_channel::async_start_tls_server(const ssl_context& ctx, shared_ptr<tls_session> session,
                                                            cancellation_slot slot) {
    if (!socket_.is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    auto* reactor_ctx = co_await _NEFORCE inner::current_reactor{};
    if (reactor_ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }

    const native_socket_type fd = socket_.release();
    tcp_socket handshake_socket{fd};
    handshake_socket.set_nonblocking(false);
    tls_.reset(ctx);
    tls_.set_fd(fd);
    tls_.bind_reactor(*reactor_ctx);
    if (session) {
        tls_.set_session(move(session));
    }
    const auto handshake = co_await tls_.async_handshake(slot);
    if (!handshake) {
        tls_.close();
        (void) handshake_socket.release();
        tcp_socket reclaim{fd};
        co_return unexpected(handshake.error());
    }
    handshake_socket.set_nonblocking(true);
    (void) handshake_socket.release();
    tls_fd_ = fd;
    tls_active_ = true;
    open_ = true;
    co_return result<void>{};
}

task<result<vector<char>>> ftp_data_channel::async_read_all(const size_t max_size, cancellation_slot slot) {
    vector<char> result;
    char buffer[8192];
    while (true) {
        const auto received =
                tls_active_ ? co_await tls_.async_read_some(memory_view<char>(buffer, sizeof(buffer)), slot)
                            : co_await socket_.async_read_some(memory_view<char>(buffer, sizeof(buffer)), slot);
        if (!received) {
            co_return unexpected(received.error());
        }
        if (*received == 0) {
            break;
        }
        if (max_size != 0 && result.size() + *received > max_size) {
            co_return unexpected(make_error_code(errc::message_size));
        }
        result.insert(result.end(), buffer, buffer + *received);
    }
    co_return result;
}

task<result<void>> ftp_data_channel::async_write_all(const string_view data, cancellation_slot slot) {
    size_t sent = 0;
    while (sent < data.size()) {
        const auto written = tls_active_
                                     ? co_await tls_.async_write_some(
                                               memory_view<const char>(data.data() + sent, data.size() - sent), slot)
                                     : co_await socket_.async_write_some(
                                               memory_view<const char>(data.data() + sent, data.size() - sent), slot);
        if (!written) {
            co_return unexpected(written.error());
        }
        if (*written == 0) {
            co_return unexpected(make_error_code(errc::connection_reset));
        }
        sent += *written;
    }
    co_return result<void>{};
}

task<result<ftp_data_channel>> ftp_data_listener::async_accept(cancellation_slot slot) {
    if (!acceptor_.is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (!acceptor_.ensure_nonblocking()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    auto sock = co_await acceptor_.async_accept(slot);
    if (!sock) {
        co_return unexpected(sock.error());
    }
    co_return ftp_data_channel(move(*sock));
}
#endif

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
