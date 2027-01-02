#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include "crypto_internal.hpp"
NEFORCE_BEGIN_NAMESPACE__

struct x509_name_access {
    static void set(x509_name& target, const_byte_view raw, string text, string common_name,
                    vector<vector<string>> canonical_rdns) {
        target.raw_.assign(raw.begin(), raw.end());
        target.text_ = move(text);
        target.common_name_ = move(common_name);
        target.canonical_rdns_ = move(canonical_rdns);
    }
};

namespace {
    constexpr uint8_t GENERAL_NAME_OTHER_NAME = 0;
    constexpr uint8_t GENERAL_NAME_EMAIL = 1;
    constexpr uint8_t GENERAL_NAME_DNS = 2;
    constexpr uint8_t GENERAL_NAME_DIRECTORY = 4;
    constexpr uint8_t GENERAL_NAME_URI = 6;
    constexpr uint8_t GENERAL_NAME_IP = 7;

    struct general_subtree {
        uint8_t type{0};
        string text;
        byte_vector value;
    };

    bool parse_name(const_byte_view der, x509_name& name) {
        string text;
        string common_name;
        vector<vector<string>> canonical_rdns;
        if (!inner::format_distinguished_name(der, text, &common_name, &canonical_rdns)) {
            return false;
        }
        x509_name_access::set(name, der, move(text), move(common_name), move(canonical_rdns));
        return true;
    }

    bool is_printable_ia5(const_byte_view value, const bool allow_space) {
        if (value.empty()) {
            return false;
        }
        const charset allowed = allow_space ? charset::ascii_print() : charset::ascii_graph();
        for (const byte_t character: value) {
            if (!allowed.contains(static_cast<char>(character))) {
                return false;
            }
        }
        return true;
    }
    string format_ipv4(const_byte_view value) {
        string result;
        for (size_t i = 0; i < value.size(); ++i) {
            if (i != 0) {
                result.push_back('.');
            }
            unsigned octet = value[i];
            char digits_buffer[4];
            size_t digit_count = 0;
            do {
                digits_buffer[digit_count++] = static_cast<char>('0' + octet % 10);
                octet /= 10;
            } while (octet != 0);
            while (digit_count > 0) {
                result.push_back(digits_buffer[--digit_count]);
            }
        }
        return result;
    }

    string format_ipv6(const_byte_view value) {
        uint16_t groups[8] = {};
        for (size_t i = 0; i < 8; ++i) {
            groups[i] = static_cast<uint16_t>((static_cast<uint16_t>(value[i * 2]) << 8) | value[i * 2 + 1]);
        }
        size_t best_start = 8;
        size_t best_length = 0;
        for (size_t i = 0; i < 8;) {
            if (groups[i] != 0) {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < 8 && groups[j] == 0) {
                ++j;
            }
            if (j - i > best_length) {
                best_length = j - i;
                best_start = i;
            }
            i = j;
        }
        if (best_length < 2) {
            best_start = 8;
            best_length = 0;
        }
        string result;
        for (size_t i = 0; i < 8; ++i) {
            if (i == best_start) {
                result.append("::");
                i += best_length - 1;
                continue;
            }
            if (!result.empty() && result.back() != ':') {
                result.push_back(':');
            }
            char buffer[4];
            size_t count = 0;
            uint16_t group = groups[i];
            do {
                buffer[count++] = hex_char(static_cast<uint8_t>(group & 0x0F));
                group >>= 4;
            } while (group != 0);
            while (count > 0) {
                result.push_back(buffer[--count]);
            }
        }
        if (result.empty()) {
            result = "::";
        }
        return result;
    }

    bool looks_like_email(const string_view value) { return value.contains('@'); }

    bool is_valid_domain_name(const string_view value) {
        if (value.empty()) {
            return false;
        }
        string_view name = value;
        if (name.back() == '.') {
            name = name.substr(0, name.size() - 1);
        }
        if (name.empty()) {
            return false;
        }
        size_t label_start = 0;
        for (size_t i = 0; i <= name.size(); ++i) {
            if (i == name.size() || name[i] == '.') {
                if (i == label_start) {
                    return false;
                }
                label_start = i + 1;
            }
        }
        return true;
    }

    bool is_valid_domain_constraint(const string_view value) {
        if (value.empty()) {
            return false;
        }
        if (value[0] == '.') {
            return is_valid_domain_name(value.substr(1));
        }
        return is_valid_domain_name(value);
    }

    bool is_valid_email_address(const string_view value) {
        const size_t at = value.find('@');
        if (at == string_view::npos || at == 0 || at + 1 >= value.size()) {
            return false;
        }
        return is_valid_domain_name(value.substr(at + 1));
    }

    bool is_valid_email_constraint(const string_view value) {
        const size_t at = value.find('@');
        if (at == string_view::npos) {
            return is_valid_domain_constraint(value);
        }
        if (at == 0 || at + 1 >= value.size()) {
            return false;
        }
        return is_valid_domain_name(value.substr(at + 1));
    }

    bool collect_subject_email_addresses(const const_byte_view subject_der, vector<string>& emails) {
        der_reader reader(subject_der);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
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
                    !reader.next(attribute_value) || !reader.empty() || !reader.leave()) {
                    return false;
                }
                if (inner::oid_to_text(attribute_oid.value) == "1.2.840.113549.1.9.1") {
                    string decoded;
                    string canonical_value;
                    if (!inner::decode_name_value(attribute_value, decoded, canonical_value)) {
                        return false;
                    }
                    emails.push_back(move(decoded));
                }
            }
            if (!reader.leave()) {
                return false;
            }
        }
        return reader.leave() && reader.empty();
    }

    bool domain_constraint_matches(const string_view host_value, const string_view constraint_value) {
        if (!is_valid_domain_name(host_value) || !is_valid_domain_constraint(constraint_value)) {
            return false;
        }
        const string_view host = inner::trim_trailing_dot(host_value);
        const string_view constraint = inner::trim_trailing_dot(constraint_value);
        if (host.empty() || constraint.empty()) {
            return false;
        }
        if (constraint[0] == '.') {
            if (host.size() <= constraint.size()) {
                return false;
            }
            const string_view tail = host.substr(host.size() - constraint.size());
            return tail.compare_ignore_case(constraint) == 0;
        }
        return host.compare_ignore_case(constraint) == 0;
    }

    bool dns_constraint_matches(const string_view host_value, const string_view constraint_value) {
        if (!is_valid_domain_name(host_value) || !is_valid_domain_constraint(constraint_value)) {
            return false;
        }
        const string_view host = inner::trim_trailing_dot(host_value);
        const string_view constraint = inner::trim_trailing_dot(constraint_value);
        if (host.empty() || constraint.empty()) {
            return false;
        }
        if (constraint[0] == '.') {
            if (host.size() <= constraint.size()) {
                return false;
            }
            const string_view tail = host.substr(host.size() - constraint.size());
            return tail.compare_ignore_case(constraint) == 0;
        }
        if (host.compare_ignore_case(constraint) == 0) {
            return true;
        }
        if (host.size() <= constraint.size()) {
            return false;
        }
        return host[host.size() - constraint.size() - 1] == '.' &&
               host.substr(host.size() - constraint.size()).compare_ignore_case(constraint) == 0;
    }

    string_view host_of_email(const string_view address) {
        const size_t at = address.find('@');
        if (at == string_view::npos || at + 1 >= address.size()) {
            return {};
        }
        return address.substr(at + 1);
    }

    bool email_constraint_matches(const string_view address, const string_view constraint) {
        if (!is_valid_email_address(address) || !is_valid_email_constraint(constraint)) {
            return false;
        }
        if (constraint.contains('@')) {
            const size_t address_at = address.find('@');
            const size_t constraint_at = constraint.find('@');
            if (address_at == string_view::npos || constraint_at == string_view::npos) {
                return false;
            }
            // The local part is case-sensitive; the domain part is case-insensitive.
            if (address.substr(0, address_at) != constraint.substr(0, constraint_at)) {
                return false;
            }
            return inner::trim_trailing_dot(address.substr(address_at + 1))
                           .compare_ignore_case(inner::trim_trailing_dot(constraint.substr(constraint_at + 1))) == 0;
        }
        return domain_constraint_matches(host_of_email(address), constraint);
    }

    // RFC 8398 §6: for SmtpUTF8Mailbox the local part is compared verbatim and the domain part is
    // compared in its A-label form. This library does not implement IDNA, so any comparison that
    // would require A-label/U-label mapping is reported as unknown and the caller fails closed.
    enum class email_match_result : uint8_t {
        match,
        mismatch,
        unknown
    };

    bool is_ascii_text(const string_view value) {
        for (const char c: value) {
            if (static_cast<unsigned char>(c) >= 0x80U) {
                return false;
            }
        }
        return true;
    }

    email_match_result eai_domain_constraint_matches(const string_view domain_value,
                                                     const string_view constraint_value) {
        if (!is_valid_domain_name(domain_value) || !is_valid_domain_constraint(constraint_value)) {
            return email_match_result::unknown;
        }
        const string_view domain = inner::trim_trailing_dot(domain_value);
        const string_view constraint = inner::trim_trailing_dot(constraint_value);
        if (domain.empty() || constraint.empty()) {
            return email_match_result::unknown;
        }
        if (!is_ascii_text(domain) || !is_ascii_text(constraint)) {
            // Without IDNA only byte-identical names (after ASCII case folding) are decidable.
            if (domain.compare_ignore_case(constraint) == 0) {
                return email_match_result::match;
            }
            if (constraint[0] == '.' && domain.size() > constraint.size() &&
                domain.substr(domain.size() - constraint.size()).compare_ignore_case(constraint) == 0) {
                return email_match_result::match;
            }
            return email_match_result::unknown;
        }
        if (constraint[0] == '.') {
            if (domain.size() <= constraint.size()) {
                return email_match_result::mismatch;
            }
            const string_view tail = domain.substr(domain.size() - constraint.size());
            return tail.compare_ignore_case(constraint) == 0 ? email_match_result::match : email_match_result::mismatch;
        }
        return domain.compare_ignore_case(constraint) == 0 ? email_match_result::match : email_match_result::mismatch;
    }

    email_match_result eai_email_constraint_matches(const string_view address, const string_view constraint) {
        const size_t address_at = address.find('@');
        if (address_at == string_view::npos || address_at == 0 || address_at + 1 >= address.size()) {
            return email_match_result::unknown;
        }
        const size_t constraint_at = constraint.find('@');
        if (constraint_at != string_view::npos) {
            if (constraint_at == 0 || constraint_at + 1 >= constraint.size()) {
                return email_match_result::unknown;
            }
            if (address.substr(0, address_at) != constraint.substr(0, constraint_at)) {
                return email_match_result::mismatch;
            }
            return eai_domain_constraint_matches(address.substr(address_at + 1), constraint.substr(constraint_at + 1));
        }
        return eai_domain_constraint_matches(address.substr(address_at + 1), constraint);
    }

    string_view host_of_uri(const string_view uri) {
        size_t start = 0;
        const size_t scheme = uri.find("://");
        if (scheme != string_view::npos) {
            start = scheme + 3;
        }
        string_view rest = uri.substr(start);
        const size_t slash = rest.find_first_of("/?#");
        if (slash != string_view::npos) {
            rest = rest.substr(0, slash);
        }
        const size_t at = rest.rfind('@');
        if (at != string_view::npos) {
            rest = rest.substr(at + 1);
        }
        if (!rest.empty() && rest[0] == '[') {
            const size_t close = rest.find(']');
            if (close != string_view::npos) {
                return rest.substr(1, close - 1);
            }
        }
        const size_t colon = rest.find(':');
        if (colon != string_view::npos) {
            rest = rest.substr(0, colon);
        }
        return rest;
    }

    bool uri_constraint_matches(const string_view uri, const string_view constraint) {
        return domain_constraint_matches(host_of_uri(uri), constraint);
    }

    bool ip_constraint_matches(const_byte_view address, const_byte_view constraint) {
        const size_t length = address.size();
        if ((length != 4 && length != 16) || constraint.size() != length * 2) {
            return false;
        }
        for (size_t i = 0; i < length; ++i) {
            const byte_t mask = constraint[length + i];
            if ((address[i] & mask) != (constraint[i] & mask)) {
                return false;
            }
        }
        return true;
    }

    // RFC 5280 §4.2.1.10: a directoryName constraint matches when the subject distinguished name
    // begins with the constraint name, compared RDN by RDN using RFC 5280 §7.1 name matching.
    bool name_der_prefix_matches(const_byte_view subject_der, const_byte_view constraint_der) {
        return inner::distinguished_name_prefix_matches(subject_der, constraint_der);
    }

    // Strictly decodes an otherName entry. Only the SmtpUTF8Mailbox form is semantically used;
    // every other form is structurally validated and then ignored,
    // so a malformed otherName can never reach name-constraint matching as an unchecked union member.
    bool parse_other_name(const asn1_element& other_name, string& mailbox) {
        der_reader reader(other_name.raw);
        asn1_element wrapper;
        if (!reader.next(wrapper) || wrapper.tag_class != asn1_class::context || wrapper.tag_number != 0 ||
            !wrapper.constructed || !reader.enter(wrapper)) {
            return false;
        }
        // GeneralName.otherName is [0] IMPLICIT OtherName, so the tag replaces the SEQUENCE tag and
        // its content is { type-id OID, value [0] EXPLICIT ANY } without an inner SEQUENCE.
        asn1_element type_id;
        asn1_element value;
        if (!reader.next(type_id) || type_id.tag != asn1_tag::oid || !reader.next(value) ||
            value.tag_class != asn1_class::context || value.tag_number != 0 || !value.constructed || !reader.empty() ||
            !reader.leave() || !reader.empty()) {
            return false;
        }
        if (!inner::view_equals(type_id.value, inner::OID_SMTP_UTF8_MAILBOX, sizeof(inner::OID_SMTP_UTF8_MAILBOX))) {
            return true;
        }
        der_reader value_reader(value.raw);
        asn1_element value_context;
        asn1_element text;
        if (!value_reader.next(value_context) || value_context.tag_class != asn1_class::context ||
            !value_context.constructed || !value_reader.enter(value_context) || !value_reader.next(text) ||
            text.tag != asn1_tag::utf8_string || text.value.empty() || !value_reader.empty() || !value_reader.leave() ||
            !value_reader.empty()) {
            return false;
        }
        string decoded(reinterpret_cast<const char*>(text.value.data()), text.value.size());
        const size_t address_at = decoded.find('@');
        if (address_at == string_view::npos || address_at == 0 || address_at + 1 >= decoded.size()) {
            return false;
        }
        for (const char c: decoded) {
            const auto code = static_cast<unsigned char>(c);
            if (code < 0x20U || code == 0x7FU) {
                return false;
            }
        }
        if (!is_valid_email_address(decoded.view())) {
            return false;
        }
        mailbox = move(decoded);
        return true;
    }

    bool parse_general_name(const asn1_element& name, vector<string>& dns, vector<string>& ips, vector<string>& emails,
                            vector<string>& uris, vector<byte_vector>& raw_ips, vector<string>& eai_emails,
                            vector<byte_vector>& directory_names) {
        if (name.tag_class != asn1_class::context) {
            return true;
        }
        if (name.constructed) {
            if (name.tag_number == GENERAL_NAME_DIRECTORY) {
                x509_name directory_name;
                if (!parse_name(name.value, directory_name)) {
                    return false;
                }
                directory_names.emplace_back(name.value.begin(), name.value.end());
                return true;
            }
            if (name.tag_number != GENERAL_NAME_OTHER_NAME) {
                return true;
            }
            string mailbox;
            if (!parse_other_name(name, mailbox)) {
                return false;
            }
            if (!mailbox.empty()) {
                eai_emails.push_back(move(mailbox));
            }
            return true;
        }
        switch (name.tag_number) {
            case GENERAL_NAME_EMAIL: {
                if (!is_printable_ia5(name.value, false)) {
                    return false;
                }
                string text(reinterpret_cast<const char*>(name.value.data()), name.value.size());
                if (!is_valid_email_address(text.view())) {
                    return false;
                }
                emails.push_back(move(text));
                return true;
            }
            case GENERAL_NAME_DNS: {
                if (!is_printable_ia5(name.value, false)) {
                    return false;
                }
                string text(reinterpret_cast<const char*>(name.value.data()), name.value.size());
                if (!is_valid_domain_name(text.view())) {
                    return false;
                }
                dns.push_back(move(text));
                return true;
            }
            case GENERAL_NAME_URI: {
                if (!is_printable_ia5(name.value, false)) {
                    return false;
                }
                uris.push_back(string(reinterpret_cast<const char*>(name.value.data()), name.value.size()));
                return true;
            }
            case GENERAL_NAME_IP: {
                if (name.value.size() != 4 && name.value.size() != 16) {
                    return false;
                }
                byte_vector raw;
                for (size_t i = 0; i < name.value.size(); ++i) {
                    raw.push_back(name.value[i]);
                }
                const string text = name.value.size() == 4 ? format_ipv4(name.value) : format_ipv6(name.value);
                raw_ips.push_back(move(raw));
                ips.push_back(text);
                return true;
            }
            default:
                return true;
        }
    }

    bool parse_subject_alt_name(const_byte_view value, vector<string>& dns, vector<string>& ips, vector<string>& emails,
                                vector<string>& uris, vector<byte_vector>& raw_ips, vector<string>& eai_emails,
                                vector<byte_vector>& directory_names) {
        der_reader reader(value);
        asn1_element sequence;
        if (!reader.next(sequence) || sequence.tag != asn1_tag::sequence || !reader.enter(sequence)) {
            return false;
        }
        asn1_element name;
        while (reader.next(name)) {
            if (!parse_general_name(name, dns, ips, emails, uris, raw_ips, eai_emails, directory_names)) {
                return false;
            }
        }
        return true;
    }

    bool parse_subtrees(const asn1_element& wrapper, vector<general_subtree>& out, bool& unsupported) {
        der_reader reader(wrapper.raw);
        asn1_element context;
        if (!reader.next(context) || context.tag_class != asn1_class::context || !reader.enter(context)) {
            return false;
        }
        asn1_element subtree;
        while (reader.next(subtree)) {
            if (subtree.tag != asn1_tag::sequence || !reader.enter(subtree)) {
                return false;
            }
            asn1_element base;
            if (!reader.next(base) || base.tag_class != asn1_class::context) {
                return false;
            }
            general_subtree entry;
            entry.type = base.tag_number;
            switch (base.tag_number) {
                case GENERAL_NAME_EMAIL:
                case GENERAL_NAME_DNS:
                case GENERAL_NAME_URI: {
                    if (base.constructed || !is_printable_ia5(base.value, false)) {
                        return false;
                    }
                    entry.text = string(reinterpret_cast<const char*>(base.value.data()), base.value.size());
                    if (base.tag_number == GENERAL_NAME_EMAIL && !is_valid_email_constraint(entry.text.view())) {
                        return false;
                    }
                    if (base.tag_number == GENERAL_NAME_DNS && !is_valid_domain_constraint(entry.text.view())) {
                        return false;
                    }
                    break;
                }
                case GENERAL_NAME_IP:
                    if (base.constructed || (base.value.size() != 8 && base.value.size() != 32)) {
                        return false;
                    }
                    entry.value.assign(base.value.begin(), base.value.end());
                    break;
                case GENERAL_NAME_DIRECTORY: {
                    if (!base.constructed) {
                        return false;
                    }
                    x509_name directory_name;
                    if (!parse_name(base.value, directory_name)) {
                        return false;
                    }
                    entry.value.assign(base.value.begin(), base.value.end());
                    break;
                }
                default:
                    unsupported = true;
                    break;
            }
            out.push_back(move(entry));
            if (!reader.empty()) {
                asn1_element distance;
                if (!reader.next(distance)) {
                    return false;
                }
                if (distance.tag_class != asn1_class::context || distance.constructed || distance.tag_number > 1 ||
                    distance.value.size() > 4) {
                    return false;
                }
                if (distance.tag_number == 0) {
                    uint32_t minimum = 0;
                    if (!inner::read_small_integer(distance.value, minimum)) {
                        return false;
                    }
                    if (minimum != 0) {
                        unsupported = true;
                    }
                } else {
                    unsupported = true;
                }
            }
            if (!reader.empty() || !reader.leave()) {
                return false;
            }
        }
        return reader.leave();
    }

    bool parse_name_constraints(const_byte_view value, bool critical, vector<general_subtree>& permitted,
                                vector<general_subtree>& excluded, bool& unsupported) {
        if (!critical) {
            return false;
        }
        der_reader reader(value);
        asn1_element sequence;
        if (!reader.next(sequence) || sequence.tag != asn1_tag::sequence || !reader.enter(sequence)) {
            return false;
        }
        asn1_element wrapper;
        while (reader.next(wrapper)) {
            if (wrapper.tag_class != asn1_class::context || !wrapper.constructed ||
                (wrapper.tag_number != 0 && wrapper.tag_number != 1)) {
                return false;
            }
            bool ok = false;
            if (wrapper.tag_number == 0) {
                ok = parse_subtrees(wrapper, permitted, unsupported);
            } else {
                ok = parse_subtrees(wrapper, excluded, unsupported);
            }
            if (!ok) {
                return false;
            }
        }
        return true;
    }

    bool parse_extended_key_usage(const_byte_view value, bool& has_eku, bool& server_auth, bool& client_auth,
                                  bool& any_eku) {
        der_reader reader(value);
        asn1_element sequence;
        if (!reader.next(sequence) || sequence.tag != asn1_tag::sequence || !reader.enter(sequence)) {
            return false;
        }
        bool any_purpose = false;
        size_t count = 0;
        asn1_element purpose;
        while (reader.next(purpose)) {
            if (purpose.tag != asn1_tag::oid) {
                return false;
            }
            ++count;
            if (inner::view_equals(purpose.value, inner::OID_SERVER_AUTH, sizeof(inner::OID_SERVER_AUTH))) {
                server_auth = true;
            } else if (inner::view_equals(purpose.value, inner::OID_CLIENT_AUTH, sizeof(inner::OID_CLIENT_AUTH))) {
                client_auth = true;
            } else if (inner::view_equals(purpose.value, inner::OID_ANY_EKU, sizeof(inner::OID_ANY_EKU))) {
                any_purpose = true;
            }
        }
        if (count == 0) {
            return false;
        }
        has_eku = true;
        any_eku = any_purpose;
        return true;
    }
} // namespace


struct x509_cert::impl {
    byte_vector der;
    byte_vector tbs;
    byte_vector signature;
    inner::signature_parameters signature_info;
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
    vector<string> emails;
    vector<string> eai_emails;
    vector<string> uris;
    vector<byte_vector> raw_ips;
    vector<string> subject_emails;
    vector<byte_vector> san_directory_names;
    bool is_ca{false};
    bool has_basic_constraints{false};
    bool has_key_usage{false};
    bool key_cert_sign{false};
    bool crl_sign{false};
    bool has_san{false};
    bool has_path_len{false};
    uint32_t path_len{0};
    bool has_unknown_critical{false};
    bool has_crl_distribution_points{false};
    bool crl_dp_missing_name{false};
    bool crl_dp_duplicate{false};
    bool crl_dp_unsupported{false};
    vector<distribution_point_name> crl_dp_names;
    vector<byte_vector> crl_issuer_directory_names;
    bool has_eku{false};
    bool eku_server_auth{false};
    bool eku_client_auth{false};
    bool eku_any{false};
    bool has_name_constraints{false};
    bool unsupported_name_constraints{false};
    vector<general_subtree> permitted_subtrees;
    vector<general_subtree> excluded_subtrees;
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
    bool critical = false;
    if (next.tag == asn1_tag::boolean) {
        if (next.value.size() != 1) {
            return false;
        }
        critical = next.value[0] != 0;
        if (!reader.next(next)) {
            return false;
        }
    }
    if (next.tag != asn1_tag::octet_string) {
        return false;
    }
    if (!reader.empty()) {
        return false;
    }
    const const_byte_view value = next.value;
    if (inner::view_equals(extension_oid.value, inner::OID_BASIC_CONSTRAINTS, sizeof(inner::OID_BASIC_CONSTRAINTS))) {
        data->has_basic_constraints = true;
        der_reader inner(value);
        asn1_element sequence;
        if (!inner.next(sequence) || sequence.tag != asn1_tag::sequence || !inner.enter(sequence)) {
            return false;
        }
        asn1_element field;
        if (inner.next(field)) {
            if (field.tag == asn1_tag::boolean) {
                if (field.value.size() != 1) {
                    return false;
                }
                data->is_ca = field.value[0] != 0;
                if (inner.next(field)) {
                    if (field.tag != asn1_tag::integer) {
                        return false;
                    }
                    if (!inner::read_small_integer(field.value, data->path_len)) {
                        return false;
                    }
                    data->has_path_len = true;
                }
            } else if (field.tag == asn1_tag::integer) {
                data->is_ca = true;
                if (!inner::read_small_integer(field.value, data->path_len)) {
                    return false;
                }
                data->has_path_len = true;
            } else {
                return false;
            }
        }
        return inner.empty();
    }
    if (inner::view_equals(extension_oid.value, inner::OID_KEY_USAGE, sizeof(inner::OID_KEY_USAGE))) {
        data->has_key_usage = true;
        der_reader inner(value);
        asn1_element bits;
        if (!inner.next(bits) || bits.tag != asn1_tag::bit_string || bits.value.size() < 2 || !inner.empty()) {
            return false;
        }
        data->key_cert_sign = (bits.value[1] & 0x04) != 0;
        data->crl_sign = (bits.value[1] & 0x02) != 0;
        return true;
    }
    if (inner::view_equals(extension_oid.value, inner::OID_SAN, sizeof(inner::OID_SAN))) {
        data->has_san = true;
        return parse_subject_alt_name(value, data->dns, data->ips, data->emails, data->uris, data->raw_ips,
                                      data->eai_emails, data->san_directory_names);
    }
    if (inner::view_equals(extension_oid.value, inner::OID_NAME_CONSTRAINTS, sizeof(inner::OID_NAME_CONSTRAINTS))) {
        data->has_name_constraints = true;
        return parse_name_constraints(value, critical, data->permitted_subtrees, data->excluded_subtrees,
                                      data->unsupported_name_constraints);
    }
    if (inner::view_equals(extension_oid.value, inner::OID_EKU, sizeof(inner::OID_EKU))) {
        return parse_extended_key_usage(value, data->has_eku, data->eku_server_auth, data->eku_client_auth,
                                        data->eku_any);
    }
    if (inner::view_equals(extension_oid.value, inner::OID_CRL_DISTRIBUTION_POINTS,
                           sizeof(inner::OID_CRL_DISTRIBUTION_POINTS))) {
        if (data->has_crl_distribution_points) {
            data->crl_dp_duplicate = true;
            return true;
        }
        data->has_crl_distribution_points = true;
        return inner::parse_crl_distribution_points(value, data->crl_dp_names, data->crl_dp_missing_name,
                                                    data->crl_dp_duplicate, data->crl_dp_unsupported,
                                                    &data->crl_issuer_directory_names);
    }
    if (critical) {
        data->has_unknown_critical = true;
    }
    return true;
}

bool x509_cert::parse_extensions(const asn1_element& wrapper, x509_cert::impl* data) {
    der_reader reader(wrapper.raw);
    asn1_element context;
    if (!reader.next(context) || context.tag_class != asn1_class::context || context.tag_number != 3 ||
        !context.constructed || !reader.enter(context)) {
        return false;
    }
    asn1_element sequence;
    if (!reader.next(sequence) || sequence.tag != asn1_tag::sequence || !reader.enter(sequence)) {
        return false;
    }
    asn1_element extension;
    while (reader.next(extension)) {
        if (extension.tag != asn1_tag::sequence) {
            return false;
        }
        if (!parse_extension(extension, data)) {
            return false;
        }
    }
    return reader.leave() && reader.empty();
}

unique_ptr<x509_cert::impl> x509_cert::parse_certificate(const_byte_view der) {
    der_reader reader(der);
    asn1_element top;
    if (!reader.next(top) || top.tag != asn1_tag::sequence) {
        return {};
    }
    if (!reader.empty()) {
        return {};
    }
    if (!reader.enter(top)) {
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
    if (!reader.empty()) {
        return {};
    }
    x509_cert::impl data;
    data.der.assign(der.begin(), der.end());
    data.tbs.assign(tbs.raw.begin(), tbs.raw.end());
    data.signature.assign(signature.value.begin() + 1, signature.value.end());
    inner::signature_parameters parsed_signature;
    if (inner::parse_signature_algorithm(algorithm.raw, parsed_signature)) {
        data.signature_info = parsed_signature;
    }

    der_reader tbs_reader(tbs.raw);
    asn1_element body;
    if (!tbs_reader.next(body) || body.tag != asn1_tag::sequence || !tbs_reader.enter(body)) {
        return {};
    }
    asn1_element element;
    if (!tbs_reader.next(element)) {
        return {};
    }
    if (element.tag_class == asn1_class::context && element.tag_number == 0) {
        if (!element.constructed || !tbs_reader.enter(element)) {
            return {};
        }
        asn1_element version_element;
        if (!tbs_reader.next(version_element) || version_element.tag != asn1_tag::integer ||
            version_element.value.size() != 1 || version_element.value[0] > 2 || !tbs_reader.empty()) {
            return {};
        }
        data.version = static_cast<uint32_t>(version_element.value[0]) + 1;
        if (!tbs_reader.leave()) {
            return {};
        }
        if (!tbs_reader.next(element)) {
            return {};
        }
    }
    if (element.tag != asn1_tag::integer || element.value.empty()) {
        return {};
    }
    if ((element.value[0] & 0x80U) != 0) {
        return {};
    }

    // RFC 5280 recommends a positive serial number,
    // but real trust anchors such as Starfield Root G2 use zero.
    // Parsing accepts zero so those anchors can be represented;
    // certificate path validation allows zero serials only for explicit trust anchors.
    data.serial = inner::serial_to_hex(element.value);

    asn1_element tbs_signature;
    asn1_element issuer;
    asn1_element validity;
    asn1_element subject;
    asn1_element spki;
    if (!tbs_reader.next(tbs_signature) || tbs_signature.tag != asn1_tag::sequence ||
        !inner::bytes_equal(tbs_signature.raw, algorithm.raw) || !tbs_reader.next(issuer) ||
        issuer.tag != asn1_tag::sequence || !parse_name(issuer.raw, data.issuer_name) || !tbs_reader.next(validity) ||
        validity.tag != asn1_tag::sequence || !tbs_reader.next(subject) || subject.tag != asn1_tag::sequence ||
        !parse_name(subject.raw, data.subject_name) || !tbs_reader.next(spki) || spki.tag != asn1_tag::sequence) {
        return {};
    }
    if (!collect_subject_email_addresses(subject.raw, data.subject_emails)) {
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
        !validity_reader.next(not_after) || !validity_reader.empty()) {
        return {};
    }
    const optional<system_clock::time_point> before = inner::parse_time(not_before);
    const optional<system_clock::time_point> after = inner::parse_time(not_after);
    if (!before || !after || *after < *before) {
        return {};
    }
    data.not_before_time = *before;
    data.not_after_time = *after;

    // RFC 5280 4.1.2.8: optional issuerUniqueID [1], subjectUniqueID [2], then extensions [3].
    bool issuer_unique_id_seen = false;
    bool subject_unique_id_seen = false;
    bool extensions_seen = false;
    asn1_element trailing;
    while (tbs_reader.next(trailing)) {
        if (trailing.tag_class != asn1_class::context) {
            return {};
        }
        if (trailing.tag_number == 1) {
            if (!issuer_unique_id_seen && !subject_unique_id_seen && !extensions_seen && !trailing.constructed &&
                !trailing.value.empty() && trailing.value[0] <= 7) {
                issuer_unique_id_seen = true;
                continue;
            }
            return {};
        }
        if (trailing.tag_number == 2) {
            if (!subject_unique_id_seen && !extensions_seen && !trailing.constructed && !trailing.value.empty() &&
                trailing.value[0] <= 7) {
                subject_unique_id_seen = true;
                continue;
            }
            return {};
        }
        if (trailing.tag_number != 3 || extensions_seen) {
            return {};
        }
        extensions_seen = true;
        if (!parse_extensions(trailing, &data)) {
            return {};
        }
    }
    return make_unique<impl>(move(data));
}

bool x509_cert_access::has_crl_distribution_points(const x509_cert& certificate) noexcept {
    return certificate.impl_ && certificate.impl_->has_crl_distribution_points;
}

bool x509_cert_access::key_usage_crl_sign(const x509_cert& certificate) noexcept {
    return certificate.impl_ && certificate.impl_->crl_sign;
}

const_byte_view x509_cert_access::issuer_der(const x509_cert& certificate) noexcept {
    return certificate.impl_ ? certificate.impl_->issuer_name.raw_.view() : const_byte_view();
}

const vector<byte_vector>& x509_cert_access::crl_issuer_directory_names(const x509_cert& certificate) {
    static const vector<byte_vector> empty;
    return certificate.impl_ ? certificate.impl_->crl_issuer_directory_names : empty;
}

bool x509_cert_access::crl_distribution_points_missing(const x509_cert& certificate) noexcept {
    return !certificate.impl_ || !certificate.impl_->has_crl_distribution_points ||
           certificate.impl_->crl_dp_missing_name;
}

bool x509_cert_access::crl_distribution_points_duplicate(const x509_cert& certificate) noexcept {
    return certificate.impl_ && certificate.impl_->crl_dp_duplicate;
}

bool x509_cert_access::crl_distribution_points_unsupported(const x509_cert& certificate) noexcept {
    return certificate.impl_ && certificate.impl_->crl_dp_unsupported;
}

const vector<distribution_point_name>& x509_cert_access::crl_distribution_points(const x509_cert& certificate) {
    static const vector<distribution_point_name> empty;
    return certificate.impl_ ? certificate.impl_->crl_dp_names : empty;
}

x509_name::x509_name() noexcept = default;

string x509_name::to_string() const { return text_; }

string x509_name::common_name() const { return common_name_; }

bool x509_name::equals(const x509_name& other) const noexcept {
    return inner::canonical_rdns_equal(canonical_rdns_, other.canonical_rdns_);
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
    if (!block || block->label != "CERTIFICATE") {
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

optional<signature_algorithm> x509_cert::certificate_signature_algorithm() const {
    if (!impl_ || !impl_->signature_info.valid) {
        return none;
    }
    return impl_->signature_info.algorithm;
}

bool x509_cert::has_subject_alt_name() const { return impl_ && impl_->has_san; }

bool x509_cert::has_key_usage() const { return impl_ && impl_->has_key_usage; }

bool x509_cert::key_cert_sign() const { return impl_ && impl_->key_cert_sign; }

bool x509_cert::has_path_len_constraint() const { return impl_ && impl_->has_path_len; }

uint32_t x509_cert::path_len_constraint() const { return impl_ ? impl_->path_len : 0; }

bool x509_cert::has_unknown_critical_extension() const { return impl_ && impl_->has_unknown_critical; }

vector<string> x509_cert::dns_names() const { return impl_ ? impl_->dns : vector<string>(); }

vector<string> x509_cert::ip_addresses() const { return impl_ ? impl_->ips : vector<string>(); }

vector<string> x509_cert::email_addresses() const { return impl_ ? impl_->emails : vector<string>(); }

vector<string> x509_cert::uri_names() const { return impl_ ? impl_->uris : vector<string>(); }

bool x509_cert::has_extended_key_usage() const { return impl_ && impl_->has_eku; }

bool x509_cert::permits_purpose(const x509_purpose purpose) const {
    if (!impl_ || purpose == x509_purpose::any) {
        return true;
    }
    if (!impl_->has_eku) {
        return true;
    }
    if (impl_->eku_any) {
        return true;
    }
    if (purpose == x509_purpose::server_auth) {
        return impl_->eku_server_auth;
    }
    if (purpose == x509_purpose::client_auth) {
        return impl_->eku_client_auth;
    }
    return false;
}

bool x509_cert::has_name_constraints() const { return impl_ && impl_->has_name_constraints; }

bool x509_cert::permits_certificate(const x509_cert& subordinate) const {
    if (!impl_ || !subordinate.impl_) {
        return false;
    }
    const impl& constraints = *impl_;
    const impl& leaf = *subordinate.impl_;
    if (constraints.unsupported_name_constraints) {
        return false;
    }
    for (const string& name: leaf.dns) {
        if (!is_valid_domain_name(name.view())) {
            return false;
        }
    }
    for (const string& name: leaf.emails) {
        if (!is_valid_email_address(name.view())) {
            return false;
        }
    }
    for (const string& name: leaf.eai_emails) {
        if (!is_valid_email_address(name.view())) {
            return false;
        }
    }
    auto matches = [](const general_subtree& entry, const string_view name) -> bool {
        switch (entry.type) {
            case GENERAL_NAME_DNS:
                return dns_constraint_matches(name, entry.text.view());
            case GENERAL_NAME_EMAIL:
                return email_constraint_matches(name, entry.text.view());
            case GENERAL_NAME_URI:
                return uri_constraint_matches(name, entry.text.view());
            default:
                return false;
        }
    };
    auto permitted_matches = [&](const uint8_t type, const string_view name) -> bool {
        bool has_permitted = false;
        for (const general_subtree& entry: constraints.excluded_subtrees) {
            if (entry.type == type && matches(entry, name)) {
                return false;
            }
        }
        for (const general_subtree& entry: constraints.permitted_subtrees) {
            if (entry.type != type) {
                continue;
            }
            has_permitted = true;
            if (matches(entry, name)) {
                return true;
            }
        }
        return !has_permitted;
    };
    for (const string& name: leaf.dns) {
        if (!permitted_matches(GENERAL_NAME_DNS, name.view())) {
            return false;
        }
    }
    for (const string& name: leaf.emails) {
        if (!permitted_matches(GENERAL_NAME_EMAIL, name.view())) {
            return false;
        }
    }
    for (const string& name: leaf.subject_emails) {
        if (!is_valid_email_address(name.view()) || !permitted_matches(GENERAL_NAME_EMAIL, name.view())) {
            return false;
        }
    }
    for (const string& name: leaf.eai_emails) {
        for (const general_subtree& entry: constraints.excluded_subtrees) {
            if (entry.type != GENERAL_NAME_EMAIL) {
                continue;
            }
            // An unknown verdict cannot prove that the mailbox is outside the excluded subtree,
            // therefore it is treated as a violation (fail closed).
            if (eai_email_constraint_matches(name.view(), entry.text.view()) != email_match_result::mismatch) {
                return false;
            }
        }
        bool has_permitted = false;
        bool permitted = false;
        for (const general_subtree& entry: constraints.permitted_subtrees) {
            if (entry.type != GENERAL_NAME_EMAIL) {
                continue;
            }
            has_permitted = true;
            if (eai_email_constraint_matches(name.view(), entry.text.view()) == email_match_result::match) {
                permitted = true;
            }
        }
        if (has_permitted && !permitted) {
            return false;
        }
    }
    for (const string& name: leaf.uris) {
        if (!permitted_matches(GENERAL_NAME_URI, name.view())) {
            return false;
        }
    }
    const string common_name = leaf.subject_name.common_name();
    if (!leaf.has_san && !leaf.is_ca && !common_name.empty()) {
        uint8_t type = GENERAL_NAME_DNS;
        if (looks_like_email(common_name.view())) {
            type = GENERAL_NAME_EMAIL;
        } else if (common_name.view().find("://") != string_view::npos) {
            type = GENERAL_NAME_URI;
        }
        if (type == GENERAL_NAME_DNS && !is_valid_domain_name(common_name.view())) {
            return false;
        }
        if (type == GENERAL_NAME_EMAIL && !is_valid_email_address(common_name.view())) {
            return false;
        }
        if (!permitted_matches(type, common_name.view())) {
            return false;
        }
    }
    auto directory_name_permitted = [&](const const_byte_view name_der) -> bool {
        for (const general_subtree& entry: constraints.excluded_subtrees) {
            if (entry.type == GENERAL_NAME_DIRECTORY && name_der_prefix_matches(name_der, entry.value.view())) {
                return false;
            }
        }
        bool has_permitted_directory = false;
        bool matched_directory = false;
        for (const general_subtree& entry: constraints.permitted_subtrees) {
            if (entry.type != GENERAL_NAME_DIRECTORY) {
                continue;
            }
            has_permitted_directory = true;
            matched_directory = matched_directory || name_der_prefix_matches(name_der, entry.value.view());
        }
        return !has_permitted_directory || matched_directory;
    };
    if (!leaf.subject_name.canonical_rdns_.empty()) {
        const const_byte_view subject_der(leaf.subject_name.raw_.data(), leaf.subject_name.raw_.size());
        if (!directory_name_permitted(subject_der)) {
            return false;
        }
    }
    for (const byte_vector& directory_name: leaf.san_directory_names) {
        if (!directory_name_permitted(const_byte_view(directory_name.data(), directory_name.size()))) {
            return false;
        }
    }
    for (const byte_vector& address: leaf.raw_ips) {
        const const_byte_view address_view(address.data(), address.size());
        for (const general_subtree& entry: constraints.excluded_subtrees) {
            if (entry.type == GENERAL_NAME_IP && ip_constraint_matches(address_view, entry.value.view())) {
                return false;
            }
        }
        bool has_permitted = false;
        bool matched = false;
        for (const general_subtree& entry: constraints.permitted_subtrees) {
            if (entry.type != GENERAL_NAME_IP) {
                continue;
            }
            has_permitted = true;
            matched = matched || ip_constraint_matches(address_view, entry.value.view());
        }
        if (has_permitted && !matched) {
            return false;
        }
    }
    return true;
}

bool x509_cert::is_ca() const { return impl_ ? impl_->is_ca : false; }

bool x509_cert::is_self_signed() const {
    return impl_ && impl_->subject_name.equals(impl_->issuer_name) && verify_signature(*this);
}

bool x509_cert::verify_signature(const x509_cert& issuer) const {
    if (!impl_ || !issuer.impl_ || !impl_->signature_info.valid) {
        return false;
    }
    const public_key& key = issuer.impl_->spki;
    if (!key.is_valid()) {
        return false;
    }
    const const_byte_view tbs(impl_->tbs.data(), impl_->tbs.size());
    const const_byte_view raw_signature(impl_->signature.data(), impl_->signature.size());
    if (impl_->signature_info.type == inner::signature_parameters::kind::pss) {
        const optional<rsa_public_key> rsa = key.as_rsa();
        if (!rsa) {
            return false;
        }
        const byte_vector digest = inner::hash_digest(impl_->signature_info.digest, tbs);
        return !digest.empty() && rsa->verify_pss(impl_->signature_info.digest, impl_->signature_info.mgf_digest,
                                                  digest.view(), raw_signature, impl_->signature_info.salt_length);
    }
    return key.verify(impl_->signature_info.algorithm, tbs, raw_signature);
}

NEFORCE_END_NAMESPACE__
