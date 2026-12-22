#include <NeForce/network/http/http_range.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    bool parse_range_number(const string_view text, uint64_t& out) noexcept {
        if (text.empty()) {
            return false;
        }
        uint64_t value = 0;
        for (const char c: text) {
            if (c < '0' || c > '9') {
                return false;
            }
            const uint64_t digit = static_cast<uint64_t>(c - '0');
            if (value > numeric_traits<uint64_t>::max() / 10 ||
                (value == numeric_traits<uint64_t>::max() / 10 && digit > numeric_traits<uint64_t>::max() % 10)) {
                return false;
            }
            value = value * 10 + digit;
        }
        out = value;
        return true;
    }
} // namespace


range_parse_result parse_ranges_ex(const string_view range_header, const uint64_t file_size, vector<byte_range>& ranges,
                                   const size_t max_ranges) {
    ranges.clear();

    string_view remaining = http_trim_ows(range_header);
    if (remaining.empty()) {
        return range_parse_result::ignore;
    }

    const size_t eq = remaining.find('=');
    if (eq == string_view::npos) {
        return range_parse_result::ignore;
    }
    if (!http_iequals(http_trim_ows(remaining.head(eq)), "bytes")) {
        // RFC 9110 §14.1: unknown range units are ignored, not 416.
        return range_parse_result::ignore;
    }
    remaining = remaining.tail(eq + 1);

    size_t range_count = 0;
    bool saw_spec = false;
    while (true) {
        const size_t comma = remaining.find(',');
        const string_view spec = http_trim_ows(comma == string_view::npos ? remaining : remaining.head(comma));
        remaining = comma == string_view::npos ? string_view{} : remaining.tail(comma + 1);
        if (comma == string_view::npos) {
            // last item; loop ends below
        }
        if (spec.empty()) {
            if (comma == string_view::npos) {
                break;
            }
            return range_parse_result::ignore;
        }
        saw_spec = true;

        const size_t dash = spec.find('-');
        if (dash == string_view::npos || spec.find('-', dash + 1) != string_view::npos) {
            return range_parse_result::ignore;
        }
        const string_view start_text = http_trim_ows(spec.head(dash));
        const string_view end_text = http_trim_ows(spec.tail(dash + 1));

        if (start_text.empty() && end_text.empty()) {
            return range_parse_result::ignore;
        }

        if (start_text.empty()) {
            uint64_t suffix_length = 0;
            if (!parse_range_number(end_text, suffix_length)) {
                return range_parse_result::ignore;
            }
            if (suffix_length > 0 && file_size > 0) {
                const uint64_t start = suffix_length > file_size ? 0 : file_size - suffix_length;
                ranges.push_back(byte_range{start, file_size - 1});
                ++range_count;
            }
        } else {
            uint64_t start = 0;
            if (!parse_range_number(start_text, start)) {
                return range_parse_result::ignore;
            }
            uint64_t end = file_size == 0 ? 0 : file_size - 1;
            if (!end_text.empty()) {
                if (!parse_range_number(end_text, end)) {
                    return range_parse_result::ignore;
                }
            }
            if (file_size > 0 && start < file_size && start <= end) {
                ranges.push_back(byte_range{start, end >= file_size ? file_size - 1 : end});
                ++range_count;
            }
        }

        if (range_count > max_ranges) {
            ranges.clear();
            return range_parse_result::ignore;
        }
        if (comma == string_view::npos) {
            break;
        }
    }

    if (!saw_spec) {
        return range_parse_result::ignore;
    }
    return ranges.empty() ? range_parse_result::unsatisfiable : range_parse_result::ok;
}

string build_content_range(const byte_range& range, const uint64_t total_size) {
    string result;
    result += "bytes ";
    result += to_string(range.start);
    result += '-';
    result += to_string(range.end);
    result += '/';
    result += to_string(total_size);
    return result;
}

string build_multipart_ranges(const vector<byte_range>& ranges, const string_view content_type,
                              const string_view boundary, function<string(const byte_range&)> get_range_body,
                              const uint64_t total_size) {
    string result;
    result += "--";
    result += boundary;
    for (const auto& r: ranges) {
        result += "\r\nContent-Type: ";
        result += content_type;
        result += "\r\nContent-Range: ";
        result += build_content_range(r, total_size);
        result += "\r\n\r\n";
        result += get_range_body(r);
        result += "\r\n--";
        result += boundary;
    }
    result += "--\r\n";
    return result;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
