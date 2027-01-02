#include "fuzz_tls_transport.hpp"
#include <cstdint>
using namespace neforce;

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size == 0 || size > 65535) {
        return 0;
    }
    try {
        ssl_context* context = neforce_fuzz::tls_client_context();
        if (context != nullptr) {
            neforce_fuzz::tls_stream_exchange(*context, false, reinterpret_cast<const byte_t*>(data), size);
        }
    } catch (...) {
    }
    return 0;
}
