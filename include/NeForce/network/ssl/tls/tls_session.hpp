#ifndef NEFORCE_NETWORK_SSL_TLS_TLS_SESSION_HPP__
#define NEFORCE_NETWORK_SSL_TLS_TLS_SESSION_HPP__

/**
 * @file tls_session.hpp
 * @brief 不可变 TLS 会话票据
 */

#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/time/clocks.hpp"
#include "NeForce/network/ssl/tls/tls_types.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup SSL SSL/TLS
 * @{
 */

/**
 * @struct tls_session_verification
 * @brief 会话建立时缓存的证书校验条件
 */
struct tls_session_verification {
    string identity;                                                          ///< 对端证书校验身份（DNS 名称或 IP）
    bool verify_peer{false};                                                  ///< 建链时是否启用了对端证书校验
    bool ocsp_stapling{false};                                                ///< 建链时是否请求 OCSP stapling
    bool require_ocsp_stapling{false};                                        ///< 建链时是否要求 OCSP stapling
    size_t verify_depth{0};                                                   ///< 建链时使用的链深度上限
    ssl_revocation_policy revocation_policy{ssl_revocation_policy::required}; ///< 建链时的吊销策略
};

/**
 * @class tls_session
 * @brief 不可变 TLS 会话
 *
 * 用于 TLS 1.2 SessionId 与 TLS 1.3 会话票据的缓存和持久化。
 */
class NEFORCE_API tls_session {
public:
    /**
     * @brief 构造空会话
     */
    tls_session() noexcept;

    /**
     * @brief 创建会话
     * @param version 协商的协议版本
     * @param suite 协商的密码套件
     * @param id 会话标识
     * @param secret 主密钥或 PSK（1-64 字节）
     * @param ticket 会话票据（最多 65535 字节）
     * @param created 创建时间
     * @param lifetime 有效期，必须为正数
     * @param extended_master_secret 是否使用 RFC 7627 扩展主密钥
     * @param age_add 票据年龄混淆值，TLS 1.2 会话可置 0
     * @param client_certificate_fingerprint 建链时客户端证书叶子 DER 的 SHA-256 指纹，无客户端证书时为空
     * @return 参数合法时返回会话，否则返回空
     */
    NEFORCE_NODISCARD static optional<tls_session>
    create(tls_version version, tls_cipher_suite suite, const_byte_view id, const_byte_view secret,
           const_byte_view ticket, system_clock::time_point created, seconds lifetime,
           bool extended_master_secret = false, milliseconds age_add = milliseconds{0},
           const_byte_view client_certificate_fingerprint = const_byte_view());

    /**
     * @brief 检查会话是否非空
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 检查会话当前是否可恢复
     * @return 会话非空且未过期时返回 true
     */
    NEFORCE_NODISCARD bool resumable() const noexcept;

    /**
     * @brief 获取协商的协议版本
     */
    NEFORCE_NODISCARD tls_version version() const;

    /**
     * @brief 获取协商的密码套件
     */
    NEFORCE_NODISCARD tls_cipher_suite cipher_suite() const;

    /**
     * @brief 获取会话标识
     */
    NEFORCE_NODISCARD const_byte_view id() const noexcept;

    /**
     * @brief 获取主密钥或 PSK
     * @warning 返回内容属于敏感数据，调用方不得记录或长期保存
     */
    NEFORCE_NODISCARD const_byte_view secret() const noexcept;

    /**
     * @brief 获取会话票据
     */
    NEFORCE_NODISCARD const_byte_view ticket() const noexcept;

    /**
     * @brief 是否使用 RFC 7627 扩展主密钥
     */
    NEFORCE_NODISCARD bool extended_master_secret() const noexcept;

    /**
     * @brief 获取票据年龄混淆值
     * @return RFC 8446 定义的 ticket_age_add，非票据会话返回 0
     */
    NEFORCE_NODISCARD milliseconds age_add() const noexcept;

    /**
     * @brief 获取建链时客户端证书叶子 DER 的 SHA-256 指纹
     * @return 32 字节指纹，建链时未使用客户端证书返回空
     */
    NEFORCE_NODISCARD const_byte_view client_certificate_fingerprint() const noexcept;

    /**
     * @brief 获取建链时保存的对端证书链
     * @return 按 DER 编码保存的证书链，空会话或无对端证书返回空
     */
    NEFORCE_NODISCARD const vector<byte_vector>& peer_certificates() const noexcept;

    /**
     * @brief 返回附带对端证书链的会话副本
     * @param certificates 按 DER 编码保存的对端证书链
     * @return 附带证书链的会话，证书数量或大小非法时返回空会话
     */
    NEFORCE_NODISCARD tls_session with_peer_certificates(const vector<byte_vector>& certificates) const;

    /**
     * @brief 获取建链时缓存的证书校验条件
     * @return 未缓存校验条件时返回空
     */
    NEFORCE_NODISCARD optional<tls_session_verification> verification() const;

    /**
     * @brief 返回附带证书校验条件的会话副本
     * @param value 建链时缓存的证书校验条件
     * @return 参数非法时返回空会话
     */
    NEFORCE_NODISCARD tls_session with_verification(const tls_session_verification& value) const;

    /**
     * @brief 获取创建时间
     */
    NEFORCE_NODISCARD system_clock::time_point created() const;

    /**
     * @brief 获取有效期
     */
    NEFORCE_NODISCARD seconds lifetime() const;

    /**
     * @brief 获取过期时间
     */
    NEFORCE_NODISCARD system_clock::time_point expires() const;

    /**
     * @brief 序列化为稳定二进制格式
     * @return 会话序列化数据，空会话返回空
     */
    NEFORCE_NODISCARD byte_vector serialize() const;

    /**
     * @brief 从序列化数据恢复会话
     * @param data 序列化数据
     * @return 格式、长度或校验和非法时返回空
     */
    NEFORCE_NODISCARD static optional<tls_session> deserialize(const_byte_view data);

private:
    struct data;
    shared_ptr<const data> data_; ///< 不可变会话数据

    explicit tls_session(shared_ptr<const data> value) noexcept;
};

/** @} */ // SSL/TLS

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_TLS_TLS_SESSION_HPP__
