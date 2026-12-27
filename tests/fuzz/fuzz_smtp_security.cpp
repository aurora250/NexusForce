#include <cstdint>
#include <NeForce/network/smtp/smtp_security.hpp>

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 1u << 18) {
        return 0;
    }
    using namespace neforce;
    using namespace neforce::smtp;
    const string_view input{size == 0 ? "" : reinterpret_cast<const char*>(data), size};
    dns::dns_resolver resolver;
    try {
        spf_checker checker(resolver, [input](const string_view, const dns::dns_record::raw) -> optional<string> {
            return optional<string>(string(input));
        });
        (void) checker.check("192.0.2.1", "mail.example.com", "sender@example.com");
    } catch (...) {
    }
    try {
        dkim_verifier verifier(
                resolver, [input](const string_view) -> optional<string> { return optional<string>(string(input)); });
        (void) verifier.verify(input);
    } catch (...) {
    }
    try {
        dmarc_evaluator evaluator(
                resolver, [input](const string_view) -> optional<string> { return optional<string>(string(input)); });
        spf_result spf;
        dkim_result dkim;
        (void) evaluator.evaluate("example.com", spf, dkim);
    } catch (...) {
    }
    return 0;
}
