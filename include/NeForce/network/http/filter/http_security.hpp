#ifndef NEFORCE_NETWORK_HTTP_HTTP_SECURITY_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_SECURITY_HPP__

/**
 * @file http_security.hpp
 * @brief HTTP安全头过滤器
 *
 * 提供自动注入HTTP安全响应头的过滤器，用于防护常见的Web攻击。
 * 支持的header：HSTS, X-Frame-Options, X-Content-Type-Options,
 * CSP, X-XSS-Protection, Referrer-Policy, Permissions-Policy
 */

#include "NeForce/network/http/filter/http_filter.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @addtogroup HTTPFilter HTTP 过滤器
 * @{
 */

/**
 * @class security_headers_filter
 * @brief HTTP安全头过滤器
 *
 * 自动在所有响应中注入安全相关的HTTP头。
 * 默认启用所有安全头并提供合理默认值，每个header可单独禁用。
 * 在post_filter阶段执行，不阻断请求流程。
 */
class NEFORCE_API security_headers_filter final : public http_filter {
public:
    bool enable_hsts = true;             ///< 强制浏览器使用HTTPS
    seconds hsts_max_age{31536000};      ///< 默认1年
    bool hsts_include_subdomains = true; ///< 是否包含子域名
    bool hsts_preload = false;           ///< 是否加入HSTS preload列表

    bool enable_frame_options = true;  ///< X-Frame-Options 防止 Clickjacking
    string frame_option_value{"DENY"}; ///< DENY | SAMEORIGIN | ALLOW-FROM uri

    bool enable_content_type_options = true; ///< X-Content-Type-Options 防止MIME类型嗅探

    bool enable_csp = true;                 ///< Content-Security-Policy 字段开关
    string csp_value{"default-src 'self'"}; ///< Content-Security-Policy 字段

    bool enable_xss_protection = false;           ///< X-XSS-Protection 字段开关
    string xss_protection_value{"1; mode=block"}; ///< X-XSS-Protection 字段

    bool enable_referrer_policy = true;                              ///< Referrer-Policy 字段开关
    string referrer_policy_value{"strict-origin-when-cross-origin"}; ///< Referrer-Policy 字段

    bool enable_permissions_policy = true;                                       ///< Permissions-Policy 字段开关
    string permissions_policy_value{"geolocation=(), microphone=(), camera=()"}; ///< Permissions-Policy 字段

    bool pre_filter(http_request& request, http_response& response) override { return true; }
    void post_filter(http_request& request, http_response& response) override;
    void do_filter(http_request& request, http_response& response) override {}
    NEFORCE_NODISCARD string name() const override { return "security_headers_filter"; }
};

// TODO: OAuth2 / OIDC authentication filter — implement Authorization Code, Client Credentials, PKCE flows with token validation
// TODO: JWT token filter — parse, validate (exp/nbf/iss/aud), and extract claims from Bearer tokens; support JWKS key rotation
// TODO: Role-based access control (RBAC) filter — @PreAuthorize-style method/route-level role & permission checking
// TODO: Password encoding utilities — BCrypt, Argon2id, PBKDF2 hashing with salt generation and constant-time verification

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_SECURITY_HPP__
