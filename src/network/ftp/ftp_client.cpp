#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/ftp/ftp_client.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

namespace {
#ifdef NEFORCE_PLATFORM_WINDOWS
    constexpr bool native_newline_is_crlf = true;
#else
    constexpr bool native_newline_is_crlf = false;
#endif

    string response_error(const char* operation, const ftp_response& response) {
        return string{operation} + " failed, server replied " + to_string(response.code) + " " + response.message;
    }

    bool contains_control_character(const string_view text) noexcept {
        for (size_t i = 0; i < text.size(); ++i) {
            const auto byte = static_cast<unsigned char>(text[i]);
            if (byte < 0x20 || byte == 0x7F) {
                return true;
            }
        }
        return false;
    }
} // namespace


ftp_client::ftp_client() = default;

ftp_client::ftp_client(ftp_client&& other) noexcept = default;

ftp_client& ftp_client::operator=(ftp_client&& other) noexcept = default;

ftp_client::~ftp_client() {
    if (!connected_) {
        return;
    }
    try {
        disconnect();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
}

void ftp_client::set_config(config cfg) noexcept { config_ = cfg; }

const ftp_client::config& ftp_client::get_config() const noexcept { return config_; }

ftp_response ftp_client::send_command_once(const string& cmd) {
    for (size_t i = 0; i < cmd.size(); ++i) {
        const auto byte = static_cast<unsigned char>(cmd[i]);
        if (byte < 0x20 || byte == 0x7F) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP command must not contain control characters"));
        }
    }

    const string full = cmd + "\r\n";
    size_t sent = 0;
    while (sent < full.size()) {
        const ssize_t n = ctrl_send(full.data() + sent, full.size() - sent);
        if (n <= 0) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP control channel send failed"));
        }
        sent += static_cast<size_t>(n);
    }
    return read_response();
}

ftp_response ftp_client::send_command(const string& cmd) {
    auto response = send_command_once(cmd);
    if (response.code == static_cast<int>(ftp_reply_code::need_account) && !account_.empty()) {
        const auto account_response = send_command_once("ACCT " + account_);
        if (account_response.code != static_cast<int>(ftp_reply_code::user_logged_in) &&
            account_response.code != static_cast<int>(ftp_reply_code::command_not_implemented)) {
            const string err = response_error("ACCT", account_response);
            NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
        }
        response = send_command_once(cmd);
    }
    return response;
}

void ftp_client::expect_code(const int expected, const string& cmd) {
    const auto resp = send_command(cmd);
    if (resp.code != expected) {
        const string err = response_error(cmd.data(), resp);
        NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
    }
}

void ftp_client::open_and_connect(const ip_address& addr) {
    tcp_socket::open(addr.address_family());
    ignore = set_receive_timeout(config_.control_timeout);
    ignore = set_send_timeout(config_.control_timeout);
    if (!tcp_socket::connect(addr, config_.connect_timeout)) {
        close();
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to connect to FTP server"));
    }
    clear_buffer();
}

void ftp_client::do_ctrl_tls_handshake(const ssl_context& ctx) {
    prepare_client_tls(ctx, sni_host_);
    connect_tls();
    tls_established_ = true;
    ctrl_session_ = export_tls_session();
}

void ftp_client::do_post_connect() {
    const auto greeting = read_response();
    if (greeting.code != 220) {
        close();
        const string err = response_error("FTP greeting", greeting);
        NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
    }
    connected_ = true;
}

void ftp_client::reset_state() noexcept {
    connected_ = false;
    tls_established_ = false;
    account_.clear();
    ctrl_session_.reset();
    reset_tls();
    clear_buffer();
    features_.clear();
    features_known_ = false;
    last_data_session_reused_ = false;
}

void ftp_client::connect(const ip_address& addr, const tls_mode mode, ssl_context* ctx, const string& sni_hostname) {
    if (!addr.is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid FTP server address"));
    }
    if (mode != tls_mode::none && ctx == nullptr) {
        NEFORCE_THROW_EXCEPTION(value_exception("ssl_context required for FTPS"));
    }

    reset_state();
    close();
    tls_mode_ = mode;
    sni_host_ = sni_hostname;
    ssl_ctx_ = ctx;

    try {
        open_and_connect(addr);
        if (mode == tls_mode::implicit) {
            do_ctrl_tls_handshake(*ctx);
            clear_buffer();
        }
        do_post_connect();
        if (mode == tls_mode::explicit_) {
            expect_code(static_cast<int>(ftp_reply_code::security_mechanism_accepted), "AUTH TLS");
            do_ctrl_tls_handshake(*ctx);
            clear_buffer();
        }
    } catch (...) {
        reset_state();
        close();
        throw;
    }
}

void ftp_client::connect(const string& hostname, const ports port, const tls_mode mode, dns::dns_resolver* dns,
                         ssl_context* ctx, const string& sni) {
    if (hostname.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("FTP hostname cannot be empty"));
    }

    server_host_ = hostname;
    server_port_ = port;

    const auto direct = ip_address::parse(hostname, port);
    if (direct) {
        connect(*direct, mode, ctx, sni.empty() ? hostname : sni);
        return;
    }

    optional<dns::dns_resolver> local_dns;
    dns::dns_resolver* resolver = dns;
    if (resolver == nullptr) {
        local_dns.emplace();
        resolver = &(*local_dns);
    }

    const auto addresses = resolver->resolve_host(hostname.view(), port);
    if (addresses.empty()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("DNS resolution failed for FTP host"));
    }

    for (const auto& address: addresses) {
        try {
            connect(address, mode, ctx, sni.empty() ? hostname : sni);
            return;
        } catch (...) {
            reset_state();
            close();
        }
    }

    NEFORCE_THROW_EXCEPTION(socket_exception("Failed to connect to any resolved address for FTP host"));
}

ftp_client::tls_info ftp_client::upgrade_tls(ssl_context& ctx, const string& sni_hostname) {
    if (!is_connected()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Not connected to FTP server"));
    }
    if (tls_active_) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("TLS already active on control channel"));
    }

    expect_code(static_cast<int>(ftp_reply_code::security_mechanism_accepted), "AUTH TLS");
    sni_host_ = sni_hostname;
    do_ctrl_tls_handshake(ctx);
    tls_mode_ = tls_mode::explicit_;
    clear_buffer();
    return get_tls_info();
}

void ftp_client::disconnect() {
    if (is_open()) {
        try {
            ignore = send_command("QUIT");
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
            // ignore
        }
    }
    connected_ = false;
    reset_state();
    close();
}

void ftp_client::login(const string& username, const string& password, const string& account) {
    if (!is_connected()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Not connected to FTP server"));
    }

    account_ = account;
    const auto user_resp = send_command_once("USER " + username);
    int code = user_resp.code;
    auto last_message = user_resp.message;

    if (code == static_cast<int>(ftp_reply_code::need_password)) {
        const auto pass_resp = send_command_once("PASS " + password);
        code = pass_resp.code;
        last_message = pass_resp.message;
    }

    if (code == static_cast<int>(ftp_reply_code::need_account)) {
        if (account.empty()) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP server requires an account, but none was provided"));
        }
        const auto acct_resp = send_command_once("ACCT " + account);
        code = acct_resp.code;
        last_message = acct_resp.message;
    }

    if (code != static_cast<int>(ftp_reply_code::user_logged_in) &&
        code != static_cast<int>(ftp_reply_code::command_not_implemented)) {
        const string err = "FTP login failed, server replied " + to_string(code) + " " + last_message;
        NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
    }

    set_transfer_mode(transfer_mode::binary);
}

void ftp_client::login_anonymous() { login("anonymous", "anonymous@"); }

void ftp_client::set_transfer_mode(const transfer_mode mode) {
    if (mode == transfer_mode::ebcdic) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("EBCDIC transfer mode is not implemented"));
    }
    const char* command = mode == transfer_mode::binary ? "TYPE I" : "TYPE A";
    expect_code(static_cast<int>(ftp_reply_code::command_ok), command);
    transfer_mode_ = mode;
}

void ftp_client::set_data_connection_mode(data_connection_mode mode) noexcept { data_mode_ = mode; }

void ftp_client::set_data_protection(const data_protection level) {
    if (!tls_established_ || ssl_ctx_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("TLS is not configured"));
    }
    expect_code(static_cast<int>(ftp_reply_code::command_ok), "PBSZ 0");
    expect_code(static_cast<int>(ftp_reply_code::command_ok), level == data_protection::private_ ? "PROT P" : "PROT C");
    data_tls_ = level == data_protection::private_;
}

void ftp_client::set_utf8(const bool enable) {
    expect_code(static_cast<int>(ftp_reply_code::command_ok), enable ? "OPTS UTF8 ON" : "OPTS UTF8 OFF");
}

void ftp_client::clear_command_channel() {
    if (!is_connected()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Not connected to FTP server"));
    }
    if (!tls_active_) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("TLS not active on control channel"));
    }

    expect_code(static_cast<int>(ftp_reply_code::command_ok), "CCC");
    drop_control_tls();
    tls_mode_ = tls_mode::none;
}

vector<string> ftp_client::feat() {
    const auto resp = send_command("FEAT");
    features_.clear();
    features_known_ = true;

    if (resp.code == static_cast<int>(ftp_reply_code::system_status)) {
        for (const auto& raw_line: resp.message.split_line()) {
            auto line = raw_line;
            line.trim_left();
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) {
                line = line.head(line.size() - 1);
            }
            if (line.empty()) {
                continue;
            }
            if (line.compare_ignore_case("Features:") == 0 || line.compare_ignore_case("End") == 0) {
                continue;
            }
            features_.push_back(string{line});
        }
    } else if (resp.code != static_cast<int>(ftp_reply_code::syntax_error) &&
               resp.code != static_cast<int>(ftp_reply_code::command_not_implemented_site)) {
        features_known_ = false;
        const string err = response_error("FEAT", resp);
        NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
    }

    return features_;
}

const vector<string>& ftp_client::features() const noexcept { return features_; }

bool ftp_client::supports_feature(const string_view name) const noexcept {
    if (!features_known_) {
        return false;
    }
    for (const auto& line: features_) {
        const auto view = line.view();
        const size_t space = view.find(' ');
        const auto feature_name = space == string_view::npos ? view : view.view(0, space);
        if (feature_name.compare_ignore_case(name) == 0) {
            return true;
        }
    }
    return false;
}

string ftp_client::syst() {
    const auto resp = send_command("SYST");
    if (resp.code != static_cast<int>(ftp_reply_code::system_type)) {
        const string err = response_error("SYST", resp);
        NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
    }
    return resp.message;
}

ftp_client::data_setup ftp_client::prepare_data_setup() {
    data_setup setup;
    const bool ipv6 = address_family() == ip_family::inet6;

    if (data_mode_ == data_connection_mode::passive) {
        optional<ports> data_port;
        if (ipv6) {
            const auto resp = send_command("EPSV");
            if (resp.code == static_cast<int>(ftp_reply_code::entering_extended_passive_mode)) {
                data_port = parse_epsv_port(resp.message.view());
            }
        } else {
            const auto resp = send_command("PASV");
            if (resp.code == static_cast<int>(ftp_reply_code::entering_passive_mode)) {
                data_port = parse_pasv_port(resp.message.view());
            }
            if (!data_port) {
                const auto epsv = send_command("EPSV");
                if (epsv.code == static_cast<int>(ftp_reply_code::entering_extended_passive_mode)) {
                    data_port = parse_epsv_port(epsv.message.view());
                }
            }
        }
        if (!data_port) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP server did not provide a valid passive-mode port"));
        }

        const auto remote = remote_endpoint();
        if (!remote) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("Failed to obtain FTP control connection peer address"));
        }
        const auto data_addr = ip_address::parse(remote->to_ip_string(), *data_port);
        if (!data_addr) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("Invalid passive-mode data address"));
        }

        tcp_socket sock;
        sock.open(remote->address_family());
        sock.set_receive_timeout(config_.data_timeout);
        sock.set_send_timeout(config_.data_timeout);
        if (!sock.connect(*data_addr, config_.connect_timeout)) {
            NEFORCE_THROW_EXCEPTION(socket_exception("Failed to open passive FTP data connection"));
        }
        setup.channel = ftp_data_channel(move(sock));
        return setup;
    }

    setup.listener.open(address_family());
    const auto local = local_endpoint();
    if (!local) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Failed to obtain FTP control connection local address"));
    }
    const ports data_port = setup.listener.local_port();
    if (data_port.value() == 0) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Failed to obtain active-mode listening port"));
    }

    const auto eprt = send_command("EPRT " + format_eprt_argument(*local, data_port));
    if (eprt.code != static_cast<int>(ftp_reply_code::command_ok) && !ipv6) {
        const auto port_resp = send_command("PORT " + format_port_argument(*local, data_port));
        if (port_resp.code != static_cast<int>(ftp_reply_code::command_ok)) {
            const string err = response_error("PORT/EPRT", port_resp);
            NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
        }
    } else if (eprt.code != static_cast<int>(ftp_reply_code::command_ok)) {
        const string err = response_error("EPRT", eprt);
        NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
    }

    setup.listen = true;
    return setup;
}

ftp_data_channel ftp_client::begin_transfer(const string& command) {
    data_setup setup;
    try {
        setup = prepare_data_setup();
        const auto resp = send_command(command);
        if (resp.code != static_cast<int>(ftp_reply_code::data_connection_open) &&
            resp.code != static_cast<int>(ftp_reply_code::file_status_ok)) {
            const string err = response_error(command.data(), resp);
            NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
        }
    } catch (...) {
        setup.channel.close();
        setup.listener.close();
        throw;
    }

    ftp_data_channel channel;
    if (setup.listen) {
        auto accepted = setup.listener.accept(config_.data_timeout);
        if (!accepted) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("Timed out waiting for active-mode FTP data connection"));
        }
        channel = move(*accepted);
    } else {
        channel = move(setup.channel);
    }

    if (data_tls_) {
        start_data_tls(channel);
    }
    return channel;
}

void ftp_client::start_data_tls(ftp_data_channel& channel) {
    if (ssl_ctx_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(value_exception("ssl_context required for data channel TLS"));
    }

    try {
        channel.start_tls_client(*ssl_ctx_, sni_host_, ctrl_session_);
    } catch (...) {
        channel.close();
        throw;
    }

    last_data_session_reused_ = channel.session_reused();
    if (config_.require_tls_session_reuse && !last_data_session_reused_) {
        channel.close();
        NEFORCE_THROW_EXCEPTION(ftp_exception("FTP data channel did not reuse the control TLS session"));
    }
}

void ftp_client::finish_transfer(const string& command) {
    const auto resp = read_response();
    if (resp.code == static_cast<int>(ftp_reply_code::closing_data_connection) ||
        resp.code == static_cast<int>(ftp_reply_code::file_action_ok)) {
        return;
    }
    const string err = response_error(command.data(), resp);
    NEFORCE_THROW_EXCEPTION(ftp_exception(err));
}

string ftp_client::pwd() {
    const auto resp = send_command("PWD");
    if (resp.code != static_cast<int>(ftp_reply_code::pathname_created)) {
        const string err = response_error("PWD", resp);
        NEFORCE_THROW_EXCEPTION(ftp_exception(err));
    }
    return parse_pwd_path(resp.message.view());
}

void ftp_client::cwd(const string& path) {
    expect_code(static_cast<int>(ftp_reply_code::file_action_ok), "CWD " + path);
}

void ftp_client::cdup() { expect_code(static_cast<int>(ftp_reply_code::file_action_ok), "CDUP"); }

void ftp_client::mkdir(const string& path) {
    expect_code(static_cast<int>(ftp_reply_code::pathname_created), "MKD " + path);
}

void ftp_client::rmdir(const string& path) {
    expect_code(static_cast<int>(ftp_reply_code::file_action_ok), "RMD " + path);
}

vector<ftp_client::entry> ftp_client::list(const string& path) {
    const string command = path.empty() ? "LIST" : "LIST " + path;
    auto channel = begin_transfer(command);
    const auto raw = channel.read_all(config_.max_download_size);
    channel.close();
    finish_transfer("LIST");

    const string_view data = raw.empty() ? string_view{} : string_view(raw.data(), raw.size());
    return parse_list(data);
}

vector<string> ftp_client::nlst(const string& path) {
    const string command = path.empty() ? "NLST" : "NLST " + path;
    auto channel = begin_transfer(command);
    const auto raw = channel.read_all(config_.max_download_size);
    channel.close();
    finish_transfer("NLST");

    const string_view data = raw.empty() ? string_view{} : string_view(raw.data(), raw.size());
    return parse_nlst(data);
}

vector<ftp_client::entry> ftp_client::mlsd(const string& path) {
    const string command = path.empty() ? "MLSD" : "MLSD " + path;
    auto channel = begin_transfer(command);
    const auto raw = channel.read_all(config_.max_download_size);
    channel.close();
    finish_transfer("MLSD");

    vector<entry> entries;
    const string data = raw.empty() ? string{} : string(raw.data(), raw.size());
    for (const auto& line: data.split_line()) {
        if (line.empty()) {
            continue;
        }
        auto entry = parse_mlsx_line(line.view());
        if (!entry.name.empty()) {
            entries.push_back(move(entry));
        }
    }
    return entries;
}

ftp_client::entry ftp_client::mlst(const string& path) {
    const auto resp = send_command("MLST " + path);
    if (resp.code != static_cast<int>(ftp_reply_code::file_action_ok)) {
        const string err = response_error("MLST", resp);
        NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
    }
    const auto entry = parse_mlst_response(resp);
    if (entry.name.empty()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("MLST response did not contain a fact line"));
    }
    return entry;
}

uint64_t ftp_client::file_size(const string& remote_path) {
    if (is_ascii()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("SIZE requires binary transfer mode (TYPE I)"));
    }
    const auto resp = send_command("SIZE " + remote_path);
    if (resp.code != static_cast<int>(ftp_reply_code::file_status)) {
        const string err = response_error("SIZE", resp);
        NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
    }
    uint64_t size = 0;
    try {
        size = to_uint64(resp.message.view());
    } catch (...) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("SIZE response is not a valid byte count"));
    }
    return size;
}

string ftp_client::modified_time(const string& remote_path) {
    const auto resp = send_command("MDTM " + remote_path);
    if (resp.code != static_cast<int>(ftp_reply_code::file_status)) {
        const string err = response_error("MDTM", resp);
        NEFORCE_THROW_EXCEPTION(ftp_exception(err.data()));
    }
    return resp.message;
}

void ftp_client::rename(const string& from, const string& to) {
    expect_code(static_cast<int>(ftp_reply_code::need_file_action_info), "RNFR " + from);
    expect_code(static_cast<int>(ftp_reply_code::file_action_ok), "RNTO " + to);
}

void ftp_client::remove(const string& remote_path) {
    expect_code(static_cast<int>(ftp_reply_code::file_action_ok), "DELE " + remote_path);
}

vector<char> ftp_client::download(const string& remote_path) { return download_impl(remote_path, 0); }

vector<char> ftp_client::download_resume(const string& remote_path, const uint64_t offset) {
    return download_impl(remote_path, offset);
}

void ftp_client::upload(const string& remote_path, const char* data, const size_t len) {
    upload_impl(remote_path, data, len, 0, false);
}

void ftp_client::upload_resume(const string& remote_path, const char* data, const size_t len, const uint64_t offset) {
    upload_impl(remote_path, data, len, offset, false);
}

void ftp_client::append(const string& remote_path, const char* data, const size_t len) {
    upload_impl(remote_path, data, len, 0, true);
}

vector<char> ftp_client::download_impl(const string& remote_path, const uint64_t offset) {
    if (offset > 0) {
        if (is_ascii()) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("REST is only supported in binary transfer mode"));
        }
        expect_code(static_cast<int>(ftp_reply_code::need_file_action_info), "REST " + to_string(offset));
    }

    auto channel = begin_transfer("RETR " + remote_path);
    auto raw = channel.read_all(config_.max_download_size);
    channel.close();
    finish_transfer("RETR");

    if (!is_ascii()) {
        return raw;
    }

    const string_view data = raw.empty() ? string_view{} : string_view(raw.data(), raw.size());
    const string converted = netascii_to_local(data, native_newline_is_crlf);
    vector<char> result;
    result.reserve(converted.size());
    for (const char ch: converted) {
        result.push_back(ch);
    }
    return result;
}

void ftp_client::upload_impl(const string& remote_path, const char* data, const size_t len, const uint64_t offset,
                             const bool append_mode) {
    if (offset > 0) {
        if (is_ascii()) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("REST is only supported in binary transfer mode"));
        }
        expect_code(static_cast<int>(ftp_reply_code::need_file_action_info), "REST " + to_string(offset));
    }

    const string converted = is_ascii() ? local_to_netascii(string_view(data, len), native_newline_is_crlf) : string{};
    const string_view payload = is_ascii() ? converted.view() : string_view(data, len);

    auto channel = begin_transfer((append_mode ? "APPE " : "STOR ") + remote_path);
    channel.write_all(payload);
    channel.close();
    finish_transfer(append_mode ? "APPE" : "STOR");
}

void ftp_client::noop() { expect_code(static_cast<int>(ftp_reply_code::command_ok), "NOOP"); }

bool ftp_client::is_connected() const noexcept { return connected_ && is_open(); }

ftp_client::tls_info ftp_client::get_tls_info() const {
    ftp_tls_info info = ftp_socket::get_tls_info();
    info.data_channel = data_tls_;
    info.data_session_reused = last_data_session_reused_;
    return info;
}

bool ftp_client::is_ascii() const noexcept { return transfer_mode_ == transfer_mode::ascii; }

#ifdef NEFORCE_STANDARD_20

task<result<void>> ftp_client::async_do_ctrl_tls_handshake(const ssl_context& ctx, cancellation_slot slot) {
    auto* reactor_ctx = co_await _NEFORCE inner::current_reactor{};
    if (reactor_ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    try {
        prepare_client_tls(ctx, sni_host_);
        ctrl_ssl_.bind_reactor(*reactor_ctx);
    } catch (const exception&) {
        reset_tls();
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const auto handshake = co_await ctrl_ssl_.async_handshake(slot);
    if (!handshake) {
        reset_tls();
        co_return unexpected(handshake.error());
    }
    tls_active_ = true;
    tls_established_ = true;
    ctrl_session_ = export_tls_session();
    co_return result<void>{};
}

task<result<void>> ftp_client::async_do_post_connect(cancellation_slot slot) {
    const auto greeting = co_await async_read_response(slot);
    if (!greeting) {
        co_return unexpected(greeting.error());
    }
    if (greeting->code != 220) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    connected_ = true;
    co_return result<void>{};
}

task<result<void>> ftp_client::async_connect(const ip_address& addr, const tls_mode mode, ssl_context* ctx,
                                             const string& sni_hostname, cancellation_slot slot) {
    if (!addr.is_valid()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    if (mode != tls_mode::none && ctx == nullptr) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    reset_state();
    close();
    tls_mode_ = mode;
    sni_host_ = sni_hostname;
    ssl_ctx_ = ctx;

    try {
        open(addr.address_family());
        set_nonblocking(true);
    } catch (const system_exception& e) {
        reset_state();
        close();
        co_return unexpected(e.code());
    } catch (const exception&) {
        reset_state();
        close();
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    const auto connected = co_await tcp_socket::async_connect(addr, slot);
    if (!connected) {
        reset_state();
        close();
        co_return unexpected(connected.error());
    }

    if (mode == tls_mode::implicit) {
        const auto handshake = co_await async_do_ctrl_tls_handshake(*ctx, slot);
        if (!handshake) {
            reset_state();
            close();
            co_return unexpected(handshake.error());
        }
        clear_buffer();
    }

    const auto greeting = co_await async_do_post_connect(slot);
    if (!greeting) {
        reset_state();
        close();
        co_return unexpected(greeting.error());
    }

    if (mode == tls_mode::explicit_) {
        const auto accepted = co_await async_expect_code(static_cast<int>(ftp_reply_code::security_mechanism_accepted),
                                                         "AUTH TLS", slot);
        if (!accepted) {
            reset_state();
            close();
            co_return unexpected(accepted.error());
        }
        const auto handshake = co_await async_do_ctrl_tls_handshake(*ctx, slot);
        if (!handshake) {
            reset_state();
            close();
            co_return unexpected(handshake.error());
        }
        clear_buffer();
    }

    co_return result<void>{};
}

task<result<ftp_response>> ftp_client::async_send_command_once(string cmd, cancellation_slot slot) {
    if (contains_control_character(cmd.view())) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const string full = cmd + "\r\n";
    const auto written = co_await async_write_all(full.view(), slot);
    if (!written) {
        co_return unexpected(written.error());
    }
    co_return co_await async_read_response(slot);
}

task<result<ftp_response>> ftp_client::async_send_command(string cmd, cancellation_slot slot) {
    auto response = co_await async_send_command_once(cmd, slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    if (response->code == static_cast<int>(ftp_reply_code::need_account) && !account_.empty()) {
        const auto account_response = co_await async_send_command_once("ACCT " + account_, slot);
        if (!account_response) {
            co_return unexpected(account_response.error());
        }
        if (account_response->code != static_cast<int>(ftp_reply_code::user_logged_in) &&
            account_response->code != static_cast<int>(ftp_reply_code::command_not_implemented)) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }
        response = co_await async_send_command_once(cmd, slot);
    }
    co_return response;
}

task<result<void>> ftp_client::async_expect_code(const int expected, string cmd, cancellation_slot slot) {
    const auto response = co_await async_send_command(cmd, slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    if (response->code != expected) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    co_return result<void>{};
}

task<result<void>> ftp_client::async_login(const string& username, const string& password, const string& account,
                                           cancellation_slot slot) {
    if (!is_connected()) {
        co_return unexpected(make_error_code(errc::not_connected));
    }
    account_ = account;

    auto response = co_await async_send_command_once("USER " + username, slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    int code = response->code;
    if (code == static_cast<int>(ftp_reply_code::need_password)) {
        response = co_await async_send_command_once("PASS " + password, slot);
        if (!response) {
            co_return unexpected(response.error());
        }
        code = response->code;
    }
    if (code == static_cast<int>(ftp_reply_code::need_account)) {
        if (account.empty()) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }
        response = co_await async_send_command_once("ACCT " + account, slot);
        if (!response) {
            co_return unexpected(response.error());
        }
        code = response->code;
    }
    if (code != static_cast<int>(ftp_reply_code::user_logged_in) &&
        code != static_cast<int>(ftp_reply_code::command_not_implemented)) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    co_return co_await async_set_transfer_mode(transfer_mode::binary, slot);
}

task<result<void>> ftp_client::async_disconnect(cancellation_slot slot) {
    if (is_open()) {
        const auto quit = co_await async_send_command_once("QUIT", slot);
        (void) quit;
    }
    connected_ = false;
    reset_state();
    close();
    co_return result<void>{};
}

task<result<void>> ftp_client::async_set_transfer_mode(const transfer_mode mode, cancellation_slot slot) {
    if (mode == transfer_mode::ebcdic) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const char* command = mode == transfer_mode::binary ? "TYPE I" : "TYPE A";
    const auto response = co_await async_expect_code(static_cast<int>(ftp_reply_code::command_ok), command, slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    transfer_mode_ = mode;
    co_return result<void>{};
}

task<result<void>> ftp_client::async_set_data_protection(const data_protection level, cancellation_slot slot) {
    if (!tls_established_ || ssl_ctx_ == nullptr) {
        co_return unexpected(make_error_code(errc::not_connected));
    }
    auto response = co_await async_expect_code(static_cast<int>(ftp_reply_code::command_ok), "PBSZ 0", slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    response = co_await async_expect_code(static_cast<int>(ftp_reply_code::command_ok),
                                          level == data_protection::private_ ? "PROT P" : "PROT C", slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    data_tls_ = level == data_protection::private_;
    co_return result<void>{};
}

task<result<void>> ftp_client::async_set_utf8(const bool enable, cancellation_slot slot) {
    return async_expect_code(static_cast<int>(ftp_reply_code::command_ok), enable ? "OPTS UTF8 ON" : "OPTS UTF8 OFF",
                             move(slot));
}

task<result<void>> ftp_client::async_clear_command_channel(cancellation_slot slot) {
    if (!is_connected()) {
        co_return unexpected(make_error_code(errc::not_connected));
    }
    if (!tls_active_) {
        co_return unexpected(make_error_code(errc::not_connected));
    }
    const auto response = co_await async_expect_code(static_cast<int>(ftp_reply_code::command_ok), "CCC", slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    if (auto* reactor_ctx = co_await _NEFORCE inner::current_reactor{};
        reactor_ctx != nullptr && ctrl_ssl_.is_valid()) {
        char discard[64]{};
        for (int attempt = 0; attempt < 4; ++attempt) {
            const auto readable = co_await reactor_ctx->async_wait(native_handle(), io_event::readable, slot);
            if (!readable) {
                break;
            }
            const auto consumed = co_await ctrl_ssl_.async_read_some(memory_view<char>(discard, sizeof(discard)), slot);
            if (!consumed || *consumed == 0) {
                break;
            }
        }
    }
    drop_control_tls();
    tls_mode_ = tls_mode::none;
    co_return result<void>{};
}

task<result<vector<string>>> ftp_client::async_feat(cancellation_slot slot) {
    const auto response = co_await async_send_command("FEAT", slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    features_.clear();
    features_known_ = true;
    if (response->code == static_cast<int>(ftp_reply_code::system_status)) {
        for (const auto& raw_line: response->message.split_line()) {
            auto line = raw_line;
            line.trim_left();
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) {
                line = line.head(line.size() - 1);
            }
            if (line.empty() || line.compare_ignore_case("Features:") == 0 || line.compare_ignore_case("End") == 0) {
                continue;
            }
            features_.push_back(string{line});
        }
    } else if (response->code != static_cast<int>(ftp_reply_code::syntax_error) &&
               response->code != static_cast<int>(ftp_reply_code::command_not_implemented_site)) {
        features_known_ = false;
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    co_return features_;
}

task<result<string>> ftp_client::async_syst(cancellation_slot slot) {
    const auto response = co_await async_send_command("SYST", slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    if (response->code != static_cast<int>(ftp_reply_code::system_type)) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    co_return response->message;
}

task<result<string>> ftp_client::async_pwd(cancellation_slot slot) {
    const auto response = co_await async_send_command("PWD", slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    if (response->code != static_cast<int>(ftp_reply_code::pathname_created)) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    try {
        co_return parse_pwd_path(response->message.view());
    } catch (const exception&) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
}

task<result<void>> ftp_client::async_cwd(const string& path, cancellation_slot slot) {
    return async_expect_code(static_cast<int>(ftp_reply_code::file_action_ok), "CWD " + path, move(slot));
}

task<result<void>> ftp_client::async_cdup(cancellation_slot slot) {
    return async_expect_code(static_cast<int>(ftp_reply_code::file_action_ok), "CDUP", move(slot));
}

task<result<void>> ftp_client::async_mkdir(const string& path, cancellation_slot slot) {
    return async_expect_code(static_cast<int>(ftp_reply_code::pathname_created), "MKD " + path, move(slot));
}

task<result<void>> ftp_client::async_rmdir(const string& path, cancellation_slot slot) {
    return async_expect_code(static_cast<int>(ftp_reply_code::file_action_ok), "RMD " + path, move(slot));
}

task<result<void>> ftp_client::async_rename(const string& from, const string& to, cancellation_slot slot) {
    auto response =
            co_await async_expect_code(static_cast<int>(ftp_reply_code::need_file_action_info), "RNFR " + from, slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    co_return co_await async_expect_code(static_cast<int>(ftp_reply_code::file_action_ok), "RNTO " + to, slot);
}

task<result<void>> ftp_client::async_remove(const string& remote_path, cancellation_slot slot) {
    return async_expect_code(static_cast<int>(ftp_reply_code::file_action_ok), "DELE " + remote_path, move(slot));
}

task<result<void>> ftp_client::async_noop(cancellation_slot slot) {
    return async_expect_code(static_cast<int>(ftp_reply_code::command_ok), "NOOP", move(slot));
}

task<result<uint64_t>> ftp_client::async_file_size(const string& remote_path, cancellation_slot slot) {
    if (is_ascii()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const auto response = co_await async_send_command("SIZE " + remote_path, slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    if (response->code != static_cast<int>(ftp_reply_code::file_status)) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    uint64_t value = 0;
    try {
        value = to_uint64(response->message.view());
    } catch (...) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    co_return value;
}

task<result<string>> ftp_client::async_modified_time(const string& remote_path, cancellation_slot slot) {
    const auto response = co_await async_send_command("MDTM " + remote_path, slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    if (response->code != static_cast<int>(ftp_reply_code::file_status)) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    co_return response->message;
}

task<result<ftp_client::data_setup>> ftp_client::async_prepare_data_setup(cancellation_slot slot) {
    data_setup setup;
    const bool ipv6 = address_family() == ip_family::inet6;

    if (data_mode_ == data_connection_mode::passive) {
        optional<ports> data_port;
        if (ipv6) {
            const auto response = co_await async_send_command("EPSV", slot);
            if (!response) {
                co_return unexpected(response.error());
            }
            if (response->code == static_cast<int>(ftp_reply_code::entering_extended_passive_mode)) {
                data_port = parse_epsv_port(response->message.view());
            }
        } else {
            const auto response = co_await async_send_command("PASV", slot);
            if (!response) {
                co_return unexpected(response.error());
            }
            if (response->code == static_cast<int>(ftp_reply_code::entering_passive_mode)) {
                data_port = parse_pasv_port(response->message.view());
            }
            if (!data_port) {
                const auto epsv = co_await async_send_command("EPSV", slot);
                if (!epsv) {
                    co_return unexpected(epsv.error());
                }
                if (epsv->code == static_cast<int>(ftp_reply_code::entering_extended_passive_mode)) {
                    data_port = parse_epsv_port(epsv->message.view());
                }
            }
        }
        if (!data_port) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }
        const auto remote = remote_endpoint();
        if (!remote) {
            co_return unexpected(make_error_code(errc::not_connected));
        }
        const auto data_addr = ip_address::parse(remote->to_ip_string(), *data_port);
        if (!data_addr) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }
        tcp_socket sock;
        sock.open(remote->address_family());
        sock.set_nonblocking(true);
        const auto connected = co_await sock.async_connect(*data_addr, slot);
        if (!connected) {
            co_return unexpected(connected.error());
        }
        setup.channel = ftp_data_channel(move(sock));
        co_return move(setup);
    }

    setup.listener.open(address_family());
    const auto local = local_endpoint();
    if (!local) {
        co_return unexpected(make_error_code(errc::not_connected));
    }
    const ports data_port = setup.listener.local_port();
    if (data_port.value() == 0) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    const auto eprt = co_await async_send_command("EPRT " + format_eprt_argument(*local, data_port), slot);
    if (!eprt) {
        co_return unexpected(eprt.error());
    }
    if (eprt->code != static_cast<int>(ftp_reply_code::command_ok) && !ipv6) {
        const auto port_response = co_await async_send_command("PORT " + format_port_argument(*local, data_port), slot);
        if (!port_response) {
            co_return unexpected(port_response.error());
        }
        if (port_response->code != static_cast<int>(ftp_reply_code::command_ok)) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }
    } else if (eprt->code != static_cast<int>(ftp_reply_code::command_ok)) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    setup.listen = true;
    co_return move(setup);
}

task<result<void>> ftp_client::async_start_data_tls(ftp_data_channel& channel, cancellation_slot slot) {
    if (ssl_ctx_ == nullptr) {
        co_return unexpected(make_error_code(errc::not_connected));
    }
    const auto handshake = co_await channel.async_start_tls_client(*ssl_ctx_, sni_host_, ctrl_session_, slot);
    if (!handshake) {
        channel.close();
        co_return unexpected(handshake.error());
    }
    last_data_session_reused_ = channel.session_reused();
    if (config_.require_tls_session_reuse && !last_data_session_reused_) {
        channel.close();
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    co_return result<void>{};
}

task<result<ftp_data_channel>> ftp_client::async_begin_transfer(string command, cancellation_slot slot) {
    auto prepared = co_await async_prepare_data_setup(slot);
    if (!prepared) {
        co_return unexpected(prepared.error());
    }
    data_setup setup = move(*prepared);

    const auto response = co_await async_send_command(command, slot);
    if (!response) {
        setup.channel.close();
        setup.listener.close();
        co_return unexpected(response.error());
    }
    if (response->code != static_cast<int>(ftp_reply_code::data_connection_open) &&
        response->code != static_cast<int>(ftp_reply_code::file_status_ok)) {
        setup.channel.close();
        setup.listener.close();
        co_return unexpected(make_error_code(errc::protocol_error));
    }

    ftp_data_channel channel;
    if (setup.listen) {
        auto accepted = co_await setup.listener.async_accept(slot);
        if (!accepted) {
            co_return unexpected(accepted.error());
        }
        channel = move(*accepted);
    } else {
        channel = move(setup.channel);
    }

    if (data_tls_) {
        const auto tls = co_await async_start_data_tls(channel, slot);
        if (!tls) {
            channel.close();
            co_return unexpected(tls.error());
        }
    }
    co_return move(channel);
}

task<result<void>> ftp_client::async_finish_transfer(cancellation_slot slot) {
    const auto response = co_await async_read_response(slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    if (response->code != static_cast<int>(ftp_reply_code::closing_data_connection) &&
        response->code != static_cast<int>(ftp_reply_code::file_action_ok)) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    co_return result<void>{};
}

task<result<vector<char>>> ftp_client::async_download_impl(string remote_path, const uint64_t offset,
                                                           cancellation_slot slot) {
    if (offset > 0) {
        if (is_ascii()) {
            co_return unexpected(make_error_code(errc::invalid_argument));
        }
        const auto rest = co_await async_expect_code(static_cast<int>(ftp_reply_code::need_file_action_info),
                                                     "REST " + to_string(offset), slot);
        if (!rest) {
            co_return unexpected(rest.error());
        }
    }

    auto channel = co_await async_begin_transfer("RETR " + remote_path, slot);
    if (!channel) {
        co_return unexpected(channel.error());
    }
    const auto raw = co_await channel->async_read_all(config_.max_download_size.bytes(), slot);
    channel->close();
    if (!raw) {
        co_return unexpected(raw.error());
    }
    const auto finished = co_await async_finish_transfer(slot);
    if (!finished) {
        co_return unexpected(finished.error());
    }
    if (!is_ascii()) {
        co_return *raw;
    }
    const string_view data = raw->empty() ? string_view{} : string_view(raw->data(), raw->size());
    const string converted = netascii_to_local(data, native_newline_is_crlf);
    vector<char> result;
    result.reserve(converted.size());
    for (const char ch: converted) {
        result.push_back(ch);
    }
    co_return result;
}

task<result<void>> ftp_client::async_upload_impl(string remote_path, const char* data, const size_t len,
                                                 const uint64_t offset, const bool append_mode,
                                                 cancellation_slot slot) {
    if (offset > 0) {
        if (is_ascii()) {
            co_return unexpected(make_error_code(errc::invalid_argument));
        }
        const auto rest = co_await async_expect_code(static_cast<int>(ftp_reply_code::need_file_action_info),
                                                     "REST " + to_string(offset), slot);
        if (!rest) {
            co_return unexpected(rest.error());
        }
    }

    const string converted = is_ascii() ? local_to_netascii(string_view(data, len), native_newline_is_crlf) : string{};
    const string_view payload = is_ascii() ? converted.view() : string_view(data, len);

    auto channel = co_await async_begin_transfer((append_mode ? "APPE " : "STOR ") + remote_path, slot);
    if (!channel) {
        co_return unexpected(channel.error());
    }
    const auto written = co_await channel->async_write_all(payload, slot);
    channel->close();
    if (!written) {
        co_return unexpected(written.error());
    }
    co_return co_await async_finish_transfer(slot);
}


task<result<vector<ftp_client::entry>>> ftp_client::async_list(const string& path, cancellation_slot slot) {
    const string command = path.empty() ? "LIST" : "LIST " + path;
    auto channel = co_await async_begin_transfer(command, slot);
    if (!channel) {
        co_return unexpected(channel.error());
    }
    const auto raw = co_await channel->async_read_all(config_.max_download_size.bytes(), slot);
    channel->close();
    if (!raw) {
        co_return unexpected(raw.error());
    }
    const auto finished = co_await async_finish_transfer(slot);
    if (!finished) {
        co_return unexpected(finished.error());
    }
    const string_view data = raw->empty() ? string_view{} : string_view(raw->data(), raw->size());
    co_return parse_list(data);
}

task<result<vector<string>>> ftp_client::async_nlst(const string& path, cancellation_slot slot) {
    const string command = path.empty() ? "NLST" : "NLST " + path;
    auto channel = co_await async_begin_transfer(command, slot);
    if (!channel) {
        co_return unexpected(channel.error());
    }
    const auto raw = co_await channel->async_read_all(config_.max_download_size.bytes(), slot);
    channel->close();
    if (!raw) {
        co_return unexpected(raw.error());
    }
    const auto finished = co_await async_finish_transfer(slot);
    if (!finished) {
        co_return unexpected(finished.error());
    }
    const string_view data = raw->empty() ? string_view{} : string_view(raw->data(), raw->size());
    co_return parse_nlst(data);
}

task<result<vector<ftp_client::entry>>> ftp_client::async_mlsd(const string& path, cancellation_slot slot) {
    const string command = path.empty() ? "MLSD" : "MLSD " + path;
    auto channel = co_await async_begin_transfer(command, slot);
    if (!channel) {
        co_return unexpected(channel.error());
    }
    const auto raw = co_await channel->async_read_all(config_.max_download_size.bytes(), slot);
    channel->close();
    if (!raw) {
        co_return unexpected(raw.error());
    }
    const auto finished = co_await async_finish_transfer(slot);
    if (!finished) {
        co_return unexpected(finished.error());
    }

    vector<entry> entries;
    const string data = raw->empty() ? string{} : string(raw->data(), raw->size());
    for (const auto& line: data.split_line()) {
        if (line.empty()) {
            continue;
        }
        auto item = parse_mlsx_line(line.view());
        if (!item.name.empty()) {
            entries.push_back(move(item));
        }
    }
    co_return entries;
}

task<result<ftp_client::entry>> ftp_client::async_mlst(const string& path, cancellation_slot slot) {
    const auto response = co_await async_send_command("MLST " + path, slot);
    if (!response) {
        co_return unexpected(response.error());
    }
    if (response->code != static_cast<int>(ftp_reply_code::file_action_ok)) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    auto item = parse_mlst_response(*response);
    if (item.name.empty()) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
    co_return item;
}

task<result<vector<char>>> ftp_client::async_download(const string& remote_path, cancellation_slot slot) {
    return async_download_impl(remote_path, 0, move(slot));
}

task<result<vector<char>>> ftp_client::async_download_resume(const string& remote_path, const uint64_t offset,
                                                             cancellation_slot slot) {
    return async_download_impl(remote_path, offset, move(slot));
}

task<result<void>> ftp_client::async_upload(const string& remote_path, const char* data, const size_t len,
                                            cancellation_slot slot) {
    return async_upload_impl(remote_path, data, len, 0, false, move(slot));
}

task<result<void>> ftp_client::async_upload_resume(const string& remote_path, const char* data, const size_t len,
                                                   const uint64_t offset, cancellation_slot slot) {
    return async_upload_impl(remote_path, data, len, offset, false, move(slot));
}

task<result<void>> ftp_client::async_append(const string& remote_path, const char* data, const size_t len,
                                            cancellation_slot slot) {
    return async_upload_impl(remote_path, data, len, 0, true, move(slot));
}

#endif

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
