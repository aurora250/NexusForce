#include <cstdint>
#include <NeForce/network/http/http_server_message.hpp>

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 1u << 20) {
        return 0;
    }

    using namespace neforce;
    using namespace neforce::http;

    const string_view input{size == 0 ? "" : reinterpret_cast<const char*>(data), size};
    try {
        const http_request request = http_request::parse(input);
        const string serialized = request.to_string();
        (void) http_request::parse(serialized.view());
    } catch (...) {
    }

    try {
        http_server_response response;
        response.status = http_status::ok;
        response.status_message = "OK";
        if (size > 0) {
            response.body.assign(reinterpret_cast<const char*>(data), size);
        }
        response.chunked_encoding = (size % 2u) != 0;
        response.trailers["x-fuzz"] = "1";
        (void) response.to_string();
    } catch (...) {
    }
    return 0;
}
