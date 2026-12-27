#include "../../src/network/ssl/tls_crypto.hpp"
#include <NeForce/network/ssl/tls/tls_types.hpp>
#include <cstdint>

using namespace neforce;

namespace {
    void exercise_tls_record(const tls_version version, const tls_cipher_suite suite, const size_t key_length,
                             const size_t iv_length, const const_byte_view payload) {
        const tls_traffic_keys keys{suite, byte_vector(key_length, 0x11), byte_vector(iv_length, 0x22)};
        tls_record_layer writer;
        tls_record_layer reader;
        writer.init(version, keys, false);
        reader.init(version, keys, false);

        const byte_vector sealed = writer.seal(tls_content_type::application_data, payload);
        if (!sealed.empty()) {
            tls_content_type inner = tls_content_type::application_data;
            (void) reader.open(tls_content_type::application_data, inner, sealed.view());
        }

        tls_content_type inner = tls_content_type::application_data;
        (void) reader.open(tls_content_type::handshake, inner, payload);
        tls_content_type alert = tls_content_type::alert;
        (void) reader.open(tls_content_type::alert, alert, payload);
    }
} // namespace

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 65535) {
        return 0;
    }
    const const_byte_view payload(data, size);
    try {
        exercise_tls_record(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, 16, 4, payload);
        exercise_tls_record(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, 16, 12, payload);
    } catch (...) {
    }
    return 0;
}
