#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
#include <openssl/ssl.h>
#include <ctime>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    string build_message(const smtp_message& msg) {
        const auto now = system_clock::now();
        const auto secs = system_clock::to_seconds(now);
        const auto t = static_cast<::time_t>(secs.count());
        ::tm gmt{};
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::gmtime_s(&gmt, &t);
#else
        ::gmtime_r(&t, &gmt);
#endif
        char date_buf[64];
        ::strftime(date_buf, sizeof(date_buf), "%a, %d %b %Y %H:%M:%S +0000", &gmt);

        string result;
        result += "Date: ";
        result += date_buf;
        result += "\r\n";
        result += "Message-ID: <" + to_string(secs.count()) + "." + to_string(process::current_id()) +
                  "@nexusforce.local>\r\n";
        result += "From: " + msg.from + "\r\nTo: ";
        for (size_t i = 0; i < msg.to.size(); ++i) {
            if (i > 0) {
                result += ", ";
            }
            result += msg.to[i];
        }
        result += "\r\n";
        if (!msg.cc.empty()) {
            result += "Cc: ";
            for (size_t i = 0; i < msg.cc.size(); ++i) {
                if (i > 0) {
                    result += ", ";
                }
                result += msg.cc[i];
            }
            result += "\r\n";
        }
        result += "Subject: " + msg.subject + "\r\n";
        result += msg.is_html ? "Content-Type: text/html; charset=utf-8\r\n"
                              : "Content-Type: text/plain; charset=utf-8\r\n";
        result += "MIME-Version: 1.0\r\n";
        for (const auto& header: msg.extra_headers) {
            if (header.first.lowercase() == "date" || header.first.lowercase() == "message-id") {
                continue;
            }
            result += header.first + ": " + header.second + "\r\n";
        }
        result += "\r\n" + msg.body + "\r\n";
        return result;
    }
} // namespace


smtp_client::response smtp_client::send_command(const string& cmd) {
    write_all(cmd.view());
    write_all("\r\n");
    return read_response();
}

void smtp_client::expect_code(const int expected, const string& cmd) {
    const auto resp = send_command(cmd);
    if (resp.code != expected) {
        const string verb = cmd.contains(' ') ? cmd.head(cmd.find(' ')) : cmd;
        NEFORCE_THROW_EXCEPTION(smtp_exception("SMTP command failed: " + verb + " expected " + to_string(expected) +
                                               " got " + to_string(resp.code) + ": " + resp.message));
    }
}

void smtp_client::do_ehlo(const string& domain) {
    capabilities_.clear();
    const auto resp = send_command("EHLO " + domain);
    if (resp.code != 250) {
        expect_code(250, "HELO " + domain);
        return;
    }
    bool first = true;
    for (const auto& line: resp.message.split("\n")) {
        if (first) {
            first = false;
            continue;
        }
        const string trimmed = string(line).trim();
        if (trimmed.empty()) {
            continue;
        }
        const size_t space = trimmed.find(' ');
        capabilities_.push_back((space == string::npos ? trimmed : trimmed.head(space)).uppercase());
    }
}

bool smtp_client::has_capability(const string_view name) const {
    const string wanted = string(name).uppercase();
    for (const auto& capability: capabilities_) {
        if (capability == wanted) {
            return true;
        }
    }
    return false;
}

void smtp_client::read_expect(const int expected, const string& command) {
    const auto resp = read_response();
    if (resp.code != expected) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("SMTP command failed: " + command + " expected " + to_string(expected) +
                                               " got " + to_string(resp.code) + ": " + resp.message));
    }
}

string smtp_client::build_mail_command(const smtp_message& msg, const size_t message_size) const {
    string command = "MAIL FROM:<" + msg.from + ">";
    if (msg.smtp_utf8) {
        command += " SMTPUTF8";
    }
    if (msg.dsn_return_full) {
        command += " RET=FULL";
    } else if (msg.dsn_return_headers) {
        command += " RET=HDRS";
    }
    if (!msg.dsn_envid.empty()) {
        command += " ENVID=" + msg.dsn_envid;
    }
    if (has_capability("SIZE")) {
        command += " SIZE=" + to_string(message_size);
    }
    return command;
}

string smtp_client::build_rcpt_command(const smtp_message& msg, const string& recipient) const {
    string command = "RCPT TO:<" + recipient + ">";
    if (!msg.dsn_notify.empty()) {
        command += " NOTIFY=" + msg.dsn_notify;
    }
    return command;
}

void smtp_client::do_post_connect(const string& domain, const tls_mode mode, const ssl_context* ctx,
                                  const string& sni_hostname) {
    tls_mode_ = mode;
    tls_active_ = false;
    if (mode == tls_mode::implicit) {
        if (ctx == nullptr) {
            close();
            NEFORCE_THROW_EXCEPTION(value_exception("ssl_context required for implicit TLS"));
        }
        prepare_client_tls(*ctx, sni_hostname);
        connect_tls();
    }
    const auto greeting = read_response();
    if (greeting.code != 220) {
        close();
        NEFORCE_THROW_EXCEPTION(smtp_exception("SMTP server did not send 220 greeting"));
    }
    server_domain_ = domain;
    do_ehlo(domain);
    if (mode == tls_mode::starttls) {
        if (ctx == nullptr) {
            close();
            NEFORCE_THROW_EXCEPTION(value_exception("ssl_context required for STARTTLS"));
        }
        expect_code(220, "STARTTLS");
        prepare_client_tls(*ctx, sni_hostname);
        connect_tls();
        do_ehlo(domain);
    }
    connected_ = true;
}

void smtp_client::open_and_connect(const ip_address& addr) {
    open_ip(addr.address_family(), type::stream, protocol::tcp);
    if (::connect(fd_, addr.data(), addr.size()) != 0) {
        close();
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to connect to SMTP server"));
    }
}

smtp_client::smtp_client() = default;

smtp_client::smtp_client(native_socket_type fd) noexcept :
    smtp_socket(fd) {}

void smtp_client::connect(const ip_address& addr, const string& domain, const tls_mode mode, const ssl_context* ctx,
                          const string& sni_hostname) {
    if (!addr.is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid SMTP server address"));
    }
    open_and_connect(addr);
    do_post_connect(domain, mode, ctx, sni_hostname);
}

void smtp_client::connect(const string& hostname, const ports port, const string& domain, const tls_mode mode,
                          dns::dns_resolver* dns, const ssl_context* ctx, const string& sni_hostname) {
    if (hostname.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP hostname cannot be empty"));
    }
    if (const auto direct = ip_address::parse(hostname, port)) {
        connect(*direct, domain, mode, ctx, sni_hostname.empty() ? hostname : sni_hostname);
        return;
    }
    optional<dns::dns_resolver> local_dns;
    dns::dns_resolver* resolver = dns;
    if (resolver == nullptr) {
        local_dns.emplace();
        resolver = &(*local_dns);
    }
    const auto ips = resolver->resolve_a(hostname.view());
    if (ips.empty()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception(("DNS resolution failed for host: " + hostname).data()));
    }
    for (const auto& ip_str: ips) {
        const auto addr = ip_address::parse(ip_str, port);
        if (!addr) {
            continue;
        }
        try {
            open_and_connect(*addr);
        } catch (...) {
            continue;
        }
        do_post_connect(domain, mode, ctx, sni_hostname.empty() ? hostname : sni_hostname);
        return;
    }
    NEFORCE_THROW_EXCEPTION(socket_exception("Failed to connect to any resolved address for SMTP host"));
}

void smtp_client::disconnect() {
    if (is_open()) {
        try {
            write_all("QUIT\r\n");
            read_response();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Best effort: close even if the peer has gone away.
        }
    }
    connected_ = false;
    reset_tls();
    close();
}

smtp_client::starttls_result smtp_client::starttls(const ssl_context& ctx, const string& sni_hostname) {
    if (!is_connected()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Not connected to SMTP server"));
    }
    if (tls_active_) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("TLS is already active"));
    }
    expect_code(220, "STARTTLS");
    prepare_client_tls(ctx, sni_hostname);
    connect_tls();
    do_ehlo(server_domain_);
    starttls_result result;
    result.upgraded = true;
    result.cipher_name = cipher_name();
    result.tls_version = tls_version();
    result.peer_verified = verify_peer();
    return result;
}

void smtp_client::authenticate(const string& username, const string& password, const auth_method method) {
    if (!is_connected()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Not connected to SMTP server"));
    }
    switch (method) {
        case auth_method::plain: {
            string credentials;
            credentials += '\0';
            credentials += username;
            credentials += '\0';
            credentials += password;
            expect_code(235, "AUTH PLAIN " + base64_encode(credentials));
            break;
        }
        case auth_method::login: {
            const auto resp = send_command("AUTH LOGIN");
            if (resp.code != 334) {
                NEFORCE_THROW_EXCEPTION(smtp_exception("AUTH LOGIN failed at handshake"));
            }
            expect_code(334, base64_encode(username));
            expect_code(235, base64_encode(password));
            break;
        }
        case auth_method::none:
        default:
            break;
    }
}

void smtp_client::send(const smtp_message& msg) {
    if (!is_connected()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Not connected to SMTP server"));
    }
    if (msg.from.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP message 'from' field is empty"));
    }
    if (msg.to.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP message has no recipients"));
    }
    if (msg.smtp_utf8 && !has_capability("SMTPUTF8")) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Server does not support SMTPUTF8"));
    }
    const string content = build_message(msg);
    vector<string> commands;
    commands.push_back(build_mail_command(msg, content.size()));
    for (const auto& address: msg.to) {
        commands.push_back(build_rcpt_command(msg, address));
    }
    for (const auto& address: msg.cc) {
        commands.push_back(build_rcpt_command(msg, address));
    }
    for (const auto& address: msg.bcc) {
        commands.push_back(build_rcpt_command(msg, address));
    }
    if (has_capability("PIPELINING")) {
        string batch;
        for (const auto& command: commands) {
            batch += command + "\r\n";
        }
        write_all(batch.view());
        int first_failure = 0;
        string first_message;
        for (const auto& command: commands) {
            const auto response = read_response();
            if (response.code != 250 && first_failure == 0) {
                first_failure = response.code;
                first_message = response.message;
            }
            static_cast<void>(command);
        }
        if (first_failure != 0) {
            NEFORCE_THROW_EXCEPTION(smtp_exception("SMTP pipelined command failed: " + to_string(first_failure) + ": " +
                                                   first_message));
        }
    } else {
        for (const auto& command: commands) {
            expect_code(250, command);
        }
    }
    expect_code(354, "DATA");
    string escaped;
    escaped.reserve(content.size() + 16);
    for (size_t i = 0; i < content.size(); ++i) {
        if ((i == 0 || content[i - 1] == '\n') && content[i] == '.') {
            escaped += '.';
        }
        escaped += content[i];
    }
    escaped += "\r\n.\r\n";
    write_all(escaped.view());
    const auto end_resp = read_response();
    if (end_resp.code != 250) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("SMTP message delivery failed"));
    }
}

void smtp_client::send_bdat(const smtp_message& msg, const size_t chunk_size) {
    if (!is_connected()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Not connected to SMTP server"));
    }
    if (!has_capability("CHUNKING")) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Server does not support CHUNKING/BDAT"));
    }
    if (chunk_size == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("BDAT chunk size cannot be zero"));
    }
    if (msg.from.empty() || msg.to.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP message requires from and recipients"));
    }
    const string content = build_message(msg);
    expect_code(250, build_mail_command(msg, content.size()));
    for (const auto& address: msg.to) {
        expect_code(250, build_rcpt_command(msg, address));
    }
    for (const auto& address: msg.cc) {
        expect_code(250, build_rcpt_command(msg, address));
    }
    for (const auto& address: msg.bcc) {
        expect_code(250, build_rcpt_command(msg, address));
    }
    if (content.empty()) {
        write_all("BDAT 0 LAST\r\n");
        read_expect(250, "BDAT");
        return;
    }
    size_t offset = 0;
    while (offset < content.size()) {
        const size_t length = min(chunk_size, content.size() - offset);
        const bool last = offset + length >= content.size();
        write_all(("BDAT " + to_string(length) + (last ? " LAST" : "") + "\r\n").view());
        write_all(content.view(offset, length));
        read_expect(250, "BDAT");
        offset += length;
    }
}

void smtp_client::noop() { expect_code(250, "NOOP"); }

#ifdef NEFORCE_STANDARD_20
task<result<void>> smtp_client::async_connect(ip_address addr, string domain, const tls_mode mode,
                                              const ssl_context* ssl_ctx, string sni_hostname, cancellation_slot slot) {
    if (!addr.is_valid()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    reactor* ctx = co_await inner::current_reactor{};
    if (ctx == nullptr) {
        ctx = ctx_;
    }
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    ctx_ = ctx;
    try {
        open_ip(addr.address_family(), socket_type::stream, socket_protocol::tcp);
    } catch (const system_exception& e) {
        co_return unexpected(e.code());
    } catch (const exception&) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    tls_mode_ = mode;
    tls_active_ = false;
    set_nonblocking(true);
    io_request request{};
    request.type = io_request::kind::connect;
    request.handle = native_handle();
    request.address = addr.data();
    request.address_length = static_cast<int32_t>(addr.size());
    const auto connected = co_await ctx->async_submit(request, slot);
    if (!connected) {
        close();
        co_return unexpected(connected.error());
    }
    if (mode == tls_mode::implicit) {
        if (ssl_ctx == nullptr) {
            close();
            co_return unexpected(make_error_code(errc::invalid_argument));
        }
        try {
            prepare_client_tls(*ssl_ctx, sni_hostname);
            ::SSL_set_connect_state(static_cast<::SSL*>(ssl_.native_handle()));
        } catch (const system_exception& e) {
            close();
            co_return unexpected(e.code());
        } catch (const exception&) {
            close();
            co_return unexpected(make_error_code(errc::invalid_argument));
        }
        ssl_.bind_reactor(*ctx);
        const auto handshake = co_await ssl_.async_handshake(slot);
        if (!handshake) {
            close();
            co_return unexpected(handshake.error());
        }
        tls_active_ = true;
    }
    const auto greeting = co_await async_read_response(*ctx, slot);
    if (!greeting || greeting->code != 220) {
        close();
        co_return unexpected(greeting ? make_error_code(errc::protocol_error) : greeting.error());
    }
    const auto ehlo = co_await async_send_all(*ctx, ("EHLO " + domain + "\r\n").view(), slot);
    if (!ehlo) {
        close();
        co_return unexpected(ehlo.error());
    }
    const auto ehlo_response = co_await async_read_response(*ctx, slot);
    if (!ehlo_response) {
        close();
        co_return unexpected(ehlo_response.error());
    }
    if (ehlo_response->code != 250) {
        const auto helo = co_await async_send_all(*ctx, ("HELO " + domain + "\r\n").view(), slot);
        if (!helo) {
            close();
            co_return unexpected(helo.error());
        }
        const auto helo_response = co_await async_read_response(*ctx, slot);
        if (!helo_response || helo_response->code != 250) {
            close();
            co_return unexpected(helo_response ? make_error_code(errc::protocol_error) : helo_response.error());
        }
    }
    if (mode == tls_mode::starttls) {
        if (ssl_ctx == nullptr) {
            close();
            co_return unexpected(make_error_code(errc::invalid_argument));
        }
        const auto starttls_sent = co_await async_send_all(*ctx, "STARTTLS\r\n", slot);
        if (!starttls_sent) {
            close();
            co_return unexpected(starttls_sent.error());
        }
        const auto starttls_response = co_await async_read_response(*ctx, slot);
        if (!starttls_response || starttls_response->code != 220) {
            close();
            co_return unexpected(starttls_response ? make_error_code(errc::protocol_error) : starttls_response.error());
        }
        try {
            prepare_client_tls(*ssl_ctx, sni_hostname);
            ::SSL_set_connect_state(static_cast<::SSL*>(ssl_.native_handle()));
        } catch (...) {
            close();
            co_return unexpected(make_error_code(errc::invalid_argument));
        }
        ssl_.bind_reactor(*ctx);
        const auto handshake = co_await ssl_.async_handshake(slot);
        if (!handshake) {
            close();
            co_return unexpected(handshake.error());
        }
        tls_active_ = true;
        const auto ehlo_again = co_await async_send_all(*ctx, ("EHLO " + domain + "\r\n").view(), slot);
        if (!ehlo_again) {
            close();
            co_return unexpected(ehlo_again.error());
        }
        const auto ehlo_again_response = co_await async_read_response(*ctx, slot);
        if (!ehlo_again_response || ehlo_again_response->code != 250) {
            close();
            co_return unexpected(ehlo_again_response ? make_error_code(errc::protocol_error)
                                                     : ehlo_again_response.error());
        }
    }
    server_domain_ = domain;
    connected_ = true;
    co_return result<void>{};
}
#endif

NEFORCE_END_NAMESPACE__
