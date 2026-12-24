#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
#include <NeForce/network/smtp/smtp_mime.hpp>
#include <ctime>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

namespace {
    bool ascii_text(const string_view text) {
        for (const char chr: text) {
            if (static_cast<unsigned char>(chr) >= 0x80U) {
                return false;
            }
        }
        return true;
    }

    string build_message(const smtp_message& msg) {
        const auto now = system_clock::now();
        const auto secs = system_clock::to_seconds(now);

        // TODO: use datetime instead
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
        result += "From: " + msg.from + "\r\n";
        string recipient_header;
        for (size_t i = 0; i < msg.to.size(); ++i) {
            if (i > 0) {
                recipient_header += ", ";
            }
            recipient_header += msg.to[i];
        }
        result += fold_header("To", recipient_header.view());
        result += "\r\n";
        if (!msg.cc.empty()) {
            recipient_header.clear();
            for (size_t i = 0; i < msg.cc.size(); ++i) {
                if (i > 0) {
                    recipient_header += ", ";
                }
                recipient_header += msg.cc[i];
            }
            result += fold_header("Cc", recipient_header.view());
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

    byte_vector xor_bytes(const const_byte_view lhs, const const_byte_view rhs) {
        byte_vector output(lhs.size());
        for (size_t i = 0; i < lhs.size(); ++i) {
            output[i] = static_cast<byte_t>(lhs[i] ^ rhs[i]);
        }
        return output;
    }

    bool parse_uint(const string_view text, uint32_t& value) {
        if (text.empty()) {
            return false;
        }
        uint64_t parsed = 0;
        for (const char c: text) {
            if (c < '0' || c > '9') {
                return false;
            }
            parsed = parsed * 10 + static_cast<uint64_t>(c - '0');
            if (parsed > 100000000ULL) {
                return false;
            }
        }
        value = static_cast<uint32_t>(parsed);
        return true;
    }

    string decode_auth_payload(const string& text) {
        const string payload = string(text).trim();
        if (payload.empty()) {
            return {};
        }
        try {
            return base64_decode(payload.view());
        } catch (const exception&) {
            NEFORCE_THROW_EXCEPTION(smtp_exception("Invalid base64 payload in AUTH exchange"));
        }
    }

    byte_vector decode_auth_bytes(const string& text) {
        const string payload = string(text).trim();
        try {
            return base64::decode(payload.view());
        } catch (const exception&) {
            NEFORCE_THROW_EXCEPTION(smtp_exception("Invalid base64 payload in AUTH exchange"));
        }
    }

    bool token_is_server_final(const string& token) {
        try {
            return string(base64_decode(string(token).trim().view())).starts_with("v=");
        } catch (const exception&) {
            return false;
        }
    }

    string extract_scram_server_final(const string& message) {
        const string trimmed = string(message).trim();
        if (token_is_server_final(trimmed)) {
            return base64_decode(trimmed.view());
        }
        for (const auto& token: trimmed.split(" ")) {
            if (!token.empty() && token_is_server_final(token)) {
                return base64_decode(string(token).trim().view());
            }
        }
        NEFORCE_THROW_EXCEPTION(smtp_exception("SCRAM server-final message is missing"));
    }

    void append_mime_recipients(const vector<smtp_mailbox>& mailboxes, const vector<smtp_mail_group>& groups,
                                vector<string>& output) {
        for (const auto& mailbox: mailboxes) {
            if (mailbox.address.empty()) {
                NEFORCE_THROW_EXCEPTION(value_exception("MIME mailbox address is empty"));
            }
            if (!inner::is_valid_utf8(mailbox.address.view())) {
                NEFORCE_THROW_EXCEPTION(value_exception("MIME mailbox address is not valid UTF-8"));
            }
            output.push_back(mailbox.address);
        }
        for (const auto& group: groups) {
            if (group.name.empty()) {
                NEFORCE_THROW_EXCEPTION(value_exception("MIME mail group name is empty"));
            }
            for (const auto& mailbox: group.members) {
                if (mailbox.address.empty()) {
                    NEFORCE_THROW_EXCEPTION(value_exception("MIME mail group member address is empty"));
                }
                if (!inner::is_valid_utf8(mailbox.address.view())) {
                    NEFORCE_THROW_EXCEPTION(value_exception("MIME mail group member address is not valid UTF-8"));
                }
                output.push_back(mailbox.address);
            }
        }
    }
} // namespace


smtp_response smtp_client::send_command(const string& cmd) {
    string line;
    line.reserve(cmd.size() + 2);
    line += cmd;
    line += "\r\n";
    write_all(line.view());
    return read_tracked();
}

smtp_response smtp_client::read_tracked() {
    last_response_ = read_response();
    return last_response_;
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
        vector<string> words;
        for (const auto& word: trimmed.split(" ")) {
            if (!word.empty()) {
                words.push_back(word);
            }
        }
        if (words.empty()) {
            continue;
        }
        const string token = string(words[0]).uppercase();
        capabilities_.push_back(token);
        if (token == "AUTH") {
            for (size_t i = 1; i < words.size(); ++i) {
                capabilities_.push_back(string(words[i]).uppercase());
            }
        }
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
    const auto resp = read_tracked();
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
    if (!msg.dsn_orcpt.empty()) {
        command += " ORCPT=" + msg.dsn_orcpt;
    }
    return command;
}

void smtp_client::validate_outgoing_message(const smtp_message& msg) const {
    if (msg.from.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP message 'from' field is empty"));
    }
    if (msg.to.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP message has no recipients"));
    }
    if (!msg.dsn_orcpt.empty() && !inner::is_valid_dsn_orcpt(msg.dsn_orcpt.view())) {
        NEFORCE_THROW_EXCEPTION(value_exception("DSN ORCPT must use the rfc822;addr form"));
    }
    if (!msg.smtp_utf8) {
        return;
    }
    if (!has_capability("SMTPUTF8")) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Server does not support SMTPUTF8"));
    }
    if (!inner::is_valid_utf8(msg.from.view()) || !inner::is_valid_utf8(msg.subject.view())) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTPUTF8 requires a valid UTF-8 sender and subject"));
    }
    const vector<string>* const lists[] = {&msg.to, &msg.cc, &msg.bcc};
    for (const auto* list: lists) {
        for (const auto& address: *list) {
            if (!inner::is_valid_utf8(address.view())) {
                NEFORCE_THROW_EXCEPTION(value_exception("SMTPUTF8 requires valid UTF-8 recipient addresses"));
            }
        }
    }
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
    const auto greeting = read_tracked();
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

starttls_result smtp_client::starttls(const ssl_context& ctx, const string& sni_hostname) {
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

void smtp_client::do_scram_sha256(const string& username, const string& password) {
    if (!has_capability("SCRAM-SHA-256")) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Server does not support SCRAM-SHA-256"));
    }
    // Channel binding is not implemented, so the GS2 header advertises the
    // client's inability to use it ("n"); the server still accepts "y,,".
    const string gs2_header = "n,,";
    const string client_nonce = inner::random_nonce();
    const string client_first_bare = "n=" + inner::saslname_encode(username.view()) + ",r=" + client_nonce;
    const string client_first = gs2_header + client_first_bare;
    auto response_message = send_command("AUTH SCRAM-SHA-256 " + base64_encode(client_first));
    if (response_message.code != 334) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("SCRAM-SHA-256 client-first rejected: " +
                                               to_string(response_message.code) + ": " + response_message.message));
    }
    const string server_first = decode_auth_payload(response_message.message);
    string server_nonce;
    string salt_text;
    string iterations_text;
    if (!inner::scram_attribute(server_first.view(), "r", server_nonce) ||
        !inner::scram_attribute(server_first.view(), "s", salt_text) ||
        !inner::scram_attribute(server_first.view(), "i", iterations_text)) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Malformed SCRAM server-first message"));
    }
    string mandatory_extension;
    if (inner::scram_attribute(server_first.view(), "m", mandatory_extension)) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Unsupported mandatory SCRAM extension"));
    }
    if (!server_nonce.starts_with(client_nonce) || server_nonce.size() <= client_nonce.size()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("SCRAM server nonce does not extend the client nonce"));
    }
    uint32_t iterations = 0;
    if (!parse_uint(iterations_text.view(), iterations) || iterations < 4096U || iterations > 1000000U) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("SCRAM iteration count is outside the supported range"));
    }
    const byte_vector salt = decode_auth_bytes(salt_text);
    if (salt.empty()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("SCRAM salt is empty"));
    }
    const string client_final_without_proof = "c=" + base64_encode(gs2_header) + ",r=" + server_nonce;
    const string auth_message = client_first_bare + "," + server_first + "," + client_final_without_proof;
    const byte_vector salted_password = inner::pbkdf2_sha256(password.view(), salt.view(), iterations);
    const byte_vector client_key = inner::hmac_sha256(salted_password.view(), bytes_of(string_view("Client Key")));
    const byte_vector stored_key = SHA256::hash(client_key.view());
    const byte_vector client_signature = inner::hmac_sha256(stored_key.view(), bytes_of(auth_message.view()));
    const byte_vector client_proof = xor_bytes(client_key.view(), client_signature.view());
    const string client_final = client_final_without_proof + ",p=" + base64_encode(client_proof);
    auto final_response = send_command(base64_encode(client_final));
    string server_final;
    if (final_response.code == 334) {
        server_final = decode_auth_payload(final_response.message);
        write_all("\r\n");
        read_expect(235, "AUTH SCRAM-SHA-256");
    } else if (final_response.code == 235) {
        server_final = extract_scram_server_final(final_response.message);
    } else {
        NEFORCE_THROW_EXCEPTION(smtp_exception("SCRAM-SHA-256 client-final rejected: " +
                                               to_string(final_response.code) + ": " + final_response.message));
    }
    const byte_vector server_key = inner::hmac_sha256(salted_password.view(), bytes_of(string_view("Server Key")));
    const byte_vector server_signature = inner::hmac_sha256(server_key.view(), bytes_of(auth_message.view()));
    string encoded_signature;
    if (!inner::scram_attribute(server_final.view(), "v", encoded_signature)) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("SCRAM server-final message does not contain a verifier"));
    }
    const byte_vector received_signature = decode_auth_bytes(encoded_signature);
    if (!constant_time_equal(received_signature.view(), server_signature.view())) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("SCRAM server signature verification failed"));
    }
}

void smtp_client::do_oauthbearer(const string& username, const string& token) {
    if (!has_capability("OAUTHBEARER")) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Server does not support OAUTHBEARER"));
    }
    const string host = server_domain_.empty() ? string("localhost") : server_domain_;
    string payload = "n,a=" + inner::saslname_encode(username.view()) + ",\x01host=" + host + "\x01";
    payload += "auth=Bearer " + token + "\x01\x01";
    expect_code(235, "AUTH OAUTHBEARER " + base64_encode(payload));
}

void smtp_client::do_xoauth2(const string& username, const string& token) {
    if (!has_capability("XOAUTH2")) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Server does not support XOAUTH2"));
    }
    string payload = "user=" + username + "\001auth=Bearer " + token + "\x01\x01";
    expect_code(235, "AUTH XOAUTH2 " + base64_encode(payload));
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
        case auth_method::scram_sha256:
            do_scram_sha256(username, password);
            break;
        case auth_method::oauthbearer:
            do_oauthbearer(username, password);
            break;
        case auth_method::xoauth2:
            do_xoauth2(username, password);
            break;
        case auth_method::none:
        default:
            break;
    }
}

void smtp_client::send(const smtp_message& msg) {
    if (!is_connected()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Not connected to SMTP server"));
    }
    validate_outgoing_message(msg);
    send_content(msg, msg.raw_content.empty() ? build_message(msg) : msg.raw_content);
}

void smtp_client::send(const smtp_mime_message& msg) {
    if (!is_connected()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Not connected to SMTP server"));
    }
    smtp_message envelope;
    envelope.from = msg.from.address;
    append_mime_recipients(msg.to, msg.to_groups, envelope.to);
    append_mime_recipients(msg.cc, msg.cc_groups, envelope.cc);
    append_mime_recipients(msg.bcc, msg.bcc_groups, envelope.bcc);
    envelope.smtp_utf8 = !ascii_text(envelope.from.view());
    for (const auto* list: {&envelope.to, &envelope.cc, &envelope.bcc}) {
        for (const auto& address: *list) {
            envelope.smtp_utf8 = envelope.smtp_utf8 || !ascii_text(address.view());
        }
    }
    validate_outgoing_message(envelope);
    send_content(envelope, msg.format());
}

void smtp_client::send_content(const smtp_message& envelope, const string& content) {
    vector<string> commands;
    commands.push_back(build_mail_command(envelope, content.size()));
    for (const auto& address: envelope.to) {
        commands.push_back(build_rcpt_command(envelope, address));
    }
    for (const auto& address: envelope.cc) {
        commands.push_back(build_rcpt_command(envelope, address));
    }
    for (const auto& address: envelope.bcc) {
        commands.push_back(build_rcpt_command(envelope, address));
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
    const auto end_resp = read_tracked();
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
    validate_outgoing_message(msg);
    send_bdat_content(msg, msg.raw_content.empty() ? build_message(msg) : msg.raw_content, chunk_size);
}

void smtp_client::send_bdat(const smtp_mime_message& msg, const size_t chunk_size) {
    if (!is_connected()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Not connected to SMTP server"));
    }
    if (!has_capability("CHUNKING")) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Server does not support CHUNKING/BDAT"));
    }
    if (chunk_size == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("BDAT chunk size cannot be zero"));
    }
    smtp_message envelope;
    envelope.from = msg.from.address;
    append_mime_recipients(msg.to, msg.to_groups, envelope.to);
    append_mime_recipients(msg.cc, msg.cc_groups, envelope.cc);
    append_mime_recipients(msg.bcc, msg.bcc_groups, envelope.bcc);
    envelope.smtp_utf8 = !ascii_text(envelope.from.view());
    for (const auto* list: {&envelope.to, &envelope.cc, &envelope.bcc}) {
        for (const auto& address: *list) {
            envelope.smtp_utf8 = envelope.smtp_utf8 || !ascii_text(address.view());
        }
    }
    validate_outgoing_message(envelope);
    send_bdat_content(envelope, msg.format(), chunk_size);
}

const vector<string>& smtp_client::capabilities() const noexcept { return capabilities_; }

void smtp_client::send_bdat_content(const smtp_message& envelope, const string& content, const size_t chunk_size) {
    expect_code(250, build_mail_command(envelope, content.size()));
    for (const auto& address: envelope.to) {
        expect_code(250, build_rcpt_command(envelope, address));
    }
    for (const auto& address: envelope.cc) {
        expect_code(250, build_rcpt_command(envelope, address));
    }
    for (const auto& address: envelope.bcc) {
        expect_code(250, build_rcpt_command(envelope, address));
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
        string chunk;
        chunk.reserve(32 + length);
        chunk += "BDAT ";
        chunk += to_string(length);
        if (last) {
            chunk += " LAST";
        }
        chunk += "\r\n";
        chunk += content.view(offset, length);
        write_all(chunk.view());
        read_expect(250, "BDAT");
        offset += length;
    }
}

const smtp_response& smtp_client::last_response() const noexcept { return last_response_; }

void smtp_client::noop() { expect_code(250, "NOOP"); }

bool smtp_client::is_connected() const noexcept { return connected_ && is_open(); }

#ifdef NEFORCE_STANDARD_20
task<result<void>> smtp_client::async_connect(ip_address addr, string domain, const tls_mode mode,
                                              const ssl_context* ssl_ctx, string sni_hostname, cancellation_slot slot) {
    if (!addr.is_valid()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    reactor* ctx = co_await _NEFORCE inner::current_reactor{};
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

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
