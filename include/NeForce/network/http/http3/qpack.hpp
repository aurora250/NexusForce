#ifndef NEFORCE_NETWORK_HTTP_QPACK_HPP__
#define NEFORCE_NETWORK_HTTP_QPACK_HPP__

/**
 * @file qpack.hpp
 * @brief QPACK 头部压缩
 *
 * 实现 QPACK 静态表、动态表状态机、编码器与解码器指令、字段行和字段段的编码/解码。
 */

#include "NeForce/core/memory/byte_reader.hpp"
#include "NeForce/core/string/string.hpp"
#include "NeForce/core/utility/byte_size.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct qpack_exception
 * @brief QPACK 操作异常
 */
NEFORCE_ERROR_BUILD_FINAL_CLASS(qpack_exception, value_exception, "QPACK Operation Failed.")

/** @} */ // Exceptions

NEFORCE_BEGIN_HTTP__
#ifdef NEFORCE_COMPILER_MSVC
#    pragma warning(push)
#    pragma warning(disable : 4251)
#endif

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @defgroup QPACK QPACK
 * @brief QPACK 头部压缩组件
 * @{
 */

/**
 * @brief 动态表默认最大容量
 */
NEFORCE_INLINE17 constexpr auto qpack_default_max_table_capacity = 4_KB;

/**
 * @brief 默认允许阻塞的流数量
 */
NEFORCE_INLINE17 constexpr uint64_t qpack_default_blocked_streams = 16;

/**
 * @brief 静态表条目数量
 */
NEFORCE_INLINE17 constexpr size_t qpack_static_table_count = 99;

/**
 * @brief 动态表单个条目的额外开销
 */
NEFORCE_INLINE17 constexpr uint64_t qpack_entry_overhead = 32;


/**
 * @brief QPACK 错误码
 */
enum class qpack_error : uint8_t {
    none = 0,                           ///< 无错误
    invalid_static_index = 1,           ///< 无效的静态表索引
    invalid_dynamic_index = 2,          ///< 无效、已淘汰或超出 Required Insert Count 的动态表索引
    invalid_required_insert_count = 3,  ///< Required Insert Count 不合法或小于实际引用
    invalid_base = 4,                   ///< Base 编码非法
    integer_overflow = 5,               ///< 前缀整数超出 QPACK 允许的 62 位范围
    truncated = 6,                      ///< 数据不完整
    invalid_encoder_instruction = 7,    ///< 编码器指令格式非法
    invalid_decoder_instruction = 8,    ///< 解码器指令格式非法
    invalid_insert_count_increment = 9, ///< Insert Count Increment 非法
    capacity_exceeded = 10,             ///< 动态表容量超过本端允许的上限
    entry_too_large = 11,               ///< 条目大小超过动态表当前容量
    blocked = 12,                       ///< 字段段被阻塞，需要等待更多动态表插入
    blocked_stream_limit = 13,          ///< 阻塞流数量超过 SETTINGS_QPACK_BLOCKED_STREAMS
    huffman_invalid = 14,               ///< Huffman 码字非法或超过 30 位
    huffman_eos = 15,                   ///< 出现 Huffman EOS 符号
    huffman_padding = 16,               ///< Huffman 填充非法
    field_list_too_large = 17,          ///< 解码后字段列表超过本端上限
    encoder_stream_overflow = 18,       ///< 未完成的编码器流指令超过本端缓冲上限
};


/**
 * @struct qpack_static_entry
 * @brief QPACK 静态表条目
 */
struct NEFORCE_API qpack_static_entry {
    string_view name;  ///< 字段名
    string_view value; ///< 字段值

    /**
     * @brief 获取 QPACK 静态表
     * @return 静态表
     */
    static const vector<qpack_static_entry>& static_table();

    /**
     * @brief 在静态表中查找完全匹配的字段行
     * @param name 字段名
     * @param value 字段值
     * @return 静态表索引，未找到返回 -1
     */
    static int32_t static_find(string_view name, string_view value);

    /**
     * @brief 在静态表中查找字段名
     * @param name 字段名
     * @return 首个匹配的静态表索引，未找到返回 -1
     */
    static int32_t static_find_name(string_view name);
};


/**
 * @struct qpack_field
 * @brief QPACK 字段行
 */
struct qpack_field {
    string name;              ///< 字段名
    string value;             ///< 字段值
    bool never_index = false; ///< QPACK N 位
};

/**
 * @struct qpack_encoded_section
 * @brief 字段段编码结果
 */
struct qpack_encoded_section {
    byte_vector encoder_stream; ///< 编码器流发送指令
    byte_vector field_section;  ///< 数据流发送编码字段段
};


/**
 * @brief 编码 QPACK 前缀整数
 * @param value 要编码的无符号整数
 * @param prefix_bits 前缀位数，取值范围 1~8
 * @param flags 首字节的高位标志，低 prefix_bits 位必须为 0
 * @param output 输出缓冲区，首字节会被追加
 * @throws qpack_exception 当 prefix_bits 不在 1~8 范围内
 */
NEFORCE_API void qpack_encode_integer(uint64_t value, uint8_t prefix_bits, uint8_t flags, byte_vector& output);

/**
 * @brief 解码 QPACK 前缀整数
 * @param cursor 输入读取器，函数会读取并消费首字节及后续字节
 * @param prefix_bits 前缀位数，取值范围 1~8
 * @param value 输出解码结果
 * @param error 输出错误码
 * @return 成功返回 true，数据不足返回 truncated，超出 62 位返回 integer_overflow
 */
NEFORCE_API bool qpack_decode_integer(byte_reader& cursor, uint8_t prefix_bits, uint64_t& value, qpack_error& error);


/**
 * @class qpack_encoder
 * @brief QPACK 编码器
 *
 * 维护动态表、Insert Count、Known Received Count 与未确认字段段引用，
 * 同时产生编码器流指令与编码字段段。
 */
class NEFORCE_API qpack_encoder {
private:
    struct dynamic_entry {
        string name;
        string value;
        uint64_t absolute_index = 0;
        size_t reference_count = 0;
    };

    struct section_record {
        uint64_t required_insert_count = 0;
        vector<uint64_t> references;
    };

    struct stream_record {
        uint64_t stream_id = 0;
        vector<section_record> sections;
    };

    byte_size max_capacity_;
    uint64_t max_blocked_streams_;
    byte_size capacity_;
    uint64_t insert_count_ = 0;
    uint64_t known_received_count_ = 0;
    byte_size table_bytes_;
    vector<dynamic_entry> dynamic_table_;
    vector<stream_record> streams_;
    byte_vector decoder_buffer_;
    bool huffman_enabled_ = true;

    NEFORCE_NODISCARD static byte_size entry_size(size_t name_length, size_t value_length) noexcept;
    NEFORCE_NODISCARD bool is_evictable(const dynamic_entry& entry) const noexcept;
    NEFORCE_NODISCARD bool can_make_room(byte_size entry_bytes) const;
    bool make_room(byte_size entry_bytes);
    bool insert_entry(const string& name, const string& value);
    NEFORCE_NODISCARD int32_t find_exact(string_view name, string_view value, bool acknowledged_only) const noexcept;
    NEFORCE_NODISCARD int32_t find_name(string_view name, bool acknowledged_only) const noexcept;
    NEFORCE_NODISCARD stream_record* find_stream(uint64_t stream_id) noexcept;
    NEFORCE_NODISCARD const stream_record* find_stream(uint64_t stream_id) const noexcept;
    NEFORCE_NODISCARD bool is_stream_blocked(uint64_t stream_id) const noexcept;
    void record_section(uint64_t stream_id, uint64_t required_insert_count, const vector<uint64_t>& references);
    void release_section(section_record& section) noexcept;
    bool process_decoder_instruction(byte_reader& cursor, qpack_error& error);
    void encode_dynamic_reference(uint64_t absolute_index, uint64_t base, byte_vector& output);
    int32_t encode_literal_name_reference(string_view name, string_view value, bool never_index, uint64_t base,
                                          byte_vector& output);

public:
    /**
     * @brief 构造编码器
     * @param max_table_capacity 对端允许的最大动态表容量
     * @param max_blocked_streams 对端允许的阻塞流数量
     */
    explicit qpack_encoder(byte_size max_table_capacity = qpack_default_max_table_capacity,
                           uint64_t max_blocked_streams = qpack_default_blocked_streams);

    /**
     * @brief 设置编码器是否对字符串使用 Huffman 编码
     * @param enabled 为 true 时在更短时使用 Huffman，否则输出原始字面量
     */
    void set_huffman_enabled(bool enabled) noexcept;

    /**
     * @brief 是否启用 Huffman 编码
     */
    NEFORCE_NODISCARD bool huffman_enabled() const noexcept;

    /**
     * @brief 设置动态表容量并生成 Set Dynamic Table Capacity 指令
     * @param capacity 新的动态表容量
     * @return 编码器流指令，对端最大容量为 0 时返回空缓冲区
     * @throws qpack_exception 当容量超过对端上限，或容量缩减需要淘汰不可淘汰条目
     */
    byte_vector set_dynamic_table_capacity(byte_size capacity);

    /**
     * @brief 生成 Insert With Name Reference 指令
     * @param static_index 静态表索引
     * @param value 字段值
     * @return 编码器流指令
     * @throws qpack_exception 当静态表索引非法或动态表无法容纳新条目
     */
    byte_vector insert_with_static_name(uint32_t static_index, string_view value);

    /**
     * @brief 生成 Insert With Name Reference 指令
     * @param relative_index 动态表相对索引，0 表示最新条目
     * @param value 字段值
     * @return 编码器流指令
     * @throws qpack_exception 当相对索引非法或动态表无法容纳新条目
     */
    byte_vector insert_with_dynamic_name(uint32_t relative_index, string_view value);

    /**
     * @brief 生成 Insert With Literal Name 指令
     * @param name 字段名
     * @param value 字段值
     * @return 编码器流指令
     * @throws qpack_exception 当动态表无法容纳新条目
     */
    byte_vector insert(string_view name, string_view value);

    /**
     * @brief 生成 Duplicate 指令
     * @param relative_index 要复制的动态表相对索引，0 表示最新条目
     * @return 编码器流指令
     * @throws qpack_exception 当相对索引非法或动态表无法容纳新条目
     */
    byte_vector duplicate(uint32_t relative_index);

    /**
     * @brief 编码一个字段段
     * @param fields 按顺序排列的字段行
     * @param stream_id 字段段所在的流 ID
     * @return 编码器流指令与编码字段段
     * @throws qpack_exception 当动态表引用与对端最大容量矛盾时
     */
    qpack_encoded_section encode(const vector<qpack_field>& fields, uint64_t stream_id = 0);

    /**
     * @brief 处理解码器流数据
     * @param data 解码器流字节
     * @param len 字节数
     * @param error 输出错误码
     * @return 成功返回 true，指令非法时返回 false 并保留未处理数据
     */
    bool feed_decoder_stream(const byte_t* data, size_t len, qpack_error& error);

    /**
     * @brief 获取对端允许的最大动态表容量
     */
    NEFORCE_NODISCARD byte_size max_table_capacity() const noexcept;

    /**
     * @brief 获取当前动态表容量
     */
    NEFORCE_NODISCARD byte_size table_capacity() const noexcept;

    /**
     * @brief 获取累计插入次数
     */
    NEFORCE_NODISCARD uint64_t insert_count() const noexcept;

    /**
     * @brief 获取对端已确认的插入次数
     */
    NEFORCE_NODISCARD uint64_t known_received_count() const noexcept;

    /**
     * @brief 获取动态表条目数量
     */
    NEFORCE_NODISCARD size_t table_size() const noexcept;

    /**
     * @brief 获取动态表当前占用字节数
     */
    NEFORCE_NODISCARD byte_size table_bytes() const noexcept;

    /**
     * @brief 获取当前可能阻塞的流数量
     */
    NEFORCE_NODISCARD size_t blocked_stream_count() const noexcept;

    /**
     * @brief 获取指定流上尚未确认的字段段数量
     */
    NEFORCE_NODISCARD size_t outstanding_sections(uint64_t stream_id) const noexcept;

    /**
     * @brief 获取内部解码器流缓冲区中未处理的字节数
     */
    NEFORCE_NODISCARD size_t buffered_decoder_bytes() const noexcept;

    /**
     * @brief 判断动态表当前是否能容纳指定大小的条目
     * @param name_length 字段名长度
     * @param value_length 字段值长度
     * @return 可以插入返回 true
     */
    NEFORCE_NODISCARD bool can_insert(size_t name_length, size_t value_length) const;
};

/**
 * @class qpack_decoder
 * @brief QPACK 解码器
 *
 * 处理编码器流指令与字段段，维护动态表和阻塞流集合，并生成解码器流指令。
 */
class NEFORCE_API qpack_decoder {
private:
    struct dynamic_entry {
        string name;
        string value;
        uint64_t absolute_index = 0;
    };

    struct blocked_stream {
        uint64_t stream_id = 0;
        vector<uint64_t> required_insert_counts;
    };

    byte_size max_capacity_;
    uint64_t max_blocked_streams_;
    byte_size capacity_;
    uint64_t insert_count_ = 0;
    uint64_t known_received_count_ = 0;
    byte_size table_bytes_;
    vector<dynamic_entry> dynamic_table_;
    vector<blocked_stream> blocked_streams_;
    byte_size max_field_list_size_;
    byte_size max_encoder_buffer_size_;
    byte_vector encoder_buffer_;
    byte_vector decoder_output_;
    qpack_error error_ = qpack_error::none;

    NEFORCE_NODISCARD static byte_size entry_size(size_t name_length, size_t value_length) noexcept;
    NEFORCE_NODISCARD const dynamic_entry* find_dynamic(uint64_t absolute_index) const noexcept;
    bool insert_entry(const string& name, const string& value, qpack_error& error);
    bool decode_encoder_instruction(byte_reader& cursor, qpack_error& error);
    void block_stream(uint64_t stream_id, uint64_t required_insert_count);
    void unblock_stream(uint64_t stream_id);

public:
    /**
     * @brief 构造解码器
     * @param max_table_capacity 本端允许的最大动态表容量
     * @param max_blocked_streams 本端允许的阻塞流数量
     * @param max_field_list_size
     * @param max_encoder_buffer_size
     */
    explicit qpack_decoder(byte_size max_table_capacity = qpack_default_max_table_capacity,
                           uint64_t max_blocked_streams = qpack_default_blocked_streams,
                           byte_size max_field_list_size = 256_KB, byte_size max_encoder_buffer_size = 64_KB);

    /**
     * @brief 处理编码器流数据
     * @param data 编码器流字节
     * @param len 字节数
     * @param error 输出错误码
     * @return 成功返回 true，指令非法时返回 false 并保留未处理数据
     */
    bool feed_encoder_stream(const byte_t* data, size_t len, qpack_error& error);

    /**
     * @brief 解码一个编码字段段
     * @param stream_id 字段段所在的流 ID
     * @param data 编码字段段字节
     * @param len 字节数
     * @param fields 输出字段行
     * @param error 输出错误码
     * @return 成功返回 true，需要更多动态表插入时返回 false 且错误码为 blocked
     */
    bool decode_field_section(uint64_t stream_id, const byte_t* data, size_t len, vector<qpack_field>& fields,
                              qpack_error& error);

    /**
     * @brief 取出并清空自动生成的解码器流指令
     * @return 解码器流字节
     */
    byte_vector take_decoder_output();

    /**
     * @brief 生成 Stream Cancellation 指令
     * @param stream_id 被取消的流 ID
     * @return 解码器流指令
     */
    byte_vector cancel_stream(uint64_t stream_id);

    /**
     * @brief 生成本次插入计数增量的 Insert Count Increment 指令
     * @return 解码器流指令，没有新增条目时返回空缓冲区
     */
    byte_vector insert_count_increment();

    /**
     * @brief 获取本端允许的最大动态表容量
     */
    NEFORCE_NODISCARD byte_size max_table_capacity() const noexcept;

    /**
     * @brief 获取编码器当前设置的动态表容量
     */
    NEFORCE_NODISCARD byte_size table_capacity() const noexcept;

    /**
     * @brief 获取累计插入次数
     */
    NEFORCE_NODISCARD uint64_t insert_count() const noexcept;

    /**
     * @brief 获取已通过解码器指令确认的插入次数
     */
    NEFORCE_NODISCARD uint64_t known_received_count() const noexcept;

    /**
     * @brief 获取动态表条目数量
     */
    NEFORCE_NODISCARD size_t table_size() const noexcept;

    /**
     * @brief 获取动态表当前占用字节数
     */
    NEFORCE_NODISCARD byte_size table_bytes() const noexcept;

    /**
     * @brief 获取当前阻塞流数量
     */
    NEFORCE_NODISCARD size_t blocked_stream_count() const noexcept;

    /**
     * @brief 判断指定流是否处于阻塞状态
     * @param stream_id 流 ID
     * @return 阻塞返回 true
     */
    NEFORCE_NODISCARD bool is_stream_blocked(uint64_t stream_id) const noexcept;

    /**
     * @brief 获取内部编码器流缓冲区中未处理的字节数
     */
    NEFORCE_NODISCARD size_t buffered_encoder_bytes() const noexcept;

    /**
     * @brief 最近一次操作是否失败
     */
    NEFORCE_NODISCARD bool has_error() const noexcept;

    /**
     * @brief 获取最近一次错误
     */
    NEFORCE_NODISCARD qpack_error error() const noexcept;

    /**
     * @brief 清除错误状态
     */
    void reset_error() noexcept;
};

/** @} */ // QPACK

/** @} */ // HTTP

#ifdef NEFORCE_COMPILER_MSVC
#    pragma warning(pop)
#endif
NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_QPACK_HPP__
