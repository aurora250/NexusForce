#include <NeForce/core/crypto/crl.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include "crypto_internal.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    bool normalize_serial_text(const string_view input, string& normalized) {
        string upper;
        for (size_t i = 0; i < input.size(); ++i) {
            const char c = input[i];
            if (c >= '0' && c <= '9') {
                upper.push_back(c);
            } else if (c >= 'a' && c <= 'f') {
                upper.push_back(static_cast<char>(c - 'a' + 'A'));
            } else if (c >= 'A' && c <= 'F') {
                upper.push_back(c);
            } else {
                return false;
            }
        }
        size_t start = 0;
        while (start + 1 < upper.size() && upper[start] == '0') {
            ++start;
        }
        if (start >= upper.size() || (start + 1 == upper.size() && upper[start] == '0')) {
            return false;
        }
        string result = upper.substr(start);
        if (result.size() % 2 != 0) {
            string padded;
            padded.push_back('0');
            padded += result;
            result = move(padded);
        }
        normalized = move(result);
        return true;
    }

    bool parse_uint64_integer(const const_byte_view value, uint64_t& out) noexcept {
        if (value.empty() || (value[0] & 0x80U) != 0) {
            return false;
        }
        size_t start = 0;
        while (start + 1 < value.size() && value[start] == 0) {
            ++start;
        }
        if (value.size() - start > 8) {
            return false;
        }
        uint64_t result = 0;
        for (size_t i = start; i < value.size(); ++i) {
            result = (result << 8) | value[i];
        }
        out = result;
        return true;
    }

    bool parse_extension_integer(const const_byte_view value, uint64_t& out) noexcept {
        der_reader reader(value);
        asn1_element element;
        if (!reader.next(element) || element.tag != asn1_tag::integer || !reader.empty()) {
            return false;
        }
        return parse_uint64_integer(element.value, out);
    }

    // Decodes ReasonFlags into a bit mask whose bit i corresponds to ReasonFlags bit i.
    bool parse_reason_flags(const const_byte_view value, uint32_t& out) noexcept {
        if (value.empty() || value[0] > 7 || value.size() > 5) {
            return false;
        }
        const size_t bit_count = (value.size() - 1) * 8 - value[0];
        uint32_t result = 0;
        for (size_t i = 0; i < bit_count && i < 32; ++i) {
            const auto mask = static_cast<byte_t>(0x80U >> (i % 8));
            if ((value[1 + i / 8] & mask) != 0) {
                result |= (1U << i);
            }
        }
        out = result;
        return true;
    }

    bool parse_context_boolean(const asn1_element& element, bool& out) noexcept {
        if (element.tag_class != asn1_class::context || element.constructed || element.value.size() != 1) {
            return false;
        }
        out = element.value[0] != 0;
        return true;
    }

    bool parse_idp(const const_byte_view value, crl_scope& scope, distribution_point_name& distribution_point) {
        distribution_point = distribution_point_name();
        der_reader reader(value);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
        bool user = false;
        bool ca = false;
        bool attribute = false;
        bool indirect = false;
        bool user_seen = false;
        bool ca_seen = false;
        bool attribute_seen = false;
        bool indirect_seen = false;
        bool reasons_seen = false;
        bool dp_seen = false;
        asn1_element element;
        while (reader.next(element)) {
            if (element.tag_class != asn1_class::context || element.tag_number > 5) {
                return false;
            }
            if (element.tag_number == 0) {
                if (dp_seen || !element.constructed) {
                    return false;
                }
                if (!inner::parse_distribution_point_name(element, distribution_point)) {
                    return false;
                }
                scope.distribution_point.assign(element.value.begin(), element.value.end());
                dp_seen = true;
            } else if (element.tag_number == 1) {
                if (user_seen || !parse_context_boolean(element, user)) {
                    return false;
                }
                user_seen = true;
            } else if (element.tag_number == 2) {
                if (ca_seen || !parse_context_boolean(element, ca)) {
                    return false;
                }
                ca_seen = true;
            } else if (element.tag_number == 3) {
                if (reasons_seen || element.constructed || !parse_reason_flags(element.value, scope.reasons)) {
                    return false;
                }
                reasons_seen = true;
            } else if (element.tag_number == 4) {
                if (indirect_seen || !parse_context_boolean(element, indirect)) {
                    return false;
                }
                indirect_seen = true;
            } else {
                if (attribute_seen || !parse_context_boolean(element, attribute)) {
                    return false;
                }
                attribute_seen = true;
            }
        }
        if (!reader.leave() || !reader.empty()) {
            return false;
        }
        if ((user ? 1 : 0) + (ca ? 1 : 0) + (attribute ? 1 : 0) > 1) {
            return false;
        }
        scope.only_contains_user_certs = user;
        scope.only_contains_ca_certs = ca;
        scope.only_contains_attribute_certs = attribute;
        scope.indirect_crl = indirect;
        scope.only_some_reasons = reasons_seen;
        return true;
    }

    bool parse_distribution_points(const const_byte_view value, size_t& count) {
        der_reader reader(value);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
        asn1_element distribution_point;
        count = 0;
        while (reader.next(distribution_point)) {
            if (distribution_point.tag != asn1_tag::sequence) {
                return false;
            }
            der_reader dp_reader(distribution_point.raw);
            asn1_element dp_sequence;
            if (!dp_reader.next(dp_sequence) || dp_sequence.tag != asn1_tag::sequence ||
                !dp_reader.enter(dp_sequence)) {
                return false;
            }
            asn1_element field;
            bool dp_seen = false;
            bool reasons_seen = false;
            bool issuer_seen = false;
            while (dp_reader.next(field)) {
                if (field.tag_class != asn1_class::context || field.tag_number > 2) {
                    return false;
                }
                if (field.tag_number == 0) {
                    if (!field.constructed || dp_seen) {
                        return false;
                    }
                    der_reader name_reader(field.value);
                    asn1_element name_element;
                    if (!name_reader.next(name_element) || !name_reader.empty()) {
                        return false;
                    }
                    dp_seen = true;
                } else if (field.tag_number == 1) {
                    uint32_t bits = 0;
                    if (field.constructed || reasons_seen || !parse_reason_flags(field.value, bits)) {
                        return false;
                    }
                    reasons_seen = true;
                } else {
                    if (!field.constructed || issuer_seen) {
                        return false;
                    }
                    issuer_seen = true;
                }
            }
            if (!dp_reader.leave() || !dp_reader.empty()) {
                return false;
            }
            ++count;
        }
        return reader.leave() && reader.empty();
    }

    bool parse_certificate_issuer_name(const const_byte_view value, string& text, byte_vector& der) {
        der_reader reader(value);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
        asn1_element general_name;
        bool found = false;
        byte_vector name_der;
        while (reader.next(general_name)) {
            if (general_name.tag_class != asn1_class::context || general_name.tag_number != 4 ||
                !general_name.constructed) {
                return false;
            }
            der_reader name_reader(general_name.value);
            asn1_element name_element;
            if (!name_reader.next(name_element) || name_element.tag != asn1_tag::sequence || !name_reader.empty()) {
                return false;
            }
            if (found) {
                if (!inner::bytes_equal(name_der, name_element.raw)) {
                    return false;
                }
            } else {
                name_der.assign(name_element.raw.begin(), name_element.raw.end());
                found = true;
            }
        }
        if (!reader.leave() || !reader.empty() || !found) {
            return false;
        }
        string formatted;
        if (!inner::format_distinguished_name(name_der.view(), formatted, nullptr)) {
            return false;
        }
        text = move(formatted);
        der = move(name_der);
        return true;
    }

    bool parse_crl_reason(const const_byte_view value, uint32_t& reason) {
        der_reader reader(value);
        asn1_element element;
        if (!reader.next(element) || element.tag != asn1_tag::enumerated || element.value.size() != 1 ||
            element.value[0] > 10 || !reader.empty()) {
            return false;
        }
        reason = element.value[0];
        return true;
    }

    struct extension_scan {
        vector<crl_extension> list;
        bool unknown_critical{false};
    };

    bool is_crl_level_known(const string_view dotted) noexcept {
        return dotted == "2.5.29.20" || dotted == "2.5.29.27" || dotted == "2.5.29.28" || dotted == "2.5.29.46";
    }

    bool is_entry_level_known(const string_view dotted) noexcept {
        return dotted == "2.5.29.21" || dotted == "2.5.29.29";
    }

    bool same_serial_text(const string_view lhs, const string_view rhs) noexcept {
        size_t left = 0;
        while (left + 1 < lhs.size() && lhs[left] == '0') {
            ++left;
        }
        size_t right = 0;
        while (right + 1 < rhs.size() && rhs[right] == '0') {
            ++right;
        }
        return lhs.substr(left).compare_ignore_case(rhs.substr(right)) == 0;
    }

    bool parse_extension_sequence(const asn1_element& element, const bool entry_level, extension_scan& scan) {
        if (element.tag != asn1_tag::sequence) {
            return false;
        }
        der_reader reader(element.raw);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
        asn1_element extension;
        while (reader.next(extension)) {
            if (extension.tag != asn1_tag::sequence || !reader.enter(extension)) {
                return false;
            }
            asn1_element oid_element;
            if (!reader.next(oid_element) || oid_element.tag != asn1_tag::oid) {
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
            if (!reader.empty() || !reader.leave()) {
                return false;
            }
            crl_extension item;
            item.oid = inner::oid_to_text(oid_element.value);
            item.critical = critical;
            item.value.assign(next.value.begin(), next.value.end());
            for (const crl_extension& existing: scan.list) {
                if (existing.oid == item.oid) {
                    return false;
                }
            }
            if (entry_level) {
                if (critical && !is_entry_level_known(item.oid.view())) {
                    scan.unknown_critical = true;
                }
            } else if (critical && !is_crl_level_known(item.oid.view())) {
                scan.unknown_critical = true;
            }
            scan.list.push_back(move(item));
        }
        return reader.leave() && reader.empty();
    }

    bool parse_crl_extensions(const asn1_element& wrapper, extension_scan& scan) {
        der_reader reader(wrapper.raw);
        asn1_element context;
        if (!reader.next(context) || context.tag_class != asn1_class::context || context.tag_number != 0 ||
            !context.constructed || !reader.enter(context)) {
            return false;
        }
        asn1_element sequence;
        if (!reader.next(sequence) || sequence.tag != asn1_tag::sequence) {
            return false;
        }
        if (!reader.empty()) {
            return false;
        }
        return parse_extension_sequence(sequence, false, scan);
    }
} // namespace


struct crl::impl {
    byte_vector der;
    byte_vector tbs;
    byte_vector signature;
    inner::signature_parameters algorithm;
    string issuer_text;
    byte_vector issuer_der;
    system_clock::time_point this_update_time;
    system_clock::time_point next_update_time;
    vector<crl_revoked_certificate> revoked;
    vector<crl_extension> extensions;
    optional<uint64_t> crl_number;
    optional<uint64_t> base_crl_number;
    crl_scope scope;
    distribution_point_name idp_name;
    size_t freshest_count{0};
    uint32_t version{1};
    bool has_next_update{false};
    bool unknown_critical{false};
    bool is_delta{false};
    bool has_idp{false};
    bool has_freshest{false};
    bool entry_has_certificate_issuer{false};
};

bool crl::interpret_crl_extensions(impl& data) {
    for (const crl_extension& extension: data.extensions) {
        if (extension.oid == "2.5.29.20") {
            uint64_t number = 0;
            if (!parse_extension_integer(extension.value.view(), number)) {
                return false;
            }
            data.crl_number = number;
        } else if (extension.oid == "2.5.29.27") {
            uint64_t number = 0;
            if (!parse_extension_integer(extension.value.view(), number)) {
                return false;
            }
            data.is_delta = true;
            data.base_crl_number = number;
        } else if (extension.oid == "2.5.29.28") {
            if (data.has_idp || !parse_idp(extension.value.view(), data.scope, data.idp_name)) {
                return false;
            }
            data.has_idp = true;
        } else if (extension.oid == "2.5.29.46") {
            size_t count = 0;
            if (!parse_distribution_points(extension.value.view(), count)) {
                return false;
            }
            data.has_freshest = true;
            data.freshest_count = count;
        }
    }
    return true;
}

unique_ptr<crl::impl> crl::parse_certificate_list(const_byte_view der) {
    der_reader reader(der);
    asn1_element top;
    if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.empty()) {
        return {};
    }
    if (!reader.enter(top)) {
        return {};
    }
    asn1_element tbs;
    asn1_element algorithm;
    asn1_element signature;
    if (!reader.next(tbs) || tbs.tag != asn1_tag::sequence || !reader.next(algorithm) ||
        algorithm.tag != asn1_tag::sequence || !reader.next(signature) || signature.tag != asn1_tag::bit_string ||
        !reader.empty()) {
        return {};
    }
    if (signature.value.empty() || signature.value[0] != 0) {
        return {};
    }
    impl data;
    data.der.assign(der.begin(), der.end());
    data.tbs.assign(tbs.raw.begin(), tbs.raw.end());
    data.signature.assign(signature.value.begin() + 1, signature.value.end());
    parse_signature_algorithm(algorithm.raw, data.algorithm);

    der_reader tbs_reader(tbs.raw);
    asn1_element body;
    if (!tbs_reader.next(body) || body.tag != asn1_tag::sequence || !tbs_reader.enter(body)) {
        return {};
    }
    asn1_element element;
    if (!tbs_reader.next(element)) {
        return {};
    }
    if (element.tag == asn1_tag::integer) {
        if (element.value.size() != 1 || element.value[0] > 1) {
            return {};
        }
        data.version = static_cast<uint32_t>(element.value[0]) + 1;
        if (!tbs_reader.next(element)) {
            return {};
        }
    }
    // The inner signatureAlgorithm must be byte-identical to the outer one (RFC 5280 5.1.1.2).
    if (element.tag != asn1_tag::sequence || !inner::bytes_equal(element.raw, algorithm.raw)) {
        return {};
    }
    if (!tbs_reader.next(element) || element.tag != asn1_tag::sequence) {
        return {};
    }
    if (!inner::format_distinguished_name(element.raw, data.issuer_text, nullptr)) {
        return {};
    }
    data.issuer_der.assign(element.raw.begin(), element.raw.end());
    asn1_element this_update;
    if (!tbs_reader.next(this_update)) {
        return {};
    }
    const optional<system_clock::time_point> this_update_time = inner::parse_time(this_update);
    if (!this_update_time) {
        return {};
    }
    data.this_update_time = *this_update_time;
    bool pending = tbs_reader.next(element);
    if (pending && (element.tag == asn1_tag::utc_time || element.tag == asn1_tag::generalized_time)) {
        const optional<system_clock::time_point> next_update_time = inner::parse_time(element);
        if (!next_update_time || *next_update_time < data.this_update_time) {
            return {};
        }
        data.next_update_time = *next_update_time;
        data.has_next_update = true;
        pending = tbs_reader.next(element);
    }
    bool revoked_seen = false;
    bool extensions_seen = false;
    string current_issuer = data.issuer_text;
    byte_vector current_issuer_der = data.issuer_der;
    while (pending) {
        if (element.tag == asn1_tag::sequence && !revoked_seen && !extensions_seen) {
            revoked_seen = true;
            der_reader entry_reader(element.raw);
            asn1_element list;
            if (!entry_reader.next(list) || list.tag != asn1_tag::sequence || !entry_reader.enter(list)) {
                return {};
            }
            asn1_element entry;
            while (entry_reader.next(entry)) {
                if (entry.tag != asn1_tag::sequence || !entry_reader.enter(entry)) {
                    return {};
                }
                asn1_element serial_element;
                if (!entry_reader.next(serial_element) || serial_element.tag != asn1_tag::integer ||
                    serial_element.value.empty()) {
                    return {};
                }
                asn1_element date_element;
                if (!entry_reader.next(date_element)) {
                    return {};
                }
                const optional<system_clock::time_point> date = inner::parse_time(date_element);
                if (!date) {
                    return {};
                }
                crl_revoked_certificate revoked;
                if ((serial_element.value[0] & 0x80U) != 0) {
                    // Negative CRL entry serials cannot match the non-negative serials accepted on certificates.
                    revoked.serial_number = string("-") + to_hex(serial_element.value, hex_case::upper);
                } else {
                    revoked.serial_number = inner::serial_to_hex(serial_element.value);
                }
                revoked.revocation_date = *date;
                asn1_element trailing;
                if (entry_reader.next(trailing)) {
                    if (data.version < 2 || trailing.tag != asn1_tag::sequence) {
                        return {};
                    }
                    extension_scan scan;
                    if (!parse_extension_sequence(trailing, true, scan)) {
                        return {};
                    }
                    data.unknown_critical = data.unknown_critical || scan.unknown_critical;
                    revoked.extensions = move(scan.list);
                }
                if (!entry_reader.empty() || !entry_reader.leave()) {
                    return {};
                }
                bool explicit_issuer = false;
                for (const crl_extension& extension: revoked.extensions) {
                    if (extension.oid == "2.5.29.21") {
                        uint32_t reason = 0;
                        if (!parse_crl_reason(extension.value.view(), reason)) {
                            return {};
                        }
                        revoked.has_reason = true;
                        revoked.reason = reason;
                    } else if (extension.oid == "2.5.29.29") {
                        string issuer_text;
                        byte_vector issuer_der;
                        if (!parse_certificate_issuer_name(extension.value.view(), issuer_text, issuer_der)) {
                            return {};
                        }
                        current_issuer = move(issuer_text);
                        current_issuer_der = move(issuer_der);
                        explicit_issuer = true;
                    }
                }
                revoked.has_certificate_issuer = explicit_issuer;
                revoked.certificate_issuer = current_issuer;
                revoked.certificate_issuer_der = current_issuer_der;
                data.entry_has_certificate_issuer = data.entry_has_certificate_issuer || explicit_issuer;
                for (const crl_revoked_certificate& existing: data.revoked) {
                    if (same_serial_text(revoked.serial_number.view(), existing.serial_number.view()) &&
                        inner::bytes_equal(revoked.certificate_issuer_der, existing.certificate_issuer_der.view())) {
                        // RFC 5280 5.2.4: a CRL must not contain duplicate entries for the same issuer.
                        return {};
                    }
                }
                data.revoked.push_back(move(revoked));
            }
            if (!entry_reader.leave() || !entry_reader.empty()) {
                return {};
            }
        } else if (element.tag_class == asn1_class::context && element.tag_number == 0 && !extensions_seen) {
            if (data.version < 2) {
                return {};
            }
            extensions_seen = true;
            extension_scan scan;
            if (!parse_crl_extensions(element, scan)) {
                return {};
            }
            data.unknown_critical = data.unknown_critical || scan.unknown_critical;
            data.extensions = move(scan.list);
        } else {
            return {};
        }
        pending = tbs_reader.next(element);
    }
    if (!tbs_reader.leave() || !tbs_reader.empty()) {
        return {};
    }
    if (!interpret_crl_extensions(data)) {
        return {};
    }
    if (data.entry_has_certificate_issuer && (!data.has_idp || !data.scope.indirect_crl)) {
        // certificateIssuer is only valid inside an indirect CRL (RFC 5280 5.3.3).
        data.unknown_critical = true;
    }
    return make_unique<impl>(move(data));
}

crl::crl() noexcept = default;

optional<crl> crl::parse(const_byte_view der) {
    unique_ptr<impl> data = parse_certificate_list(der);
    if (!data) {
        return none;
    }
    crl result;
    result.impl_ = shared_ptr<const impl>(data.release());
    return result;
}

optional<crl> crl::parse_pem(const string_view pem) {
    const optional<pem_block> block = pem_decode(pem);
    if (!block || (block->label != "X509 CRL" && block->label != "CRL")) {
        return none;
    }
    return parse(block->der.view());
}

bool crl::is_valid() const noexcept { return impl_ != nullptr; }

byte_vector crl::der() const { return impl_ ? impl_->der : byte_vector(); }

const_byte_view crl::raw() const noexcept { return impl_ ? impl_->der.view() : const_byte_view(); }

uint32_t crl::version() const { return impl_ ? impl_->version : 0; }

string crl::issuer_name() const { return impl_ ? impl_->issuer_text : string(); }

const_byte_view crl::issuer_der() const noexcept { return impl_ ? impl_->issuer_der.view() : const_byte_view(); }

system_clock::time_point crl::this_update() const {
    return impl_ ? impl_->this_update_time : system_clock::time_point();
}

system_clock::time_point crl::next_update() const {
    return impl_ ? impl_->next_update_time : system_clock::time_point();
}

bool crl::has_next_update() const noexcept { return impl_ && impl_->has_next_update; }

vector<crl_revoked_certificate> crl::revoked_certificates() const {
    return impl_ ? impl_->revoked : vector<crl_revoked_certificate>();
}

size_t crl::revoked_count() const noexcept { return impl_ ? impl_->revoked.size() : 0; }

vector<crl_extension> crl::extensions() const { return impl_ ? impl_->extensions : vector<crl_extension>(); }

bool crl::is_revoked(const string_view serial_number) const {
    if (!impl_) {
        return false;
    }
    string normalized;
    if (!normalize_serial_text(serial_number, normalized)) {
        return false;
    }
    for (const crl_revoked_certificate& entry: impl_->revoked) {
        if (entry.serial_number == normalized) {
            return true;
        }
    }
    return false;
}

bool crl::is_revoked(const x509_cert& certificate) const { return find_entry(certificate) != nullptr; }

const crl_revoked_certificate* crl::find_entry(const x509_cert& certificate) const {
    if (!impl_ || !certificate.is_valid()) {
        return nullptr;
    }
    const string serial = certificate.serial_number();
    const string issuer = certificate.issuer().to_string();
    for (const crl_revoked_certificate& entry: impl_->revoked) {
        if (entry.serial_number != serial) {
            continue;
        }
        const string& entry_issuer = entry.certificate_issuer.empty() ? impl_->issuer_text : entry.certificate_issuer;
        if (entry_issuer == issuer) {
            return &entry;
        }
    }
    return nullptr;
}

bool crl::is_delta() const noexcept { return impl_ && impl_->is_delta; }

optional<uint64_t> crl::crl_number() const { return impl_ ? impl_->crl_number : optional<uint64_t>(); }

optional<uint64_t> crl::base_crl_number() const { return impl_ ? impl_->base_crl_number : optional<uint64_t>(); }

bool crl::has_issuing_distribution_point() const noexcept { return impl_ && impl_->has_idp; }

optional<crl_scope> crl::scope() const {
    if (!impl_ || !impl_->has_idp) {
        return none;
    }
    return impl_->scope;
}

bool crl::has_freshest_crl() const noexcept { return impl_ && impl_->has_freshest; }

size_t crl::freshest_crl_count() const noexcept { return impl_ ? impl_->freshest_count : 0; }

bool crl::applies_to(const x509_cert& certificate) const {
    if (!impl_ || !certificate.is_valid()) {
        return false;
    }
    if (!impl_->has_idp) {
        return true;
    }
    if (impl_->scope.only_contains_attribute_certs) {
        return false;
    }
    if (impl_->scope.only_contains_user_certs && certificate.is_ca()) {
        return false;
    }
    if (impl_->scope.only_contains_ca_certs && !certificate.is_ca()) {
        return false;
    }
    if (impl_->idp_name.kind == distribution_point_name_kind::none) {
        return true;
    }
    if ((impl_->idp_name.kind != distribution_point_name_kind::full_name &&
         impl_->idp_name.kind != distribution_point_name_kind::relative_name) ||
        impl_->idp_name.unsupported || impl_->idp_name.duplicate) {
        return false;
    }
    if (!x509_cert_access::has_crl_distribution_points(certificate) ||
        x509_cert_access::crl_distribution_points_missing(certificate) ||
        x509_cert_access::crl_distribution_points_duplicate(certificate) ||
        x509_cert_access::crl_distribution_points_unsupported(certificate)) {
        return false;
    }
    const vector<byte_vector>& crl_issuers = x509_cert_access::crl_issuer_directory_names(certificate);
    const const_byte_view idp_base = issuer_der();
    bool matched = false;
    const vector<distribution_point_name>& names = x509_cert_access::crl_distribution_points(certificate);
    for (const distribution_point_name& name: names) {
        if ((name.kind != distribution_point_name_kind::full_name &&
             name.kind != distribution_point_name_kind::relative_name) ||
            name.unsupported || name.duplicate) {
            return false;
        }
        if (crl_issuers.empty()) {
            if (inner::distribution_point_names_match(impl_->idp_name, name, idp_base,
                                                      x509_cert_access::issuer_der(certificate))) {
                matched = true;
            }
        } else {
            for (const byte_vector& crl_issuer: crl_issuers) {
                if (inner::distribution_point_names_match(impl_->idp_name, name, idp_base, crl_issuer.view())) {
                    matched = true;
                }
            }
        }
    }
    return matched;
}

bool crl::covers_all_revocation_reasons() const noexcept {
    return !impl_ || !impl_->has_idp || !impl_->scope.only_some_reasons;
}

bool crl::is_delta_compatible(const crl& base) const {
    if (!impl_ || !base.impl_ || !impl_->is_delta || base.impl_->is_delta) {
        return false;
    }
    if (!impl_->base_crl_number || !base.impl_->crl_number) {
        return false;
    }
    if (*impl_->base_crl_number != *base.impl_->crl_number) {
        return false;
    }
    if (!impl_->crl_number || *impl_->crl_number <= *base.impl_->crl_number) {
        return false;
    }
    if (impl_->issuer_text != base.impl_->issuer_text) {
        return false;
    }
    if (impl_->has_idp != base.impl_->has_idp) {
        return false;
    }
    if (impl_->has_idp) {
        const crl_scope& lhs = impl_->scope;
        const crl_scope& rhs = base.impl_->scope;
        if (lhs.only_contains_user_certs != rhs.only_contains_user_certs ||
            lhs.only_contains_ca_certs != rhs.only_contains_ca_certs ||
            lhs.only_contains_attribute_certs != rhs.only_contains_attribute_certs ||
            lhs.indirect_crl != rhs.indirect_crl || lhs.only_some_reasons != rhs.only_some_reasons ||
            lhs.reasons != rhs.reasons) {
            return false;
        }
        if (!inner::bytes_equal(lhs.distribution_point, rhs.distribution_point.view())) {
            return false;
        }
    }
    return true;
}

optional<bool> crl::is_revoked_with_delta(const x509_cert& certificate, const crl& delta) const {
    if (!impl_ || !delta.impl_ || !certificate.is_valid()) {
        return none;
    }
    if (!delta.is_delta_compatible(*this)) {
        return none;
    }
    const crl_revoked_certificate* delta_entry = delta.find_entry(certificate);
    if (delta_entry != nullptr) {
        // RFC 5280 5.2.4: removeFromCRL cancels a revocation that was present in the base CRL.
        if (delta_entry->has_reason && delta_entry->reason == 8) {
            return false;
        }
        return true;
    }
    if (find_entry(certificate) != nullptr) {
        return true;
    }
    if (!covers_all_revocation_reasons() || !delta.covers_all_revocation_reasons()) {
        return none;
    }
    return false;
}

bool crl::issued_by(const x509_cert& issuer) const {
    return impl_ && issuer.is_valid() && impl_->issuer_text == issuer.subject().to_string();
}

bool crl::has_unknown_critical_extension() const noexcept { return impl_ && impl_->unknown_critical; }

bool crl::is_time_valid(const system_clock::time_point now) const noexcept {
    if (!impl_ || now < impl_->this_update_time) {
        return false;
    }
    return !impl_->has_next_update || now <= impl_->next_update_time;
}

bool crl::verify_signature(const x509_cert& issuer) const {
    if (!impl_ || !issuer.is_valid() || !impl_->algorithm.valid) {
        return false;
    }
    const public_key key = issuer.subject_public_key();
    if (!key.is_valid()) {
        return false;
    }
    return verify_signed_data(key, impl_->algorithm, impl_->tbs.view(), impl_->signature.view());
}

NEFORCE_END_NAMESPACE__
