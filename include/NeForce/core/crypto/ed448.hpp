#ifndef NEFORCE_CORE_CRYPTO_ED448_HPP__
#define NEFORCE_CORE_CRYPTO_ED448_HPP__

/**
 * @file ed448.hpp
 * @brief RFC 8032 Ed448 签名
 *
 * 提供基于 edwards448 曲线的 Ed448（PureEdDSA）签名算法实现。
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/memory/memory_view.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @brief Ed448 私钥种子
 */
using ed448_private_key = array<byte_t, 57>;

/**
 * @brief Ed448 公钥
 */
using ed448_public_key = array<byte_t, 57>;

/**
 * @brief Ed448 签名
 */
using ed448_signature = array<byte_t, 114>;


/**
 * @class ed448
 * @brief RFC 8032 Ed448 签名
 *
 * Ed448 是 EdDSA 在 edwards448 曲线上的实例，安全强度约 224 位，
 * 使用 SHAKE256 作为哈希函数，签名长度 114 字节。
 *
 * @section standards 遵循的国际标准
 * - **IETF RFC 8032**：Edwards-Curve Digital Signature Algorithm (EdDSA)
 *   https://www.rfc-editor.org/rfc/rfc8032.html
 * - **IETF RFC 7748**：Elliptic Curves for Security（edwards448 参数）
 *   https://www.rfc-editor.org/rfc/rfc7748.html
 *
 * @section parameters 曲线参数
 * | 参数 | 取值                                                        |
 * |------|-------------------------------------------------------------|
 * | p    | 2^448 - 2^224 - 1                                           |
 * | d    | -39081 mod p                                                |
 * | a    | 1                                                           |
 * | L    | 2^446 - 13818066809895115352007386748515426880336692474882178609894547503885 |
 * | 编码 | 57 字节小端，低 448 位为 y，bit 455 为 x 符号位              |
 * | 哈希 | SHAKE256(dom4 || ... , 114)                                  |
 * @{
 */
class NEFORCE_API ed448 {
public:
    /**
     * @brief 生成随机私钥种子
     * @return 57 字节随机私钥种子
     */
    NEFORCE_NODISCARD static ed448_private_key generate_private();

    /**
     * @brief 从私钥种子计算公钥
     * @param private_key 57 字节私钥种子
     * @return 57 字节压缩公钥
     */
    NEFORCE_NODISCARD static ed448_public_key public_from_private(const ed448_private_key& private_key);

    /**
     * @brief 判断公钥是否合法
     * @param public_key 57 字节压缩公钥
     * @return 规范编码、非 identity 且属于素数阶子群时返回 true
     *
     * edwards448 群阶为 4L。校验要求 [L]A 为单位元，以拒绝 identity 及所有带小阶分量的点。
     */
    NEFORCE_NODISCARD static bool is_valid_public_key(const ed448_public_key& public_key);

    /**
     * @brief 对消息签名
     * @param private_key 57 字节私钥种子
     * @param message 待签名消息
     * @return 114 字节签名（R || S）
     */
    NEFORCE_NODISCARD static ed448_signature sign(const ed448_private_key& private_key, const_byte_view message);

    /**
     * @brief 验证签名
     * @param public_key 57 字节压缩公钥
     * @param message 被签名消息
     * @param signature 114 字节签名（R || S）
     * @return 验证通过返回 true；长度错误、点解码失败、S 越界或等式不成立返回 false
     */
    NEFORCE_NODISCARD static bool verify(const ed448_public_key& public_key, const_byte_view message,
                                         const_byte_view signature);
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_ED448_HPP__
