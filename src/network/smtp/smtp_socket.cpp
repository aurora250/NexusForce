#include <NeForce/network/smtp/smtp_socket.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/socket_base.hpp>
#include <openssl/ssl.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <winsock2.h>
#else
#    include <sys/socket.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

ssize_t smtp_socket::raw_send(const char* data, const size_t len) {
    if (tls_active_) {
        return ssl_.write(data, len);
    }
    return ::send(static_cast<int>(fd_), data, static_cast<int>(len), 0);
}

ssize_t smtp_socket::raw_recv(char* buf, const size_t len) {
    if (tls_active_) {
        return ssl_.read(buf, len);
    }
    return ::recv(static_cast<int>(fd_), buf, static_cast<int>(len), 0);
}

bool smtp_socket::read_char(char& ch) {
    if (read_pos_ >= read_size_) {
        const ssize_t received = raw_recv(read_buffer_, sizeof(read_buffer_));
        if (received <= 0) {
            return false;
        }
        read_pos_ = 0;
        read_size_ = static_cast<size_t>(received);
    }
    ch = read_buffer_[read_pos_++];
    return true;
}

ssize_t smtp_socket::read_some(char* buf, const size_t len) {
    if (read_pos_ < read_size_) {
        const size_t available = read_size_ - read_pos_;
        const size_t copied = available < len ? available : len;
        memory_copy(buf, read_buffer_ + read_pos_, copied);
        read_pos_ += copied;
        return static_cast<ssize_t>(copied);
    }
    return raw_recv(buf, len);
}

bool smtp_socket::read_exact(char* buf, const size_t len) {
    size_t received = 0;
    while (received < len) {
        const ssize_t n = read_some(buf + received, len - received);
        if (n <= 0) {
            return false;
        }
        received += static_cast<size_t>(n);
    }
    return true;
}

bool smtp_socket::read_line(string& out, const size_t limit) {
    out.clear();
    char ch = '\0';
    while (true) {
        if (!read_char(ch)) {
            return false;
        }
        if (ch == '\r') {
            continue;
        }
        if (ch == '\n') {
            return true;
        }
        if (out.size() >= limit) {
            NEFORCE_THROW_EXCEPTION(smtp_exception("SMTP line exceeds the configured limit"));
        }
        out += ch;
    }
}

smtp_socket::response smtp_socket::read_response(const size_t max_lines) {
    response result{};
    string line;
    size_t lines = 0;
    while (true) {
        if (!read_line(line)) {
            NEFORCE_THROW_EXCEPTION(smtp_exception("Connection closed while reading SMTP response"));
        }
        if (++lines > max_lines) {
            NEFORCE_THROW_EXCEPTION(smtp_exception("SMTP response exceeds the configured line limit"));
        }
        if (line.size() < 3) {
            NEFORCE_THROW_EXCEPTION(smtp_exception("Malformed SMTP response"));
        }
        int code = 0;
        for (size_t i = 0; i < 3; ++i) {
            if (line[i] < '0' || line[i] > '9') {
                NEFORCE_THROW_EXCEPTION(smtp_exception("Invalid SMTP response code"));
            }
            code = code * 10 + (line[i] - '0');
        }
        const bool multi = line.size() > 3 && line[3] == '-';
        if (!result.message.empty()) {
            result.message += '\n';
        }
        if (line.size() > 4) {
            result.message += line.tail(4);
        }
        result.code = code;
        if (!multi) {
            return result;
        }
    }
}

void smtp_socket::write_all(const string_view data) {
    size_t total = 0;
    while (total < data.size()) {
        const ssize_t written = raw_send(data.data() + total, data.size() - total);
        if (written <= 0) {
            NEFORCE_THROW_EXCEPTION(smtp_exception("SMTP write failed"));
        }
        total += static_cast<size_t>(written);
    }
}

void smtp_socket::write_line(const string_view line) {
    write_all(line);
    write_all("\r\n");
}

void smtp_socket::write_response(const int code, const string_view message) {
    string clean;
    clean.reserve(message.size());
    for (const char c: message) {
        if (c != '\r' && c != '\n') {
            clean += c;
        }
    }
    write_line((to_string(code) + " " + clean).view());
}

void smtp_socket::write_multiline_response(const int code, const vector<string>& lines) {
    if (lines.empty()) {
        write_response(code, "");
        return;
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        string clean;
        for (const char c: lines[i]) {
            if (c != '\r' && c != '\n') {
                clean += c;
            }
        }
        const char separator = i + 1 < lines.size() ? '-' : ' ';
        write_line((to_string(code) + separator + clean).view());
    }
}

void smtp_socket::prepare_client_tls(const ssl_context& ctx, const string& sni_hostname) {
    read_pos_ = 0;
    read_size_ = 0;
    ssl_.reset(ctx);
    ssl_.set_fd(fd_);
    if (!sni_hostname.empty()) {
        ssl_.set_sni_hostname(sni_hostname);
    }
}

void smtp_socket::prepare_server_tls(const ssl_context& ctx) {
    read_pos_ = 0;
    read_size_ = 0;
    ssl_.reset(ctx);
    ssl_.set_fd(fd_);
}

void smtp_socket::connect_tls() {
    if (!ssl_.connect()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("SMTP TLS handshake failed"));
    }
    tls_active_ = true;
}

void smtp_socket::accept_tls() {
    ssl_.accept();
    tls_active_ = true;
}

void smtp_socket::reset_tls() noexcept {
    ssl_ = ssl_stream{};
    read_pos_ = 0;
    read_size_ = 0;
    tls_active_ = false;
}

#ifdef NEFORCE_STANDARD_20
task<result<size_t>> smtp_socket::async_send_raw(reactor& ctx, const memory_view<const char> data,
                                                 cancellation_slot slot) {
    if (data.empty()) {
        co_return 0;
    }
    if (tls_active_) {
        co_return co_await ssl_.async_write_some(data, _NEFORCE move(slot));
    }
    while (true) {
#    ifdef NEFORCE_PLATFORM_WINDOWS
        const int sent = ::send(fd_, data.data(), static_cast<int>(data.size()), 0);
#    else
        const ssize_t sent = ::send(fd_, data.data(), data.size(),
#        ifdef NEFORCE_PLATFORM_LINUX
                                    MSG_NOSIGNAL
#        else
                                    0
#        endif
        );
#    endif
        if (sent >= 0) {
            co_return static_cast<size_t>(sent);
        }
        const int error = network_exception::last_error().value();
        if (!socket_exception::is_would_block(error)) {
            co_return unexpected(error_code(error, error_category::system()));
        }
        const auto ready = co_await ctx.async_wait(fd_, io_event::writable, slot);
        if (!ready) {
            co_return unexpected(ready.error());
        }
    }
}

task<result<size_t>> smtp_socket::async_recv_raw(reactor& ctx, const memory_view<char> buffer, cancellation_slot slot) {
    if (buffer.empty()) {
        co_return 0;
    }
    if (tls_active_) {
        co_return co_await ssl_.async_read_some(buffer, move(slot));
    }
    while (true) {
        const ssize_t received = ::recv(fd_, buffer.data(), static_cast<int>(buffer.size()), 0);
        if (received >= 0) {
            co_return static_cast<size_t>(received);
        }
        const int error = network_exception::last_error().value();
        if (!socket_exception::is_would_block(error)) {
            co_return unexpected(error_code(error, error_category::system()));
        }
        const auto ready = co_await ctx.async_wait(fd_, io_event::readable, slot);
        if (!ready) {
            co_return unexpected(ready.error());
        }
    }
}

task<result<string>> smtp_socket::async_read_line(reactor& ctx, cancellation_slot slot, const size_t limit) {
    string line;
    while (true) {
        char byte = 0;
        const auto received = co_await async_recv_raw(ctx, memory_view<char>(&byte, 1), slot);
        if (!received) {
            co_return unexpected(received.error());
        }
        if (*received != 1) {
            co_return unexpected(make_error_code(errc::connection_reset));
        }
        if (byte == '\r') {
            continue;
        }
        if (byte == '\n') {
            co_return line;
        }
        if (line.size() >= limit) {
            co_return unexpected(make_error_code(errc::message_size));
        }
        line += byte;
    }
}

task<result<smtp_socket::response>> smtp_socket::async_read_response(reactor& ctx, cancellation_slot slot) {
    response result{};
    size_t lines = 0;
    while (true) {
        const auto line = co_await async_read_line(ctx, slot);
        if (!line) {
            co_return unexpected(line.error());
        }
        if (++lines > 128) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }
        if (line->size() < 3) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }
        int code = 0;
        for (size_t i = 0; i < 3; ++i) {
            const char c = (*line)[i];
            if (c < '0' || c > '9') {
                co_return unexpected(make_error_code(errc::protocol_error));
            }
            code = code * 10 + (c - '0');
        }
        const bool multi = line->size() > 3 && (*line)[3] == '-';
        if (!result.message.empty()) {
            result.message += '\n';
        }
        if (line->size() > 4) {
            result.message += line->tail(4);
        }
        result.code = code;
        if (!multi) {
            co_return result;
        }
    }
}

task<result<void>> smtp_socket::async_send_all(reactor& ctx, const string_view data, cancellation_slot slot) {
    size_t offset = 0;
    while (offset < data.size()) {
        const auto sent =
                co_await async_send_raw(ctx, memory_view<const char>(data.data() + offset, data.size() - offset), slot);
        if (!sent) {
            co_return unexpected(sent.error());
        }
        if (*sent == 0) {
            co_return unexpected(make_error_code(errc::connection_reset));
        }
        offset += *sent;
    }
    co_return result<void>{};
}

task<result<byte_vector>> smtp_socket::async_read_exact(const size_t size, cancellation_slot slot) {
    reactor* ctx = ctx_;
    if (ctx == nullptr) {
        ctx = co_await inner::current_reactor{};
    }
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    byte_vector buffer;
    buffer.resize(size);
    size_t offset = 0;
    while (offset < size) {
        const auto received = co_await async_recv_raw(
                *ctx, memory_view<char>(reinterpret_cast<char*>(buffer.data()) + offset, size - offset), slot);
        if (!received) {
            co_return unexpected(received.error());
        }
        if (*received == 0) {
            co_return unexpected(make_error_code(errc::connection_reset));
        }
        offset += *received;
    }
    co_return _NEFORCE move(buffer);
}

task<result<void>> smtp_socket::async_accept_tls(cancellation_slot slot) {
    reactor* ctx = ctx_;
    if (ctx == nullptr) {
        ctx = co_await inner::current_reactor{};
    }
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    auto* ssl = static_cast<::SSL*>(ssl_.native_handle());
    if (ssl == nullptr) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    ::SSL_set_accept_state(ssl);
    ssl_.bind_reactor(*ctx);
    const auto handshake = co_await ssl_.async_handshake(slot);
    if (!handshake) {
        co_return unexpected(handshake.error());
    }
    tls_active_ = true;
    co_return result<void>{};
}
#endif

smtp_socket::smtp_socket() = default;

smtp_socket::~smtp_socket() = default;

smtp_socket::smtp_socket(smtp_socket&&) noexcept = default;

smtp_socket& smtp_socket::operator=(smtp_socket&&) noexcept = default;

smtp_socket::smtp_socket(native_socket_type fd) noexcept :
ip_socket(fd) {}

smtp_socket::smtp_socket(tcp_socket sock) :
ip_socket(sock.release()) {}

bool smtp_socket::is_tls_active() const noexcept { return tls_active_; }

bool smtp_socket::verify_peer() const { return ssl_.verify_peer(); }

string smtp_socket::cipher_name() const { return ssl_.cipher_name(); }

string smtp_socket::tls_version() const { return ssl_.version(); }

NEFORCE_END_NAMESPACE__
