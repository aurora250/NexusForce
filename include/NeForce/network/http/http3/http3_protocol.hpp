#ifndef NEFORCE_NETWORK_HTTP_HTTP3_PROTOCOL_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_PROTOCOL_HPP__

/**
 * @file http3_protocol.hpp
 * @brief HTTP/3 协议核心
 *
 * 提供 HTTP/3 帧、SETTINGS、请求/响应字段段、流类型以及基于 QUIC 流的分帧与会话状态。
 */

#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/byte_reader.hpp"
#include "NeForce/core/memory/unique_ptr.hpp"
#include "NeForce/network/http/http3/qpack.hpp"
#include "NeForce/network/http/http3/quic_protocol.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @defgroup HTTP3 HTTP/3
 * @brief HTTP/3 协议组件
 * @{
 */

NEFORCE_BEGIN_INNER__
class http3_peer_control;
NEFORCE_END_INNER__


/**
 * @enum http3_error
 * @brief HTTP/3 错误码
 */
enum class http3_error : uint64_t {
    no_error = 0x100,                   ///< 无错误
    general_protocol_error = 0x101,     ///< 通用协议错误
    internal_error = 0x102,             ///< 内部错误
    stream_creation_error = 0x103,      ///< 流创建错误
    closed_critical_stream = 0x104,     ///< 关键流被关闭
    frame_unexpected = 0x105,           ///< 帧出现在不允许的流上
    frame_error = 0x106,                ///< 帧格式错误
    excessive_load = 0x107,             ///< 负载过高
    id_error = 0x108,                   ///< 流 ID 错误
    settings_error = 0x109,             ///< SETTINGS 错误
    missing_settings = 0x10a,           ///< 缺少 SETTINGS
    request_rejected = 0x10b,           ///< 请求被拒绝
    request_cancelled = 0x10c,          ///< 请求被取消
    request_incomplete = 0x10d,         ///< 请求不完整
    message_error = 0x10e,              ///< 消息错误
    connect_error = 0x10f,              ///< CONNECT 隧道错误
    version_fallback = 0x110,           ///< 版本回退
    qpack_decompression_failed = 0x200, ///< QPACK 解压失败
    qpack_encoder_stream_error = 0x201, ///< QPACK 编码器流错误
    qpack_decoder_stream_error = 0x202  ///< QPACK 解码器流错误
};

/**
 * @enum http3_stream_type
 * @brief HTTP/3 单向流类型
 */
enum class http3_stream_type : uint64_t {
    control = 0x00,       ///< 控制流
    push = 0x01,          ///< 服务端推送流
    qpack_encoder = 0x02, ///< QPACK 编码器流
    qpack_decoder = 0x03  ///< QPACK 解码器流
};

/**
 * @enum http3_frame_type
 * @brief HTTP/3 帧类型
 */
enum class http3_frame_type : uint64_t {
    data = 0x00,          ///< DATA 正文
    headers = 0x01,       ///< HEADERS 字段段
    cancel_push = 0x03,   ///< CANCEL_PUSH
    settings = 0x04,      ///< SETTINGS
    push_promise = 0x05,  ///< PUSH_PROMISE
    goaway = 0x07,        ///< GOAWAY
    max_push_id = 0x0d,   ///< MAX_PUSH_ID
    duplicate_push = 0x0e ///< DUPLICATE_PUSH
};

NEFORCE_INLINE17 constexpr uint64_t http3_settings_qpack_max_table_capacity = 0x01;
NEFORCE_INLINE17 constexpr uint64_t http3_settings_max_field_section_size = 0x06;
NEFORCE_INLINE17 constexpr uint64_t http3_settings_qpack_blocked_streams = 0x07;
NEFORCE_INLINE17 constexpr uint64_t http3_settings_enable_connect_protocol = 0x08;
NEFORCE_INLINE17 constexpr uint64_t http3_settings_h3_datagram = 0x33;


/**
 * @struct http3_settings
 * @brief HTTP/3 SETTINGS 参数
 */
struct NEFORCE_API http3_settings {
    uint64_t qpack_max_table_capacity = 0;         ///< QPACK 动态表容量
    uint64_t max_field_section_size = 0xFFFFFFFFU; ///< 字段段最大字节数
    uint64_t qpack_blocked_streams = 0;            ///< 允许阻塞的流数量
    bool enable_connect_protocol = false;          ///< 是否启用 CONNECT 扩展
    bool h3_datagram = false;                      ///< 是否启用 H3 DATAGRAM
};

/**
 * @struct http3_frame
 * @brief HTTP/3 帧
 */
struct NEFORCE_API http3_frame {
    http3_frame_type type = http3_frame_type::data; ///< 帧类型
    byte_vector payload;                            ///< 帧负载
};

/**
 * @class http3_frame_codec
 * @brief HTTP/3 帧与 SETTINGS 编解码
 */
class NEFORCE_API http3_frame_codec {
public:
    /**
     * @brief 编码一个 HTTP/3 帧
     * @param type 帧类型
     * @param payload 帧负载
     * @return 线上字节
     */
    static byte_vector encode(http3_frame_type type, string_view payload);

    /**
     * @brief 从字节读取器解码一个帧
     * @param cursor 输入读取器
     * @param frame 输出帧
     * @param error 输出错误码
     * @return 成功返回 true，数据不足返回 false，格式错误返回 false 并设置错误
     */
    static bool decode(byte_reader& cursor, http3_frame& frame, http3_error& error);

    /**
     * @brief 编码 SETTINGS 帧
     * @param settings 设置
     * @return SETTINGS 帧字节
     */
    static byte_vector encode_settings(const http3_settings& settings);

    /**
     * @brief 解码 SETTINGS 帧负载
     * @param payload 帧负载
     * @param settings 输出设置
     * @param error 输出错误码
     * @return 成功返回 true
     */
    static bool decode_settings(string_view payload, http3_settings& settings, http3_error& error);

    /**
     * @brief 构造 DATA 帧
     * @param data 正文字节
     * @return 帧字节
     */
    static byte_vector encode_data(string_view data);

    /**
     * @brief 构造 GOAWAY 帧
     * @param stream_id 最后一个可处理流 ID
     * @return 帧字节
     */
    static byte_vector encode_goaway(uint64_t stream_id);

    /**
     * @brief 构造 MAX_PUSH_ID 帧
     * @param push_id 最大推送 ID
     * @return 帧字节
     */
    static byte_vector encode_max_push_id(uint64_t push_id);
};


/**
 * @struct http3_request_head
 * @brief HTTP/3 请求/响应头字段
 */
struct NEFORCE_API http3_request_head {
    string method;                     ///< :method
    string scheme;                     ///< :scheme
    string path;                       ///< :path
    string authority;                  ///< :authority
    vector<qpack_field> fields;        ///< 普通头字段
    uint16_t status = 0;               ///< 响应 :status，请求时为 0
    vector<qpack_field> trailers;      ///< 请求尾部字段
    optional<uint64_t> content_length; ///< 已验证的 Content-Length，未声明时为空
};

/**
 * @struct http3_encoded_request
 * @brief HTTP/3 请求编码结果
 */
struct NEFORCE_API http3_encoded_request {
    byte_vector encoder_stream; ///< 需要写入 QPACK 编码器流的数据
    byte_vector stream_data;    ///< 需要写入请求流的数据
};

/**
 * @class http3_message_codec
 * @brief HTTP/3 请求/响应字段段与正文编解码
 */
class NEFORCE_API http3_message_codec {
private:
    qpack_encoder encoder_;
    qpack_decoder decoder_;
    bool decode_head(uint64_t stream_id, string_view field_section, bool response, http3_request_head& head,
                     http3_error& error);

public:
    http3_message_codec();

    /**
     * @brief 编码请求
     * @param stream_id 请求流 ID
     * @param head 请求头
     * @param body 请求正文
     * @param last 是否结束请求流
     * @return 编码结果
     */
    NEFORCE_NODISCARD http3_encoded_request encode_request(uint64_t stream_id, const http3_request_head& head,
                                                           string_view body, bool last = true);

    /**
     * @brief 解码请求头字段段
     * @param stream_id 请求流 ID
     * @param field_section QPACK 字段段
     * @param head 输出请求头
     * @param error 输出 HTTP/3 错误
     * @return 成功返回 true
     */
    bool decode_request_head(uint64_t stream_id, string_view field_section, http3_request_head& head,
                             http3_error& error);

    NEFORCE_NODISCARD http3_encoded_request encode_response(uint64_t stream_id, uint16_t status,
                                                            const vector<qpack_field>& fields, string_view body,
                                                            bool last = true);

    /**
     * @brief 解码并校验响应字段段
     */
    bool decode_response_head(uint64_t stream_id, string_view field_section, http3_request_head& head,
                              http3_error& error);

    /**
     * @brief 解码并校验尾部字段段
     *
     * 字段语义错误返回 message_error，QPACK 解码错误返回连接级错误。
     */
    bool decode_trailers(uint64_t stream_id, string_view field_section, vector<qpack_field>& trailers,
                         http3_error& error);

    /**
     * @brief 处理 QPACK 编码器流数据
     * @param data 数据
     * @param len 长度
     * @param error 输出错误
     * @return 成功返回 true
     */
    bool feed_encoder_stream(const byte_t* data, size_t len, http3_error& error);

    /**
     * @brief 取出 QPACK 解码器流输出
     * @return 解码器流指令
     */
    NEFORCE_NODISCARD byte_vector take_decoder_stream();

    NEFORCE_NODISCARD qpack_encoder& encoder() noexcept;

    NEFORCE_NODISCARD qpack_decoder& decoder() noexcept;
};


/**
 * @class http3_stream_assembler
 * @brief QUIC 字节流到 HTTP/3 帧的增量重组器
 */
class NEFORCE_API http3_stream_assembler {
private:
    byte_vector buffer_;

public:
    /**
     * @brief 追加 QUIC 流字节
     * @param data 数据
     * @param len 长度
     */
    void feed(const byte_t* data, size_t len);

    /**
     * @brief 取出下一个完整帧
     * @param frame 输出帧
     * @param error 输出错误
     * @return 有完整帧返回 true，数据不足返回 false 且不设置错误
     */
    bool next(http3_frame& frame, http3_error& error);

    NEFORCE_NODISCARD size_t buffered_bytes() const noexcept;

    /**
     * @brief 读取缓冲中尚未完成的帧声明长度
     * @return 已包含完整类型与长度字段时返回长度，否则返回空
     */
    NEFORCE_NODISCARD optional<uint64_t> pending_frame_length() const noexcept;

    void clear() noexcept;
};


/**
 * @class http3_session
 * @brief HTTP/3 连接级流与消息状态
 */
class NEFORCE_API http3_session {
public:
    using request_handler = function<void(uint64_t stream_id, const http3_request_head& head, string_view body)>;
    using control_handler = function<void(http3_frame_type type, string_view payload)>;

private:
    struct pending_request {
        http3_stream_assembler assembler_;
        http3_request_head head_;
        string body_;
        size_t wire_bytes_{0};
        bool has_headers_{false};
        bool has_trailers_{false};
        bool rejected_{false};
    };

    http3_settings settings_;
    http3_message_codec message_codec_;
    unique_ptr<inner::http3_peer_control> peer_control_;
    flat_unordered_map<uint64_t, pending_request> requests_;
    vector<uint64_t> local_critical_streams_;
    size_t request_bytes_{0};

public:
    request_handler on_request;
    control_handler on_control;

public:
    /**
     * @brief 创建使用静态 QPACK 的服务端消息会话
     */
    explicit http3_session(http3_settings settings = {});

    /**
     * @brief 销毁会话及其对端流状态
     */
    ~http3_session();

    /**
     * @brief 取得本端 SETTINGS
     * @return 设置
     */
    NEFORCE_NODISCARD const http3_settings& settings() const noexcept;

    /**
     * @brief 生成本端控制流内容
     * @return SETTINGS 帧字节
     */
    NEFORCE_NODISCARD byte_vector make_control_stream() const;

    /**
     * @brief 编码请求
     * @param stream_id 请求流 ID
     * @param head 请求头
     * @param body 正文
     * @return 编码结果
     */
    NEFORCE_NODISCARD http3_encoded_request encode_request(uint64_t stream_id, const http3_request_head& head,
                                                           string_view body);

    /**
     * @brief 输入 QUIC 流数据
     * @param stream_id 流 ID
     * @param data 数据
     * @param len 长度
     * @param fin 是否 FIN
     * @param unidirectional 是否单向流
     * @param error 输出错误
     * @return 成功返回 true
     */
    bool feed_stream(uint64_t stream_id, const byte_t* data, size_t len, bool fin, bool unidirectional,
                     http3_error& error);

    /**
     * @brief 处理对端流重置；关键单向流重置返回连接级错误
     */
    bool reset_peer_stream(uint64_t stream_id, http3_error& error);

    /**
     * @brief 登记本地发起的关键单向流，检测对端关闭
     * @param stream_id 本地关键流 ID
     */
    void register_local_critical_stream(uint64_t stream_id);

    /**
     * @brief 查询是否已接收有效的对端 SETTINGS
     */
    NEFORCE_NODISCARD bool settings_received() const noexcept;
};

/** @} */ // HTTP3

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP3_PROTOCOL_HPP__
