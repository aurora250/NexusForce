#include <cstdint>
#include "../../src/network/http/websocket/websocket_internal.hpp"
#include <NeForce/network/http/websocket/websocket.hpp>

namespace {
    constexpr std::size_t max_fuzz_payload = 1u << 20;

    void exercise(const std::uint8_t* data, const std::size_t size, const bool expect_masked) {
        using namespace neforce;
        using namespace neforce::http;
        using namespace neforce::http::inner;

        ws_frame_header_info header;
        const ws_frame_error error =
                parse_frame_header(data, size, expect_masked, true, byte_size{max_fuzz_payload}, header);
        if (error != ws_frame_error::none || header.header_length > size) {
            return;
        }

        const std::size_t available = size - header.header_length;
        if (header.payload_length > available) {
            return;
        }

        const std::size_t payload_size = static_cast<std::size_t>(header.payload_length);
        const string payload{reinterpret_cast<const char*>(data + header.header_length), payload_size};
        (void) parse_close_payload(payload.view());
        (void) is_valid_utf8(payload.view());

        message_assembler assembler{byte_size{max_fuzz_payload}};
        (void) assembler.push(header, payload);
    }
} // namespace


NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size < 2 || size > max_fuzz_payload) {
        return 0;
    }

    try {
        exercise(data, size, (data[0] & 0x01u) != 0);
        exercise(data, size, true);
    } catch (...) {
    }

    return 0;
}
