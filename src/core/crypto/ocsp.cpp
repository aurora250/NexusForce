#include <NeForce/core/crypto/ocsp.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include "crypto_internal.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr byte_t OID_PKIX_OCSP_BASIC[] = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x01};
    constexpr byte_t OID_OCSP_SIGNING[] = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x09};
    constexpr byte_t OID_OCSP_NONCE[] = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x02};

    // RFC 6960 uses GeneralizedTime for every time field. Only the "YYYYMMDDHHMMSSZ" form is accepted
    // (seconds are optional for compatibility with well-known encoders).
    // RFC 6960 requires GeneralizedTime for every time field.
    optional<system_clock::time_point> parse_generalized_time(const asn1_element& element) {
        if (element.tag != asn1_tag::generalized_time) {
            return none;
        }
        return inner::parse_time(element);
    }

    bool parse_extension_sequence(const asn1_element& element, bool& unknown_critical, byte_vector* nonce) {
        if (element.tag != asn1_tag::sequence) {
            return false;
        }
        der_reader reader(element.raw);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
        vector<string> seen;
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
            const string dotted = inner::oid_to_text(oid_element.value);
            for (const string& existing: seen) {
                if (existing == dotted) {
                    return false;
                }
            }
            seen.push_back(dotted);
            if (nonce != nullptr && dotted == "1.3.6.1.5.5.7.48.1.2") {
                // The extnValue of the nonce extension contains the DER encoding of an OCTET STRING.
                der_reader nonce_reader(next.value);
                asn1_element nonce_element;
                if (!nonce_reader.next(nonce_element) || nonce_element.tag != asn1_tag::octet_string ||
                    nonce_element.value.empty() || !nonce_reader.empty()) {
                    return false;
                }
                nonce->assign(nonce_element.value.begin(), nonce_element.value.end());
                continue;
            }
            if (critical) {
                // Unknown critical extensions make the response unusable (RFC 6960 section 4.4).
                unknown_critical = true;
            }
        }
        return reader.leave() && reader.empty();
    }

    bool parse_context_extensions(const asn1_element& wrapper, bool& unknown_critical, byte_vector* nonce) {
        der_reader reader(wrapper.raw);
        asn1_element context;
        if (!reader.next(context) || context.tag_class != asn1_class::context || !context.constructed ||
            !reader.enter(context)) {
            return false;
        }
        asn1_element sequence;
        if (!reader.next(sequence) || sequence.tag != asn1_tag::sequence) {
            return false;
        }
        if (!reader.empty()) {
            return false;
        }
        return parse_extension_sequence(sequence, unknown_critical, nonce);
    }

    bool parse_cert_id_element(const asn1_element& element, ocsp_cert_id& id) {
        if (element.tag != asn1_tag::sequence) {
            return false;
        }
        der_reader reader(element.raw);
        asn1_element sequence;
        if (!reader.next(sequence) || sequence.tag != asn1_tag::sequence || !reader.enter(sequence)) {
            return false;
        }
        asn1_element hash_algorithm_element;
        asn1_element issuer_name_hash_element;
        asn1_element issuer_key_hash_element;
        asn1_element serial_element;
        if (!reader.next(hash_algorithm_element) || hash_algorithm_element.tag != asn1_tag::sequence ||
            !reader.next(issuer_name_hash_element) || issuer_name_hash_element.tag != asn1_tag::octet_string ||
            !reader.next(issuer_key_hash_element) || issuer_key_hash_element.tag != asn1_tag::octet_string ||
            !reader.next(serial_element) || serial_element.tag != asn1_tag::integer || serial_element.value.empty() ||
            (serial_element.value[0] & 0x80U) != 0 || !reader.empty()) {
            return false;
        }
        if (!inner::parse_digest_algorithm_identifier(hash_algorithm_element.raw, id.hash_algorithm)) {
            return false;
        }
        const size_t hash_length = digest_size(id.hash_algorithm);
        if (issuer_name_hash_element.value.size() != hash_length ||
            issuer_key_hash_element.value.size() != hash_length) {
            return false;
        }
        bool serial_nonzero = false;
        for (size_t i = 0; i < serial_element.value.size(); ++i) {
            serial_nonzero = serial_nonzero || serial_element.value[i] != 0;
        }
        if (!serial_nonzero) {
            return false;
        }
        id.issuer_name_hash.assign(issuer_name_hash_element.value.begin(), issuer_name_hash_element.value.end());
        id.issuer_key_hash.assign(issuer_key_hash_element.value.begin(), issuer_key_hash_element.value.end());
        id.serial_number = to_hex(serial_element.value, hex_case::upper);
        return true;
    }

    bool certid_matches(const ocsp_cert_id& cert_id, const string_view serial, const const_byte_view name_hash,
                        const const_byte_view key_hash) {
        return inner::bytes_equal(cert_id.issuer_name_hash, name_hash) &&
               inner::bytes_equal(cert_id.issuer_key_hash, key_hash) && cert_id.serial_number.view() == serial;
    }

    bool extract_subject_name(const x509_cert& certificate, byte_vector& out) {
        const const_byte_view der = certificate.raw();
        der_reader reader(der);
        asn1_element top;
        asn1_element tbs;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top) || !reader.next(tbs) ||
            tbs.tag != asn1_tag::sequence) {
            return false;
        }
        der_reader tbs_reader(tbs.raw);
        asn1_element body;
        if (!tbs_reader.next(body) || body.tag != asn1_tag::sequence || !tbs_reader.enter(body)) {
            return false;
        }
        asn1_element element;
        if (!tbs_reader.next(element)) {
            return false;
        }
        if (element.tag_class == asn1_class::context && element.tag_number == 0) {
            if (!tbs_reader.next(element)) {
                return false;
            }
        }
        if (element.tag != asn1_tag::integer) {
            return false;
        }
        // signatureAlgorithm, issuer and validity precede the subject name.
        if (!tbs_reader.next(element) || element.tag != asn1_tag::sequence) {
            return false;
        }
        if (!tbs_reader.next(element) || element.tag != asn1_tag::sequence) {
            return false;
        }
        if (!tbs_reader.next(element) || element.tag != asn1_tag::sequence) {
            return false;
        }
        if (!tbs_reader.next(element) || element.tag != asn1_tag::sequence) {
            return false;
        }
        out.assign(element.raw.begin(), element.raw.end());
        return true;
    }

    bool extract_public_key_bits(const x509_cert& certificate, byte_vector& out) {
        const byte_vector spki = certificate.subject_public_key_info();
        if (spki.empty()) {
            return false;
        }
        der_reader reader(spki.view());
        asn1_element top;
        asn1_element algorithm;
        asn1_element bits;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
        if (!reader.next(algorithm) || algorithm.tag != asn1_tag::sequence) {
            return false;
        }
        if (!reader.next(bits) || bits.tag != asn1_tag::bit_string || bits.value.empty() || bits.value[0] != 0 ||
            !reader.empty()) {
            return false;
        }
        // RFC 6960 hashes the value (excluding tag and length) of the subjectPublicKey BIT STRING,
        // which also excludes the leading unused-bits octet.
        out.assign(bits.value.begin() + 1, bits.value.end());
        return true;
    }

    bool extended_key_usage_contains(const const_byte_view extn_value, const byte_t* oid, const size_t length) {
        der_reader reader(extn_value);
        asn1_element top;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top)) {
            return false;
        }
        asn1_element item;
        while (reader.next(item)) {
            if (item.tag != asn1_tag::oid) {
                return false;
            }
            if (inner::view_equals(item.value, oid, length)) {
                return true;
            }
        }
        return false;
    }

    bool has_ocspsigning_usage(const x509_cert& certificate) {
        const const_byte_view der = certificate.raw();
        der_reader reader(der);
        asn1_element top;
        asn1_element tbs;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top) || !reader.next(tbs) ||
            tbs.tag != asn1_tag::sequence) {
            return false;
        }
        der_reader tbs_reader(tbs.raw);
        asn1_element body;
        if (!tbs_reader.next(body) || body.tag != asn1_tag::sequence || !tbs_reader.enter(body)) {
            return false;
        }
        asn1_element element;
        while (tbs_reader.next(element)) {
            if (element.tag_class != asn1_class::context || element.tag_number != 3) {
                continue;
            }
            der_reader extensions_reader(element.raw);
            asn1_element context;
            if (!extensions_reader.next(context) || context.tag_class != asn1_class::context ||
                !extensions_reader.enter(context)) {
                return false;
            }
            asn1_element sequence;
            if (!extensions_reader.next(sequence) || sequence.tag != asn1_tag::sequence) {
                return false;
            }
            der_reader sequence_reader(sequence.raw);
            asn1_element sequence_body;
            if (!sequence_reader.next(sequence_body) || sequence_body.tag != asn1_tag::sequence ||
                !sequence_reader.enter(sequence_body)) {
                return false;
            }
            asn1_element extension;
            while (sequence_reader.next(extension)) {
                if (extension.tag != asn1_tag::sequence || !sequence_reader.enter(extension)) {
                    return false;
                }
                asn1_element oid_element;
                if (!sequence_reader.next(oid_element) || oid_element.tag != asn1_tag::oid) {
                    return false;
                }
                asn1_element next_element;
                if (!sequence_reader.next(next_element)) {
                    return false;
                }
                if (next_element.tag == asn1_tag::boolean) {
                    if (next_element.value.size() != 1 || !sequence_reader.next(next_element)) {
                        return false;
                    }
                }
                if (next_element.tag != asn1_tag::octet_string) {
                    return false;
                }
                if (!sequence_reader.empty() || !sequence_reader.leave()) {
                    return false;
                }
                if (inner::view_equals(oid_element.value, inner::OID_EKU, sizeof(inner::OID_EKU))) {
                    return extended_key_usage_contains(next_element.value, OID_OCSP_SIGNING, sizeof(OID_OCSP_SIGNING));
                }
            }
            return false;
        }
        return false;
    }

    bool find_certificate_extension(const x509_cert& certificate, const byte_t* oid, const size_t length,
                                    byte_vector& value) {
        const const_byte_view der = certificate.raw();
        der_reader reader(der);
        asn1_element top;
        asn1_element tbs;
        if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.enter(top) || !reader.next(tbs) ||
            tbs.tag != asn1_tag::sequence) {
            return false;
        }
        der_reader tbs_reader(tbs.raw);
        asn1_element body;
        if (!tbs_reader.next(body) || body.tag != asn1_tag::sequence || !tbs_reader.enter(body)) {
            return false;
        }
        asn1_element element;
        while (tbs_reader.next(element)) {
            if (element.tag_class != asn1_class::context || element.tag_number != 3) {
                continue;
            }
            der_reader extensions_reader(element.raw);
            asn1_element context;
            if (!extensions_reader.next(context) || context.tag_class != asn1_class::context ||
                !extensions_reader.enter(context)) {
                return false;
            }
            asn1_element sequence;
            if (!extensions_reader.next(sequence) || sequence.tag != asn1_tag::sequence) {
                return false;
            }
            der_reader sequence_reader(sequence.raw);
            asn1_element sequence_body;
            if (!sequence_reader.next(sequence_body) || sequence_body.tag != asn1_tag::sequence ||
                !sequence_reader.enter(sequence_body)) {
                return false;
            }
            asn1_element extension;
            while (sequence_reader.next(extension)) {
                if (extension.tag != asn1_tag::sequence || !sequence_reader.enter(extension)) {
                    return false;
                }
                asn1_element oid_element;
                if (!sequence_reader.next(oid_element) || oid_element.tag != asn1_tag::oid) {
                    return false;
                }
                asn1_element next_element;
                if (!sequence_reader.next(next_element)) {
                    return false;
                }
                if (next_element.tag == asn1_tag::boolean) {
                    if (next_element.value.size() != 1 || !sequence_reader.next(next_element)) {
                        return false;
                    }
                }
                if (next_element.tag != asn1_tag::octet_string) {
                    return false;
                }
                if (!sequence_reader.empty() || !sequence_reader.leave()) {
                    return false;
                }
                if (inner::view_equals(oid_element.value, oid, length)) {
                    value.assign(next_element.value.begin(), next_element.value.end());
                    return true;
                }
            }
            return false;
        }
        return false;
    }

    bool has_digital_signature_usage(const x509_cert& certificate) {
        byte_vector value;
        if (!find_certificate_extension(certificate, inner::OID_KEY_USAGE, sizeof(inner::OID_KEY_USAGE), value)) {
            return false;
        }
        der_reader reader(const_byte_view(value.data(), value.size()));
        asn1_element bits;
        if (!reader.next(bits) || bits.tag != asn1_tag::bit_string || bits.value.size() < 2 || !reader.empty() ||
            bits.value[0] > 7) {
            return false;
        }
        // digitalSignature is bit 0, the most significant bit of the first content byte.
        return (bits.value[1] & 0x80U) != 0;
    }

    bool ocsp_responder_authorized(const x509_cert& certificate) {
        return has_ocspsigning_usage(certificate) && has_digital_signature_usage(certificate);
    }

    bool is_trusted_certificate(const x509_cert& certificate, const vector<x509_cert>& trusted) {
        for (const x509_cert& candidate: trusted) {
            if (inner::same_der(candidate, certificate)) {
                return true;
            }
        }
        return false;
    }

    bool chain_to_trust(const x509_cert& start, const vector<x509_cert>& trusted, const vector<x509_cert>& embedded) {
        const x509_cert* current = &start;
        const system_clock::time_point now = system_clock::now();
        for (size_t depth = 0; depth < 8; ++depth) {
            if (is_trusted_certificate(*current, trusted)) {
                return true;
            }
            const x509_cert* issuer_cert = nullptr;
            for (const x509_cert& candidate: trusted) {
                if (candidate.subject().equals(current->issuer())) {
                    issuer_cert = &candidate;
                    break;
                }
            }
            if (issuer_cert == nullptr) {
                for (const x509_cert& candidate: embedded) {
                    if (!inner::same_der(candidate, *current) && candidate.subject().equals(current->issuer())) {
                        issuer_cert = &candidate;
                        break;
                    }
                }
            }
            if (issuer_cert == nullptr || inner::same_der(*issuer_cert, *current)) {
                return false;
            }
            if (!current->verify_signature(*issuer_cert)) {
                return false;
            }
            if (!issuer_cert->is_ca()) {
                return false;
            }
            if (issuer_cert->has_key_usage() && !issuer_cert->key_cert_sign()) {
                return false;
            }
            if (issuer_cert->has_unknown_critical_extension()) {
                return false;
            }
            if (now < issuer_cert->not_before() || now > issuer_cert->not_after()) {
                return false;
            }
            current = issuer_cert;
        }
        return false;
    }

    bool digest_oid(const digest_algorithm algorithm, const byte_t*& oid, size_t& length) {
        switch (algorithm) {
            case digest_algorithm::sha1:
                oid = inner::OID_SHA1;
                length = sizeof(inner::OID_SHA1);
                return true;
            case digest_algorithm::sha256:
                oid = inner::OID_SHA256;
                length = sizeof(inner::OID_SHA256);
                return true;
            case digest_algorithm::sha384:
                oid = inner::OID_SHA384;
                length = sizeof(inner::OID_SHA384);
                return true;
            case digest_algorithm::sha512:
                oid = inner::OID_SHA512;
                length = sizeof(inner::OID_SHA512);
                return true;
            default:
                return false;
        }
    }

    void append_der_tlv(byte_vector& out, const byte_t tag, const const_byte_view content) {
        out.push_back(tag);
        const size_t length = content.size();
        if (length < 0x80) {
            out.push_back(static_cast<byte_t>(length));
        } else if (length < 0x100) {
            out.push_back(0x81);
            out.push_back(static_cast<byte_t>(length));
        } else if (length < 0x10000) {
            out.push_back(0x82);
            out.push_back(static_cast<byte_t>((length >> 8) & 0xFFU));
            out.push_back(static_cast<byte_t>(length & 0xFFU));
        } else {
            out.push_back(0x83);
            out.push_back(static_cast<byte_t>((length >> 16) & 0xFFU));
            out.push_back(static_cast<byte_t>((length >> 8) & 0xFFU));
            out.push_back(static_cast<byte_t>(length & 0xFFU));
        }
        for (size_t i = 0; i < content.size(); ++i) {
            out.push_back(content[i]);
        }
    }

    bool serial_text_to_bytes(const string_view serial, byte_vector& out) {
        if (serial.empty() || serial.size() % 2 != 0) {
            return false;
        }
        const optional<byte_vector> bytes = from_hex(serial);
        if (!bytes) {
            return false;
        }
        out = *bytes;
        return !out.empty();
    }

    byte_vector encode_cert_id(const ocsp_cert_id& id) {
        const byte_t* oid = nullptr;
        size_t oid_length = 0;
        if (!digest_oid(id.hash_algorithm, oid, oid_length)) {
            return {};
        }
        byte_vector algorithm_content;
        append_der_tlv(algorithm_content, 0x06, const_byte_view(oid, oid_length));
        append_der_tlv(algorithm_content, 0x05, const_byte_view());
        byte_vector algorithm;
        append_der_tlv(algorithm, 0x30, algorithm_content.view());

        byte_vector serial_bytes;
        if (!serial_text_to_bytes(id.serial_number.view(), serial_bytes)) {
            return {};
        }
        byte_vector integer_content;
        if ((serial_bytes[0] & 0x80U) != 0) {
            integer_content.push_back(0);
        }
        integer_content.insert(integer_content.end(), serial_bytes.view());

        byte_vector content;
        content.insert(content.end(), algorithm.view());
        append_der_tlv(content, 0x04, id.issuer_name_hash.view());
        append_der_tlv(content, 0x04, id.issuer_key_hash.view());
        append_der_tlv(content, 0x02, integer_content.view());
        byte_vector result;
        append_der_tlv(result, 0x30, content.view());
        return result;
    }

    byte_vector encode_nonce_extension(const const_byte_view nonce) {
        byte_vector value;
        append_der_tlv(value, 0x04, nonce);
        byte_vector content;
        append_der_tlv(content, 0x06, const_byte_view(OID_OCSP_NONCE, sizeof(OID_OCSP_NONCE)));
        append_der_tlv(content, 0x04, value.view());
        byte_vector result;
        append_der_tlv(result, 0x30, content.view());
        return result;
    }

    byte_vector encode_ocsp_request(const vector<ocsp_cert_id>& ids, const byte_vector& nonce) {
        byte_vector requests;
        for (const ocsp_cert_id& id: ids) {
            const byte_vector cert_id = encode_cert_id(id);
            if (cert_id.empty()) {
                return {};
            }
            append_der_tlv(requests, 0x30, cert_id.view());
        }
        byte_vector request_list;
        append_der_tlv(request_list, 0x30, requests.view());
        byte_vector tbs_content;
        tbs_content.insert(tbs_content.end(), request_list.view());
        if (!nonce.empty()) {
            const byte_vector extension = encode_nonce_extension(nonce.view());
            byte_vector extensions;
            append_der_tlv(extensions, 0x30, extension.view());
            append_der_tlv(tbs_content, 0xA2, extensions.view());
        }
        byte_vector tbs;
        append_der_tlv(tbs, 0x30, tbs_content.view());
        byte_vector result;
        append_der_tlv(result, 0x30, tbs.view());
        return result;
    }

    bool same_cert_id(const ocsp_cert_id& lhs, const ocsp_cert_id& rhs) noexcept {
        if (lhs.hash_algorithm != rhs.hash_algorithm || lhs.serial_number != rhs.serial_number) {
            return false;
        }
        return inner::bytes_equal(lhs.issuer_name_hash.view(), rhs.issuer_name_hash.view()) &&
               inner::bytes_equal(lhs.issuer_key_hash.view(), rhs.issuer_key_hash.view());
    }
} // namespace


struct ocsp_response::impl {
    byte_vector der;
    ocsp_response_status status{ocsp_response_status::unknown};
    bool successful{false};
    byte_vector tbs;
    byte_vector signature;
    inner::signature_parameters algorithm;
    ocsp_responder_id_type responder_type{ocsp_responder_id_type::by_name};
    byte_vector responder_name_der;
    byte_vector responder_key_hash;
    system_clock::time_point produced_at_time;
    vector<ocsp_single_response> responses;
    vector<x509_cert> certificates;
    bool unknown_critical{false};
    byte_vector nonce;
    bool has_nonce{false};
};

unique_ptr<ocsp_response::impl> ocsp_response::parse_ocsp_response(const_byte_view der) {
    der_reader reader(der);
    asn1_element top;
    if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.empty()) {
        return {};
    }
    if (!reader.enter(top)) {
        return {};
    }
    asn1_element status_element;
    if (!reader.next(status_element) || status_element.tag != asn1_tag::enumerated ||
        status_element.value.size() != 1 || status_element.value[0] > 6) {
        return {};
    }
    impl data;
    data.der.assign(der.begin(), der.end());
    data.status = static_cast<ocsp_response_status>(status_element.value[0]);
    asn1_element response_bytes;
    const bool has_response_bytes = reader.next(response_bytes);
    if (!reader.empty()) {
        return {};
    }
    if (data.status != ocsp_response_status::successful) {
        return has_response_bytes ? unique_ptr<impl>() : make_unique<impl>(move(data));
    }
    if (!has_response_bytes || response_bytes.tag_class != asn1_class::context || response_bytes.tag_number != 0 ||
        !response_bytes.constructed) {
        return {};
    }
    der_reader bytes_reader(response_bytes.raw);
    asn1_element context;
    if (!bytes_reader.next(context) || context.tag_class != asn1_class::context || context.tag_number != 0 ||
        !bytes_reader.enter(context)) {
        return {};
    }
    asn1_element response_bytes_sequence;
    if (!bytes_reader.next(response_bytes_sequence) || response_bytes_sequence.tag != asn1_tag::sequence) {
        return {};
    }
    der_reader sequence_reader(response_bytes_sequence.raw);
    asn1_element sequence;
    if (!sequence_reader.next(sequence) || sequence.tag != asn1_tag::sequence || !sequence_reader.enter(sequence)) {
        return {};
    }
    asn1_element type_element;
    asn1_element response_element;
    if (!sequence_reader.next(type_element) || type_element.tag != asn1_tag::oid ||
        !inner::view_equals(type_element.value, OID_PKIX_OCSP_BASIC, sizeof(OID_PKIX_OCSP_BASIC)) ||
        !sequence_reader.next(response_element) || response_element.tag != asn1_tag::octet_string ||
        !sequence_reader.empty()) {
        return {};
    }
    if (!bytes_reader.empty() || !bytes_reader.leave() || !bytes_reader.empty()) {
        return {};
    }

    der_reader basic_reader(response_element.value);
    asn1_element basic;
    if (!basic_reader.next(basic) || basic.tag != asn1_tag::sequence || !basic_reader.empty()) {
        return {};
    }
    der_reader basic_content(basic.raw);
    asn1_element basic_sequence;
    if (!basic_content.next(basic_sequence) || basic_sequence.tag != asn1_tag::sequence ||
        !basic_content.enter(basic_sequence)) {
        return {};
    }
    asn1_element tbs_element;
    asn1_element algorithm_element;
    asn1_element signature_element;
    if (!basic_content.next(tbs_element) || tbs_element.tag != asn1_tag::sequence ||
        !basic_content.next(algorithm_element) || algorithm_element.tag != asn1_tag::sequence ||
        !basic_content.next(signature_element) || signature_element.tag != asn1_tag::bit_string ||
        signature_element.value.empty() || signature_element.value[0] != 0) {
        return {};
    }
    data.tbs.assign(tbs_element.raw.begin(), tbs_element.raw.end());
    data.signature.assign(signature_element.value.begin() + 1, signature_element.value.end());
    parse_signature_algorithm(algorithm_element.raw, data.algorithm);
    asn1_element certificates_element;
    if (basic_content.next(certificates_element)) {
        if (certificates_element.tag_class != asn1_class::context || certificates_element.tag_number != 0 ||
            !certificates_element.constructed) {
            return {};
        }
        if (!basic_content.empty()) {
            return {};
        }
        der_reader certificates_reader(certificates_element.raw);
        asn1_element certificates_context;
        if (!certificates_reader.next(certificates_context) || certificates_context.tag_class != asn1_class::context ||
            !certificates_reader.enter(certificates_context)) {
            return {};
        }
        asn1_element certificate_sequence;
        if (!certificates_reader.next(certificate_sequence) || certificate_sequence.tag != asn1_tag::sequence ||
            !certificates_reader.enter(certificate_sequence)) {
            return {};
        }
        asn1_element certificate_element;
        while (certificates_reader.next(certificate_element)) {
            if (certificate_element.tag != asn1_tag::sequence) {
                return {};
            }
            const optional<x509_cert> certificate = x509_cert::parse(certificate_element.raw);
            if (!certificate) {
                return {};
            }
            data.certificates.push_back(*certificate);
        }
        if (!certificates_reader.leave() || !certificates_reader.empty() || !certificates_reader.leave() ||
            !certificates_reader.empty()) {
            return {};
        }
    } else if (!basic_content.empty()) {
        return {};
    }
    data.successful = true;

    der_reader tbs_reader(tbs_element.raw);
    asn1_element tbs_body;
    if (!tbs_reader.next(tbs_body) || tbs_body.tag != asn1_tag::sequence || !tbs_reader.enter(tbs_body)) {
        return {};
    }
    asn1_element element;
    if (!tbs_reader.next(element)) {
        return {};
    }
    if (element.tag_class == asn1_class::context && element.tag_number == 0) {
        der_reader version_reader(element.raw);
        asn1_element version_context;
        asn1_element version_element;
        if (!version_reader.next(version_context) || !version_reader.enter(version_context) ||
            !version_reader.next(version_element) || version_element.tag != asn1_tag::integer ||
            version_element.value.size() != 1 || version_element.value[0] != 0 || !version_reader.empty() ||
            !version_reader.leave() || !version_reader.empty()) {
            return {};
        }
        if (!tbs_reader.next(element)) {
            return {};
        }
    }
    if (element.tag_class != asn1_class::context || !element.constructed) {
        return {};
    }
    if (element.tag_number == 1) {
        // Name is a CHOICE type, so [1] is explicitly tagged and its content is the full Name DER.
        if (!element.constructed) {
            return {};
        }
        data.responder_type = ocsp_responder_id_type::by_name;
        data.responder_name_der.assign(element.value.begin(), element.value.end());
    } else if (element.tag_number == 2) {
        data.responder_type = ocsp_responder_id_type::by_key;
        if (element.constructed) {
            // Some encoders (including OpenSSL) emit [2] EXPLICIT around the KeyHash OCTET STRING.
            der_reader key_reader(element.value);
            asn1_element key_element;
            if (!key_reader.next(key_element) || key_element.tag != asn1_tag::octet_string || !key_reader.empty()) {
                return {};
            }
            data.responder_key_hash.assign(key_element.value.begin(), key_element.value.end());
        } else {
            data.responder_key_hash.assign(element.value.begin(), element.value.end());
        }
    } else {
        return {};
    }
    asn1_element produced_at_element;
    if (!tbs_reader.next(produced_at_element)) {
        return {};
    }
    const optional<system_clock::time_point> produced_at_time = parse_generalized_time(produced_at_element);
    if (!produced_at_time) {
        return {};
    }
    data.produced_at_time = *produced_at_time;
    asn1_element responses_sequence;
    if (!tbs_reader.next(responses_sequence) || responses_sequence.tag != asn1_tag::sequence) {
        return {};
    }
    der_reader responses_reader(responses_sequence.raw);
    asn1_element responses_body;
    if (!responses_reader.next(responses_body) || responses_body.tag != asn1_tag::sequence ||
        !responses_reader.enter(responses_body)) {
        return {};
    }
    asn1_element single_element;
    while (responses_reader.next(single_element)) {
        if (single_element.tag != asn1_tag::sequence || !responses_reader.enter(single_element)) {
            return {};
        }
        asn1_element cert_id_element;
        if (!responses_reader.next(cert_id_element) || cert_id_element.tag != asn1_tag::sequence) {
            return {};
        }
        ocsp_single_response single{};
        if (!parse_cert_id_element(cert_id_element, single.cert_id)) {
            return {};
        }
        asn1_element cert_status_element;
        if (!responses_reader.next(cert_status_element)) {
            return {};
        }
        if (cert_status_element.tag_class != asn1_class::context) {
            return {};
        }
        if (cert_status_element.tag_number == 0) {
            if (cert_status_element.constructed || !cert_status_element.value.empty()) {
                return {};
            }
            single.status = ocsp_certificate_status::good;
        } else if (cert_status_element.tag_number == 2) {
            if (cert_status_element.constructed || !cert_status_element.value.empty()) {
                return {};
            }
            single.status = ocsp_certificate_status::unknown;
        } else if (cert_status_element.tag_number == 1) {
            if (!cert_status_element.constructed) {
                return {};
            }
            der_reader revoked_reader(cert_status_element.value);
            asn1_element revocation_time_element;
            if (!revoked_reader.next(revocation_time_element)) {
                return {};
            }
            const optional<system_clock::time_point> revocation_time = parse_generalized_time(revocation_time_element);
            if (!revocation_time) {
                return {};
            }
            single.status = ocsp_certificate_status::revoked;
            single.revocation_time = *revocation_time;
            single.has_revocation_time = true;
            asn1_element reason_wrapper;
            if (revoked_reader.next(reason_wrapper)) {
                if (reason_wrapper.tag_class != asn1_class::context || reason_wrapper.tag_number != 0 ||
                    !reason_wrapper.constructed) {
                    return {};
                }
                der_reader reason_reader(reason_wrapper.raw);
                asn1_element reason_context;
                asn1_element reason_element;
                if (!reason_reader.next(reason_context) || !reason_reader.enter(reason_context) ||
                    !reason_reader.next(reason_element) || reason_element.tag != asn1_tag::enumerated ||
                    reason_element.value.size() != 1 || reason_element.value[0] > 10 || !reason_reader.empty() ||
                    !reason_reader.leave() || !reason_reader.empty() || !revoked_reader.empty()) {
                    return {};
                }
                single.has_revocation_reason = true;
                single.revocation_reason = reason_element.value[0];
            } else if (!revoked_reader.empty()) {
                return {};
            }
        } else {
            return {};
        }
        asn1_element this_update_element;
        if (!responses_reader.next(this_update_element)) {
            return {};
        }
        const optional<system_clock::time_point> this_update = parse_generalized_time(this_update_element);
        if (!this_update) {
            return {};
        }
        single.this_update = *this_update;
        asn1_element next_element;
        bool has_more = responses_reader.next(next_element);
        if (has_more && next_element.tag_class == asn1_class::context && next_element.tag_number == 0) {
            if (!next_element.constructed) {
                return {};
            }
            der_reader next_reader(next_element.raw);
            asn1_element next_context;
            asn1_element next_update_element;
            if (!next_reader.next(next_context) || !next_reader.enter(next_context) ||
                !next_reader.next(next_update_element) || !next_reader.empty() || !next_reader.leave() ||
                !next_reader.empty()) {
                return {};
            }
            const optional<system_clock::time_point> next_update = parse_generalized_time(next_update_element);
            if (!next_update || *next_update < single.this_update) {
                return {};
            }
            single.next_update = *next_update;
            single.has_next_update = true;
            has_more = responses_reader.next(next_element);
        }
        if (has_more && next_element.tag_class == asn1_class::context && next_element.tag_number == 1) {
            if (!next_element.constructed ||
                !parse_context_extensions(next_element, single.has_unknown_critical_extension, nullptr)) {
                return {};
            }
            has_more = responses_reader.next(next_element);
        }
        if (has_more) {
            return {};
        }
        if (!responses_reader.empty() || !responses_reader.leave()) {
            return {};
        }
        data.responses.push_back(move(single));
    }
    if (!responses_reader.leave() || !responses_reader.empty()) {
        return {};
    }
    asn1_element response_extensions;
    if (tbs_reader.next(response_extensions)) {
        if (response_extensions.tag_class != asn1_class::context || response_extensions.tag_number != 1 ||
            !response_extensions.constructed) {
            return {};
        }
        if (!parse_context_extensions(response_extensions, data.unknown_critical, &data.nonce)) {
            return {};
        }
        data.has_nonce = !data.nonce.empty();
    }
    if (!tbs_reader.empty() || !tbs_reader.leave()) {
        return {};
    }
    for (const ocsp_single_response& single: data.responses) {
        data.unknown_critical = data.unknown_critical || single.has_unknown_critical_extension;
    }
    return make_unique<impl>(move(data));
}

ocsp_response::ocsp_response() noexcept = default;

optional<ocsp_response> ocsp_response::parse(const_byte_view der) {
    unique_ptr<impl> data = parse_ocsp_response(der);
    if (!data) {
        return none;
    }
    ocsp_response result;
    result.impl_ = shared_ptr<const impl>(data.release());
    return result;
}

optional<ocsp_response> ocsp_response::parse_pem(const string_view pem) {
    const optional<pem_block> block = pem_decode(pem);
    if (!block || block->label != "OCSP RESPONSE") {
        return none;
    }
    return parse(block->der.view());
}

bool ocsp_response::is_valid() const noexcept { return impl_ != nullptr; }

bool ocsp_response::is_successful() const noexcept { return impl_ && impl_->successful; }

byte_vector ocsp_response::der() const { return impl_ ? impl_->der : byte_vector(); }

const_byte_view ocsp_response::raw() const noexcept { return impl_ ? impl_->der.view() : const_byte_view(); }

ocsp_response_status ocsp_response::status() const noexcept {
    return impl_ ? impl_->status : ocsp_response_status::unknown;
}

system_clock::time_point ocsp_response::produced_at() const {
    return impl_ ? impl_->produced_at_time : system_clock::time_point();
}

ocsp_responder_id_type ocsp_response::responder_id_type() const noexcept {
    return impl_ ? impl_->responder_type : ocsp_responder_id_type::by_name;
}

const_byte_view ocsp_response::responder_name() const noexcept {
    return impl_ ? impl_->responder_name_der.view() : const_byte_view();
}

const_byte_view ocsp_response::responder_key_hash() const noexcept {
    return impl_ ? impl_->responder_key_hash.view() : const_byte_view();
}

vector<ocsp_single_response> ocsp_response::responses() const {
    return impl_ ? impl_->responses : vector<ocsp_single_response>();
}

vector<x509_cert> ocsp_response::certificates() const { return impl_ ? impl_->certificates : vector<x509_cert>(); }

bool ocsp_response::has_unknown_critical_extension() const noexcept { return impl_ && impl_->unknown_critical; }

bool ocsp_response::has_contradictory_responses() const noexcept {
    if (!impl_) {
        return false;
    }
    for (size_t first = 0; first < impl_->responses.size(); ++first) {
        for (size_t second = first + 1; second < impl_->responses.size(); ++second) {
            if (impl_->responses[first].status != impl_->responses[second].status &&
                same_cert_id(impl_->responses[first].cert_id, impl_->responses[second].cert_id)) {
                return true;
            }
        }
    }
    return false;
}

optional<ocsp_single_response> ocsp_response::find_status(const x509_cert& certificate, const x509_cert& issuer) const {
    if (!impl_ || !impl_->successful || !certificate.is_valid() || !issuer.is_valid()) {
        return none;
    }
    if (has_contradictory_responses()) {
        return none;
    }
    byte_vector subject_name;
    byte_vector public_key_bits;
    if (!extract_subject_name(issuer, subject_name) || !extract_public_key_bits(issuer, public_key_bits)) {
        return none;
    }
    const string serial = certificate.serial_number();
    for (const ocsp_single_response& single: impl_->responses) {
        const byte_vector name_hash = inner::hash_digest(single.cert_id.hash_algorithm, subject_name.view());
        const byte_vector key_hash = inner::hash_digest(single.cert_id.hash_algorithm, public_key_bits.view());
        if (name_hash.empty() || key_hash.empty()) {
            continue;
        }
        if (certid_matches(single.cert_id, serial.view(), name_hash.view(), key_hash.view())) {
            return single;
        }
    }
    return none;
}

bool ocsp_response::responder_id_matches(const x509_cert& certificate) const {
    if (!impl_ || !certificate.is_valid()) {
        return false;
    }
    byte_vector subject;
    byte_vector key_bits;
    if (!extract_subject_name(certificate, subject) || !extract_public_key_bits(certificate, key_bits)) {
        return false;
    }
    if (impl_->responder_type == ocsp_responder_id_type::by_name) {
        return inner::bytes_equal(impl_->responder_name_der, subject.view());
    }
    const byte_vector key_hash = SHA1::hash(key_bits.view());
    return inner::bytes_equal(impl_->responder_key_hash, key_hash.view());
}

optional<x509_cert> ocsp_response::responder_certificate() const {
    if (!impl_) {
        return none;
    }
    for (const x509_cert& candidate: impl_->certificates) {
        if (responder_id_matches(candidate)) {
            return candidate;
        }
    }
    return none;
}

bool ocsp_response::verify_signature_with(const x509_cert& signer) const {
    if (!impl_ || !impl_->algorithm.valid || !signer.is_valid()) {
        return false;
    }
    const public_key key = signer.subject_public_key();
    if (!key.is_valid()) {
        return false;
    }
    return verify_signed_data(key, impl_->algorithm, impl_->tbs.view(), impl_->signature.view());
}

bool ocsp_response::verify_signature(const x509_cert& issuer) const {
    if (!impl_ || !impl_->successful || !impl_->algorithm.valid || !issuer.is_valid()) {
        return false;
    }
    if (responder_id_matches(issuer)) {
        return verify_signature_with(issuer);
    }
    // RFC 6960 section 4.2.2.2: a delegated responder certificate must be issued by the CA that
    // issued the certificate whose status is being checked and must carry id-kp-OCSPSigning.
    const optional<x509_cert> responder = responder_certificate();
    if (!responder) {
        return false;
    }
    if (!responder->issuer().equals(issuer.subject())) {
        return false;
    }
    if (!ocsp_responder_authorized(*responder)) {
        return false;
    }
    if (responder->has_unknown_critical_extension()) {
        return false;
    }
    const system_clock::time_point now = system_clock::now();
    if (now < responder->not_before() || now > responder->not_after()) {
        return false;
    }
    if (!responder->verify_signature(issuer)) {
        return false;
    }
    return verify_signature_with(*responder);
}

bool ocsp_response::verify_signature_with_trust(const x509_cert& issuer,
                                                const vector<x509_cert>& trusted_certificates) const {
    if (!impl_ || !impl_->successful || !impl_->algorithm.valid || !issuer.is_valid()) {
        return false;
    }
    if (verify_signature(issuer)) {
        return true;
    }
    const optional<x509_cert> responder = responder_certificate();
    if (!responder) {
        return false;
    }
    if (!ocsp_responder_authorized(*responder)) {
        return false;
    }
    if (responder->has_unknown_critical_extension()) {
        return false;
    }
    const system_clock::time_point now = system_clock::now();
    if (now < responder->not_before() || now > responder->not_after()) {
        return false;
    }
    if (!verify_signature_with(*responder)) {
        return false;
    }
    if (is_trusted_certificate(*responder, trusted_certificates)) {
        return true;
    }
    return chain_to_trust(*responder, trusted_certificates, impl_->certificates);
}

bool ocsp_response::verify_signature(const x509_cert& issuer, const vector<x509_cert>& trusted_certificates) const {
    return verify_signature_with_trust(issuer, trusted_certificates);
}

const_byte_view ocsp_response::nonce() const noexcept {
    return impl_ ? const_byte_view(impl_->nonce.data(), impl_->nonce.size()) : const_byte_view();
}

bool ocsp_response::has_nonce() const noexcept { return impl_ && impl_->has_nonce; }

ocsp_verify_result ocsp_response::verify_response(const ocsp_request& request, const x509_cert& issuer,
                                                  const bool require_nonce) const {
    return verify_response(request, issuer, vector<x509_cert>(), require_nonce);
}

ocsp_verify_result ocsp_response::verify_response(const ocsp_request& request, const x509_cert& issuer,
                                                  const vector<x509_cert>& trusted_certificates,
                                                  const bool require_nonce) const {
    ocsp_verify_result result;
    result.error = ocsp_verify_error::invalid_response;
    result.message = "invalid OCSP response";
    if (!impl_) {
        return result;
    }
    if (!impl_->successful) {
        result.error = ocsp_verify_error::not_successful;
        result.message = "OCSP response status is not successful";
        return result;
    }
    if (!request.is_valid()) {
        result.error = ocsp_verify_error::invalid_response;
        result.message = "invalid OCSP request";
        return result;
    }
    if (request.has_nonce()) {
        if (!impl_->has_nonce) {
            result.error = ocsp_verify_error::nonce_missing;
            result.message = "OCSP response does not carry the requested nonce";
            return result;
        }
        if (!inner::bytes_equal(impl_->nonce, request.nonce())) {
            result.error = ocsp_verify_error::nonce_mismatch;
            result.message = "OCSP response nonce does not match the request";
            return result;
        }
    } else if (require_nonce) {
        result.error = ocsp_verify_error::nonce_missing;
        result.message = "OCSP request does not carry a nonce";
        return result;
    } else if (impl_->has_nonce) {
        result.error = ocsp_verify_error::nonce_mismatch;
        result.message = "OCSP response carries an unsolicited nonce";
        return result;
    }
    bool signature_valid = verify_signature(issuer);
    if (!signature_valid) {
        const optional<x509_cert> responder = responder_certificate();
        if (responder && verify_signature_with(*responder)) {
            signature_valid = true;
        }
    }
    if (!signature_valid) {
        result.error = ocsp_verify_error::bad_signature;
        result.message = "OCSP response signature verification failed";
        return result;
    }
    if (verify_signature(issuer)) {
        return ocsp_verify_result{ocsp_verify_error::ok, "ok"};
    }
    if (!trusted_certificates.empty() && verify_signature(issuer, trusted_certificates)) {
        return ocsp_verify_result{ocsp_verify_error::ok, "ok"};
    }
    result.error = ocsp_verify_error::untrusted_responder;
    result.message = "OCSP responder certificate is not trusted";
    return result;
}


struct ocsp_request::impl {
    bool parsed{false};
    bool dirty{false};
    byte_vector der;
    vector<ocsp_cert_id> cert_ids;
    byte_vector nonce;
    bool has_nonce{false};
};

unique_ptr<ocsp_request::impl> ocsp_request::parse_request(const_byte_view der) {
    der_reader reader(der);
    asn1_element top;
    if (!reader.next(top) || top.tag != asn1_tag::sequence || !reader.empty() || !reader.enter(top)) {
        return {};
    }
    asn1_element tbs;
    asn1_element signature;
    if (!reader.next(tbs) || tbs.tag != asn1_tag::sequence) {
        return {};
    }
    if (!reader.empty()) {
        return {};
    }
    if (reader.next(signature)) {
        // Signed requests are structurally valid but their signature is not verified here.
        return {};
    }
    der_reader tbs_reader(tbs.raw);
    asn1_element body;
    if (!tbs_reader.next(body) || body.tag != asn1_tag::sequence || !tbs_reader.enter(body)) {
        return {};
    }
    unique_ptr<impl> data = make_unique<impl>();
    data->parsed = true;
    data->der.assign(der.begin(), der.end());
    asn1_element element;
    if (!tbs_reader.next(element)) {
        return {};
    }
    if (element.tag_class == asn1_class::context && element.tag_number == 0) {
        der_reader version_reader(element.raw);
        asn1_element version_context;
        asn1_element version_element;
        if (!version_reader.next(version_context) || !version_reader.enter(version_context) ||
            !version_reader.next(version_element) || version_element.tag != asn1_tag::integer ||
            version_element.value.size() != 1 || version_element.value[0] != 0 || !version_reader.empty() ||
            !version_reader.leave() || !version_reader.empty()) {
            return {};
        }
        if (!tbs_reader.next(element)) {
            return {};
        }
    }
    if (element.tag_class == asn1_class::context && element.tag_number == 1) {
        if (!element.constructed) {
            return {};
        }
        der_reader name_reader(element.value);
        asn1_element general_name;
        if (!name_reader.next(general_name) || !name_reader.empty()) {
            return {};
        }
        if (!tbs_reader.next(element)) {
            return {};
        }
    }
    if (element.tag != asn1_tag::sequence) {
        return {};
    }
    der_reader list_reader(element.raw);
    asn1_element request_list;
    if (!list_reader.next(request_list) || request_list.tag != asn1_tag::sequence || !list_reader.enter(request_list)) {
        return {};
    }
    asn1_element request_element;
    while (list_reader.next(request_element)) {
        if (request_element.tag != asn1_tag::sequence || !list_reader.enter(request_element)) {
            return {};
        }
        asn1_element cert_id_element;
        if (!list_reader.next(cert_id_element) || cert_id_element.tag != asn1_tag::sequence) {
            return {};
        }
        ocsp_cert_id cert_id;
        if (!parse_cert_id_element(cert_id_element, cert_id)) {
            return {};
        }
        data->cert_ids.push_back(cert_id);
        asn1_element single_extensions;
        if (list_reader.next(single_extensions)) {
            if (single_extensions.tag_class != asn1_class::context || single_extensions.tag_number != 0 ||
                !single_extensions.constructed) {
                return {};
            }
            bool unknown_critical = false;
            if (!parse_context_extensions(single_extensions, unknown_critical, nullptr)) {
                return {};
            }
        }
        if (!list_reader.empty() || !list_reader.leave()) {
            return {};
        }
    }
    if (!list_reader.leave() || !list_reader.empty()) {
        return {};
    }
    asn1_element request_extensions;
    if (tbs_reader.next(request_extensions)) {
        if (request_extensions.tag_class != asn1_class::context || request_extensions.tag_number != 2 ||
            !request_extensions.constructed) {
            return {};
        }
        bool unknown_critical = false;
        if (!parse_context_extensions(request_extensions, unknown_critical, &data->nonce)) {
            return {};
        }
        data->has_nonce = !data->nonce.empty();
        if (unknown_critical || tbs_reader.next(request_extensions)) {
            return {};
        }
    }
    if (!tbs_reader.leave() || !tbs_reader.empty() || data->cert_ids.empty()) {
        return {};
    }
    return data;
}

ocsp_request::ocsp_request() noexcept = default;

optional<ocsp_request> ocsp_request::create(const x509_cert& certificate, const x509_cert& issuer,
                                            const digest_algorithm hash) {
    if (!certificate.is_valid() || !issuer.is_valid()) {
        return none;
    }
    const size_t hash_length = digest_size(hash);
    if (hash_length == 0) {
        return none;
    }
    byte_vector subject;
    byte_vector key_bits;
    if (!extract_subject_name(issuer, subject) || !extract_public_key_bits(issuer, key_bits)) {
        return none;
    }
    ocsp_cert_id cert_id;
    cert_id.hash_algorithm = hash;
    cert_id.issuer_name_hash = inner::hash_digest(hash, subject.view());
    cert_id.issuer_key_hash = inner::hash_digest(hash, key_bits.view());
    if (cert_id.issuer_name_hash.size() != hash_length || cert_id.issuer_key_hash.size() != hash_length) {
        return none;
    }
    cert_id.serial_number = certificate.serial_number();
    if (cert_id.serial_number.empty()) {
        return none;
    }
    ocsp_request request;
    request.impl_ = shared_ptr<impl>(new impl());
    request.impl_->cert_ids.push_back(move(cert_id));
    request.impl_->dirty = true;
    return request;
}

optional<ocsp_request> ocsp_request::parse(const_byte_view der) {
    unique_ptr<impl> data = parse_request(der);
    if (!data) {
        return none;
    }
    ocsp_request request;
    request.impl_ = shared_ptr<impl>(data.release());
    return request;
}

optional<ocsp_request> ocsp_request::parse_pem(const string_view pem) {
    const optional<pem_block> block = pem_decode(pem);
    if (!block || block->label != "OCSP REQUEST") {
        return none;
    }
    return parse(block->der.view());
}

bool ocsp_request::is_valid() const noexcept { return impl_ && !impl_->cert_ids.empty(); }

byte_vector ocsp_request::encode_request(const impl& data) { return encode_ocsp_request(data.cert_ids, data.nonce); }

byte_vector ocsp_request::der() const {
    if (!impl_) {
        return {};
    }
    if (impl_->parsed && !impl_->dirty) {
        return impl_->der;
    }
    return encode_request(*impl_);
}

vector<ocsp_cert_id> ocsp_request::cert_ids() const { return impl_ ? impl_->cert_ids : vector<ocsp_cert_id>(); }

const_byte_view ocsp_request::nonce() const noexcept {
    if (!impl_) {
        return const_byte_view();
    }
    return const_byte_view(impl_->nonce.data(), impl_->nonce.size());
}

bool ocsp_request::has_nonce() const noexcept { return impl_ && impl_->has_nonce; }

bool ocsp_request::set_nonce(const const_byte_view nonce) {
    if (!impl_ || nonce.empty() || nonce.size() > 64) {
        return false;
    }
    impl_->nonce.assign(nonce.begin(), nonce.end());
    impl_->has_nonce = true;
    impl_->dirty = true;
    return true;
}

bool ocsp_single_response::is_time_valid(const system_clock::time_point now) const noexcept {
    if (now < this_update) {
        return false;
    }
    return !has_next_update || now <= next_update;
}

NEFORCE_END_NAMESPACE__
