#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/ftp/ftp_socket.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

namespace {
    bool contains_crlf(const string_view text) noexcept { return text.contains('\r') || text.contains('\n'); }
} // namespace


ftp_socket::ftp_socket() = default;

ftp_socket::ftp_socket(ftp_socket&& other) noexcept :
tcp_socket(move(other)),
tls_active_(other.tls_active_),
ctrl_ssl_(move(other.ctrl_ssl_)),
ssl_ctx_(other.ssl_ctx_),
data_tls_(other.data_tls_),
buffer_pos_(other.buffer_pos_),
buffer_size_(other.buffer_size_),
max_line_length_(other.max_line_length_) {
    memory_copy(buffer_, other.buffer_, other.buffer_size_);
    other.tls_active_ = false;
    other.ssl_ctx_ = nullptr;
    other.data_tls_ = false;
    other.buffer_pos_ = 0;
    other.buffer_size_ = 0;
}

ftp_socket& ftp_socket::operator=(ftp_socket&& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }

    tcp_socket::operator=(move(other));
    tls_active_ = exchange(other.tls_active_, false);
    ctrl_ssl_ = move(other.ctrl_ssl_);
    ssl_ctx_ = exchange(other.ssl_ctx_, nullptr);
    data_tls_ = exchange(other.data_tls_, false);
    const size_t source_buffer_size = other.buffer_size_;
    buffer_pos_ = exchange(other.buffer_pos_, 0);
    buffer_size_ = exchange(other.buffer_size_, 0);
    memory_copy(buffer_, other.buffer_, source_buffer_size);
    max_line_length_ = exchange(other.max_line_length_, max_line_length);
    return *this;
}

ftp_socket::ftp_socket(native_socket_type fd) noexcept :
tcp_socket(fd) {}

ssize_t ftp_socket::ctrl_send(const char* data, const size_t len) {
    if (tls_active_) {
        return ctrl_ssl_.write(data, len);
    }
    return ::send(fd_, data, static_cast<int>(len), 0);
}

ssize_t ftp_socket::ctrl_recv(char* buf, const size_t len) {
    if (len == 0) {
        return 0;
    }

    if (buffer_pos_ >= buffer_size_) {
        buffer_pos_ = 0;
        ssize_t received = 0;
        if (tls_active_) {
            received = ctrl_ssl_.read(buffer_, sizeof(buffer_));
        } else {
            if (fd_ == invalid_socket) {
                return -1;
            }
            received = ::recv(fd_, buffer_, static_cast<int>(sizeof(buffer_)), 0);
        }

        if (received <= 0) {
            buffer_size_ = 0;
            return received;
        }
        buffer_size_ = static_cast<size_t>(received);
    }

    const size_t available = buffer_size_ - buffer_pos_;
    const size_t to_copy = len < available ? len : available;
    memory_copy(buf, buffer_ + buffer_pos_, to_copy);
    buffer_pos_ += to_copy;
    return static_cast<ssize_t>(to_copy);
}

bool ftp_socket::ctrl_read_line(string& out) {
    out.clear();
    char ch = 0;
    while (true) {
        const ssize_t received = ctrl_recv(&ch, 1);
        if (received <= 0) {
            return false;
        }
        if (ch == '\n') {
            if (!out.empty() && out.back() == '\r') {
                out.pop_back();
            }
            return true;
        }
        if (out.size() >= max_line_length_.bytes()) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP control line exceeds the configured limit"));
        }
        out += ch;
    }
}

ftp_response ftp_socket::read_response(const size_t max_lines) {
    ftp_response_parser parser{max_lines};
    string line;
    while (!parser.complete()) {
        if (!ctrl_read_line(line)) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("Connection closed while reading FTP response"));
        }
        parser.feed_line(line.view());
    }
    return parser.response();
}

void ftp_socket::send_response(const int code, const string& msg) {
    if (!is_valid_reply_code(code)) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Invalid FTP reply code"));
    }
    if (contains_crlf(msg.view())) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("FTP reply text must not contain CR or LF"));
    }

    const string full = to_string(code) + " " + msg + "\r\n";
    size_t sent = 0;
    while (sent < full.size()) {
        const ssize_t n = ctrl_send(full.data() + sent, full.size() - sent);
        if (n <= 0) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP control channel send failed"));
        }
        sent += static_cast<size_t>(n);
    }
}

void ftp_socket::send_response(const ftp_response& resp) { send_response(resp.code, resp.message); }

void ftp_socket::send_multiline_response(const int code, const vector<string>& lines) {
    if (!is_valid_reply_code(code)) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Invalid FTP reply code"));
    }
    if (lines.size() < 2) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Multiline FTP reply requires at least two lines"));
    }

    if (contains_crlf(lines.front().view())) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("FTP reply text must not contain CR or LF"));
    }
    string full = to_string(code) + "-" + lines.front() + "\r\n";
    for (size_t i = 1; i + 1 < lines.size(); ++i) {
        if (contains_crlf(lines[i].view())) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP reply text must not contain CR or LF"));
        }
        full += lines[i] + "\r\n";
    }
    if (contains_crlf(lines.back().view())) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("FTP reply text must not contain CR or LF"));
    }
    full += to_string(code) + " " + lines.back() + "\r\n";

    size_t sent = 0;
    while (sent < full.size()) {
        const ssize_t n = ctrl_send(full.data() + sent, full.size() - sent);
        if (n <= 0) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP control channel send failed"));
        }
        sent += static_cast<size_t>(n);
    }
}

void ftp_socket::clear_buffer() {
    buffer_pos_ = 0;
    buffer_size_ = 0;
}

void ftp_socket::prepare_client_tls(const ssl_context& ctx, const string& sni_hostname) {
    ssl_ctx_ = &ctx;
    ctrl_ssl_.reset(ctx);
    ctrl_ssl_.set_fd(fd_);
    if (!sni_hostname.empty()) {
        ctrl_ssl_.set_sni_hostname(sni_hostname);
    }
}

void ftp_socket::prepare_server_tls(const ssl_context& ctx) {
    ssl_ctx_ = &ctx;
    ctrl_ssl_.reset(ctx);
    ctrl_ssl_.set_fd(fd_);
}

void ftp_socket::connect_tls() {
    ctrl_ssl_.connect();
    tls_active_ = true;
}

void ftp_socket::accept_tls() {
    ctrl_ssl_.accept();
    tls_active_ = true;
}

void ftp_socket::drop_control_tls() noexcept {
    if (ctrl_ssl_.is_valid()) {
        ctrl_ssl_.shutdown();
    }
    tls_active_ = false;
    clear_buffer();
}

void ftp_socket::reset_tls() noexcept {
    if (ctrl_ssl_.is_valid()) {
        ctrl_ssl_.close();
    }
    tls_active_ = false;
    clear_buffer();
    ssl_ctx_ = nullptr;
    data_tls_ = false;
}

shared_ptr<tls_session> ftp_socket::export_tls_session() const noexcept { return ctrl_ssl_.session(); }

ftp_socket::~ftp_socket() = default;

bool ftp_socket::is_tls_active() const noexcept { return tls_active_; }

bool ftp_socket::is_data_protected() const noexcept { return data_tls_; }

ftp_tls_info ftp_socket::get_tls_info() const {
    ftp_tls_info info;
    info.active = tls_active_;
    if (tls_active_) {
        info.cipher_name = ctrl_ssl_.cipher_name();
        info.tls_version = ctrl_ssl_.version();
        info.peer_verified = ctrl_ssl_.verify_peer();
    }
    info.data_channel = data_tls_;
    return info;
}

void ftp_socket::set_max_line_length(byte_size limit) noexcept {
    max_line_length_ = limit.is_zero() ? max_line_length : limit;
}

#ifdef NEFORCE_STANDARD_20
task<result<size_t>> ftp_socket::async_ctrl_send(const memory_view<const char> data, cancellation_slot slot) {
    if (data.empty()) {
        co_return 0;
    }
    if (tls_active_) {
        co_return co_await ctrl_ssl_.async_write_some(data, move(slot));
    }
    co_return co_await tcp_socket::async_write_some(data, move(slot));
}

task<result<size_t>> ftp_socket::async_ctrl_recv(const memory_view<char> data, cancellation_slot slot) {
    if (data.empty()) {
        co_return 0;
    }

    if (buffer_pos_ >= buffer_size_) {
        buffer_pos_ = 0;
        const auto received =
                tls_active_ ? co_await ctrl_ssl_.async_read_some(memory_view<char>(buffer_, sizeof(buffer_)), slot)
                            : co_await tcp_socket::async_read_some(memory_view<char>(buffer_, sizeof(buffer_)), slot);
        if (!received) {
            co_return unexpected(received.error());
        }
        if (*received == 0) {
            buffer_size_ = 0;
            co_return 0;
        }
        buffer_size_ = *received;
    }

    const size_t available = buffer_size_ - buffer_pos_;
    const size_t to_copy = data.size() < available ? data.size() : available;
    memory_copy(data.data(), buffer_ + buffer_pos_, to_copy);
    buffer_pos_ += to_copy;
    co_return to_copy;
}

task<result<bool>> ftp_socket::async_ctrl_read_line(string& out, cancellation_slot slot) {
    out.clear();
    char ch = 0;
    while (true) {
        const auto received = co_await async_ctrl_recv(memory_view<char>(&ch, 1), slot);
        if (!received) {
            co_return unexpected(received.error());
        }
        if (*received == 0) {
            co_return false;
        }
        if (ch == '\n') {
            if (!out.empty() && out.back() == '\r') {
                out.pop_back();
            }
            co_return true;
        }
        if (out.size() >= max_line_length_.bytes()) {
            co_return unexpected(make_error_code(errc::message_size));
        }
        out += ch;
    }
}

task<result<ftp_response>> ftp_socket::async_read_response(cancellation_slot slot, const size_t max_lines) {
    ftp_response_parser parser{max_lines};
    string line;
    while (!parser.complete()) {
        const auto received = co_await async_ctrl_read_line(line, slot);
        if (!received) {
            co_return unexpected(received.error());
        }
        if (!*received) {
            co_return unexpected(make_error_code(errc::connection_reset));
        }
        try {
            parser.feed_line(line.view());
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }
    }
    co_return parser.response();
}

task<result<void>> ftp_socket::async_write_all(const string_view data, cancellation_slot slot) {
    size_t sent = 0;
    while (sent < data.size()) {
        const auto written =
                co_await async_ctrl_send(memory_view<const char>(data.data() + sent, data.size() - sent), slot);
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
#endif

#ifndef NEFORCE_STANDARD_17
constexpr byte_size ftp_socket::max_line_length;
#endif

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
