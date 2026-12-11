#include <NeForce/core/encrypt/aes128.hpp>
#include <NeForce/core/encrypt/aes256.hpp>
#include <NeForce/core/encrypt/aes_gcm.hpp>
#include "dtls13_record.hpp"
#include "tls_crypto.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t dtls13_iv_size = 12;

    void put_u16(byte_vector& out, const uint16_t value) {
        out.push_back(static_cast<byte_t>((value >> 8) & 0xFFU));
        out.push_back(static_cast<byte_t>(value & 0xFFU));
    }

    tls_hash hash_for_suite(const tls_cipher_suite suite) noexcept {
        return suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
    }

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
    out.push_back(static_cast<byte_t>(type));
    put_u16(out, dtls13_legacy_version);
    put_u16(out, epoch);
    for (size_t index = 0; index < 6; ++index) {
        out.push_back(static_cast<byte_t>((sequence >> (40 - 8 * index)) & 0xFFU));
    }
    put_u16(out, static_cast<uint16_t>(payload.size()));
    out.insert(out.end(), payload);
    return out;
}

optional<size_t> dtls13_open_plaintext(const const_byte_view datagram, size_t& consumed, tls_content_type& type,
                                       uint16_t& epoch, uint64_t& sequence, byte_vector& payload) {
    if (datagram.size() < 13) {
        return none;
    }
    const auto length = static_cast<uint16_t>((datagram[11] << 8) | datagram[12]);
    if (datagram.size() < 13 + length) {
        return none;
    }
    type = static_cast<tls_content_type>(datagram[0]);
    epoch = static_cast<uint16_t>((datagram[3] << 8) | datagram[4]);
    sequence = 0;
    for (size_t index = 0; index < 6; ++index) {
        sequence = (sequence << 8) | datagram[5 + index];
    }
    payload.assign(datagram.data() + 13, datagram.data() + 13 + length);
    consumed = 13 + length;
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
    header.push_back(static_cast<byte_t>(0x20U | 0x08U | 0x04U | (epoch_ & 0x03U)));
    put_u16(header, static_cast<uint16_t>(seq_truncated));
    put_u16(header, static_cast<uint16_t>(inner.size() + dtls13_tag_size));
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
                                                tls_content_type& inner_type) {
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
    return payload;
}

byte_vector dtls13_record_layer::serialize_ack(const vector<dtls13_record_number>& numbers) {
    byte_vector body;
    body.reserve(2 + numbers.size() * 16);
    put_u16(body, static_cast<uint16_t>(numbers.size() * 16));
    for (const dtls13_record_number& number: numbers) {
        for (size_t index = 0; index < 8; ++index) {
            body.push_back(static_cast<byte_t>((number.epoch >> (56 - 8 * index)) & 0xFFU));
        }
        for (size_t index = 0; index < 8; ++index) {
            body.push_back(static_cast<byte_t>((number.sequence >> (56 - 8 * index)) & 0xFFU));
        }
    }
    return body;
}

optional<vector<dtls13_record_number>> dtls13_record_layer::parse_ack(const const_byte_view body) {
    if (body.size() < 2) {
        return none;
    }
    const auto length = static_cast<size_t>((body[0] << 8) | body[1]);
    if (body.size() < length + 2 || length % 16 != 0) {
        return none;
    }
    vector<dtls13_record_number> numbers;
    for (size_t offset = 2; offset < length + 2; offset += 16) {
        dtls13_record_number number;
        for (size_t index = 0; index < 8; ++index) {
            number.epoch = (number.epoch << 8) | body[offset + index];
            number.sequence = (number.sequence << 8) | body[offset + 8 + index];
        }
        numbers.push_back(number);
    }
    return numbers;
}

NEFORCE_END_NAMESPACE__
