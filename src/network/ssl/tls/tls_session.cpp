#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t max_session_id = 32;
    constexpr size_t max_session_secret = 64;
    constexpr size_t max_session_ticket = 65535;
    constexpr size_t checksum_size = 16;
    constexpr uint8_t session_format_version = 3;
    constexpr size_t client_certificate_fingerprint_size = 32;

    bool valid_version(const tls_version version) noexcept {
        return version == tls_version::tls_1_2 || version == tls_version::tls_1_3;
    }

    bool valid_suite(const tls_cipher_suite suite) noexcept { return cipher_traits(suite).key_length != 0; }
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
    uint32_t age_add{0};
    byte_vector client_certificate_fingerprint;
};

tls_session::tls_session() noexcept = default;

tls_session::tls_session(shared_ptr<const data> value) noexcept :
data_(move(value)) {}

optional<tls_session> tls_session::create(const tls_version version, const tls_cipher_suite suite,
                                          const const_byte_view id, const const_byte_view secret,
                                          const const_byte_view ticket, const system_clock::time_point created,
                                          const seconds lifetime, const bool extended_master_secret,
                                          const uint32_t age_add,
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
    shared_ptr<data> value(new data{});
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
const_byte_view tls_session::id() const noexcept {
    return data_ != nullptr ? const_byte_view(data_->id.data(), data_->id.size()) : const_byte_view();
}
const_byte_view tls_session::secret() const noexcept {
    return data_ != nullptr ? const_byte_view(data_->secret.data(), data_->secret.size()) : const_byte_view();
}
const_byte_view tls_session::ticket() const noexcept {
    return data_ != nullptr ? const_byte_view(data_->ticket.data(), data_->ticket.size()) : const_byte_view();
}
bool tls_session::extended_master_secret() const noexcept { return data_ != nullptr && data_->extended_master_secret; }
uint32_t tls_session::age_add() const noexcept { return data_ != nullptr ? data_->age_add : 0; }
const_byte_view tls_session::client_certificate_fingerprint() const noexcept {
    return data_ != nullptr ? const_byte_view(data_->client_certificate_fingerprint.data(),
                                              data_->client_certificate_fingerprint.size())
                            : const_byte_view();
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
    writer.write_u8(session_format_version);
    writer.write_be16(static_cast<uint16_t>(data_->version));
    writer.write_be16(static_cast<uint16_t>(data_->suite));
    const int64_t created_seconds = system_clock::to_seconds(data_->created).count();
    writer.write_be64(created_seconds > 0 ? static_cast<uint64_t>(created_seconds) : 0);
    writer.write_be32(static_cast<uint32_t>(data_->lifetime.count()));
    writer.write_u8(static_cast<uint8_t>(data_->id.size()));
    writer.write_bytes(data_->id);
    writer.write_be16(static_cast<uint16_t>(data_->secret.size()));
    writer.write_bytes(data_->secret);
    writer.write_be16(static_cast<uint16_t>(data_->ticket.size()));
    writer.write_bytes(data_->ticket);
    writer.write_u8(data_->extended_master_secret ? 1 : 0);
    writer.write_be32(data_->age_add);
    writer.write_u8(static_cast<uint8_t>(data_->client_certificate_fingerprint.size()));
    writer.write_bytes(data_->client_certificate_fingerprint.view());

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
    if (!format || (*format != 1 && *format != 2 && *format != session_format_version)) {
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
    const optional<uint64_t> created_seconds = reader.read_be64();
    const optional<uint32_t> lifetime_seconds = reader.read_be32();
    if (!created_seconds || !lifetime_seconds || *created_seconds > static_cast<uint64_t>(0x7FFFFFFFFFFFFFFFLL) ||
        *lifetime_seconds == 0) {
        return none;
    }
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
    if (!reader.exhausted()) {
        return none;
    }
    return create(version, suite, *id, *secret, *ticket,
                  system_clock::from_seconds(seconds(static_cast<int64_t>(*created_seconds))),
                  seconds(static_cast<int64_t>(*lifetime_seconds)), extended_master_secret, age_add, fingerprint);
}

NEFORCE_END_NAMESPACE__
