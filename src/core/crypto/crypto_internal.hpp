#ifndef NEFORCE_SRC_CORE_CRYPTO_CRYPTO_INTERNAL_HPP__
#define NEFORCE_SRC_CORE_CRYPTO_CRYPTO_INTERNAL_HPP__
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/digest.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/rsa.hpp>
#include <NeForce/core/crypto/signature.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

        constexpr byte_t OID_CN[] = {0x55, 0x04, 0x03};
        constexpr byte_t OID_C[] = {0x55, 0x04, 0x06};
        constexpr byte_t OID_L[] = {0x55, 0x04, 0x07};
        constexpr byte_t OID_ST[] = {0x55, 0x04, 0x08};
        constexpr byte_t OID_O[] = {0x55, 0x04, 0x0A};
        constexpr byte_t OID_OU[] = {0x55, 0x04, 0x0B};
        constexpr byte_t OID_EMAIL[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x09, 0x01};

        constexpr byte_t OID_SHA1[] = {0x2B, 0x0E, 0x03, 0x02, 0x1A};
        constexpr byte_t OID_SHA256[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01};
        constexpr byte_t OID_SHA384[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x02};
        constexpr byte_t OID_SHA512[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x03};
        constexpr byte_t OID_MGF1[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x08};

        constexpr byte_t OID_SHA1_RSA[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x05};
        constexpr byte_t OID_SHA256_RSA[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B};
        constexpr byte_t OID_SHA384_RSA[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0C};
        constexpr byte_t OID_SHA512_RSA[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0D};
        constexpr byte_t OID_RSA_PSS[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0A};
        constexpr byte_t OID_ECDSA_SHA256[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02};
        constexpr byte_t OID_ECDSA_SHA384[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x03};
        constexpr byte_t OID_ECDSA_SHA512[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x04};
        constexpr byte_t OID_ED25519[] = {0x2B, 0x65, 0x70};

        constexpr byte_t OID_EC_PUBLIC_KEY[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01};
        constexpr byte_t OID_P256[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07};
        constexpr byte_t OID_P384[] = {0x2B, 0x81, 0x04, 0x00, 0x22};
        constexpr byte_t OID_P521[] = {0x2B, 0x81, 0x04, 0x00, 0x23};

        constexpr byte_t OID_BASIC_CONSTRAINTS[] = {0x55, 0x1D, 0x13};
        constexpr byte_t OID_KEY_USAGE[] = {0x55, 0x1D, 0x0F};
        constexpr byte_t OID_SAN[] = {0x55, 0x1D, 0x11};
        constexpr byte_t OID_NAME_CONSTRAINTS[] = {0x55, 0x1D, 0x1E};
        constexpr byte_t OID_EKU[] = {0x55, 0x1D, 0x25};
        constexpr byte_t OID_SERVER_AUTH[] = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01};
        constexpr byte_t OID_CLIENT_AUTH[] = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x02};
        constexpr byte_t OID_ANY_EKU[] = {0x55, 0x1D, 0x25, 0x00};

        constexpr size_t pss_default_salt_length = 20;

        NEFORCE_ALWAYS_INLINE_INLINE bool view_equals(const const_byte_view value, const byte_t* expected,
                                                      const size_t length) noexcept {
            return value.size() == length && memory_compare(value.data(), expected, length) == 0;
        }

        NEFORCE_ALWAYS_INLINE_INLINE bool bytes_equal(const const_byte_view lhs,
                                                      const const_byte_view rhs) noexcept {
            return lhs.size() == rhs.size() && memory_compare(lhs.data(), rhs.data(), lhs.size()) == 0;
        }

        NEFORCE_ALWAYS_INLINE_INLINE bool bytes_equal(const byte_vector& lhs,
                                                      const const_byte_view rhs) noexcept {
            return bytes_equal(const_byte_view(lhs.data(), lhs.size()), rhs);
        }

        NEFORCE_ALWAYS_INLINE_INLINE bool constant_time_equal(const const_byte_view lhs,
                                                             const const_byte_view rhs) noexcept {
            if (lhs.size() != rhs.size()) {
                return false;
            }
            volatile byte_t difference = 0;
            for (size_t index = 0; index < lhs.size(); ++index) {
                difference = static_cast<byte_t>(difference | (lhs[index] ^ rhs[index]));
            }
            return difference == 0;
        }

        NEFORCE_ALWAYS_INLINE_INLINE bool constant_time_equal(const byte_t* lhs, const byte_t* rhs,
                                                             const size_t size) noexcept {
            volatile byte_t difference = 0;
            for (size_t index = 0; index < size; ++index) {
                difference = static_cast<byte_t>(difference | (lhs[index] ^ rhs[index]));
            }
            return difference == 0;
        }

        NEFORCE_ALWAYS_INLINE_INLINE void append_bytes(byte_vector& target, const const_byte_view data) {
            target.insert(target.end(), data.begin(), data.end());
        }

        NEFORCE_ALWAYS_INLINE_INLINE string_view trim_trailing_dot(const string_view value) noexcept {
            if (!value.empty() && value.back() == '.') {
                return value.substr(0, value.size() - 1);
            }
            return value;
        }

        inline optional<ec_curve> curve_from_oid(const const_byte_view encoded) noexcept {
            if (view_equals(encoded, OID_P256, sizeof(OID_P256))) {
                return ec_curve::secp256r1;
            }
            if (view_equals(encoded, OID_P384, sizeof(OID_P384))) {
                return ec_curve::secp384r1;
            }
            if (view_equals(encoded, OID_P521, sizeof(OID_P521))) {
                return ec_curve::secp521r1;
            }
            return none;
        }

        inline bool same_der(const x509_cert& lhs, const x509_cert& rhs) {
            return lhs.is_valid() && rhs.is_valid() && bytes_equal(lhs.raw(), rhs.raw());
        }

        inline string oid_to_text(const const_byte_view encoded) {
            const optional<oid> value = oid::parse(encoded);
            return value ? value->to_string() : string();
        }

        inline string serial_to_hex(const const_byte_view serial) {
            size_t start = 0;
            while (start + 1 < serial.size() && serial[start] == 0) {
                ++start;
            }
            return to_hex(const_byte_view(serial.data() + start, serial.size() - start), hex_case::upper);
        }

        inline bool read_small_integer(const const_byte_view value, uint32_t& out) noexcept {
            size_t offset = 0;
            while (offset + 1 < value.size() && value[offset] == 0) {
                ++offset;
            }
            if (value.size() - offset > 4) {
                out = 0xFFFFFFFFU;
                return true;
            }
            uint32_t result = 0;
            for (size_t index = offset; index < value.size(); ++index) {
                result = (result << 8) | value[index];
            }
            out = result;
            return true;
        }

        inline bool read_algorithm_oid(const_byte_view der, const_byte_view& oid_value, bool& has_parameters,
                                       const_byte_view& parameters) {
            der_reader reader(der);
            asn1_element top;
            if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
                return false;
            }
            asn1_element oid_element;
            if (!reader.next(oid_element) || oid_element.tag != asn1_tag::oid) {
                return false;
            }
            oid_value = oid_element.value;
            asn1_element parameter{};
            has_parameters = reader.next(parameter);
            parameters = parameter.raw;
            return reader.empty();
        }

        inline bool parse_algorithm_identifier_null(const_byte_view der, const_byte_view& oid_value) {
            bool has_parameters = false;
            const_byte_view parameters;
            if (!read_algorithm_oid(der, oid_value, has_parameters, parameters)) {
                return false;
            }
            if (!has_parameters) {
                return true;
            }
            der_reader reader(parameters);
            asn1_element element{};
            return reader.next(element) && element.tag == asn1_tag::null_value && element.value.empty() &&
                   reader.empty();
        }

        inline bool digest_from_oid(const const_byte_view value, digest_algorithm& digest) noexcept {
            if (view_equals(value, OID_SHA1, sizeof(OID_SHA1))) {
                digest = digest_algorithm::sha1;
                return true;
            }
            if (view_equals(value, OID_SHA256, sizeof(OID_SHA256))) {
                digest = digest_algorithm::sha256;
                return true;
            }
            if (view_equals(value, OID_SHA384, sizeof(OID_SHA384))) {
                digest = digest_algorithm::sha384;
                return true;
            }
            if (view_equals(value, OID_SHA512, sizeof(OID_SHA512))) {
                digest = digest_algorithm::sha512;
                return true;
            }
            return false;
        }

        inline bool parse_digest_algorithm_identifier(const_byte_view der, digest_algorithm& digest) {
            const_byte_view oid_value;
            return parse_algorithm_identifier_null(der, oid_value) && digest_from_oid(oid_value, digest);
        }

        inline byte_vector hash_digest(const digest_algorithm algorithm, const const_byte_view message) {
            switch (algorithm) {
                case digest_algorithm::sha1:
                    return SHA1::hash(message);
                case digest_algorithm::sha256:
                    return SHA256::hash(message);
                case digest_algorithm::sha384:
                    return SHA384::hash(message);
                case digest_algorithm::sha512:
                    return SHA512::hash(message);
                default:
                    return {};
            }
        }

        inline string_view short_attribute_name(const string_view dotted) noexcept {
            if (dotted == "2.5.4.3") {
                return "CN";
            }
            if (dotted == "2.5.4.6") {
                return "C";
            }
            if (dotted == "2.5.4.7") {
                return "L";
            }
            if (dotted == "2.5.4.8") {
                return "ST";
            }
            if (dotted == "2.5.4.10") {
                return "O";
            }
            if (dotted == "2.5.4.11") {
                return "OU";
            }
            if (dotted == "1.2.840.113549.1.9.1") {
                return "emailAddress";
            }
            return dotted;
        }

        inline string escape_name_value(const const_byte_view value) {
            string result;
            for (size_t index = 0; index < value.size(); ++index) {
                const char character = static_cast<char>(value[index]);
                const bool leading = index == 0;
                const bool trailing = index + 1 == value.size();
                if (character == ',' || character == '+' || character == '"' || character == '\\' ||
                    character == '<' || character == '>' || character == ';' ||
                    (leading && (character == ' ' || character == '#')) || (trailing && character == ' ')) {
                    result.push_back('\\');
                }
                result.push_back(character);
            }
            return result;
        }

        inline bool format_distinguished_name(const const_byte_view der, string& text, string* common_name) {
            der_reader reader(der);
            asn1_element top;
            if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
                return false;
            }
            vector<string> parts;
            asn1_element set;
            while (reader.next(set)) {
                if (set.tag != asn1_tag::set || !reader.enter(set)) {
                    return false;
                }
                asn1_element attribute;
                while (reader.next(attribute)) {
                    if (attribute.tag != asn1_tag::sequence || !reader.enter(attribute)) {
                        return false;
                    }
                    asn1_element attribute_oid;
                    asn1_element attribute_value;
                    if (!reader.next(attribute_oid) || attribute_oid.tag != asn1_tag::oid ||
                        !reader.next(attribute_value)) {
                        return false;
                    }
                    const string dotted = oid_to_text(attribute_oid.value);
                    const string displayed = escape_name_value(attribute_value.raw.view(attribute_value.header_size));
                    const string_view short_name = short_attribute_name(dotted.view());
                    string part(short_name.data(), short_name.size());
                    part.push_back('=');
                    part += displayed;
                    parts.push_back(move(part));
                    if (common_name != nullptr && dotted == "2.5.4.3") {
                        *common_name = displayed;
                    }
                    if (!reader.leave() || !reader.empty()) {
                        return false;
                    }
                }
                if (!reader.leave()) {
                    return false;
                }
            }
            text.clear();
            for (size_t index = parts.size(); index-- > 0;) {
                if (!text.empty()) {
                    text.push_back(',');
                }
                text += parts[index];
            }
            return true;
        }

        inline int64_t days_from_civil(int year, const unsigned month, const unsigned day) noexcept {
            year -= month <= 2 ? 1 : 0;
            const int era = (year >= 0 ? year : year - 399) / 400;
            const auto year_of_era = static_cast<unsigned>(year - era * 400);
            const auto day_of_year = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
            const auto day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
            return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(day_of_era) - 719468;
        }

        inline bool parse_digits(const const_byte_view data, const size_t offset, const size_t count, int& value) {
            if (offset + count > data.size()) {
                return false;
            }
            value = 0;
            for (size_t index = 0; index < count; ++index) {
                const char character = static_cast<char>(data[offset + index]);
                if (character < '0' || character > '9') {
                    return false;
                }
                value = value * 10 + (character - '0');
            }
            return true;
        }

        inline bool is_leap_year(const int year) noexcept {
            return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
        }

        inline int days_in_month(const int year, const int month) noexcept {
            static constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
            if (month == 2 && is_leap_year(year)) {
                return 29;
            }
            return month >= 1 && month <= 12 ? days[month - 1] : 0;
        }

        inline optional<system_clock::time_point> parse_time(const asn1_element& element) {
            if (element.tag != asn1_tag::utc_time && element.tag != asn1_tag::generalized_time) {
                return none;
            }
            const const_byte_view data = element.value;
            if (data.empty() || data[data.size() - 1] != 'Z') {
                return none;
            }
            const bool generalized = element.tag == asn1_tag::generalized_time;
            const size_t expected = generalized ? 15 : 13;
            if (data.size() != expected && !(data.size() == expected - 2)) {
                return none;
            }
            size_t offset = 0;
            int year = 0;
            if (generalized) {
                if (!parse_digits(data, 0, 4, year)) {
                    return none;
                }
                offset = 4;
            } else {
                int short_year = 0;
                if (!parse_digits(data, 0, 2, short_year)) {
                    return none;
                }
                year = short_year >= 50 ? 1900 + short_year : 2000 + short_year;
                offset = 2;
            }
            int month = 0;
            int day = 0;
            int hour = 0;
            int minute = 0;
            int second = 0;
            if (!parse_digits(data, offset, 2, month) || !parse_digits(data, offset + 2, 2, day) ||
                !parse_digits(data, offset + 4, 2, hour) || !parse_digits(data, offset + 6, 2, minute)) {
                return none;
            }
            const bool has_seconds = data.size() >= offset + 10;
            if (has_seconds && !parse_digits(data, offset + 8, 2, second)) {
                return none;
            }
            if (month < 1 || month > 12 || day < 1 || day > days_in_month(year, month) || hour > 23 ||
                minute > 59 || second > 59) {
                return none;
            }
            const int64_t epoch = days_from_civil(year, static_cast<unsigned>(month), static_cast<unsigned>(day)) *
                                          86400 +
                                  static_cast<int64_t>(hour) * 3600L + static_cast<int64_t>(minute) * 60L +
                                  static_cast<int64_t>(second);
            return system_clock::time_point(time_cast<system_clock::duration>(seconds(epoch)));
        }

        struct signature_parameters {
            enum class kind : uint8_t {
                pkcs1,
                pss,
                ecdsa,
                ed25519
            };

            kind type{kind::pkcs1};
            digest_algorithm digest{digest_algorithm::sha256};
            digest_algorithm mgf_digest{digest_algorithm::sha256};
            bool salt_present{false};
            size_t salt_length{pss_default_salt_length};
            signature_algorithm algorithm{signature_algorithm::rsa_pkcs1_sha256};
            bool valid{false};
        };

        inline bool parse_pss_parameters(const asn1_element& element, signature_parameters& result) {
            der_reader reader(element.raw);
            asn1_element sequence;
            if (!reader.next(sequence) || sequence.tag != asn1_tag::sequence || !reader.enter(sequence)) {
                return false;
            }
            digest_algorithm hash = digest_algorithm::sha1;
            digest_algorithm mgf_hash = digest_algorithm::sha1;
            size_t salt_length = pss_default_salt_length;
            bool salt_present = false;
            bool hash_seen = false;
            bool mgf_seen = false;
            bool salt_seen = false;
            bool trailer_seen = false;
            asn1_element parameter;
            while (reader.next(parameter)) {
                if (parameter.tag_class != asn1_class::context || !parameter.constructed || !reader.enter(parameter)) {
                    return false;
                }
                asn1_element inner;
                if (parameter.tag_number == 0) {
                    if (hash_seen || !reader.next(inner) || inner.tag != asn1_tag::sequence ||
                        !parse_digest_algorithm_identifier(inner.raw, hash)) {
                        return false;
                    }
                    hash_seen = true;
                } else if (parameter.tag_number == 1) {
                    if (mgf_seen || !reader.next(inner) || inner.tag != asn1_tag::sequence) {
                        return false;
                    }
                    mgf_seen = true;
                    der_reader mgf_reader(inner.raw);
                    asn1_element mgf_sequence;
                    asn1_element mgf_oid_element;
                    asn1_element mgf_hash_sequence;
                    if (!mgf_reader.next(mgf_sequence) || !mgf_reader.enter(mgf_sequence) ||
                        !mgf_reader.next(mgf_oid_element) || mgf_oid_element.tag != asn1_tag::oid ||
                        !mgf_reader.next(mgf_hash_sequence) || mgf_hash_sequence.tag != asn1_tag::sequence ||
                        !mgf_reader.empty() ||
                        !view_equals(mgf_oid_element.value, OID_MGF1, sizeof(OID_MGF1)) ||
                        !parse_digest_algorithm_identifier(mgf_hash_sequence.raw, mgf_hash)) {
                        return false;
                    }
                } else if (parameter.tag_number == 2) {
                    if (salt_seen || !reader.next(inner) || inner.tag != asn1_tag::integer) {
                        return false;
                    }
                    uint32_t salt_value = 0;
                    if (!read_small_integer(inner.value, salt_value) || salt_value > 0xFFFFU) {
                        return false;
                    }
                    salt_seen = true;
                    salt_present = true;
                    salt_length = salt_value;
                } else if (parameter.tag_number == 3) {
                    if (trailer_seen || !reader.next(inner) || inner.tag != asn1_tag::integer) {
                        return false;
                    }
                    uint32_t trailer = 0;
                    if (!read_small_integer(inner.value, trailer) || trailer != 1) {
                        return false;
                    }
                    trailer_seen = true;
                } else {
                    return false;
                }
                if (!reader.empty() || !reader.leave()) {
                    return false;
                }
            }
            if (!reader.empty() || !reader.leave() || !reader.empty()) {
                return false;
            }
            result.type = signature_parameters::kind::pss;
            result.digest = hash;
            result.mgf_digest = mgf_hash;
            result.salt_present = salt_present;
            result.salt_length = salt_length;
            result.valid = true;
            return true;
        }

        inline bool parse_signature_algorithm(const_byte_view der, signature_parameters& result) {
            der_reader reader(der);
            asn1_element top;
            if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
                return false;
            }
            asn1_element oid_element;
            if (!reader.next(oid_element) || oid_element.tag != asn1_tag::oid) {
                return false;
            }
            auto finish_without_parameters = [&reader]() { return reader.empty(); };
            auto finish_with_null_parameters = [&reader]() -> bool {
                if (reader.empty()) {
                    return true;
                }
                asn1_element parameter;
                if (!reader.next(parameter) || parameter.tag != asn1_tag::null_value || !parameter.value.empty()) {
                    return false;
                }
                return reader.empty();
            };
            const const_byte_view value = oid_element.value;
            if (view_equals(value, OID_SHA1_RSA, sizeof(OID_SHA1_RSA))) {
                if (!finish_with_null_parameters()) {
                    return false;
                }
                result.type = signature_parameters::kind::pkcs1;
                result.digest = digest_algorithm::sha1;
                result.mgf_digest = digest_algorithm::sha1;
                result.algorithm = signature_algorithm::rsa_pkcs1_sha256;
                result.valid = true;
                return true;
            }
            if (view_equals(value, OID_SHA256_RSA, sizeof(OID_SHA256_RSA))) {
                if (!finish_with_null_parameters()) {
                    return false;
                }
                result.type = signature_parameters::kind::pkcs1;
                result.digest = digest_algorithm::sha256;
                result.mgf_digest = digest_algorithm::sha256;
                result.algorithm = signature_algorithm::rsa_pkcs1_sha256;
                result.valid = true;
                return true;
            }
            if (view_equals(value, OID_SHA384_RSA, sizeof(OID_SHA384_RSA))) {
                if (!finish_with_null_parameters()) {
                    return false;
                }
                result.type = signature_parameters::kind::pkcs1;
                result.digest = digest_algorithm::sha384;
                result.mgf_digest = digest_algorithm::sha384;
                result.algorithm = signature_algorithm::rsa_pkcs1_sha384;
                result.valid = true;
                return true;
            }
            if (view_equals(value, OID_SHA512_RSA, sizeof(OID_SHA512_RSA))) {
                if (!finish_with_null_parameters()) {
                    return false;
                }
                result.type = signature_parameters::kind::pkcs1;
                result.digest = digest_algorithm::sha512;
                result.mgf_digest = digest_algorithm::sha512;
                result.algorithm = signature_algorithm::rsa_pkcs1_sha512;
                result.valid = true;
                return true;
            }
            if (view_equals(value, OID_ECDSA_SHA256, sizeof(OID_ECDSA_SHA256))) {
                if (!finish_without_parameters()) {
                    return false;
                }
                result.type = signature_parameters::kind::ecdsa;
                result.digest = digest_algorithm::sha256;
                result.mgf_digest = digest_algorithm::sha256;
                result.algorithm = signature_algorithm::ecdsa_secp256r1_sha256;
                result.valid = true;
                return true;
            }
            if (view_equals(value, OID_ECDSA_SHA384, sizeof(OID_ECDSA_SHA384))) {
                if (!finish_without_parameters()) {
                    return false;
                }
                result.type = signature_parameters::kind::ecdsa;
                result.digest = digest_algorithm::sha384;
                result.mgf_digest = digest_algorithm::sha384;
                result.algorithm = signature_algorithm::ecdsa_secp384r1_sha384;
                result.valid = true;
                return true;
            }
            if (view_equals(value, OID_ECDSA_SHA512, sizeof(OID_ECDSA_SHA512))) {
                if (!finish_without_parameters()) {
                    return false;
                }
                result.type = signature_parameters::kind::ecdsa;
                result.digest = digest_algorithm::sha512;
                result.mgf_digest = digest_algorithm::sha512;
                result.algorithm = signature_algorithm::ecdsa_secp521r1_sha512;
                result.valid = true;
                return true;
            }
            if (view_equals(value, OID_ED25519, sizeof(OID_ED25519))) {
                if (!finish_without_parameters()) {
                    return false;
                }
                result.type = signature_parameters::kind::ed25519;
                result.algorithm = signature_algorithm::ed25519;
                result.valid = true;
                return true;
            }
            if (!view_equals(value, OID_RSA_PSS, sizeof(OID_RSA_PSS))) {
                return false;
            }
            result.digest = digest_algorithm::sha1;
            result.mgf_digest = digest_algorithm::sha1;
            result.salt_length = pss_default_salt_length;
            result.salt_present = false;
            result.algorithm = signature_algorithm::rsa_pss_rsae_sha256;
            result.type = signature_parameters::kind::pss;
            if (reader.empty()) {
                result.valid = true;
                return true;
            }
            asn1_element parameters;
            if (!reader.next(parameters) || parameters.tag != asn1_tag::sequence) {
                return false;
            }
            signature_parameters parsed;
            if (!parse_pss_parameters(parameters, parsed)) {
                return false;
            }
            if (!reader.empty()) {
                return false;
            }
            result = parsed;
            switch (parsed.digest) {
                case digest_algorithm::sha384:
                    result.algorithm = signature_algorithm::rsa_pss_rsae_sha384;
                    break;
                case digest_algorithm::sha512:
                    result.algorithm = signature_algorithm::rsa_pss_rsae_sha512;
                    break;
                default:
                    result.algorithm = signature_algorithm::rsa_pss_rsae_sha256;
                    break;
            }
            result.valid = true;
            return true;
        }

        // Verifies a signature over the message using previously parsed parameters.
        // SHA-1 PKCS#1 signatures are checked through the raw RSA primitive because
        // signature_algorithm has no SHA-1 identifier.
        inline bool verify_signed_data(const public_key& key, const signature_parameters& parameters,
                                       const const_byte_view message, const const_byte_view signature) {
            if (!parameters.valid || !key.is_valid()) {
                return false;
            }
            switch (parameters.type) {
                case signature_parameters::kind::ed25519:
                    return key.type() == public_key::algorithm::ed25519 &&
                           key.verify(signature_algorithm::ed25519, message, signature);
                case signature_parameters::kind::ecdsa:
                    return key.type() == public_key::algorithm::ec &&
                           key.verify(parameters.algorithm, message, signature);
                case signature_parameters::kind::pkcs1: {
                    if (parameters.digest != digest_algorithm::sha1) {
                        return key.type() == public_key::algorithm::rsa &&
                               key.verify(parameters.algorithm, message, signature);
                    }
                    const optional<rsa_public_key> rsa = key.as_rsa();
                    if (!rsa) {
                        return false;
                    }
                    const byte_vector digest = hash_digest(parameters.digest, message);
                    return !digest.empty() && rsa->verify_pkcs1(parameters.digest, digest.view(), signature);
                }
                case signature_parameters::kind::pss: {
                    const optional<rsa_public_key> rsa = key.as_rsa();
                    if (!rsa) {
                        return false;
                    }
                    const byte_vector digest = hash_digest(parameters.digest, message);
                    return !digest.empty() && rsa->verify_pss(parameters.digest, parameters.mgf_digest,
                                                              digest.view(), signature, parameters.salt_length);
                }
            }
            return false;
        }

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_SRC_CORE_CRYPTO_CRYPTO_INTERNAL_HPP__
