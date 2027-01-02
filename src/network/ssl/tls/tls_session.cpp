#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/utility/byte_size.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t max_session_id = 32;
    constexpr size_t max_session_secret = 64;
    constexpr size_t max_session_ticket = 65535;
    constexpr size_t checksum_size = 16;
    constexpr uint8_t session_format_version = 3;
    constexpr size_t client_certificate_fingerprint_size = 32;
    constexpr auto max_peer_certificate_count = 32_B;
    constexpr auto max_peer_certificate_size = 1_MB;
    constexpr auto max_peer_certificate_total = 16_MB;

    bool valid_version(const tls_version version) noexcept {
        return version == tls_version::tls_1_2 || version == tls_version::tls_1_3;
    }

    bool valid_suite(const tls_cipher_suite suite) noexcept { return cipher_traits(suite).key_length != 0; }

    const vector<byte_vector> empty_peer_certificates;
} // namespace


struct tls_session::data {
    tls_version version;
    tls_cipher_suite suite;
    byte_vector id;
    byte_vector secret;
    byte_vector ticket;
    system_clock::time_point created;
    seconds lifetime;
    bool extended_master_secret{false};
    milliseconds age_add{0};
    byte_vector client_certificate_fingerprint;
    vector<byte_vector> peer_certificates;
    bool has_verification{false};
    string verification_identity;
    bool verification_verify_peer{false};
    bool verification_ocsp_stapling{false};
    bool verification_require_ocsp_stapling{false};
    size_t verification_depth{0};
    ssl_revocation_policy revocation_policy{ssl_revocation_policy::required};
};

tls_session::tls_session() noexcept = default;

tls_session::tls_session(shared_ptr<const data> value) noexcept :
data_(move(value)) {}

optional<tls_session> tls_session::create(const tls_version version, const tls_cipher_suite suite,
                                          const const_byte_view id, const const_byte_view secret,
                                          const const_byte_view ticket, const system_clock::time_point created,
                                          const seconds lifetime, const bool extended_master_secret,
                                          const milliseconds age_add,
                                          const const_byte_view client_certificate_fingerprint) {
    if (!valid_version(version) || !valid_suite(suite) || cipher_traits(suite).version != version) {
        return none;
    }
    if (id.size() > max_session_id || secret.empty() || secret.size() > max_session_secret ||
        ticket.size() > max_session_ticket) {
        return none;
    }
    if (!client_certificate_fingerprint.empty() &&
        client_certificate_fingerprint.size() != client_certificate_fingerprint_size) {
        return none;
    }
    if (lifetime.count() <= 0 || lifetime.count() > 0xFFFFFFFFLL) {
        return none;
    }
    shared_ptr<data> value(new data);
    value->version = version;
    value->suite = suite;
    value->id.assign(id.data(), id.data() + id.size());
    value->secret.assign(secret.data(), secret.data() + secret.size());
    value->ticket.assign(ticket.data(), ticket.data() + ticket.size());
    value->created = created;
    value->lifetime = lifetime;
    value->extended_master_secret = extended_master_secret;
    value->age_add = age_add;
    value->client_certificate_fingerprint.assign(client_certificate_fingerprint.data(),
                                                 client_certificate_fingerprint.data() +
                                                         client_certificate_fingerprint.size());
    return tls_session(shared_ptr<const data>(move(value)));
}

bool tls_session::is_valid() const noexcept { return data_ != nullptr; }

bool tls_session::resumable() const noexcept { return data_ != nullptr && system_clock::now() < expires(); }

tls_version tls_session::version() const { return data_ != nullptr ? data_->version : tls_version::tls_1_2; }

tls_cipher_suite tls_session::cipher_suite() const {
    return data_ != nullptr ? data_->suite : tls_cipher_suite::tls_aes_128_gcm_sha256;
}

const_byte_view tls_session::id() const noexcept { return data_ != nullptr ? data_->id.view() : const_byte_view(); }

const_byte_view tls_session::secret() const noexcept {
    return data_ != nullptr ? data_->secret.view() : const_byte_view();
}

const_byte_view tls_session::ticket() const noexcept {
    return data_ != nullptr ? data_->ticket.view() : const_byte_view();
}

bool tls_session::extended_master_secret() const noexcept { return data_ != nullptr && data_->extended_master_secret; }

milliseconds tls_session::age_add() const noexcept { return data_ != nullptr ? data_->age_add : 0; }

const_byte_view tls_session::client_certificate_fingerprint() const noexcept {
    return data_ != nullptr ? const_byte_view(data_->client_certificate_fingerprint.data(),
                                              data_->client_certificate_fingerprint.size())
                            : const_byte_view();
}

const vector<byte_vector>& tls_session::peer_certificates() const noexcept {
    return data_ != nullptr ? data_->peer_certificates : empty_peer_certificates;
}

tls_session tls_session::with_peer_certificates(const vector<byte_vector>& certificates) const {
    if (data_ == nullptr || certificates.size() > max_peer_certificate_count) {
        return tls_session();
    }
    size_t total = 0;
    for (const byte_vector& certificate: certificates) {
        if (certificate.empty() || certificate.size() > max_peer_certificate_size ||
            certificate.size() > max_peer_certificate_total - total) {
            return tls_session();
        }
        const optional<x509_cert> parsed = x509_cert::parse(const_byte_view(certificate.data(), certificate.size()));
        if (!parsed) {
            return tls_session();
        }
        total += certificate.size();
    }
    shared_ptr<data> value(new data(*data_));
    value->peer_certificates = certificates;
    return tls_session(shared_ptr<const data>(move(value)));
}

optional<tls_session_verification> tls_session::verification() const {
    if (data_ == nullptr || !data_->has_verification) {
        return none;
    }
    tls_session_verification value;
    value.identity = data_->verification_identity;
    value.verify_peer = data_->verification_verify_peer;
    value.ocsp_stapling = data_->verification_ocsp_stapling;
    value.require_ocsp_stapling = data_->verification_require_ocsp_stapling;
    value.verify_depth = data_->verification_depth;
    value.revocation_policy = data_->revocation_policy;
    return value;
}

tls_session tls_session::with_verification(const tls_session_verification& value) const {
    if (data_ == nullptr || value.identity.size() > 255 || value.verify_depth > 0xFFFFFFFFULL) {
        return tls_session();
    }
    if (value.revocation_policy != ssl_revocation_policy::best_effort &&
        value.revocation_policy != ssl_revocation_policy::strict &&
        value.revocation_policy != ssl_revocation_policy::required) {
        return tls_session();
    }
    shared_ptr<data> copy(new data(*data_));
    copy->has_verification = true;
    copy->verification_identity = value.identity;
    copy->verification_verify_peer = value.verify_peer;
    copy->verification_ocsp_stapling = value.ocsp_stapling;
    copy->verification_require_ocsp_stapling = value.require_ocsp_stapling;
    copy->verification_depth = value.verify_depth;
    copy->revocation_policy = value.revocation_policy;
    return tls_session(shared_ptr<const data>(move(copy)));
}

system_clock::time_point tls_session::created() const {
    return data_ != nullptr ? data_->created : system_clock::time_point();
}
seconds tls_session::lifetime() const { return data_ != nullptr ? data_->lifetime : seconds(0); }

system_clock::time_point tls_session::expires() const {
    if (data_ == nullptr) {
        return system_clock::time_point();
    }
    return data_->created + time_cast<system_clock::duration>(data_->lifetime);
}

byte_vector tls_session::serialize() const {
    if (data_ == nullptr) {
        return {};
    }
    byte_writer writer;
    const uint8_t format =
            data_->has_verification ? 5 : (data_->peer_certificates.empty() ? session_format_version : 4);
    writer.write_u8(format);
    writer.write_be16(static_cast<uint16_t>(data_->version));
    writer.write_be16(static_cast<uint16_t>(data_->suite));
    const seconds created = system_clock::to_seconds(data_->created);
    writer.write_be64(created.count() > 0 ? created.count() : 0);
    writer.write_be32(static_cast<uint32_t>(data_->lifetime.count()));
    writer.write_u8(static_cast<uint8_t>(data_->id.size()));
    writer.write_bytes(data_->id);
    writer.write_be16(static_cast<uint16_t>(data_->secret.size()));
    writer.write_bytes(data_->secret);
    writer.write_be16(static_cast<uint16_t>(data_->ticket.size()));
    writer.write_bytes(data_->ticket);
    writer.write_u8(data_->extended_master_secret ? 1 : 0);
    writer.write_be32(data_->age_add.count());
    writer.write_u8(static_cast<uint8_t>(data_->client_certificate_fingerprint.size()));
    writer.write_bytes(data_->client_certificate_fingerprint.view());
    if (format >= 4) {
        writer.write_u8(static_cast<uint8_t>(data_->peer_certificates.size()));
        for (const byte_vector& certificate: data_->peer_certificates) {
            writer.write_be32(static_cast<uint32_t>(certificate.size()));
            writer.write_bytes(certificate.view());
        }
    }
    if (format >= 5) {
        writer.write_u8(static_cast<uint8_t>(data_->verification_identity.size()));
        writer.write_bytes(const_byte_view(reinterpret_cast<const byte_t*>(data_->verification_identity.data()),
                                           data_->verification_identity.size()));
        uint8_t flags = 0;
        if (data_->verification_verify_peer) {
            flags |= 0x01U;
        }
        if (data_->verification_ocsp_stapling) {
            flags |= 0x02U;
        }
        if (data_->verification_require_ocsp_stapling) {
            flags |= 0x04U;
        }
        writer.write_u8(flags);
        writer.write_u8(static_cast<uint8_t>(data_->revocation_policy));
        writer.write_be32(static_cast<uint32_t>(data_->verification_depth));
    }

    const byte_vector digest = SHA256::hash(writer.view());
    writer.write_bytes(digest.data(), checksum_size);
    return move(writer.buffer());
}

optional<tls_session> tls_session::deserialize(const const_byte_view data) {
    constexpr size_t minimum_size = 1 + 2 + 2 + 8 + 4 + 1 + 2 + 2 + checksum_size;
    if (data.size() < minimum_size) {
        return none;
    }
    const size_t body_size = data.size() - checksum_size;
    const byte_vector digest = SHA256::hash(const_byte_view(data.data(), body_size));
    byte_t difference = 0;
    for (size_t index = 0; index < checksum_size; ++index) {
        difference = static_cast<byte_t>(difference | (digest[index] ^ data[body_size + index]));
    }
    if (difference != 0) {
        return none;
    }

    byte_reader reader(data.data(), body_size);
    const optional<uint8_t> format = reader.read_u8();
    if (!format ||
        (*format != 1 && *format != 2 && *format != session_format_version && *format != 4 && *format != 5)) {
        return none;
    }
    const bool has_ems_field = *format >= 2;
    const optional<uint16_t> version_raw = reader.read_be16();
    const optional<uint16_t> suite_raw = reader.read_be16();
    if (!version_raw || !suite_raw) {
        return none;
    }
    const auto version = static_cast<tls_version>(*version_raw);
    const auto suite = static_cast<tls_cipher_suite>(*suite_raw);
    if (!valid_version(version) || !valid_suite(suite) || cipher_traits(suite).version != version) {
        return none;
    }
    const optional<uint64_t> created_raw = reader.read_be64();
    const optional<uint32_t> lifetime_raw = reader.read_be32();
    if (!created_raw || !lifetime_raw || *created_raw > 0x7FFFFFFFFFFFFFFFULL || *lifetime_raw == 0) {
        return none;
    }
    const seconds created(static_cast<int64_t>(*created_raw));
    const seconds lifetime(static_cast<int64_t>(*lifetime_raw));
    const optional<uint8_t> id_length = reader.read_u8();
    if (!id_length || *id_length > max_session_id) {
        return none;
    }
    const optional<const_byte_view> id = reader.read_bytes(*id_length);
    const optional<uint16_t> secret_length = reader.read_be16();
    if (!id || !secret_length || *secret_length == 0 || *secret_length > max_session_secret) {
        return none;
    }
    const optional<const_byte_view> secret = reader.read_bytes(*secret_length);
    const optional<uint16_t> ticket_length = reader.read_be16();
    if (!secret || !ticket_length) {
        return none;
    }
    const optional<const_byte_view> ticket = reader.read_bytes(*ticket_length);
    if (!ticket) {
        return none;
    }
    bool extended_master_secret = false;
    if (has_ems_field) {
        const optional<uint8_t> ems = reader.read_u8();
        if (!ems) {
            return none;
        }
        extended_master_secret = *ems != 0;
    }
    uint32_t age_add = 0;
    const_byte_view fingerprint{};
    if (*format >= 3) {
        const optional<uint32_t> stored_age_add = reader.read_be32();
        const optional<uint8_t> fingerprint_length = reader.read_u8();
        if (!stored_age_add || !fingerprint_length ||
            (*fingerprint_length != 0 && *fingerprint_length != client_certificate_fingerprint_size)) {
            return none;
        }
        const optional<const_byte_view> stored_fingerprint = reader.read_bytes(*fingerprint_length);
        if (!stored_fingerprint) {
            return none;
        }
        age_add = *stored_age_add;
        fingerprint = *stored_fingerprint;
    }
    vector<byte_vector> peer_certificates;
    bool has_verification = false;
    tls_session_verification verification;
    if (*format >= 4) {
        const optional<uint8_t> certificate_count = reader.read_u8();
        if (!certificate_count || *certificate_count > max_peer_certificate_count ||
            (*format == 4 && *certificate_count == 0)) {
            return none;
        }
        size_t total = 0;
        peer_certificates.reserve(*certificate_count);
        for (uint8_t index = 0; index < *certificate_count; ++index) {
            const optional<uint32_t> certificate_length = reader.read_be32();
            if (!certificate_length || *certificate_length == 0 || *certificate_length > max_peer_certificate_size ||
                *certificate_length > max_peer_certificate_total - total) {
                return none;
            }
            const optional<const_byte_view> certificate = reader.read_bytes(*certificate_length);
            if (!certificate) {
                return none;
            }
            total += *certificate_length;
            peer_certificates.emplace_back(certificate->data(), certificate->data() + certificate->size());
        }
    }
    if (*format >= 5) {
        const optional<uint8_t> identity_length = reader.read_u8();
        if (!identity_length || *identity_length > 255) {
            return none;
        }
        const optional<const_byte_view> identity = reader.read_bytes(*identity_length);
        if (!identity) {
            return none;
        }
        const optional<uint8_t> flags = reader.read_u8();
        const optional<uint8_t> policy_raw = reader.read_u8();
        const optional<uint32_t> depth = reader.read_be32();
        if (!flags || !policy_raw || !depth || (*flags & ~0x07U) != 0 ||
            *policy_raw > static_cast<uint8_t>(ssl_revocation_policy::required)) {
            return none;
        }
        has_verification = true;
        verification.identity = string(reinterpret_cast<const char*>(identity->data()), identity->size());
        verification.verify_peer = (*flags & 0x01U) != 0;
        verification.ocsp_stapling = (*flags & 0x02U) != 0;
        verification.require_ocsp_stapling = (*flags & 0x04U) != 0;
        verification.verify_depth = *depth;
        verification.revocation_policy = static_cast<ssl_revocation_policy>(*policy_raw);
    }
    if (!reader.exhausted()) {
        return none;
    }
    optional<tls_session> session = create(version, suite, *id, *secret, *ticket, system_clock::from_seconds(created),
                                           lifetime, extended_master_secret, age_add, fingerprint);
    if (!session) {
        return none;
    }
    if (!peer_certificates.empty()) {
        tls_session with_chain = session->with_peer_certificates(peer_certificates);
        if (!with_chain.is_valid()) {
            return none;
        }
        session = with_chain;
    }
    if (has_verification) {
        tls_session with_verification = session->with_verification(verification);
        if (!with_verification.is_valid()) {
            return none;
        }
        session = with_verification;
    }
    return session;
}

NEFORCE_END_NAMESPACE__
