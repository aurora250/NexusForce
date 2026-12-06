#include <NeForce/core/utility/hexadecimal.hpp>
NEFORCE_BEGIN_NAMESPACE__

#ifndef NEFORCE_STANDARD_17
constexpr byte_t hexadecimal::invalid_xdigit;
#endif

string to_hex(const const_byte_view data, const hex_case letter_case) {
    string result;
    append_hex(result, data, letter_case);
    return result;
}

string to_hex(const byte_vector& data, const hex_case letter_case) {
    return to_hex(const_byte_view(data.data(), data.size()), letter_case);
}

string to_hex(const byte_t* data, const size_t size, const hex_case letter_case) {
    return to_hex(const_byte_view(data, size), letter_case);
}

void append_hex(string& out, const const_byte_view data, const hex_case letter_case) {
    if (data.empty()) {
        return;
    }
    out.reserve(out.size() + data.size() * 2);
    for (size_t index = 0; index < data.size(); ++index) {
        const byte_t byte = data[index];
        out.push_back(hex_char(static_cast<uint8_t>(byte >> 4), letter_case));
        out.push_back(hex_char(static_cast<uint8_t>(byte & 0x0FU), letter_case));
    }
}

void append_hex(string& out, const byte_vector& data, const hex_case letter_case) {
    append_hex(out, const_byte_view(data.data(), data.size()), letter_case);
}

void append_hex(string& out, const byte_t* data, const size_t size, const hex_case letter_case) {
    append_hex(out, const_byte_view(data, size), letter_case);
}

optional<byte_vector> from_hex(const string_view text) {
    if ((text.size() & 1U) != 0) {
        return none;
    }
    byte_vector result;
    result.resize(text.size() / 2);
    for (size_t index = 0; index < result.size(); ++index) {
        const auto pair = hexadecimal::xdigit_value(text[index * 2], text[index * 2 + 1]);
        if (!pair.first) {
            return none;
        }
        result[index] = pair.second;
    }
    return result;
}

bool from_hex(const string_view text, byte_vector& out) {
    auto decoded = from_hex(text);
    if (!decoded) {
        return false;
    }
    out = move(*decoded);
    return true;
}

NEFORCE_END_NAMESPACE__
