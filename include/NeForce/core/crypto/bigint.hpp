#ifndef NEFORCE_CORE_CRYPTO_BIGINT_HPP__
#define NEFORCE_CORE_CRYPTO_BIGINT_HPP__

/**
 * @file bigint.hpp
 * @brief 无符号大整数与恒定时间模运算
 *
 * 提供任意精度无符号整数、模加/模减/模乘/模幂/模逆，
 * 内部表示宽度由公开输入长度/操作宽度决定并保持不变，所有运算使用固定循环与掩码选择。
 * 适用于 ECDSA/ECDH、EdDSA 与 RSA 私钥运算。
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/memory/secure_allocator.hpp"
#include "NeForce/core/utility/optional.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

class NEFORCE_API rsa_private_key;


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
     * @note 最短长度和“长度不足”判断使用数值的 bit length，输出秘密值时必须使用公开定长的 to_fixed_bytes，或将长度/异常路径作为公开信息处理
     */
    NEFORCE_NODISCARD byte_vector to_bytes(size_t length = 0, bool big_endian = true) const;

    /**
     * @brief 导出为固定宽度字节序列
     * @param length 目标字节数，必须大于 0，length 必须来自公开参数
     * @param big_endian 是否大端
     * @return 长度为 length 的字节序列，高位以 0 填充
     * @throws value_exception length 为 0 或超过 2048 字节时抛出
     * @warning 必须保证 length 不小于数值的最短字节长度，高字节会被截断
     */
    NEFORCE_NODISCARD byte_vector to_fixed_bytes(size_t length, bool big_endian = true) const;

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
     * @param other 加数
     * @return 两个整数之和
     * @throws value_exception 结果超过 16384 位时抛出
     */
    NEFORCE_NODISCARD bigint add(const bigint& other) const;

    /**
     * @brief 减法
     * @param other 减数
     * @return 两个整数之差
     * @throws value_exception 被减数小于减数时抛出
     */
    NEFORCE_NODISCARD bigint sub(const bigint& other) const;

    /**
     * @brief 乘法
     * @param other 乘数
     * @return 两个整数之积
     * @throws value_exception 结果超过 16384 位时抛出
     */
    NEFORCE_NODISCARD bigint mul(const bigint& other) const;

    /**
     * @brief 左移
     * @param bits 移动位数
     * @return 左移后的结果
     * @throws value_exception 结果超过 16384 位时抛出
     */
    NEFORCE_NODISCARD bigint shl(size_t bits) const;

    /**
     * @brief 右移
     * @param bits 移动位数
     * @return 右移后的结果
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
     * @param modulus 模数，必须是公开值
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD bigint mod(const bigint& modulus) const;

    /**
     * @brief 模加
     * @param other 加数
     * @param modulus 模数，必须是公开值
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD bigint mod_add(const bigint& other, const bigint& modulus) const;

    /**
     * @brief 模减
     * @param other 减数
     * @param modulus 模数，必须是公开值
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD bigint mod_sub(const bigint& other, const bigint& modulus) const;

    /**
     * @brief 模乘
     * @param other 乘数
     * @param modulus 模数，必须是公开值
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD bigint mod_mul(const bigint& other, const bigint& modulus) const;

    /**
     * @brief 模幂
     * @param exponent 指数
     * @param modulus 模数，必须是公开值
     * @return base^exponent mod modulus
     * @throws value_exception 模数为 0 时抛出
     */
    NEFORCE_NODISCARD bigint mod_exp(const bigint& exponent, const bigint& modulus) const;

    /**
     * @brief 模幂
     * @param exponent 指数，必须是公开值
     * @param modulus 模数，必须是公开值
     * @return base^exponent mod modulus
     * @throws value_exception 模数为 0 时抛出
     * @note 秘密指数不得使用本接口
     */
    NEFORCE_NODISCARD bigint mod_exp_public(const bigint& exponent, const bigint& modulus) const;

    /**
     * @brief 模逆
     * @param modulus 模数，必须是公开值
     * @return 逆元，不存在时返回空
     * @throws value_exception 模数为 0 时抛出
     * @note 本接口的逆元计算是变量时间路径，不得用于秘密输入，秘密模数运算必须使用专用 secret modulus 路径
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
    friend class rsa_private_key;
    friend struct rsa_keygen_access;

    static constexpr size_t secret_modulus_capacity = 512;

    struct secret_modulus_context {
        size_t width = 0;
        uint32_t modulus[secret_modulus_capacity] = {};
        uint32_t r2[secret_modulus_capacity] = {};
        uint32_t one_mont[secret_modulus_capacity] = {};
        uint32_t n0 = 0;

        ~secret_modulus_context();
    };

    limb_vector limbs_;

    explicit bigint(limb_vector limbs);
    static bigint from_fixed(const uint32_t* source, size_t width);

    void assign_fixed(const uint32_t* source, size_t width);
    void conditional_assign_mask(const bigint& other, uint32_t mask);
    NEFORCE_NODISCARD bigint mod_exp_internal(const bigint& exponent, const bigint& modulus,
                                              bool public_exponent) const;

    NEFORCE_NODISCARD bigint sub_no_underflow_check(const bigint& other) const;
    NEFORCE_NODISCARD static secret_modulus_context secret_modulus_prepare(const bigint& modulus) noexcept;
    NEFORCE_NODISCARD bigint mod_exp_secret(const bigint& exponent, const secret_modulus_context& context) const;
    NEFORCE_NODISCARD bigint mod_mul_secret(const bigint& other, const secret_modulus_context& context) const;
    NEFORCE_NODISCARD bigint mod_sub_secret(const bigint& other, const secret_modulus_context& context) const;
    NEFORCE_NODISCARD optional<bigint> mod_inverse_secret(const bigint& modulus, bool modulus_is_odd) const;
    NEFORCE_NODISCARD bigint mod_secret(const bigint& modulus) const;

    NEFORCE_NODISCARD static bool montgomery_cache_contains(const bigint& modulus) noexcept;
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_BIGINT_HPP__
