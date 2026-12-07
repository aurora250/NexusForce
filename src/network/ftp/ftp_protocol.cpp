#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/ftp/ftp_protocol.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

namespace {
    string_view response_text(const string_view line) { return line.size() > 4 ? line.tail(4) : string_view{}; }

    bool has_digit_prefix(const string_view line, const int code) {
        if (line.size() < 3) {
            return false;
        }
        return line[0] == static_cast<char>('0' + (code / 100) % 10) &&
               line[1] == static_cast<char>('0' + (code / 10) % 10) && line[2] == static_cast<char>('0' + code % 10);
    }

    int parse_code(const string_view line) { return (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0'); }

    void append_line(ftp_response& response, const bool first, const string_view text) {
        if (!first) {
            response.message += '\n';
        }
        response.message += text;
    }
} // namespace


bool is_valid_reply_code(const int code) noexcept { return code >= 100 && code <= 599; }

bool is_positive_preliminary(const int code) noexcept { return code >= 100 && code < 200; }

bool is_positive_completion(const int code) noexcept { return code >= 200 && code < 300; }

bool is_intermediate(const int code) noexcept { return code >= 300 && code < 400; }

bool is_transient_negative(const int code) noexcept { return code >= 400 && code < 500; }

bool is_permanent_negative(const int code) noexcept { return code >= 500 && code < 600; }

ftp_response_parser::ftp_response_parser(const size_t max_lines) noexcept :
max_lines_(max_lines == 0 ? 1 : max_lines) {}

bool ftp_response_parser::feed_line(const string_view line) {
    if (complete_) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("FTP response parser already completed"));
    }
    if (++lines_ > max_lines_) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("FTP response exceeds the configured line limit"));
    }

    if (in_multiline_) {
        if (has_digit_prefix(line, expected_code_)) {
            if (line.size() >= 4 && line[3] == ' ') {
                append_line(response_, false, response_text(line));
                complete_ = true;
                return true;
            }
            if (line.size() >= 4 && line[3] == '-') {
                append_line(response_, false, response_text(line));
                return false;
            }
        }
        append_line(response_, false, line);
        return false;
    }

    if (line.size() < 3) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Malformed FTP response: line too short"));
    }
    for (size_t i = 0; i < 3; ++i) {
        if (line[i] < '0' || line[i] > '9') {
            NEFORCE_THROW_EXCEPTION(ftp_exception("Invalid FTP response: status code is not numeric"));
        }
    }

    const int code = parse_code(line);
    if (!is_valid_reply_code(code)) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Invalid FTP response: status code out of range"));
    }

    response_.code = code;
    if (line.size() == 3) {
        complete_ = true;
        return true;
    }
    if (line[3] != ' ' && line[3] != '-') {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Malformed FTP response: code must be followed by SP or '-'"));
    }
    if (line[3] == ' ') {
        response_.message = response_text(line);
        complete_ = true;
        return true;
    }

    in_multiline_ = true;
    expected_code_ = code;
    response_.message = response_text(line);
    return false;
}

const ftp_response& ftp_response_parser::response() const noexcept { return response_; }

bool ftp_response_parser::complete() const noexcept { return complete_; }

ftp_command ftp_command::parse(const string_view line) {
    if (line.empty()) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Empty FTP command line"));
    }
    for (size_t i = 0; i < line.size(); ++i) {
        const auto byte = static_cast<byte_t>(line[i]);
        if (byte < 0x20 || byte == 0x7F) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("FTP command line contains control characters"));
        }
    }
    if (line[0] == ' ') {
        NEFORCE_THROW_EXCEPTION(ftp_exception("FTP command line must not start with a space"));
    }

    const size_t space = line.find(' ');
    const string_view name = space == string_view::npos ? line : line.view(0, space);
    if (name.empty() || name.size() > 4) {
        NEFORCE_THROW_EXCEPTION(ftp_exception("Invalid FTP command verb length"));
    }
    for (size_t i = 0; i < name.size(); ++i) {
        if (!is_alpha(name[i])) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("Invalid FTP command verb"));
        }
    }

    ftp_command command;
    command.name = name;
    if (space != string_view::npos) {
        command.argument = line.tail(space + 1);
    }
    return command;
}

string ftp_command::to_string() const {
    string line = name;
    if (!argument.empty()) {
        line += ' ';
        line += argument;
    }
    line += "\r\n";
    return line;
}

bool ftp_command::is(const string_view command) const noexcept { return name.compare_ignore_case(command) == 0; }

bool is_valid_utf8(const string_view text) noexcept {
    size_t index = 0;
    while (index < text.size()) {
        const auto lead = static_cast<unsigned char>(text[index]);
        if (lead < 0x80) {
            ++index;
            continue;
        }

        size_t extra = 0;
        uint32_t code = 0;
        if ((lead & 0xE0) == 0xC0) {
            extra = 1;
            code = lead & 0x1F;
        } else if ((lead & 0xF0) == 0xE0) {
            extra = 2;
            code = lead & 0x0F;
        } else if ((lead & 0xF8) == 0xF0) {
            extra = 3;
            code = lead & 0x07;
        } else {
            return false;
        }
        if (index + extra >= text.size()) {
            return false;
        }
        for (size_t offset = 1; offset <= extra; ++offset) {
            const auto byte = static_cast<unsigned char>(text[index + offset]);
            if ((byte & 0xC0) != 0x80) {
                return false;
            }
            code = (code << 6) | (byte & 0x3F);
        }
        if ((extra == 1 && code < 0x80) || (extra == 2 && code < 0x800) || (extra == 3 && code < 0x10000)) {
            return false;
        }
        if (code >= 0xD800 && code <= 0xDFFF) {
            return false;
        }
        if (code > 0x10FFFF) {
            return false;
        }
        index += extra + 1;
    }
    return true;
}

string parse_pwd_path(const string_view message) {
    for (size_t i = 0; i < message.size(); ++i) {
        const auto byte = static_cast<unsigned char>(message[i]);
        if (byte < 0x20 || byte == 0x7F) {
            NEFORCE_THROW_EXCEPTION(ftp_exception("PWD path contains control characters"));
        }
    }
    if (message.empty() || message[0] != '"') {
        return string{message};
    }

    string path;
    size_t i = 1;
    while (i < message.size()) {
        const char ch = message[i];
        if (ch == '"') {
            if (i + 1 < message.size() && message[i + 1] == '"') {
                path += '"';
                i += 2;
                continue;
            }
            return path;
        }
        path += ch;
        ++i;
    }
    return path;
}

string netascii_to_local(const string_view data, const bool windows_newline) {
    const char* newline = windows_newline ? "\r\n" : "\n";
    string result;
    result.reserve(data.size());
    for (size_t i = 0; i < data.size(); ++i) {
        const char ch = data[i];
        if (ch != '\r') {
            result += ch;
            continue;
        }
        if (i + 1 < data.size() && data[i + 1] == '\n') {
            result += newline;
            ++i;
            continue;
        }
        if (i + 1 < data.size() && data[i + 1] == '\0') {
            result += '\r';
            ++i;
            continue;
        }
        result += '\r';
    }
    return result;
}

string local_to_netascii(const string_view data, const bool windows_newline) {
    string result;
    result.reserve(data.size() + data.size() / 16);
    for (size_t i = 0; i < data.size(); ++i) {
        const char ch = data[i];
        if (ch == '\r') {
            if (windows_newline && i + 1 < data.size() && data[i + 1] == '\n') {
                result += "\r\n";
                ++i;
                continue;
            }
            result += '\r';
            result += '\0';
            continue;
        }
        if (ch == '\n') {
            result += "\r\n";
            continue;
        }
        result += ch;
    }
    return result;
}

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
