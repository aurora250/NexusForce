#ifndef NEFORCE_NETWORK_HTTP_HTTP2_PROTOCOL_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP2_PROTOCOL_HPP__

/**
 * @file http2_protocol.hpp
 * @brief HTTP/2 协议帧、HPACK 编解码器与流控制
 *
 * 实现 RFC 7540（HTTP/2）帧格式、RFC 7541（HPACK）头部压缩、流状态机和连接/流级流量控制。
 */

#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/byte_cursor.hpp"
#include "NeForce/core/string/string.hpp"
#include "NeForce/core/utility/byte_size.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @defgroup HTTP2 HTTP/2
 * @brief HTTP/2 组件
 * @{
 */

/**
 * @brief HTTP/2 最大帧负载大小（RFC 7540 §4.1）
 */
NEFORCE_INLINE17 constexpr auto http2_max_frame_size = 16_KB;

/**
 * @brief HTTP/2 最小 SETTINGS_MAX_FRAME_SIZE（RFC 7540 §6.5.2）
 */
NEFORCE_INLINE17 constexpr auto http2_min_max_frame_size = 16_KB;

/**
 * @brief HTTP/2 最大 SETTINGS_MAX_FRAME_SIZE（RFC 7540 §6.5.2）
 */
NEFORCE_INLINE17 constexpr auto http2_max_max_frame_size = 16777215_B;

/**
 * @brief HPACK 默认动态表大小
 */
NEFORCE_INLINE17 constexpr auto http2_default_header_table_size = 4_KB;

/**
 * @brief 默认初始流控窗口
 */
NEFORCE_INLINE17 constexpr auto http2_default_initial_window_size = 65535_B;

/**
 * @brief 流控窗口上限（RFC 7540 §6.9.1）
 */
NEFORCE_INLINE17 constexpr auto http2_max_window_size = 0x7FFFFFFF_B;

/**
 * @brief HTTP/2 客户端连接前言（RFC 7540 §3.5）
 */
NEFORCE_INLINE17 constexpr string_view http2_client_preface = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";


/**
 * @brief HTTP/2 帧类型（RFC 7540 §6）
 */
enum class http2_frame_type : uint8_t {
    data = 0x0,          ///< 请求/响应体数据
    headers = 0x1,       ///< 头部块
    priority = 0x2,      ///< 流优先级
    rst_stream = 0x3,    ///< 流终止
    settings = 0x4,      ///< 连接配置参数
    push_promise = 0x5,  ///< 服务端推送承诺
    ping = 0x6,          ///< 连接活性检测
    goaway = 0x7,        ///< 优雅关闭连接
    window_update = 0x8, ///< 流控窗口更新
    continuation = 0x9,  ///< 头部块续帧
};

/**
 * @brief HTTP/2 错误码（RFC 7540 §7）
 */
enum class http2_error : uint32_t {
    no_error = 0x0,            ///< 无错误
    protocol_error = 0x1,      ///< 协议错误
    internal_error = 0x2,      ///< 内部错误
    flow_control_error = 0x3,  ///< 流控违规
    settings_timeout = 0x4,    ///< SETTINGS 确认超时
    stream_closed = 0x5,       ///< 流已关闭
    frame_size_error = 0x6,    ///< 帧大小错误
    refused_stream = 0x7,      ///< 流被拒绝
    cancel = 0x8,              ///< 流取消
    compression_error = 0x9,   ///< 压缩错误
    connect_error = 0xA,       ///< CONNECT 错误
    enhance_your_calm = 0xB,   ///< 速率过高
    inadequate_security = 0xC, ///< 安全不足
    http_1_1_required = 0xD    ///< 需要 HTTP/1.1
};


/**
 * @brief HTTP/2 SETTINGS 参数标识符（RFC 7540 §6.5.2）
 */
enum class http2_settings_id : uint16_t {
    header_table_size = 0x1,      ///< HPACK 动态表最大大小
    enable_push = 0x2,            ///< 是否启用服务端推送
    max_concurrent_streams = 0x3, ///< 最大并发流数
    initial_window_size = 0x4,    ///< 流级初始窗口大小
    max_frame_size = 0x5,         ///< 最大帧负载大小
    max_header_list_size = 0x6,   ///< 最大头部列表大小
};

/**
 * @brief HPACK 解码错误类型（RFC 7541 §5、§6）
 */
enum class hpack_error : uint8_t {
    none = 0,                      ///< 无错误
    invalid_index = 1,             ///< 非法索引
    integer_overflow = 2,          ///< 整数编码超出 32 位可表示范围
    truncated = 3,                 ///< 数据不完整
    table_size_exceeded = 4,       ///< 动态表大小更新超过本端 SETTINGS_HEADER_TABLE_SIZE
    invalid_table_size_update = 5, ///< 动态表大小更新未出现在头部块开头
    huffman_invalid = 6,           ///< Huffman 码字非法或超过 30 位
    huffman_eos = 7,               ///< 出现 Huffman EOS 符号
    huffman_padding = 8,           ///< Huffman 填充非法
};

/**
 * @brief HTTP/2 请求头部语义校验结果（RFC 7540 §8.1.2）
 */
enum class http2_header_validation : uint8_t {
    ok = 0,                          ///< 校验通过
    missing_method = 1,              ///< 缺少 :method
    missing_scheme = 2,              ///< 非 CONNECT 请求缺少 :scheme
    missing_path = 3,                ///< 非 CONNECT 请求缺少或空缺 :path
    missing_authority = 4,           ///< CONNECT 请求缺少 :authority
    invalid_pseudo_header = 5,       ///< 伪头非法
    pseudo_header_after_regular = 6, ///< 伪头出现在普通头之后
    duplicate_pseudo_header = 7,     ///< 伪头重复
    uppercase_header_name = 8,       ///< 头名包含大写字母
    forbidden_connection_header = 9, ///< 出现 HTTP/2 禁止的连接特定头
    invalid_content_length = 10,     ///< content-length 取值非法
    invalid_te = 11,                 ///< TE 字段取值不是 trailers
};


/**
 * @brief HTTP/2 标志位
 */
enum class http2_flag : uint8_t {
    none = 0x0,
    end_stream = 0x1,
    end_headers = 0x4,
    padded = 0x8,
    priority = 0x20,
    ack = 0x1
};

constexpr http2_flag operator|(const http2_flag lhs, const http2_flag rhs) noexcept {
    return static_cast<http2_flag>(static_cast<uint8_t>(lhs) | static_cast<uint8_t>(rhs));
}

constexpr http2_flag operator&(const http2_flag lhs, const http2_flag rhs) noexcept {
    return static_cast<http2_flag>(static_cast<uint8_t>(lhs) & static_cast<uint8_t>(rhs));
}


#pragma pack(push, 1)

/**
 * @struct http2_frame_header
 * @brief HTTP/2 帧头（RFC 7540 §4.1），9 字节 packed 布局
 *
 * Byte 0-2: Length (24-bit big-endian)
 * Byte 3:   Type
 * Byte 4:   Flags
 * Byte 5-8: R(1) + Stream Identifier (31-bit big-endian)
 */
struct http2_frame_header {
    uint8_t length_hi = 0;  ///< Length[23:16]
    uint8_t length_mid = 0; ///< Length[15:8]
    uint8_t length_lo = 0;  ///< Length[7:0]
    uint8_t type = 0;       ///< Frame type
    uint8_t flags = 0;      ///< Frame flags
    uint8_t sid_r = 0;      ///< R(1) | StreamID[30:24]
    uint8_t sid_mid = 0;    ///< StreamID[23:16]
    uint8_t sid_lo1 = 0;    ///< StreamID[15:8]
    uint8_t sid_lo0 = 0;    ///< StreamID[7:0]

    NEFORCE_NODISCARD uint32_t get_length() const noexcept {
        return (static_cast<uint32_t>(length_hi) << 16) | (static_cast<uint32_t>(length_mid) << 8) |
               static_cast<uint32_t>(length_lo);
    }

    void set_length(uint32_t len) noexcept {
        length_hi = static_cast<uint8_t>((len >> 16) & 0xFF);
        length_mid = static_cast<uint8_t>((len >> 8) & 0xFF);
        length_lo = static_cast<uint8_t>(len & 0xFF);
    }

    NEFORCE_NODISCARD uint32_t get_stream_id() const noexcept {
        return (static_cast<uint32_t>(sid_r & 0x7F) << 24) | (static_cast<uint32_t>(sid_mid) << 16) |
               (static_cast<uint32_t>(sid_lo1) << 8) | static_cast<uint32_t>(sid_lo0);
    }

    void set_stream_id(uint32_t id) noexcept {
        sid_r = static_cast<uint8_t>((id >> 24) & 0x7F);
        sid_mid = static_cast<uint8_t>((id >> 16) & 0xFF);
        sid_lo1 = static_cast<uint8_t>((id >> 8) & 0xFF);
        sid_lo0 = static_cast<uint8_t>(id & 0xFF);
    }
};

#pragma pack(pop)

/**
 * @brief SETTINGS 帧中的单个参数条目
 */
struct http2_settings_entry {
    http2_settings_id id; ///< 参数标识符
    uint32_t value;       ///< 参数值
};

/**
 * @brief 流优先级信息（RFC 7540 §5.3）
 */
struct http2_priority {
    uint32_t stream_dependency; ///< 依赖的流 ID（0 表示根）
    uint8_t weight;             ///< 权重编码值
    bool exclusive;             ///< 是否为独占依赖
};

/**
 * @class http2_priority_tree
 * @brief HTTP/2 流优先级依赖树
 *
 * 维护流之间的依赖关系、权重与独占标记。
 * 树根固定为流 0，未在树中登记的流按默认优先级处理（依赖流 0、权重 16）。
 * PRIORITY 帧可为尚未打开的空闲流建立占位节点，HEADERS 帧携带的优先级也在同一棵树中更新。
 *
 * @warning 本类不是线程安全的
 */
class NEFORCE_API http2_priority_tree {
private:
    struct node {
        uint32_t parent = 0;
        uint8_t weight = 15;
        bool exclusive = false;
        vector<uint32_t> children;
    };

    flat_unordered_map<uint32_t, node> nodes_;

    void ensure_stream(uint32_t stream_id);
    void detach(uint32_t stream_id);

public:
    http2_priority_tree();

    /**
     * @brief 插入或更新流的优先级
     * @param stream_id 流 ID，必须非 0
     * @param priority 优先级信息，weight 为线上编码值（0 表示权重 1，255 表示权重 256）
     * @return 更新成功返回 true
     */
    bool update(uint32_t stream_id, const http2_priority& priority);

    /**
     * @brief 移除流，并把其子流改为依赖其父流
     * @param stream_id 流 ID
     * @return 流存在且移除成功返回 true
     */
    bool remove(uint32_t stream_id);

    /**
     * @brief 检查流是否已登记
     * @param stream_id 流 ID
     * @return 已登记返回 true
     */
    NEFORCE_NODISCARD bool contains(uint32_t stream_id) const noexcept;

    /**
     * @brief 获取流的父流 ID
     * @param stream_id 流 ID
     * @return 父流 ID，流未登记时返回 0
     */
    NEFORCE_NODISCARD uint32_t parent(uint32_t stream_id) const noexcept;

    /**
     * @brief 获取流的线上编码权重
     * @param stream_id 流 ID
     * @return 0 到 255 的编码权重，流未登记时返回默认值 15
     */
    NEFORCE_NODISCARD uint8_t weight(uint32_t stream_id) const noexcept;

    /**
     * @brief 获取流的实际权重
     * @param stream_id 流 ID
     * @return 1 到 256 的实际权重，流未登记时返回默认值 16
     */
    NEFORCE_NODISCARD uint32_t effective_weight(uint32_t stream_id) const noexcept;

    /**
     * @brief 获取流的直接子流列表
     * @param stream_id 流 ID
     * @return 子流 ID 列表
     */
    NEFORCE_NODISCARD vector<uint32_t> children(uint32_t stream_id) const;

    /**
     * @brief 检查一个流是否位于另一个流的子树中
     * @param stream_id 待检查的流 ID
     * @param ancestor 可能的祖先流 ID
     * @return stream_id 等于 ancestor 或位于其子树中返回 true
     */
    NEFORCE_NODISCARD bool is_descendant(uint32_t stream_id, uint32_t ancestor) const noexcept;

    /**
     * @brief 计算整棵树的优先级遍历顺序
     * @return 从根开始的深度优先顺序，同一父节点的子流按有效权重降序排列，权重相同时按流 ID 升序排列
     */
    NEFORCE_NODISCARD vector<uint32_t> priority_order() const;

    /**
     * @brief 获取树中根以外的已登记的流数量
     * @return 流数量
     */
    NEFORCE_NODISCARD size_t size() const noexcept;

    /**
     * @brief 清空所有流并重建空树
     */
    void clear();
};

/**
 * @struct http2_headers_payload
 * @brief 剥离 PADDED 与 PRIORITY 字段后的 HEADERS 负载
 */
struct http2_headers_payload {
    byte_vector header_block;  ///< 头部块片段
    uint8_t pad_length = 0;    ///< 填充长度
    bool has_priority = false; ///< 是否携带优先级字段
    http2_priority priority;   ///< 解析出的优先级信息
};

/**
 * @brief DATA 帧（RFC 7540 §6.1）
 */
struct http2_data_frame {
    uint32_t stream_id;      ///< 流 ID
    byte_vector data;        ///< 负载数据
    uint8_t pad_length = 0;  ///< 填充长度
    bool end_stream = false; ///< 是否结束流
};

/**
 * @brief HEADERS 帧（RFC 7540 §6.2）
 */
struct http2_headers_frame {
    uint32_t stream_id;        ///< 流 ID
    byte_vector header_block;  ///< HPACK 编码的头部块
    uint8_t pad_length = 0;    ///< 填充长度
    http2_priority priority{}; ///< 优先级信息
    bool end_stream = false;   ///< 是否结束流
    bool end_headers = false;  ///< 是否结束头部块
    bool has_priority = false; ///< 是否携带优先级
};

/**
 * @brief RST_STREAM 帧（RFC 7540 §6.4）
 */
struct http2_rst_stream_frame {
    uint32_t stream_id;     ///< 流 ID
    http2_error error_code; ///< 错误码
};

/**
 * @brief SETTINGS 帧（RFC 7540 §6.5）
 */
struct http2_settings_frame {
    bool ack = false;                     ///< 是否为确认帧
    vector<http2_settings_entry> entries; ///< 设置参数列表
};

/**
 * @brief PING 帧（RFC 7540 §6.7）
 */
struct http2_ping_frame {
    uint64_t opaque_data; ///< 不透明数据
    bool ack = false;     ///< 是否为确认帧
};

/**
 * @brief GOAWAY 帧（RFC 7540 §6.8）
 */
struct http2_goaway_frame {
    uint32_t last_stream_id; ///< 最后处理的流 ID
    http2_error error_code;  ///< 错误码
    byte_vector debug_data;  ///< 调试数据
};

/**
 * @brief WINDOW_UPDATE 帧（RFC 7540 §6.9）
 */
struct http2_window_update_frame {
    uint32_t stream_id;              ///< 流 ID
    byte_size window_size_increment; ///< 窗口增量
};

/**
 * @brief PUSH_PROMISE 帧（RFC 7540 §6.6）
 */
struct http2_push_promise_frame {
    uint32_t stream_id;          ///< 关联的流 ID
    uint32_t promised_stream_id; ///< 服务器承诺的新流 ID（必须为偶数）
    byte_vector header_block;    ///< 请求头部块
    uint8_t pad_length = 0;      ///< 填充长度
    bool end_headers = false;    ///< 是否结束头部块
};

/**
 * @brief CONTINUATION 帧（RFC 7540 §6.10）
 */
struct http2_continuation_frame {
    uint32_t stream_id;       ///< 流 ID
    byte_vector header_block; ///< HPACK 编码的续帧头部块
    bool end_headers = false; ///< 是否结束头部块
};

/**
 * @brief HPACK 头部字段
 */
struct hpack_header_field {
    string name;  ///< 头部名称
    string value; ///< 头部值
};

/**
 * @struct http2_request_head_info
 * @brief 请求头部中与消息体定界相关的信息
 */
struct http2_request_head_info {
    bool has_content_length = false; ///< 是否声明了 content-length
    uint64_t content_length = 0;     ///< content-length 取值
};


/**
 * @brief 校验 HTTP/2 请求头部语义（RFC 7540 §8.1.2）
 * @param headers 解码后的头部字段列表
 * @param info 输出与 content-length 相关的信息
 * @return 校验结果，ok 表示合法
 *
 * 校验内容包括：
 *
 * 伪头必须位于普通头之前、伪头不得重复、头名必须小写、
 * :method 必须存在、非 CONNECT 请求必须有 :scheme 与 :path、CONNECT 请求必须有 :authority、
 * 禁止 connection/keep-alive/proxy-connection/transfer-encoding/upgrade 头，并解析 content-length。
 */
NEFORCE_API http2_header_validation http2_validate_request_headers(const vector<hpack_header_field>& headers,
                                                                   http2_request_head_info& info);

/**
 * @brief 校验 SETTINGS 帧条目的取值（RFC 7540 §6.5.2）
 * @param entries SETTINGS 条目列表
 * @return 应发送的错误码，全部合法时返回 http2_error::no_error
 */
NEFORCE_API http2_error http2_validate_settings(const vector<http2_settings_entry>& entries);


/**
 * @class hpack_encoder
 * @brief HPACK 头部编码器（RFC 7541）
 */
class NEFORCE_API hpack_encoder {
private:
    struct table_entry {
        string name;
        string value;
        size_t name_len;
        size_t value_len;
    };

    byte_size max_table_size_;               ///< 动态表最大大小
    byte_size current_table_size_;           ///< 当前动态表占用大小
    vector<table_entry> dynamic_table_;      ///< 动态表条目列表
    bool pending_table_size_update_ = false; ///< 是否需要在下一个头部块开头发送动态表大小更新

    void add_to_dynamic_table(const string& name, const string& value);
    void evict_for_size(byte_size needed);
    NEFORCE_NODISCARD int32_t find_in_tables(const string& name, const string& value) const;
    NEFORCE_NODISCARD int32_t find_name_in_tables(const string& name) const;

public:
    explicit hpack_encoder(byte_size max_table_size = http2_default_header_table_size);

    /**
     * @brief 编码一组头部字段
     * @param headers 头部字段列表
     * @return HPACK 编码后的头部块
     */
    byte_vector encode(const vector<hpack_header_field>& headers);

    /**
     * @brief 设置动态表最大大小，对端 SETTINGS_HEADER_TABLE_SIZE
     * @param size 新的最大大小
     */
    void set_max_table_size(byte_size size);

    /**
     * @brief 获取当前动态表最大大小
     */
    NEFORCE_NODISCARD byte_size max_table_size() const noexcept { return max_table_size_; }

    /**
     * @brief 获取当前动态表条目数
     */
    NEFORCE_NODISCARD size_t table_size() const noexcept { return dynamic_table_.size(); }

    /**
     * @brief 获取当前动态表占用字节数
     */
    NEFORCE_NODISCARD byte_size current_table_size() const noexcept { return current_table_size_; }
};

/**
 * @class hpack_decoder
 * @brief HPACK 头部解码器（RFC 7541）
 */
class NEFORCE_API hpack_decoder {
public:
    /**
     * @brief 解码回调
     */
    using header_callback = function<void(const string& name, const string& value)>;

private:
    struct table_entry {
        string name;
        string value;
        size_t name_len;
        size_t value_len;
    };

    byte_size max_table_size_;              ///< 动态表当前最大大小
    byte_size max_allowed_table_size_;      ///< 本端允许的最大动态表大小
    byte_size current_table_size_;          ///< 当前动态表占用大小
    vector<table_entry> dynamic_table_;     ///< 动态表条目列表
    hpack_error error_ = hpack_error::none; ///< 最近一次解码错误

    void add_to_dynamic_table(const string& name, const string& value);
    void evict_for_size(byte_size needed);
    NEFORCE_NODISCARD bool resolve_index(uint32_t index, string& name, string& value);
    bool decode_impl(byte_cursor& cur, vector<hpack_header_field>* fields, const header_callback* cb);

public:
    explicit hpack_decoder(byte_size max_table_size = http2_default_header_table_size);

    /**
     * @brief 解码一个完整头部块
     * @param data 头部块字节
     * @param len 字节数
     * @return 成功解码的头部字段，失败时返回已解析出的前缀并置错误状态
     */
    vector<hpack_header_field> decode(const byte_t* data, size_t len);

    /**
     * @brief 解码一个完整头部块并返回错误码
     * @param data 头部块字节
     * @param len 字节数
     * @param out 输出头部字段
     * @param error 输出错误码，成功时为 hpack_error::none
     * @return 解码成功返回 true
     */
    bool decode(const byte_t* data, size_t len, vector<hpack_header_field>& out, hpack_error& error);

    /**
     * @brief 设置本端允许的动态表最大大小
     * @param size 新的最大大小
     */
    void set_max_table_size(byte_size size);

    /**
     * @brief 获取本端允许的动态表最大大小
     */
    NEFORCE_NODISCARD byte_size max_table_size() const noexcept;

    /**
     * @brief 获取动态表条目数
     */
    NEFORCE_NODISCARD size_t table_size() const noexcept;

    /**
     * @brief 获取动态表占用字节数
     */
    NEFORCE_NODISCARD byte_size current_table_size() const noexcept;

    /**
     * @brief 最近一次解码是否失败
     */
    NEFORCE_NODISCARD bool has_error() const noexcept;

    /**
     * @brief 获取最近一次解码错误
     */
    NEFORCE_NODISCARD hpack_error error() const noexcept;

    /**
     * @brief 清除错误状态
     */
    void reset_error() noexcept;
};


/**
 * @class http2_framer
 * @brief HTTP/2 帧编解码器
 */
class NEFORCE_API http2_framer {
public:
    using frame_callback = function<void(http2_frame_type type, http2_flag flags, uint32_t stream_id,
                                         const byte_t* payload, size_t len)>;

private:
    byte_vector partial_buffer_;                      ///< 不完整帧的缓冲数据
    byte_size max_frame_size_ = http2_max_frame_size; ///< 本端允许的最大帧负载大小
    http2_error error_ = http2_error::no_error;       ///< 最近一次解析错误

public:
    static byte_vector encode_data_frame(const http2_data_frame& frame);
    static byte_vector encode_headers_frame(const http2_headers_frame& frame);
    static byte_vector encode_priority_frame(uint32_t stream_id, const http2_priority& priority);
    static byte_vector encode_push_promise_frame(const http2_push_promise_frame& frame);
    static byte_vector encode_rst_stream_frame(const http2_rst_stream_frame& frame);
    static byte_vector encode_settings_frame(const http2_settings_frame& frame);
    static byte_vector encode_ping_frame(const http2_ping_frame& frame);
    static byte_vector encode_goaway_frame(const http2_goaway_frame& frame);
    static byte_vector encode_window_update_frame(const http2_window_update_frame& frame);
    static byte_vector encode_continuation_frame(const http2_continuation_frame& frame);

    /**
     * @brief 解析 HEADERS/PUSH_PROMISE 负载中的 PADDED 与 PRIORITY 字段
     * @param flags 帧标志
     * @param payload 帧负载
     * @param len 负载长度
     * @param out 输出剥离后的头部块与优先级信息
     * @param error 失败时输出错误码
     * @return 解析成功返回 true
     */
    static bool parse_headers_payload(http2_flag flags, const byte_t* payload, size_t len, http2_headers_payload& out,
                                      http2_error& error);

    /**
     * @brief 解析 DATA 负载并剥离填充
     * @param flags 帧标志
     * @param payload 帧负载
     * @param len 负载长度
     * @param data 输出剥离填充后的数据
     * @param pad_length 输出填充长度
     * @param error 失败时输出错误码
     * @return 解析成功返回 true
     * @note 调用方应按整个负载长度记账
     */
    static bool parse_data_payload(http2_flag flags, const byte_t* payload, size_t len, byte_vector& data,
                                   uint8_t& pad_length, http2_error& error);

    /**
     * @brief 设置本端允许接收的最大帧负载大小
     * @param size SETTINGS_MAX_FRAME_SIZE，超范围时按 RFC 取值范围截断
     */
    void set_max_frame_size(byte_size size) noexcept;

    /**
     * @brief 获取本端允许接收的最大帧负载大小
     */
    NEFORCE_NODISCARD byte_size max_frame_size() const noexcept;

    /**
     * @brief 最近一次解码是否失败
     */
    NEFORCE_NODISCARD bool has_error() const noexcept;

    /**
     * @brief 获取最近一次解码错误码
     */
    NEFORCE_NODISCARD http2_error error() const noexcept;

    /**
     * @brief 清除解码错误状态
     */
    void reset_error() noexcept;

    /**
     * @brief 解码字节流并回调每个完整帧
     * @param data 新到达的字节
     * @param len 字节数
     * @param cb 帧回调
     */
    void decode_frames(const byte_t* data, size_t len, frame_callback cb);
};


/**
 * @brief HTTP/2 流状态（RFC 7540 §5.1）
 */
enum class http2_stream_state {
    idle,
    reserved_local,
    reserved_remote,
    open,
    half_closed_local,
    half_closed_remote,
    closed
};

/**
 * @class http2_stream
 * @brief HTTP/2 流状态机
 */
class NEFORCE_API http2_stream {
public:
    explicit http2_stream(uint32_t stream_id) noexcept;

    NEFORCE_NODISCARD uint32_t id() const noexcept;
    NEFORCE_NODISCARD http2_stream_state state() const noexcept;

    NEFORCE_NODISCARD bool can_send_headers() const noexcept;
    NEFORCE_NODISCARD bool can_send_data() const noexcept;
    NEFORCE_NODISCARD bool can_receive() const noexcept;
    NEFORCE_NODISCARD bool is_closed() const noexcept;

    void on_send_headers(bool end_stream) noexcept;
    void on_send_push_promise() noexcept;

    void on_send_data(bool end_stream) noexcept;
    void on_receive_headers(bool end_stream) noexcept;
    void on_receive_data(bool end_stream) noexcept;
    void on_send_rst_stream() noexcept;
    void on_receive_rst_stream() noexcept;
    void close() noexcept;

    NEFORCE_NODISCARD byte_size local_window() const noexcept;
    NEFORCE_NODISCARD byte_size remote_window() const noexcept;
    void consume_local_window(byte_size amount) noexcept;
    void consume_remote_window(byte_size amount) noexcept;
    void add_local_window(byte_size amount) noexcept;
    void add_remote_window(byte_size amount) noexcept;

private:
    uint32_t stream_id_;                                         ///< 流 ID
    http2_stream_state state_{http2_stream_state::idle};         /// < 当前流状态
    byte_size local_window_{http2_default_initial_window_size};  ///< 本地流控窗口
    byte_size remote_window_{http2_default_initial_window_size}; ///< 远端流控窗口
};

/**
 * @class http2_flow_control
 * @brief HTTP/2 流量控制器
 * @note 连接分别持有发送方向与接收方向的实例，二者不得共用
 */
class NEFORCE_API http2_flow_control {
public:
    explicit http2_flow_control(byte_size initial_window = http2_default_initial_window_size);

    /**
     * @brief 设置新流的初始窗口
     * @param size 新的初始窗口大小
     * @return 调整成功返回 true，既有流窗口加上差值后超过 2^31-1 时返回 false
     */
    bool set_initial_window(byte_size size) noexcept;

    /**
     * @brief 检查当前窗口是否允许发送指定字节数
     * @param stream_id 流 ID
     * @param amount 字节数
     * @return 连接级与流级窗口均足够返回 true
     */
    NEFORCE_NODISCARD bool can_send(uint32_t stream_id, byte_size amount) const;

    /**
     * @brief 消费窗口
     * @param stream_id 流 ID
     * @param amount 字节数
     * @return 成功返回 true，窗口不足时返回 false
     */
    bool consume(uint32_t stream_id, byte_size amount);

    /**
     * @brief 增加窗口 WINDOW_UPDATE
     * @param stream_id 流 ID
     * @param amount 增量
     * @return 成功返回 true，增量为 0 或结果超过 2^31-1 时返回 false
     */
    bool add_window(uint32_t stream_id, byte_size amount);

    /**
     * @brief 获取流级可用窗口
     * @param stream_id 流 ID
     * @return 可发送字节数，窗口为负时返回 0
     */
    NEFORCE_NODISCARD byte_size window(uint32_t stream_id) const;

    /**
     * @brief 获取连接级流控窗口
     */
    NEFORCE_NODISCARD byte_size connection_window() const noexcept;

private:
    byte_size initial_window_;                               ///< 新流的初始窗口大小
    byte_size connection_window_;                            ///< 连接级流控窗口
    flat_unordered_map<uint32_t, byte_size> stream_windows_; ///< 流 ID 到流级窗口映射
};


/**
 * @class http2_settings
 * @brief HTTP/2 连接设置管理器
 */
class NEFORCE_API http2_settings {
public:
    http2_settings();

    void set(http2_settings_id id, uint32_t value);
    NEFORCE_NODISCARD uint32_t get(http2_settings_id id) const;

    NEFORCE_NODISCARD byte_size header_table_size() const;
    NEFORCE_NODISCARD bool enable_push() const;
    NEFORCE_NODISCARD uint32_t max_concurrent_streams() const;
    NEFORCE_NODISCARD byte_size initial_window_size() const;
    NEFORCE_NODISCARD byte_size max_frame_size() const;
    NEFORCE_NODISCARD uint32_t max_header_list_size() const;

    void apply_remote_settings(const http2_settings_frame& frame);

    static http2_settings defaults();

private:
    flat_unordered_map<uint16_t, uint32_t> params_; ///< SETTINGS 参数映射
};

/** @} */ // HTTP2

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP2_PROTOCOL_HPP__
