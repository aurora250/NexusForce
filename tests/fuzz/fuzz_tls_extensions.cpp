#include "../../src/network/ssl/ssl_internal.hpp"
#include <NeForce/network/ssl/tls/tls_types.hpp>
#include <cstdint>

using namespace neforce;
using namespace neforce::inner;

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 1u << 20) {
        return 0;
    }
    const const_byte_view view(data, size);
    try {
        bool host_name_present = false;
        string hostname;
        (void) parse_sni_server_name_list(view, hostname, host_name_present);
        (void) is_valid_sni_hostname(string_view(reinterpret_cast<const char*>(data), size));

        string selected;
        (void) parse_alpn_selection(view, selected);
        (void) validate_certificate_authorities(view);
        (void) validate_oid_filters(view);

        vector<uint16_t> schemes;
        (void) parse_signature_algorithms_extension(view, schemes);
        bool requested = false;
        (void) parse_status_request_client_extension(view, requested);
        const_byte_view status_response;
        (void) parse_certificate_status(view, status_response);

        const optional<vector<tls_extension>> extensions = tls_parse_extensions(view);
        if (extensions) {
            const_byte_view found;
            for (const tls_extension& extension: *extensions) {
                (void) tls_find_extension(*extensions, extension.type, found);
                switch (extension.type) {
                    case extension_server_name:
                        (void) parse_sni_server_name_list(extension.value, hostname, host_name_present);
                        break;
                    case extension_alpn:
                        (void) parse_alpn_selection(extension.value, selected);
                        break;
                    case extension_certificate_authorities:
                        (void) validate_certificate_authorities(extension.value);
                        break;
                    case extension_oid_filters:
                        (void) validate_oid_filters(extension.value);
                        break;
                    case extension_signature_algorithms:
                    case extension_signature_algorithms_cert:
                        (void) parse_signature_algorithms_extension(extension.value, schemes);
                        break;
                    case extension_status_request:
                        (void) parse_status_request_client_extension(extension.value, requested);
                        break;
                    default:
                        break;
                }
            }
        }
    } catch (...) {
    }
    return 0;
}
