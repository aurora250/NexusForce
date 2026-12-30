#include <NeForce/core/system/console.hpp>
#include <NeForce/logging/log_sink.hpp>
#include "logging_gate.hpp"
#ifdef NEFORCE_PLATFORM_POSIX
#    include <syslog.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr color trace_clr(color::gray());
    constexpr color debug_clr(color::blue());
    constexpr color info_clr(color::green());
    constexpr color warn_clr(color::yellow());
    constexpr color error_clr(color::red());
    constexpr color fatal_clr(color::purple());
    constexpr color default_clr(color::white());

    template <typename T>
    enable_if_t<is_integral_v<T>, uint64_t> thread_id_value(const T id) noexcept {
        return static_cast<uint64_t>(id);
    }

    template <typename T>
    enable_if_t<!is_integral_v<T>, uint64_t> thread_id_value(const T id) noexcept {
        return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(id));
    }

#ifdef NEFORCE_PLATFORM_LINUX
    mutex syslog_sink_mutex;
    size_t syslog_sink_count = 0;

    int to_syslog_priority(const log_level level) {
        switch (level) {
            case log_level::TRACE:
            case log_level::DEBUG:
                return LOG_DEBUG;
            case log_level::INFO:
                return LOG_INFO;
            case log_level::WARN:
                return LOG_WARNING;
            case log_level::ERROR:
                return LOG_ERR;
            case log_level::FATAL:
                return LOG_CRIT;
            default:
                return LOG_INFO;
        }
    }
#endif

    void append_unsigned(string& out, uint64_t value, const size_t min_width = 0) {
        char buffer[24];
        size_t pos = sizeof(buffer);
        do {
            buffer[--pos] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0);
        while (sizeof(buffer) - pos < min_width) {
            buffer[--pos] = '0';
        }
        out.append(buffer + pos, sizeof(buffer) - pos);
    }

    void append_datetime(string& out, const datetime& dt) {
        char buffer[19];
        const auto year = static_cast<uint32_t>(dt.year().count());
        buffer[0] = static_cast<char>('0' + (year / 1000) % 10);
        buffer[1] = static_cast<char>('0' + (year / 100) % 10);
        buffer[2] = static_cast<char>('0' + (year / 10) % 10);
        buffer[3] = static_cast<char>('0' + year % 10);
        buffer[4] = '-';
        const auto month = static_cast<uint32_t>(dt.month().count());
        buffer[5] = static_cast<char>('0' + (month / 10) % 10);
        buffer[6] = static_cast<char>('0' + month % 10);
        buffer[7] = '-';
        const auto day = static_cast<uint32_t>(dt.day().count());
        buffer[8] = static_cast<char>('0' + (day / 10) % 10);
        buffer[9] = static_cast<char>('0' + day % 10);
        buffer[10] = ' ';
        const auto hours = static_cast<uint32_t>(dt.hour().count());
        buffer[11] = static_cast<char>('0' + (hours / 10) % 10);
        buffer[12] = static_cast<char>('0' + hours % 10);
        buffer[13] = ':';
        const auto minutes = static_cast<uint32_t>(dt.minute().count());
        buffer[14] = static_cast<char>('0' + (minutes / 10) % 10);
        buffer[15] = static_cast<char>('0' + minutes % 10);
        buffer[16] = ':';
        const auto seconds = static_cast<uint32_t>(dt.second().count());
        buffer[17] = static_cast<char>('0' + (seconds / 10) % 10);
        buffer[18] = static_cast<char>('0' + seconds % 10);
        out.append(buffer, 19);
    }

    string_view level_name(const log_level level) noexcept {
        switch (level) {
            case log_level::TRACE:
                return "TRACE";
            case log_level::DEBUG:
                return "DEBUG";
            case log_level::INFO:
                return "INFO";
            case log_level::WARN:
                return "WARN";
            case log_level::ERROR:
                return "ERROR";
            case log_level::FATAL:
                return "FATAL";
            case log_level::OFF:
                return "OFF";
            default:
                return "";
        }
    }

    string_view basename_of(const string_view path) {
        size_t last = 0;
        for (size_t i = 0; i < path.size(); ++i) {
            if (path[i] == '/' || path[i] == '\\') {
                last = i + 1;
            }
        }
        return path.substr(last);
    }

    size_t placeholder_reserve(const log_placeholder_kind kind, const string& ph, const log_event& event) {
        switch (kind) {
            case log_placeholder_kind::context: {
                if (!event.context) {
                    return 0;
                }
                const auto it = event.context->find(ph.substr(8));
                return it != event.context->end() ? it->second.size() : 0;
            }
            case log_placeholder_kind::time:
                return 19;
            case log_placeholder_kind::level:
                return 5;
            case log_placeholder_kind::file:
                return basename_of(string_view(event.loc.file_name())).size();
            case log_placeholder_kind::filepath:
                return string_view(event.loc.file_name()).size();
            case log_placeholder_kind::line:
            case log_placeholder_kind::thread:
                return 20;
            case log_placeholder_kind::func:
                return string_view(event.loc.func_name()).size();
            case log_placeholder_kind::name:
                return event.logger_name.size();
            case log_placeholder_kind::message:
                return event.message.size();
            case log_placeholder_kind::unknown:
                return ph.size() + 2;
            default:
                return 0;
        }
    }

    void append_placeholder(string& out, const log_placeholder_kind kind, const string& ph, const log_event& event) {
        switch (kind) {
            case log_placeholder_kind::context: {
                if (event.context) {
                    const auto it = event.context->find(ph.substr(8));
                    if (it != event.context->end()) {
                        out += it->second;
                    }
                }
                return;
            }
            case log_placeholder_kind::time:
                append_datetime(out, event.dt);
                return;
            case log_placeholder_kind::level:
                out += level_name(event.level);
                return;
            case log_placeholder_kind::file:
                out.append(basename_of(string_view(event.loc.file_name())));
                return;
            case log_placeholder_kind::filepath:
                out += event.loc.file_name();
                return;
            case log_placeholder_kind::line:
                append_unsigned(out, static_cast<uint64_t>(event.loc.line()));
                return;
            case log_placeholder_kind::func:
                out += event.loc.func_name();
                return;
            case log_placeholder_kind::thread:
                append_unsigned(out, thread_id_value(event.thread_id.native_handle()));
                return;
            case log_placeholder_kind::name:
                out += event.logger_name;
                return;
            case log_placeholder_kind::message:
                out += event.message;
                return;
            case log_placeholder_kind::unknown:
                out.push_back('{');
                out += ph;
                out.push_back('}');
                return;
            default:
                return;
        }
    }

    log_placeholder_kind classify_placeholder(const string& ph) {
        if (ph.size() > 8 && ph.view(0, 8) == "context.") {
            return log_placeholder_kind::context;
        }
        if (ph == "time") {
            return log_placeholder_kind::time;
        }
        if (ph == "level") {
            return log_placeholder_kind::level;
        }
        if (ph == "file") {
            return log_placeholder_kind::file;
        }
        if (ph == "filepath") {
            return log_placeholder_kind::filepath;
        }
        if (ph == "line") {
            return log_placeholder_kind::line;
        }
        if (ph == "func") {
            return log_placeholder_kind::func;
        }
        if (ph == "thread") {
            return log_placeholder_kind::thread;
        }
        if (ph == "name") {
            return log_placeholder_kind::name;
        }
        if (ph == "message") {
            return log_placeholder_kind::message;
        }
        return log_placeholder_kind::unknown;
    }
} // namespace


log_formatter::log_formatter(string pattern) :
pattern_(move(pattern)) {
    parse_pattern();
}

string log_formatter::format(const log_event& event) const {
    string result;
    format_to(event, result);
    return result;
}

void log_formatter::format_to(const log_event& event, string& result) const {
    if (parts_.size() == 1) {
        const auto& part = parts_[0];
        if (part.kind == log_placeholder_kind::message) {
            result = event.message;
            return;
        }
        if (part.kind == log_placeholder_kind::literal) {
            result = part.text;
            return;
        }
    }
    result.clear();
    if (result.capacity() < 32) {
        size_t reserve_size = 0;
        for (const auto& part: parts_) {
            reserve_size += part.is_placeholder ? placeholder_reserve(part.kind, part.text, event) : part.text.size();
        }
        if (result.capacity() < reserve_size) {
            result.reserve(reserve_size);
        }
    }
    for (const auto& part: parts_) {
        if (part.is_placeholder) {
            append_placeholder(result, part.kind, part.text, event);
        } else {
            result += part.text;
        }
    }
}

void log_formatter::parse_pattern() {
    parts_.clear();
    size_t pos = 0;
    while (pos < pattern_.size()) {
        const size_t start = pattern_.find('{', pos);
        if (start == string::npos) {
            parts_.emplace_back(false, pattern_.tail(pos));
            break;
        }
        if (start > pos) {
            parts_.emplace_back(false, pattern_.substr(pos, start - pos));
        }
        const size_t end = pattern_.find('}', start);
        if (end == string::npos) {
            parts_.emplace_back(false, pattern_.tail(start));
            break;
        }
        const string placeholder = pattern_.substr(start + 1, end - start - 1);
        parts_.emplace_back(true, placeholder, classify_placeholder(placeholder));
        pos = end + 1;
    }
}

void log_sink::set_formatter(unique_ptr<log_formatter> formatter) {
    inner::logging_gate_guard gate;
    lock<mutex> formatter_lock(formatter_mutex_);
    if (current_formatter_) {
        retired_formatters_.push_back(current_formatter_);
    }
    current_formatter_ = shared_ptr<log_formatter>(move(formatter));
    formatter_.store(const_cast<log_formatter*>(current_formatter_.get()), memory_order_release);
}

string log_sink::format_event(const log_event& event) const {
    if (const auto* const formatter = formatter_.load(memory_order_acquire)) {
        return formatter->format(event);
    }
    return default_sink_format(event);
}

void log_sink::format_event_into(const log_event& event, string& result) const {
    if (const auto* const formatter = formatter_.load(memory_order_acquire)) {
        formatter->format_to(event, result);
        return;
    }
    result = default_sink_format(event);
}

const color& level_color(const log_level level) {
    switch (level) {
        case log_level::TRACE:
            return trace_clr;
        case log_level::DEBUG:
            return debug_clr;
        case log_level::INFO:
            return info_clr;
        case log_level::WARN:
            return warn_clr;
        case log_level::ERROR:
            return error_clr;
        case log_level::FATAL:
            return fatal_clr;
        default:
            return default_clr;
    }
}

void console_sink::log(const log_event& event) {
    inner::logging_gate_guard gate;
    printcln(level_color(event.level), format_event(event));
}

void console_sink::flush() {
    inner::logging_gate_guard gate;
    console.flush();
}

#ifdef NEFORCE_PLATFORM_LINUX

syslog_sink::syslog_sink(string ident, const syslog_facility facility) :
ident_(move(ident)),
facility_(facility) {
    inner::logging_gate_guard gate;
    lock<mutex> lock(syslog_sink_mutex);
    ++syslog_sink_count;
}

syslog_sink::~syslog_sink() {
    inner::logging_gate_guard gate;
    lock<mutex> lock(syslog_sink_mutex);
    if (syslog_sink_count > 0) {
        --syslog_sink_count;
    }
    if (syslog_sink_count == 0) {
        ::closelog();
    }
}

void syslog_sink::log(const log_event& event) {
    inner::logging_gate_guard gate;
    const string formatted = format_event(event);
    const int priority = to_syslog_priority(event.level);
    lock<mutex> lock(syslog_sink_mutex);
    const char* ident_str = ident_.empty() ? nullptr : ident_.data();
    ::openlog(ident_str, LOG_PID | LOG_NDELAY, static_cast<int>(facility_));
    ::syslog(priority, "%s", formatted.data());
}

void syslog_sink::flush() {
    inner::logging_gate_guard gate;
    // no need to flush for syslog
}

#endif // NEFORCE_PLATFORM_LINUX

NEFORCE_END_NAMESPACE__
