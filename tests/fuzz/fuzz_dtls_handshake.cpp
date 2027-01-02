#include "fuzz_tls_transport.hpp"
#include <cstdint>
using namespace neforce;

namespace {
    void append_framed_datagrams(const std::uint8_t* data, const std::size_t size, vector<byte_vector>& datagrams) {
        std::size_t offset = 0;
        while (offset + 2 <= size && datagrams.size() < 32) {
            const std::size_t length = (static_cast<std::size_t>(data[offset]) << 8) | data[offset + 1];
            offset += 2;
            if (length == 0 || offset + length > size) {
                break;
            }
            byte_vector datagram(length, 0);
            for (std::size_t index = 0; index < length; ++index) {
                datagram[index] = data[offset + index];
            }
            datagrams.push_back(move(datagram));
            offset += length;
        }
    }
} // namespace


NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size < 2 || size > 65535) {
        return 0;
    }
    try {
        vector<byte_vector> datagrams;
        append_framed_datagrams(data, size, datagrams);
        if (ssl_context* server12 = neforce_fuzz::dtls_server_context_12()) {
            neforce_fuzz::dtls_handshake_exchange(*server12, true, datagrams, false);
        }
        if (ssl_context* client12 = neforce_fuzz::dtls_client_context_12()) {
            neforce_fuzz::dtls_handshake_exchange(*client12, false, datagrams, false);
        }
        if (ssl_context* server13 = neforce_fuzz::dtls_server_context_13()) {
            neforce_fuzz::dtls_handshake_exchange(*server13, true, datagrams, true);
        }
        if (ssl_context* client13 = neforce_fuzz::dtls_client_context_13()) {
            neforce_fuzz::dtls_handshake_exchange(*client13, false, datagrams, true);
        }
    } catch (...) {
    }
    return 0;
}
