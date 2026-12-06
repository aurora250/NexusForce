#ifndef NEFORCE_NETWORK_UTIL_MAIL_ADDRESS_HPP__
#define NEFORCE_NETWORK_UTIL_MAIL_ADDRESS_HPP__

/**
 * @file mail_address.hpp
 * @brief 邮件地址（addr-spec）解析与规范化
 *
 * 提供与 SMTP 信封和 RFC 5322 头部解耦的邮件地址值类型，
 * 负责 bare addr-spec 的语法校验、域名规范化与字符串化。
 */

#include "NeForce/core/string/string.hpp"
#include "NeForce/core/utility/optional.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup NetworkUtil 网络工具
 * @{
 */

/**
 * @class mail_address
 * @brief 邮件地址值类型
 *
 * 表示 RFC 5321/5322 的 bare addr-spec，即 `local-part@domain`，
 * 不含显示名、尖括号、注释或路由信息。
 *
 * 解析规则：
 * - local-part 支持 dot-atom 或带转义的 quoted-string
 * - domain 按 DNS 标签校验，并统一规范化为小写
 * - 拒绝 CR/LF、控制字符、空标签、首尾连字符和超长地址
 * - 不进行 IDN 转码，非 ASCII 地址由调用方先转换为 A-label
 */
class NEFORCE_API mail_address {
public:
    /**
     * @brief 默认构造空地址
     */
    mail_address() = default;

    /**
     * @brief 解析 bare 邮件地址
     * @param text 邮件地址文本
     * @return 解析成功返回地址对象，失败返回 none
     */
    NEFORCE_NODISCARD static optional<mail_address> parse(string_view text);

    /**
     * @brief 解析 bare 邮件地址
     * @param text 邮件地址文本
     * @return 解析后的地址对象
     * @throws value_exception 地址语法非法时抛出
     */
    NEFORCE_NODISCARD static mail_address from_string(string_view text);

    /**
     * @brief 检查地址是否有效
     * @return local-part 与 domain 均非空时返回 true
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept { return !local_part_.empty() && !domain_.empty(); }

    /**
     * @brief 布尔转换
     * @return 地址有效时返回 true
     */
    NEFORCE_NODISCARD explicit operator bool() const noexcept { return is_valid(); }

    /**
     * @brief 获取 local-part
     * @return local-part 原文
     */
    NEFORCE_NODISCARD const string& local_part() const noexcept { return local_part_; }

    /**
     * @brief 获取域名
     * @return 小写规范化的域名
     */
    NEFORCE_NODISCARD const string& domain() const noexcept { return domain_; }

    /**
     * @brief 转换为 `local-part@domain`
     * @return 规范化后的地址字符串
     */
    NEFORCE_NODISCARD string to_string() const;

    /**
     * @brief 地址相等比较
     * @param other 另一个地址
     * @return local-part 与域名都相等时返回 true
     */
    NEFORCE_NODISCARD bool operator==(const mail_address& other) const noexcept {
        return local_part_ == other.local_part_ && domain_ == other.domain_;
    }

    /**
     * @brief 地址不等比较
     * @param other 另一个地址
     * @return 不相等时返回 true
     */
    NEFORCE_NODISCARD bool operator!=(const mail_address& other) const noexcept { return !(*this == other); }

private:
    string local_part_; ///< 本地部分
    string domain_;     ///< 规范化域名
};

/** @} */ // NetworkUtil

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_UTIL_MAIL_ADDRESS_HPP__
