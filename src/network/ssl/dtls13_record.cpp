#include <NeForce/core/encrypt/aes128.hpp>
#include <NeForce/core/encrypt/aes256.hpp>
#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include "dtls13_record.hpp"
#include "ssl_internal.hpp"
#include "tls_crypto.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    using inner::hash_for_suite;

    constexpr size_t dtls13_iv_size = 12;

    size_t key_size_for_suite(const tls_cipher_suite suite) noexcept {
        return suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 32 : 16;
    }

    bool supported_suite(const tls_cipher_suite suite) noexcept {
        return suite == tls_cipher_suite::tls_aes_128_gcm_sha256 || suite == tls_cipher_suite::tls_aes_256_gcm_sha384;
    }

    byte_vector make_nonce(const byte_vector& iv, const uint64_t sequence) {
        byte_vector nonce = iv;
        if (nonce.size() != dtls13_iv_size) {
            return {};
        }
        for (size_t index = 0; index < 8; ++index) {
            nonce[dtls13_iv_size - 8 + index] =
                    static_cast<byte_t>(nonce[dtls13_iv_size - 8 + index] ^ ((sequence >> (56 - 8 * index)) & 0xFFU));
        }
        return nonce;
    }
} // namespace


byte_vector dtls13_seal_plaintext(const tls_content_type type, const uint16_t epoch, const uint64_t sequence,
                                  const const_byte_view payload) {
    byte_vector out;
    out.reserve(13 + payload.size());
    byte_writer writer(out);
    writer.write_u8(static_cast<uint8_t>(type));
    writer.write_be16(dtls13_legacy_version);
    writer.write_be16(epoch);
    writer.write_be48(sequence);
    writer.write_be16(static_cast<uint16_t>(payload.size()));
    writer.write_bytes(payload);
    return out;
}

optional<size_t> dtls13_open_plaintext(const const_byte_view datagram, size_t& consumed, tls_content_type& type,
                                       uint16_t& epoch, uint64_t& sequence, byte_vector& payload) {
    if (datagram.size() < 13) {
        return none;
    }
    byte_reader reader(datagram);
    const optional<uint8_t> type_value = reader.read_u8();
    const optional<uint16_t> version = reader.read_be16();
    const optional<uint16_t> epoch_value = reader.read_be16();
    const optional<uint64_t> sequence_value = reader.read_be48();
    const optional<uint16_t> length_value = reader.read_be16();
    if (!type_value || !version || !epoch_value || !sequence_value || !length_value) {
        return none;
    }
    if (datagram.size() < 13 + *length_value) {
        return none;
    }
    const optional<const_byte_view> body = reader.read_bytes(*length_value);
    if (!body) {
        return none;
    }
    type = static_cast<tls_content_type>(*type_value);
    epoch = *epoch_value;
    sequence = *sequence_value;
    payload.assign(*body);
    consumed = 13 + *length_value;
    return consumed;
}

void dtls13_record_layer::init(const uint64_t epoch, const tls_cipher_suite suite, const const_byte_view traffic_secret,
                               const const_byte_view key, const const_byte_view iv) {
    epoch_ = epoch;
    initialized_ = true;
    suite_ = suite;
    traffic_secret_.assign(traffic_secret);
    key_.assign(key);
    iv_.assign(iv);
    sn_key_ = tls_hkdf_expand_label(hash_for_suite(suite), traffic_secret, "sn", const_byte_view(),
                                    key_size_for_suite(suite));
    sequence_ = 0;
    highest_ = 0;
    received_any_ = false;
    replay_.reset();
}

bool dtls13_record_layer::rekey(const const_byte_view traffic_secret) {
    if (!initialized_ || !supported_suite(suite_)) {
        return false;
    }
    const tls_hash hash = hash_for_suite(suite_);
    const size_t key_length = key_size_for_suite(suite_);
    if (traffic_secret.size() != tls_hash_size(hash)) {
        return false;
    }
    const byte_vector key = tls_hkdf_expand_label(hash, traffic_secret, "key", const_byte_view(), key_length);
    const byte_vector iv = tls_hkdf_expand_label(hash, traffic_secret, "iv", const_byte_view(), dtls13_iv_size);
    const byte_vector sn_key = tls_hkdf_expand_label(hash, traffic_secret, "sn", const_byte_view(), key_length);
    if (key.size() != key_length || iv.size() != dtls13_iv_size || sn_key.size() != key_length) {
        return false;
    }
    traffic_secret_.assign(traffic_secret);
    key_ = key;
    iv_ = iv;
    sn_key_ = sn_key;
    return true;
}

byte_vector dtls13_update_traffic_secret(const tls_cipher_suite suite, const const_byte_view traffic_secret) {
    if (!supported_suite(suite)) {
        return {};
    }
    const tls_hash hash = hash_for_suite(suite);
    const size_t hash_length = tls_hash_size(hash);
    if (traffic_secret.size() != hash_length) {
        return {};
    }
    return tls_hkdf_expand_label(hash, traffic_secret, "traffic upd", const_byte_view(), hash_length);
}

bool dtls13_parse_key_update(const const_byte_view body, uint8_t& request_update) {
    if (body.size() != 1 || (body[0] != 0 && body[0] != 1)) {
        return false;
    }
    request_update = body[0];
    return true;
}

void dtls13_record_layer::reset() noexcept {
    sequence_ = 0;
    highest_ = 0;
    received_any_ = false;
    replay_.reset();
}

uint64_t dtls13_record_layer::epoch() const noexcept { return epoch_; }

uint64_t dtls13_record_layer::next_sequence() const noexcept { return sequence_; }

byte_vector dtls13_record_layer::mask_for(const const_byte_view sample) const {
    if (!initialized_ || !supported_suite(suite_) || sample.size() < 16 || sn_key_.empty()) {
        return {};
    }
    const byte_vector block(sample.data(), sample.data() + 16);
    if (sn_key_.size() == 16) {
        return AES128::encrypt_ecb(block.view(), sn_key_.view());
    }
    if (sn_key_.size() == 32) {
        return AES256::encrypt_ecb(block.view(), sn_key_.view());
    }
    return {};
}

optional<size_t> dtls13_record_layer::parse_header(const const_byte_view datagram,
                                                   dtls13_unified_header& header) const {
    if (datagram.size() < dtls13_header_min_size) {
        return none;
    }
    header.flags = datagram[0];
    if ((header.flags & 0xE0U) != 0x20U) {
        return none;
    }
    if ((header.flags & 0x10U) != 0) {
        return none;
    }
    header.sequence_16 = (header.flags & 0x08U) != 0;
    header.has_length = (header.flags & 0x04U) != 0;
    const auto epoch_low = static_cast<uint8_t>(header.flags & 0x03U);
    if ((epoch_ & 0x03U) != epoch_low) {
        return none;
    }
    header.epoch = epoch_;
    const size_t sequence_size = header.sequence_16 ? 2 : 1;
    size_t position = 1;
    if (datagram.size() < position + sequence_size) {
        return none;
    }
    header.sequence = 0;
    for (size_t index = 0; index < sequence_size; ++index) {
        header.sequence = (header.sequence << 8) | datagram[position + index];
    }
    position += sequence_size;
    if (header.has_length) {
        if (datagram.size() < position + 2) {
            return none;
        }
        header.length = static_cast<uint16_t>((datagram[position] << 8) | datagram[position + 1]);
        position += 2;
    } else {
        header.length = static_cast<uint16_t>(datagram.size() - position);
    }
    header.header_size = position;
    return position;
}

byte_vector dtls13_record_layer::seal(const tls_content_type inner_type, const const_byte_view content) {
    if (!initialized_ || !supported_suite(suite_) || content.size() > dtls13_max_plaintext) {
        return {};
    }
    byte_vector inner(content);
    inner.push_back(static_cast<byte_t>(inner_type));
    const uint64_t sequence = sequence_++;
    constexpr uint16_t mask_bits = 16;
    const uint64_t seq_truncated = sequence & ((1ULL << mask_bits) - 1);
    byte_vector header;
    byte_writer header_writer(header);
    header_writer.write_u8(static_cast<uint8_t>(0x20U | 0x08U | 0x04U | (epoch_ & 0x03U)));
    header_writer.write_be16(static_cast<uint16_t>(seq_truncated));
    header_writer.write_be16(static_cast<uint16_t>(inner.size() + dtls13_tag_size));
    const byte_vector nonce = make_nonce(iv_, sequence);
    if (nonce.empty()) {
        return {};
    }
    const aes_key_size key_size = key_.size() == 16 ? aes_key_size::bits_128 : aes_key_size::bits_256;
    aes_gcm cipher(key_size, key_.view());
    if (!cipher.is_valid()) {
        return {};
    }
    byte_vector tag(dtls13_tag_size);
    byte_vector ciphertext;
    try {
        ciphertext = cipher.encrypt(inner.view(), nonce.view(), header.view(), tag.data(), tag.size());
    } catch (...) {
        return {};
    }
    ciphertext.insert(ciphertext.end(), tag);
    const byte_vector mask = mask_for(ciphertext.view());
    if (mask.size() < 2) {
        return {};
    }
    byte_vector record = header;
    record[1] = static_cast<byte_t>(record[1] ^ mask[0]);
    record[2] = static_cast<byte_t>(record[2] ^ mask[1]);
    record.insert(record.end(), ciphertext);
    return record;
}

optional<byte_vector> dtls13_record_layer::open(const const_byte_view datagram, size_t& consumed,
                                                tls_content_type& inner_type, uint64_t* record_number) {
    consumed = 0;
    if (!initialized_ || !supported_suite(suite_)) {
        return none;
    }
    dtls13_unified_header header;
    const optional<size_t> parsed = parse_header(datagram, header);
    if (!parsed) {
        return none;
    }
    if (datagram.size() < header.header_size + header.length || header.length < dtls13_tag_size) {
        return none;
    }
    const const_byte_view ciphertext(datagram.data() + header.header_size, header.length);
    const byte_vector mask = mask_for(ciphertext);
    if (mask.size() < 2) {
        return none;
    }
    const size_t sequence_size = header.sequence_16 ? 2 : 1;
    byte_vector unmasked_header(datagram.data(), datagram.data() + header.header_size);
    uint64_t partial = 0;
    for (size_t index = 0; index < sequence_size; ++index) {
        const auto value = static_cast<byte_t>(unmasked_header[1 + index] ^ mask[index]);
        unmasked_header[1 + index] = value;
        partial = (partial << 8) | value;
    }
    const uint64_t mask_bits = sequence_size == 2 ? 16 : 8;
    const uint64_t modulus = 1ULL << mask_bits;
    const uint64_t expected = received_any_ ? highest_ + 1 : 0;
    uint64_t sequence = (expected & ~(modulus - 1)) | partial;
    if (received_any_) {
        const int64_t difference = static_cast<int64_t>(sequence) - static_cast<int64_t>(expected);
        if (difference < -static_cast<int64_t>(modulus / 2)) {
            sequence += modulus;
        } else if (difference > static_cast<int64_t>(modulus / 2)) {
            sequence -= modulus;
        }
    }
    const byte_vector nonce = make_nonce(iv_, sequence);
    if (nonce.empty()) {
        return none;
    }
    const const_byte_view body(ciphertext.data(), ciphertext.size() - dtls13_tag_size);
    const const_byte_view tag(ciphertext.data() + ciphertext.size() - dtls13_tag_size, dtls13_tag_size);
    const aes_key_size key_size = key_.size() == 16 ? aes_key_size::bits_128 : aes_key_size::bits_256;
    aes_gcm cipher(key_size, key_.view());
    if (!cipher.is_valid()) {
        return none;
    }
    optional<byte_vector> inner;
    try {
        inner = cipher.decrypt(body, nonce.view(), unmasked_header.view(), tag);
    } catch (...) {
        return none;
    }
    if (!inner) {
        return none;
    }
    size_t end = inner->size();
    while (end > 0 && (*inner)[end - 1] == 0) {
        --end;
    }
    if (end == 0) {
        return none;
    }
    const auto type = static_cast<tls_content_type>((*inner)[end - 1]);
    const_byte_view payload(inner->data(), end - 1);
    if (!replay_.accepts(sequence)) {
        return none;
    }
    highest_ = received_any_ && sequence < highest_ ? highest_ : sequence;
    received_any_ = true;
    consumed = header.header_size + header.length;
    inner_type = type;
    if (record_number != nullptr) {
        *record_number = sequence;
    }
    return payload;
}

byte_vector dtls13_record_layer::serialize_ack(const vector<dtls13_record_number>& numbers) {
    byte_vector body;
    body.reserve(2 + numbers.size() * 16);
    byte_writer writer(body);
    writer.write_be16(static_cast<uint16_t>(numbers.size() * 16));
    for (const dtls13_record_number& number: numbers) {
        writer.write_be64(number.epoch);
        writer.write_be64(number.sequence);
    }
    return body;
}

optional<vector<dtls13_record_number>> dtls13_record_layer::parse_ack(const const_byte_view body) {
    byte_reader reader(body);
    const optional<uint16_t> length_value = reader.read_be16();
    if (!length_value || *length_value % 16 != 0 || body.size() < 2 + *length_value) {
        return none;
    }
    const size_t count = *length_value / 16;
    vector<dtls13_record_number> numbers;
    numbers.reserve(count);
    for (size_t index = 0; index < count; ++index) {
        const optional<uint64_t> epoch_value = reader.read_be64();
        const optional<uint64_t> sequence_value = reader.read_be64();
        if (!epoch_value || !sequence_value) {
            return none;
        }
        dtls13_record_number number;
        number.epoch = *epoch_value;
        number.sequence = *sequence_value;
        numbers.push_back(number);
    }
    return numbers;
}

NEFORCE_END_NAMESPACE__
