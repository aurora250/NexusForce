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
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/time/datetime.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
NEFORCE_BEGIN_NAMESPACE__

enum class distribution_point_name_kind : uint8_t {
    none,
    full_name,
    relative_name,
    unsupported
};

struct distribution_point_name {
    distribution_point_name_kind kind{distribution_point_name_kind::none}; ///< 名称形式
    vector<string> uris;                                                   ///< fullName 中的 URI
    vector<byte_vector> directory_names;                                   ///< fullName 中的 directoryName DER
    byte_vector relative_name;                                             ///< relativeName 的 RDN 内容 DER
    byte_vector encoded;                                                   ///< 原始 DistributionPointName DER
    bool duplicate{false};                                                 ///< fullName 或名称列表中出现重复项
    bool unsupported{false};                                               ///< 含不支持的 GeneralName
};

struct x509_cert_access {
    NEFORCE_NODISCARD static bool has_crl_distribution_points(const x509_cert& certificate) noexcept;
    NEFORCE_NODISCARD static bool key_usage_crl_sign(const x509_cert& certificate) noexcept;
    NEFORCE_NODISCARD static const_byte_view issuer_der(const x509_cert& certificate) noexcept;
    NEFORCE_NODISCARD static const vector<byte_vector>& crl_issuer_directory_names(const x509_cert& certificate);
    NEFORCE_NODISCARD static bool crl_distribution_points_missing(const x509_cert& certificate) noexcept;
    NEFORCE_NODISCARD static bool crl_distribution_points_duplicate(const x509_cert& certificate) noexcept;
    NEFORCE_NODISCARD static bool crl_distribution_points_unsupported(const x509_cert& certificate) noexcept;
    NEFORCE_NODISCARD static const vector<distribution_point_name>&
    crl_distribution_points(const x509_cert& certificate);
};

struct rsa_keygen_access {
    NEFORCE_NODISCARD static bool is_probable_prime(const bigint& candidate, size_t rounds);
    NEFORCE_NODISCARD static optional<bigint> mod_inverse_secret(const bigint& value, const bigint& modulus,
                                                                 bool modulus_is_odd);
    NEFORCE_NODISCARD static bigint mod_secret(const bigint& value, const bigint& modulus);

    NEFORCE_NODISCARD static bool public_cache_contains(const bigint& modulus) noexcept {
        return bigint::montgomery_cache_contains(modulus);
    }

    NEFORCE_NODISCARD static bool public_cache_contains_primes(const rsa_private_key& key) noexcept {
        return public_cache_contains(key.prime1_) || public_cache_contains(key.prime2_);
    }
};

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
constexpr byte_t OID_CRL_DISTRIBUTION_POINTS[] = {0x55, 0x1D, 0x1F};
constexpr byte_t OID_NAME_CONSTRAINTS[] = {0x55, 0x1D, 0x1E};
constexpr byte_t OID_EKU[] = {0x55, 0x1D, 0x25};
constexpr byte_t OID_SERVER_AUTH[] = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01};
constexpr byte_t OID_CLIENT_AUTH[] = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x02};
constexpr byte_t OID_ANY_EKU[] = {0x55, 0x1D, 0x25, 0x00};
// id-on-SmtpUTF8Mailbox (RFC 8398)
constexpr byte_t OID_SMTP_UTF8_MAILBOX[] = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x08, 0x09};

constexpr size_t pss_default_salt_length = 20;

class scrub_guard {
public:
    scrub_guard(void* data, const size_t size) noexcept :
    data_(data),
    size_(size) {}

    scrub_guard(const scrub_guard&) = delete;
    scrub_guard& operator=(const scrub_guard&) = delete;

    ~scrub_guard() {
        if (data_ != nullptr && size_ != 0) {
            memory_zero(data_, size_);
        }
    }

private:
    void* data_;
    size_t size_;
};

NEFORCE_ALWAYS_INLINE_INLINE bool view_equals(const const_byte_view value, const byte_t* expected,
                                              const size_t length) noexcept {
    if (value.size() != length) {
        return false;
    }
    // A zero-length comparison must not pass a null pointer to the comparison primitive.
    return length == 0 || memory_compare(value.data(), expected, length) == 0;
}

NEFORCE_ALWAYS_INLINE_INLINE bool bytes_equal(const const_byte_view lhs, const const_byte_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    // An empty range is equal to another empty range even when both data pointers are null.
    return lhs.empty() || memory_compare(lhs.data(), rhs.data(), lhs.size()) == 0;
}

NEFORCE_ALWAYS_INLINE_INLINE bool bytes_equal(const byte_vector& lhs, const const_byte_view rhs) noexcept {
    return bytes_equal(const_byte_view(lhs.data(), lhs.size()), rhs);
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
    return reader.next(element) && element.tag == asn1_tag::null_value && element.value.empty() && reader.empty();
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

inline void append_utf8_codepoint(string& out, const uint32_t codepoint) {
    if (codepoint <= 0x7FU) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7FFU) {
        out.push_back(static_cast<char>(0xC0U | (codepoint >> 6)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    } else if (codepoint <= 0xFFFFU) {
        out.push_back(static_cast<char>(0xE0U | (codepoint >> 12)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 6) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    } else {
        out.push_back(static_cast<char>(0xF0U | (codepoint >> 18)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 12) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 6) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    }
}

inline bool decode_utf8_strict(const const_byte_view value, string& out) {
    out.clear();
    size_t index = 0;
    while (index < value.size()) {
        const byte_t first = value[index++];
        uint32_t codepoint = 0;
        if (first <= 0x7FU) {
            codepoint = first;
        } else if (first >= 0xC2U && first <= 0xDFU) {
            if (index >= value.size()) {
                return false;
            }
            const byte_t second = value[index];
            if ((second & 0xC0U) != 0x80U) {
                return false;
            }
            ++index;
            codepoint = (static_cast<uint32_t>(first & 0x1FU) << 6) | (second & 0x3FU);
        } else if (first >= 0xE0U && first <= 0xEFU) {
            if (index + 1 >= value.size()) {
                return false;
            }
            const byte_t second = value[index];
            const byte_t third = value[index + 1];
            if ((second & 0xC0U) != 0x80U || (third & 0xC0U) != 0x80U) {
                return false;
            }
            index += 2;
            codepoint = (static_cast<uint32_t>(first & 0x0FU) << 12) | (static_cast<uint32_t>(second & 0x3FU) << 6) |
                        (third & 0x3FU);
            if (codepoint < 0x800U || (codepoint >= 0xD800U && codepoint <= 0xDFFFU)) {
                return false;
            }
        } else if (first >= 0xF0U && first <= 0xF4U) {
            if (index + 2 >= value.size()) {
                return false;
            }
            const byte_t second = value[index];
            const byte_t third = value[index + 1];
            const byte_t fourth = value[index + 2];
            if ((second & 0xC0U) != 0x80U || (third & 0xC0U) != 0x80U || (fourth & 0xC0U) != 0x80U) {
                return false;
            }
            index += 3;
            codepoint = (static_cast<uint32_t>(first & 0x07U) << 18) | (static_cast<uint32_t>(second & 0x3FU) << 12) |
                        (static_cast<uint32_t>(third & 0x3FU) << 6) | (fourth & 0x3FU);
            if (codepoint < 0x10000U || codepoint > 0x10FFFFU) {
                return false;
            }
        } else {
            return false;
        }
        append_utf8_codepoint(out, codepoint);
    }
    return true;
}

inline bool decode_utf16be_strict(const const_byte_view value, string& out) {
    out.clear();
    if ((value.size() % 2U) != 0U) {
        return false;
    }
    for (size_t index = 0; index < value.size(); index += 2) {
        const uint32_t unit = (static_cast<uint32_t>(value[index]) << 8) | value[index + 1];
        uint32_t codepoint = unit;
        if (unit >= 0xD800U && unit <= 0xDBFFU) {
            if (index + 2 >= value.size()) {
                return false;
            }
            const uint32_t low = (static_cast<uint32_t>(value[index + 2]) << 8) | value[index + 3];
            if (low < 0xDC00U || low > 0xDFFFU) {
                return false;
            }
            codepoint = 0x10000U + ((unit - 0xD800U) << 10) + (low - 0xDC00U);
            index += 2;
        } else if (unit >= 0xDC00U && unit <= 0xDFFFU) {
            return false;
        }
        append_utf8_codepoint(out, codepoint);
    }
    return true;
}

inline bool decode_utf32be_strict(const const_byte_view value, string& out) {
    out.clear();
    if ((value.size() % 4U) != 0U) {
        return false;
    }
    for (size_t index = 0; index < value.size(); index += 4) {
        const uint32_t codepoint = (static_cast<uint32_t>(value[index]) << 24) |
                                   (static_cast<uint32_t>(value[index + 1]) << 16) |
                                   (static_cast<uint32_t>(value[index + 2]) << 8) | value[index + 3];
        if (codepoint > 0x10FFFFU || (codepoint >= 0xD800U && codepoint <= 0xDFFFU)) {
            return false;
        }
        append_utf8_codepoint(out, codepoint);
    }
    return true;
}

inline void decode_latin1(const const_byte_view value, string& out) {
    out.clear();
    for (const byte_t character: value) {
        append_utf8_codepoint(out, character);
    }
}

inline bool is_printable_string_character(const byte_t character) noexcept {
    return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
           (character >= '0' && character <= '9') || character == ' ' || character == '\'' || character == '(' ||
           character == ')' || character == '+' || character == ',' || character == '-' || character == '.' ||
           character == '/' || character == ':' || character == '=' || character == '?';
}

inline bool is_allowed_ia5(const const_byte_view value) noexcept {
    for (const byte_t character: value) {
        if (character > 0x7FU) {
            return false;
        }
    }
    return true;
}

inline bool is_allowed_numeric_string(const const_byte_view value) noexcept {
    for (const byte_t character: value) {
        if ((character < '0' || character > '9') && character != ' ') {
            return false;
        }
    }
    return true;
}

inline bool is_allowed_visible_string(const const_byte_view value) noexcept {
    for (const byte_t character: value) {
        if (character < 0x20U || character > 0x7EU) {
            return false;
        }
    }
    return true;
}

inline string normalize_directory_string(const string_view value) {
    string result;
    bool pending_space = false;
    for (const char raw: value) {
        const auto character = static_cast<unsigned char>(raw);
        if (character == ' ' || character == '\t' || character == '\n' || character == '\r' || character == '\f' ||
            character == '\v') {
            if (!result.empty()) {
                pending_space = true;
            }
            continue;
        }
        if (pending_space) {
            result.push_back(' ');
            pending_space = false;
        }
        if (character >= 'A' && character <= 'Z') {
            result.push_back(static_cast<char>(character - 'A' + 'a'));
        } else {
            result.push_back(static_cast<char>(character));
        }
    }
    return result;
}

inline bool decode_name_value(const asn1_element& attribute_value, string& decoded, string& canonical_value) {
    if (attribute_value.tag_class != asn1_class::universal || attribute_value.constructed) {
        return false;
    }
    bool known_string = true;
    switch (attribute_value.tag) {
        case asn1_tag::utf8_string:
            if (!decode_utf8_strict(attribute_value.value, decoded)) {
                return false;
            }
            break;
        case asn1_tag::bmp_string:
            if (!decode_utf16be_strict(attribute_value.value, decoded)) {
                return false;
            }
            break;
        case asn1_tag::universal_string:
            if (!decode_utf32be_strict(attribute_value.value, decoded)) {
                return false;
            }
            break;
        case asn1_tag::printable_string:
            if (attribute_value.value.empty()) {
                decoded.clear();
                break;
            }
            for (const byte_t character: attribute_value.value) {
                if (!is_printable_string_character(character)) {
                    return false;
                }
            }
            decoded.assign(reinterpret_cast<const char*>(attribute_value.value.data()), attribute_value.value.size());
            break;
        case asn1_tag::ia5_string:
            if (!is_allowed_ia5(attribute_value.value)) {
                return false;
            }
            decoded.assign(reinterpret_cast<const char*>(attribute_value.value.data()), attribute_value.value.size());
            break;
        case asn1_tag::numeric_string:
            if (!is_allowed_numeric_string(attribute_value.value)) {
                return false;
            }
            decoded.assign(reinterpret_cast<const char*>(attribute_value.value.data()), attribute_value.value.size());
            break;
        case asn1_tag::visible_string:
            if (!is_allowed_visible_string(attribute_value.value)) {
                return false;
            }
            decoded.assign(reinterpret_cast<const char*>(attribute_value.value.data()), attribute_value.value.size());
            break;
        case asn1_tag::t61_string:
        case asn1_tag::videotex_string:
        case asn1_tag::graphic_string:
        case asn1_tag::general_string:
            decode_latin1(attribute_value.value, decoded);
            break;
        default:
            known_string = false;
            decoded.assign(reinterpret_cast<const char*>(attribute_value.value.data()), attribute_value.value.size());
            break;
    }
    canonical_value.clear();
    if (known_string) {
        canonical_value.push_back('s');
        canonical_value += normalize_directory_string(decoded.view());
    } else {
        canonical_value.push_back('r');
        canonical_value.push_back(static_cast<char>(static_cast<uint8_t>(attribute_value.tag)));
        canonical_value.append(decoded.data(), decoded.size());
    }
    return true;
}

inline string escape_name_value(const const_byte_view value) {
    string result;
    for (size_t index = 0; index < value.size(); ++index) {
        const char character = static_cast<char>(value[index]);
        const bool leading = index == 0;
        const bool trailing = index + 1 == value.size();
        if (character == ',' || character == '+' || character == '"' || character == '\\' || character == '<' ||
            character == '>' || character == ';' || (leading && (character == ' ' || character == '#')) ||
            (trailing && character == ' ')) {
            result.push_back('\\');
        }
        result.push_back(character);
    }
    return result;
}

inline void sort_canonical_attributes(vector<string>& attributes) {
    for (size_t index = 1; index < attributes.size(); ++index) {
        string current = move(attributes[index]);
        size_t position = index;
        while (position > 0 && current < attributes[position - 1]) {
            attributes[position] = move(attributes[position - 1]);
            --position;
        }
        attributes[position] = move(current);
    }
}

inline bool format_distinguished_name(const const_byte_view der, string& text, string* common_name,
                                      vector<vector<string>>* canonical_rdns = nullptr) {
    der_reader reader(der);
    asn1_element top;
    if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
        return false;
    }
    vector<string> parts;
    vector<vector<string>> canonical;
    asn1_element set;
    while (reader.next(set)) {
        if (set.tag != asn1_tag::set || !reader.enter(set)) {
            return false;
        }
        vector<string> canonical_rdn;
        asn1_element attribute;
        while (reader.next(attribute)) {
            if (attribute.tag != asn1_tag::sequence || !reader.enter(attribute)) {
                return false;
            }
            asn1_element attribute_oid;
            asn1_element attribute_value;
            if (!reader.next(attribute_oid) || attribute_oid.tag != asn1_tag::oid || !reader.next(attribute_value)) {
                return false;
            }
            const string dotted = oid_to_text(attribute_oid.value);
            string decoded;
            string canonical_value;
            if (!decode_name_value(attribute_value, decoded, canonical_value)) {
                return false;
            }
            const string displayed =
                    escape_name_value(const_byte_view(reinterpret_cast<const byte_t*>(decoded.data()), decoded.size()));
            const string_view short_name = short_attribute_name(dotted.view());
            string part(short_name.data(), short_name.size());
            part.push_back('=');
            part += displayed;
            parts.push_back(move(part));
            if (common_name != nullptr && dotted == "2.5.4.3") {
                *common_name = displayed;
            }
            string canonical_attribute = dotted;
            canonical_attribute.push_back('\0');
            canonical_attribute += canonical_value;
            canonical_rdn.push_back(move(canonical_attribute));
            if (!reader.empty() || !reader.leave()) {
                return false;
            }
        }
        if (!reader.leave()) {
            return false;
        }
        if (canonical_rdns != nullptr) {
            sort_canonical_attributes(canonical_rdn);
            canonical.push_back(move(canonical_rdn));
        }
    }
    if (canonical_rdns != nullptr) {
        *canonical_rdns = move(canonical);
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

inline bool canonical_rdn_equal(const vector<string>& lhs, const vector<string>& rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (size_t index = 0; index < lhs.size(); ++index) {
        const string& left = lhs[index];
        const string& right = rhs[index];
        if (left.size() != right.size()) {
            return false;
        }
        for (size_t i = 0; i < left.size(); ++i) {
            if (left[i] != right[i]) {
                return false;
            }
        }
    }
    return true;
}

inline bool canonical_rdns_equal(const vector<vector<string>>& lhs, const vector<vector<string>>& rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (size_t index = 0; index < lhs.size(); ++index) {
        if (!canonical_rdn_equal(lhs[index], rhs[index])) {
            return false;
        }
    }
    return true;
}

inline bool distinguished_name_equal(const const_byte_view lhs, const const_byte_view rhs) {
    string left_text;
    string right_text;
    vector<vector<string>> left_rdns;
    vector<vector<string>> right_rdns;
    if (!format_distinguished_name(lhs, left_text, nullptr, &left_rdns) ||
        !format_distinguished_name(rhs, right_text, nullptr, &right_rdns)) {
        return false;
    }
    return canonical_rdns_equal(left_rdns, right_rdns);
}

inline bool distinguished_name_prefix_matches(const const_byte_view subject, const const_byte_view constraint) {
    string subject_text;
    string constraint_text;
    vector<vector<string>> subject_rdns;
    vector<vector<string>> constraint_rdns;
    if (!format_distinguished_name(subject, subject_text, nullptr, &subject_rdns) ||
        !format_distinguished_name(constraint, constraint_text, nullptr, &constraint_rdns)) {
        return false;
    }
    if (subject_rdns.size() < constraint_rdns.size()) {
        return false;
    }
    for (size_t index = 0; index < constraint_rdns.size(); ++index) {
        if (!canonical_rdn_equal(subject_rdns[index], constraint_rdns[index])) {
            return false;
        }
    }
    return true;
}

inline bool distribution_point_name_identical(const distribution_point_name& lhs,
                                              const distribution_point_name& rhs) noexcept {
    if (lhs.kind != rhs.kind || lhs.unsupported != rhs.unsupported || lhs.duplicate != rhs.duplicate) {
        return false;
    }
    return bytes_equal(lhs.encoded, rhs.encoded.view());
}

inline bool parse_distribution_full_name(const const_byte_view value, distribution_point_name& out) {
    der_reader reader(value);
    asn1_element name;
    bool any = false;
    while (reader.next(name)) {
        any = true;
        if (name.tag_class != asn1_class::context) {
            return false;
        }
        if (name.tag_number == 6) {
            if (name.constructed || name.value.empty() || !is_allowed_ia5(name.value)) {
                return false;
            }
            string uri(reinterpret_cast<const char*>(name.value.data()), name.value.size());
            for (const string& existing: out.uris) {
                if (existing == uri) {
                    out.duplicate = true;
                }
            }
            out.uris.push_back(move(uri));
        } else if (name.tag_number == 4) {
            if (!name.constructed) {
                return false;
            }
            string formatted;
            if (!format_distinguished_name(name.value, formatted, nullptr)) {
                return false;
            }
            const byte_vector der(name.value.begin(), name.value.end());
            for (const byte_vector& existing: out.directory_names) {
                if (bytes_equal(existing, der.view())) {
                    out.duplicate = true;
                }
            }
            out.directory_names.push_back(der);
        } else {
            out.unsupported = true;
        }
    }
    return any && reader.empty();
}

inline bool parse_distribution_point_name(const asn1_element& wrapper, distribution_point_name& out) {
    out = distribution_point_name();
    if (wrapper.tag_class != asn1_class::context || wrapper.tag_number != 0 || !wrapper.constructed) {
        return false;
    }
    out.encoded.assign(wrapper.value.begin(), wrapper.value.end());
    der_reader reader(wrapper.value);
    asn1_element choice;
    if (!reader.next(choice) || !reader.empty() || choice.tag_class != asn1_class::context) {
        return false;
    }
    if (choice.tag_number == 0) {
        if (!choice.constructed) {
            return false;
        }
        out.kind = distribution_point_name_kind::full_name;
        return parse_distribution_full_name(choice.value, out);
    }
    if (choice.tag_number == 1) {
        if (!choice.constructed) {
            return false;
        }
        out.kind = distribution_point_name_kind::relative_name;
        out.relative_name.assign(choice.value.begin(), choice.value.end());
        return true;
    }
    out.kind = distribution_point_name_kind::unsupported;
    out.unsupported = true;
    return true;
}

inline bool parse_crl_distribution_points(const const_byte_view value, vector<distribution_point_name>& out,
                                          bool& missing, bool& duplicate, bool& unsupported,
                                          vector<byte_vector>* crl_issuers = nullptr) {
    out.clear();
    missing = false;
    duplicate = false;
    unsupported = false;
    if (crl_issuers != nullptr) {
        crl_issuers->clear();
    }
    der_reader reader(value);
    asn1_element top;
    if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
        return false;
    }
    asn1_element distribution_point;
    size_t count = 0;
    while (reader.next(distribution_point)) {
        if (distribution_point.tag != asn1_tag::sequence) {
            return false;
        }
        distribution_point_name name;
        bool has_name = false;
        bool has_reasons = false;
        bool has_issuer = false;
        der_reader fields(distribution_point.value);
        asn1_element field;
        while (fields.next(field)) {
            if (field.tag_class != asn1_class::context) {
                return false;
            }
            if (field.tag_number == 0) {
                if (has_name || !field.constructed) {
                    return false;
                }
                has_name = true;
                if (!parse_distribution_point_name(field, name)) {
                    return false;
                }
            } else if (field.tag_number == 1) {
                if (has_reasons || field.constructed || field.value.empty() || field.value[0] > 7) {
                    return false;
                }
                has_reasons = true;
            } else if (field.tag_number == 2) {
                if (has_issuer || !field.constructed) {
                    return false;
                }
                has_issuer = true;
                if (crl_issuers != nullptr) {
                    distribution_point_name issuer_names;
                    issuer_names.kind = distribution_point_name_kind::full_name;
                    if (!parse_distribution_full_name(field.value, issuer_names)) {
                        return false;
                    }
                    for (byte_vector& issuer: issuer_names.directory_names) {
                        crl_issuers->push_back(move(issuer));
                    }
                }
            } else {
                return false;
            }
        }
        if (!has_name) {
            name.kind = distribution_point_name_kind::none;
            missing = true;
        }
        if (name.kind == distribution_point_name_kind::unsupported || name.unsupported) {
            unsupported = true;
        }
        for (const distribution_point_name& existing: out) {
            if (distribution_point_name_identical(existing, name)) {
                duplicate = true;
            }
        }
        out.push_back(move(name));
        ++count;
    }
    return reader.leave() && reader.empty() && count != 0;
}

inline void append_der_length_bytes(byte_vector& out, const size_t length) {
    if (length < 0x80) {
        out.push_back(static_cast<byte_t>(length));
        return;
    }
    byte_t reversed[sizeof(size_t)] = {};
    size_t count = 0;
    size_t remaining = length;
    while (remaining != 0) {
        reversed[count++] = static_cast<byte_t>(remaining & 0xFFU);
        remaining >>= 8;
    }
    out.push_back(static_cast<byte_t>(0x80U | count));
    for (size_t index = count; index > 0; --index) {
        out.push_back(reversed[index - 1]);
    }
}

inline byte_vector relative_rdn_name_der(const const_byte_view content) {
    byte_vector set;
    set.push_back(0x31);
    append_der_length_bytes(set, content.size());
    for (size_t index = 0; index < content.size(); ++index) {
        set.push_back(content[index]);
    }
    byte_vector name;
    name.push_back(0x30);
    append_der_length_bytes(name, set.size());
    for (size_t index = 0; index < set.size(); ++index) {
        name.push_back(set[index]);
    }
    return name;
}

inline bool effective_directory_names(const distribution_point_name& name, const const_byte_view base,
                                      vector<vector<vector<string>>>& out) {
    if (name.kind == distribution_point_name_kind::full_name) {
        for (const byte_vector& directory: name.directory_names) {
            vector<vector<string>> rdns;
            string text;
            if (!format_distinguished_name(directory.view(), text, nullptr, &rdns)) {
                return false;
            }
            out.push_back(move(rdns));
        }
        return true;
    }
    if (name.kind != distribution_point_name_kind::relative_name || base.empty() || name.relative_name.empty()) {
        return false;
    }
    vector<vector<string>> base_rdns;
    string text;
    if (!format_distinguished_name(base, text, nullptr, &base_rdns)) {
        return false;
    }
    const byte_vector relative_name = relative_rdn_name_der(name.relative_name.view());
    vector<vector<string>> relative_rdns;
    if (!format_distinguished_name(relative_name.view(), text, nullptr, &relative_rdns)) {
        return false;
    }
    for (vector<string>& rdn: relative_rdns) {
        base_rdns.push_back(move(rdn));
    }
    out.push_back(move(base_rdns));
    return true;
}

inline bool distribution_point_names_match(const distribution_point_name& idp,
                                           const distribution_point_name& certificate,
                                           const const_byte_view idp_base = const_byte_view(),
                                           const const_byte_view cert_base = const_byte_view()) {
    if ((idp.kind != distribution_point_name_kind::full_name &&
         idp.kind != distribution_point_name_kind::relative_name) ||
        (certificate.kind != distribution_point_name_kind::full_name &&
         certificate.kind != distribution_point_name_kind::relative_name) ||
        idp.unsupported || certificate.unsupported || idp.duplicate || certificate.duplicate) {
        return false;
    }
    for (const string& idp_uri: idp.uris) {
        for (const string& cert_uri: certificate.uris) {
            if (idp_uri == cert_uri) {
                return true;
            }
        }
    }

    vector<vector<vector<string>>> idp_names;
    vector<vector<vector<string>>> cert_names;
    if (!effective_directory_names(idp, idp_base, idp_names) ||
        !effective_directory_names(certificate, cert_base, cert_names)) {
        return false;
    }
    for (const vector<vector<string>>& idp_name: idp_names) {
        for (const vector<vector<string>>& cert_name: cert_names) {
            if (canonical_rdns_equal(idp_name, cert_name)) {
                return true;
            }
        }
    }
    return false;
}

inline bool read_decimal(const const_byte_view data, const size_t offset, const size_t count, int32_t& value) {
    if (offset + count > data.size() || count == 0) {
        return false;
    }
    const char first = static_cast<char>(data[offset]);
    if (first < '0' || first > '9') {
        return false;
    }
    size_t consumed = 0;
    const string_view text(reinterpret_cast<const char*>(data.data()) + offset, count);
    value = to_int32(text, &consumed);
    return consumed == count;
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
    const size_t year_digits = generalized ? 4 : 2;
    const size_t expected = year_digits + 11;
    if (data.size() != expected) {
        return none;
    }
    int32_t year = 0;
    if (!read_decimal(data, 0, year_digits, year)) {
        return none;
    }
    if (!generalized) {
        year = year >= 50 ? 1900 + year : 2000 + year;
    }
    int32_t month = 0;
    int32_t day = 0;
    int32_t hour = 0;
    int32_t minute = 0;
    int32_t second = 0;
    const size_t offset = year_digits;
    if (!read_decimal(data, offset, 2, month) || !read_decimal(data, offset + 2, 2, day) ||
        !read_decimal(data, offset + 4, 2, hour) || !read_decimal(data, offset + 6, 2, minute)) {
        return none;
    }
    if (!read_decimal(data, offset + 8, 2, second)) {
        return none;
    }
    if (!dates::is_valid(year, month, day) || !times::is_valid(hour, minute, second)) {
        return none;
    }
    const dates parsed_date(year, month, day);
    const times parsed_time(hour, minute, second);
    constexpr days epoch_julian_day = 2440588;
    const seconds epoch = (parsed_date.to_julian_day() - epoch_julian_day) + parsed_time.to_seconds();
    constexpr int64_t nanoseconds_per_second = 1000000000;
    constexpr seconds min_representable_seconds = numeric_traits<int64_t>::min() / nanoseconds_per_second;
    constexpr seconds max_representable_seconds = numeric_traits<int64_t>::max() / nanoseconds_per_second;
    if (epoch < min_representable_seconds || epoch > max_representable_seconds) {
        return none;
    }
    return system_clock::from_seconds(epoch);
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
                !mgf_reader.empty() || !view_equals(mgf_oid_element.value, OID_MGF1, sizeof(OID_MGF1)) ||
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
            return key.type() == public_key::algorithm::ec && key.verify(parameters.algorithm, message, signature);
        case signature_parameters::kind::pkcs1: {
            if (parameters.digest != digest_algorithm::sha1) {
                return key.type() == public_key::algorithm::rsa && key.verify(parameters.algorithm, message, signature);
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
            return !digest.empty() && rsa->verify_pss(parameters.digest, parameters.mgf_digest, digest.view(),
                                                      signature, parameters.salt_length);
        }
    }
    return false;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_SRC_CORE_CRYPTO_CRYPTO_INTERNAL_HPP__
