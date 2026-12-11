#ifndef NEFORCE_TESTS_HELPER_VEC_CRYPTO_UTIL_HPP__
#define NEFORCE_TESTS_HELPER_VEC_CRYPTO_UTIL_HPP__
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/core/utility/optional.hpp>
#include <gtest/gtest.h>
namespace veccrypto {
    using namespace neforce;

    inline byte_vector hex(const string& text) {
        const optional<byte_vector> value = from_hex(text.view());
        if (!value) {
            ADD_FAILURE() << "invalid hex fixture: " << text.data();
            return {};
        }
        return *value;
    }

    // Resolves a repository-relative fixture path from the current working directory
    // (ctest runs from the build tree, so the source root is a few levels up).
    inline optional<path> resource_path(const string& relative) {
        static const path prefixes[] = {path{""}, path{".."}, path{"../.."}, path{"../../.."}, path{"../../../.."}};
        for (const path& prefix: prefixes) {
            const path candidate = prefix / relative.view();
            file input;
            if (input.open(candidate, false, file_access::read)) {
                input.close();
                return candidate;
            }
        }
        return none;
    }

    inline bool read_binary(const string& relative, byte_vector& output) {
        const optional<path> resolved = resource_path(relative);
        if (!resolved) {
            output.clear();
            return false;
        }
        file input;
        if (!input.open(*resolved, false, file_access::read)) {
            output.clear();
            return false;
        }
        const string content = input.read_binary();
        output.assign(reinterpret_cast<const byte_t*>(content.data()),
                      reinterpret_cast<const byte_t*>(content.data()) + content.size());
        return true;
    }

    inline bool read_text(const string& relative, string& output) {
        byte_vector data;
        if (!read_binary(relative, data)) {
            return false;
        }
        output.assign(reinterpret_cast<const char*>(data.data()), data.size());
        return true;
    }

    inline optional<x509_cert> load_cert(const string& name) {
        byte_vector data;
        if (!read_binary(string("tests/resource/vectors/x509/certs/") + name + ".der", data)) {
            return none;
        }
        return x509_cert::parse(data.view());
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
        for (string& line: text.split_line(false)) {
            if (line.empty() || line[0] == '#') {
                continue;
            }
            table_row row;
            row.text = move(line);
            row.fields = row.text.split('|', false);
            rows.push_back(move(row));
        }
        return rows;
    }

} // namespace veccrypto
#endif // NEFORCE_TESTS_HELPER_VEC_CRYPTO_UTIL_HPP__
