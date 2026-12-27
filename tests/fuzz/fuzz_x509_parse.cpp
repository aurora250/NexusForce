#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <cstdint>

using namespace neforce;

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 1u << 20) {
        return 0;
    }
    const const_byte_view der(data, size);
    try {
        const optional<x509_cert> certificate = x509_cert::parse(der);
        if (certificate) {
            (void) certificate->serial_number();
            (void) certificate->subject_public_key().is_valid();
        }
    } catch (...) {
    }
    try {
        const auto pem = string_view(reinterpret_cast<const char*>(data), size);
        (void) x509_cert::parse_pem(pem);
    } catch (...) {
    }
    try {
        (void) public_key::parse(der);
        (void) private_key::parse(der);
    } catch (...) {
    }
    return 0;
}
