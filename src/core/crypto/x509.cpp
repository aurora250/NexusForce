#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/time/duration.hpp>
NEFORCE_BEGIN_NAMESPACE__

struct x509_name_access {
    static void set(x509_name& target, const_byte_view raw, string text, string common_name) {
        target.raw_.assign(raw.begin(), raw.end());
        target.text_ = move(text);
        target.common_name_ = move(common_name);
    }
};

namespace {
    constexpr byte_t OID_CN[] = {0x55, 0x04, 0x03};
    constexpr byte_t OID_C[] = {0x55, 0x04, 0x06};
    constexpr byte_t OID_L[] = {0x55, 0x04, 0x07};
    constexpr byte_t OID_ST[] = {0x55, 0x04, 0x08};
    constexpr byte_t OID_O[] = {0x55, 0x04, 0x0A};
    constexpr byte_t OID_OU[] = {0x55, 0x04, 0x0B};
    constexpr byte_t OID_EMAIL[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x09, 0x01};

    constexpr byte_t OID_SHA256_RSA[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B};
    constexpr byte_t OID_SHA384_RSA[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0C};
    constexpr byte_t OID_SHA512_RSA[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0D};
    constexpr byte_t OID_RSA_PSS[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0A};
    constexpr byte_t OID_ECDSA_SHA256[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02};
    constexpr byte_t OID_ECDSA_SHA384[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x03};
    constexpr byte_t OID_ECDSA_SHA512[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x04};
    constexpr byte_t OID_ED25519[] = {0x2B, 0x65, 0x70};
    constexpr byte_t OID_SHA256[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01};
    constexpr byte_t OID_SHA384[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x02};
    constexpr byte_t OID_SHA512[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x03};

    constexpr byte_t OID_BASIC_CONSTRAINTS[] = {0x55, 0x1D, 0x13};
    constexpr byte_t OID_KEY_USAGE[] = {0x55, 0x1D, 0x0F};
    constexpr byte_t OID_SAN[] = {0x55, 0x1D, 0x11};

    bool view_equals(const const_byte_view value, const byte_t* expected, const size_t length) {
        if (value.size() != length) {
            return false;
        }
        for (size_t i = 0; i < length; ++i) {
            if (value[i] != expected[i]) {
                return false;
            }
        }
        return true;
    }

    string oid_to_text(const const_byte_view encoded) {
        const optional<oid> value = oid::parse(encoded);
        return value ? value->to_string() : string();
    }

    string_view short_attribute_name(const string_view dotted) {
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

    string escape_value(const_byte_view value) {
        string result;
        for (size_t i = 0; i < value.size(); ++i) {
            const char c = static_cast<char>(value[i]);
            const bool leading = i == 0;
            const bool trailing = i + 1 == value.size();
            if (c == ',' || c == '+' || c == '"' || c == '\\' || c == '<' || c == '>' || c == ';' ||
                (leading && (c == ' ' || c == '#')) || (trailing && c == ' ')) {
                result.push_back('\\');
            }
            result.push_back(c);
        }
        return result;
    }

    bool parse_name(const_byte_view der, x509_name& name) {
        der_reader reader(der);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
        vector<string> parts;
        string common_name;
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
                const string displayed = escape_value(attribute_value.raw.view(attribute_value.header_size));
                parts.push_back(short_attribute_name(dotted.view()) + "="_s + displayed);
                if (dotted == "2.5.4.3") {
                    common_name = displayed;
                }
                if (!reader.leave()) {
                    return false;
                }
            }
            if (!reader.leave()) {
                return false;
            }
        }
        string text;
        for (size_t i = parts.size(); i-- > 0;) {
            if (!text.empty()) {
                text.push_back(',');
            }
            text += parts[i];
        }
        x509_name_access::set(name, der, move(text), move(common_name));
        return true;
    }

    int64_t days_from_civil(int year, const unsigned month, const unsigned day) {
        year -= month <= 2 ? 1 : 0;
        const int era = (year >= 0 ? year : year - 399) / 400;
        const auto yoe = static_cast<unsigned>(year - era * 400);
        const auto doy = (153 * (month + (month > 2 ? static_cast<unsigned>(-3) : 9)) + 2) / 5 + day - 1;
        const auto doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
    }

    bool parse_digits(const_byte_view data, const size_t offset, const size_t count, int& value) {
        if (offset + count > data.size()) {
            return false;
        }
        value = 0;
        for (size_t i = 0; i < count; ++i) {
            const char c = static_cast<char>(data[offset + i]);
            if (c < '0' || c > '9') {
                return false;
            }
            value = value * 10 + (c - '0');
        }
        return true;
    }

    optional<system_clock::time_point> parse_time(const asn1_element& element) {
        const const_byte_view data = element.value;
        int year = 0;
        size_t offset = 0;
        size_t length = data.size();
        if (length > 0 && data[length - 1] == 'Z') {
            --length;
        } else {
            return none;
        }
        if (element.tag == asn1_tag::utc_time) {
            int short_year = 0;
            if (!parse_digits(data, 0, 2, short_year)) {
                return none;
            }
            year = short_year < 50 ? 2000 + short_year : 1900 + short_year;
            offset = 2;
        } else if (element.tag == asn1_tag::generalized_time) {
            if (!parse_digits(data, 0, 4, year)) {
                return none;
            }
            offset = 4;
        } else {
            return none;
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
        if (length >= offset + 10 && !parse_digits(data, offset + 8, 2, second)) {
            return none;
        }
        if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60) {
            return none;
        }
        const int64_t epoch = days_from_civil(year, static_cast<unsigned>(month), static_cast<unsigned>(day)) * 86400 +
                              static_cast<int64_t>(hour) * 3600L + static_cast<int64_t>(minute) * 60L +
                              static_cast<int64_t>(second);
        return system_clock::time_point(time_cast<system_clock::duration>(seconds(epoch)));
    }

    bool parse_signature_algorithm(const_byte_view der, signature_algorithm& algorithm) {
        der_reader reader(der);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
        asn1_element oid_element;
        if (!reader.next(oid_element) || oid_element.tag != asn1_tag::oid) {
            return false;
        }
        const const_byte_view value = oid_element.value;
        if (view_equals(value, OID_SHA256_RSA, sizeof(OID_SHA256_RSA))) {
            algorithm = signature_algorithm::rsa_pkcs1_sha256;
            return true;
        }
        if (view_equals(value, OID_SHA384_RSA, sizeof(OID_SHA384_RSA))) {
            algorithm = signature_algorithm::rsa_pkcs1_sha384;
            return true;
        }
        if (view_equals(value, OID_SHA512_RSA, sizeof(OID_SHA512_RSA))) {
            algorithm = signature_algorithm::rsa_pkcs1_sha512;
            return true;
        }
        if (view_equals(value, OID_ECDSA_SHA256, sizeof(OID_ECDSA_SHA256))) {
            algorithm = signature_algorithm::ecdsa_secp256r1_sha256;
            return true;
        }
        if (view_equals(value, OID_ECDSA_SHA384, sizeof(OID_ECDSA_SHA384))) {
            algorithm = signature_algorithm::ecdsa_secp384r1_sha384;
            return true;
        }
        if (view_equals(value, OID_ECDSA_SHA512, sizeof(OID_ECDSA_SHA512))) {
            algorithm = signature_algorithm::ecdsa_secp521r1_sha512;
            return true;
        }
        if (view_equals(value, OID_ED25519, sizeof(OID_ED25519))) {
            algorithm = signature_algorithm::ed25519;
            return true;
        }
        if (view_equals(value, OID_RSA_PSS, sizeof(OID_RSA_PSS))) {
            asn1_element parameters;
            auto chosen = signature_algorithm::rsa_pss_rsae_sha256;
            if (reader.next(parameters) && parameters.tag == asn1_tag::sequence && reader.enter(parameters)) {
                asn1_element hash_algorithm;
                if (reader.next(hash_algorithm) && hash_algorithm.tag_class == asn1_class::context &&
                    hash_algorithm.tag_number == 0 && reader.enter(hash_algorithm)) {
                    asn1_element hash_sequence;
                    asn1_element hash_oid;
                    if (reader.next(hash_sequence) && hash_sequence.tag == asn1_tag::sequence &&
                        reader.enter(hash_sequence) && reader.next(hash_oid) && hash_oid.tag == asn1_tag::oid) {
                        if (view_equals(hash_oid.value, OID_SHA384, sizeof(OID_SHA384))) {
                            chosen = signature_algorithm::rsa_pss_rsae_sha384;
                        } else if (view_equals(hash_oid.value, OID_SHA512, sizeof(OID_SHA512))) {
                            chosen = signature_algorithm::rsa_pss_rsae_sha512;
                        }
                    }
                    reader.leave();
                }
                reader.leave();
            }
            algorithm = chosen;
            return true;
        }
        return false;
    }

    string serial_to_hex(const asn1_element& serial) {
        static constexpr string_view digits = "0123456789ABCDEF";
        string result;
        size_t start = 0;
        while (start + 1 < serial.value.size() && serial.value[start] == 0) {
            ++start;
        }
        for (size_t i = start; i < serial.value.size(); ++i) {
            result.push_back(digits[serial.value[i] >> 4]);
            result.push_back(digits[serial.value[i] & 0x0F]);
        }
        return result;
    }
} // namespace


struct x509_cert::impl {
    byte_vector der;
    byte_vector tbs;
    byte_vector signature;
    signature_algorithm signature_algorithm_value{signature_algorithm::rsa_pkcs1_sha256};
    bool signature_algorithm_valid{false};
    uint32_t version{1};
    string serial;
    x509_name subject_name;
    x509_name issuer_name;
    system_clock::time_point not_before_time;
    system_clock::time_point not_after_time;
    public_key spki;
    byte_vector spki_der;
    vector<string> dns;
    vector<string> ips;
    bool is_ca{false};
    bool has_basic_constraints{false};
    bool has_key_usage{false};
    bool key_cert_sign{false};
};

bool x509_cert::parse_extension(const asn1_element& extension, x509_cert::impl* data) {
    der_reader reader(extension.raw);
    asn1_element top;
    if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
        return false;
    }
    asn1_element extension_oid;
    if (!reader.next(extension_oid) || extension_oid.tag != asn1_tag::oid) {
        return false;
    }
    asn1_element next;
    if (!reader.next(next)) {
        return false;
    }
    if (next.tag == asn1_tag::boolean) {
        if (!reader.next(next)) {
            return false;
        }
    }
    if (next.tag != asn1_tag::octet_string) {
        return false;
    }
    const const_byte_view value = next.value;
    if (view_equals(extension_oid.value, OID_BASIC_CONSTRAINTS, sizeof(OID_BASIC_CONSTRAINTS))) {
        data->has_basic_constraints = true;
        der_reader inner(value);
        asn1_element sequence;
        if (inner.next(sequence) && sequence.tag == asn1_tag::sequence && inner.enter(sequence)) {
            asn1_element flag;
            if (inner.next(flag) && flag.tag == asn1_tag::boolean && !flag.value.empty()) {
                data->is_ca = flag.value[0] != 0;
            }
        }
        return true;
    }
    if (view_equals(extension_oid.value, OID_KEY_USAGE, sizeof(OID_KEY_USAGE))) {
        data->has_key_usage = true;
        der_reader inner(value);
        asn1_element bits;
        if (inner.next(bits) && bits.tag == asn1_tag::bit_string && bits.value.size() >= 2) {
            data->key_cert_sign = (bits.value[1] & 0x04) != 0;
        }
        return true;
    }
    if (view_equals(extension_oid.value, OID_SAN, sizeof(OID_SAN))) {
        der_reader inner(value);
        asn1_element sequence;
        if (!inner.next(sequence) || sequence.tag != asn1_tag::sequence || !inner.enter(sequence)) {
            return false;
        }
        asn1_element name;
        while (inner.next(name)) {
            if (name.tag_class != asn1_class::context) {
                continue;
            }
            if (name.tag_number == 2) {
                string dns;
                for (size_t i = 0; i < name.value.size(); ++i) {
                    dns.push_back(static_cast<char>(name.value[i]));
                }
                data->dns.push_back(move(dns));
            } else if (name.tag_number == 7) {
                string address;
                if (name.value.size() == 4) {
                    for (size_t i = 0; i < 4; ++i) {
                        if (i != 0) {
                            address.push_back('.');
                        }
                        unsigned octet = name.value[i];
                        char digits_buffer[4];
                        size_t digit_count = 0;
                        do {
                            digits_buffer[digit_count++] = static_cast<char>('0' + octet % 10);
                            octet /= 10;
                        } while (octet != 0);
                        while (digit_count > 0) {
                            address.push_back(digits_buffer[--digit_count]);
                        }
                    }
                } else if (name.value.size() == 16) {
                    static constexpr string_view digits = "0123456789abcdef";
                    for (size_t i = 0; i < 16; i += 2) {
                        if (i != 0) {
                            address.push_back(':');
                        }
                        address.push_back(digits[name.value[i] >> 4]);
                        address.push_back(digits[name.value[i] & 0x0F]);
                        address.push_back(digits[name.value[i + 1] >> 4]);
                        address.push_back(digits[name.value[i + 1] & 0x0F]);
                    }
                }
                if (!address.empty()) {
                    data->ips.push_back(move(address));
                }
            }
        }
        return true;
    }
    return true;
}

void x509_cert::parse_extensions(const asn1_element& wrapper, x509_cert::impl* data) {
    der_reader reader(wrapper.raw);
    asn1_element context;
    if (!reader.next(context) || context.tag_class != asn1_class::context || context.tag_number != 3 ||
        !reader.enter(context)) {
        return;
    }
    asn1_element sequence;
    if (!reader.next(sequence) || sequence.tag != asn1_tag::sequence || !reader.enter(sequence)) {
        return;
    }
    asn1_element extension;
    while (reader.next(extension)) {
        if (extension.tag != asn1_tag::sequence) {
            continue;
        }
        parse_extension(extension, data);
    }
}

unique_ptr<x509_cert::impl> x509_cert::parse_certificate(const_byte_view der) {
    der_reader reader(der);
    asn1_element top;
    if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
        return {};
    }
    asn1_element tbs;
    asn1_element algorithm;
    asn1_element signature;
    if (!reader.next(tbs) || tbs.tag != asn1_tag::sequence || !reader.next(algorithm) ||
        algorithm.tag != asn1_tag::sequence || !reader.next(signature) || signature.tag != asn1_tag::bit_string) {
        return {};
    }
    if (signature.value.empty() || signature.value[0] != 0) {
        return {};
    }
    x509_cert::impl data;
    data.der.assign(der.begin(), der.end());
    data.tbs.assign(tbs.raw.begin(), tbs.raw.end());
    data.signature.assign(signature.value.begin() + 1, signature.value.end());
    data.signature_algorithm_valid = parse_signature_algorithm(algorithm.raw, data.signature_algorithm_value);

    der_reader tbs_reader(tbs.raw);
    asn1_element body;
    if (!tbs_reader.next(body) || body.tag != asn1_tag::sequence || !tbs_reader.enter(body)) {
        return {};
    }
    asn1_element element;
    if (tbs_reader.next(element) && element.tag_class == asn1_class::context && element.tag_number == 0) {
        if (tbs_reader.enter(element)) {
            asn1_element version_element{};
            if (tbs_reader.next(version_element) && version_element.tag == asn1_tag::integer &&
                !version_element.value.empty()) {
                data.version = static_cast<uint32_t>(version_element.value[version_element.value.size() - 1]) + 1;
            }
            tbs_reader.leave();
        }
        if (!tbs_reader.next(element)) {
            return {};
        }
    }
    if (element.tag != asn1_tag::integer) {
        return {};
    }
    data.serial = serial_to_hex(element);

    asn1_element tbs_signature;
    asn1_element issuer;
    asn1_element validity;
    asn1_element subject;
    asn1_element spki;
    if (!tbs_reader.next(tbs_signature) || tbs_signature.tag != asn1_tag::sequence || !tbs_reader.next(issuer) ||
        issuer.tag != asn1_tag::sequence || !parse_name(issuer.raw, data.issuer_name) || !tbs_reader.next(validity) ||
        validity.tag != asn1_tag::sequence || !tbs_reader.next(subject) || subject.tag != asn1_tag::sequence ||
        !parse_name(subject.raw, data.subject_name) || !tbs_reader.next(spki) || spki.tag != asn1_tag::sequence) {
        return {};
    }
    data.spki_der.assign(spki.raw.begin(), spki.raw.end());
    const optional<public_key> key = public_key::parse(spki.raw);
    if (key) {
        data.spki = *key;
    }

    der_reader validity_reader(validity.raw);
    asn1_element validity_sequence;
    asn1_element not_before;
    asn1_element not_after;
    if (!validity_reader.next(validity_sequence) || validity_sequence.tag != asn1_tag::sequence ||
        !validity_reader.enter(validity_sequence) || !validity_reader.next(not_before) ||
        !validity_reader.next(not_after)) {
        return {};
    }
    const optional<system_clock::time_point> before = parse_time(not_before);
    const optional<system_clock::time_point> after = parse_time(not_after);
    if (!before || !after) {
        return {};
    }
    data.not_before_time = *before;
    data.not_after_time = *after;

    asn1_element trailing;
    while (tbs_reader.next(trailing)) {
        if (trailing.tag_class == asn1_class::context && trailing.tag_number == 3) {
            parse_extensions(trailing, &data);
        }
    }
    return make_unique<impl>(move(data));
}

x509_name::x509_name() noexcept = default;

string x509_name::to_string() const { return text_; }

string x509_name::common_name() const { return common_name_; }

bool x509_name::equals(const x509_name& other) const noexcept {
    if (raw_.size() != other.raw_.size()) {
        return false;
    }
    for (size_t i = 0; i < raw_.size(); ++i) {
        if (raw_[i] != other.raw_[i]) {
            return false;
        }
    }
    return true;
}

bool x509_name::is_empty() const noexcept { return raw_.empty(); }

x509_cert::x509_cert() noexcept = default;

optional<x509_cert> x509_cert::parse(const_byte_view der) {
    unique_ptr<impl> data = parse_certificate(der);
    if (!data) {
        return none;
    }
    x509_cert certificate;
    certificate.impl_ = shared_ptr<const impl>(data.release());
    return certificate;
}

optional<x509_cert> x509_cert::parse_pem(const string_view pem) {
    const optional<pem_block> block = pem_decode(pem);
    if (!block) {
        return none;
    }
    return parse(const_byte_view(block->der.data(), block->der.size()));
}

bool x509_cert::is_valid() const noexcept { return impl_ != nullptr; }

byte_vector x509_cert::der() const { return impl_ ? impl_->der : byte_vector(); }

string x509_cert::pem() const {
    return impl_ ? pem_encode("CERTIFICATE", const_byte_view(impl_->der.data(), impl_->der.size())) : string();
}

const_byte_view x509_cert::raw() const noexcept {
    return impl_ ? const_byte_view(impl_->der.data(), impl_->der.size()) : const_byte_view();
}

uint32_t x509_cert::version() const { return impl_ ? impl_->version : 0; }

string x509_cert::serial_number() const { return impl_ ? impl_->serial : string(); }

x509_name x509_cert::subject() const { return impl_ ? impl_->subject_name : x509_name(); }

x509_name x509_cert::issuer() const { return impl_ ? impl_->issuer_name : x509_name(); }

system_clock::time_point x509_cert::not_before() const {
    return impl_ ? impl_->not_before_time : system_clock::time_point();
}

system_clock::time_point x509_cert::not_after() const {
    return impl_ ? impl_->not_after_time : system_clock::time_point();
}

public_key x509_cert::subject_public_key() const { return impl_ ? impl_->spki : public_key(); }

byte_vector x509_cert::subject_public_key_info() const { return impl_ ? impl_->spki_der : byte_vector(); }

vector<string> x509_cert::dns_names() const { return impl_ ? impl_->dns : vector<string>(); }

vector<string> x509_cert::ip_addresses() const { return impl_ ? impl_->ips : vector<string>(); }

bool x509_cert::is_ca() const { return impl_ ? impl_->is_ca : false; }

bool x509_cert::is_self_signed() const {
    return impl_ && impl_->subject_name.equals(impl_->issuer_name) && verify_signature(*this);
}

bool x509_cert::verify_signature(const x509_cert& issuer) const {
    if (!impl_ || !issuer.impl_ || !impl_->signature_algorithm_valid) {
        return false;
    }
    const public_key& key = issuer.impl_->spki;
    if (!key.is_valid()) {
        return false;
    }
    return key.verify(impl_->signature_algorithm_value, const_byte_view(impl_->tbs.data(), impl_->tbs.size()),
                      const_byte_view(impl_->signature.data(), impl_->signature.size()));
}

NEFORCE_END_NAMESPACE__
