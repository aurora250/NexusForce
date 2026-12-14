#ifndef NEFORCE_SRC_NETWORK_HTTP_PROXY_REVERSE_PROXY_INTERNAL_HPP__
#define NEFORCE_SRC_NETWORK_HTTP_PROXY_REVERSE_PROXY_INTERNAL_HPP__
#include <NeForce/network/http/proxy/reverse_proxy.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__
NEFORCE_BEGIN_INNER__

NEFORCE_NODISCARD NEFORCE_API http_status proxy_error_status(proxy_error error) noexcept;
NEFORCE_NODISCARD NEFORCE_API string proxy_error_body(proxy_error error);
NEFORCE_API void set_proxy_error_response(http_response& response, proxy_error error);
NEFORCE_NODISCARD NEFORCE_API const vector<string>& hop_by_hop_header_names();
NEFORCE_NODISCARD NEFORCE_API bool is_hop_by_hop_header(string_view name);
NEFORCE_NODISCARD NEFORCE_API vector<string> connection_option_tokens(string_view connection_value);
NEFORCE_API void strip_hop_by_hop_headers(flat_unordered_map<string, string>& headers);
NEFORCE_NODISCARD NEFORCE_API string append_via_value(string_view existing, string_view pseudonym,
                                                      string_view protocol = "1.1");
NEFORCE_API void append_via_header(flat_unordered_map<string, string>& headers, string_view pseudonym);
NEFORCE_NODISCARD NEFORCE_API optional<ip_address> resolve_backend_endpoint(const string& host, ports port);

NEFORCE_NODISCARD NEFORCE_API optional<string> build_origin_form_target(string_view path, string_view query);
NEFORCE_NODISCARD NEFORCE_API bool has_ambiguous_request_framing(const http_request& request) noexcept;
NEFORCE_NODISCARD NEFORCE_API string build_forward_request(const proxy_backend& backend, const http_request& request,
                                                           const proxy_forward_options& options);
NEFORCE_NODISCARD NEFORCE_API vector<http_cookie> collect_set_cookies(const vector<string>& values);
NEFORCE_API void build_forward_response(http_client_response&& from, http_response& to,
                                        const proxy_forward_options& options);
NEFORCE_NODISCARD NEFORCE_API optional<string> sanitize_raw_response(string_view raw,
                                                                     const proxy_forward_options& options);
NEFORCE_NODISCARD NEFORCE_API proxy_error classify_proxy_failure(milliseconds elapsed,
                                                                 milliseconds timeout_budget) noexcept;

NEFORCE_API void apply_response_transform(http_response& response, const proxy_response_transform& transform,
                                          string_view public_origin, string_view backend_origin);

NEFORCE_END_INNER__
NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
