#ifndef NEFORCE_TEST_VECTOR_FIXTURE_HPP__
#define NEFORCE_TEST_VECTOR_FIXTURE_HPP__
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/file/json/json_parser.hpp>
#include <NeForce/core/file/json/json_value.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
namespace neforce {
    namespace test {
        inline string parent_directory(const string& path) {
            const size_t separator = path.find_last_of("/\\");
            if (separator == string::npos) {
                return {};
            }
            return path.substr(0, separator);
        }

        inline bool probe_fixture_root(const string& base) {
            return path::exists(base + "/hash/hash_differential.json");
        }

        inline string read_text(const string& path) {
            file input(neforce::path{path});
            if (!input.is_opened()) {
                throw value_exception(("cannot open fixture: " + path).data());
            }
            return input.read_binary();
        }

        inline string fixture_root() {
#ifdef NEFORCE_VECTOR_ROOT
            if (probe_fixture_root(NEFORCE_VECTOR_ROOT)) {
                return NEFORCE_VECTOR_ROOT;
            }
#endif
            string base = parent_directory(__FILE__);
            while (!base.empty()) {
                const string candidate = base + "/tests/resource/vectors";
                if (probe_fixture_root(candidate)) {
                    return candidate;
                }
                const string parent = parent_directory(base);
                if (parent == base) {
                    break;
                }
                base = parent;
            }
            if (probe_fixture_root("tests/resource/vectors")) {
                return "tests/resource/vectors";
            }
            throw value_exception("cannot locate tests/resource/vectors");
        }

        class fixture {
        public:
            explicit fixture(const string& relative) :
            text_(read_text(fixture_root() + "/" + relative)),
            doc_(json_parser(string_view(text_.data(), text_.size())).parse()) {}

            fixture(const fixture&) = delete;
            fixture& operator=(const fixture&) = delete;

            NEFORCE_NODISCARD const json_value& root() const noexcept { return doc_.root(); }

        private:
            string text_;
            json_document doc_;
        };

        inline const json_value& member_or_throw(const json_value& value, const char* key) {
            if (!value.is_object()) {
                throw value_exception((string("expected object at key ") + key).data());
            }
            const json_value* found = value.as_object().get_member(string_view(key));
            if (found == nullptr) {
                throw value_exception((string("missing key ") + key).data());
            }
            return *found;
        }

        inline const json_value* optional_member(const json_value& value, const char* key) {
            if (!value.is_object()) {
                return nullptr;
            }
            return value.as_object().get_member(string_view(key));
        }

        inline uint64_t as_u64(const json_value& value) {
            if (!value.is_number()) {
                throw value_exception("expected number");
            }
            return static_cast<uint64_t>(value.as_number().as_uinteger());
        }

        inline string as_text(const json_value& value) {
            if (!value.is_string()) {
                throw value_exception("expected string");
            }
            const string_view text = value.as_string().get_value();
            return string(text.data(), text.size());
        }

        inline byte_vector hex_bytes(const string& text) {
            const optional<byte_vector> decoded = from_hex(string_view(text.data(), text.size()));
            if (!decoded) {
                throw value_exception(("invalid hex in fixture: "_s + text.substr(0, 64)).data());
            }
            return *decoded;
        }

        inline byte_vector bytes_of(const json_value& value) { return hex_bytes(as_text(value)); }

        inline uint64_t splitmix64_next(uint64_t& state) noexcept {
            state += 0x9E3779B97F4A7C15ULL;
            uint64_t z = state;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
            return z ^ (z >> 31);
        }

        inline byte_vector pattern_bytes(const uint64_t seed, const size_t length) {
            byte_vector data;
            data.resize(length);
            uint64_t state = seed;
            size_t offset = 0;
            while (offset < length) {
                uint64_t word = splitmix64_next(state);
                for (size_t i = 0; i < 8 && offset < length; ++i) {
                    data[offset++] = static_cast<byte_t>(word & 0xFFU);
                    word >>= 8;
                }
            }
            return data;
        }

        inline byte_vector resolve_input(const json_value& value) {
            if (value.is_string()) {
                return bytes_of(value);
            }
            const uint64_t length = as_u64(member_or_throw(value, "len"));
            const uint64_t seed = as_u64(member_or_throw(value, "seed"));
            if (length > (1ULL << 28)) {
                throw value_exception("fixture input too large");
            }
            byte_vector data = pattern_bytes(seed, static_cast<size_t>(length));
            const byte_vector probe = bytes_of(member_or_throw(value, "probe"));
            if (probe.size() > data.size()) {
                throw value_exception("fixture probe longer than input");
            }
            for (size_t i = 0; i < probe.size(); ++i) {
                if (probe[i] != data[i]) {
                    throw value_exception(
                            ("splitmix64 stream mismatch against fixture probe at byte " + to_string(i)).data());
                }
            }
            return data;
        }

        inline void expect_bytes(const byte_vector& actual, const byte_vector& expected, const string& what) {
            ASSERT_EQ(actual.size(), expected.size()) << what.data();
            for (size_t i = 0; i < actual.size(); ++i) {
                ASSERT_EQ(static_cast<unsigned>(actual[i]), static_cast<unsigned>(expected[i]))
                        << what.data() << " at byte " << i;
            }
        }

        inline void expect_hex(const byte_vector& actual, const string& expected_hex, const string& what) {
            expect_bytes(actual, hex_bytes(expected_hex), what);
        }

        inline const_byte_view view_of(const byte_vector& data) { return data.view(); }

    } // namespace test
} // namespace neforce

#endif // NEFORCE_TEST_VECTOR_FIXTURE_HPP__
