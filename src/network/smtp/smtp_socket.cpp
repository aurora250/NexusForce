#include <NeForce/network/smtp/smtp_socket.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/socket_base.hpp>
#include <openssl/ssl.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <winsock2.h>
#else
#    include <sys/socket.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

namespace {
    // RFC 2034 enhanced status code is the first token of the reply text and has the form "class.subject.detail".
    // The class is limited to 2, 4 and 5.
    bool is_enhanced_status_token(const string_view token) noexcept {
        if (token.size() < 5 || token.size() > 11) {
            return false;
        }
        const char cls = token[0];
        if (cls != '2' && cls != '4' && cls != '5') {
            return false;
        }
        size_t position = 1;
        for (int part = 0; part < 2; ++part) {
            if (position >= token.size() || token[position] != '.') {
                return false;
            }
            ++position;
            size_t digits = 0;
            while (position < token.size() && is_digit(token[position])) {
                ++position;
                ++digits;
            }
            if (digits == 0 || digits > 3) {
                return false;
            }
        }
        return position == token.size();
    }

    void capture_enhanced_status(smtp_response& result) {
        const size_t newline = result.message.find('\n');
        const string first = result.message.head(newline == string::npos ? string::npos : newline).trim();
        if (first.empty()) {
            return;
        }
        const size_t space = first.find(' ');
        const string token = space == string::npos ? first : first.head(space);
        if (is_enhanced_status_token(token.view())) {
            result.enhanced_status = token;
        }
    }

    const_byte_view as_bytes(const string_view data) noexcept {
        return const_byte_view{reinterpret_cast<const byte_t*>(data.data()), data.size()};
    }

    char lower_ascii(const char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }

    bool equals_ignore_case(const string_view lhs, const string_view rhs) noexcept {
        if (lhs.size() != rhs.size()) {
            return false;
        }
        for (size_t i = 0; i < lhs.size(); ++i) {
            if (lower_ascii(lhs[i]) != lower_ascii(rhs[i])) {
                return false;
            }
        }
        return true;
    }
} // namespace


NEFORCE_BEGIN_INNER__

bool is_valid_utf8(const string_view data) noexcept {
    const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
    const size_t size = data.size();
    size_t i = 0;
    while (i < size) {
        const unsigned char lead = bytes[i];
        if (lead < 0x80) {
            ++i;
            continue;
        }
        size_t length = 0;
        uint32_t codepoint_value = 0;
        if ((lead & 0xE0) == 0xC0) {
            length = 2;
            codepoint_value = lead & 0x1FU;
            if (codepoint_value < 2U) {
                return false;
            }
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
            codepoint_value = lead & 0x0FU;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
            codepoint_value = lead & 0x07U;
        } else {
            return false;
        }
        if (i + length > size) {
            return false;
        }
        for (size_t k = 1; k < length; ++k) {
            if ((bytes[i + k] & 0xC0) != 0x80) {
                return false;
            }
            codepoint_value = (codepoint_value << 6) | (bytes[i + k] & 0x3FU);
        }
        if ((length == 3 && codepoint_value < 0x800U) || (length == 4 && codepoint_value < 0x10000U)) {
            return false;
        }
        if (codepoint_value > 0x10FFFFU || (codepoint_value >= 0xD800U && codepoint_value <= 0xDFFFU)) {
            return false;
        }
        i += length;
    }
    return true;
}

bool is_valid_dsn_orcpt(const string_view value) noexcept {
    static constexpr string_view prefix = "rfc822;";
    if (value.size() <= prefix.size()) {
        return false;
    }
    if (!equals_ignore_case(value.head(prefix.size()), prefix)) {
        return false;
    }
    for (size_t i = prefix.size(); i < value.size(); ++i) {
        const auto c = static_cast<unsigned char>(value[i]);
        if (c <= 0x20U || c == 0x7FU) {
            return false;
        }
    }
    return true;
}

byte_vector hmac_sha256(const const_byte_view key, const const_byte_view data) {
    constexpr size_t block_size = 64;
    byte_t normalized[block_size]{};
    if (key.size() > block_size) {
        const byte_vector digest = SHA256::hash(key);
        memory_copy(normalized, digest.data(), digest.size());
    } else if (key.size() > 0) {
        memory_copy(normalized, key.data(), key.size());
    }
    byte_vector inner(block_size + data.size());
    for (size_t i = 0; i < block_size; ++i) {
        inner[i] = static_cast<byte_t>(normalized[i] ^ 0x36U);
    }
    if (data.size() > 0) {
        memory_copy(inner.data() + block_size, data.data(), data.size());
    }
    const byte_vector inner_digest = SHA256::hash(inner.view());
    byte_vector outer(block_size + inner_digest.size());
    for (size_t i = 0; i < block_size; ++i) {
        outer[i] = static_cast<byte_t>(normalized[i] ^ 0x5CU);
    }
    memory_copy(outer.data() + block_size, inner_digest.data(), inner_digest.size());
    return SHA256::hash(outer.view());
}

byte_vector pbkdf2_sha256(const string_view password, const const_byte_view salt, const uint32_t iterations) {
    if (iterations == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("PBKDF2 iteration count must be positive"));
    }
    byte_vector salted(salt.size() + 4);
    if (salt.size() > 0) {
        memory_copy(salted.data(), salt.data(), salt.size());
    }
    salted[salt.size()] = 0;
    salted[salt.size() + 1] = 0;
    salted[salt.size() + 2] = 0;
    salted[salt.size() + 3] = 1;
    const const_byte_view key = as_bytes(password);
    byte_vector u = hmac_sha256(key, salted.view());
    byte_vector output = u;
    for (uint32_t round = 1; round < iterations; ++round) {
        u = hmac_sha256(key, u.view());
        for (size_t i = 0; i < output.size(); ++i) {
            output[i] = static_cast<byte_t>(output[i] ^ u[i]);
        }
    }
    return output;
}

bool constant_time_equal(const const_byte_view lhs, const const_byte_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    unsigned char difference = 0;
    for (size_t i = 0; i < lhs.size(); ++i) {
        difference |= static_cast<unsigned char>(lhs[i] ^ rhs[i]);
    }
    return difference == 0;
}

string random_nonce(const size_t bytes) {
    const size_t count = bytes == 0 ? 18 : bytes;
    byte_vector raw(count);
    size_t offset = 0;
    while (offset < count) {
        const uint64_t value = secret::next_uint64();
        const size_t chunk = min<size_t>(sizeof(value), count - offset);
        memory_copy(raw.data() + offset, &value, chunk);
        offset += chunk;
    }
    string encoded = base64_encode(raw);
    while (encoded.ends_with('=')) {
        encoded = encoded.head(encoded.size() - 1);
    }
    return encoded;
}

string saslname_encode(const string_view name) {
    string encoded;
    encoded.reserve(name.size() + 8);
    for (const char c: name) {
        if (c == ',') {
            encoded += "=2C";
        } else if (c == '=') {
            encoded += "=3D";
        } else {
            encoded += c;
        }
    }
    return encoded;
}

string saslname_decode(const string_view name) {
    string decoded;
    decoded.reserve(name.size());
    for (size_t i = 0; i < name.size(); ++i) {
        if (name[i] == '=' && i + 2 < name.size() && (name[i + 1] == '2' || name[i + 1] == '3')) {
            const char low = lower_ascii(name[i + 2]);
            if (name[i + 1] == '2' && low == 'c') {
                decoded += ',';
                i += 2;
                continue;
            }
            if (name[i + 1] == '3' && low == 'd') {
                decoded += '=';
                i += 2;
                continue;
            }
        }
        decoded += name[i];
    }
    return decoded;
}

bool scram_attribute(const string_view message, const string_view key, string& value) {
    size_t position = 0;
    while (position <= message.size()) {
        const size_t comma = message.find(',', position);
        const string_view part =
                message.view(position, comma == string_view::npos ? string_view::npos : comma - position);
        if (part.size() > key.size() && part.starts_with(key) && part[key.size()] == '=') {
            value.assign(part.data() + key.size() + 1, part.size() - key.size() - 1);
            return true;
        }
        if (comma == string_view::npos) {
            break;
        }
        position = comma + 1;
    }
    return false;
}

NEFORCE_END_INNER__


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

smtp_response smtp_socket::read_response(const size_t max_lines) {
    smtp_response result{};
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
            capture_enhanced_status(result);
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
        co_return co_await ssl_.async_write_some(data, move(slot));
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

task<result<smtp_response>> smtp_socket::async_read_response(reactor& ctx, cancellation_slot slot) {
    smtp_response result{};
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
            capture_enhanced_status(result);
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
        ctx = co_await _NEFORCE inner::current_reactor{};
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
    co_return move(buffer);
}

task<result<void>> smtp_socket::async_accept_tls(cancellation_slot slot) {
    reactor* ctx = ctx_;
    if (ctx == nullptr) {
        ctx = co_await _NEFORCE inner::current_reactor{};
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

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
