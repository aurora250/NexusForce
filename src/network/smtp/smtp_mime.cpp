#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/encoding/percent.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/string/codepoint.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
#include <NeForce/network/smtp/smtp_mime.hpp>
#include <ctime>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

namespace {
    constexpr auto max_header_bytes = 64_KB;
    constexpr size_t max_mime_depth = 32;
    constexpr size_t max_mime_parts = 1024;
    constexpr size_t base64_line_length = 76;
    constexpr size_t filename_parameter_chunk = 60;
    constexpr string_view crlf = "\r\n";

    struct header_field {
        string name;
        string value;
    };

    struct parsed_head {
        vector<header_field> fields;
        string_view body;
    };

    struct mime_parameter {
        string name;
        string value;
    };

    struct media_type {
        string type;
        string subtype;
        string full;
        vector<mime_parameter> parameters;
    };

    struct mime_entity {
        vector<pair<string, string>> headers;
        string body;
    };

    struct text_payload {
        string content;
        string encoding;
    };

    struct parsed_addresses {
        vector<smtp_mailbox> mailboxes;
        vector<smtp_mail_group> groups;
    };

    NEFORCE_NODISCARD int hex_value(const char ch) noexcept {
        if (ch >= '0' && ch <= '9') {
            return ch - '0';
        }
        if (ch >= 'a' && ch <= 'f') {
            return ch - 'a' + 10;
        }
        return ch - 'A' + 10;
    }

    NEFORCE_NODISCARD char hex_digit(const unsigned value) noexcept {
        return static_cast<char>(value < 10 ? '0' + value : 'A' + (value - 10));
    }

    NEFORCE_NODISCARD string hex_uint64(uint64_t value) {
        char buffer[17]{};
        for (int index = 15; index >= 0; --index) {
            buffer[index] = hex_digit(static_cast<unsigned>(value & 0x0FU));
            value >>= 4;
        }
        return string(buffer, 16);
    }

    // RFC 5322 field-name: printable US-ASCII except colon.
    NEFORCE_NODISCARD bool is_field_name_char(const char ch) noexcept {
        const auto value = static_cast<unsigned char>(ch);
        return value >= 33 && value <= 126 && ch != ':';
    }

    // RFC 2045 token character; excludes tspecials.
    NEFORCE_NODISCARD bool is_mime_token_char(const char ch) noexcept {
        const auto value = static_cast<unsigned char>(ch);
        if (value <= 32 || value >= 127) {
            return false;
        }
        switch (ch) {
            case '(':
            case ')':
            case '<':
            case '>':
            case '@':
            case ',':
            case ';':
            case ':':
            case '\\':
            case '"':
            case '/':
            case '[':
            case ']':
            case '?':
            case '=':
                return false;
            default:
                return true;
        }
    }

    // RFC 5987 attr-char, the only bytes emitted literally by encode_rfc2231().
    NEFORCE_NODISCARD bool is_attribute_char(const char ch) noexcept {
        if (is_alpha(ch) || is_digit(ch)) {
            return true;
        }
        switch (ch) {
            case '!':
            case '#':
            case '$':
            case '&':
            case '+':
            case '-':
            case '.':
            case '^':
            case '_':
            case '`':
            case '|':
            case '~':
                return true;
            default:
                return false;
        }
    }

    void validate_header_name(const string_view name) {
        if (name.empty()) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("MIME header name must not be empty"));
        }
        for (const char ch: name) {
            if (!is_field_name_char(ch)) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid character in MIME header name"));
            }
        }
    }

    void validate_header_value(const string_view value, const string_view field) {
        for (const char ch: value) {
            if (ch == '\r' || ch == '\n') {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception(string("CR/LF is not allowed in ") + string(field)));
            }
            if (ch != '\t' && is_cntrl(ch)) {
                NEFORCE_THROW_EXCEPTION(
                        smtp_mime_exception(string("control character is not allowed in ") + string(field)));
            }
        }
    }

    void validate_address(const string_view address, const string_view field) {
        if (address.empty()) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception(string(field) + " address must not be empty"));
        }
        for (const char ch: address) {
            if (ch != '\t' && is_cntrl(ch)) {
                NEFORCE_THROW_EXCEPTION(
                        smtp_mime_exception(string("control character is not allowed in ") + string(field)));
            }
            if (ch == '<' || ch == '>' || ch == ',' || ch == ';') {
                NEFORCE_THROW_EXCEPTION(
                        smtp_mime_exception(string("invalid character in ") + string(field) + " address"));
            }
        }
    }

    void validate_filename(const string_view filename) {
        for (const char ch: filename) {
            if (ch != '\t' && is_cntrl(ch)) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("control character is not allowed in attachment filename"));
            }
        }
    }

    NEFORCE_NODISCARD bool is_mime_type_token(const string_view text) noexcept {
        if (text.empty()) {
            return false;
        }
        for (const char ch: text) {
            if (!is_mime_token_char(ch)) {
                return false;
            }
        }
        return true;
    }

    void validate_content_type(const string_view content_type) {
        const string_view value = content_type.trim_if(is_blank<char>);
        if (value.empty()) {
            return;
        }
        const size_t slash = value.find('/');
        if (slash == string::npos) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("MIME content type must contain a slash"));
        }
        if (!is_mime_type_token(value.view(0, slash)) || !is_mime_type_token(value.view(slash + 1))) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid MIME content type: "_s + value));
        }
    }

    void validate_content_id(const string_view content_id) {
        for (const char ch: content_id) {
            if (ch == '<' || ch == '>' || is_cntrl(ch) || ch == ' ') {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid character in Content-ID"));
            }
        }
    }

    NEFORCE_NODISCARD string normalize_content_id(const string_view value) {
        string result = value.trim_if(is_blank<char>);
        if (result.size() >= 2 && result[0] == '<' && result[result.size() - 1] == '>') {
            result = result.view(1, result.size() - 2).trim_if(is_blank<char>);
        }
        validate_content_id(result.view());
        return result;
    }

    NEFORCE_NODISCARD size_t find_eol(const string_view text, const size_t start) noexcept {
        const size_t cr = text.find('\r', start);
        const size_t lf = text.find('\n', start);
        if (cr == string_view::npos) {
            return lf;
        }
        if (lf == string_view::npos) {
            return cr;
        }
        return cr < lf ? cr : lf;
    }

    NEFORCE_NODISCARD size_t advance_line(const string_view text, const size_t eol) noexcept {
        size_t next = eol + 1;
        if (text[eol] == '\r' && next < text.size() && text[next] == '\n') {
            ++next;
        }
        return next;
    }

    NEFORCE_NODISCARD parsed_head parse_head(const string_view raw) {
        parsed_head result;
        size_t position = 0;
        size_t header_bytes = 0;
        bool active = false;
        string current_name;
        string current_value;

        const auto finish_field = [&]() {
            if (active) {
                result.fields.push_back({move(current_name), move(current_value)});
                current_name.clear();
                current_value.clear();
                active = false;
            }
        };

        while (position < raw.size()) {
            const size_t eol = find_eol(raw, position);
            const size_t line_end = eol == string_view::npos ? raw.size() : eol;
            const string_view line = raw.substr(position, line_end - position);
            const size_t next = eol == string_view::npos ? raw.size() : advance_line(raw, eol);

            if (line.empty()) {
                finish_field();
                result.body = raw.substr(next);
                return result;
            }

            header_bytes += line.size() + 2;
            if (header_bytes > max_header_bytes.bytes()) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("MIME header block is too large"));
            }

            if (line[0] == ' ' || line[0] == '\t') {
                if (!active) {
                    NEFORCE_THROW_EXCEPTION(smtp_mime_exception("MIME header continuation without a preceding field"));
                }
                size_t offset = 1;
                while (offset < line.size() && is_blank(line[offset])) {
                    ++offset;
                }
                if (!current_value.empty()) {
                    current_value += ' ';
                }
                current_value += line.substr(offset);
            } else {
                finish_field();
                const size_t colon = line.find(':');
                if (colon == string_view::npos) {
                    NEFORCE_THROW_EXCEPTION(smtp_mime_exception("MIME header line is missing a colon"));
                }
                current_name = string(line.substr(0, colon));
                validate_header_name(current_name.view());
                string_view value = line.substr(colon + 1);
                while (!value.empty() && is_blank(value[0])) {
                    value = value.substr(1);
                }
                while (!value.empty() && is_blank(value[value.size() - 1])) {
                    value = value.substr(0, value.size() - 1);
                }
                current_value = string(value);
                active = true;
            }
            position = next;
        }
        finish_field();
        return result;
    }

    NEFORCE_NODISCARD const header_field* find_header(const vector<header_field>& fields, const string_view name) {
        for (const auto& field: fields) {
            if (field.name.compare_ignore_case(name) == 0) {
                return &field;
            }
        }
        return nullptr;
    }

    NEFORCE_NODISCARD const mime_parameter* find_parameter(const vector<mime_parameter>& parameters,
                                                           const string_view name) {
        for (const auto& parameter: parameters) {
            if (parameter.name.compare_ignore_case(name) == 0) {
                return &parameter;
            }
        }
        return nullptr;
    }

    // Parses "token; name=value; name=\"quoted value\"" into a leading token and a parameter list.
    // Quoted strings support backslash escaping and an unterminated quote is a hard error.
    void parse_parameter_list(const string_view input, string& leading, vector<mime_parameter>& parameters) {
        parameters.clear();
        size_t position = 0;
        while (position < input.size() && is_blank(input[position])) {
            ++position;
        }
        const size_t token_start = position;
        while (position < input.size() && input[position] != ';') {
            ++position;
        }
        leading = input.substr(token_start, position - token_start).trim_if(is_blank<char>);
        if (leading.empty()) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("MIME header value is empty"));
        }

        while (position < input.size()) {
            if (input[position] != ';') {
                ++position;
                continue;
            }
            ++position;
            while (position < input.size() && is_blank(input[position])) {
                ++position;
            }
            if (position >= input.size()) {
                break;
            }

            const size_t name_start = position;
            while (position < input.size() && is_mime_token_char(input[position])) {
                ++position;
            }
            if (position == name_start) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid MIME parameter name"));
            }
            mime_parameter parameter;
            parameter.name = string{input.substr(name_start, position - name_start)}.trim_if(is_blank<char>);

            while (position < input.size() && is_blank(input[position])) {
                ++position;
            }
            if (position >= input.size() || input[position] != '=') {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("MIME parameter is missing '='"));
            }
            ++position;
            while (position < input.size() && is_blank(input[position])) {
                ++position;
            }

            string value;
            if (position < input.size() && input[position] == '"') {
                ++position;
                bool closed = false;
                while (position < input.size()) {
                    const char ch = input[position++];
                    if (ch == '\\') {
                        if (position >= input.size()) {
                            break;
                        }
                        value += input[position++];
                    } else if (ch == '"') {
                        closed = true;
                        break;
                    } else {
                        value += ch;
                    }
                }
                if (!closed) {
                    NEFORCE_THROW_EXCEPTION(smtp_mime_exception("unterminated quoted MIME parameter"));
                }
                while (position < input.size() && is_blank(input[position])) {
                    ++position;
                }
                if (position < input.size() && input[position] != ';') {
                    NEFORCE_THROW_EXCEPTION(smtp_mime_exception("garbage after quoted MIME parameter"));
                }
            } else {
                const size_t value_start = position;
                while (position < input.size() && input[position] != ';') {
                    ++position;
                }
                value = input.substr(value_start, position - value_start).trim_if(is_blank<char>);
            }
            parameter.value = move(value);
            parameters.push_back(move(parameter));
        }
    }

    NEFORCE_NODISCARD string decode_percent_value(const string_view value) {
        const optional<byte_vector> decoded = percent::try_decode(value);
        if (!decoded.has_value()) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid percent-encoded MIME parameter"));
        }
        const byte_vector& bytes = decoded.value();
        if (bytes.empty()) {
            return {};
        }
        return string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

    NEFORCE_NODISCARD string decode_charset(string_view charset, string_view bytes);

    NEFORCE_NODISCARD string strip_extended_prefix(const string_view value) {
        const size_t first = value.find('\'');
        if (first == string_view::npos) {
            return string(value);
        }
        const size_t second = value.find('\'', first + 1);
        if (second == string_view::npos) {
            return string(value);
        }
        return string(value.substr(second + 1));
    }

    NEFORCE_NODISCARD string extended_parameter_charset(const string_view value) {
        const size_t first = value.find('\'');
        if (first == string_view::npos || first == 0) {
            return {};
        }
        const size_t second = value.find('\'', first + 1);
        if (second == string_view::npos) {
            return {};
        }
        return string(value.substr(0, first));
    }

    NEFORCE_NODISCARD string decode_extended_parameter(const string_view value) {
        const string stripped = strip_extended_prefix(value);
        string bytes = decode_percent_value(stripped.view());
        const string charset = extended_parameter_charset(value);
        if (!charset.empty()) {
            const string converted = decode_charset(charset.view(), bytes.view());
            if (!converted.empty() || bytes.empty()) {
                return converted;
            }
        }
        return move(bytes);
    }

    // Resolves "name", "name*", and RFC 2231 "name*0*; name*1*" continuations.
    NEFORCE_NODISCARD string resolve_extended_parameter(const vector<mime_parameter>& parameters,
                                                        const string_view base) {
        string exact_value;
        if (const mime_parameter* exact = find_parameter(parameters, base)) {
            exact_value = decode_rfc2047(exact->value.view());
            if (!exact_value.empty()) {
                return exact_value;
            }
        }

        map<size_t, pair<bool, string>> pieces;
        for (const auto& parameter: parameters) {
            const string_view name = parameter.name.view();
            if (!name.starts_with(base) || name.size() <= base.size() || name[base.size()] != '*') {
                continue;
            }
            string_view suffix = name.substr(base.size() + 1);
            if (suffix.empty()) {
                const string value = decode_extended_parameter(parameter.value.view());
                if (!value.empty()) {
                    return value;
                }
                continue;
            }
            bool extended = false;
            if (suffix[suffix.size() - 1] == '*') {
                extended = true;
                suffix = suffix.substr(0, suffix.size() - 1);
            }
            if (suffix.empty()) {
                continue;
            }
            size_t index = 0;
            bool valid = true;
            for (const char ch: suffix) {
                if (!is_digit(ch)) {
                    valid = false;
                    break;
                }
                index = index * 10 + static_cast<size_t>(ch - '0');
                if (index > 999) {
                    valid = false;
                    break;
                }
            }
            if (!valid) {
                continue;
            }
            pieces[index] = {extended, parameter.value};
        }

        if (pieces.empty()) {
            return exact_value;
        }

        bool all_extended = true;
        for (const auto& piece: pieces) {
            if (!piece.second.first) {
                all_extended = false;
                break;
            }
        }
        if (all_extended) {
            // RFC 2231 sections are concatenated before percent-decoding, so a %XX triplet may span sections.
            string encoded;
            string charset;
            bool first_piece = true;
            for (const auto& piece: pieces) {
                if (first_piece) {
                    charset = extended_parameter_charset(piece.second.second.view());
                    encoded += strip_extended_prefix(piece.second.second.view());
                    first_piece = false;
                } else {
                    encoded += piece.second.second;
                }
            }
            string bytes = decode_percent_value(encoded.view());
            if (!charset.empty()) {
                const string converted = decode_charset(charset.view(), bytes.view());
                if (!converted.empty() || bytes.empty()) {
                    return converted;
                }
            }
            return move(bytes);
        }

        string result;
        bool first = true;
        for (const auto& piece: pieces) {
            const bool extended = piece.second.first;
            const string& raw = piece.second.second;
            if (first) {
                first = false;
                if (extended) {
                    result += decode_extended_parameter(raw.view());
                    continue;
                }
            }
            if (extended) {
                result += decode_percent_value(raw.view());
            } else {
                result += raw;
            }
        }
        return result;
    }

    NEFORCE_NODISCARD string resolve_filename(const media_type& content_type,
                                              const vector<mime_parameter>& disposition_parameters) {
        string filename = resolve_extended_parameter(disposition_parameters, "filename");
        if (filename.empty()) {
            filename = resolve_extended_parameter(content_type.parameters, "name");
        }
        return filename.trim_if(is_blank<char>);
    }

    NEFORCE_NODISCARD media_type parse_media_type(const string_view value) {
        string leading;
        vector<mime_parameter> parameters;
        parse_parameter_list(value, leading, parameters);

        const size_t slash = leading.find('/');
        if (slash == string::npos) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("MIME content type must contain a slash"));
        }
        media_type result;
        result.type = leading.substr(0, slash).lowercase();
        result.subtype = leading.substr(slash + 1).lowercase();
        if (!is_mime_type_token(result.type.view()) || !is_mime_type_token(result.subtype.view())) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid MIME content type: " + leading));
        }
        result.full = result.type + "/" + result.subtype;
        result.parameters = move(parameters);
        return result;
    }

    NEFORCE_NODISCARD media_type default_media_type() {
        media_type result;
        result.type = "text";
        result.subtype = "plain";
        result.full = "text/plain";
        return result;
    }

    NEFORCE_NODISCARD bool is_bchar(const char ch) noexcept {
        if (is_alpha(ch) || is_digit(ch)) {
            return true;
        }
        switch (ch) {
            case '\'':
            case '(':
            case ')':
            case '+':
            case '_':
            case ',':
            case '-':
            case '.':
            case '/':
            case ':':
            case '=':
            case '?':
            case ' ':
                return true;
            default:
                return false;
        }
    }

    NEFORCE_NODISCARD bool is_valid_boundary(const string_view boundary) noexcept {
        if (boundary.empty() || boundary.size() > 70) {
            return false;
        }
        for (const char ch: boundary) {
            if (!is_bchar(ch)) {
                return false;
            }
        }
        return boundary[boundary.size() - 1] != ' ';
    }

    NEFORCE_NODISCARD string normalize_crlf(const string_view text) {
        string result;
        result.reserve(text.size() + 8);
        for (size_t index = 0; index < text.size(); ++index) {
            const char ch = text[index];
            if (ch == '\r') {
                if (index + 1 < text.size() && text[index + 1] == '\n') {
                    ++index;
                }
                result += "\r\n";
            } else if (ch == '\n') {
                result += "\r\n";
            } else {
                result += ch;
            }
        }
        return result;
    }

    NEFORCE_NODISCARD bool is_seven_bit_text(const string_view text) noexcept {
        size_t line_length = 0;
        for (size_t index = 0; index < text.size(); ++index) {
            const auto byte = static_cast<unsigned char>(text[index]);
            if (byte == '\r') {
                if (index + 1 < text.size() && text[index + 1] == '\n') {
                    ++index;
                }
                line_length = 0;
                continue;
            }
            if (byte == '\n') {
                line_length = 0;
                continue;
            }
            if (byte == '\t') {
                ++line_length;
            } else if (byte < 0x20 || byte > 0x7E) {
                return false;
            } else {
                ++line_length;
            }
            if (line_length > 76) {
                return false;
            }
        }
        return true;
    }

    void append_quoted_printable_line(string& output, const string_view line) {
        size_t trailing = line.size();
        while (trailing > 0 && (line[trailing - 1] == ' ' || line[trailing - 1] == '\t')) {
            --trailing;
        }

        size_t column = 0;
        for (size_t index = 0; index < line.size(); ++index) {
            const auto byte = static_cast<unsigned char>(line[index]);
            const bool printable = (byte >= 33 && byte <= 60) || (byte >= 62 && byte <= 126);
            const bool safe_whitespace = (byte == ' ' || byte == '\t') && index < trailing;

            string token;
            if (printable || safe_whitespace) {
                token.push_back(static_cast<char>(byte));
            } else {
                token += '=';
                token += hex_digit(static_cast<unsigned>(byte >> 4));
                token += hex_digit(static_cast<unsigned>(byte & 0x0FU));
            }

            if (column + token.size() > base64_line_length - 1) {
                output += "=\r\n";
                column = 0;
            }
            output += token;
            column += token.size();
        }
    }

    NEFORCE_NODISCARD string base64_wrapped(const const_byte_view data) {
        const string encoded = base64_encode(data);
        string result;
        result.reserve(encoded.size() + encoded.size() / base64_line_length * 2);
        for (size_t offset = 0; offset < encoded.size(); offset += base64_line_length) {
            if (offset != 0) {
                result += crlf;
            }
            result += encoded.view(offset, base64_line_length);
        }
        return result;
    }

    NEFORCE_NODISCARD text_payload encode_text_payload(const string_view text) {
        const string normalized = normalize_crlf(text);
        text_payload payload;
        if (is_seven_bit_text(normalized.view())) {
            payload.content = normalized;
            payload.encoding = "7bit";
        } else {
            payload.content = quote_printable_encode(normalized.view());
            payload.encoding = "quoted-printable";
        }
        return payload;
    }

    NEFORCE_NODISCARD string two_digit(const int value) {
        string result;
        result += static_cast<char>('0' + (value / 10) % 10);
        result += static_cast<char>('0' + value % 10);
        return result;
    }

    NEFORCE_NODISCARD string format_date() {
        // TODO: use datetime instead
        const auto seconds = system_clock::to_seconds(system_clock::now());
        const auto value = static_cast<::time_t>(seconds.count());
        ::tm gmt{};
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::gmtime_s(&gmt, &value);
#else
        ::gmtime_r(&value, &gmt);
#endif
        static constexpr string_view weekdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        static constexpr string_view months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                                 "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        const int weekday = gmt.tm_wday >= 0 && gmt.tm_wday < 7 ? gmt.tm_wday : 0;
        const int month = gmt.tm_mon >= 0 && gmt.tm_mon < 12 ? gmt.tm_mon : 0;
        string result(weekdays[weekday]);
        result += ", ";
        result += two_digit(gmt.tm_mday);
        result += ' ';
        result += months[month];
        result += ' ';
        result += to_string(gmt.tm_year + 1900);
        result += ' ';
        result += two_digit(gmt.tm_hour);
        result += ':';
        result += two_digit(gmt.tm_min);
        result += ':';
        result += two_digit(gmt.tm_sec);
        result += " +0000";
        return result;
    }

    NEFORCE_NODISCARD string format_message_id() {
        return "<" + hex_uint64(secret::next_uint64()) + "." + to_string(process::current_id()) + "@nexusforce.local>";
    }

    NEFORCE_NODISCARD string format_content_id() {
        return hex_uint64(secret::next_uint64()) + "." + hex_uint64(secret::next_uint64()) + "@nexusforce.local";
    }

    NEFORCE_NODISCARD string generate_boundary(const vector<string>& forbidden) {
        for (size_t attempt = 0; attempt < 64; ++attempt) {
            const string candidate =
                    "=_NexusForce_" + hex_uint64(secret::next_uint64()) + hex_uint64(secret::next_uint64());
            bool clash = false;
            for (const auto& item: forbidden) {
                if (item.find(candidate) != string::npos) {
                    clash = true;
                    break;
                }
            }
            if (!clash) {
                return candidate;
            }
        }
        NEFORCE_THROW_EXCEPTION(smtp_mime_exception("unable to generate a unique MIME boundary"));
    }

    NEFORCE_NODISCARD string add_boundary(vector<string>& forbidden) {
        const string boundary = generate_boundary(forbidden);
        forbidden.push_back(boundary);
        return boundary;
    }

    NEFORCE_NODISCARD bool needs_display_name_quotes(const string_view name) noexcept {
        if (name.empty()) {
            return false;
        }
        if (is_blank(name[0]) || is_blank(name[name.size() - 1])) {
            return true;
        }
        for (const char ch: name) {
            switch (ch) {
                case '(':
                case ')':
                case '<':
                case '>':
                case '@':
                case ',':
                case ';':
                case ':':
                case '\\':
                case '"':
                case '.':
                case '[':
                case ']':
                    return true;
                default:
                    break;
            }
        }
        return false;
    }

    NEFORCE_NODISCARD string quote_display_name(const string_view name) {
        string result;
        result.reserve(name.size() + 2);
        result += '"';
        for (const char ch: name) {
            if (ch == '"' || ch == '\\') {
                result += '\\';
            }
            result += ch;
        }
        result += '"';
        return result;
    }

    NEFORCE_NODISCARD string format_display_name(const string& name) {
        string display = encode_rfc2047(name.view());
        if (display == name && needs_display_name_quotes(display.view())) {
            display = quote_display_name(display.view());
        }
        return display;
    }

    NEFORCE_NODISCARD string format_mailbox(const smtp_mailbox& mailbox) {
        if (mailbox.name.empty()) {
            return mailbox.address;
        }
        return format_display_name(mailbox.name) + " <" + mailbox.address + ">";
    }

    NEFORCE_NODISCARD string format_mail_group(const smtp_mail_group& group) {
        string result = format_display_name(group.name);
        result += ':';
        bool first = true;
        for (const auto& member: group.members) {
            if (member.address.empty()) {
                continue;
            }
            if (first) {
                result += ' ';
                first = false;
            } else {
                result += ", ";
            }
            result += format_mailbox(member);
        }
        result += ';';
        return result;
    }

    NEFORCE_NODISCARD string format_address_list(const vector<smtp_mailbox>& mailboxes,
                                                 const vector<smtp_mail_group>& groups) {
        string result;
        bool first = true;
        for (const auto& mailbox: mailboxes) {
            if (mailbox.address.empty()) {
                continue;
            }
            if (!first) {
                result += ", ";
            }
            first = false;
            result += format_mailbox(mailbox);
        }
        for (const auto& group: groups) {
            if (!first) {
                result += ", ";
            }
            first = false;
            result += format_mail_group(group);
        }
        return result;
    }

    NEFORCE_NODISCARD string format_filename_parameter(const string_view filename) {
        bool simple = !filename.empty();
        for (const char ch: filename) {
            const auto byte = static_cast<unsigned char>(ch);
            if (byte < 0x20 || byte > 0x7E) {
                simple = false;
                break;
            }
            if (ch == '"' || ch == '\\') {
                simple = false;
                break;
            }
        }
        if (simple && filename.size() <= filename_parameter_chunk) {
            string result = "filename=\"";
            result += filename;
            result += '"';
            return result;
        }

        const string encoded = encode_rfc2231(filename);
        if (encoded.size() <= filename_parameter_chunk) {
            return "filename*=" + encoded;
        }

        string result;
        size_t position = 0;
        size_t index = 0;
        while (position < encoded.size()) {
            size_t length = encoded.size() - position;
            length = min(length, filename_parameter_chunk);
            // Never split a %XX triplet across RFC 2231 continuation sections.
            if (position + length < encoded.size() && length >= 1 && encoded[position + length - 1] == '%') {
                --length;
            } else if (position + length < encoded.size() && length >= 2 && encoded[position + length - 2] == '%') {
                length -= 2;
            }
            if (length == 0) {
                length = 1;
            }
            if (index != 0) {
                result += "; ";
            }
            result += "filename*";
            result += to_string(index);
            result += "*=";
            result += encoded.view(position, length);
            position += length;
            ++index;
        }
        return result;
    }

    // RFC 2047 encoded-word budget: "=?charset?B?" + base64 + "?=" must stay within 75 bytes.
    NEFORCE_NODISCARD size_t encoded_word_base64_budget(const string_view charset) noexcept {
        const size_t overhead = 2 + charset.size() + 3 + 2;
        if (overhead + 4 >= 75) {
            return 0;
        }
        return ((75 - overhead) / 4) * 3;
    }

    NEFORCE_NODISCARD string encode_q_encoded_word(const string_view text) {
        string result;
        result.reserve(text.size());
        for (const char ch: text) {
            const auto byte = static_cast<unsigned char>(ch);
            if (ch == ' ') {
                result += '_';
            } else if ((byte >= 33 && byte <= 60) || (byte >= 62 && byte <= 126)) {
                result += ch;
            } else {
                result += '=';
                result += hex_digit(static_cast<unsigned>(byte >> 4));
                result += hex_digit(static_cast<unsigned>(byte & 0x0FU));
            }
        }
        return result;
    }

    NEFORCE_NODISCARD string decode_q_encoded_word(const string_view text) {
        string result;
        result.reserve(text.size());
        for (size_t index = 0; index < text.size(); ++index) {
            const char ch = text[index];
            if (ch == '_') {
                result += ' ';
            } else if (ch == '=') {
                if (index + 2 >= text.size() || !is_xdigit(text[index + 1]) || !is_xdigit(text[index + 2])) {
                    NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid RFC 2047 Q encoded-word"));
                }
                result += static_cast<char>((hex_value(text[index + 1]) << 4) | hex_value(text[index + 2]));
                index += 2;
            } else {
                result += ch;
            }
        }
        return result;
    }

    NEFORCE_NODISCARD string decode_charset(const string_view charset, const string_view bytes) {
        if (charset.compare_ignore_case("UTF-8") == 0 || charset.compare_ignore_case("UTF8") == 0 ||
            charset.compare_ignore_case("US-ASCII") == 0 || charset.compare_ignore_case("ASCII") == 0) {
            return string(bytes);
        }
        if (charset.compare_ignore_case("ISO-8859-1") == 0 || charset.compare_ignore_case("LATIN1") == 0) {
            string result;
            result.reserve(bytes.size());
            for (const char ch: bytes) {
                codepoint(static_cast<unsigned char>(ch)).append_to(result);
            }
            return result;
        }
        return {};
    }

    NEFORCE_NODISCARD string decode_transfer_encoding(const string_view body, const string_view encoding) {
        const string trimmed = encoding.trim_if(is_blank<char>);
        const string value = trimmed.lowercase();
        if (value.empty() || value == "7bit" || value == "8bit" || value == "binary") {
            return string(body);
        }
        if (value == "base64") {
            try {
                const byte_vector decoded = base64::decode(body);
                if (decoded.empty()) {
                    return {};
                }
                return string(reinterpret_cast<const char*>(decoded.data()), decoded.size());
            } catch (const exception&) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid base64 MIME body"));
            }
        }
        if (value == "quoted-printable") {
            return quote_printable_decode(body);
        }
        NEFORCE_THROW_EXCEPTION(smtp_mime_exception("unsupported content-transfer-encoding: " + value));
    }

    NEFORCE_NODISCARD bool is_boundary_line(const string_view line, const string_view delimiter, bool& closing) {
        if (!line.starts_with(delimiter)) {
            return false;
        }
        string_view rest = line.substr(delimiter.size());
        while (!rest.empty() && is_blank(rest[rest.size() - 1])) {
            rest = rest.substr(0, rest.size() - 1);
        }
        if (rest.empty()) {
            closing = false;
            return true;
        }
        if (rest == "--") {
            closing = true;
            return true;
        }
        return false;
    }

    NEFORCE_NODISCARD vector<string_view> split_multipart(const string_view body, const string_view boundary) {
        const string delimiter = "--" + string(boundary);
        vector<string_view> parts;
        size_t position = 0;
        size_t part_start = string_view::npos;
        bool closed = false;

        while (position < body.size()) {
            const size_t eol = find_eol(body, position);
            const size_t line_end = eol == string_view::npos ? body.size() : eol;
            const string_view line = body.substr(position, line_end - position);
            const size_t next = eol == string_view::npos ? body.size() : advance_line(body, eol);

            bool closing = false;
            if (is_boundary_line(line, delimiter.view(), closing)) {
                if (part_start != string_view::npos) {
                    size_t end = position;
                    if (end >= 2 && body[end - 2] == '\r' && body[end - 1] == '\n') {
                        end -= 2;
                    } else if (end >= 1 && (body[end - 1] == '\n' || body[end - 1] == '\r')) {
                        end -= 1;
                    }
                    if (end < part_start) {
                        NEFORCE_THROW_EXCEPTION(smtp_mime_exception("malformed multipart part"));
                    }
                    parts.push_back(body.substr(part_start, end - part_start));
                }
                if (closing) {
                    closed = true;
                    break;
                }
                part_start = next;
                if (parts.size() > max_mime_parts) {
                    NEFORCE_THROW_EXCEPTION(smtp_mime_exception("too many MIME parts"));
                }
            }
            if (eol == string_view::npos) {
                break;
            }
            position = next;
        }

        if (!closed) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("multipart body is missing the terminating boundary"));
        }
        return parts;
    }

    NEFORCE_NODISCARD string parse_display_name(const string_view text) {
        const string trimmed = text.trim_if(is_blank<char>);
        string display = trimmed;
        if (display.size() >= 2 && display[0] == '"' && display[display.size() - 1] == '"') {
            string unquoted;
            unquoted.reserve(display.size() - 2);
            for (size_t index = 1; index + 1 < display.size(); ++index) {
                if (display[index] == '\\' && index + 2 < display.size()) {
                    ++index;
                }
                unquoted += display[index];
            }
            display = move(unquoted);
        }
        return decode_rfc2047(display.view());
    }

    NEFORCE_NODISCARD smtp_mailbox parse_mailbox(const string_view text) {
        const string trimmed = text.trim_if(is_blank<char>);
        smtp_mailbox result;
        const size_t left = trimmed.find('<');
        if (left != string::npos) {
            const size_t right = trimmed.find('>', left + 1);
            if (right == string::npos) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("malformed mailbox: missing '>'"));
            }
            result.address = trimmed.view(left + 1, right - left - 1).trim_if(is_blank<char>);
            result.name = parse_display_name(trimmed.view(0, left));
        } else {
            result.address = trimmed;
        }
        return result;
    }

    NEFORCE_NODISCARD vector<smtp_mailbox> parse_mailbox_list(const string_view value) {
        vector<smtp_mailbox> result;
        size_t start = 0;
        bool in_quote = false;
        size_t angle_depth = 0;
        size_t bracket_depth = 0;

        for (size_t index = 0; index <= value.size(); ++index) {
            const bool at_end = index == value.size();
            const char ch = at_end ? ',' : value[index];
            if (!at_end) {
                if (ch == '\\' && in_quote) {
                    ++index;
                    continue;
                }
                if (ch == '"') {
                    in_quote = !in_quote;
                    continue;
                }
                if (in_quote) {
                    continue;
                }
                if (ch == '=' && index + 1 < value.size() && value[index + 1] == '?') {
                    const size_t encoded_end = value.find("?=", index + 2);
                    if (encoded_end != string_view::npos) {
                        index = encoded_end + 1;
                        continue;
                    }
                }
                if (ch == '<') {
                    ++angle_depth;
                    continue;
                }
                if (ch == '>' && angle_depth > 0) {
                    --angle_depth;
                    continue;
                }
                if (ch == '[') {
                    ++bracket_depth;
                    continue;
                }
                if (ch == ']' && bracket_depth > 0) {
                    --bracket_depth;
                    continue;
                }
            }
            if (!in_quote && angle_depth == 0 && bracket_depth == 0 && (at_end || ch == ',')) {
                const string token = value.view(start, index - start).trim_if(is_blank<char>);
                if (!token.empty()) {
                    result.push_back(parse_mailbox(token.view()));
                }
                start = index + 1;
            }
        }
        return result;
    }

    NEFORCE_NODISCARD parsed_addresses parse_address_list(const string_view value) {
        parsed_addresses result;
        size_t position = 0;
        while (position < value.size()) {
            while (position < value.size() && (is_blank(value[position]) || value[position] == ',')) {
                ++position;
            }
            if (position >= value.size()) {
                break;
            }
            const size_t start = position;
            bool in_quote = false;
            size_t angle_depth = 0;
            size_t bracket_depth = 0;
            size_t separator = string_view::npos;
            bool group = false;
            for (size_t cursor = position; cursor < value.size(); ++cursor) {
                const char ch = value[cursor];
                if (ch == '\\' && in_quote) {
                    ++cursor;
                    continue;
                }
                if (ch == '"') {
                    in_quote = !in_quote;
                    continue;
                }
                if (in_quote) {
                    continue;
                }
                if (ch == '=' && cursor + 1 < value.size() && value[cursor + 1] == '?') {
                    const size_t encoded_end = value.find("?=", cursor + 2);
                    if (encoded_end != string_view::npos) {
                        cursor = encoded_end + 1;
                        continue;
                    }
                }
                if (ch == '<') {
                    ++angle_depth;
                    continue;
                }
                if (ch == '>' && angle_depth > 0) {
                    --angle_depth;
                    continue;
                }
                if (ch == '[') {
                    ++bracket_depth;
                    continue;
                }
                if (ch == ']' && bracket_depth > 0) {
                    --bracket_depth;
                    continue;
                }
                if (angle_depth > 0 || bracket_depth > 0) {
                    continue;
                }
                if (ch == ':') {
                    separator = cursor;
                    group = true;
                    break;
                }
                if (ch == ',') {
                    separator = cursor;
                    break;
                }
            }
            if (group) {
                in_quote = false;
                angle_depth = 0;
                bracket_depth = 0;
                size_t group_end = string_view::npos;
                for (size_t cursor = separator + 1; cursor < value.size(); ++cursor) {
                    const char ch = value[cursor];
                    if (ch == '\\' && in_quote) {
                        ++cursor;
                        continue;
                    }
                    if (ch == '"') {
                        in_quote = !in_quote;
                        continue;
                    }
                    if (in_quote) {
                        continue;
                    }
                    if (ch == '=' && cursor + 1 < value.size() && value[cursor + 1] == '?') {
                        const size_t encoded_end = value.find("?=", cursor + 2);
                        if (encoded_end != string_view::npos) {
                            cursor = encoded_end + 1;
                            continue;
                        }
                    }
                    if (ch == '<') {
                        ++angle_depth;
                        continue;
                    }
                    if (ch == '>' && angle_depth > 0) {
                        --angle_depth;
                        continue;
                    }
                    if (ch == '[') {
                        ++bracket_depth;
                        continue;
                    }
                    if (ch == ']' && bracket_depth > 0) {
                        --bracket_depth;
                        continue;
                    }
                    if (angle_depth > 0 || bracket_depth > 0) {
                        continue;
                    }
                    if (ch == ':') {
                        NEFORCE_THROW_EXCEPTION(smtp_mime_exception("nested mail groups are not supported"));
                    }
                    if (ch == ';') {
                        group_end = cursor;
                        break;
                    }
                }
                if (group_end == string_view::npos) {
                    NEFORCE_THROW_EXCEPTION(smtp_mime_exception("mail group is missing the terminating ';'"));
                }
                const string name = string(value.substr(start, separator - start)).trim_if(is_blank<char>);
                if (name.empty()) {
                    NEFORCE_THROW_EXCEPTION(smtp_mime_exception("mail group name must not be empty"));
                }
                smtp_mail_group mail_group;
                mail_group.name = parse_display_name(name.view());
                mail_group.members = parse_mailbox_list(value.substr(separator + 1, group_end - separator - 1));
                result.groups.push_back(move(mail_group));
                position = group_end + 1;
            } else {
                const size_t item_end = separator == string_view::npos ? value.size() : separator;
                const string token = string(value.substr(start, item_end - start)).trim_if(is_blank<char>);
                if (!token.empty()) {
                    result.mailboxes.push_back(parse_mailbox(token.view()));
                }
                position = item_end == value.size() ? value.size() : item_end + 1;
            }
        }
        return result;
    }

    NEFORCE_NODISCARD string entity_media_type(const mime_entity& entity) {
        if (entity.headers.empty()) {
            return {};
        }
        const string& value = entity.headers[0].second;
        const size_t semicolon = value.find(';');
        string result = value.view(0, semicolon == string::npos ? value.size() : semicolon).trim_if(is_blank<char>);
        result.lowercase();
        return result;
    }

    NEFORCE_NODISCARD string render_entity(const mime_entity& entity) {
        string result;
        for (const auto& header: entity.headers) {
            result += fold_header(header.first.view(), header.second.view());
            result += crlf;
        }
        result += crlf;
        result += entity.body;
        return result;
    }

    NEFORCE_NODISCARD mime_entity make_text_entity(const string_view text, const bool html) {
        const text_payload payload = encode_text_payload(text);
        mime_entity entity;
        entity.headers.push_back({"Content-Type", html ? "text/html; charset=UTF-8" : "text/plain; charset=UTF-8"});
        entity.headers.push_back({"Content-Transfer-Encoding", payload.encoding});
        entity.body = payload.content;
        return entity;
    }

    NEFORCE_NODISCARD mime_entity make_attachment_entity(const smtp_attachment& attachment) {
        mime_entity entity;
        const string content_type =
                attachment.content_type.empty() ? string("application/octet-stream") : attachment.content_type;
        entity.headers.push_back({"Content-Type", content_type});
        entity.headers.push_back({"Content-Transfer-Encoding", "base64"});

        string disposition = attachment.inline_content ? "inline" : "attachment";
        if (!attachment.filename.empty()) {
            disposition += "; ";
            disposition += format_filename_parameter(attachment.filename.view());
        }
        entity.headers.push_back({"Content-Disposition", disposition});

        string content_id = normalize_content_id(attachment.content_id.view());
        if (content_id.empty() && attachment.inline_content) {
            content_id = format_content_id();
        }
        if (!content_id.empty()) {
            entity.headers.push_back({"Content-ID", "<" + content_id + ">"});
        }
        entity.body = base64_wrapped(attachment.data.view());
        return entity;
    }

    NEFORCE_NODISCARD mime_entity make_multipart_entity(const string_view subtype, const string_view boundary,
                                                        const vector<mime_entity>& parts, const string_view root_type) {
        mime_entity entity;
        string content_type = "multipart/";
        content_type += subtype;
        content_type += "; boundary=\"";
        content_type += boundary;
        content_type += '"';
        if (!root_type.empty()) {
            content_type += "; type=\"";
            content_type += root_type;
            content_type += '"';
        }
        entity.headers.push_back({"Content-Type", content_type});

        string body;
        for (const auto& part: parts) {
            body += "--";
            body += boundary;
            body += crlf;
            body += render_entity(part);
            body += crlf;
        }
        body += "--";
        body += boundary;
        body += "--\r\n";
        entity.body = move(body);
        return entity;
    }

    NEFORCE_NODISCARD mime_entity build_body_entity(const smtp_mime_message& message, vector<string>& forbidden) {
        vector<mime_entity> alternatives;
        if (!message.text_body.empty()) {
            alternatives.push_back(make_text_entity(message.text_body.view(), false));
        }
        if (!message.html_body.empty()) {
            alternatives.push_back(make_text_entity(message.html_body.view(), true));
        }

        mime_entity current;
        if (alternatives.empty()) {
            current = make_text_entity(string_view(), false);
        } else if (alternatives.size() == 1) {
            current = move(alternatives[0]);
        } else {
            const string boundary = add_boundary(forbidden);
            current = make_multipart_entity("alternative", boundary.view(), alternatives, string_view());
        }

        vector<mime_entity> inline_parts;
        vector<mime_entity> regular_parts;
        for (const auto& attachment: message.attachments) {
            if (attachment.inline_content) {
                inline_parts.push_back(make_attachment_entity(attachment));
            } else {
                regular_parts.push_back(make_attachment_entity(attachment));
            }
        }

        mime_entity related = move(current);
        if (!inline_parts.empty()) {
            vector<mime_entity> parts;
            parts.push_back(related);
            for (auto& part: inline_parts) {
                parts.push_back(move(part));
            }
            const string root_type = entity_media_type(related);
            const string boundary = add_boundary(forbidden);
            related = make_multipart_entity("related", boundary.view(), parts, root_type.view());
        }

        if (regular_parts.empty()) {
            return related;
        }

        vector<mime_entity> parts;
        parts.push_back(move(related));
        for (auto& part: regular_parts) {
            parts.push_back(move(part));
        }
        const string boundary = add_boundary(forbidden);
        return make_multipart_entity("mixed", boundary.view(), parts, string_view());
    }

    NEFORCE_NODISCARD string find_extra_header(const map<string, string, smtp_header_less>& headers,
                                               const string_view name) {
        for (const auto& header: headers) {
            if (header.first.compare_ignore_case(name) == 0) {
                return header.second;
            }
        }
        return {};
    }

    NEFORCE_NODISCARD bool is_reserved_header(const string_view name) noexcept {
        return name.compare_ignore_case("date") == 0 || name.compare_ignore_case("from") == 0 ||
               name.compare_ignore_case("to") == 0 || name.compare_ignore_case("cc") == 0 ||
               name.compare_ignore_case("bcc") == 0 || name.compare_ignore_case("subject") == 0 ||
               name.compare_ignore_case("message-id") == 0 || name.compare_ignore_case("mime-version") == 0 ||
               name.compare_ignore_case("content-type") == 0 ||
               name.compare_ignore_case("content-transfer-encoding") == 0 ||
               name.compare_ignore_case("content-disposition") == 0 || name.compare_ignore_case("content-id") == 0;
    }

    void validate_mailbox(const smtp_mailbox& mailbox, const char* field) {
        if (mailbox.address.empty()) {
            if (!mailbox.name.empty()) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception(string(field) + " mailbox address must not be empty"));
            }
            return;
        }
        validate_address(mailbox.address.view(), field);
        validate_header_value(mailbox.name.view(), field);
    }

    void validate_mail_group(const smtp_mail_group& group, const char* field) {
        if (group.name.empty()) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception(string(field) + " mail group name must not be empty"));
        }
        validate_header_value(group.name.view(), field);
        for (const auto& member: group.members) {
            validate_mailbox(member, field);
        }
    }

    NEFORCE_NODISCARD bool is_plain_text_media_type(const string_view full) noexcept {
        return full == "text/plain" || full == "text/html";
    }

    void parse_entity(const string_view raw, smtp_mime_message& message, const bool top_level, const size_t depth,
                      size_t& part_count) {
        if (depth > max_mime_depth) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("MIME nesting depth limit exceeded"));
        }
        ++part_count;
        if (part_count > max_mime_parts) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("too many MIME parts"));
        }

        const parsed_head head = parse_head(raw);

        if (top_level) {
            if (const header_field* field = find_header(head.fields, "From")) {
                const vector<smtp_mailbox> mailboxes = parse_mailbox_list(field->value.view());
                if (!mailboxes.empty()) {
                    message.from = mailboxes[0];
                }
            }
            if (const header_field* field = find_header(head.fields, "To")) {
                parsed_addresses parsed = parse_address_list(field->value.view());
                message.to = move(parsed.mailboxes);
                message.to_groups = move(parsed.groups);
            }
            if (const header_field* field = find_header(head.fields, "Cc")) {
                parsed_addresses parsed = parse_address_list(field->value.view());
                message.cc = move(parsed.mailboxes);
                message.cc_groups = move(parsed.groups);
            }
            if (const header_field* field = find_header(head.fields, "Bcc")) {
                parsed_addresses parsed = parse_address_list(field->value.view());
                message.bcc = move(parsed.mailboxes);
                message.bcc_groups = move(parsed.groups);
            }
            if (const header_field* field = find_header(head.fields, "Subject")) {
                message.subject = decode_rfc2047(field->value.view());
            }
            for (const auto& field: head.fields) {
                const string name = field.name.lowercase();
                if (name.compare_ignore_case("from") == 0 || name.compare_ignore_case("to") == 0 ||
                    name.compare_ignore_case("cc") == 0 || name.compare_ignore_case("bcc") == 0 ||
                    name.compare_ignore_case("subject") == 0 || name.compare_ignore_case("mime-version") == 0 ||
                    name.compare_ignore_case("content-type") == 0 ||
                    name.compare_ignore_case("content-transfer-encoding") == 0 ||
                    name.compare_ignore_case("content-disposition") == 0 ||
                    name.compare_ignore_case("content-id") == 0) {
                    continue;
                }
                message.headers[field.name] = field.value;
            }
        }

        const header_field* type_field = find_header(head.fields, "Content-Type");
        const media_type content_type =
                (type_field != nullptr) ? parse_media_type(type_field->value.view()) : default_media_type();

        if (content_type.type == "multipart") {
            const mime_parameter* boundary = find_parameter(content_type.parameters, "boundary");
            if (boundary == nullptr) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("multipart content type is missing a boundary"));
            }
            if (!is_valid_boundary(boundary->value.view())) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid MIME boundary"));
            }
            const vector<string_view> parts = split_multipart(head.body, boundary->value.view());
            for (const string_view part: parts) {
                parse_entity(part, message, false, depth + 1, part_count);
            }
            return;
        }

        const header_field* disposition_field = find_header(head.fields, "Content-Disposition");
        string disposition;
        vector<mime_parameter> disposition_parameters;
        if (disposition_field != nullptr) {
            parse_parameter_list(disposition_field->value.view(), disposition, disposition_parameters);
            disposition = disposition.lowercase();
        }

        const string filename = resolve_filename(content_type, disposition_parameters);
        const header_field* encoding_field = find_header(head.fields, "Content-Transfer-Encoding");
        const string encoding = (encoding_field != nullptr) ? encoding_field->value : string();
        const string body = decode_transfer_encoding(head.body, encoding.view());

        const bool body_part = is_plain_text_media_type(content_type.full.view()) && disposition != "attachment" &&
                               disposition != "inline" && filename.empty();
        if (body_part) {
            const string text = normalize_crlf(body.view());
            if (content_type.full == "text/plain") {
                if (message.text_body.empty()) {
                    message.text_body = text;
                } else {
                    message.text_body += "\r\n";
                    message.text_body += text;
                }
            } else {
                if (message.html_body.empty()) {
                    message.html_body = text;
                } else {
                    message.html_body += "\r\n";
                    message.html_body += text;
                }
            }
            return;
        }

        smtp_attachment attachment;
        attachment.filename = filename;
        attachment.content_type = content_type.full;
        attachment.inline_content = disposition == "inline";
        if (const header_field* field = find_header(head.fields, "Content-ID")) {
            attachment.content_id = normalize_content_id(field->value.view());
        }
        if (!body.empty()) {
            attachment.data.assign(reinterpret_cast<const byte_t*>(body.data()),
                                   reinterpret_cast<const byte_t*>(body.data()) + body.size());
        }
        message.attachments.push_back(move(attachment));
    }

    NEFORCE_NODISCARD string guess_content_type(const string_view filename) {
        const path file_path{filename};
        string extension = file_path.extension();
        extension.lowercase();
        if (extension.empty()) {
            return "application/octet-stream";
        }
        if (extension == "txt" || extension == "log") {
            return "text/plain";
        }
        if (extension == "html" || extension == "htm") {
            return "text/html";
        }
        if (extension == "css") {
            return "text/css";
        }
        if (extension == "csv") {
            return "text/csv";
        }
        if (extension == "json") {
            return "application/json";
        }
        if (extension == "xml") {
            return "application/xml";
        }
        if (extension == "pdf") {
            return "application/pdf";
        }
        if (extension == "png") {
            return "image/png";
        }
        if (extension == "jpg" || extension == "jpeg") {
            return "image/jpeg";
        }
        if (extension == "gif") {
            return "image/gif";
        }
        if (extension == "svg") {
            return "image/svg+xml";
        }
        if (extension == "webp") {
            return "image/webp";
        }
        if (extension == "zip") {
            return "application/zip";
        }
        return "application/octet-stream";
    }

    NEFORCE_NODISCARD string encode_rfc2047_impl(const string_view text, const string_view charset) {
        bool ascii = true;
        for (const char ch: text) {
            const auto byte = static_cast<unsigned char>(ch);
            if (byte < 0x20 || byte > 0x7E) {
                ascii = false;
                break;
            }
        }
        if (ascii) {
            return string(text);
        }

        const string charset_name = charset.empty() ? "UTF-8" : charset;
        for (const char ch: charset_name) {
            if (!is_mime_token_char(ch)) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid RFC 2047 charset name"));
            }
        }

        const size_t budget = encoded_word_base64_budget(charset_name.view());
        if (budget == 0) {
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("RFC 2047 charset name is too long"));
        }

        string result;
        string chunk;
        const auto flush = [&]() {
            if (chunk.empty()) {
                return;
            }
            if (!result.empty()) {
                result += ' ';
            }
            result += "=?";
            result += charset_name;
            result += "?B?";
            result += base64_encode(const_byte_view{reinterpret_cast<const byte_t*>(chunk.data()), chunk.size()});
            result += "?=";
            chunk.clear();
        };

        const bool utf8 =
                charset_name.compare_ignore_case("UTF-8") == 0 || charset_name.compare_ignore_case("UTF8") == 0;
        if (utf8) {
            size_t offset = 0;
            const auto* data = reinterpret_cast<const byte_t*>(text.data());
            while (offset < text.size()) {
                const size_t before = offset;
                const codepoint point = codepoint::decode_utf8(data, offset, text.size());
                const size_t length = offset - before;
                if (!chunk.empty() && chunk.size() + length > budget) {
                    flush();
                }
                point.append_to(chunk);
            }
        } else {
            for (const char ch: text) {
                if (chunk.size() >= budget) {
                    flush();
                }
                chunk += ch;
            }
        }
        flush();
        return result;
    }
} // namespace


smtp_attachment smtp_attachment::from_file(const string& file_path, const string_view content_type) {
    if (file_path.empty()) {
        NEFORCE_THROW_EXCEPTION(smtp_mime_exception("attachment file path must not be empty"));
    }
    const path input_path(file_path);
    file input(input_path, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    if (!input.is_opened()) {
        NEFORCE_THROW_EXCEPTION(smtp_mime_exception("unable to open attachment file: " + file_path));
    }
    const string bytes = input.read_binary();

    smtp_attachment attachment;
    const string_view filename = input_path.filename();
    attachment.filename = string(filename);
    attachment.content_type = content_type.empty() ? guess_content_type(filename) : string(content_type);
    validate_content_type(attachment.content_type.view());
    if (!bytes.empty()) {
        attachment.data.assign(reinterpret_cast<const byte_t*>(bytes.data()),
                               reinterpret_cast<const byte_t*>(bytes.data()) + bytes.size());
    }
    return attachment;
}

string smtp_mime_message::format() const {
    validate_mailbox(from, "From");
    for (const auto& mailbox: to) {
        validate_mailbox(mailbox, "To");
    }
    for (const auto& mailbox: cc) {
        validate_mailbox(mailbox, "Cc");
    }
    for (const auto& mailbox: bcc) {
        validate_mailbox(mailbox, "Bcc");
    }
    for (const auto& group: to_groups) {
        validate_mail_group(group, "To");
    }
    for (const auto& group: cc_groups) {
        validate_mail_group(group, "Cc");
    }
    for (const auto& group: bcc_groups) {
        validate_mail_group(group, "Bcc");
    }
    validate_header_value(subject.view(), "Subject");

    for (const auto& header: headers) {
        validate_header_name(header.first.view());
        validate_header_value(header.second.view(), header.first.view());
    }
    for (const auto& attachment: attachments) {
        validate_filename(attachment.filename.view());
        validate_content_type(attachment.content_type.view());
        if (!attachment.content_id.empty()) {
            const string normalized = normalize_content_id(attachment.content_id.view());
            static_cast<void>(normalized);
        }
    }

    vector<string> forbidden;
    forbidden.push_back(normalize_crlf(text_body.view()));
    forbidden.push_back(normalize_crlf(html_body.view()));
    for (const auto& attachment: attachments) {
        forbidden.push_back(attachment.filename);
    }

    const mime_entity root = build_body_entity(*this, forbidden);

    string date = find_extra_header(headers, "Date");
    if (date.empty()) {
        date = format_date();
    }
    string message_id = find_extra_header(headers, "Message-ID");
    if (message_id.empty()) {
        message_id = format_message_id();
    }

    string output;
    output += fold_header("Date", date.view());
    output += crlf;
    if (!from.address.empty()) {
        output += fold_header("From", format_mailbox(from).view());
        output += crlf;
    }
    if (!to.empty() || !to_groups.empty()) {
        const string value = format_address_list(to, to_groups);
        if (!value.empty()) {
            output += fold_header("To", value.view());
            output += crlf;
        }
    }
    if (!cc.empty() || !cc_groups.empty()) {
        const string value = format_address_list(cc, cc_groups);
        if (!value.empty()) {
            output += fold_header("Cc", value.view());
            output += crlf;
        }
    }
    const string subject_value = encode_rfc2047(subject.view());
    output += fold_header("Subject", subject_value.view());
    output += crlf;
    output += fold_header("Message-ID", message_id.view());
    output += crlf;
    output += fold_header("MIME-Version", "1.0");
    output += crlf;

    for (const auto& header: headers) {
        if (is_reserved_header(header.first.view())) {
            continue;
        }
        output += fold_header(header.first.view(), header.second.view());
        output += crlf;
    }
    for (const auto& header: root.headers) {
        output += fold_header(header.first.view(), header.second.view());
        output += crlf;
    }

    output += crlf;
    output += root.body;
    return output;
}

smtp_mime_message smtp_mime_message::parse(const string_view raw) {
    smtp_mime_message message;
    size_t part_count = 0;
    parse_entity(raw, message, true, 0, part_count);
    return message;
}

smtp_mime_message smtp_mime_message::from_smtp_message(const smtp_message& msg) {
    smtp_mime_message message;
    if (!msg.from.empty()) {
        message.from = parse_mailbox(msg.from.view());
    }
    for (const auto& address: msg.to) {
        if (!address.empty()) {
            message.to.push_back(parse_mailbox(address.view()));
        }
    }
    for (const auto& address: msg.cc) {
        if (!address.empty()) {
            message.cc.push_back(parse_mailbox(address.view()));
        }
    }
    for (const auto& address: msg.bcc) {
        if (!address.empty()) {
            message.bcc.push_back(parse_mailbox(address.view()));
        }
    }
    message.subject = msg.subject;
    if (msg.is_html) {
        message.html_body = msg.body;
    } else {
        message.text_body = msg.body;
    }
    for (const auto& header: msg.extra_headers) {
        message.headers[header.first] = header.second;
    }
    return message;
}

smtp_message smtp_mime_message::to_smtp_message() const {
    smtp_message message;
    message.from = from.address;
    for (const auto& mailbox: to) {
        if (!mailbox.address.empty()) {
            message.to.push_back(mailbox.address);
        }
    }
    for (const auto& mailbox: cc) {
        if (!mailbox.address.empty()) {
            message.cc.push_back(mailbox.address);
        }
    }
    for (const auto& mailbox: bcc) {
        if (!mailbox.address.empty()) {
            message.bcc.push_back(mailbox.address);
        }
    }
    for (const auto& group: to_groups) {
        for (const auto& mailbox: group.members) {
            if (!mailbox.address.empty()) {
                message.to.push_back(mailbox.address);
            }
        }
    }
    for (const auto& group: cc_groups) {
        for (const auto& mailbox: group.members) {
            if (!mailbox.address.empty()) {
                message.cc.push_back(mailbox.address);
            }
        }
    }
    for (const auto& group: bcc_groups) {
        for (const auto& mailbox: group.members) {
            if (!mailbox.address.empty()) {
                message.bcc.push_back(mailbox.address);
            }
        }
    }
    message.subject = subject;
    if (!text_body.empty()) {
        message.body = text_body;
        message.is_html = false;
    } else if (!html_body.empty()) {
        message.body = html_body;
        message.is_html = true;
    }
    for (const auto& header: headers) {
        message.extra_headers[header.first] = header.second;
    }
    message.raw_content = format();
    return message;
}

string encode_rfc2047(const string_view text, const string_view charset) {
    validate_header_value(text, "RFC 2047 text");
    if (text.empty()) {
        return {};
    }
    return encode_rfc2047_impl(text, charset);
}

string decode_rfc2047(const string_view text) {
    string output;
    output.reserve(text.size());

    size_t last_end = 0;
    bool previous_encoded = false;
    size_t position = 0;

    while (position < text.size()) {
        if (text[position] != '=' || position + 1 >= text.size() || text[position + 1] != '?') {
            ++position;
            continue;
        }

        const size_t charset_start = position + 2;
        const size_t charset_end = text.find('?', charset_start);
        if (charset_end == string_view::npos || charset_end + 2 >= text.size() || text[charset_end + 2] != '?') {
            ++position;
            continue;
        }
        const char encoding = text[charset_end + 1];
        if (encoding != 'B' && encoding != 'b' && encoding != 'Q' && encoding != 'q') {
            ++position;
            continue;
        }

        const size_t payload_start = charset_end + 3;
        const size_t payload_end = text.find("?=", payload_start);
        if (payload_end == string_view::npos) {
            ++position;
            continue;
        }

        const string_view charset = text.substr(charset_start, charset_end - charset_start);
        const string_view payload = text.substr(payload_start, payload_end - payload_start);

        string raw;
        if (encoding == 'B' || encoding == 'b') {
            try {
                const byte_vector bytes = base64::decode(payload);
                if (!bytes.empty()) {
                    raw.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                }
            } catch (const exception&) {
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid RFC 2047 base64 encoded-word"));
            }
        } else {
            raw = decode_q_encoded_word(payload);
        }

        string decoded = decode_charset(charset, raw.view());
        if (decoded.empty() && !raw.empty()) {
            ++position;
            continue;
        }

        const string_view gap = text.substr(last_end, position - last_end);
        if (!(previous_encoded && gap.trim_if(is_blank<char>).empty())) {
            output += gap;
        }
        output += decoded;
        position = payload_end + 2;
        last_end = position;
        previous_encoded = true;
    }

    output += text.substr(last_end);
    return output;
}

string encode_rfc2231(const string_view text) {
    string result = "UTF-8''";
    result.reserve(text.size() + 8);
    for (const char ch: text) {
        const auto byte = static_cast<unsigned char>(ch);
        if (is_attribute_char(ch)) {
            result += ch;
        } else {
            result += '%';
            result += hex_digit(static_cast<unsigned>(byte >> 4));
            result += hex_digit(static_cast<unsigned>(byte & 0x0FU));
        }
    }
    return result;
}

string quote_printable_encode(const string_view text) {
    const string normalized = normalize_crlf(text);
    string output;
    output.reserve(normalized.size() + normalized.size() / 3 + 16);

    size_t position = 0;
    while (true) {
        const size_t eol = normalized.find("\r\n", position);
        const string_view line =
                eol == string::npos ? normalized.view(position) : normalized.view(position, eol - position);
        append_quoted_printable_line(output, line);
        if (eol == string::npos) {
            break;
        }
        output += crlf;
        position = eol + 2;
        if (position >= normalized.size()) {
            break;
        }
    }
    return output;
}

string quote_printable_decode(const string_view text) {
    string output;
    output.reserve(text.size());

    for (size_t index = 0; index < text.size(); ++index) {
        const char ch = text[index];
        if (ch == '=') {
            if (index + 1 < text.size() && text[index + 1] == '\r') {
                if (index + 2 < text.size() && text[index + 2] == '\n') {
                    index += 2;
                    continue;
                }
                NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid quoted-printable soft line break"));
            }
            if (index + 1 < text.size() && text[index + 1] == '\n') {
                ++index;
                continue;
            }
            if (index + 2 < text.size() && is_xdigit(text[index + 1]) && is_xdigit(text[index + 2])) {
                output += static_cast<char>((hex_value(text[index + 1]) << 4) | hex_value(text[index + 2]));
                index += 2;
                continue;
            }
            NEFORCE_THROW_EXCEPTION(smtp_mime_exception("invalid quoted-printable escape"));
        }
        if (ch == '\r') {
            if (index + 1 < text.size() && text[index + 1] == '\n') {
                ++index;
            }
            output += crlf;
        } else if (ch == '\n') {
            output += crlf;
        } else {
            output += ch;
        }
    }
    return output;
}

string fold_header(const string_view name, const string_view value, size_t limit) {
    validate_header_name(name);
    validate_header_value(value, "header value");
    limit = max<size_t>(limit, 16);

    vector<string_view> tokens;
    size_t position = 0;
    while (position < value.size()) {
        while (position < value.size() && is_blank(value[position])) {
            ++position;
        }
        const size_t start = position;
        while (position < value.size() && !is_blank(value[position])) {
            ++position;
        }
        if (position > start) {
            tokens.push_back(value.substr(start, position - start));
        }
    }

    vector<string> lines;
    string current(name);
    current += ':';
    for (const string_view token: tokens) {
        if (current.size() + 1 + token.size() <= limit) {
            current += ' ';
            current += token;
            continue;
        }
        if (!current.empty()) {
            lines.push_back(current);
            current.clear();
        }
        if (token.size() + 1 <= limit) {
            current = " ";
            current += token;
            continue;
        }
        // A token that cannot fit on one line is hard-split; RFC 5322 unfolding then inserts spaces.
        size_t offset = 0;
        while (offset < token.size()) {
            const size_t capacity = limit > 1 ? limit - 1 : 1;
            const size_t length = min(capacity, token.size() - offset);
            string line = " ";
            line += token.substr(offset, length);
            if (offset + length < token.size()) {
                lines.push_back(move(line));
            } else {
                current = move(line);
            }
            offset += length;
        }
    }
    if (!current.empty()) {
        lines.push_back(move(current));
    }

    string result;
    for (size_t index = 0; index < lines.size(); ++index) {
        if (index != 0) {
            result += crlf;
        }
        result += lines[index];
    }
    return result;
}

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
