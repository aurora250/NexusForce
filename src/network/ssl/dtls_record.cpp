#include <NeForce/core/encrypt/aes_gcm.hpp>
#include "dtls_record.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t dtls_explicit_nonce_size = 8;
    constexpr size_t dtls_tag_size = 16;
    constexpr size_t dtls_fixed_iv_size = 4;
    constexpr size_t dtls_handshake_header_size = 12;
    constexpr uint32_t dtls_max_handshake_size = 65535;

    bool is_supported_dtls_suite(const tls_cipher_suite suite) noexcept {
        return suite == tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256 ||
               suite == tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384 ||
               suite == tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256 ||
               suite == tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384;
    }

    void put_u16(byte_vector& out, const uint16_t value) {
        out.push_back(static_cast<byte_t>((value >> 8) & 0xFFU));
        out.push_back(static_cast<byte_t>(value & 0xFFU));
    }

    void put_u24(byte_vector& out, const uint32_t value) {
        out.push_back(static_cast<byte_t>((value >> 16) & 0xFFU));
        out.push_back(static_cast<byte_t>((value >> 8) & 0xFFU));
        out.push_back(static_cast<byte_t>(value & 0xFFU));
    }

    uint16_t read_u16(const byte_t* data) noexcept {
        return static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
    }

    uint32_t read_u24(const byte_t* data) noexcept {
        return (static_cast<uint32_t>(data[0]) << 16) | (static_cast<uint32_t>(data[1]) << 8) | data[2];
    }
} // namespace


optional<dtls_record_header> dtls_parse_record_header(const const_byte_view record) {
    if (record.size() < dtls_record_header_size) {
        return none;
    }
    dtls_record_header header;
    header.type = static_cast<tls_content_type>(record[0]);
    header.version = read_u16(record.data() + 1);
    header.epoch = read_u16(record.data() + 3);
    uint64_t sequence = 0;
    for (size_t index = 0; index < 6; ++index) {
        sequence = (sequence << 8) | record[5 + index];
    }
    header.sequence = sequence;
    header.length = read_u16(record.data() + 11);
    return header;
}

byte_vector dtls_build_record_header(const dtls_record_header& header) {
    byte_vector out;
    out.reserve(dtls_record_header_size);
    out.push_back(static_cast<byte_t>(header.type));
    put_u16(out, header.version);
    put_u16(out, header.epoch);
    for (size_t index = 0; index < 6; ++index) {
        out.push_back(static_cast<byte_t>((header.sequence >> (40 - 8 * index)) & 0xFFU));
    }
    put_u16(out, header.length);
    return out;
}

void dtls_replay_window::reset() noexcept {
    initialized_ = false;
    highest_ = 0;
    bitmap_ = 0;
}

bool dtls_replay_window::is_fresh(const uint64_t sequence) const noexcept {
    if (!initialized_ || sequence > highest_) {
        return true;
    }
    const uint64_t distance = highest_ - sequence;
    if (distance >= dtls_replay_window_size) {
        return false;
    }
    return (bitmap_ & (1ULL << distance)) == 0;
}

void dtls_replay_window::mark(const uint64_t sequence) noexcept {
    if (!initialized_) {
        initialized_ = true;
        highest_ = sequence;
        bitmap_ = 1;
        return;
    }
    if (sequence > highest_) {
        const uint64_t shift = sequence - highest_;
        bitmap_ = shift >= dtls_replay_window_size ? 1 : ((bitmap_ << shift) | 1);
        highest_ = sequence;
        return;
    }
    const uint64_t distance = highest_ - sequence;
    if (distance < dtls_replay_window_size) {
        bitmap_ |= (1ULL << distance);
    }
}

bool dtls_replay_window::accepts(const uint64_t sequence) noexcept {
    if (!is_fresh(sequence)) {
        return false;
    }
    mark(sequence);
    return true;
}

void dtls_record_layer::init_plaintext(const uint16_t epoch) {
    epoch_ = epoch;
    secure_ = false;
    keys_ = dtls_traffic_keys();
    sequence_ = 0;
    replay_.reset();
}

void dtls_record_layer::init(const uint16_t epoch, const dtls_traffic_keys& keys) {
    epoch_ = epoch;
    secure_ = true;
    keys_ = keys;
    sequence_ = 0;
    replay_.reset();
}

void dtls_record_layer::reset() noexcept {
    sequence_ = 0;
    replay_.reset();
}

uint16_t dtls_record_layer::epoch() const noexcept { return epoch_; }

bool dtls_record_layer::secure() const noexcept { return secure_; }

uint64_t dtls_record_layer::next_sequence() const noexcept { return sequence_; }

size_t dtls_record_layer::record_overhead() const noexcept {
    return secure_ ? dtls_explicit_nonce_size + dtls_tag_size : 0;
}

byte_vector dtls_record_layer::explicit_nonce(const uint16_t epoch, const uint64_t sequence) {
    byte_vector nonce;
    nonce.reserve(dtls_explicit_nonce_size);
    put_u16(nonce, epoch);
    for (size_t index = 0; index < 6; ++index) {
        nonce.push_back(static_cast<byte_t>((sequence >> (40 - 8 * index)) & 0xFFU));
    }
    return nonce;
}

byte_vector dtls_record_layer::additional_data(const uint16_t epoch, const uint64_t sequence,
                                               const tls_content_type type, const size_t plaintext_size) {
    byte_vector data;
    data.reserve(dtls_record_header_size);
    put_u16(data, epoch);
    for (size_t index = 0; index < 6; ++index) {
        data.push_back(static_cast<byte_t>((sequence >> (40 - 8 * index)) & 0xFFU));
    }
    data.push_back(static_cast<byte_t>(type));
    put_u16(data, dtls12_version);
    put_u16(data, static_cast<uint16_t>(plaintext_size));
    return data;
}

byte_vector dtls_record_layer::seal(const tls_content_type type, const const_byte_view plaintext) {
    if (plaintext.size() > dtls_max_record_size) {
        return {};
    }
    dtls_record_header header;
    header.type = type;
    header.version = dtls12_version;
    header.epoch = epoch_;
    header.sequence = sequence_;
    byte_vector output;
    if (!secure_) {
        header.length = static_cast<uint16_t>(plaintext.size());
        output = dtls_build_record_header(header);
        output.insert(output.end(), plaintext);
        ++sequence_;
        return output;
    }
    if (!is_supported_dtls_suite(keys_.suite) || keys_.iv.size() != dtls_fixed_iv_size) {
        return {};
    }
    const tls_cipher_traits traits = cipher_traits(keys_.suite);
    if (keys_.key.size() != traits.key_length || traits.tag_length != dtls_tag_size) {
        return {};
    }
    const byte_vector nonce_suffix = explicit_nonce(epoch_, sequence_);
    byte_vector nonce(keys_.iv);
    nonce.insert(nonce.end(), nonce_suffix);
    const byte_vector aad = additional_data(epoch_, sequence_, type, plaintext.size());
    const aes_key_size key_size = traits.key_length == 16 ? aes_key_size::bits_128 : aes_key_size::bits_256;
    aes_gcm cipher(key_size, const_byte_view(keys_.key.data(), keys_.key.size()));
    if (!cipher.is_valid()) {
        return {};
    }
    byte_vector tag(dtls_tag_size);
    const byte_vector ciphertext = cipher.encrypt(plaintext, nonce.view(), aad.view(), tag.data(), tag.size());
    header.length = static_cast<uint16_t>(nonce_suffix.size() + ciphertext.size() + tag.size());
    output = dtls_build_record_header(header);
    output.insert(output.end(), nonce_suffix);
    output.insert(output.end(), ciphertext);
    output.insert(output.end(), tag);
    ++sequence_;
    return output;
}

optional<byte_vector> dtls_record_layer::open(const dtls_record_header& header, const const_byte_view record,
                                              tls_content_type& type) {
    if (header.epoch != epoch_) {
        return none;
    }
    if (!replay_.is_fresh(header.sequence)) {
        return none;
    }
    if (!secure_) {
        if (record.size() != header.length) {
            return none;
        }
        byte_vector payload(record);
        replay_.mark(header.sequence);
        type = header.type;
        return payload;
    }
    if (!is_supported_dtls_suite(keys_.suite) || keys_.iv.size() != dtls_fixed_iv_size) {
        return none;
    }
    const tls_cipher_traits traits = cipher_traits(keys_.suite);
    if (record.size() != header.length || record.size() < dtls_explicit_nonce_size + dtls_tag_size) {
        return none;
    }
    if (keys_.key.size() != traits.key_length) {
        return none;
    }
    const size_t plaintext_size = record.size() - dtls_explicit_nonce_size - dtls_tag_size;
    if (plaintext_size > dtls_max_record_size) {
        return none;
    }
    byte_vector nonce(keys_.iv);
    nonce.insert(nonce.end(), record.data(), record.data() + dtls_explicit_nonce_size);
    const byte_vector aad = additional_data(header.epoch, header.sequence, header.type, plaintext_size);
    const const_byte_view body(record.data() + dtls_explicit_nonce_size, plaintext_size);
    const const_byte_view tag(record.data() + dtls_explicit_nonce_size + plaintext_size, dtls_tag_size);
    const aes_key_size key_size = traits.key_length == 16 ? aes_key_size::bits_128 : aes_key_size::bits_256;
    aes_gcm cipher(key_size, keys_.key.view());
    if (!cipher.is_valid()) {
        return none;
    }
    optional<byte_vector> plaintext;
    try {
        plaintext = cipher.decrypt(body, nonce.view(), aad.view(), tag);
    } catch (...) {
        plaintext = none;
    }
    if (!plaintext) {
        return none;
    }
    replay_.mark(header.sequence);
    type = header.type;
    return plaintext;
}

byte_vector dtls_serialize_fragment(const uint8_t type, const uint16_t sequence, const const_byte_view body,
                                    const size_t fragment_offset, const size_t fragment_length) {
    if (fragment_offset > body.size() || fragment_length > body.size() - fragment_offset) {
        return {};
    }
    byte_vector out;
    out.reserve(dtls_handshake_header_size + fragment_length);
    out.push_back(type);
    put_u24(out, static_cast<uint32_t>(body.size()));
    put_u16(out, sequence);
    put_u24(out, static_cast<uint32_t>(fragment_offset));
    put_u24(out, static_cast<uint32_t>(fragment_length));
    if (fragment_length > 0) {
        out.insert(out.end(), body.begin() + static_cast<ptrdiff_t>(fragment_offset),
                   body.begin() + static_cast<ptrdiff_t>(fragment_offset + fragment_length));
    }
    return out;
}

byte_vector dtls_serialize_handshake(const uint8_t type, const uint16_t sequence, const const_byte_view body) {
    return dtls_serialize_fragment(type, sequence, body, 0, body.size());
}

void dtls_handshake_reassembler::reset() noexcept {
    entries_.clear();
    next_sequence_ = 0;
}

dtls_handshake_reassembler::feed_result dtls_handshake_reassembler::feed(const const_byte_view message) {
    if (message.size() < dtls_handshake_header_size) {
        return feed_result::invalid;
    }
    const uint8_t type = message[0];
    const uint32_t length = read_u24(message.data() + 1);
    const uint16_t sequence = read_u16(message.data() + 4);
    const uint32_t fragment_offset = read_u24(message.data() + 6);
    const uint32_t fragment_length = read_u24(message.data() + 9);
    if (type == 0 || type > 24 || length > dtls_max_handshake_size) {
        return feed_result::invalid;
    }
    if (fragment_offset + fragment_length > length || message.size() != dtls_handshake_header_size + fragment_length) {
        return feed_result::invalid;
    }
    if (sequence < next_sequence_) {
        return feed_result::duplicate;
    }
    reassembly_entry* entry = nullptr;
    for (reassembly_entry& candidate: entries_) {
        if (candidate.sequence == sequence) {
            entry = &candidate;
            break;
        }
    }
    if (entry == nullptr) {
        reassembly_entry fresh;
        fresh.type = type;
        fresh.sequence = sequence;
        fresh.length = static_cast<uint16_t>(length);
        fresh.body.resize(length);
        fresh.coverage.resize(length, 0);
        entries_.push_back(move(fresh));
        entry = &entries_.back();
    } else if (entry->type != type || entry->length != length) {
        return feed_result::invalid;
    }
    for (size_t index = 0; index < fragment_length; ++index) {
        const size_t position = fragment_offset + index;
        if (entry->coverage[position] != 0) {
            continue;
        }
        entry->coverage[position] = 1;
        entry->body[position] = message[dtls_handshake_header_size + index];
        ++entry->received;
    }
    return feed_result::accepted;
}

optional<dtls_handshake_message> dtls_handshake_reassembler::next() {
    for (size_t index = 0; index < entries_.size(); ++index) {
        reassembly_entry& entry = entries_[index];
        if (entry.sequence != next_sequence_ || entry.received != entry.length) {
            continue;
        }
        dtls_handshake_message message;
        message.type = entry.type;
        message.sequence = entry.sequence;
        message.body = move(entry.body);
        entries_.erase(entries_.begin() + static_cast<vector<reassembly_entry>::difference_type>(index));
        ++next_sequence_;
        return message;
    }
    return none;
}

uint16_t dtls_handshake_reassembler::next_sequence() const noexcept { return next_sequence_; }

NEFORCE_END_NAMESPACE__
