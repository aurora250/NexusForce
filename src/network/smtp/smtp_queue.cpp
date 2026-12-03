#include <NeForce/network/smtp/smtp_queue.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/container/map.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/process.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

namespace {
    constexpr string_view spool_magic = "NEFORCE-SMTP-SPOOL 1";
    constexpr string_view spool_extension = "msg";
    constexpr string_view lock_filename = ".spool.lock";
    constexpr size_t max_id_length = 128;

    NEFORCE_NODISCARD int hex_value(const char c) noexcept {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
            return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F') {
            return c - 'A' + 10;
        }
        return -1;
    }

    NEFORCE_NODISCARD string escape_value(const string_view value) {
        static constexpr char digits[] = "0123456789ABCDEF";
        string escaped;
        escaped.reserve(value.size());
        for (size_t i = 0; i < value.size(); ++i) {
            const auto byte = static_cast<unsigned char>(value[i]);
            if (byte == '%' || byte < 0x20 || byte == 0x7F) {
                escaped.push_back('%');
                escaped.push_back(digits[(byte >> 4) & 0x0F]);
                escaped.push_back(digits[byte & 0x0F]);
            } else {
                escaped.push_back(static_cast<char>(byte));
            }
        }
        return escaped;
    }

    NEFORCE_NODISCARD bool unescape_value(const string_view value, string& decoded) {
        decoded.clear();
        decoded.reserve(value.size());
        for (size_t i = 0; i < value.size(); ++i) {
            const char ch = value[i];
            if (ch != '%') {
                decoded.push_back(ch);
                continue;
            }
            if (i + 2 >= value.size() || !is_xdigit(value[i + 1]) || !is_xdigit(value[i + 2])) {
                return false;
            }
            const int high = hex_value(value[i + 1]);
            const int low = hex_value(value[i + 2]);
            decoded.push_back(static_cast<char>((high << 4) | low));
            i += 2;
        }
        return true;
    }

    void append_field(string& output, const string_view key, const string_view value) {
        output += key;
        output += '=';
        output += escape_value(value);
        output += '\n';
    }

    void append_field(string& output, const string_view key, const string& value) {
        append_field(output, key, value.view());
    }

    NEFORCE_NODISCARD int64_t time_to_seconds(const system_clock::time_point point) {
        return system_clock::to_seconds(point).count();
    }

    NEFORCE_NODISCARD system_clock::time_point seconds_to_time(const int64_t value) {
        return system_clock::from_seconds(seconds{value});
    }

    NEFORCE_NODISCARD bool parse_uint64(const string_view value, uint64_t& result) {
        try {
            size_t index = 0;
            result = to_uint64(value, &index);
            return index == value.size();
        } catch (...) {
            return false;
        }
    }

    NEFORCE_NODISCARD bool is_valid_id(const string_view id) {
        if (id.empty() || id.size() > max_id_length || id[0] == '.') {
            return false;
        }
        for (size_t i = 0; i < id.size(); ++i) {
            const char ch = id[i];
            if (!is_word(ch) && ch != '-' && ch != '.') {
                return false;
            }
        }
        return id != "." && id != "..";
    }

    NEFORCE_NODISCARD uint64_t next_sequence(atomic<uint64_t>& counter) {
        uint64_t current = counter.load();
        while (!counter.compare_exchange_weak(current, current + 1)) {
        }
        return current + 1;
    }

    NEFORCE_NODISCARD mutex& lease_mutex() {
        static mutex value;
        return value;
    }

    NEFORCE_NODISCARD map<string, system_clock::time_point>& lease_registry() {
        static map<string, system_clock::time_point> value;
        return value;
    }

    NEFORCE_NODISCARD string lease_key(const path& directory, const string& id) {
        string key = directory.str();
        key += '|';
        key += id;
        return key;
    }

    // Expired leases are purged lazily; an active lease keeps the entry out of due().
    NEFORCE_NODISCARD bool lease_active(const string& key, const system_clock::time_point now) {
        lock<mutex> guard(lease_mutex());
        auto& registry = lease_registry();
        const auto position = registry.find(key);
        if (position == registry.end()) {
            return false;
        }
        if (!(now < position->second)) {
            registry.erase(position);
            return false;
        }
        return true;
    }

    NEFORCE_NODISCARD string bounce_body(const smtp_message& original, const string& reason, const int status) {
        string body = "This is an automatically generated Delivery Status Notification.\r\n\r\n";
        body += "Original envelope sender: ";
        body += original.from;
        body += "\r\nFailed recipients:\r\n";
        const auto append_recipient = [&body](const string& address) {
            body += "  ";
            body += address;
            body += "\r\n";
        };
        for (const auto& address: original.to) {
            append_recipient(address);
        }
        for (const auto& address: original.cc) {
            append_recipient(address);
        }
        for (const auto& address: original.bcc) {
            append_recipient(address);
        }
        body += "\r\nDiagnostic-Code: smtp; ";
        if (status > 0) {
            body += to_string(static_cast<int64_t>(status));
            body += ' ';
        }
        body += reason;
        body += "\r\n";
        return body;
    }

    NEFORCE_NODISCARD smtp_bounce make_bounce(const smtp_message& original, const string& reason, const int status,
                                              const system_clock::time_point created) {
        smtp_bounce value;
        value.original_from = original.from;
        value.recipients = original.to;
        value.recipients.insert(value.recipients.end(), original.cc.begin(), original.cc.end());
        value.recipients.insert(value.recipients.end(), original.bcc.begin(), original.bcc.end());
        value.reason = reason;
        value.status = status;
        value.created = created;
        return value;
    }

    NEFORCE_NODISCARD bool parse_entry(const string_view content, smtp_queue::entry& value, string& reason) {
        const size_t separator = content.find("\n\n");
        if (separator == string_view::npos) {
            reason = "missing header/body separator";
            return false;
        }
        const string_view header_block = content.substr(0, separator);
        const string_view body = content.substr(separator + 2);

        value = smtp_queue::entry{};
        bool first_line = true;
        bool have_id = false;
        bool have_from = false;
        bool have_body_length = false;
        bool have_raw_length = false;
        bool pending_header_name = false;
        bool have_bounce = false;
        string header_name;
        uint64_t body_length = 0;
        uint64_t raw_length = 0;
        smtp_bounce pending_bounce;
        size_t position = 0;

        while (position <= header_block.size()) {
            const size_t end_of_line = header_block.find('\n', position);
            const size_t line_end = end_of_line == string_view::npos ? header_block.size() : end_of_line;
            const string_view line = header_block.substr(position, line_end - position);
            if (first_line) {
                if (line != spool_magic) {
                    reason = "unknown spool format";
                    return false;
                }
                first_line = false;
            } else if (!line.empty()) {
                const size_t equals = line.find('=');
                if (equals == string_view::npos) {
                    reason = "malformed header line";
                    return false;
                }
                const string_view key = line.head(equals);
                string decoded;
                if (!unescape_value(line.tail(equals + 1), decoded)) {
                    reason = "invalid escape sequence in header";
                    return false;
                }
                if (key == "id") {
                    value.id = move(decoded);
                    have_id = true;
                } else if (key == "next_hop") {
                    value.next_hop = move(decoded);
                } else if (key == "attempts") {
                    uint64_t attempts = 0;
                    if (!parse_uint64(decoded.view(), attempts)) {
                        reason = "invalid attempts field";
                        return false;
                    }
                    value.attempts = attempts > 0xFFFFFFFFUL ? 0xFFFFFFFFUL : static_cast<uint32_t>(attempts);
                } else if (key == "created") {
                    uint64_t seconds_since_epoch = 0;
                    if (!parse_uint64(decoded.view(), seconds_since_epoch)) {
                        reason = "invalid created field";
                        return false;
                    }
                    value.created = seconds_to_time(static_cast<int64_t>(seconds_since_epoch));
                } else if (key == "next_retry") {
                    uint64_t seconds_since_epoch = 0;
                    if (!parse_uint64(decoded.view(), seconds_since_epoch)) {
                        reason = "invalid next_retry field";
                        return false;
                    }
                    value.next_retry = seconds_to_time(static_cast<int64_t>(seconds_since_epoch));
                } else if (key == "last_error") {
                    value.last_error = move(decoded);
                } else if (key == "bounce") {
                    have_bounce = decoded == "1" || decoded.lowercase() == "true";
                } else if (key == "bounce_from") {
                    pending_bounce.original_from = move(decoded);
                } else if (key == "bounce_recipient") {
                    pending_bounce.recipients.push_back(move(decoded));
                } else if (key == "bounce_reason") {
                    pending_bounce.reason = move(decoded);
                } else if (key == "bounce_status") {
                    size_t index = 0;
                    try {
                        const int32_t status = to_int32(decoded.view(), &index);
                        if (index != decoded.size()) {
                            reason = "invalid bounce_status field";
                            return false;
                        }
                        pending_bounce.status = status;
                    } catch (...) {
                        reason = "invalid bounce_status field";
                        return false;
                    }
                } else if (key == "bounce_created") {
                    uint64_t seconds_since_epoch = 0;
                    if (!parse_uint64(decoded.view(), seconds_since_epoch)) {
                        reason = "invalid bounce_created field";
                        return false;
                    }
                    pending_bounce.created = seconds_to_time(static_cast<int64_t>(seconds_since_epoch));
                } else if (key == "from") {
                    value.message.from = move(decoded);
                    have_from = true;
                } else if (key == "to") {
                    value.message.to.push_back(move(decoded));
                } else if (key == "cc") {
                    value.message.cc.push_back(move(decoded));
                } else if (key == "bcc") {
                    value.message.bcc.push_back(move(decoded));
                } else if (key == "subject") {
                    value.message.subject = move(decoded);
                } else if (key == "is_html") {
                    value.message.is_html = decoded == "1" || decoded.lowercase() == "true";
                } else if (key == "smtp_utf8") {
                    value.message.smtp_utf8 = decoded == "1" || decoded.lowercase() == "true";
                } else if (key == "dsn_full") {
                    value.message.dsn_return_full = decoded == "1" || decoded.lowercase() == "true";
                } else if (key == "dsn_headers") {
                    value.message.dsn_return_headers = decoded == "1" || decoded.lowercase() == "true";
                } else if (key == "dsn_envid") {
                    value.message.dsn_envid = move(decoded);
                } else if (key == "dsn_notify") {
                    value.message.dsn_notify = move(decoded);
                } else if (key == "h_name") {
                    header_name = move(decoded);
                    pending_header_name = true;
                } else if (key == "h_value") {
                    if (!pending_header_name) {
                        reason = "extra header value without name";
                        return false;
                    }
                    value.message.extra_headers[header_name] = move(decoded);
                    pending_header_name = false;
                } else if (key == "body_length") {
                    if (!parse_uint64(decoded.view(), body_length)) {
                        reason = "invalid body_length field";
                        return false;
                    }
                    have_body_length = true;
                } else if (key == "raw_length") {
                    if (!parse_uint64(decoded.view(), raw_length)) {
                        reason = "invalid raw_length field";
                        return false;
                    }
                    have_raw_length = true;
                }
            }
            if (end_of_line == string_view::npos) {
                break;
            }
            position = end_of_line + 1;
        }

        if (pending_header_name) {
            reason = "extra header name without value";
            return false;
        }
        if (!have_id || !have_from || !have_body_length) {
            reason = "missing required spool field";
            return false;
        }
        if (body.size() != body_length + raw_length) {
            reason = "body length mismatch";
            return false;
        }
        if (have_bounce) {
            value.bounce = move(pending_bounce);
        }
        value.message.body = string(body.substr(0, static_cast<size_t>(body_length)));
        if (raw_length > 0) {
            value.message.raw_content =
                    string(body.substr(static_cast<size_t>(body_length), static_cast<size_t>(raw_length)));
        }
        static_cast<void>(have_raw_length);
        return true;
    }

    NEFORCE_NODISCARD string serialize_entry(const smtp_queue::entry& value) {
        string output;
        output.reserve(value.message.body.size() + 256);
        output += spool_magic;
        output += '\n';
        append_field(output, "id", value.id);
        append_field(output, "next_hop", value.next_hop);
        append_field(output, "attempts", to_string(static_cast<int64_t>(value.attempts)));
        append_field(output, "created", to_string(time_to_seconds(value.created)));
        append_field(output, "next_retry", to_string(time_to_seconds(value.next_retry)));
        append_field(output, "last_error", value.last_error);
        if (value.bounce.has_value()) {
            const smtp_bounce& bounce = *value.bounce;
            append_field(output, "bounce", string_view("1"));
            append_field(output, "bounce_from", bounce.original_from);
            for (const auto& recipient: bounce.recipients) {
                append_field(output, "bounce_recipient", recipient);
            }
            append_field(output, "bounce_reason", bounce.reason);
            append_field(output, "bounce_status", to_string(static_cast<int64_t>(bounce.status)));
            append_field(output, "bounce_created", to_string(time_to_seconds(bounce.created)));
        }
        append_field(output, "from", value.message.from);
        for (const auto& recipient: value.message.to) {
            append_field(output, "to", recipient);
        }
        for (const auto& recipient: value.message.cc) {
            append_field(output, "cc", recipient);
        }
        for (const auto& recipient: value.message.bcc) {
            append_field(output, "bcc", recipient);
        }
        append_field(output, "subject", value.message.subject);
        append_field(output, "is_html", value.message.is_html ? string_view("1") : string_view("0"));
        append_field(output, "smtp_utf8", value.message.smtp_utf8 ? string_view("1") : string_view("0"));
        append_field(output, "dsn_full", value.message.dsn_return_full ? string_view("1") : string_view("0"));
        append_field(output, "dsn_headers", value.message.dsn_return_headers ? string_view("1") : string_view("0"));
        append_field(output, "dsn_envid", value.message.dsn_envid);
        append_field(output, "dsn_notify", value.message.dsn_notify);
        for (const auto& header: value.message.extra_headers) {
            append_field(output, "h_name", header.first);
            append_field(output, "h_value", header.second);
        }
        append_field(output, "body_length", to_string(static_cast<int64_t>(value.message.body.size())));
        append_field(output, "raw_length", to_string(static_cast<int64_t>(value.message.raw_content.size())));
        output += '\n';
        output += value.message.body;
        output += value.message.raw_content;
        return output;
    }

    NEFORCE_NODISCARD bool read_file_content(const path& file_path, string& content) {
        file input;
        if (!input.open(file_path, false, file_access::read, file_shared::share_all, file_creation::open_exist)) {
            return false;
        }
        content = input.read();
        return true;
    }

    void write_atomically(const path& directory, const path& destination, const string& content) {
        static atomic<uint64_t> temp_counter{0};
        string temp_name = ".tmp-";
        temp_name += to_string(static_cast<int64_t>(next_sequence(temp_counter)));
        temp_name += "-";
        temp_name.append(destination.stem());
        const path temp_path = directory / temp_name.view();
        if (!filesystem::create_and_write(temp_path, content)) {
            filesystem::remove(temp_path);
            NEFORCE_THROW_EXCEPTION(file_exception("Failed to write SMTP spool file"));
        }
        if (!filesystem::rename(temp_path, destination)) {
            filesystem::remove(temp_path);
            NEFORCE_THROW_EXCEPTION(file_exception("Failed to commit SMTP spool file"));
        }
    }

    class spool_guard {
    private:
        unique_lock<mutex> mutex_guard_;    ///< In-process serialization.
        file lock_file_;                    ///< Cross-process lock file handle.
        unique_ptr<file_locker> locker_;    ///< Platform file locker.
        unique_ptr<file_lock_guard> guard_; ///< Exclusive lock guard.

    public:
        spool_guard(mutex& lock, const path& directory) :
        mutex_guard_(lock) {
            if (!lock_file_.open(directory / lock_filename, false, file_access::read_write, file_shared::share_all,
                                 file_creation::open_force)) {
                return;
            }
            if (lock_file_.size() == 0) {
                lock_file_.write("\0", 1);
                lock_file_.flush();
            }
            locker_ = make_unique<file_locker>(lock_file_.native_handle());
            guard_ = make_unique<file_lock_guard>(*locker_, 0, 1, file_lock::exclusive);
        }
    };
} // namespace


smtp_queue::smtp_queue(config cfg) { set_config(move(cfg)); }

void smtp_queue::set_config(config cfg) {
    if (cfg.directory.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP queue directory is empty"));
    }
    config_ = move(cfg);
    ensure_directory();
}

path smtp_queue::entry_path(const string& id) const {
    string filename = id;
    filename += ".msg";
    return config_.directory / filename.view();
}

void smtp_queue::ensure_directory() const {
    if (config_.directory.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP queue directory is empty"));
    }
    if (!config_.directory.exists()) {
        if (!filesystem::create_directories(config_.directory)) {
            NEFORCE_THROW_EXCEPTION(file_exception("Failed to create SMTP queue directory"));
        }
        return;
    }
    if (!config_.directory.is_directory()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP queue path is not a directory"));
    }
}

smtp_queue::smtp_queue() = default;

const smtp_queue::config& smtp_queue::get_config() const noexcept { return config_; }

string smtp_queue::enqueue(const smtp_message& message, const string& next_hop, const string& id) {
    entry value;
    value.message = message;
    value.next_hop = next_hop;
    value.attempts = 0;
    value.created = system_clock::now();
    value.next_retry = value.created;
    if (!id.empty()) {
        if (!is_valid_id(id.view())) {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid SMTP queue entry id"));
        }
        value.id = id;
    }
    return enqueue_entry(move(value));
}

string smtp_queue::enqueue_bounce(const smtp_message& original, const string& reason, const int status) {
    if (original.from.empty()) {
        return string();
    }

    const auto created = system_clock::now();
    entry value;
    value.message.from = "MAILER-DAEMON@localhost";
    value.message.to.push_back(original.from);
    value.message.subject = "Delivery Status Notification (Failure)";
    value.message.body = bounce_body(original, reason, status);
    value.message.extra_headers["X-NeForce-Bounce"] = "1";
    value.bounce = make_bounce(original, reason, status, created);
    value.created = created;
    value.next_retry = created;
    return enqueue_entry(move(value));
}

string smtp_queue::enqueue_entry(entry value) {
    ensure_directory();
    spool_guard spool(mutex_, config_.directory);

    if (value.id.empty()) {
        static atomic<uint64_t> id_counter{0};
        const string stamp = to_string(time_to_seconds(value.created));
        for (;;) {
            string candidate = stamp;
            candidate += '-';
            candidate += to_string(static_cast<int64_t>(process::current_id()));
            candidate += '-';
            candidate += to_string(static_cast<int64_t>(next_sequence(id_counter)));
            if (!entry_path(candidate).exists()) {
                value.id = move(candidate);
                break;
            }
        }
    }

    const string content = serialize_entry(value);
    if (!config_.max_message_size.is_zero() && content.size() > config_.max_message_size.bytes()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP message exceeds queue max_message_size"));
    }
    write_atomically(config_.directory, entry_path(value.id), content);
    return value.id;
}

vector<smtp_queue::entry> smtp_queue::list(vector<damage>* damaged) {
    ensure_directory();
    spool_guard spool(mutex_, config_.directory);

    vector<entry> entries;
    if (damaged != nullptr) {
        damaged->clear();
    }
    for (const auto& file_path: config_.directory.child_files(false)) {
        if (file_path.extension().compare_ignore_case(spool_extension) != 0) {
            continue;
        }
        string content;
        if (!read_file_content(file_path, content)) {
            if (damaged != nullptr) {
                damage report;
                report.file = string(file_path.view());
                report.reason = "failed to read spool file";
                damaged->push_back(move(report));
            }
            continue;
        }
        entry value;
        string reason;
        if (!parse_entry(content.view(), value, reason)) {
            if (damaged != nullptr) {
                damage report;
                report.file = string(file_path.view());
                report.reason = move(reason);
                damaged->push_back(move(report));
            }
            continue;
        }
        if (value.id.view() != file_path.stem()) {
            if (damaged != nullptr) {
                damage report;
                report.file = string(file_path.view());
                report.reason = "entry id does not match file name";
                damaged->push_back(move(report));
            }
            continue;
        }
        entries.push_back(move(value));
    }

    sort(entries.begin(), entries.end(), [](const entry& lhs, const entry& rhs) {
        if (lhs.created < rhs.created) {
            return true;
        }
        if (rhs.created < lhs.created) {
            return false;
        }
        return lhs.id < rhs.id;
    });
    return entries;
}

size_t smtp_queue::size() { return list(nullptr).size(); }

vector<smtp_queue::entry> smtp_queue::due(const system_clock::time_point now, const size_t limit) {
    vector<entry> entries = list(nullptr);
    vector<entry> result;
    if (limit != 0) {
        result.reserve(entries.size() < limit ? entries.size() : limit);
    }
    for (auto& item: entries) {
        if (now < item.next_retry) {
            continue;
        }
        if (lease_active(lease_key(config_.directory, item.id), now)) {
            continue;
        }
        result.push_back(move(item));
        if (limit != 0 && result.size() >= limit) {
            break;
        }
    }

    sort(result.begin(), result.end(), [](const entry& lhs, const entry& rhs) {
        if (lhs.next_retry < rhs.next_retry) {
            return true;
        }
        if (rhs.next_retry < lhs.next_retry) {
            return false;
        }
        return lhs.id < rhs.id;
    });
    return result;
}

smtp_queue::statistics smtp_queue::stats() {
    statistics result;
    const vector<entry> entries = list(nullptr);
    result.pending = entries.size();
    system_clock::time_point latest;
    for (const auto& item: entries) {
        result.attempts += item.attempts;
        if (item.last_error.empty()) {
            continue;
        }
        ++result.failures;
        if (result.last_error.empty() || !(item.created < latest)) {
            latest = item.created;
            result.last_error = item.last_error;
        }
    }
    return result;
}

optional<smtp_queue::entry> smtp_queue::load(const string& id) {
    if (!is_valid_id(id.view())) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid SMTP queue entry id"));
    }
    ensure_directory();
    spool_guard spool(mutex_, config_.directory);

    const path file_path = entry_path(id);
    if (!file_path.is_file()) {
        return none;
    }
    string content;
    if (!read_file_content(file_path, content)) {
        return none;
    }
    entry value;
    string reason;
    if (!parse_entry(content.view(), value, reason) || value.id != id) {
        return none;
    }
    return optional<entry>(move(value));
}

bool smtp_queue::remove(const string& id) {
    if (!is_valid_id(id.view())) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid SMTP queue entry id"));
    }
    ensure_directory();
    spool_guard spool(mutex_, config_.directory);

    const path file_path = entry_path(id);
    if (!file_path.exists()) {
        return false;
    }
    return filesystem::remove(file_path);
}

bool smtp_queue::mark_attempt(const string& id, const string& error, const system_clock::time_point next_retry) {
    if (!is_valid_id(id.view())) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid SMTP queue entry id"));
    }
    ensure_directory();
    spool_guard spool(mutex_, config_.directory);

    const path file_path = entry_path(id);
    if (!file_path.is_file()) {
        return false;
    }
    string content;
    if (!read_file_content(file_path, content)) {
        return false;
    }
    entry value;
    string reason;
    if (!parse_entry(content.view(), value, reason) || value.id != id) {
        return false;
    }
    if (value.attempts != 0xFFFFFFFFU) {
        ++value.attempts;
    }
    value.last_error = error;
    value.next_retry = next_retry;
    write_atomically(config_.directory, file_path, serialize_entry(value));
    return true;
}

bool smtp_queue::claim(const string& id, const milliseconds lease, const system_clock::time_point now) {
    if (!is_valid_id(id.view())) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid SMTP queue entry id"));
    }
    if (lease.count() <= 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP queue lease must be positive"));
    }
    ensure_directory();
    {
        spool_guard spool(mutex_, config_.directory);
        if (!entry_path(id).is_file()) {
            return false;
        }
    }

    const string key = lease_key(config_.directory, id);
    lock<mutex> guard(lease_mutex());
    auto& registry = lease_registry();
    const auto position = registry.find(key);
    if (position != registry.end() && now < position->second) {
        return false;
    }
    registry[key] = now + lease;
    return true;
}

bool smtp_queue::release(const string& id) {
    if (!is_valid_id(id.view())) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid SMTP queue entry id"));
    }

    const string key = lease_key(config_.directory, id);
    lock<mutex> guard(lease_mutex());
    auto& registry = lease_registry();
    const auto position = registry.find(key);
    if (position == registry.end()) {
        return false;
    }
    registry.erase(position);
    return true;
}

bool smtp_queue::update(const entry& value) {
    if (!is_valid_id(value.id.view())) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid SMTP queue entry id"));
    }
    ensure_directory();
    spool_guard spool(mutex_, config_.directory);

    const string content = serialize_entry(value);
    if (!config_.max_message_size.is_zero() && content.size() > config_.max_message_size.bytes()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP message exceeds queue max_message_size"));
    }
    write_atomically(config_.directory, entry_path(value.id), content);
    return true;
}

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
