#ifndef NEFORCE_NETWORK_HTTP_HTTP3_QUIC_CRYPTO_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_QUIC_CRYPTO_HPP__

/**
 * @file quic_crypto.hpp
 * @brief QUIC / TLS 1.3 包保护与密钥派生
 */

#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/crypto/x509_store.hpp"
#include "NeForce/core/string/string_view.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct quic_crypto_exception
 * @brief QUIC 密码学操作异常
 */
NEFORCE_ERROR_BUILD_FINAL_CLASS(quic_crypto_exception, value_exception, "QUIC Crypto Error.")

/** @} */ // Exceptions

NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP3 HTTP/3
 * @{
 */

/**
 * @brief QUIC 包保护密钥
 */
struct NEFORCE_API quic_packet_keys {
    byte_t key[16] = {}; ///< AEAD key
    byte_t iv[12] = {};  ///< AEAD nonce 前缀
    byte_t hp[16] = {};  ///< Header Protection key
    bool valid = false;  ///< 是否已派生
};


/**
 * @brief TLS 1.3 HKDF-Expand-Label
 * @param secret 输入密钥
 * @param label 标签，不含 "tls13 " 前缀
 * @param context 上下文
 * @param length 输出长度
 * @return 输出字节
 */
NEFORCE_NODISCARD NEFORCE_API byte_vector quic_hkdf_expand_label(const byte_vector& secret, string_view label,
                                                                 const byte_vector& context, size_t length);

/**
 * @brief 从 32 字节 traffic secret 派生 QUIC key/iv/hp
 * @param secret traffic secret
 * @return 包保护密钥
 */
NEFORCE_NODISCARD NEFORCE_API quic_packet_keys quic_derive_packet_keys(const byte_vector& secret);

/**
 * @brief 派生 QUIC v1 Initial 密钥
 * @param destination_connection_id 客户端首个 Initial 的 DCID
 * @param client 输出客户端 Initial 密钥
 * @param server 输出服务端 Initial 密钥
 */
NEFORCE_API void quic_derive_initial_keys(const byte_vector& destination_connection_id, quic_packet_keys& client,
                                          quic_packet_keys& server);

/**
 * @brief AES-128-GCM 加密
 * @param key 16 字节密钥
 * @param nonce 12 字节 nonce
 * @param aad 附加认证数据
 * @param plaintext 明文
 * @param ciphertext 输出密文
 * @param tag 输出 16 字节 tag
 * @return 成功返回 true
 */
NEFORCE_API bool quic_aead_encrypt(const byte_t key[16], const byte_t nonce[12], const byte_vector& aad,
                                   const byte_vector& plaintext, byte_vector& ciphertext, byte_t tag[16]);

/**
 * @brief AES-128-GCM 解密
 * @param key 16 字节密钥
 * @param nonce 12 字节 nonce
 * @param aad 附加认证数据
 * @param ciphertext 密文
 * @param tag 16 字节 tag
 * @param plaintext 输出明文
 * @return 认证成功返回 true
 */
NEFORCE_API bool quic_aead_decrypt(const byte_t key[16], const byte_t nonce[12], const byte_vector& aad,
                                   const byte_vector& ciphertext, const byte_t tag[16], byte_vector& plaintext);

/**
 * @brief 计算 QUIC Header Protection mask
 * @param hp_key 16 字节 hp key
 * @param sample 16 字节采样
 * @param mask 输出 5 字节 mask
 * @return 成功返回 true
 */
NEFORCE_API bool quic_header_protection_mask(const byte_t hp_key[16], const byte_t sample[16], byte_t mask[5]);

/**
 * @brief 构造 QUIC AEAD nonce
 * @param iv 12 字节 IV
 * @param packet_number 包号
 * @param nonce 输出 12 字节 nonce
 */
NEFORCE_API void quic_make_nonce(const byte_t iv[12], uint64_t packet_number, byte_t nonce[12]);

/**
 * @brief TLS 1.3 握手密钥调度结果
 */
struct NEFORCE_API quic_tls13_key_schedule {
    byte_vector early_secret;     ///< Early Secret
    byte_vector handshake_secret; ///< Handshake Secret
    byte_vector master_secret;    ///< Master Secret
    byte_vector client_hs_secret; ///< client_handshake_traffic_secret
    byte_vector server_hs_secret; ///< server_handshake_traffic_secret
    byte_vector client_ap_secret; ///< client_application_traffic_secret_0
    byte_vector server_ap_secret; ///< server_application_traffic_secret_0
    byte_vector exporter_secret;  ///< exporter_master_secret
};

/**
 * @brief 执行 TLS 1.3 密钥调度
 * @param shared_secret X25519 共享密钥
 * @param hello_hash ClientHello..ServerHello 的 transcript hash
 * @param server_finished_hash ClientHello..server Finished 的 transcript hash
 * @return 密钥调度结果
 */
NEFORCE_NODISCARD NEFORCE_API quic_tls13_key_schedule quic_tls13_derive_secrets(
        const byte_vector& shared_secret, const byte_vector& hello_hash, const byte_vector& server_finished_hash);

/**
 * @brief 计算 TLS 1.3 Finished verify_data
 * @param base_secret handshake/application traffic secret
 * @param transcript_hash 截止当前握手消息的 transcript hash
 * @return 32 字节 verify_data
 */
NEFORCE_NODISCARD NEFORCE_API byte_vector quic_tls13_finished_verify_data(const byte_vector& base_secret,
                                                                          const byte_vector& transcript_hash);

/**
 * @brief 生成 X25519 密钥对
 * @param private_key 输出 32 字节私钥
 * @param public_key 输出 32 字节公钥
 * @return 成功返回 true
 */
NEFORCE_API bool quic_x25519_keypair(byte_vector& private_key, byte_vector& public_key);

/**
 * @brief 计算 X25519 共享密钥
 * @param private_key 32 字节私钥
 * @param peer_public_key 32 字节对端公钥
 * @param shared_secret 输出 32 字节共享密钥
 * @return 成功返回 true
 */
NEFORCE_API bool quic_x25519_shared_secret(const byte_vector& private_key, const byte_vector& peer_public_key,
                                           byte_vector& shared_secret);

/**
 * @brief 使用私钥对 TLS CertificateVerify 内容签名
 * @param private_key_pem 私钥 PEM 内容
 * @param content 待签名内容
 * @param signature 输出签名
 * @param scheme 输出 TLS SignatureScheme
 * @return 成功返回 true
 */
NEFORCE_API bool quic_tls13_sign(string_view private_key_pem, const byte_vector& content, byte_vector& signature,
                                 uint16_t& scheme);

/**
 * @brief 使用证书公钥验证 TLS CertificateVerify 签名
 * @param certificate_der DER 证书
 * @param scheme TLS SignatureScheme
 * @param content 被签名内容
 * @param signature 签名
 * @return 验证通过返回 true
 * @note 仅验证签名与证书公钥的对应关系，不校验证书链与主机名
 */
NEFORCE_API bool quic_tls13_verify(const byte_vector& certificate_der, uint16_t scheme, const byte_vector& content,
                                   const byte_vector& signature);

/**
 * @brief 校验证书链与主机名
 * @param certificate_chain DER 证书链，叶证书在前
 * @param store 信任库，用于定位可信根证书
 * @param hostname 期望主机名；为空表示跳过名称校验
 * @return 链有效且名称匹配时返回 true，空链、解析失败、无信任根、链签名错误、过期或主机名不匹配均返回 false
 * @note 根证书可缺省，此时由信任库提供
 */
NEFORCE_NODISCARD NEFORCE_API bool quic_tls13_verify_chain(const vector<byte_vector>& certificate_chain,
                                                           const x509_store& store, string_view hostname);

/**
 * @brief 校验证书链、主机名与 CertificateVerify 签名
 * @param certificate_chain DER 证书链，叶证书在前
 * @param store 信任库，用于定位可信根证书
 * @param hostname 期望主机名；为空表示跳过名称校验
 * @param scheme TLS SignatureScheme
 * @param content 被签名内容
 * @param signature 签名
 * @return 全部校验通过返回 true
 *
 * 先做链与名称校验，再用叶证书公钥验证签名。
 */
NEFORCE_NODISCARD NEFORCE_API bool quic_tls13_verify_peer(const vector<byte_vector>& certificate_chain,
                                                          const x509_store& store, string_view hostname,
                                                          uint16_t scheme, const byte_vector& content,
                                                          const byte_vector& signature);

/**
 * @brief 读取 PEM 证书并转换为 DER
 * @param certificate_pem PEM 内容
 * @param certificate_der 输出 DER
 * @return 成功返回 true
 * @note 仅取第一个证书，需要完整证书链时使用 quic_certificate_chain_to_der
 */
NEFORCE_API bool quic_certificate_to_der(string_view certificate_pem, byte_vector& certificate_der);

/**
 * @brief 读取 PEM 证书链并转换为 DER 列表
 * @param certificate_pem PEM 内容，可包含多个 CERTIFICATE 分块
 * @param certificate_chain 输出 DER 列表，顺序与 PEM 一致
 * @return 至少解析出一个证书且全部合法时返回 true
 */
NEFORCE_API bool quic_certificate_chain_to_der(string_view certificate_pem, vector<byte_vector>& certificate_chain);

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP3_QUIC_CRYPTO_HPP__
