#include "../../src/network/ssl/dtls13_record.hpp"
#include "../../src/network/ssl/dtls_record.hpp"
#include <NeForce/network/ssl/tls/tls_types.hpp>
#include <cstdint>

using namespace neforce;

namespace {
    void exercise_dtls13(const const_byte_view datagram) {
        size_t consumed = 0;
        tls_content_type type = tls_content_type::application_data;
        uint16_t epoch = 0;
        uint64_t sequence = 0;
        byte_vector payload;
        (void) dtls13_open_plaintext(datagram, consumed, type, epoch, sequence, payload);

        uint8_t request_update = 0;
        (void) dtls13_parse_key_update(datagram, request_update);
        (void) dtls13_record_layer::parse_ack(datagram);

        dtls13_record_layer layer;
        layer.init(1, tls_cipher_suite::tls_aes_128_gcm_sha256, byte_vector(32, 0x33).view(),
                   byte_vector(16, 0x11).view(), byte_vector(12, 0x22).view());
        tls_content_type inner = tls_content_type::application_data;
        size_t consumed_by_layer = 0;
        uint64_t record_number = 0;
        (void) layer.open(datagram, consumed_by_layer, inner, &record_number);
    }

    void exercise_dtls12(const const_byte_view datagram) {
        const optional<dtls_record_header> parsed = dtls_parse_record_header(datagram);
        if (!parsed) {
            return;
        }
        const dtls_record_header& header = *parsed;
        if (datagram.size() < dtls_record_header_size) {
            return;
        }
        const const_byte_view body(datagram.data() + dtls_record_header_size,
                                   datagram.size() - dtls_record_header_size);

        dtls_record_layer plain;
        plain.init_plaintext(header.epoch);
        tls_content_type type = tls_content_type::application_data;
        (void) plain.open(header, body, type);

        dtls_record_header bounded = header;
        bounded.length = static_cast<uint16_t>(body.size() > 65535 ? 65535 : body.size());
        const const_byte_view bounded_body(body.data(), bounded.length);
        (void) plain.open(bounded, bounded_body, type);

        dtls_record_layer secure;
        const dtls_traffic_keys keys{tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, byte_vector(16, 0x11),
                                     byte_vector(4, 0x22)};
        secure.init(header.epoch, keys);
        (void) secure.open(bounded, bounded_body, type);
    }

    void exercise_reassembler(const const_byte_view datagram) {
        dtls_handshake_reassembler reassembler;
        (void) reassembler.feed(datagram);
        for (int index = 0; index < 64; ++index) {
            const optional<dtls_handshake_message> message = reassembler.next();
            if (!message) {
                break;
            }
        }
        dtls_replay_window window;
        for (size_t index = 0; index < datagram.size() && index < 64; ++index) {
            const uint64_t sequence = static_cast<uint64_t>(datagram[index]) + index;
            if (window.accepts(sequence)) {
                window.mark(sequence);
            }
        }
    }
} // namespace

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 1u << 20) {
        return 0;
    }
    const const_byte_view datagram(data, size);
    try {
        exercise_dtls13(datagram);
        exercise_dtls12(datagram);
        exercise_reassembler(datagram);
    } catch (...) {
    }
    return 0;
}
