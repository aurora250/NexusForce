#ifndef NEFORCE_CORE_CRYPTO_BIGINT_HPP__
#define NEFORCE_CORE_CRYPTO_BIGINT_HPP__

/**
 * @file bigint.hpp
 * @brief 无符号大整数与恒定时间模运算
 *
 * 提供任意精度无符号整数、模加/模减/模乘/模幂/模逆，
 * 内部表示宽度由公开输入长度/操作宽度决定并保持不变，所有运算使用固定循环与掩码选择。
 * 适用于 ECDSA/ECDH、EdDSA 与 RSA 私钥运算。
 */

#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/memory/secure_allocator.hpp"
#include "NeForce/core/utility/optional.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @class bigint
 * @brief 无符号任意精度整数
 *
 * 按公开元数据执行固定循环，不以秘密数值的大小、前导零、零/奇偶等数值属性决定控制流、循环次数或内存索引。
 * limb 宽度只由公开输入长度与操作宽度决定，运算结果保留该公开宽度而不按值裁剪。
 */
class NEFORCE_API bigint {
public:
    using allocator_type = secure_allocator<uint32_t>;
    using limb_vector = vector<uint32_t, allocator_type>;

public:
    /**
     * @brief 构造 0
     */
    bigint();

    /**
     * @brief 从 64 位无符号整数构造
     * @param value 数值
     */
    explicit bigint(uint64_t value);

    bigint(const bigint& other);
    bigint(bigint&& other) noexcept;

    bigint& operator=(const bigint& other);
    bigint& operator=(bigint&& other) noexcept;

    ~bigint();

    /**
     * @brief 从字节序列构造
     * @param data 字节序列
     * @param big_endian 是否大端
     * @return 构造结果
     *
     * 数值忽略前导零，内部 limb 宽度由输入字节长度决定并保留。
     *
     * @throws value_exception 输入超过 2048 字节时抛出
     * @note 输入长度属于公开信息，不应由秘密值的大小决定
     */
    NEFORCE_NODISCARD static bigint from_bytes(const_byte_view data, bool big_endian = true);

    /**
     * @brief 导出为字节序列
     * @param length 目标字节数，0 表示最短表示
     * @param big_endian 是否大端
     * @return 字节序列，0 在最短表示下输出单字节 0x00
     * @throws value_exception 目标长度不足以容纳数值时抛出
     */
    NEFORCE_NODISCARD byte_vector to_bytes(size_t length = 0, bool big_endian = true) const;

    /**
     * @brief 判断是否为零
     * @return 数值为零返回 true
     */
    NEFORCE_NODISCARD bool is_zero() const noexcept;

    /**
     * @brief 判断奇偶性
     * @return 数值为奇数返回 true
     */
    NEFORCE_NODISCARD bool is_odd() const noexcept;

    /**
     * @brief 获取有效位长度
     * @return 最高非零位下标加一，零返回 0
     */
    NEFORCE_NODISCARD size_t bit_length() const noexcept;

    /**
     * @brief 读取指定位
     * @param index 位下标
     * @return 该位是否为 1，越界返回 false
     */
    NEFORCE_NODISCARD bool bit(size_t index) const noexcept;

    /**
     * @brief 比较两个整数
     * @param other 另一个整数
     * @return 小于返回 -1，等于返回 0，大于返回 1
     */
    NEFORCE_NODISCARD int compare(const bigint& other) const noexcept;

    /**
     * @brief 加法
     * @throws value_exception 结果超过 16384 位时抛出
     */
    NEFORCE_NODISCARD bigint add(const bigint& other) const;

    /**
     * @brief 减法
     * @throws value_exception 被减数小于减数时抛出
     */
    NEFORCE_NODISCARD bigint sub(const bigint& other) const;

    /**
     * @brief 乘法
     * @throws value_exception 结果超过 16384 位时抛出
     */
    NEFORCE_NODISCARD bigint mul(const bigint& other) const;

    /**
     * @brief 左移
     * @param bits 位数
     * @throws value_exception 结果超过 16384 位时抛出
     */
    NEFORCE_NODISCARD bigint shl(size_t bits) const;

    /**
     * @brief 右移
     * @param bits 位数
     */
    NEFORCE_NODISCARD bigint shr(size_t bits) const;

    /**
     * @brief 带余除法
     * @param dividend 被除数
     * @param divisor 除数
     * @param quotient 输出商
     * @param remainder 输出余数
     * @throws value_exception 除数为 0 时抛出
     */
    static void div_mod(const bigint& dividend, const bigint& divisor, bigint& quotient, bigint& remainder);

    /**
     * @brief 取模
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD bigint mod(const bigint& modulus) const;

    /**
     * @brief 模加
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD bigint mod_add(const bigint& other, const bigint& modulus) const;

    /**
     * @brief 模减
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD bigint mod_sub(const bigint& other, const bigint& modulus) const;

    /**
     * @brief 模乘
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD bigint mod_mul(const bigint& other, const bigint& modulus) const;

    /**
     * @brief 模幂
     * @param exponent 指数
     * @param modulus 模数
     * @return base^exponent mod modulus
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD bigint mod_exp(const bigint& exponent, const bigint& modulus) const;

    /**
     * @brief 模幂
     * @param exponent 指数，必须是公开值
     * @param modulus 模数
     * @return base^exponent mod modulus
     * @throws value_exception 模数为 0 时抛出
     * @note 秘密指数不得使用本接口
     */
    NEFORCE_NODISCARD bigint mod_exp_public(const bigint& exponent, const bigint& modulus) const;

    /**
     * @brief 模逆
     * @param modulus 模数
     * @return 逆元；不存在时返回空
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD optional<bigint> mod_inverse(const bigint& modulus) const;

    /**
     * @brief 常数时间条件赋值
     * @param other 候选值
     * @param condition 为 true 时取 other，否则保持自身
     */
    void conditional_assign(const bigint& other, bool condition);

    /**
     * @brief 清零并清空内部 limb
     * @note 用于私钥材料等敏感对象的显式销毁
     */
    void clear();

private:
    limb_vector limbs_;

    explicit bigint(limb_vector limbs);
    static bigint from_fixed(const uint32_t* source, size_t width);

    void assign_fixed(const uint32_t* source, size_t width);
    void conditional_assign_mask(const bigint& other, uint32_t mask);
    NEFORCE_NODISCARD bigint mod_exp_internal(const bigint& exponent, const bigint& modulus,
                                              bool public_exponent) const;
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_BIGINT_HPP__
