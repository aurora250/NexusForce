#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/encoding/base64.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr string_view begin_marker = "-----BEGIN ";
    constexpr string_view end_marker = "-----END ";
    constexpr string_view dashes = "-----";
    constexpr size_t line_width = 64;

    bool is_label_char(const char c) {
        return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
    }

    // Reads "<label>-----" starting at start; after is set past the trailing dashes.
    // Hyphens are valid label characters, so the delimiter is the first five-dash run.
    bool read_label(const string_view text, const size_t start, string_view& label, size_t& after) {
        size_t end = start;
        while (end < text.size()) {
            if (end + dashes.size() <= text.size() && text.substr(end, dashes.size()).compare(dashes) == 0) {
                break;
            }
            if (!is_label_char(text[end])) {
                return false;
            }
            ++end;
        }

        if (end == start) {
            return false;
        }
        if (end + dashes.size() > text.size()) {
            return false;
        }

        label = text.substr(start, end - start);
        after = end + dashes.size();
        return true;
    }

    // Skips the malformed block and positions the cursor on the next BEGIN marker so a bad block
    // cannot hide the blocks that follow it.
    void skip_failed_block(const string_view text, const size_t begin_pos, string_view& cursor) {
        const size_t next = text.find(begin_marker, begin_pos + begin_marker.size());
        cursor = next == string_view::npos ? string_view{} : text.substr(next);
    }
} // namespace


optional<pem_block> pem_decode_next(string_view& text) {
    const size_t begin_pos = text.find(begin_marker);
    if (begin_pos == string_view::npos) {
        text = string_view{};
        return none;
    }

    string_view label;
    size_t content_start = 0;
    if (!read_label(text, begin_pos + begin_marker.size(), label, content_start)) {
        skip_failed_block(text, begin_pos, text);
        return none;
    }

    const size_t end_pos = text.find(end_marker, content_start);
    if (end_pos == string_view::npos) {
        skip_failed_block(text, begin_pos, text);
        return none;
    }

    string_view end_label;
    size_t after_end = 0;
    if (!read_label(text, end_pos + end_marker.size(), end_label, after_end)) {
        skip_failed_block(text, begin_pos, text);
        return none;
    }
    if (end_label.compare(label) != 0) {
        skip_failed_block(text, begin_pos, text);
        return none;
    }

    pem_block block;
    block.label = string(label);
    try {
        block.der = base64::decode(text.substr(content_start, end_pos - content_start));
    } catch (const exception&) {
        skip_failed_block(text, begin_pos, text);
        return none;
    }

    size_t cursor = after_end;
    if (cursor < text.size() && text[cursor] == '\r') {
        ++cursor;
    }
    if (cursor < text.size() && text[cursor] == '\n') {
        ++cursor;
    }
    text = text.substr(cursor);
    return block;
}

optional<pem_block> pem_decode(const string_view text) {
    string_view cursor = text;
    return pem_decode_next(cursor);
}

string pem_encode(const string_view label, const const_byte_view der) {
    if (label.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("PEM label must not be empty"));
    }
    for (const char c: label) {
        if (!is_label_char(c)) {
            NEFORCE_THROW_EXCEPTION(value_exception("PEM label contains an invalid character"));
        }
    }

    string output;
    output.append("-----BEGIN ");
    output.append(label);
    output.append("-----\n");

    const string body = base64::encode(der);
    for (size_t offset = 0; offset < body.size(); offset += line_width) {
        const size_t remaining_chars = body.size() - offset;
        const size_t count = remaining_chars < line_width ? remaining_chars : line_width;
        output.append(body.data() + offset, count);
        output.push_back('\n');
    }

    output.append("-----END ");
    output.append(label);
    output.append("-----\n");
    return output;
}

NEFORCE_END_NAMESPACE__
