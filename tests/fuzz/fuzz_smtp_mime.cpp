#include <cstdint>
#include <NeForce/network/smtp/smtp_mime.hpp>

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 1u << 18) {
        return 0;
    }
    using namespace neforce;
    using namespace neforce::smtp;
    const string_view input{size == 0 ? "" : reinterpret_cast<const char*>(data), size};
    try {
        const smtp_mime_message parsed = smtp_mime_message::parse(input);
        const string formatted = parsed.format();
        (void) smtp_mime_message::parse(formatted.view());
    } catch (...) {
    }
    try {
        (void) decode_rfc2047(input);
    } catch (...) {
    }
    try {
        (void) quote_printable_decode(input);
    } catch (...) {
    }
    try {
        (void) encode_rfc2047(input);
    } catch (...) {
    }
    return 0;
}
