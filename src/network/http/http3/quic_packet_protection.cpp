#include <NeForce/network/http/http3/quic_protocol.hpp>
#include "quic_packet_protection.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

byte_vector quic_protect_packet(const quic_packet_keys& keys, const bool long_header, const uint8_t long_type,
                                const byte_vector& dcid, const byte_vector& scid, const uint64_t packet_number,
                                const byte_vector& payload, const bool key_phase, const byte_vector& initial_token) {
    if (packet_number > quic_varint_max || dcid.size() > 20 || scid.size() > 20 || (long_header && long_type > 2)) {
        return {};
    }
    const size_t pn_length = packet_number <= 0xffff ? 2 : 4;
    const size_t plaintext_length = max(payload.size(), 4 - pn_length);
    byte_vector header;
    const byte_t first = long_header ? static_cast<byte_t>(0xC0 | ((long_type & 0x03) << 4) | (pn_length - 1))
                                     : static_cast<byte_t>(0x40 | (key_phase ? 0x04 : 0) | (pn_length - 1));
    header.push_back(first);
    if (long_header) {
        header.push_back(0);
        header.push_back(0);
        header.push_back(0);
        header.push_back(1);
        header.push_back(static_cast<byte_t>(dcid.size()));
        header.insert(header.end(), dcid);
        header.push_back(static_cast<byte_t>(scid.size()));
        header.insert(header.end(), scid);
        if (long_type == 0) {
            quic_varint_encode(header, initial_token.size());
            header.insert(header.end(), initial_token);
        }
        quic_varint_encode(header, static_cast<uint64_t>(pn_length + plaintext_length + 16));
    } else {
        header.insert(header.end(), dcid);
    }
    const size_t pn_offset = header.size();
    quic_encode_packet_number(header, packet_number, pn_length);

    byte_t nonce[12] = {};
    quic_make_nonce(keys.iv, packet_number, nonce);
    byte_vector ciphertext;
    byte_t tag[16] = {};
    byte_vector padding;
    if (plaintext_length != payload.size()) {
        padding = payload;
        padding.resize(plaintext_length, 0);
    }
    if (!quic_aead_encrypt(keys.key, nonce, header, padding.empty() ? payload : padding, ciphertext, tag)) {
        return {};
    }

    byte_vector output = header;
    output.insert(output.end(), ciphertext);
    output.insert(output.end(), tag, tag + 16);
    if (output.size() < pn_offset + 4 + 16) {
        return {};
    }
    byte_t mask[5] = {};
    if (!quic_header_protection_mask(keys.hp, output.data() + pn_offset + 4, mask)) {
        return {};
    }
    output[0] ^= static_cast<byte_t>(mask[0] & (long_header ? 0x0F : 0x1F));
    for (size_t i = 0; i < pn_length; ++i) {
        output[pn_offset + i] ^= mask[1 + i];
    }
    return output;
}

bool quic_verify_retry_integrity(const const_byte_view packet, const byte_vector& original_dcid) {
    if (original_dcid.size() > 20 || packet.size() <= quic_retry_integrity_tag_size) {
        return false;
    }
    const byte_t key[16] = {0xbe, 0x0c, 0x69, 0x0b, 0x9f, 0x66, 0x57, 0x5a,
                            0x1d, 0x76, 0x6b, 0x54, 0xe3, 0x68, 0xc8, 0x4e};
    const byte_t nonce[12] = {0x46, 0x15, 0x99, 0xd3, 0x5d, 0x63, 0x2b, 0xf2, 0x23, 0x98, 0x25, 0xbb};
    byte_vector aad{static_cast<byte_t>(original_dcid.size())};
    aad.insert(aad.end(), original_dcid);
    const auto* tag = packet.data() + packet.size() - quic_retry_integrity_tag_size;
    aad.insert(aad.end(), packet.data(), tag);
    byte_vector plaintext;
    return quic_aead_decrypt(key, nonce, aad, {}, tag, plaintext);
}

bool quic_unprotect_packet(const quic_packet_keys& keys, const_byte_view packet, bool& long_header, uint8_t& long_type,
                           byte_vector& dcid, byte_vector& scid, uint64_t& packet_number, byte_vector& payload) {
    return quic_unprotect_packet(keys, packet, long_header, long_type, dcid, scid, packet_number, payload, none,
                                 nullptr, 8);
}

bool quic_unprotect_packet(const quic_packet_keys& keys, const_byte_view packet, bool& long_header, uint8_t& long_type,
                           byte_vector& dcid, byte_vector& scid, uint64_t& packet_number, byte_vector& payload,
                           const optional<uint64_t> largest_received, size_t* consumed, const size_t short_cid_length,
                           bool* key_phase, bool* reserved_bits_invalid) {
    if (reserved_bits_invalid != nullptr) {
        *reserved_bits_invalid = false;
    }
    if (consumed != nullptr) {
        *consumed = 0;
    }
    if (packet.size() < 1 + 4 + 16) {
        return false;
    }
    byte_vector buffer(packet);
    long_header = (buffer[0] & 0x80) != 0;
    long_type = 0;
    size_t offset = 1;
    size_t pn_offset = 0;
    if (long_header) {
        if (buffer.size() < 7 || (buffer[0] & 0x40) == 0 || buffer[1] != 0 || buffer[2] != 0 || buffer[3] != 0 ||
            buffer[4] != 1) {
            return false;
        }
        long_type = static_cast<uint8_t>((buffer[0] >> 4) & 0x03);
        offset += 4; // version
        const uint8_t dcid_length = buffer[offset++];
        if (dcid_length > 20 || offset + dcid_length + 1 > buffer.size()) {
            return false;
        }
        dcid.assign(buffer.begin() + offset, buffer.begin() + offset + dcid_length);
        offset += dcid_length;
        const uint8_t scid_length = buffer[offset++];
        if (scid_length > 20 || offset + scid_length > buffer.size() || long_type == 3) {
            return false;
        }
        scid.assign(buffer.begin() + offset, buffer.begin() + offset + scid_length);
        offset += scid_length;
        byte_reader cursor(buffer.data() + offset, buffer.size() - offset);
        if (long_type == 0) {
            const auto token_length = quic_varint_decode(cursor);
            if (!token_length || *token_length > cursor.remaining() ||
                !cursor.skip(static_cast<size_t>(*token_length))) {
                return false;
            }
        }
        const auto length = quic_varint_decode(cursor);
        if (!length || *length < 4 + 16 || *length > cursor.remaining()) {
            return false;
        }
        offset += cursor.position();
        pn_offset = offset;
        buffer.resize(pn_offset + static_cast<size_t>(*length));
    } else {
        if (short_cid_length > 20 || buffer.size() < 1 + short_cid_length + 4 + 16) {
            return false;
        }
        offset = 1 + short_cid_length;
        dcid.assign(buffer.begin() + 1, buffer.begin() + static_cast<ptrdiff_t>(offset));
        scid.clear();
        pn_offset = offset;
    }

    if (consumed != nullptr) {
        *consumed = buffer.size();
    }
    byte_t mask[5] = {};
    if (!quic_header_protection_mask(keys.hp, buffer.data() + pn_offset + 4, mask)) {
        return false;
    }
    buffer[0] ^= static_cast<byte_t>(mask[0] & (long_header ? 0x0F : 0x1F));
    const size_t pn_length = (buffer[0] & 0x03) + 1;
    if ((buffer[0] & (long_header ? 0x0c : 0x18)) != 0) {
        if (reserved_bits_invalid != nullptr) {
            *reserved_bits_invalid = true;
        }
        return false;
    }
    uint64_t truncated = 0;
    for (size_t i = 0; i < pn_length; ++i) {
        buffer[pn_offset + i] ^= mask[1 + i];
        truncated = (truncated << 8) | buffer[pn_offset + i];
    }
    packet_number = largest_received ? quic_decode_packet_number(*largest_received, truncated, pn_length) : truncated;
    if (packet_number > quic_varint_max) {
        return false;
    }

    const byte_vector aad(buffer.begin(), buffer.begin() + pn_offset + pn_length);
    const size_t ciphertext_offset = pn_offset + pn_length;
    if (buffer.size() < ciphertext_offset + 16) {
        return false;
    }
    const byte_vector ciphertext(buffer.begin() + ciphertext_offset, buffer.end() - 16);
    const byte_t* tag = buffer.data() + buffer.size() - 16;
    byte_t nonce[12] = {};
    quic_make_nonce(keys.iv, packet_number, nonce);
    if (!quic_aead_decrypt(keys.key, nonce, aad, ciphertext, tag, payload)) {
        return false;
    }
    if (key_phase != nullptr) {
        *key_phase = !long_header && (buffer[0] & 0x04) != 0;
    }
    return true;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
