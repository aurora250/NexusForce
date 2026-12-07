#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path_tree.hpp>
#include <NeForce/core/time/datetime.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/ftp/ftp_session.hpp>
#include <openssl/ssl.h>
NEFORCE_BEGIN_NAMESPACE__

NEFORCE_BEGIN_FTP__

namespace {
#ifdef NEFORCE_PLATFORM_WINDOWS
    constexpr bool native_newline_is_crlf = true;
#else
    constexpr bool native_newline_is_crlf = false;
#endif

    bool same_ip_address(const ip_address& lhs, const ip_address& rhs) {
        if (!lhs.is_valid() || !rhs.is_valid() || lhs.is_ipv4() != rhs.is_ipv4()) {
            return false;
        }
        return lhs.to_ip_string().compare_ignore_case(rhs.to_ip_string()) == 0;
    }

    string two_digits(const int value) { return (value < 10 ? "0" : "") + to_string(value); }

    string four_digits(const int value) {
        const string text = to_string(value);
        string result;
        for (size_t i = text.size(); i < 4; ++i) {
            result += '0';
        }
        return result + text;
    }

    string format_mdtm(const datetime& value) {
        return four_digits(static_cast<int>(value.year())) + two_digits(static_cast<int>(value.month())) +
               two_digits(static_cast<int>(value.day())) + two_digits(static_cast<int>(value.hours())) +
               two_digits(static_cast<int>(value.minutes())) + two_digits(static_cast<int>(value.seconds()));
    }

    string format_list_time(const datetime& value) {
        static const string months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        const int month = static_cast<int>(value.month());
        const int index = month >= 1 && month <= 12 ? month - 1 : 0;
        return months[index] + " " + two_digits(static_cast<int>(value.day())) + " " +
               two_digits(static_cast<int>(value.hours())) + ":" + two_digits(static_cast<int>(value.minutes()));
    }

    datetime entry_time(const path& value) {
        try {
            file handle{value, false, file_access::read, file_shared::share_read_write, file_creation::open_exist};
            if (handle.is_opened()) {
                return handle.info().last_write_time();
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
        }
        return datetime{};
    }

    uint64_t entry_size(const path& value, const bool directory) {
        if (directory) {
            return 0;
        }
        try {
            return filesystem::size(value).bytes();
        } catch (const exception&) {
            return 0;
        }
    }

    bool parse_uint64(const string_view text, uint64_t& value) {
        if (text.empty()) {
            return false;
        }
        uint64_t parsed = 0;
        for (size_t i = 0; i < text.size(); ++i) {
            if (!is_digit(text[i])) {
                return false;
            }
            parsed = parsed * 10 + static_cast<uint64_t>(text[i] - '0');
        }
        value = parsed;
        return true;
    }

    bool path_under_root(const string_view root, const string_view candidate) {
        string root_text{root};
        while (root_text.size() > 1 && root_text.back() == '/') {
            root_text.pop_back();
        }
#ifdef NEFORCE_PLATFORM_WINDOWS
        if (candidate.compare_ignore_case(root_text.view()) == 0) {
            return true;
        }
        const string prefix = root_text + "/";
        return candidate.size() > prefix.size() &&
               candidate.view(0, prefix.size()).compare_ignore_case(prefix.view()) == 0;
#else
        if (root_text == "/") {
            return candidate.starts_with("/");
        }
        return candidate == root_text || candidate.starts_with((root_text + "/").view());
#endif
    }

    string quote_path(const string_view value) {
        string result;
        result.reserve(value.size() + 2);
        result += '"';
        for (size_t i = 0; i < value.size(); ++i) {
            if (value[i] == '"') {
                result += '"';
            }
            result += value[i];
        }
        result += '"';
        return result;
    }

    bool write_all(file& handle, const string_view data) {
        size_t written = 0;
        while (written < data.size()) {
            const size_t count = handle.write(data.data() + written, data.size() - written);
            if (count == 0) {
                return false;
            }
            written += count;
        }
        return true;
    }
} // namespace


ftp_session::ftp_session(tcp_socket&& sock) :
ftp_socket(sock.release()) {}

ftp_session::~ftp_session() {
    if (ctrl_session_ != nullptr) {
        ssl_stream::free_session(ctrl_session_);
        ctrl_session_ = nullptr;
    }
}

ftp_session::ftp_session(ftp_session&& other) noexcept :
ftp_socket(move(other)),
config_(move(other.config_)),
passive_listener_(move(other.passive_listener_)),
ctrl_session_(other.ctrl_session_),
tls_ctx_(other.tls_ctx_),
authenticator_(move(other.authenticator_)),
last_data_session_reused_(other.last_data_session_reused_),
authenticated_(other.authenticated_),
username_(move(other.username_)),
cwd_(move(other.cwd_)),
rename_from_path_(move(other.rename_from_path_)),
rename_pending_(other.rename_pending_),
restart_offset_(other.restart_offset_),
stou_counter_(other.stou_counter_),
utf8_enabled_(other.utf8_enabled_),
epsv_all_(other.epsv_all_),
explicit_tls_pending_(other.explicit_tls_pending_),
active_pending_(other.active_pending_),
active_extended_(other.active_extended_),
active_argument_(move(other.active_argument_)),
transfer_mode_(other.transfer_mode_) {
    other.ctrl_session_ = nullptr;
}

ftp_session& ftp_session::operator=(ftp_session&& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }
    if (ctrl_session_ != nullptr) {
        ssl_stream::free_session(ctrl_session_);
    }
    ftp_socket::operator=(move(other));
    config_ = move(other.config_);
    passive_listener_ = move(other.passive_listener_);
    ctrl_session_ = other.ctrl_session_;
    tls_ctx_ = other.tls_ctx_;
    authenticator_ = move(other.authenticator_);
    last_data_session_reused_ = other.last_data_session_reused_;
    authenticated_ = other.authenticated_;
    username_ = move(other.username_);
    cwd_ = move(other.cwd_);
    rename_from_path_ = move(other.rename_from_path_);
    rename_pending_ = other.rename_pending_;
    restart_offset_ = other.restart_offset_;
    stou_counter_ = other.stou_counter_;
    utf8_enabled_ = other.utf8_enabled_;
    epsv_all_ = other.epsv_all_;
    explicit_tls_pending_ = other.explicit_tls_pending_;
    active_pending_ = other.active_pending_;
    active_extended_ = other.active_extended_;
    active_argument_ = move(other.active_argument_);
    transfer_mode_ = other.transfer_mode_;
    other.ctrl_session_ = nullptr;
    return *this;
}

void ftp_session::set_config(config cfg) noexcept { config_ = move(cfg); }

const ftp_session::config& ftp_session::get_config() const noexcept { return config_; }

void ftp_session::set_authenticator(authenticator_handler auth) { authenticator_ = move(auth); }

void ftp_session::set_tls_context(const ssl_context& ctx) noexcept { tls_ctx_ = &ctx; }

void ftp_session::refresh_ctrl_session() noexcept {
    if (ctrl_session_ != nullptr) {
        ssl_stream::free_session(ctrl_session_);
        ctrl_session_ = nullptr;
    }
    ctrl_session_ = export_tls_session();
}

void ftp_session::run() {
    config_.root = server_root();
    if (!config_.root.exists() || !config_.root.is_directory()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("FTP root directory does not exist or is not a directory"));
    }
    utf8_enabled_ = config_.enable_utf8;
    reset_login_state();
    reply(static_cast<int>(ftp_reply_code::service_ready), config_.hostname + " FTP server ready");

    string line;
    while (true) {
        try {
            if (!ctrl_read_line(line)) {
                break;
            }
        } catch (const ftp_exception& e) {
            try {
                reply(static_cast<int>(ftp_reply_code::syntax_error), e.what());
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
            }
            break;
        }
        if (line.empty()) {
            try {
                reply(static_cast<int>(ftp_reply_code::syntax_error), "Empty command");
            } catch (const exception&) {
                break;
            }
            continue;
        }

        ftp_command command;
        try {
            command = ftp_command::parse(line.view());
        } catch (const exception& e) {
            try {
                reply(static_cast<int>(ftp_reply_code::syntax_error), e.what());
            } catch (const exception&) {
                break;
            }
            continue;
        }

        try {
            const bool keep_running = handle_command(command);
            if (explicit_tls_pending_) {
                explicit_tls_pending_ = false;
                if (tls_ctx_ == nullptr) {
                    NEFORCE_THROW_EXCEPTION(ftp_exception("TLS context is not configured"));
                }
                accept_tls(*tls_ctx_);
            }
            if (!keep_running) {
                break;
            }
        } catch (const ftp_exception& e) {
            try {
                reply(static_cast<int>(ftp_reply_code::file_unavailable), e.what());
            } catch (const exception&) {
                break;
            }
        } catch (const exception& e) {
            try {
                reply(static_cast<int>(ftp_reply_code::local_error), e.what());
            } catch (const exception&) {
                break;
            }
        }
    }
}

bool ftp_session::handle_command(const ftp_command& command) {
    const bool public_command = command.is("USER") || command.is("PASS") || command.is("ACCT") || command.is("FEAT") ||
                                command.is("SYST") || command.is("OPTS") || command.is("AUTH") || command.is("PBSZ") ||
                                command.is("PROT") || command.is("NOOP") || command.is("QUIT") || command.is("HELP") ||
                                command.is("REIN") || command.is("CLNT") || command.is("HOST") || command.is("ALLO");
    if (!public_command && !ensure_authenticated()) {
        return true;
    }

    if (command.is("USER")) {
        handle_user(command);
    } else if (command.is("PASS")) {
        handle_pass(command);
    } else if (command.is("ACCT")) {
        reply(authenticated_ ? 202 : 332, authenticated_ ? "ACCT not required" : "Need account for login");
    } else if (command.is("SYST")) {
        reply(static_cast<int>(ftp_reply_code::system_type), "UNIX Type: L8");
    } else if (command.is("FEAT")) {
        handle_feat();
    } else if (command.is("OPTS")) {
        if (command.argument.compare_ignore_case("UTF8 ON") == 0) {
            if (!config_.enable_utf8) {
                reply(502, "UTF8 is disabled");
            } else {
                utf8_enabled_ = true;
                reply(200, "UTF8 mode enabled");
            }
        } else if (command.argument.compare_ignore_case("UTF8 OFF") == 0) {
            utf8_enabled_ = false;
            reply(200, "UTF8 mode disabled");
        } else if (command.argument.starts_with("MLST")) {
            reply(200, "MLST options accepted");
        } else {
            reply(static_cast<int>(ftp_reply_code::syntax_error_parameters), "Unsupported OPTS parameter");
        }
    } else if (command.is("TYPE")) {
        handle_type(command);
    } else if (command.is("MODE")) {
        if (command.argument.compare_ignore_case("S") == 0) {
            reply(200, "Mode set to Stream");
        } else {
            reply(504, "Only stream mode is supported");
        }
    } else if (command.is("STRU")) {
        if (command.argument.compare_ignore_case("F") == 0) {
            reply(200, "Structure set to File");
        } else {
            reply(504, "Only file structure is supported");
        }
    } else if (command.is("PWD")) {
        handle_pwd();
    } else if (command.is("CWD")) {
        handle_cwd(command);
    } else if (command.is("CDUP")) {
        handle_cdup();
    } else if (command.is("MKD")) {
        handle_mkd(command);
    } else if (command.is("RMD")) {
        handle_rmd(command);
    } else if (command.is("DELE")) {
        handle_dele(command);
    } else if (command.is("RNFR")) {
        handle_rnfr(command);
    } else if (command.is("RNTO")) {
        handle_rnto(command);
    } else if (command.is("SIZE")) {
        handle_size(command);
    } else if (command.is("MDTM")) {
        handle_mdtm(command);
    } else if (command.is("REST")) {
        handle_rest(command);
    } else if (command.is("LIST")) {
        handle_list(command, false);
    } else if (command.is("NLST")) {
        handle_list(command, true);
    } else if (command.is("MLSD")) {
        handle_mlsd(command);
    } else if (command.is("MLST")) {
        handle_mlst(command);
    } else if (command.is("RETR")) {
        handle_retr(command);
    } else if (command.is("STOR")) {
        handle_stor(command, false);
    } else if (command.is("APPE")) {
        handle_stor(command, true);
    } else if (command.is("PASV")) {
        handle_pass_mode(command, false);
    } else if (command.is("EPSV")) {
        handle_pass_mode(command, true);
    } else if (command.is("PORT")) {
        handle_pass_mode(command, false);
    } else if (command.is("EPRT")) {
        handle_pass_mode(command, true);
    } else if (command.is("AUTH")) {
        handle_auth(command);
    } else if (command.is("PBSZ")) {
        reply(200, "PBSZ=0");
    } else if (command.is("PROT")) {
        if (command.argument.compare_ignore_case("P") == 0) {
            if (!tls_active_) {
                reply(534, "TLS required for PROT P");
            } else {
                data_tls_ = true;
                reply(200, "Data protection level set to Private");
            }
        } else if (command.argument.compare_ignore_case("C") == 0) {
            data_tls_ = false;
            reply(200, "Data protection level set to Clear");
        } else {
            reply(504, "Unsupported PROT level");
        }
    } else if (command.is("CCC")) {
        handle_ccc();
    } else if (command.is("ABOR")) {
        reply(225, "No transfer in progress");
    } else if (command.is("STAT")) {
        handle_stat(command);
    } else if (command.is("HELP")) {
        vector<string> lines{"Commands:", " USER PASS ACCT SYST FEAT OPTS TYPE MODE STRU PWD CWD CDUP",
                             " MKD RMD DELE RNFR RNTO SIZE MDTM REST LIST NLST MLSD MLST",
                             " RETR STOR APPE PASV EPSV PORT EPRT AUTH PBSZ PROT NOOP QUIT", "End"};
        reply_multiline(214, lines);
    } else if (command.is("REIN")) {
        reset_login_state();
        reply(220, "Service ready for new user");
    } else if (command.is("ALLO")) {
        reply(202, "ALLO is not required");
    } else if (command.is("CLNT")) {
        reply(200, "CLNT accepted");
    } else if (command.is("HOST")) {
        reply(504, "HOST is not supported");
    } else if (command.is("SITE")) {
        reply(502, "SITE is not supported");
    } else if (command.is("SMNT")) {
        reply(502, "SMNT is not supported");
    } else if (command.is("STOU")) {
        reply(502, "STOU is not supported");
    } else if (command.is("NOOP")) {
        reply(200, "NOOP okay");
    } else if (command.is("QUIT")) {
        reply(221, "Goodbye");
        return false;
    } else {
        reply(static_cast<int>(ftp_reply_code::command_not_implemented_site), "Command not implemented");
    }
    return true;
}

void ftp_session::handle_user(const ftp_command& command) {
    if (config_.require_tls && !tls_active_) {
        reply(534, "Policy requires TLS before login");
        return;
    }
    if (command.argument.empty()) {
        reply(static_cast<int>(ftp_reply_code::syntax_error_parameters), "USER requires a user name");
        return;
    }
    username_ = command.argument;
    authenticated_ = false;
    cwd_ = "/";
    reply(static_cast<int>(ftp_reply_code::need_password), "User name okay, need password");
}

void ftp_session::handle_pass(const ftp_command& command) {
    if (username_.empty()) {
        reply(static_cast<int>(ftp_reply_code::bad_command_sequence), "Send USER first");
        return;
    }
    if (config_.require_tls && !tls_active_) {
        reply(534, "Policy requires TLS before login");
        return;
    }
    if (config_.allow_anonymous && username_.compare_ignore_case("anonymous") == 0) {
        authenticated_ = true;
        reply(static_cast<int>(ftp_reply_code::user_logged_in), "Anonymous login okay");
        return;
    }
    if (authenticator_) {
        string reason = "Login incorrect";
        if (authenticator_(username_.view(), command.argument.view(), reason)) {
            authenticated_ = true;
            reply(static_cast<int>(ftp_reply_code::user_logged_in), "User logged in");
        } else {
            reply(static_cast<int>(ftp_reply_code::not_logged_in), reason.empty() ? "Login incorrect" : reason);
        }
        return;
    }
    reply(static_cast<int>(ftp_reply_code::not_logged_in), "Login incorrect");
}

void ftp_session::handle_type(const ftp_command& command) {
    if (command.argument.empty()) {
        reply(static_cast<int>(ftp_reply_code::syntax_error_parameters), "TYPE requires an argument");
        return;
    }
    const char type = command.argument[0];
    if (type == 'A' || type == 'a') {
        transfer_mode_ = transfer_mode::ascii;
        reply(200, "Type set to A");
    } else if (type == 'I' || type == 'i') {
        transfer_mode_ = transfer_mode::binary;
        reply(200, "Type set to I");
    } else {
        reply(504, "Unsupported TYPE");
    }
}

void ftp_session::handle_feat() {
    vector<string> lines{"Features:", " UTF8",        " SIZE", " MDTM", " MLST type*;size*;modify*;perm*;",
                         " MLSD",     " REST STREAM", " EPSV", " EPRT"};
    if (tls_ctx_ != nullptr) {
        lines.push_back(" AUTH TLS");
        lines.push_back(" PBSZ");
        lines.push_back(" PROT");
    }
    lines.push_back("End");
    reply_multiline(211, lines);
}

void ftp_session::handle_pwd() { reply(static_cast<int>(ftp_reply_code::pathname_created), quote_path(cwd_.view())); }

void ftp_session::handle_cwd(const ftp_command& command) {
    ignore = resolve_existing(command.argument.view(), true);
    cwd_ = virtual_path(command.argument.view());
    reply(static_cast<int>(ftp_reply_code::file_action_ok), "Directory changed");
}

void ftp_session::handle_cdup() {
    cwd_ = parent_virtual(cwd_.view());
    ignore = resolve_existing(cwd_.view(), true);
    reply(static_cast<int>(ftp_reply_code::file_action_ok), "Directory changed");
}

void ftp_session::handle_mkd(const ftp_command& command) {
    if (!ensure_writable()) {
        return;
    }
    const string target_virtual = virtual_path(command.argument.view());
    const path target = resolve_path(command.argument.view());
    if (target.exists()) {
        reply(550, "Directory already exists");
        return;
    }
    try {
        ignore = verify_parent_under_root(target);
    } catch (const exception&) {
        reply(550, "Parent directory is invalid");
        return;
    }
    if (!filesystem::create_directories(target)) {
        reply(550, "Cannot create directory");
        return;
    }
    reply(static_cast<int>(ftp_reply_code::pathname_created), quote_path(target_virtual.view()) + " created");
}

void ftp_session::handle_rmd(const ftp_command& command) {
    if (!ensure_writable()) {
        return;
    }
    const path target = resolve_existing(command.argument.view(), true);
    if (virtual_path(command.argument.view()) == "/") {
        reply(550, "Cannot remove the root directory");
        return;
    }
    if (!filesystem::remove_directory(target)) {
        reply(550, "Cannot remove directory (not empty or permission denied)");
        return;
    }
    reply(static_cast<int>(ftp_reply_code::file_action_ok), "Directory removed");
}

void ftp_session::handle_dele(const ftp_command& command) {
    if (!ensure_writable()) {
        return;
    }
    const path target = resolve_existing(command.argument.view(), false);
    if (!filesystem::remove(target)) {
        reply(550, "Cannot delete file");
        return;
    }
    reply(static_cast<int>(ftp_reply_code::file_action_ok), "File deleted");
}

void ftp_session::handle_rnfr(const ftp_command& command) {
    if (!ensure_writable()) {
        return;
    }
    if (virtual_path(command.argument.view()) == "/") {
        reply(550, "Cannot rename the root directory");
        return;
    }
    rename_from_path_ = resolve_any_existing(command.argument.view());
    rename_pending_ = true;
    reply(static_cast<int>(ftp_reply_code::need_file_action_info), "Ready for RNTO");
}

void ftp_session::handle_rnto(const ftp_command& command) {
    if (!ensure_writable()) {
        return;
    }
    if (!rename_pending_) {
        reply(static_cast<int>(ftp_reply_code::bad_command_sequence), "RNTO requires RNFR");
        return;
    }
    const path target = resolve_path(command.argument.view());
    try {
        ignore = verify_parent_under_root(target);
    } catch (const exception&) {
        reply(550, "Target parent directory is invalid");
        rename_pending_ = false;
        return;
    }
    if (!filesystem::rename(rename_from_path_, target)) {
        reply(550, "Rename failed");
        rename_pending_ = false;
        return;
    }
    rename_pending_ = false;
    reply(static_cast<int>(ftp_reply_code::file_action_ok), "Rename successful");
}

void ftp_session::handle_size(const ftp_command& command) {
    if (transfer_mode_ == transfer_mode::ascii) {
        reply(550, "SIZE requires binary transfer mode");
        return;
    }
    const path target = resolve_existing(command.argument.view(), false);
    reply(static_cast<int>(ftp_reply_code::file_status), to_string(entry_size(target, false)));
}

void ftp_session::handle_mdtm(const ftp_command& command) {
    const path target = resolve_existing(command.argument.view(), false);
    reply(static_cast<int>(ftp_reply_code::file_status), format_mdtm(entry_time(target)));
}

void ftp_session::handle_rest(const ftp_command& command) {
    if (transfer_mode_ == transfer_mode::ascii) {
        reply(550, "REST requires binary transfer mode");
        return;
    }
    uint64_t offset = 0;
    if (!parse_uint64(command.argument.view(), offset)) {
        reply(static_cast<int>(ftp_reply_code::syntax_error_parameters), "Invalid REST offset");
        return;
    }
    restart_offset_ = offset;
    reply(static_cast<int>(ftp_reply_code::need_file_action_info), "Restarting at " + to_string(offset));
}

void ftp_session::handle_list(const ftp_command& command, const bool names_only) {
    if (!passive_listener_ && !active_pending_) {
        reply(425, "Use PASV/EPSV/PORT/EPRT first");
        return;
    }
    const path target = resolve_existing(command.argument.view(), true);
    string payload;
    try {
        const path_tree tree = path_tree::scan(target, path_tree::scan_options{1, true});
        const auto root_node = tree.root();
        size_t count = 0;
        for (const auto& child: root_node->children()) {
            ++count;
            const string name{child->get_path().filename()};
            if (names_only) {
                payload += name + "\r\n";
                continue;
            }
            payload += list_line(name.view(), child->is_directory(),
                                 entry_size(child->get_path(), child->is_directory()), child->get_path());
        }
        if (!names_only) {
            payload = "total " + to_string(count) + "\r\n" + payload;
        }
    } catch (const exception&) {
        reply(550, "Cannot list directory");
        return;
    }

    reply(150, "Opening data connection for file list");
    try {
        ftp_data_channel channel = begin_data_transfer();
        channel.write_all(payload.view());
        finish_data_transfer(channel);
    } catch (const exception& e) {
        clear_data_pending();
        reply(425, e.what());
    }
}

void ftp_session::handle_mlsd(const ftp_command& command) {
    if (!passive_listener_ && !active_pending_) {
        reply(425, "Use PASV/EPSV/PORT/EPRT first");
        return;
    }
    const path target = resolve_existing(command.argument.view(), true);
    string payload;
    try {
        const path_tree tree = path_tree::scan(target, path_tree::scan_options{1, true});
        for (const auto& child: tree.root()->children()) {
            payload += mlsx_line(child->get_path().filename(), child->is_directory(),
                                 entry_size(child->get_path(), child->is_directory()), child->get_path());
        }
    } catch (const exception&) {
        reply(550, "Cannot list directory");
        return;
    }

    reply(150, "Opening data connection for MLSD");
    try {
        ftp_data_channel channel = begin_data_transfer();
        channel.write_all(payload.view());
        finish_data_transfer(channel);
    } catch (const exception& e) {
        clear_data_pending();
        reply(425, e.what());
    }
}

void ftp_session::handle_mlst(const ftp_command& command) {
    const path target = resolve_any_existing(command.argument.view());
    const bool directory = target.is_directory();
    const string virtual_target = virtual_path(command.argument.view());
    const string facts = mlsx_facts(directory, entry_size(target, directory), target);
    reply_multiline(250, {"Listing " + virtual_target, " " + facts + " " + virtual_target, "End"});
}

void ftp_session::handle_retr(const ftp_command& command) {
    if (!passive_listener_ && !active_pending_) {
        reply(425, "Use PASV/EPSV/PORT/EPRT first");
        return;
    }
    const path target = resolve_existing(command.argument.view(), false);
    const uint64_t size = entry_size(target, false);
    if (restart_offset_ > size) {
        restart_offset_ = 0;
        reply(554, "Restart offset exceeds file size");
        return;
    }

    string payload;
    try {
        file handle{target, false, file_access::read, file_shared::share_read_write, file_creation::open_exist};
        if (!handle.is_opened()) {
            reply(550, "Cannot open file");
            return;
        }
        if (restart_offset_ > 0) {
            handle.seek(static_cast<int64_t>(restart_offset_), file_pointer::begin);
        }
        payload = handle.read_binary();
    } catch (const exception&) {
        restart_offset_ = 0;
        reply(550, "Cannot read file");
        return;
    }
    restart_offset_ = 0;
    if (transfer_mode_ == transfer_mode::ascii) {
        payload = local_to_netascii(payload.view(), native_newline_is_crlf);
    }

    reply(150, "Opening data connection for RETR");
    try {
        ftp_data_channel channel = begin_data_transfer();
        channel.write_all(payload.view());
        finish_data_transfer(channel);
    } catch (const exception& e) {
        clear_data_pending();
        reply(426, e.what());
    }
}

void ftp_session::handle_stor(const ftp_command& command, const bool append_mode) {
    if (!ensure_writable()) {
        return;
    }
    if (!passive_listener_ && !active_pending_) {
        reply(425, "Use PASV/EPSV/PORT/EPRT first");
        return;
    }

    const path target = resolve_path(command.argument.view());
    try {
        ignore = verify_parent_under_root(target);
    } catch (const exception&) {
        reply(550, "Target parent directory is invalid");
        return;
    }
    if (target.exists() && target.is_directory()) {
        reply(550, "Target is a directory");
        return;
    }

    reply(150, "Opening data connection for " + string{append_mode ? "APPE" : "STOR"});
    vector<char> incoming;
    try {
        ftp_data_channel channel = begin_data_transfer();
        const byte_size limit = config_.max_file_size.is_zero() ? byte_size{} : config_.max_file_size + 1;
        incoming = channel.read_all(limit);
    } catch (const exception&) {
        clear_data_pending();
        reply(552, "Transfer failed or file exceeds the configured limit");
        return;
    }

    if (!config_.max_file_size.is_zero() && incoming.size() > config_.max_file_size.bytes()) {
        restart_offset_ = 0;
        reply(552, "File exceeds the configured limit");
        return;
    }

    string payload = incoming.empty() ? string{} : string{string_view(incoming.data(), incoming.size())};
    if (transfer_mode_ == transfer_mode::ascii) {
        payload = netascii_to_local(payload.view(), native_newline_is_crlf);
    }

    try {
        if (append_mode) {
            file handle{target, true, file_access::append, file_shared::share_read_write, file_creation::open_force};
            if (!handle.is_opened() || !write_all(handle, payload.view())) {
                restart_offset_ = 0;
                reply(550, "Cannot write file");
                return;
            }
        } else if (restart_offset_ > 0) {
            file handle{target, false, file_access::read_write, file_shared::share_read_write,
                        file_creation::open_force};
            if (!handle.is_opened() || !handle.seek(static_cast<int64_t>(restart_offset_), file_pointer::begin) ||
                !write_all(handle, payload.view())) {
                restart_offset_ = 0;
                reply(550, "Cannot resume file");
                return;
            }
        } else {
            file handle{target, false, file_access::write, file_shared::share_read_write, file_creation::create_force};
            if (!handle.is_opened() || !write_all(handle, payload.view())) {
                reply(550, "Cannot write file");
                return;
            }
        }
    } catch (const exception&) {
        restart_offset_ = 0;
        reply(550, "Cannot write file");
        return;
    }

    restart_offset_ = 0;
    reply(226, "Transfer complete");
}

void ftp_session::handle_pass_mode(const ftp_command& command, const bool extended) {
    if (command.is("PASV")) {
        if (epsv_all_) {
            reply(501, "EPSV ALL is active; use EPSV");
            return;
        }
        if (!config_.allow_passive) {
            reply(502, "Passive mode is disabled");
            return;
        }
        if (address_family() == ip_family::inet6) {
            reply(522, "Use EPSV over IPv6");
            return;
        }
        enter_passive(ip_family::inet4);
        reply_pasv();
        active_pending_ = false;
        return;
    }
    if (command.is("EPSV")) {
        if (command.argument.compare_ignore_case("ALL") == 0) {
            epsv_all_ = true;
            reply(200, "EPSV ALL accepted");
            return;
        }
        if (!config_.allow_passive) {
            reply(502, "Passive mode is disabled");
            return;
        }
        enter_passive(address_family());
        reply_epsv();
        active_pending_ = false;
        return;
    }

    if (epsv_all_) {
        reply(501, "EPSV ALL is active; use EPSV");
        return;
    }
    if (!config_.allow_active) {
        reply(502, "Active mode is disabled");
        return;
    }
    if (extended) {
        ip_address address;
        if (!parse_eprt_argument(command.argument.view(), address)) {
            reply(static_cast<int>(ftp_reply_code::syntax_error_parameters), "Invalid EPRT argument");
            return;
        }
        const auto peer = remote_endpoint();
        if (!peer || !same_ip_address(*peer, address)) {
            reply(501, "EPRT address does not match control peer");
            return;
        }
        active_argument_ = command.argument;
        active_extended_ = true;
    } else {
        ip_address address;
        if (!parse_port_argument(command.argument.view(), address)) {
            reply(static_cast<int>(ftp_reply_code::syntax_error_parameters), "Invalid PORT argument");
            return;
        }
        const auto peer = remote_endpoint();
        if (!peer || !same_ip_address(*peer, address)) {
            reply(501, "PORT address does not match control peer");
            return;
        }
        active_argument_ = command.argument;
        active_extended_ = false;
    }
    passive_listener_.reset();
    active_pending_ = true;
    reply(200, "PORT/EPRT command successful");
}

void ftp_session::handle_auth(const ftp_command& command) {
    if (tls_active_) {
        reply(503, "TLS is already active");
        return;
    }
    if (tls_ctx_ == nullptr) {
        reply(502, "TLS is not configured");
        return;
    }
    if (command.argument.compare_ignore_case("TLS") != 0 && command.argument.compare_ignore_case("SSL") != 0) {
        reply(504, "Only TLS is supported");
        return;
    }
    reply(static_cast<int>(ftp_reply_code::security_mechanism_accepted), "AUTH TLS OK");
    reset_login_state();
    explicit_tls_pending_ = true;
}

void ftp_session::handle_stat(const ftp_command& command) {
    if (!command.argument.empty()) {
        const path target = resolve_any_existing(command.argument.view());
        const bool directory = target.is_directory();
        const string facts = mlsx_facts(directory, entry_size(target, directory), target);
        reply(211, facts);
        return;
    }
    const auto peer = remote_endpoint();
    vector<string> lines{"Status:", " Connected from " + (peer ? peer->to_string() : string{"unknown"}),
                         " Logged in as " + (authenticated_ ? username_ : string{"(not logged in)"}),
                         " TYPE: " + string{transfer_mode_ == transfer_mode::binary ? "I" : "A"}, "End"};
    reply_multiline(211, lines);
}

void ftp_session::clear_data_pending() noexcept {
    active_pending_ = false;
    active_argument_.clear();
    passive_listener_.reset();
}

ftp_data_channel ftp_session::begin_data_transfer() {
    if (config_.require_data_tls && !data_tls_) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("TLS is required for data connections"));
    }
    ftp_data_channel channel;
    if (active_pending_) {
        channel = open_active(active_argument_.view(), active_extended_);
    } else if (passive_listener_) {
        auto accepted = accept_data(config_.data_timeout);
        if (!accepted) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("Timed out waiting for data connection"));
        }
        channel = move(*accepted);
    } else {
        NEFORCE_THROW_EXCEPTION(ftp_exception("No data connection mode is active"));
    }
    clear_data_pending();
    return channel;
}

void ftp_session::finish_data_transfer(ftp_data_channel& channel) {
    channel.close();
    reply(226, "Transfer complete");
}

string ftp_session::list_line(const string_view name, const bool directory, const uint64_t size,
                              const path& physical) const {
    const datetime modified = entry_time(physical);
    const string permissions = directory ? "drwxr-xr-x" : "-rw-r--r--";
    return permissions + " 1 owner group " + to_string(size) + " " + format_list_time(modified) + " " + string{name} +
           "\r\n";
}

string ftp_session::mlsx_facts(const bool directory, const uint64_t size, const path& physical) const {
    const datetime modified = entry_time(physical);
    if (directory) {
        return "type=dir;modify=" + format_mdtm(modified) + ";perm=el;";
    }
    return "type=file;size=" + to_string(size) + ";modify=" + format_mdtm(modified) + ";perm=adfrw;";
}

string ftp_session::mlsx_line(const string_view name, const bool directory, const uint64_t size,
                              const path& physical) const {
    return mlsx_facts(directory, size, physical) + " " + string{name} + "\r\n";
}

string ftp_session::virtual_path(const string_view argument) const {
    string input{argument};
    if (input.empty()) {
        input = cwd_;
    } else if (input[0] != '/') {
        input = (cwd_ == "/" ? string{"/"} : cwd_ + "/") + input;
    }

    if (utf8_enabled_ && !is_valid_utf8(input.view())) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Path is not valid UTF-8"));
    }

    vector<string> parts;
    size_t start = 0;
    for (size_t i = 0; i <= input.size(); ++i) {
        if (i != input.size() && input[i] != '/') {
            continue;
        }
        const string_view part = input.view().view(start, i - start);
        start = i + 1;
        if (part.empty() || part == ".") {
            continue;
        }
        if (part == "..") {
            if (!parts.empty()) {
                parts.pop_back();
            }
            continue;
        }
        for (size_t j = 0; j < part.size(); ++j) {
            const char ch = part[j];
            const auto byte = static_cast<unsigned char>(ch);
            if (ch == '\\' || byte < 0x20 || byte == 0x7F) {
                NEFORCE_THROW_EXCEPTION(ftp_exception("Path contains an invalid character"));
            }
#ifdef NEFORCE_PLATFORM_WINDOWS
            if (ch == ':') {
                NEFORCE_THROW_EXCEPTION(ftp_exception("Path contains an invalid character"));
            }
#endif
        }
        parts.push_back(string{part});
    }

    string result;
    for (const auto& part: parts) {
        result += '/';
        result += part;
    }
    return result.empty() ? string{"/"} : result;
}

path ftp_session::server_root() const {
    path root = config_.root;
    if (root.str().empty()) {
        root = path::current_path();
    } else if (!root.is_absolute()) {
        root = path::current_path() / root;
    }
    return root.lexically_normal();
}

path ftp_session::resolve_path(const string_view argument) const {
    const path root = server_root();
    const string virtual_target = virtual_path(argument);
    const path relative = virtual_target.size() > 1 ? path{virtual_target.substr(1)} : path{};
    const path target = (relative.str().empty() ? root : root / relative).lexically_normal();

    const string root_text = root.to_string();
    const string target_text = target.to_string();
    if (!path_under_root(root_text.view(), target_text.view())) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Path escapes the FTP root"));
    }
    return target;
}

path ftp_session::resolve_existing(const string_view argument, const bool directory) const {
    const path target = resolve_path(argument);
    if (!target.exists()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Path does not exist"));
    }
    if (directory && !target.is_directory()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Path is not a directory"));
    }
    if (!directory && target.is_directory()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Path is a directory"));
    }
    const path canonical = target.canonical();
    if (!path_under_root(server_root().canonical().to_string().view(), canonical.to_string().view())) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Path escapes the FTP root"));
    }
    return target;
}

path ftp_session::verify_parent_under_root(const path& target) const {
    const path parent = target.parent_path();
    if (!parent.exists() || !parent.is_directory()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Parent directory does not exist"));
    }
    const path canonical = parent.canonical();
    const string root_text = server_root().canonical().to_string();
    if (!path_under_root(root_text.view(), canonical.to_string().view())) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Parent directory escapes the FTP root"));
    }
    return parent;
}

path ftp_session::resolve_any_existing(const string_view argument) const {
    const path target = resolve_path(argument);
    if (!target.exists()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Path does not exist"));
    }
    const path canonical = target.canonical();
    if (!path_under_root(server_root().canonical().to_string().view(), canonical.to_string().view())) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Path escapes the FTP root"));
    }
    return target;
}

string ftp_session::parent_virtual(const string_view value) const {
    const string normalized = virtual_path(value);
    if (normalized == "/") {
        return "/";
    }
    const size_t slash = normalized.rfind('/');
    return slash == 0 || slash == string::npos ? string{"/"} : normalized.head(slash);
}

bool ftp_session::ensure_authenticated() {
    if (authenticated_) {
        return true;
    }
    reply(static_cast<int>(ftp_reply_code::not_logged_in), "Please log in first");
    return false;
}

bool ftp_session::ensure_writable() {
    if (!ensure_authenticated()) {
        return false;
    }
    if (config_.read_only) {
        reply(550, "Server is read-only");
        return false;
    }
    return true;
}

void ftp_session::reset_login_state() {
    authenticated_ = false;
    username_.clear();
    cwd_ = "/";
    rename_pending_ = false;
    restart_offset_ = 0;
    data_tls_ = false;
    clear_data_pending();
}

void ftp_session::start_implicit_tls() {
    if (tls_ctx_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("TLS context is not configured"));
    }
    accept_tls(*tls_ctx_);
}

ftp_command ftp_session::read_command() {
    string line;
    if (!ctrl_read_line(line)) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Connection closed by peer"));
    }
    if (line.empty()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Empty FTP command line"));
    }
    return ftp_command::parse(line.view());
}

void ftp_session::reply(int code, const string& message) { send_response(code, message); }

void ftp_session::reply(const ftp_response& response) { send_response(response); }

void ftp_session::reply_multiline(int code, const vector<string>& lines) { send_multiline_response(code, lines); }

void ftp_session::accept_tls(const ssl_context& ctx) {
    prepare_server_tls(ctx);
    ftp_socket::accept_tls();
    if (config_.require_client_certificate && !ctrl_ssl_.verify_peer()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Client certificate verification failed"));
    }
    clear_buffer();
    refresh_ctrl_session();
}

void ftp_session::set_data_protection(const data_protection level) {
    if (ssl_ctx_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("TLS is not configured"));
    }
    data_tls_ = level == data_protection::private_;
}

void ftp_session::handle_ccc() {
    if (!tls_active_) {
        reply(static_cast<int>(ftp_reply_code::bad_command_sequence), "CCC requires an active TLS control channel");
        return;
    }
    if (!authenticated_) {
        reply(static_cast<int>(ftp_reply_code::bad_command_sequence), "Login before CCC");
        return;
    }
    reply(static_cast<int>(ftp_reply_code::command_ok), "Command channel cleared");
    drop_control_tls();
}

ports ftp_session::enter_passive(const ip_family family) {
    if (!config_.allow_passive) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Passive mode is disabled for this session"));
    }
    passive_listener_.emplace();
    passive_listener_->open(family);
    const ports port = passive_listener_->local_port();
    if (port.value() == 0) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Failed to obtain passive-mode listening port"));
    }
    return port;
}

void ftp_session::reply_pasv() {
    if (!passive_listener_) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("PASV reply requested before entering passive mode"));
    }
    const auto local = local_endpoint();
    if (!local || !local->is_ipv4()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("PASV requires an IPv4 control connection"));
    }

    string host = local->to_ip_string();
    for (char& ch: host) {
        if (ch == '.') {
            ch = ',';
        }
    }
    const uint16_t port = passive_listener_->local_port().value();
    reply(static_cast<int>(ftp_reply_code::entering_passive_mode),
          "Entering Passive Mode (" + host + "," + to_string(port >> 8) + "," + to_string(port & 0xFF) + ")");
}

void ftp_session::reply_epsv() {
    if (!passive_listener_) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("EPSV reply requested before entering passive mode"));
    }
    const uint16_t port = passive_listener_->local_port().value();
    reply(static_cast<int>(ftp_reply_code::entering_extended_passive_mode),
          "Entering Extended Passive Mode (|||" + to_string(port) + "|)");
}

optional<ftp_data_channel> ftp_session::accept_data(const milliseconds timeout) {
    if (!passive_listener_) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("No passive-mode listener is open"));
    }
    if (config_.require_data_tls && !data_tls_) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Data connection must be protected by TLS"));
    }

    auto channel = passive_listener_->accept(timeout);
    if (!channel) {
        return {};
    }
    ignore = channel->socket().set_receive_timeout(config_.data_timeout);
    ignore = channel->socket().set_send_timeout(config_.data_timeout);
    if (data_tls_) {
        start_data_tls(*channel);
    }
    return move(channel);
}

ftp_data_channel ftp_session::open_active(const string_view argument, const bool extended) {
    if (!config_.allow_active) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Active mode is disabled for this session"));
    }
    if (config_.require_data_tls && !data_tls_) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Data connection must be protected by TLS"));
    }

    ip_address target;
    const bool parsed = extended ? parse_eprt_argument(argument, target) : parse_port_argument(argument, target);
    if (!parsed) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Invalid PORT/EPRT argument"));
    }

    const auto peer = remote_endpoint();
    if (!peer || !same_ip_address(*peer, target)) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("PORT/EPRT address does not match the control connection peer"));
    }

    tcp_socket sock;
    sock.open(target.address_family());
    ignore = sock.set_receive_timeout(config_.data_timeout);
    ignore = sock.set_send_timeout(config_.data_timeout);
    if (!sock.connect(target, config_.data_timeout)) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to open active FTP data connection"));
    }

    ftp_data_channel channel{move(sock)};
    if (data_tls_) {
        start_data_tls(channel);
    }
    return move(channel);
}

void ftp_session::start_data_tls(ftp_data_channel& channel) {
    if (ssl_ctx_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("TLS context is not available"));
    }

    void* session = ctrl_session_ != nullptr ? ssl_stream::duplicate_session(ctrl_session_) : nullptr;
    try {
        channel.start_tls_server(*ssl_ctx_, session);
    } catch (...) {
        if (session != nullptr) {
            ssl_stream::free_session(session);
        }
        throw;
    }
    if (session != nullptr) {
        ssl_stream::free_session(session);
    }

    last_data_session_reused_ = channel.session_reused();
    data_tls_ = true;
}

bool ftp_session::requires_data_tls() const noexcept { return config_.require_data_tls; }

bool ftp_session::data_session_reused() const noexcept { return last_data_session_reused_; }

#ifdef NEFORCE_STANDARD_20

task<result<void>> ftp_session::async_accept_tls(const ssl_context& ctx, cancellation_slot slot) {
    auto* reactor_ctx = co_await _NEFORCE inner::current_reactor{};
    if (reactor_ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    try {
        prepare_server_tls(ctx);
        ctrl_ssl_.bind_reactor(*reactor_ctx);
        ::SSL_set_accept_state(static_cast<::SSL*>(ctrl_ssl_.native_handle()));
    } catch (const exception&) {
        reset_tls();
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const auto handshake = co_await ctrl_ssl_.async_handshake(slot);
    if (!handshake) {
        reset_tls();
        co_return unexpected(handshake.error());
    }
    if (config_.require_client_certificate && !ctrl_ssl_.verify_peer()) {
        reset_tls();
        co_return unexpected(make_error_code(errc::permission_denied));
    }
    clear_buffer();
    refresh_ctrl_session();
    co_return result<void>{};
}

task<result<void>> ftp_session::async_start_implicit_tls(cancellation_slot slot) {
    if (tls_ctx_ == nullptr) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    co_return co_await async_accept_tls(*tls_ctx_, slot);
}

task<result<ftp_command>> ftp_session::async_read_command(cancellation_slot slot) {
    string line;
    const auto received = co_await async_ctrl_read_line(line, slot);
    if (!received) {
        co_return unexpected(received.error());
    }
    if (!*received || line.empty()) {
        co_return unexpected(make_error_code(errc::connection_reset));
    }
    try {
        co_return ftp_command::parse(line.view());
    } catch (const exception&) {
        co_return unexpected(make_error_code(errc::protocol_error));
    }
}

task<result<void>> ftp_session::async_reply(const int code, const string& message, cancellation_slot slot) {
    if (!is_valid_reply_code(code)) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    for (size_t i = 0; i < message.size(); ++i) {
        const auto byte = static_cast<unsigned char>(message[i]);
        if (byte < 0x20 || byte == 0x7F) {
            co_return unexpected(make_error_code(errc::invalid_argument));
        }
    }
    const string line = to_string(code) + " " + message + "\r\n";
    co_return co_await async_write_all(line.view(), slot);
}

task<result<void>> ftp_session::async_start_data_tls(ftp_data_channel& channel, cancellation_slot slot) {
    if (ssl_ctx_ == nullptr) {
        co_return unexpected(make_error_code(errc::not_connected));
    }
    void* session = ctrl_session_ != nullptr ? ssl_stream::duplicate_session(ctrl_session_) : nullptr;
    const auto handshake = co_await channel.async_start_tls_server(*ssl_ctx_, session, slot);
    if (session != nullptr) {
        ssl_stream::free_session(session);
    }
    if (!handshake) {
        co_return unexpected(handshake.error());
    }
    last_data_session_reused_ = channel.session_reused();
    data_tls_ = true;
    co_return result<void>{};
}

task<result<ftp_data_channel>> ftp_session::async_accept_data(cancellation_slot slot) {
    if (!passive_listener_) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (config_.require_data_tls && !data_tls_) {
        co_return unexpected(make_error_code(errc::permission_denied));
    }
    auto channel = co_await passive_listener_->async_accept(slot);
    if (!channel) {
        co_return unexpected(channel.error());
    }
    ignore = channel->socket().set_receive_timeout(config_.data_timeout);
    ignore = channel->socket().set_send_timeout(config_.data_timeout);
    if (data_tls_) {
        const auto tls = co_await async_start_data_tls(*channel, slot);
        if (!tls) {
            channel->close();
            co_return unexpected(tls.error());
        }
    }
    co_return move(*channel);
}

task<result<ftp_data_channel>> ftp_session::async_open_active(const string_view argument, const bool extended,
                                                              cancellation_slot slot) {
    if (!config_.allow_active) {
        co_return unexpected(make_error_code(errc::permission_denied));
    }
    if (config_.require_data_tls && !data_tls_) {
        co_return unexpected(make_error_code(errc::permission_denied));
    }
    ip_address target;
    const bool parsed = extended ? parse_eprt_argument(argument, target) : parse_port_argument(argument, target);
    if (!parsed) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const auto peer = remote_endpoint();
    if (!peer || !same_ip_address(*peer, target)) {
        co_return unexpected(make_error_code(errc::permission_denied));
    }

    tcp_socket sock;
    sock.open(target.address_family());
    sock.set_nonblocking(true);
    const auto connected = co_await sock.async_connect(target, slot);
    if (!connected) {
        co_return unexpected(connected.error());
    }
    ftp_data_channel channel{move(sock)};
    if (data_tls_) {
        const auto tls = co_await async_start_data_tls(channel, slot);
        if (!tls) {
            channel.close();
            co_return unexpected(tls.error());
        }
    }
    co_return move(channel);
}
#endif

bool ftp_session::is_authenticated() const noexcept { return authenticated_; }

const string& ftp_session::current_directory() const noexcept { return cwd_; }

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
