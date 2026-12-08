#include <NeForce/network/http/http3/quic_packet_protection.hpp>
#include <NeForce/network/http/http3/quic_protocol.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr size_t pn_length = 2;

    void append_pn(byte_vector& output, const uint64_t packet_number) {
        for (size_t i = 0; i < pn_length; ++i) {
            output.push_back(static_cast<byte_t>((packet_number >> ((pn_length - 1 - i) * 8)) & 0xFF));
        }
    }

    uint64_t read_pn(const byte_t* data) {
        uint64_t value = 0;
        for (size_t i = 0; i < pn_length; ++i) {
            value = (value << 8) | data[i];
        }
        return value;
    }
} // namespace


byte_vector quic_protect_packet(const quic_packet_keys& keys, const bool long_header, const uint8_t long_type,
                                const byte_vector& dcid, const byte_vector& scid, const uint64_t packet_number,
                                const byte_vector& payload) {
    byte_vector header;
    const byte_t first = long_header ? static_cast<byte_t>(0xC0 | ((long_type & 0x03) << 4) | (pn_length - 1))
                                     : static_cast<byte_t>(0x40 | (pn_length - 1));
    header.push_back(first);
    if (long_header) {
        header.push_back(0);
        header.push_back(0);
        header.push_back(0);
        header.push_back(1);
        header.push_back(static_cast<byte_t>(dcid.size()));
        header.insert(header.end(), dcid.begin(), dcid.end());
        header.push_back(static_cast<byte_t>(scid.size()));
        header.insert(header.end(), scid.begin(), scid.end());
        quic_varint_encode(header, static_cast<uint64_t>(pn_length + payload.size() + 16));
    } else {
        header.insert(header.end(), dcid.begin(), dcid.end());
    }
    const size_t pn_offset = header.size();
    append_pn(header, packet_number);

    byte_t nonce[12] = {};
    quic_make_nonce(keys.iv, packet_number, nonce);
    byte_vector ciphertext;
    byte_t tag[16] = {};
    if (!quic_aead_encrypt(keys.key, nonce, header, payload, ciphertext, tag)) {
        return {};
    }

    byte_vector output = header;
    output.insert(output.end(), ciphertext.begin(), ciphertext.end());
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

bool quic_unprotect_packet(const quic_packet_keys& keys, const_byte_view packet, bool& long_header, uint8_t& long_type,
                           byte_vector& dcid, byte_vector& scid, uint64_t& packet_number, byte_vector& payload) {
    if (packet.size() < pn_length + 16 + 1) {
        return false;
    }
    byte_vector buffer(packet.data(), packet.data() + packet.size());
    long_header = (buffer[0] & 0x80) != 0;
    long_type = 0;
    size_t offset = 1;
    size_t pn_offset = 0;
    if (long_header) {
        if (buffer.size() < 7) {
            return false;
        }
        long_type = static_cast<uint8_t>((buffer[0] >> 4) & 0x03);
        offset += 4; // version
        const uint8_t dcid_length = buffer[offset++];
        if (offset + dcid_length + 1 > buffer.size()) {
            return false;
        }
        dcid.assign(buffer.begin() + offset, buffer.begin() + offset + dcid_length);
        offset += dcid_length;
        const uint8_t scid_length = buffer[offset++];
        if (offset + scid_length > buffer.size()) {
            return false;
        }
        scid.assign(buffer.begin() + offset, buffer.begin() + offset + scid_length);
        offset += scid_length;
        byte_cursor cursor(buffer.data() + offset, buffer.size() - offset);
        const auto length = quic_varint_decode(cursor);
        if (!length || *length > cursor.remaining()) {
            return false;
        }
        offset += cursor.consumed_bytes();
        pn_offset = offset;
        if (pn_offset + 4 + 16 > buffer.size()) {
            return false;
        }
    } else {
        if (buffer.size() < 1 + 8 + 4 + 16) {
            return false;
        }
        offset = 1 + 8; // default 8 bytes DCID
        dcid.assign(buffer.begin() + 1, buffer.begin() + 9);
        pn_offset = offset;
    }

    byte_t mask[5] = {};
    if (!quic_header_protection_mask(keys.hp, buffer.data() + pn_offset + 4, mask)) {
        return false;
    }
    buffer[0] ^= static_cast<byte_t>(mask[0] & (long_header ? 0x0F : 0x1F));
    const size_t actual_pn_length = (buffer[0] & 0x03) + 1;
    if (actual_pn_length != pn_length) {
        return false;
    }
    for (size_t i = 0; i < pn_length; ++i) {
        buffer[pn_offset + i] ^= mask[1 + i];
    }
    packet_number = read_pn(buffer.data() + pn_offset);

    const byte_vector aad(buffer.begin(), buffer.begin() + pn_offset + pn_length);
    const size_t ciphertext_offset = pn_offset + pn_length;
    if (buffer.size() < ciphertext_offset + 16) {
        return false;
    }
    const byte_vector ciphertext(buffer.begin() + ciphertext_offset, buffer.end() - 16);
    const byte_t* tag = buffer.data() + buffer.size() - 16;
    byte_t nonce[12] = {};
    quic_make_nonce(keys.iv, packet_number, nonce);
    return quic_aead_decrypt(keys.key, nonce, aad, ciphertext, tag, payload);
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
