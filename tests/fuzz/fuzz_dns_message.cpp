#include <NeForce/network/dns/dns_message.hpp>
#include <cstdint>

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 1u << 20) {
        return 0;
    }
    try {
        const auto view = neforce::string_view(reinterpret_cast<const char*>(data), size);
        const auto message = neforce::dns::dns_message::parse(view);
        const auto wire = message.serialize();
        static_cast<void>(neforce::dns::dns_message::parse(wire));
    } catch (...) {
    }
    return 0;
}
