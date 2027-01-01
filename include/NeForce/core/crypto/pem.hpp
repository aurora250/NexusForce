#ifndef NEFORCE_CORE_CRYPTO_PEM_HPP__
#define NEFORCE_CORE_CRYPTO_PEM_HPP__

/**
 * @file pem.hpp
 * @brief PEM 编解码
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/string/string.hpp"
#include "NeForce/core/utility/optional.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @struct pem_block
 * @brief 单个 PEM 分块
 */
struct pem_block {
    string label;    ///< 分块标签
    byte_vector der; ///< Base64 解码的 DER 字节
};

/**
 * @brief 解码文本中的第一个 PEM 分块
 * @param text 可包含前导说明文本的 PEM 文本
 * @return 成功时返回分块，找不到合法分块或 Base64 非法时返回空
 */
NEFORCE_NODISCARD NEFORCE_API optional<pem_block> pem_decode(string_view text);

/**
 * @brief 从游标位置解码下一个 PEM 分块
 * @param text 输入文本游标，成功时更新为已消费内容之后的位置
 * @return 成功时返回分块，找不到合法分块或 Base64 非法时返回空
 */
NEFORCE_NODISCARD NEFORCE_API optional<pem_block> pem_decode_next(string_view& text);

/**
 * @brief 生成 PEM 文本
 * @param label 分块标签
 * @param der DER 字节
 * @return 每行 64 字符并以换行结尾的 PEM 文本
 * @throws value_exception 标签为空或包含非法字符时抛出
 */
NEFORCE_NODISCARD NEFORCE_API string pem_encode(string_view label, const_byte_view der);

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_PEM_HPP__
