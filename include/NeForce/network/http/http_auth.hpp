#ifndef NEFORCE_NETWORK_HTTP_HTTP_AUTH_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_AUTH_HPP__

/**
 * @file http_auth.hpp
 * @brief HTTP Basic/Bearer 认证、JWT 校验、JWKS 与口令哈希适配
 */

#include "NeForce/core/utility/optional.hpp"
#include "NeForce/network/http/http_client_message.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @struct http_basic_credentials
 * @brief Basic 认证凭据
 */
struct NEFORCE_API http_basic_credentials {
    string username; ///< 用户名
    string password; ///< 密码
};


/**
 * @struct http_jwk
 * @brief 单个 JSON Web Key
 */
struct NEFORCE_API http_jwk {
    string kty; ///< 密钥类型，`RSA` 或 `EC`
    string kid; ///< 密钥标识
    string alg; ///< 该密钥期望的签名算法，可为空
    string use; ///< 用途，通常为 `sig`
    string n;   ///< RSA 模数（base64url）
    string e;   ///< RSA 公开指数（base64url）
    string crv; ///< EC 曲线名
    string x;   ///< EC 横坐标（base64url）
    string y;   ///< EC 纵坐标（base64url）
};

/**
 * @struct http_jwks
 * @brief JSON Web Key Set
 */
struct NEFORCE_API http_jwks {
    vector<http_jwk> keys; ///< 密钥集合

    /**
     * @brief 解析 JWKS JSON
     * @param json JWKS 文档
     * @return 解析成功返回密钥集，JSON 非法或缺少 `keys` 时返回空
     */
    NEFORCE_NODISCARD static optional<http_jwks> parse(string_view json);

    /**
     * @brief 按 kid 查找密钥
     * @param kid 密钥标识
     * @return 找到返回密钥指针，否则返回 nullptr
     * @note 返回的指针在所属 `http_jwks` 被修改或销毁后失效
     */
    NEFORCE_NODISCARD const http_jwk* find(string_view kid) const noexcept;
};


/**
 * @struct http_jwt_claims
 * @brief JWT 声明
 */
struct NEFORCE_API http_jwt_claims {
    string issuer;                             ///< iss
    string subject;                            ///< sub
    string audience;                           ///< aud 的第一个值
    vector<string> audiences;                  ///< aud 的全部值
    seconds expires_at = 0;                    ///< exp
    seconds not_before = 0;                    ///< nbf
    uint64_t issued_at = 0;                    ///< iat
    vector<string> roles;                      ///< roles
    flat_unordered_map<string, string> values; ///< 其他字符串声明
};

/**
 * @class http_jwt_verifier
 * @brief JWT 校验器
 *
 * 支持 HS256 共享密钥与 RS256/ES256 JWKS 公钥验签。
 *
 * 同时配置共享密钥与 JWKS 时，按 JWT 头部 `alg` 选择密钥来源，
 * 共享密钥永远不能用于 RS256/ES256，JWKS 公钥永远不能用于 HS256。
 */
class NEFORCE_API http_jwt_verifier {
private:
    string secret_;
    http_jwks jwks_;
    string issuer_;
    string audience_;
    vector<string> audiences_;
    seconds clock_skew_{60};

public:
    /**
     * @brief 构造未配置任何密钥的校验器
     */
    http_jwt_verifier();

    /**
     * @brief 使用 HS256 共享密钥构造
     * @param secret 共享密钥
     * @param issuer 期望的 iss，空表示不校验
     * @param audience 期望的 aud，空表示不校验
     */
    http_jwt_verifier(string secret, string issuer = {}, string audience = {});

    /**
     * @brief 使用 JWKS 构造
     * @param keys 公钥集合
     * @param issuer 期望的 iss，空表示不校验
     * @param audience 期望的 aud，空表示不校验
     */
    http_jwt_verifier(http_jwks keys, string issuer = {}, string audience = {});

    /**
     * @brief 设置 HS256 共享密钥
     * @param secret 共享密钥
     */
    void set_secret(string secret);

    /**
     * @brief 设置 JWKS
     * @param keys 公钥集合
     */
    void set_jwks(http_jwks keys);

    /**
     * @brief 从 JSON 设置 JWKS
     * @param json JWKS 文档
     * @return 解析并设置成功返回 true
     */
    NEFORCE_NODISCARD bool set_jwks_json(string_view json);

    /**
     * @brief 设置期望的 iss
     * @param issuer 期望值，空表示不校验
     */
    void set_issuer(string issuer);

    /**
     * @brief 设置期望的 aud
     * @param audience 期望值，空表示不校验
     */
    void set_audience(string audience);

    /**
     * @brief 设置多个可接受的 aud
     * @param audiences 期望值列表，非空时优先于单个 audience
     */
    void set_audiences(vector<string> audiences);

    /**
     * @brief 设置时钟容差
     * @param sec 允许的秒数偏差
     */
    void set_clock_skew(seconds sec) noexcept;

    /**
     * @brief 校验 JWT
     * @param token JWT 紧凑序列化字符串
     * @param claims 输出声明，校验失败时不保证内容有意义
     * @param now Unix 秒，0 表示当前时间
     * @return 验签与声明校验全部通过返回 true
     */
    bool verify(string_view token, http_jwt_claims& claims, uint64_t now = 0) const;
};


/**
 * @brief 解析 Authorization: Basic
 * @param header 头值
 * @return 凭据，失败返回空
 */
NEFORCE_NODISCARD NEFORCE_API optional<http_basic_credentials> http_parse_basic(string_view header);

/**
 * @brief 解析 Authorization: Bearer
 * @param header 头值
 * @return token，失败返回空
 */
NEFORCE_NODISCARD NEFORCE_API optional<string> http_parse_bearer(string_view header);

/**
 * @brief 生成单个 WWW-Authenticate challenge
 * @param scheme Basic/Bearer
 * @param realm 域
 * @param error 可选 error
 * @return 头值
 */
NEFORCE_NODISCARD NEFORCE_API string http_www_authenticate(string_view scheme, string_view realm,
                                                           string_view error = {});

/**
 * @brief 拼接多个 WWW-Authenticate challenge
 * @param challenges challenge 列表，按给定顺序以逗号分隔拼接
 * @return 适合写入单个 `WWW-Authenticate` 头的值
 * @note 调用方可先用单 challenge 重载生成每一项，再拼接 Basic 与 Bearer
 */
NEFORCE_NODISCARD NEFORCE_API string http_www_authenticate(const vector<string>& challenges);


/**
 * @class http_rbac
 * @brief 角色到权限的访问控制
 */
class NEFORCE_API http_rbac {
private:
    flat_unordered_map<string, vector<string>> permissions_;

public:
    /**
     * @brief 授予角色权限
     * @param role 角色
     * @param permission 权限，`*` 表示通配
     */
    void grant(const string& role, const string& permission);

    /**
     * @brief 判断角色集合是否拥有权限
     * @param roles 角色集合
     * @param permission 权限
     * @return 允许返回 true
     */
    NEFORCE_NODISCARD bool allowed(const vector<string>& roles, string_view permission) const;
};


/**
 * @enum http_password_scheme
 * @brief 口令哈希方案
 */
enum class http_password_scheme : uint8_t {
    pbkdf2_sha256, ///< PBKDF2-HMAC-SHA256
    bcrypt,        ///< bcrypt（`$2b$` 格式）
    argon2id,      ///< Argon2id
    unknown        ///< 无法识别的方案
};

/**
 * @class http_password_hash
 * @brief 口令哈希适配层
 */
class NEFORCE_API http_password_hash {
public:
    /**
     * @brief 默认 PBKDF2 迭代次数
     * @return 迭代次数
     */
    NEFORCE_NODISCARD static uint32_t default_iterations() noexcept { return 210000; }

    /**
     * @brief 默认 bcrypt cost
     * @return cost
     */
    NEFORCE_NODISCARD static uint32_t default_bcrypt_cost() noexcept { return 12; }

    /**
     * @brief 计算口令哈希
     * @param password 口令
     * @param scheme 哈希方案
     * @param work_factor PBKDF2 迭代次数或 bcrypt cost，0 表示默认值
     * @return 成功返回编码后的哈希，参数非法或方案不支持时返回空
     */
    NEFORCE_NODISCARD static optional<string> hash(string_view password,
                                                   http_password_scheme scheme = http_password_scheme::pbkdf2_sha256,
                                                   uint32_t work_factor = 0);

    /**
     * @brief 校验口令
     * @param password 口令
     * @param encoded 已编码的哈希
     * @return 匹配返回 true，格式非法、方案不支持或不匹配返回 false
     */
    NEFORCE_NODISCARD static bool verify(string_view password, string_view encoded) noexcept;

    /**
     * @brief 判断哈希是否需要按当前策略重新计算
     * @param encoded 已编码的哈希
     * @param work_factor 目标工作因子，0 表示默认值
     * @return 需要重算返回 true
     */
    NEFORCE_NODISCARD static bool needs_rehash(string_view encoded, uint32_t work_factor = 0) noexcept;

    /**
     * @brief 识别哈希方案
     * @param encoded 已编码的哈希
     * @return 识别出的方案，无法识别时返回 `unknown`
     */
    NEFORCE_NODISCARD static http_password_scheme scheme_of(string_view encoded) noexcept;
};

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_AUTH_HPP__
