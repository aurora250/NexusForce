#ifndef NEFORCE_NETWORK_HTTP_OIDC_FILTER_HPP__
#define NEFORCE_NETWORK_HTTP_OIDC_FILTER_HPP__

/**
 * @file oidc_filter.hpp
 * @brief OIDC Authorization Code + PKCE 过滤器
 *
 * 可插拔 OIDC 依赖方（RP）适配。
 */

#include "NeForce/network/http/filter/http_filter.hpp"
#include "NeForce/network/http/http_auth.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

class http_server;

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @addtogroup HTTPFilter HTTP 过滤器
 * @{
 */

/**
 * @struct oidc_config
 * @brief OIDC 客户端配置
 */
struct NEFORCE_API oidc_config {
    string issuer;                            ///< OpenID Provider issuer
    string client_id;                         ///< 客户端 ID
    string client_secret;                     ///< 客户端密钥
    string redirect_uri;                      ///< 回调绝对 URI
    string scopes{"openid profile email"};    ///< 空格分隔的 scope
    string authorization_endpoint;            ///< 授权端点
    string token_endpoint;                    ///< token 端点
    string jwks_uri;                          ///< JWKS 地址
    string userinfo_endpoint;                 ///< userinfo 端点
    string cookie_name{"oidc_state"};         ///< state/nonce 短期 Cookie 名
    string callback_path{"/oidc/callback"};   ///< 回调路径
    string cookie_secret;                     ///< Cookie HMAC 密钥，空则使用 client_secret，多实例部署必须配置
    string id_token_hs256_secret;             ///< ID Token HS256 测试/私有密钥，空则使用 JWKS
    string end_session_endpoint;              ///< 登出后跳转地址，空则跳转 `/`
    seconds state_ttl{300};                   ///< state/nonce Cookie 有效期
    seconds clock_skew{60};                   ///< exp/nbf 时钟容差
    seconds jwks_refresh_interval{300};       ///< JWKS 自动刷新间隔
    seconds default_access_token_ttl{300};    ///< token 未提供 expires_in 且无 id_token exp 时的有效期，<=0 表示拒绝
    bool enable_pkce{true};                   ///< 是否启用 PKCE（S256）
    bool enabled{true};                       ///< 是否启用过滤器
    bool require_stable_cookie_secret{false}; ///< 为 true 时 cookie_secret 与 client_secret 均为空将拒绝登录
};

/**
 * @struct oidc_token_result
 * @brief token 端点响应
 */
struct NEFORCE_API oidc_token_result {
    string access_token;   ///< access_token
    string id_token;       ///< id_token
    string refresh_token;  ///< refresh_token
    string token_type;     ///< token_type
    seconds expires_in{0}; ///< expires_in，0 表示未提供
};

/**
 * @struct oidc_token_request
 * @brief token 交换请求
 */
struct NEFORCE_API oidc_token_request {
    string code;          ///< 授权码
    string code_verifier; ///< PKCE code_verifier
    string refresh_token; ///< refresh_token
    bool refresh{false};  ///< 是否为刷新请求
};

/**
 * @brief 可注入的 token 交换器
 * @param request OIDC 交换请求
 * @return OIDC 交换响应
 *
 * `oidc_token_request.refresh == true` 时表示刷新，否则为授权码交换。
 */
using oidc_token_exchanger = function<optional<oidc_token_result>(const oidc_token_request& request)>;


/**
 * @class oidc_filter
 * @brief OIDC 登录过滤器
 *
 * 未认证请求被 302 重定向到授权端点，
 * 回调路径校验签名 Cookie 中的 state/nonce、交换 code、校验 id_token，
 * 并把 token 与 claims 写入 `request.session`。
 *
 * @note 生产环境应调用 bind_session_rotator(server) 绑定 `http_server::regenerate_session`
 * @warning 多实例部署必须配置 cookie_secret，或设置 require_stable_cookie_secret=true 强制拒绝
 */
class NEFORCE_API oidc_filter final : public http_filter {
public:
    /**
     * @brief 构造过滤器
     * @param config OIDC 配置
     */
    explicit oidc_filter(oidc_config config = {});

    /**
     * @brief 获取配置
     */
    NEFORCE_NODISCARD const oidc_config& config() const noexcept { return config_; }

    /**
     * @brief 设置 token 交换器
     * @param exchanger 交换器，空表示使用内置 HTTP 客户端
     */
    void set_token_exchanger(oidc_token_exchanger exchanger);

    /**
     * @brief 设置 ID Token 的 JWKS
     * @param keys 公钥集合
     */
    void set_jwks(http_jwks keys);

    /**
     * @brief 设置 ID Token 的 HS256 共享密钥
     * @param secret 共享密钥，空表示使用 JWKS
     */
    void set_id_token_secret(string secret);

    /**
     * @brief 设置登录成功后的会话轮换回调
     * @param rotator 回调，通常绑定 `http_server::regenerate_session`，返回 false 时登录失败
     *
     * 回调查找不到可用会话时必须返回 false，未设置时只轮换 CSRF token 而不轮换会话 ID。
     */
    void set_session_rotator(function<bool(http_request&)> rotator);

    /**
     * @brief 绑定 http_server 的 store-aware 会话轮换
     * @param server 所属 HTTP 服务器，生命周期必须长于本过滤器
     * @note 绑定后登录/刷新成功会原子轮换会话 ID
     * @warning 生产环境必须调用此方法，未绑定时不会轮换会话 ID
     */
    void bind_session_rotator(http_server& server);

    /**
     * @brief 当前 Cookie HMAC 密钥是否跨实例稳定
     * @return cookie_secret 或 client_secret 非空返回 true，使用每进程随机密钥返回 false
     */
    NEFORCE_NODISCARD bool has_stable_cookie_key() const noexcept { return !cookie_key_ephemeral_; }

    /**
     * @brief 构造授权 URL
     * @param state CSRF state
     * @param nonce OIDC nonce
     * @param code_verifier PKCE code_verifier，enable_pkce=false 时忽略
     * @return 授权端点 URL
     */
    NEFORCE_NODISCARD string authorization_url(string_view state, string_view nonce, string_view code_verifier) const;

    /**
     * @brief 开始登录
     * @param request 请求
     * @param response 响应
     * @return 成功返回 true
     */
    bool begin_login(http_request& request, http_response& response);

    /**
     * @brief 处理回调请求
     * @param request 回调请求
     * @param response 响应
     * @return 认证成功返回 true；失败返回 false 并设置 400
     */
    bool handle_callback(http_request& request, http_response& response);

    /**
     * @brief 判断会话是否已认证
     * @param request 请求
     * @return 存在未过期的 access token/id token 返回 true
     */
    NEFORCE_NODISCARD bool is_authenticated(http_request& request) const;

    /**
     * @brief 使用 refresh_token 刷新会话
     * @param request 请求
     * @return 刷新成功返回 true
     */
    bool refresh(http_request& request);

    /**
     * @brief 清理会话认证状态
     * @param request 请求
     * @return 清理前存在认证状态返回 true
     */
    bool logout(http_request& request);

    /**
     * @brief 清理会话并 302 到登出地址
     * @param request 请求
     * @param response 响应
     */
    void logout(http_request& request, http_response& response);

    /**
     * @brief 计算 PKCE S256 challenge
     * @param verifier code_verifier
     * @return 无填充 base64url 的 SHA-256
     */
    NEFORCE_NODISCARD static string pkce_code_challenge(string_view verifier);

    /**
     * @brief 生成 PKCE code_verifier
     * @return 43-128 字符的 base64url 字符串
     */
    NEFORCE_NODISCARD static string generate_pkce_verifier();

    bool pre_filter(http_request& request, http_response& response) override;
    void do_filter(http_request& /*request*/, http_response& /*response*/) override {}
    NEFORCE_NODISCARD string name() const override { return "oidc_filter"; }

private:
    oidc_config config_;
    mutable mutex mutex_;
    mutable mutex jwks_mutex_;
    oidc_token_exchanger exchanger_;
    mutable http_jwks jwks_;
    mutable bool jwks_loaded_{false};
    mutable milliseconds jwks_fetched_at_{0};
    mutable milliseconds jwks_attempt_at_{0};
    function<bool(http_request&)> session_rotator_;
    string id_token_secret_;
    string cookie_key_;
    bool cookie_key_ephemeral_{false};

    NEFORCE_NODISCARD bool refresh_jwks() const;
    NEFORCE_NODISCARD bool ensure_jwks_for(string_view id_token) const;
    NEFORCE_NODISCARD optional<oidc_token_result> exchange(const oidc_token_request& request) const;
    NEFORCE_NODISCARD bool verify_id_token(string_view id_token, string_view expected_nonce,
                                           http_jwt_claims& claims) const;
    NEFORCE_NODISCARD bool store_tokens(http_request& request, const oidc_token_result& result,
                                        string_view expected_nonce, bool require_id_token);
    void clear_session(http_request& request) const;
    void set_state_cookie(http_request& request, http_response& response, const string& payload) const;
    void clear_state_cookie(http_request& request, http_response& response) const;
    NEFORCE_NODISCARD optional<string> read_state_cookie(const http_request& request) const;
};

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_OIDC_FILTER_HPP__
