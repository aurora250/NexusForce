#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include "dtls_record.hpp"
#include "ssl_internal.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    using inner::handshake_hello_request;
    using inner::is_dtls_suite;

    constexpr size_t dtls_explicit_nonce_size = 8;
    constexpr size_t dtls_tag_size = 16;
    constexpr size_t dtls_fixed_iv_size = 4;
    constexpr size_t dtls_handshake_header_size = 12;
    constexpr uint32_t dtls_max_handshake_size = 65535;
    constexpr auto dtls_replay_window_words = (dtls_replay_window_size + 63) / 64;

    bool replay_sequence_is_ahead(const uint64_t sequence, const uint64_t highest) noexcept {
        const uint64_t difference = sequence - highest;
        return difference != 0 && difference < (uint64_t{1} << 63);
    }

    bool replay_bit_test(const uint64_t* bitmap, const size_t distance) noexcept {
        return (bitmap[distance / 64] & (uint64_t{1} << (distance % 64))) != 0;
    }

    void replay_bit_set(uint64_t* bitmap, const size_t distance) noexcept {
        bitmap[distance / 64] |= (uint64_t{1} << (distance % 64));
    }

    void replay_bitmap_clear(uint64_t* bitmap) noexcept {
        for (size_t index = 0; index < dtls_replay_window_words; ++index) {
            bitmap[index] = 0;
        }
    }

    void replay_bitmap_shift_left(uint64_t* bitmap, const size_t shift) noexcept {
        if (shift >= dtls_replay_window_size) {
            replay_bitmap_clear(bitmap);
            return;
        }
        const size_t word_shift = shift / 64;
        const size_t bit_shift = shift % 64;
        for (size_t index = dtls_replay_window_words.bytes(); index > 0; --index) {
            const size_t target = index - 1;
            uint64_t value = 0;
            if (target >= word_shift) {
                value = bitmap[target - word_shift] << bit_shift;
                if (bit_shift != 0 && target > word_shift) {
                    value |= bitmap[target - word_shift - 1] >> (64 - bit_shift);
                }
            }
            bitmap[target] = value;
        }
    }
} // namespace


optional<dtls_record_header> dtls_parse_record_header(const const_byte_view record) {
    if (record.size() < dtls_record_header_size) {
        return none;
    }
    byte_reader reader(record);
    const optional<uint8_t> type = reader.read_u8();
    const optional<uint16_t> version = reader.read_be16();
    const optional<uint16_t> epoch = reader.read_be16();
    const optional<uint64_t> sequence = reader.read_be48();
    const optional<uint16_t> length = reader.read_be16();
    if (!type || !version || !epoch || !sequence || !length) {
        return none;
    }
    dtls_record_header header;
    header.type = static_cast<tls_content_type>(*type);
    header.version = *version;
    header.epoch = *epoch;
    header.sequence = *sequence;
    header.length = *length;
    return header;
}

byte_vector dtls_build_record_header(const dtls_record_header& header) {
    byte_vector out;
    out.reserve(dtls_record_header_size);
    byte_writer writer(out);
    writer.write_u8(static_cast<uint8_t>(header.type));
    writer.write_be16(header.version);
    writer.write_be16(header.epoch);
    writer.write_be48(header.sequence);
    writer.write_be16(header.length);
    return out;
}

void dtls_replay_window::reset() noexcept {
    initialized_ = false;
    highest_ = 0;
    replay_bitmap_clear(bitmap_);
}

bool dtls_replay_window::is_fresh(const uint64_t sequence) const noexcept {
    if (!initialized_ || replay_sequence_is_ahead(sequence, highest_)) {
        return true;
    }
    const uint64_t distance = highest_ - sequence;
    if (distance >= dtls_replay_window_size) {
        return false;
    }
    return !replay_bit_test(bitmap_, static_cast<size_t>(distance));
}

void dtls_replay_window::mark(const uint64_t sequence) noexcept {
    if (!initialized_) {
        initialized_ = true;
        highest_ = sequence;
        replay_bitmap_clear(bitmap_);
        replay_bit_set(bitmap_, 0);
        return;
    }
    if (replay_sequence_is_ahead(sequence, highest_)) {
        const uint64_t shift = sequence - highest_;
        if (shift >= dtls_replay_window_size) {
            replay_bitmap_clear(bitmap_);
        } else {
            replay_bitmap_shift_left(bitmap_, static_cast<size_t>(shift));
        }
        replay_bit_set(bitmap_, 0);
        highest_ = sequence;
        return;
    }
    const uint64_t distance = highest_ - sequence;
    if (distance < dtls_replay_window_size) {
        replay_bit_set(bitmap_, static_cast<size_t>(distance));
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
    byte_writer writer(nonce);
    writer.write_be16(epoch);
    writer.write_be48(sequence);
    return nonce;
}

byte_vector dtls_record_layer::additional_data(const uint16_t epoch, const uint64_t sequence,
                                               const tls_content_type type, const size_t plaintext_size) {
    byte_vector data;
    data.reserve(dtls_record_header_size);
    byte_writer writer(data);
    writer.write_be16(epoch);
    writer.write_be48(sequence);
    writer.write_u8(static_cast<uint8_t>(type));
    writer.write_be16(dtls12_version);
    writer.write_be16(static_cast<uint16_t>(plaintext_size));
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
    if (!is_dtls_suite(keys_.suite) || keys_.iv.size() != dtls_fixed_iv_size) {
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
    aes_gcm cipher(key_size, keys_.key.view());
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
    if (!is_dtls_suite(keys_.suite) || keys_.iv.size() != dtls_fixed_iv_size) {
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
    byte_writer writer(out);
    writer.write_u8(type);
    writer.write_be24(static_cast<uint32_t>(body.size()));
    writer.write_be16(sequence);
    writer.write_be24(static_cast<uint32_t>(fragment_offset));
    writer.write_be24(static_cast<uint32_t>(fragment_length));
    writer.write_bytes(body.view(fragment_offset, fragment_length));
    return out;
}

byte_vector dtls_serialize_handshake(const uint8_t type, const uint16_t sequence, const const_byte_view body) {
    return dtls_serialize_fragment(type, sequence, body, 0, body.size());
}

void dtls_handshake_reassembler::reset() noexcept {
    entries_.clear();
    next_sequence_ = 0;
    buffered_bytes_ = 0;
}

dtls_handshake_reassembler::feed_result dtls_handshake_reassembler::feed(const const_byte_view message) {
    if (message.size() < dtls_handshake_header_size) {
        return feed_result::invalid;
    }
    byte_reader reader(message);
    const optional<uint8_t> type_value = reader.read_u8();
    const optional<uint32_t> length_value = reader.read_be24();
    const optional<uint16_t> sequence_value = reader.read_be16();
    const optional<uint32_t> offset_value = reader.read_be24();
    const optional<uint32_t> fragment_length_value = reader.read_be24();
    if (!type_value || !length_value || !sequence_value || !offset_value || !fragment_length_value) {
        return feed_result::invalid;
    }
    const uint8_t type = *type_value;
    const uint32_t length = *length_value;
    const uint16_t sequence = *sequence_value;
    const uint32_t fragment_offset = *offset_value;
    const uint32_t fragment_length = *fragment_length_value;
    if (type > 24 || length > dtls_max_handshake_size) {
        return feed_result::invalid;
    }
    // RFC 5246 7.4.1.1: HelloRequest is an empty handshake message that a DTLS 1.2 peer may
    // interleave at any point; keep it so the connection layer can ignore it by type.
    if (type == handshake_hello_request && length != 0) {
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
        if (entries_.size() >= dtls_max_reassembly_messages) {
            return feed_result::invalid;
        }
        const size_t allocation = static_cast<size_t>(length) * 2;
        if (allocation > dtls_max_reassembly_buffer.bytes() - buffered_bytes_) {
            return feed_result::invalid;
        }
        reassembly_entry fresh;
        fresh.type = type;
        fresh.sequence = sequence;
        fresh.length = static_cast<uint16_t>(length);
        fresh.body.resize(length);
        fresh.coverage.resize(length, 0);
        buffered_bytes_ += allocation;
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
        const size_t released = entry.body.size() + entry.coverage.size();
        message.body = move(entry.body);
        entries_.erase(entries_.begin() + static_cast<vector<reassembly_entry>::difference_type>(index));
        buffered_bytes_ -= released;
        ++next_sequence_;
        return message;
    }
    return none;
}

void dtls_handshake_reassembler::discard_out_of_order() noexcept {
    size_t index = 0;
    while (index < entries_.size()) {
        reassembly_entry& entry = entries_[index];
        if (entry.sequence == next_sequence_) {
            ++index;
            continue;
        }
        buffered_bytes_ -= entry.body.size() + entry.coverage.size();
        entries_.erase(entries_.begin() + static_cast<vector<reassembly_entry>::difference_type>(index));
    }
}

uint16_t dtls_handshake_reassembler::next_sequence() const noexcept { return next_sequence_; }

size_t dtls_handshake_reassembler::buffered_bytes() const noexcept { return buffered_bytes_; }

NEFORCE_END_NAMESPACE__
