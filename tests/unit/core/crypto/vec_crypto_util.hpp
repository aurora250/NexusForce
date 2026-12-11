#ifndef NEFORCE_TEST_VECC_CRYPTO_UTIL_HPP__
#define NEFORCE_TEST_VECC_CRYPTO_UTIL_HPP__
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/utility/optional.hpp>
#include <gtest/gtest.h>
namespace veccrypto {
    using namespace neforce;

    inline int hex_digit(const char value) {
        if (value >= '0' && value <= '9') {
            return value - '0';
        }
        if (value >= 'a' && value <= 'f') {
            return value - 'a' + 10;
        }
        if (value >= 'A' && value <= 'F') {
            return value - 'A' + 10;
        }
        return -1;
    }

    inline bool decode_hex(const string& text, byte_vector& output) {
        output.clear();
        if (text.size() % 2 != 0) {
            return false;
        }
        output.reserve(text.size() / 2);
        for (size_t i = 0; i < text.size(); i += 2) {
            const int high = hex_digit(text[i]);
            const int low = hex_digit(text[i + 1]);
            if (high < 0 || low < 0) {
                return false;
            }
            output.push_back(static_cast<byte_t>((high << 4) | low));
        }
        return true;
    }

    inline byte_vector hex(const string& text) {
        byte_vector result;
        if (!decode_hex(text, result)) {
            ADD_FAILURE() << "invalid hex fixture: " << text.data();
        }
        return result;
    }

    inline string to_hex(const const_byte_view data) {
        static const char digits[] = "0123456789abcdef";
        string result;
        result.reserve(data.size() * 2);
        for (size_t i = 0; i < data.size(); ++i) {
            result.push_back(digits[data[i] >> 4]);
            result.push_back(digits[data[i] & 0x0FU]);
        }
        return result;
    }

    inline string to_hex(const byte_vector& data) { return to_hex(data.view()); }

    // Resolves a repository-relative fixture path for the current working directory
    // (ctest runs from the build tree, so the source root is a few levels up).
    inline bool read_binary(const string& relative, byte_vector& output) {
        static const path prefixes[] = {path{""}, path{"../.."}, path{"../../.."}, path{"../../../.."}};
        for (const path& prefix: prefixes) {
            const string name = (prefix.data()[0] == '\0' ? ""_sv : "/"_sv) + relative;
            const path candidate = prefix / name.view();
            file input(candidate);
            if (input.is_opened()) {
                continue;
            }
            const string content = input.read_binary();
            output.assign(reinterpret_cast<const byte_t*>(content.data()),
                          reinterpret_cast<const byte_t*>(content.data()) + content.size());
            return true;
        }
        output.clear();
        return false;
    }

    inline bool read_text(const string& relative, string& output) {
        byte_vector data;
        if (!read_binary(relative, data)) {
            return false;
        }
        output.assign(reinterpret_cast<const char*>(data.data()), data.size());
        return true;
    }

    inline vector<string> split(const string& text, const char separator) {
        vector<string> fields;
        string current;
        for (const char value: text) {
            if (value == separator) {
                fields.push_back(current);
                current.clear();
            } else {
                current.push_back(value);
            }
        }
        fields.push_back(current);
        return fields;
    }

    struct table_row {
        vector<string> fields;
        string text;

        const string& at(const size_t index) const {
            static const string empty;
            return index < fields.size() ? fields[index] : empty;
        }

        string value(const size_t index) const { return at(index); }
        string_view view(const size_t index) const { return at(index).view(); }
    };

    inline vector<table_row> load_table(const string& relative) {
        vector<table_row> rows;
        string text;
        if (!read_text(relative, text)) {
            return rows;
        }
        string line;
        size_t index = 0;
        while (getline(text, index, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.empty() || line[0] == '#') {
                continue;
            }
            table_row row;
            row.text = line;
            row.fields = split(line, '|');
            rows.push_back(move(row));
        }
        return rows;
    }

} // namespace veccrypto
#endif // NEFORCE_TEST_VECC_CRYPTO_UTIL_HPP__
