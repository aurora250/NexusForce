#include <NeForce/network/http/multipart_parser.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    struct multipart_limits {
        size_t max_parts{256};
        byte_size max_part_size{10_MB};
        byte_size max_total_size{100_MB};
        byte_size max_header_size{16_KB};
    };

    constexpr char cr = '\r';
    constexpr char lf = '\n';

    NEFORCE_NODISCARD bool is_ows(const char c) noexcept { return c == ' ' || c == '\t'; }

    // RFC 2046 §5.1.1 bcharsnospace
    NEFORCE_NODISCARD bool is_bchar_no_space(const char c) noexcept {
        if (is_digit(c) || is_alpha(c)) {
            return true;
        }
        switch (c) {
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
                return true;
            default:
                return false;
        }
    }

    NEFORCE_NODISCARD bool is_bchar(const char c) noexcept { return is_bchar_no_space(c) || c == ' '; }

    NEFORCE_NODISCARD bool is_token_char(const char c) noexcept {
        if (is_digit(c) || is_alpha(c)) {
            return true;
        }
        switch (c) {
            case '!':
            case '#':
            case '$':
            case '%':
            case '&':
            case '\'':
            case '*':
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

    NEFORCE_NODISCARD bool iequals(const string_view lhs, const string_view rhs) noexcept {
        return lhs.compare_ignore_case(rhs) == 0;
    }

    struct mime_parameter {
        string name;
        string value;
    };

    struct part_header {
        string name;
        string value;
    };

    NEFORCE_NODISCARD const mime_parameter* find_parameter(const vector<mime_parameter>& params,
                                                           const string_view name) noexcept {
        for (const auto& param: params) {
            if (iequals(param.name.view(), name)) {
                return &param;
            }
        }
        return nullptr;
    }

    // Splits "form-data; name=\"a\"; filename*=UTF-8''b" into the leading token and the parameter list.
    // Quoted strings support backslash escaping;
    // an unterminated quoted string makes the whole header unusable.
    NEFORCE_NODISCARD bool parse_parameter_list(const string_view input, string& leading,
                                                vector<mime_parameter>& params) {
        leading.clear();
        params.clear();

        size_t pos = 0;
        while (pos < input.size() && is_ows(input[pos])) {
            ++pos;
        }
        const size_t token_start = pos;
        while (pos < input.size() && input[pos] != ';') {
            ++pos;
        }
        leading = string(input.view(token_start, pos - token_start).trim());
        if (leading.empty()) {
            return false;
        }

        while (pos < input.size()) {
            if (input[pos] != ';') {
                ++pos;
                continue;
            }
            ++pos;
            while (pos < input.size() && is_ows(input[pos])) {
                ++pos;
            }
            if (pos >= input.size()) {
                break;
            }

            const size_t name_start = pos;
            while (pos < input.size() && input[pos] != '=' && input[pos] != ';') {
                ++pos;
            }
            mime_parameter param;
            param.name = string(input.view(name_start, pos - name_start).trim());
            if (pos >= input.size() || input[pos] != '=') {
                if (param.name.empty()) {
                    break;
                }
                params.push_back(move(param));
                continue;
            }

            ++pos;
            while (pos < input.size() && is_ows(input[pos])) {
                ++pos;
            }
            if (pos < input.size() && input[pos] == '"') {
                ++pos;
                bool terminated = false;
                while (pos < input.size()) {
                    const char c = input[pos];
                    ++pos;
                    if (c == '\\' && pos < input.size()) {
                        param.value += input[pos];
                        ++pos;
                        continue;
                    }
                    if (c == '"') {
                        terminated = true;
                        break;
                    }
                    param.value += c;
                }
                if (!terminated) {
                    return false;
                }
            } else {
                const size_t value_start = pos;
                while (pos < input.size() && input[pos] != ';') {
                    ++pos;
                }
                param.value = string(input.view(value_start, pos - value_start).trim());
            }
            if (param.name.empty()) {
                continue;
            }
            params.push_back(move(param));
        }
        return true;
    }

    // RFC 5987 ext-value: charset'language'percent-encoded-octets
    NEFORCE_NODISCARD bool decode_ext_value(const string_view value, string& out) {
        out.clear();
        const size_t first_quote = value.find('\'');
        if (first_quote == string_view::npos) {
            return false;
        }
        const size_t second_quote = value.find('\'', first_quote + 1);
        if (second_quote == string_view::npos) {
            return false;
        }
        out.reserve(value.size() - second_quote);
        for (size_t i = second_quote + 1; i < value.size(); ++i) {
            const char c = value[i];
            if (c != '%') {
                out += c;
                continue;
            }
            if (i + 2 >= value.size()) {
                return false;
            }
            const auto hex_value = [](const char digit) -> int {
                if (digit >= '0' && digit <= '9') {
                    return digit - '0';
                }
                if (digit >= 'a' && digit <= 'f') {
                    return digit - 'a' + 10;
                }
                if (digit >= 'A' && digit <= 'F') {
                    return digit - 'A' + 10;
                }
                return -1;
            };
            const int high = hex_value(value[i + 1]);
            const int low = hex_value(value[i + 2]);
            if (high < 0 || low < 0) {
                return false;
            }
            out += static_cast<char>((high << 4) | low);
            i += 2;
        }
        return true;
    }

    NEFORCE_NODISCARD bool is_line_start(const string_view body, const size_t pos) noexcept {
        if (pos == 0) {
            return true;
        }
        return pos >= 2 && body[pos - 2] == cr && body[pos - 1] == lf;
    }

    // True when body[pos...] is a boundary delimiter candidate:
    // it starts at a line start and is followed by CRLF, "--", transport padding that is itself followed by CRLF,
    // or the end of the body. This is what keeps "--abc" from matching inside "--abcd" and
    // what keeps "--boundary text" inside a part body from terminating it.
    NEFORCE_NODISCARD bool is_delimiter_at(const string_view body, const size_t pos, const string_view delim) noexcept {
        if (pos + delim.size() > body.size()) {
            return false;
        }
        if (!is_line_start(body, pos)) {
            return false;
        }
        if (body.view(pos, delim.size()) != delim) {
            return false;
        }
        const size_t after = pos + delim.size();
        if (after >= body.size()) {
            return true;
        }
        const char c = body[after];
        if (c == '-' || c == cr) {
            return true;
        }
        if (c != ' ' && c != '\t') {
            return false;
        }
        size_t look_ahead = after;
        while (look_ahead < body.size() && (body[look_ahead] == ' ' || body[look_ahead] == '\t')) {
            ++look_ahead;
        }
        return look_ahead >= body.size() || body[look_ahead] == cr;
    }

    NEFORCE_NODISCARD size_t find_line_delimiter(const string_view body, const string_view delim, const size_t from) {
        size_t pos = from;
        while ((pos = body.find(delim, pos)) != string_view::npos) {
            if (is_delimiter_at(body, pos, delim)) {
                return pos;
            }
            ++pos;
        }
        return string_view::npos;
    }

    struct scan_result {
        vector<multipart_parser::field> fields;
        multipart_error error{multipart_error::none};
    };

    void note_error(scan_result& result, const multipart_error error) {
        if (result.error == multipart_error::none) {
            result.error = error;
        }
    }

    NEFORCE_NODISCARD bool parse_part_headers(const string_view body, const size_t part_start, const size_t part_limit,
                                              const byte_size max_header_size, vector<part_header>& headers,
                                              size_t& data_start, multipart_error& error) {
        headers.clear();
        data_start = part_start;
        error = multipart_error::malformed_body;

        if (part_start + 2 <= part_limit && body[part_start] == cr && body[part_start + 1] == lf) {
            data_start = part_start + 2;
            error = multipart_error::none;
            return true;
        }

        const size_t terminator = body.find("\r\n\r\n", part_start);
        if (terminator == string_view::npos || terminator + 4 > part_limit + 2) {
            return false;
        }
        if (terminator + 2 - part_start > max_header_size.bytes()) {
            error = multipart_error::headers_too_large;
            return false;
        }

        size_t pos = part_start;
        while (pos < terminator + 2) {
            const size_t eol = body.find("\r\n", pos);
            if (eol == string_view::npos || eol > terminator) {
                return false;
            }
            const string_view line = body.view(pos, eol - pos);
            if (!line.empty() && is_ows(line[0]) && !headers.empty()) {
                headers.back().value += " ";
                headers.back().value += string(line.trim());
            } else {
                const size_t colon = line.find(':');
                if (colon == string_view::npos) {
                    return false;
                }
                const string_view name = line.head(colon).trim();
                if (name.empty()) {
                    return false;
                }
                part_header header;
                header.name = string(name);
                header.value = string(line.tail(colon + 1).trim());
                headers.push_back(move(header));
            }
            pos = eol + 2;
        }

        data_start = terminator + 4;
        error = multipart_error::none;
        return true;
    }

    void scan_parts(const string_view body, const string_view boundary, const multipart_limits& limits,
                    scan_result& result) {
        const string delimiter_storage = "--" + string(boundary);
        const string_view delimiter = delimiter_storage.view();

        size_t pos = find_line_delimiter(body, delimiter, 0);
        if (pos == string_view::npos) {
            note_error(result, multipart_error::malformed_body);
            return;
        }

        byte_size total{0};
        for (;;) {
            size_t cursor = pos + delimiter.size();
            if (cursor + 2 <= body.size() && body[cursor] == '-' && body[cursor + 1] == '-') {
                return;
            }
            while (cursor < body.size() && is_ows(body[cursor])) {
                ++cursor;
            }
            if (cursor + 2 > body.size() || body[cursor] != cr || body[cursor + 1] != lf) {
                note_error(result, multipart_error::malformed_body);
                return;
            }
            const size_t part_start = cursor + 2;

            const size_t next = find_line_delimiter(body, delimiter, part_start);
            if (next == string_view::npos) {
                note_error(result, multipart_error::malformed_body);
                return;
            }
            const size_t part_limit = next;

            vector<part_header> headers;
            size_t data_start = part_start;
            multipart_error header_error = multipart_error::malformed_body;
            if (!parse_part_headers(body, part_start, part_limit, limits.max_header_size, headers, data_start,
                                    header_error)) {
                note_error(result, header_error);
                return;
            }

            size_t data_end = part_limit >= 2 ? part_limit - 2 : part_limit;
            if (data_end < data_start) {
                data_end = data_start;
            }
            const size_t data_size = data_end - data_start;

            if (headers.empty()) {
                note_error(result, multipart_error::missing_disposition);
                pos = next;
                continue;
            }
            if (result.fields.size() >= limits.max_parts) {
                note_error(result, multipart_error::too_many_parts);
                return;
            }
            if (data_size > limits.max_part_size.bytes()) {
                note_error(result, multipart_error::part_too_large);
                return;
            }
            if (total.bytes() + data_size > limits.max_total_size.bytes()) {
                note_error(result, multipart_error::total_too_large);
                return;
            }

            multipart_parser::field field;
            string disposition;
            for (const auto& header: headers) {
                if (iequals(header.name.view(), "content-disposition")) {
                    disposition = header.value;
                } else if (iequals(header.name.view(), "content-type")) {
                    field.content_type = header.value;
                }
                field.headers[header.name] = header.value;
            }

            if (disposition.empty()) {
                note_error(result, multipart_error::missing_disposition);
                pos = next;
                continue;
            }

            string kind;
            vector<mime_parameter> params;
            if (!parse_parameter_list(disposition.view(), kind, params) || !iequals(kind.view(), "form-data")) {
                note_error(result, multipart_error::malformed_body);
                return;
            }

            const auto* name_param = find_parameter(params, "name");
            if (name_param == nullptr || name_param->value.empty()) {
                note_error(result, multipart_error::missing_name);
                pos = next;
                continue;
            }
            field.name = name_param->value;

            const auto* filename_param = find_parameter(params, "filename");
            const auto* ext_filename_param = find_parameter(params, "filename*");
            if (ext_filename_param != nullptr) {
                string decoded;
                if (decode_ext_value(ext_filename_param->value.view(), decoded) && !decoded.empty()) {
                    field.filename = multipart_parser::normalize_filename(decoded.view());
                } else if (filename_param != nullptr) {
                    field.filename = multipart_parser::normalize_filename(filename_param->value.view());
                }
            } else if (filename_param != nullptr) {
                field.filename = multipart_parser::normalize_filename(filename_param->value.view());
            }

            total += byte_size{data_size};
            if (data_size > 0) {
                field.data = byte_vector(body.data() + data_start, body.data() + data_end);
            }
            result.fields.push_back(move(field));
            pos = next;
        }
    }
} // namespace


string multipart_error_message(const multipart_error error) {
    switch (error) {
        case multipart_error::none:
            return "no error";
        case multipart_error::missing_content_type:
            return "not a multipart/form-data request";
        case multipart_error::missing_boundary:
            return "multipart boundary parameter is missing";
        case multipart_error::invalid_boundary:
            return "multipart boundary is invalid";
        case multipart_error::malformed_body:
            return "multipart body is malformed";
        case multipart_error::missing_disposition:
            return "part is missing Content-Disposition";
        case multipart_error::missing_name:
            return "part Content-Disposition is missing the name parameter";
        case multipart_error::too_many_parts:
            return "too many multipart parts";
        case multipart_error::part_too_large:
            return "multipart part exceeds the size limit";
        case multipart_error::total_too_large:
            return "multipart body exceeds the total size limit";
        case multipart_error::headers_too_large:
            return "multipart part headers exceed the size limit";
    }
    return "unknown multipart error";
}

bool multipart_parser::is_valid_boundary(const string_view boundary) noexcept {
    if (boundary.empty() || boundary.size() > 70) {
        return false;
    }
    for (const char c: boundary) {
        if (!is_bchar(c)) {
            return false;
        }
    }
    return is_bchar_no_space(boundary.back());
}

bool multipart_parser::extract_boundary(const string_view content_type, string& boundary, multipart_error& error) {
    boundary.clear();
    error = multipart_error::missing_boundary;

    if (content_type.empty()) {
        error = multipart_error::missing_content_type;
        return false;
    }

    string media_type;
    vector<mime_parameter> params;
    if (!parse_parameter_list(content_type, media_type, params)) {
        return false;
    }
    if (!iequals(media_type.view(), "multipart/form-data")) {
        error = multipart_error::missing_content_type;
        return false;
    }

    const auto* boundary_param = find_parameter(params, "boundary");
    if (boundary_param == nullptr) {
        return false;
    }
    if (!is_valid_boundary(boundary_param->value.view())) {
        error = multipart_error::invalid_boundary;
        return false;
    }

    boundary = boundary_param->value;
    error = multipart_error::none;
    return true;
}

string multipart_parser::normalize_filename(const string_view filename) {
    string decoded;
    decoded.reserve(filename.size());
    for (size_t i = 0; i < filename.size(); ++i) {
        const char c = filename[i];
        if (c != '%' || i + 2 >= filename.size()) {
            if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F) {
                decoded += c;
            }
            continue;
        }
        const auto hex_value = [](const char digit) -> int {
            if (digit >= '0' && digit <= '9') {
                return digit - '0';
            }
            if (digit >= 'a' && digit <= 'f') {
                return digit - 'a' + 10;
            }
            if (digit >= 'A' && digit <= 'F') {
                return digit - 'A' + 10;
            }
            return -1;
        };
        const int high = hex_value(filename[i + 1]);
        const int low = hex_value(filename[i + 2]);
        if (high < 0 || low < 0) {
            decoded += c;
            continue;
        }
        const char decoded_char = static_cast<char>((high << 4) | low);
        if (decoded_char == '/' || decoded_char == '\\' || decoded_char == '\0') {
            decoded += decoded_char == '\0' ? '_' : decoded_char;
        } else {
            decoded += c;
            decoded += filename[i + 1];
            decoded += filename[i + 2];
        }
        i += 2;
    }

    size_t begin = 0;
    size_t end = decoded.size();
    for (size_t i = 0; i < decoded.size(); ++i) {
        if (decoded[i] == '/' || decoded[i] == '\\') {
            begin = i + 1;
        }
    }
    while (end > begin && is_ows(decoded[end - 1])) {
        --end;
    }

    string result;
    result.reserve(end - begin);
    for (size_t i = begin; i < end; ++i) {
        const char c = decoded[i];
        if (c == ':') {
            continue;
        }
        result += c;
    }

    while (!result.empty() && (result.back() == '.' || is_ows(result.back()))) {
        result.pop_back();
    }
    if (result == "." || result == ".." || result.empty()) {
        result.clear();
    }
    return result;
}

vector<multipart_parser::field> multipart_parser::parse(const string_view body, const string_view boundary,
                                                        multipart_error& error) const {
    error = multipart_error::none;
    if (body.empty()) {
        error = multipart_error::malformed_body;
        return {};
    }
    if (!is_valid_boundary(boundary)) {
        error = multipart_error::invalid_boundary;
        return {};
    }

    multipart_limits limits;
    limits.max_parts = max_fields;
    limits.max_part_size = max_field_size;
    limits.max_total_size = max_total_size;
    limits.max_header_size = max_header_size;

    scan_result result;
    scan_parts(body, boundary, limits, result);
    error = result.error;
    return move(result.fields);
}

bool multipart_parser::parse(const string_view content_type, const string_view body, vector<field>& fields,
                             multipart_error& error) const {
    fields.clear();
    string boundary;
    if (!extract_boundary(content_type, boundary, error)) {
        return false;
    }
    fields = parse(body, boundary.view(), error);
    return error == multipart_error::none;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
