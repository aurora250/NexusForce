#ifndef NEFORCE_CORE_CRYPTO_ASN1_HPP__
#define NEFORCE_CORE_CRYPTO_ASN1_HPP__

/**
 * @file asn1.hpp
 * @brief ASN.1 DER 编解码
 *
 * 提供 DER 格式的 TLV 读取器与写入器，以及对象标识符的解析与格式化。
 *
 * @note 本模块尚未完成形式化验证
 */

#include "NeForce/core/crypto/bigint.hpp"
#include "NeForce/core/string/string.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Crypto 密码学
 * @{
 */

/**
 * @enum asn1_class
 * @brief DER 标签类别
 */
enum class asn1_class : uint8_t {
    universal = 0,   ///< 通用类
    application = 1, ///< 应用类
    context = 2,     ///< 上下文相关类
    private_ = 3     ///< 私有类
};

/**
 * @enum asn1_tag
 * @brief 单字节 DER 标签
 */
enum class asn1_tag : uint8_t {
    boolean = 0x01,           ///< BOOLEAN
    integer = 0x02,           ///< INTEGER
    bit_string = 0x03,        ///< BIT STRING
    octet_string = 0x04,      ///< OCTET STRING
    null_value = 0x05,        ///< NULL
    oid = 0x06,               ///< OBJECT IDENTIFIER
    object_descriptor = 0x07, ///< ObjectDescriptor
    real = 0x09,              ///< REAL
    enumerated = 0x0A,        ///< ENUMERATED
    utf8_string = 0x0C,       ///< UTF8String
    relative_oid = 0x0D,      ///< RELATIVE-OID
    numeric_string = 0x12,    ///< NumericString
    printable_string = 0x13,  ///< PrintableString
    t61_string = 0x14,        ///< TeletexString
    videotex_string = 0x15,   ///< VideotexString
    ia5_string = 0x16,        ///< IA5String
    utc_time = 0x17,          ///< UTCTime
    generalized_time = 0x18,  ///< GeneralizedTime
    graphic_string = 0x19,    ///< GraphicString
    visible_string = 0x1A,    ///< VisibleString
    general_string = 0x1B,    ///< GeneralString
    universal_string = 0x1C,  ///< UniversalString
    bmp_string = 0x1E,        ///< BMPString
    sequence = 0x30,          ///< SEQUENCE
    set = 0x31                ///< SET
};

/**
 * @struct asn1_element
 * @brief 单个 DER TLV 元素
 */
struct asn1_element {
    asn1_tag tag;          ///< 标签，非通用类时为标识符字节的占位值
    bool constructed;      ///< 是否为构造类型
    size_t header_size;    ///< 标签与长度字段的总字节数
    const_byte_view value; ///< 内容字节
    const_byte_view raw;   ///< 完整 TLV 字节
    asn1_class tag_class;  ///< 标签类别
    uint8_t tag_number;    ///< 标签号
};

/**
 * @class der_reader
 * @brief DER 顺序读取器
 * @warning 读取器不拥有底层字节，使用期间底层缓冲区必须保持有效
 */
class NEFORCE_API der_reader {
public:
    /**
     * @brief 构造读取器
     * @param data 待解析的 DER 字节
     */
    explicit der_reader(const_byte_view data) noexcept;

    /**
     * @brief 判断当前上下文是否已读完
     * @return 当前上下文没有剩余字节时返回 true
     */
    NEFORCE_NODISCARD bool empty() const noexcept;

    /**
     * @brief 获取当前上下文剩余的字节
     * @return 剩余字节的非拥有视图
     */
    NEFORCE_NODISCARD const_byte_view remaining() const noexcept;

    /**
     * @brief 读取下一个 TLV 元素
     * @param element 输出参数，成功时写入该元素的视图
     * @return 成功返回 true，截断、非法长度、未知通用标签或已读完时返回 false
     */
    bool next(asn1_element& element);

    /**
     * @brief 进入构造类型元素的内容
     * @param element 已由 next() 读取且属于当前上下文的元素
     * @return 元素为构造类型且嵌套未超过 64 层时返回 true
     */
    bool enter(const asn1_element& element);

    /**
     * @brief 退出当前构造类型元素，恢复父上下文
     * @return 成功返回 true，当前不在任何嵌套上下文中时返回 false
     */
    bool leave();

private:
    struct context {
        const_byte_view data;
        size_t offset;
    };

    const_byte_view data_;
    size_t offset_;
    vector<context> stack_;
};

/**
 * @class der_writer
 * @brief DER 写入器
 */
class NEFORCE_API der_writer {
public:
    /**
     * @brief 构造空写入器
     */
    der_writer();

    /**
     * @brief 写入非负 INTEGER
     * @param value 大整数值
     * @note 输出最短补码；最高位为 1 时自动补一个 0x00 前导字节
     * @note 最短编码长度依赖数值的 bit length，若该长度必须对观察者保密，不得用本接口序列化该秘密值
     */
    void write_integer(const bigint& value);

    /**
     * @brief 写入 OCTET STRING
     * @param value 内容字节
     */
    void write_octet_string(const_byte_view value);

    /**
     * @brief 写入 BIT STRING
     * @param value 位串字节
     * @param unused_bits 最后一个字节中未使用的位数，取值范围 0 到 7
     * @throws value_exception unused_bits 大于 7，或内容为空但 unused_bits 非零时抛出
     */
    void write_bit_string(const_byte_view value, uint8_t unused_bits = 0);

    /**
     * @brief 原样写入已编码的 OBJECT IDENTIFIER 内容
     * @param encoded_oid 已编码的 OID 内容字节，不含标签与长度
     */
    void write_oid(const_byte_view encoded_oid);

    /**
     * @brief 开始一个 SEQUENCE
     */
    void begin_sequence();

    /**
     * @brief 结束最近的 SEQUENCE 并回填长度
     * @throws value_exception 没有未闭合的 SEQUENCE 时抛出
     */
    void end_sequence();

    /**
     * @brief 获取当前已写入的完整 DER 编码
     * @return DER 字节副本
     * @throws value_exception 存在未闭合的 SEQUENCE 时抛出
     */
    NEFORCE_NODISCARD byte_vector finish() const;

private:
    struct sequence_frame {
        size_t content_offset;
    };

    void write_header(asn1_tag tag, size_t content_length);

    byte_vector buffer_;
    vector<sequence_frame> sequences_;
};


/**
 * @class oid
 * @brief 对象标识符
 */
class NEFORCE_API oid {
public:
    /**
     * @brief 构造空标识符
     */
    oid() noexcept;

    /**
     * @brief 解析 DER 编码的 OID 内容
     * @param encoded 已编码的 OID 内容字节，不含标签与长度
     * @return 解析成功时返回标识符，空输入、连续性中断或数值溢出时返回空
     */
    NEFORCE_NODISCARD static optional<oid> parse(const_byte_view encoded);

    /**
     * @brief 获取 DER 编码的内容字节
     * @return 内容字节的非拥有视图
     */
    NEFORCE_NODISCARD const_byte_view encoded() const noexcept;

    /**
     * @brief 格式化为点分十进制字符串
     * @return 形如 "1.2.840.113549.1.1.11" 的字符串，空或非法内容返回空字符串
     */
    NEFORCE_NODISCARD string to_string() const;

    /**
     * @brief 比较两个标识符
     * @param other 另一个标识符
     * @return 编码内容完全相同时返回 true
     */
    NEFORCE_NODISCARD bool equals(const oid& other) const noexcept;

private:
    byte_vector encoded_;
};

/** @} */ // Crypto

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_CRYPTO_ASN1_HPP__
