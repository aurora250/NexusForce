#include <NeForce/network/dns/dns_resolver.hpp>
#include <cstdint>

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 1u << 20) {
        return 0;
    }
    try {
        const neforce::byte_vector response(data, data + size);
        static_cast<void>(neforce::dns::dns_resolver::parse_response(response, 0));
    } catch (...) {
    }
    return 0;
}
