#include <NeForce/network/smtp/smtp_session.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <ctime>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

namespace {
    const_byte_view bytes_of(const string_view data) noexcept {
        return const_byte_view{reinterpret_cast<const byte_t*>(data.data()), data.size()};
    }

    byte_vector xor_bytes(const const_byte_view lhs, const const_byte_view rhs) {
        byte_vector output(lhs.size());
        for (size_t i = 0; i < lhs.size(); ++i) {
            output[i] = static_cast<byte_t>(lhs[i] ^ rhs[i]);
        }
        return output;
    }

    bool decode_base64_payload(const string& text, string& decoded) {
        const string payload = string(text).trim();
        if (payload.empty()) {
            return false;
        }
        try {
            decoded = base64_decode(payload.view());
            return true;
        } catch (const exception&) {
            return false;
        }
    }

    bool parse_oauth_credentials(const string& mechanism, const string& decoded, string& username, string& token) {
        const size_t bearer = decoded.find("auth=Bearer ");
        if (bearer == string::npos) {
            return false;
        }
        const size_t token_begin = bearer + 12;
        size_t token_end = decoded.find('\x01', token_begin);
        if (token_end == string::npos) {
            token_end = decoded.size();
        }
        token = decoded.view(token_begin, token_end - token_begin);
        if (token.empty()) {
            return false;
        }
        if (mechanism == "XOAUTH2") {
            const size_t user_pos = decoded.find("user=");
            if (user_pos == string::npos) {
                return false;
            }
            const size_t begin = user_pos + 5;
            size_t end = decoded.find('\x01', begin);
            if (end == string::npos) {
                end = decoded.size();
            }
            username = decoded.view(begin, end - begin);
        } else {
            const size_t user_pos = decoded.find("a=");
            if (user_pos == string::npos) {
                return false;
            }
            const size_t begin = user_pos + 2;
            size_t end = begin;
            while (end < decoded.size() && decoded[end] != ',' && decoded[end] != '\x01' && decoded[end] != ' ') {
                ++end;
            }
            username = decoded.view(begin, end - begin);
        }
        return !username.empty();
    }

#ifdef NEFORCE_STANDARD_20
    struct async_reply_scope {
        bool& enabled;
        explicit async_reply_scope(bool& target) noexcept :
        enabled(target) {
            enabled = true;
        }
        ~async_reply_scope() { enabled = false; }
        async_reply_scope(const async_reply_scope&) = delete;
        async_reply_scope& operator=(const async_reply_scope&) = delete;
    };

    struct session_close_scope {
        smtp_socket& socket;
        explicit session_close_scope(smtp_socket& target) noexcept :
        socket(target) {}
        ~session_close_scope() { socket.close(); }
        session_close_scope(const session_close_scope&) = delete;
        session_close_scope& operator=(const session_close_scope&) = delete;
    };
#endif
} // namespace


smtp_session::smtp_session(tcp_socket&& sock, config cfg, reactor* ctx) :
smtp_socket(move(sock)),
config_(move(cfg)) {
    this->ctx_ = ctx;
    set_receive_timeout(config_.timeout);
    set_send_timeout(config_.timeout);
    if (const auto remote = remote_endpoint()) {
        transaction_.remote_address = remote->to_string();
    }
}

void smtp_session::set_tls_context(const ssl_context* ctx) noexcept { tls_ctx_ = ctx; }

void smtp_session::set_authenticator_handler(authenticator_handler auth) noexcept { authenticator_ = move(auth); }

void smtp_session::set_scram_credentials_provider(scram_credentials_provider provider) noexcept {
    scram_provider_ = move(provider);
}

void smtp_session::set_oauth_validator(oauth_validator validator) noexcept { oauth_validator_ = move(validator); }

void smtp_session::set_auth_failure_handler(auth_failure_handler handler) noexcept {
    auth_failure_handler_ = move(handler);
}

void smtp_session::set_message_handler(message_handler handler) noexcept { message_handler_ = move(handler); }

void smtp_session::set_message_filter(message_filter filter) noexcept { message_filter_ = move(filter); }

void smtp_session::reset_transaction() {
    transaction_.from.clear();
    transaction_.recipients.clear();
    transaction_.data.clear();
    transaction_.helo_domain.clear();
    mail_from_set_ = false;
    too_large_ = false;
    transaction_.smtp_utf8 = false;
    transaction_.dsn_ret.clear();
    transaction_.dsn_envid.clear();
    transaction_.dsn_orcpt.clear();
    transaction_.dsn_notify.clear();
    reset_scram();
}

void smtp_session::send_multiline(const int code, const vector<string>& lines) {
#ifdef NEFORCE_STANDARD_20
    if (async_mode_) {
        if (lines.empty()) {
            queue_response(code, "");
            return;
        }
        for (size_t i = 0; i < lines.size(); ++i) {
            string clean;
            clean.reserve(lines[i].size());
            for (const char c: lines[i]) {
                if (c != '\r' && c != '\n') {
                    clean += c;
                }
            }
            pending_output_ += to_string(code);
            pending_output_ += (i + 1 < lines.size() ? '-' : ' ');
            pending_output_ += clean;
            pending_output_ += "\r\n";
        }
        return;
    }
#endif
    write_multiline_response(code, lines);
}

void smtp_session::reply(int code, string_view text) {
#ifdef NEFORCE_STANDARD_20
    if (async_mode_) {
        queue_response(code, text);
        return;
    }
#endif
    write_response(code, text);
}

void smtp_session::reply_enhanced(const int code, const string_view enhanced, const string_view text) {
    string message;
    message.reserve(enhanced.size() + 1 + text.size());
    message += enhanced;
    message += ' ';
    message += text;
    reply(code, message.view());
}

void smtp_session::notify_auth_failure() {
    if (!auth_failure_handler_) {
        return;
    }
    try {
        auth_failure_handler_();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // Metrics callbacks must never break the protocol exchange.
    }
}

void smtp_session::reset_scram() {
    scram_gs2_header_.clear();
    scram_client_first_bare_.clear();
    scram_server_first_.clear();
    scram_server_nonce_.clear();
    scram_salted_password_.clear();
}

string smtp_session::parse_path(const string& argument, const string_view prefix) const {
    string value = string(argument).trim();
    const string lower_prefix = string(prefix).lowercase();
    if (!value.lowercase().starts_with(lower_prefix)) {
        return {};
    }
    value = value.tail(prefix.size()).trim();
    const size_t open = value.find('<');
    const size_t close = value.find('>');
    if (open != string::npos && close != string::npos && close > open) {
        return value.view(open + 1, close - open - 1);
    }
    return value;
}

void smtp_session::start_implicit_tls() {
    if (tls_ctx_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Implicit TLS requires a server SSL context"));
    }
    prepare_server_tls(*tls_ctx_);
    accept_tls();
    apply_client_certificate_policy();
}

const smtp_transaction& smtp_session::last_transaction() const noexcept { return last_transaction_; }

bool smtp_session::is_authenticated() const noexcept { return authenticated_; }

void smtp_session::apply_client_certificate_policy() {
    if (config_.require_client_certificate && !verify_peer()) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("TLS client certificate is required"));
    }
}

void smtp_session::run() {
    write_response(220, (config_.hostname + " ESMTP NeForce").view());
    string line;
    while (read_line(line, config_.max_command_line)) {
        try {
            if (!handle_command(line)) {
                break;
            }
        } catch (const exception& e) {
            try {
                reply_enhanced(451, "4.3.0", "Requested action aborted: local error");
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
            NEFORCE_REPORT_EXCEPTION(e);
            break;
        }
    }
    close();
}

bool smtp_session::handle_command(const string& line) {
    if (line.empty()) {
        reply_enhanced(500, "5.5.2", "Empty command");
        return true;
    }
    const size_t space = line.find(' ');
    const string verb = (space == string::npos ? line : line.head(space)).uppercase();
    const string argument = space == string::npos ? string{} : line.tail(space + 1).trim();

    if (verb == "EHLO") {
        handle_ehlo(argument);
    } else if (verb == "HELO") {
        handle_helo(argument);
    } else if (verb == "MAIL") {
        handle_mail(argument);
    } else if (verb == "RCPT") {
        handle_rcpt(argument);
    } else if (verb == "DATA") {
        handle_data();
    } else if (verb == "BDAT") {
        handle_bdat(argument);
    } else if (verb == "STARTTLS") {
        handle_starttls();
    } else if (verb == "AUTH") {
        handle_auth(argument);
    } else if (verb == "RSET") {
        handle_rset();
    } else if (verb == "NOOP") {
        reply(250, "OK");
    } else if (verb == "QUIT") {
        reply(221, (config_.hostname + " closing connection").view());
        return false;
    } else if (verb == "VRFY") {
        reply(252, "Cannot VRFY user, but will accept message");
    } else if (verb == "HELP") {
        reply(214, "EHLO HELO MAIL RCPT DATA RSET NOOP QUIT STARTTLS AUTH");
    } else {
        reply_enhanced(500, "5.5.2", "Command unrecognized");
    }
    return true;
}

void smtp_session::handle_ehlo(const string& argument) {
    if (argument.empty()) {
        reply_enhanced(501, "5.5.4", "EHLO requires a domain");
        return;
    }
    helo_domain_ = argument;
    authenticated_ = false;
    reset_transaction();
    vector<string> lines;
    lines.push_back(config_.hostname);
    lines.push_back("SIZE " + to_string(config_.max_message_size));
    lines.push_back("8BITMIME");
    lines.push_back("ENHANCEDSTATUSCODES");
    if (config_.enable_pipelining) {
        lines.push_back("PIPELINING");
    }
    if (config_.enable_chunking) {
        lines.push_back("CHUNKING");
    }
    if (config_.enable_dsn) {
        lines.push_back("DSN");
    }
    if (config_.enable_smtputf8) {
        lines.push_back("SMTPUTF8");
    }
    if (tls_ctx_ != nullptr && !tls_active_) {
        lines.push_back("STARTTLS");
    }
    if (tls_active_ || config_.allow_plaintext_auth) {
        string mechanisms;
        if (authenticator_) {
            mechanisms += " PLAIN LOGIN";
        }
        if (scram_provider_) {
            mechanisms += " SCRAM-SHA-256";
        }
        if (oauth_validator_) {
            mechanisms += " OAUTHBEARER XOAUTH2";
        }
        if (!mechanisms.empty()) {
            lines.push_back("AUTH" + mechanisms);
        }
    }
    send_multiline(250, lines);
}

void smtp_session::handle_helo(const string& argument) {
    if (argument.empty()) {
        reply_enhanced(501, "5.5.4", "HELO requires a domain");
        return;
    }
    helo_domain_ = argument;
    authenticated_ = false;
    reset_transaction();
    reply(250, config_.hostname.view());
}

void smtp_session::handle_mail(const string& argument) {
    if (helo_domain_.empty()) {
        reply_enhanced(503, "5.5.1", "Send EHLO/HELO first");
        return;
    }
    if (config_.require_starttls && !tls_active_) {
        reply_enhanced(530, "5.7.0", "Must issue STARTTLS first");
        return;
    }
    if (config_.require_auth && !authenticated_) {
        reply_enhanced(530, "5.7.0", "Authentication required");
        return;
    }
    const string from = parse_path(argument, "FROM:");
    if (from.empty() && !argument.lowercase().contains("from:<>")) {
        reply_enhanced(501, "5.1.7", "Syntax: MAIL FROM:<address>");
        return;
    }
    const string lower = argument.lowercase();
    const bool use_smtputf8 = lower.contains("smtputf8");
    if (use_smtputf8 && !config_.enable_smtputf8) {
        reply_enhanced(504, "5.5.4", "SMTPUTF8 is not supported");
        return;
    }
    if (use_smtputf8 && !inner::is_valid_utf8(from.view())) {
        reply_enhanced(501, "5.1.7", "Sender address is not valid UTF-8");
        return;
    }
    const size_t size_pos = lower.find("size=");
    if (size_pos != string::npos) {
        uint64_t declared = 0;
        const size_t pos = size_pos + 5;
        const size_t end = lower.find(' ', pos);
        const string_view size_text = lower.view(pos, end == string::npos ? string::npos : end - pos);
        if (size_text.empty()) {
            reply_enhanced(501, "5.5.4", "Invalid SIZE parameter");
            return;
        }
        for (const char c: size_text) {
            if (c < '0' || c > '9') {
                reply_enhanced(501, "5.5.4", "Invalid SIZE parameter");
                return;
            }
            declared = declared * 10 + static_cast<uint64_t>(c - '0');
            if (declared > config_.max_message_size.bytes()) {
                reply_enhanced(552, "5.3.4", "Message size exceeds fixed maximum message size");
                return;
            }
        }
    }
    const auto find_parameter = [&lower, &argument](const string_view name) -> string {
        const size_t position = lower.find(name);
        if (position == string::npos) {
            return {};
        }
        const size_t begin = position + name.size();
        const size_t end = lower.find(' ', begin);
        return string(argument.view(begin, end == string::npos ? string::npos : end - begin));
    };
    reset_transaction();
    transaction_.from = from;
    transaction_.smtp_utf8 = use_smtputf8;
    if (lower.contains("ret=full")) {
        transaction_.dsn_ret = "FULL";
    } else if (lower.contains("ret=hdrs")) {
        transaction_.dsn_ret = "HDRS";
    }
    transaction_.dsn_envid = find_parameter("envid=");
    mail_from_set_ = true;
    reply(250, "Sender OK");
}

void smtp_session::handle_rcpt(const string& argument) {
    if (!mail_from_set_) {
        reply_enhanced(503, "5.5.1", "Need MAIL before RCPT");
        return;
    }
    if (transaction_.recipients.size() >= config_.max_recipients) {
        reply_enhanced(452, "4.5.3", "Too many recipients");
        return;
    }
    const string to = parse_path(argument, "TO:");
    if (to.empty()) {
        reply_enhanced(501, "5.1.3", "Syntax: RCPT TO:<address>");
        return;
    }
    if (transaction_.smtp_utf8 && !inner::is_valid_utf8(to.view())) {
        reply_enhanced(553, "5.1.3", "Recipient address is not valid UTF-8");
        return;
    }
    const string lower = argument.lowercase();
    string orcpt;
    const size_t orcpt_pos = lower.find("orcpt=");
    if (orcpt_pos != string::npos) {
        const size_t begin = orcpt_pos + 6;
        const size_t end = lower.find(' ', begin);
        orcpt = string(argument.view(begin, end == string::npos ? string::npos : end - begin));
        if (!inner::is_valid_dsn_orcpt(orcpt.view())) {
            reply_enhanced(501, "5.5.4", "Invalid ORCPT parameter");
            return;
        }
        if (transaction_.smtp_utf8 && !inner::is_valid_utf8(orcpt.view())) {
            reply_enhanced(553, "5.1.3", "ORCPT parameter is not valid UTF-8");
            return;
        }
    }
    transaction_.recipients.push_back(to);
    if (!orcpt.empty() && transaction_.dsn_orcpt.empty()) {
        transaction_.dsn_orcpt = orcpt;
    }
    const size_t notify_pos = lower.find("notify=");
    if (notify_pos != string::npos) {
        const size_t begin = notify_pos + 7;
        const size_t end = lower.find(' ', begin);
        transaction_.dsn_notify.push_back(
                string(argument.view(begin, end == string::npos ? string::npos : end - begin)));
    } else {
        transaction_.dsn_notify.push_back({});
    }
    reply(250, "Recipient OK");
}

void smtp_session::finish_message() {
    if (too_large_) {
        reply_enhanced(552, "5.3.4", "Message size exceeds fixed maximum message size");
        reset_transaction();
        return;
    }
    transaction_.helo_domain = helo_domain_;
    const auto clean_trace = [](string value) {
        string cleaned;
        cleaned.reserve(value.size());
        for (const char chr: value) {
            if (chr != '\r' && chr != '\n') {
                cleaned += chr;
            }
        }
        return cleaned;
    };
    const auto now = system_clock::now();
    const auto seconds = system_clock::to_seconds(now);

    // TODO: use datetime instead
    const auto raw_time = static_cast<::time_t>(seconds.count());
    ::tm gmt{};
#ifdef NEFORCE_PLATFORM_WINDOWS
    ::gmtime_s(&gmt, &raw_time);
#else
    ::gmtime_r(&raw_time, &gmt);
#endif
    char date_buf[64]{};

    // TODO: use format instead
    ::strftime(date_buf, sizeof(date_buf), "%a, %d %b %Y %H:%M:%S +0000", &gmt);

    string received = "Received: from " + clean_trace(helo_domain_.empty() ? string("unknown") : helo_domain_);
    received += " (" + clean_trace(transaction_.remote_address) + ")\r\n\tby ";
    received += clean_trace(config_.hostname);
    received += tls_active_ ? " with ESMTPS;\r\n\t" : " with ESMTP;\r\n\t";
    received += date_buf;
    received += "\r\n";
    transaction_.data = received + transaction_.data;
    if (message_filter_) {
        string reason;
        if (!message_filter_(transaction_, reason)) {
            const string text = reason.empty() ? string("Message rejected by policy") : reason;
            reply_enhanced(550, "5.7.1", text.view());
            reset_transaction();
            return;
        }
    }
    try {
        if (message_handler_) {
            message_handler_(transaction_);
        }
    } catch (...) {
        reply_enhanced(451, "4.3.0", "Requested action aborted: local error in processing");
        reset_transaction();
        return;
    }
    last_transaction_ = transaction_;
    reply(250, "Message accepted for delivery");
    reset_transaction();
}

void smtp_session::handle_bdat(const string& argument) {
    if (!config_.enable_chunking) {
        reply_enhanced(502, "5.5.1", "CHUNKING is not enabled");
        return;
    }
    if (!mail_from_set_ || transaction_.recipients.empty()) {
        reply_enhanced(503, "5.5.1", "Need MAIL and RCPT before BDAT");
        return;
    }
    const size_t space = argument.find(' ');
    const string size_text = space == string::npos ? argument.trim() : argument.head(space).trim();
    const bool last = space != string::npos && argument.tail(space + 1).lowercase().contains("last");
    uint64_t size = 0;
    if (size_text.empty()) {
        reply_enhanced(501, "5.5.4", "BDAT requires a chunk size");
        return;
    }
    for (const char c: size_text) {
        if (c < '0' || c > '9') {
            reply_enhanced(501, "5.5.4", "Invalid BDAT chunk size");
            return;
        }
        size = size * 10 + static_cast<uint64_t>(c - '0');
        if (size > config_.max_message_size.bytes() + 1) {
            break;
        }
    }
    const bool over_limit = transaction_.data.size() + size > config_.max_message_size.bytes();
    if (size > config_.max_message_size.bytes()) {
        reply_enhanced(552, "5.3.4", "Message size exceeds fixed maximum message size");
        close();
        return;
    }
    if (over_limit) {
        too_large_ = true;
    }
    byte_vector buffer(8192);
    uint64_t remaining = size;
    while (remaining > 0) {
        const size_t chunk = static_cast<size_t>(min<uint64_t>(remaining, buffer.size()));
        if (!read_exact(reinterpret_cast<char*>(buffer.data()), chunk)) {
            NEFORCE_THROW_EXCEPTION(smtp_exception("Connection closed during BDAT"));
        }
        if (!over_limit && !too_large_) {
            transaction_.data.append(reinterpret_cast<const char*>(buffer.data()), chunk);
        }
        remaining -= chunk;
    }
    if (last) {
        finish_message();
    } else {
        reply(250, "BDAT chunk accepted");
    }
}

void smtp_session::handle_data() {
    if (!mail_from_set_ || transaction_.recipients.empty()) {
        reply_enhanced(503, "5.5.1", "Need MAIL and RCPT before DATA");
        return;
    }
    reply(354, "End data with <CR><LF>.<CR><LF>");
    transaction_.data.clear();
    too_large_ = false;
    string line;
    bool complete = false;
    while (read_line(line, config_.max_data_line)) {
        if (line == ".") {
            complete = true;
            break;
        }
        if (!line.empty() && line[0] == '.') {
            line = line.tail(1);
        }
        if (transaction_.data.size() + line.size() + 2 > config_.max_message_size.bytes()) {
            too_large_ = true;
            continue;
        }
        transaction_.data += line;
        transaction_.data += "\r\n";
    }
    if (!complete) {
        NEFORCE_THROW_EXCEPTION(smtp_exception("Connection closed before DATA terminator"));
    }
    finish_message();
}

void smtp_session::handle_starttls() {
    if (tls_ctx_ == nullptr) {
        reply_enhanced(454, "4.7.0", "TLS not available");
        return;
    }
    if (tls_active_) {
        reply_enhanced(503, "5.5.1", "TLS already active");
        return;
    }
    reply(220, "Ready to start TLS");
    prepare_server_tls(*tls_ctx_);
    accept_tls();
    apply_client_certificate_policy();
    helo_domain_.clear();
    authenticated_ = false;
    reset_transaction();
}

void smtp_session::handle_auth(const string& argument) {
    if (!authenticator_ && !scram_provider_ && !oauth_validator_) {
        reply_enhanced(503, "5.5.1", "Authentication not available");
        return;
    }
    if (!tls_active_ && !config_.allow_plaintext_auth) {
        reply_enhanced(538, "5.7.11", "Encryption required for requested authentication mechanism");
        return;
    }
    const size_t space = argument.find(' ');
    const string mechanism = (space == string::npos ? argument : argument.head(space)).uppercase();
    string initial = space == string::npos ? string{} : argument.tail(space + 1).trim();

    if (mechanism == "SCRAM-SHA-256") {
        if (!scram_provider_) {
            reply_enhanced(504, "5.5.4", "Unrecognized authentication mechanism");
            return;
        }
        reset_scram();
        if (initial.empty()) {
            reply(334, "");
            string line;
            if (!read_line(line, config_.max_command_line)) {
                return;
            }
            initial = line.trim();
        }
        string challenge;
        int code = 0;
        string text;
        if (!scram_begin(initial, challenge, code, text)) {
            reply(code, text.view());
            return;
        }
        reply(334, challenge.view());
        string line;
        if (!read_line(line, config_.max_command_line)) {
            return;
        }
        string success;
        if (!scram_finish(line.trim(), success, code, text)) {
            reply(code, text.view());
            return;
        }
        authenticated_ = true;
        reply(235, success.view());
        return;
    }
    if (mechanism == "OAUTHBEARER" || mechanism == "XOAUTH2") {
        if (!oauth_validator_) {
            reply_enhanced(504, "5.5.4", "Unrecognized authentication mechanism");
            return;
        }
        if (initial.empty()) {
            reply(334, "");
            string line;
            if (!read_line(line, config_.max_command_line)) {
                return;
            }
            initial = line.trim();
        }
        string decoded;
        if (!decode_base64_payload(initial, decoded)) {
            reply_enhanced(501, "5.5.2", "Invalid AUTH payload");
            return;
        }
        string username;
        string token;
        if (!parse_oauth_credentials(mechanism, decoded, username, token)) {
            reply_enhanced(501, "5.5.2", "Invalid AUTH payload");
            return;
        }
        if (oauth_validator_(username.view(), token.view())) {
            authenticated_ = true;
            reply(235, "Authentication successful");
        } else {
            notify_auth_failure();
            reply_enhanced(535, "5.7.8", "Authentication credentials invalid");
        }
        return;
    }
    if (!authenticator_) {
        reply_enhanced(503, "5.5.1", "Authentication not available");
        return;
    }

    string username;
    string password;
    const auto decode_plain = [&username, &password](const string& encoded) {
        string decoded;
        if (!decode_base64_payload(encoded, decoded)) {
            return false;
        }
        const size_t first = decoded.find('\0');
        const size_t second = first == string::npos ? string::npos : decoded.find('\0', first + 1);
        if (first == string::npos || second == string::npos) {
            return false;
        }
        username = decoded.view(first + 1, second - first - 1);
        password = decoded.tail(second + 1);
        return true;
    };

    if (mechanism == "PLAIN") {
        if (initial.empty()) {
            reply(334, "");
            string line;
            if (!read_line(line, config_.max_command_line)) {
                return;
            }
            initial = line.trim();
        }
        if (!decode_plain(initial)) {
            reply_enhanced(501, "5.5.2", "Invalid AUTH PLAIN payload");
            return;
        }
    } else if (mechanism == "LOGIN") {
        reply(334, base64_encode("Username:").view());
        string line;
        if (!read_line(line, config_.max_command_line)) {
            return;
        }
        if (!decode_base64_payload(line.trim(), username)) {
            reply_enhanced(501, "5.5.2", "Invalid AUTH LOGIN payload");
            return;
        }
        reply(334, base64_encode("Password:").view());
        if (!read_line(line, config_.max_command_line)) {
            return;
        }
        if (!decode_base64_payload(line.trim(), password)) {
            reply_enhanced(501, "5.5.2", "Invalid AUTH LOGIN payload");
            return;
        }
    } else {
        reply_enhanced(504, "5.5.4", "Unrecognized authentication mechanism");
        return;
    }

    if (authenticator_(username.view(), password.view())) {
        authenticated_ = true;
        reply(235, "Authentication successful");
    } else {
        notify_auth_failure();
        reply_enhanced(535, "5.7.8", "Authentication credentials invalid");
    }
}

bool smtp_session::scram_begin(const string& client_first_payload, string& server_first_payload, int& code,
                               string& text) {
    string client_first;
    if (!decode_base64_payload(client_first_payload, client_first)) {
        code = 501;
        text = "5.5.2 Invalid SCRAM payload";
        return false;
    }
    string gs2_header;
    if (client_first.starts_with("n,,")) {
        gs2_header = "n,,";
    } else if (client_first.starts_with("y,,")) {
        gs2_header = "y,,";
    } else {
        // Channel binding ("p=") needs tls-server-end-point plumbing that this
        // client does not negotiate, so only the non-binding variants are valid.
        code = 501;
        text = "5.5.4 Unsupported SCRAM channel binding";
        return false;
    }
    const string bare = client_first.tail(3);
    string username;
    string client_nonce;
    if (!inner::scram_attribute(bare.view(), "n", username) ||
        !inner::scram_attribute(bare.view(), "r", client_nonce) || username.empty() || client_nonce.empty()) {
        code = 501;
        text = "5.5.2 Malformed SCRAM client-first message";
        return false;
    }
    username = inner::saslname_decode(username.view());
    smtp_scram_credentials credentials;
    if (!scram_provider_(username.view(), credentials)) {
        notify_auth_failure();
        code = 535;
        text = "5.7.8 Authentication credentials invalid";
        return false;
    }
    byte_vector salt;
    try {
        salt = base64::decode(credentials.salt.view());
    } catch (const exception&) {
        salt.clear();
    }
    if (salt.empty() || credentials.iterations < 1) {
        code = 454;
        text = "4.7.0 Temporary authentication failure";
        return false;
    }
    const string server_nonce = client_nonce + inner::random_nonce();
    scram_gs2_header_ = gs2_header;
    scram_client_first_bare_ = bare;
    scram_server_nonce_ = server_nonce;
    scram_server_first_ = "r=" + server_nonce + ",s=" + credentials.salt + ",i=" + to_string(credentials.iterations);
    scram_salted_password_ = inner::pbkdf2_sha256(credentials.password.view(), salt.view(),
                                                  static_cast<uint32_t>(credentials.iterations));
    server_first_payload = base64_encode(scram_server_first_);
    return true;
}

bool smtp_session::scram_finish(const string& client_final_payload, string& success_payload, int& code, string& text) {
    if (scram_server_first_.empty() || scram_salted_password_.empty()) {
        code = 501;
        text = "5.5.1 SCRAM exchange has not started";
        return false;
    }
    string client_final;
    if (!decode_base64_payload(client_final_payload, client_final)) {
        reset_scram();
        code = 501;
        text = "5.5.2 Invalid SCRAM payload";
        return false;
    }
    const size_t proof_position = client_final.rfind(",p=");
    if (proof_position == string::npos) {
        reset_scram();
        code = 501;
        text = "5.5.2 Malformed SCRAM client-final message";
        return false;
    }
    const string without_proof = client_final.head(proof_position);
    const string proof_text = client_final.tail(proof_position + 3);
    string channel_binding;
    string nonce;
    if (!inner::scram_attribute(without_proof.view(), "c", channel_binding) ||
        !inner::scram_attribute(without_proof.view(), "r", nonce)) {
        reset_scram();
        code = 501;
        text = "5.5.2 Malformed SCRAM client-final message";
        return false;
    }
    if (nonce != scram_server_nonce_) {
        reset_scram();
        notify_auth_failure();
        code = 535;
        text = "5.7.8 Authentication credentials invalid";
        return false;
    }
    if (channel_binding != base64_encode(scram_gs2_header_)) {
        reset_scram();
        code = 501;
        text = "5.5.4 Invalid SCRAM channel binding";
        return false;
    }
    byte_vector proof;
    try {
        proof = base64::decode(proof_text.view());
    } catch (const exception&) {
        proof.clear();
    }
    const string auth_message = scram_client_first_bare_ + "," + scram_server_first_ + "," + without_proof;
    const byte_vector client_key =
            inner::hmac_sha256(scram_salted_password_.view(), bytes_of(string_view("Client Key")));
    const byte_vector stored_key = SHA256::hash(client_key.view());
    const byte_vector client_signature = inner::hmac_sha256(stored_key.view(), bytes_of(auth_message.view()));
    const byte_vector expected_proof = xor_bytes(client_key.view(), client_signature.view());
    if (proof.size() != expected_proof.size() || !inner::constant_time_equal(proof.view(), expected_proof.view())) {
        reset_scram();
        notify_auth_failure();
        code = 535;
        text = "5.7.8 Authentication credentials invalid";
        return false;
    }
    const byte_vector server_key =
            inner::hmac_sha256(scram_salted_password_.view(), bytes_of(string_view("Server Key")));
    const byte_vector server_signature = inner::hmac_sha256(server_key.view(), bytes_of(auth_message.view()));
    success_payload = base64_encode("v=" + base64_encode(server_signature));
    reset_scram();
    return true;
}

void smtp_session::handle_rset() {
    reset_transaction();
    reply(250, "OK");
}

#ifdef NEFORCE_STANDARD_20

void smtp_session::queue_response(const int code, const string_view message) {
    string clean;
    clean.reserve(message.size());
    for (const char c: message) {
        if (c != '\r' && c != '\n') {
            clean += c;
        }
    }
    pending_output_ += to_string(code);
    pending_output_ += ' ';
    pending_output_ += clean;
    pending_output_ += "\r\n";
}

task<result<void>> smtp_session::flush_output(cancellation_slot slot) {
    if (pending_output_.empty()) {
        co_return result<void>{};
    }
    if (ctx_ == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    const string batch = move(pending_output_);
    pending_output_.clear();
    const auto sent = co_await async_send_all(*ctx_, batch.view(), slot);
    if (!sent) {
        co_return unexpected(sent.error());
    }
    co_return result<void>{};
}

task<result<void>> smtp_session::run_async(cancellation_slot slot) {
    reactor* ctx = co_await _NEFORCE inner::current_reactor{};
    if (ctx == nullptr) {
        ctx = ctx_;
    }
    if (ctx == nullptr) {
        close();
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    ctx_ = ctx;
    async_reply_scope reply_guard{async_mode_};
    session_close_scope close_guard{*this};

    reply(220, (config_.hostname + " ESMTP NeForce").view());
    auto greeting = co_await flush_output(slot);
    if (!greeting) {
        co_return unexpected(greeting.error());
    }

    while (true) {
        auto line = co_await async_read_line(*ctx, slot, config_.max_command_line);
        if (!line) {
            if (line.error() == errc::connection_reset) {
                co_return result<void>{};
            }
            co_return unexpected(line.error());
        }
        auto keep = co_await async_handle_command(*line, slot);
        if (!keep) {
            co_return unexpected(keep.error());
        }
        if (!*keep) {
            co_return result<void>{};
        }
    }
}

task<result<bool>> smtp_session::async_handle_command(const string& line, cancellation_slot slot) {
    const size_t space = line.find(' ');
    const string verb = (space == string::npos ? line : line.head(space)).uppercase();
    const string argument = space == string::npos ? string{} : line.tail(space + 1).trim();

    if (verb == "DATA") {
        auto outcome = co_await async_handle_data(slot);
        if (!outcome) {
            co_return unexpected(outcome.error());
        }
        co_return true;
    }
    if (verb == "BDAT") {
        auto outcome = co_await async_handle_bdat(argument, slot);
        if (!outcome) {
            co_return unexpected(outcome.error());
        }
        co_return true;
    }
    if (verb == "AUTH") {
        auto outcome = co_await async_handle_auth(argument, slot);
        if (!outcome) {
            co_return unexpected(outcome.error());
        }
        co_return true;
    }
    if (verb == "STARTTLS") {
        auto outcome = co_await async_handle_starttls(slot);
        if (!outcome) {
            co_return unexpected(outcome.error());
        }
        co_return true;
    }

    const bool keep = handle_command(line);
    auto flushed = co_await flush_output(slot);
    if (!flushed) {
        co_return unexpected(flushed.error());
    }
    co_return keep;
}

task<result<void>> smtp_session::async_handle_starttls(cancellation_slot slot) {
    if (tls_ctx_ == nullptr) {
        reply_enhanced(454, "4.7.0", "TLS not available");
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }
    if (tls_active_) {
        reply_enhanced(503, "5.5.1", "TLS already active");
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }
    reply(220, "Ready to start TLS");
    auto flushed = co_await flush_output(slot);
    if (!flushed) {
        co_return unexpected(flushed.error());
    }
    try {
        prepare_server_tls(*tls_ctx_);
    } catch (const exception&) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const auto accepted = co_await async_accept_tls(slot);
    if (!accepted) {
        co_return unexpected(accepted.error());
    }
    if (config_.require_client_certificate && !verify_peer()) {
        co_return unexpected(make_error_code(errc::permission_denied));
    }
    helo_domain_.clear();
    authenticated_ = false;
    reset_transaction();
    co_return result<void>{};
}

task<result<void>> smtp_session::async_handle_data(cancellation_slot slot) {
    if (!mail_from_set_ || transaction_.recipients.empty()) {
        reply_enhanced(503, "5.5.1", "Need MAIL and RCPT before DATA");
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }
    reply(354, "End data with <CR><LF>.<CR><LF>");
    auto flushed = co_await flush_output(slot);
    if (!flushed) {
        co_return unexpected(flushed.error());
    }
    transaction_.data.clear();
    too_large_ = false;
    while (true) {
        auto line = co_await async_read_line(*ctx_, slot, config_.max_data_line);
        if (!line) {
            co_return unexpected(line.error());
        }
        if (*line == ".") {
            break;
        }
        string content = *line;
        if (!content.empty() && content[0] == '.') {
            content = content.tail(1);
        }
        if (transaction_.data.size() + content.size() + 2 > config_.max_message_size.bytes()) {
            too_large_ = true;
            continue;
        }
        transaction_.data += content;
        transaction_.data += "\r\n";
    }
    finish_message();
    auto delivered = co_await flush_output(slot);
    co_return delivered;
}

task<result<void>> smtp_session::async_handle_bdat(const string& argument, cancellation_slot slot) {
    if (!config_.enable_chunking) {
        reply_enhanced(502, "5.5.1", "CHUNKING is not enabled");
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }
    if (!mail_from_set_ || transaction_.recipients.empty()) {
        reply_enhanced(503, "5.5.1", "Need MAIL and RCPT before BDAT");
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }
    const size_t space = argument.find(' ');
    const string size_text = (space == string::npos ? string(argument) : argument.head(space)).trim();
    const bool last = space != string::npos && argument.tail(space + 1).lowercase().contains("last");
    if (size_text.empty()) {
        reply_enhanced(501, "5.5.4", "BDAT requires a chunk size");
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }
    byte_size size;
    for (const char c: size_text) {
        if (c < '0' || c > '9') {
            reply_enhanced(501, "5.5.4", "Invalid BDAT chunk size");
            auto flushed = co_await flush_output(slot);
            co_return flushed;
        }
        size = size * 10 + static_cast<uint64_t>(c - '0');
        if (size > config_.max_message_size + 1) {
            break;
        }
    }
    const bool over_limit =
            size > config_.max_message_size || transaction_.data.size() + size > config_.max_message_size;
    if (over_limit) {
        too_large_ = true;
    }
    uint64_t remaining = size.bytes();
    while (remaining > 0) {
        const size_t chunk = static_cast<size_t>(min<uint64_t>(remaining, 8192));
        const auto block = co_await async_read_exact(chunk, slot);
        if (!block) {
            co_return unexpected(block.error());
        }
        if (!over_limit && !too_large_) {
            transaction_.data.append(reinterpret_cast<const char*>(block->data()), block->size());
        }
        remaining -= chunk;
    }
    if (last) {
        finish_message();
    } else {
        reply(250, "BDAT chunk accepted");
    }
    auto flushed = co_await flush_output(slot);
    co_return flushed;
}

task<result<void>> smtp_session::async_handle_auth(const string& argument, cancellation_slot slot) {
    if (!authenticator_ && !scram_provider_ && !oauth_validator_) {
        reply_enhanced(503, "5.5.1", "Authentication not available");
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }
    if (!tls_active_ && !config_.allow_plaintext_auth) {
        reply_enhanced(538, "5.7.11", "Encryption required for requested authentication mechanism");
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }
    const size_t space = argument.find(' ');
    const string mechanism = (space == string::npos ? argument : argument.head(space)).uppercase();
    string initial = space == string::npos ? string{} : argument.tail(space + 1).trim();

    if (mechanism == "SCRAM-SHA-256") {
        if (!scram_provider_) {
            reply_enhanced(504, "5.5.4", "Unrecognized authentication mechanism");
            auto flushed = co_await flush_output(slot);
            co_return flushed;
        }
        reset_scram();
        if (initial.empty()) {
            reply(334, "");
            auto prompt = co_await flush_output(slot);
            if (!prompt) {
                co_return unexpected(prompt.error());
            }
            auto line = co_await async_read_line(*ctx_, slot, config_.max_command_line);
            if (!line) {
                co_return unexpected(line.error());
            }
            initial = line->trim();
        }
        string challenge;
        int code = 0;
        string text;
        if (!scram_begin(initial, challenge, code, text)) {
            reply(code, text.view());
            auto flushed = co_await flush_output(slot);
            co_return flushed;
        }
        reply(334, challenge.view());
        auto prompt = co_await flush_output(slot);
        if (!prompt) {
            co_return unexpected(prompt.error());
        }
        auto line = co_await async_read_line(*ctx_, slot, config_.max_command_line);
        if (!line) {
            co_return unexpected(line.error());
        }
        string success;
        if (!scram_finish(line->trim(), success, code, text)) {
            reply(code, text.view());
            auto flushed = co_await flush_output(slot);
            co_return flushed;
        }
        authenticated_ = true;
        reply(235, success.view());
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }
    if (mechanism == "OAUTHBEARER" || mechanism == "XOAUTH2") {
        if (!oauth_validator_) {
            reply_enhanced(504, "5.5.4", "Unrecognized authentication mechanism");
            auto flushed = co_await flush_output(slot);
            co_return flushed;
        }
        if (initial.empty()) {
            reply(334, "");
            auto prompt = co_await flush_output(slot);
            if (!prompt) {
                co_return unexpected(prompt.error());
            }
            auto line = co_await async_read_line(*ctx_, slot, config_.max_command_line);
            if (!line) {
                co_return unexpected(line.error());
            }
            initial = line->trim();
        }
        string decoded;
        string username;
        string token;
        if (!decode_base64_payload(initial, decoded) || !parse_oauth_credentials(mechanism, decoded, username, token)) {
            reply_enhanced(501, "5.5.2", "Invalid AUTH payload");
            auto flushed = co_await flush_output(slot);
            co_return flushed;
        }
        if (oauth_validator_(username.view(), token.view())) {
            authenticated_ = true;
            reply(235, "Authentication successful");
        } else {
            notify_auth_failure();
            reply_enhanced(535, "5.7.8", "Authentication credentials invalid");
        }
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }
    if (!authenticator_) {
        reply_enhanced(503, "5.5.1", "Authentication not available");
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }

    string username;
    string password;
    const auto decode_plain = [&username, &password](const string& encoded) {
        string decoded;
        if (!decode_base64_payload(encoded, decoded)) {
            return false;
        }
        const size_t first = decoded.find('\0');
        const size_t second = first == string::npos ? string::npos : decoded.find('\0', first + 1);
        if (first == string::npos || second == string::npos) {
            return false;
        }
        username = decoded.view(first + 1, second - first - 1);
        password = decoded.tail(second + 1);
        return true;
    };

    if (mechanism == "PLAIN") {
        if (initial.empty()) {
            reply(334, "");
            auto challenge = co_await flush_output(slot);
            if (!challenge) {
                co_return unexpected(challenge.error());
            }
            auto line = co_await async_read_line(*ctx_, slot, config_.max_command_line);
            if (!line) {
                co_return unexpected(line.error());
            }
            initial = line->trim();
        }
        if (!decode_plain(initial)) {
            reply_enhanced(501, "5.5.2", "Invalid AUTH PLAIN payload");
            auto flushed = co_await flush_output(slot);
            co_return flushed;
        }
    } else if (mechanism == "LOGIN") {
        reply(334, base64_encode("Username:").view());
        auto username_prompt = co_await flush_output(slot);
        if (!username_prompt) {
            co_return unexpected(username_prompt.error());
        }
        auto line = co_await async_read_line(*ctx_, slot, config_.max_command_line);
        if (!line) {
            co_return unexpected(line.error());
        }
        if (!decode_base64_payload(line->trim(), username)) {
            reply_enhanced(501, "5.5.2", "Invalid AUTH LOGIN payload");
            auto flushed = co_await flush_output(slot);
            co_return flushed;
        }
        reply(334, base64_encode("Password:").view());
        auto password_prompt = co_await flush_output(slot);
        if (!password_prompt) {
            co_return unexpected(password_prompt.error());
        }
        line = co_await async_read_line(*ctx_, slot, config_.max_command_line);
        if (!line) {
            co_return unexpected(line.error());
        }
        if (!decode_base64_payload(line->trim(), password)) {
            reply_enhanced(501, "5.5.2", "Invalid AUTH LOGIN payload");
            auto flushed = co_await flush_output(slot);
            co_return flushed;
        }
    } else {
        reply_enhanced(504, "5.5.4", "Unrecognized authentication mechanism");
        auto flushed = co_await flush_output(slot);
        co_return flushed;
    }

    if (authenticator_(username.view(), password.view())) {
        authenticated_ = true;
        reply(235, "Authentication successful");
    } else {
        notify_auth_failure();
        reply_enhanced(535, "5.7.8", "Authentication credentials invalid");
    }
    auto flushed = co_await flush_output(slot);
    co_return flushed;
}

#endif

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
