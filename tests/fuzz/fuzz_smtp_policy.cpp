#include <cstdint>
#include <NeForce/network/smtp/smtp_transport_policy.hpp>

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 1u << 18) {
        return 0;
    }
    using namespace neforce;
    using namespace neforce::smtp;
    const string_view input{size == 0 ? "" : reinterpret_cast<const char*>(data), size};
    try {
        (void) mta_sts_resolver::parse_txt(input);
    } catch (...) {
    }
    try {
        const mta_sts_result result = mta_sts_resolver::parse_policy(input);
        (void) permits(result.policy, "mx.example.com");
    } catch (...) {
    }
    try {
        const byte_vector bytes(data, data + size);
        (void) dane_checker::parse_tlsa(bytes);
    } catch (...) {
    }
    return 0;
}
