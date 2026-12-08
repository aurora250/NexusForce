#include <cstdint>
#include <NeForce/network/http/http2/http2_protocol.hpp>

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size == 0 || size > 1u << 20) {
        return 0;
    }

    using namespace neforce;
    using namespace neforce::http;

    try {
        hpack_decoder decoder;
        vector<hpack_header_field> fields;
        hpack_error error = hpack_error::none;

        const std::size_t split = size / 2u;
        (void) decoder.decode(data, split, fields, error);
        (void) decoder.decode(data + split, size - split, fields, error);

        http2_request_head_info info;
        (void) http2_validate_request_headers(fields, info);
        (void) http2_validate_settings({});

        hpack_encoder encoder;
        const auto encoded = encoder.encode(fields);

        hpack_decoder round_trip;
        vector<hpack_header_field> decoded;
        (void) round_trip.decode(encoded.data(), encoded.size(), decoded, error);
    } catch (...) {
    }

    return 0;
}
