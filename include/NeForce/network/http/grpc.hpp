#ifndef NEFORCE_NETWORK_HTTP_GRPC_HPP__
#define NEFORCE_NETWORK_HTTP_GRPC_HPP__

/**
 * @file grpc.hpp
 * @brief gRPC 协议支持（基于 HTTP/2）
 */

#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/network/http/http_server_message.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @addtogroup HTTP2 HTTP/2
 * @{
 */

class http2_connection;
struct hpack_header_field;

/**
 * @defgroup gRPC gRPC
 * @brief gRPC协议支持（基于HTTP/2）
 *
 * gRPC over HTTP/2 协议栈：
 * - Content-Type: application/grpc[+proto]
 * - 消息帧格式: [压缩标志(1字节)] [长度(4字节BE)] [消息体]
 * - 响应尾部: grpc-status, grpc-message
 *
 * @section standards 遵循的国际标准
 * 本实现按以下规范实现 gRPC over HTTP/2 的核心子集：
 *
 * **gRPC 协议核心：**
 * - **gRPC over HTTP/2**：gRPC 协议规范（基于 HTTP/2 传输）
 *   https://github.com/grpc/grpc/blob/master/doc/PROTOCOL-HTTP2.md
 * - **gRPC Health Checking Protocol**：gRPC 健康检查协议
 *   https://github.com/grpc/grpc/blob/master/doc/health-checking.md
 * - **Protocol Buffers**：结构化数据序列化格式
 *   https://protobuf.dev/
 *
 * **底层 HTTP/2 传输：**
 * - **IETF RFC 7540**：HTTP/2（帧层、流、连接管理）
 *   https://www.rfc-editor.org/rfc/rfc7540.html
 * - **IETF RFC 7541**：HPACK（HTTP/2 头部压缩算法）
 *   https://www.rfc-editor.org/rfc/rfc7541.html
 *
 * @section grpc_capabilities 能力范围
 * - 已实现：unary 调用、服务端流式调用、消息前缀编解码、压缩标志校验、
 *   content-type / TE 校验、grpc-timeout 解析、grpc-message percent-encoding、响应 trailers。
 * - 未实现：客户端流式与双向流式调用、消息压缩/解压（gzip 等编码）、protobuf 生成、gRPC-Web、拦截器链。
 *
 * @section grpc_status_codes gRPC 状态码说明
 * 根据 gRPC 协议规范，gRPC 状态码用于表示 RPC 调用的结果：
 *
 * | 类别   | 状态码                       | 含义               |
 * |--------|------------------------------|--------------------|
 * | OK     | 0                            | 调用成功           |
 * | 客户端 | 1-9 (CANCELLED → NOT_FOUND) | 请求无效或不符合预期 |
 * | 系统   | 10-15 (ABORTED → DATA_LOSS) | 服务端内部处理失败 |
 * | 认证   | 16 (UNAUTHENTICATED)         | 缺少有效认证凭据   |
 *
 * @note gRPC 应用层错误应通过 HTTP 200 + grpc-status 表达，HTTP 状态码仅用于传输层或协议层无法建立 RPC 的场景。
 * @{
 */

NEFORCE_INLINE17 constexpr string_view grpc_content_type = "application/grpc";
NEFORCE_INLINE17 constexpr string_view grpc_content_type_proto = "application/grpc+proto";

/**
 * @brief gRPC 状态码
 */
enum class grpc_status : uint8_t {
    ok = 0,                  ///< 调用成功
    cancelled = 1,           ///< 调用被取消
    unknown = 2,             ///< 未知错误
    invalid_argument = 3,    ///< 客户端参数非法
    deadline_exceeded = 4,   ///< 超过截止时间
    not_found = 5,           ///< 资源不存在
    already_exists = 6,      ///< 资源已存在
    permission_denied = 7,   ///< 权限不足
    resource_exhausted = 8,  ///< 资源耗尽
    failed_precondition = 9, ///< 前置条件不满足
    aborted = 10,            ///< 操作被中止
    out_of_range = 11,       ///< 结果越界
    unimplemented = 12,      ///< 未实现的接口或能力
    internal = 13,           ///< 内部错误
    unavailable = 14,        ///< 服务不可用
    data_loss = 15,          ///< 数据损坏或丢失
    unauthenticated = 16,    ///< 未通过认证
};

/**
 * @struct grpc_message
 * @brief gRPC 消息帧
 *
 * gRPC消息格式（RFC标准）：
 *   [1 byte: compressed-flag (0=uncompressed, 1=compressed)]
 *   [4 bytes: message-length (big-endian)]
 *   [message-length bytes: payload]
 */
struct grpc_message {
    bool compressed{false}; ///< 压缩标志
    byte_vector payload;    ///< 消息负载

    grpc_message() = default;
    grpc_message(byte_vector data, bool comp = false) :
    compressed(comp),
    payload(move(data)) {}
};

/**
 * @class grpc_framer
 * @brief gRPC消息帧编解码器
 *
 * 线程安全的消息帧编码/解码。
 */
class NEFORCE_API grpc_framer {
public:
    /// 最大接收消息大小（默认4MB）
    byte_size max_receive_size{4_MB};

    grpc_framer() = default;

    /**
     * @brief 编码消息为gRPC帧格式的字节块
     */
    static byte_vector encode(const grpc_message& msg);

    /**
     * @brief 编码多个消息（连续写入同一buffer）
     */
    static byte_vector encode_messages(const vector<grpc_message>& messages);

    /**
     * @brief 从字节块解码gRPC帧
     * @param data 输入字节块
     * @param len 输入长度
     * @param out 输出消息列表
     * @return 成功解码的消息数量，-1表示帧格式错误
     * @note 长度前缀超过 max_receive_size、帧被截断或尾部存在残余字节时返回 -1，不会静默丢弃
     */
    int decode(const byte_t* data, size_t len, vector<grpc_message>& out);
};

/**
 * @class grpc_stream_writer
 * @brief gRPC over HTTP/2 服务端流写入器
 */
class NEFORCE_API grpc_stream_writer {
private:
    http2_connection& connection_; ///< 所属 HTTP/2 连接
    uint32_t stream_id_;           ///< 目标流
    bool started_{false};          ///< 是否已发送响应头
    bool finished_{false};         ///< 是否已发送尾部
    byte_vector pending_;          ///< 待发送的连续 gRPC 帧

public:
    /**
     * @brief 构造写入器
     * @param connection HTTP/2 连接
     * @param stream_id 目标流 ID
     */
    grpc_stream_writer(http2_connection& connection, uint32_t stream_id);

    /**
     * @brief 发送 gRPC 响应头
     */
    void start();

    /**
     * @brief 发送一条 gRPC 消息
     * @param message 消息
     * @return 成功返回 true
     */
    bool write(const grpc_message& message);

    /**
     * @brief 立即发送缓存帧
     */
    void flush();

    /**
     * @brief 发送尾部并结束流
     * @param status gRPC 状态
     * @param message 状态说明
     */
    void finish(grpc_status status = grpc_status::ok, const string& message = {});

    NEFORCE_NODISCARD bool started() const noexcept { return started_; }
    NEFORCE_NODISCARD bool finished() const noexcept { return finished_; }
};

/**
 * @class grpc_handler
 * @brief gRPC服务处理器基类
 *
 * 基于HTTP请求/响应模型实现gRPC unary调用。
 * 将gRPC帧解码为请求消息，执行处理逻辑，编码响应消息。
 *
 * 使用示例：
 * @code
 * class MyService : public grpc_handler {
 *     grpc_message handle(const grpc_message& request) override {
 *         string response = "Hello " + string(request.payload);
 *         return grpc_message(byte_vector(response.begin(), response.end()));
 *     }
 * };
 *
 * // 在HTTP路由中使用
 * router.post("/my.package.MyService/MyMethod", [&](http_request& req, http_response& res) {
 *     MyService svc;
 *     svc.process_unary(req, res);
 * });
 * @endcode
 */
class NEFORCE_API grpc_handler {
public:
    using unary_handler = function<grpc_message(const grpc_message&)>;
    using stream_handler = function<void(const grpc_message&, function<void(grpc_message)>)>;

private:
    grpc_framer framer_;

public:
    /**
     * @brief 是否强制要求 TE: trailers
     * @note 为 false 时缺失 TE: trailers 仅作为警告，为 true 时按 gRPC HTTP/2 映射拒绝该请求
     */
    bool require_te_trailers{false};

public:
    grpc_handler() = default;
    virtual ~grpc_handler() = default;

    /**
     * @brief 处理一元(unary) gRPC调用
     * @param request 请求
     * @param response 响应
     * @param handler 业务处理函数
     *
     * 失败时返回 HTTP 200 + 非 0 grpc-status 的 trailers-only 响应。
     *
     * @note 请求必须恰好包含一条消息，且 content-type 以 application/grpc 开头
     */
    void process_unary(http_request& request, http_response& response, unary_handler handler);

    /**
     * @brief 处理 HTTP/2 服务端流式调用
     * @param connection HTTP/2 连接
     * @param stream_id 流 ID
     * @param data 请求 DATA
     * @param len 请求长度
     * @param handler 流处理器，通过 sink 逐条发送响应消息
     * @note 需要调用方在 http2_connection 的 stream_handler 中接入
     */
    static void process_server_stream(http2_connection& connection, uint32_t stream_id, const byte_t* data, size_t len,
                                      const stream_handler& handler);

    /**
     * @brief 发送gRPC错误响应
     * @param response 响应
     * @param status gRPC 状态
     * @param message 状态说明
     */
    static void send_error(http_response& response, grpc_status status, const string& message);

    /**
     * @brief 将 gRPC 状态映射到最接近的 HTTP 状态码
     * @param status gRPC 状态
     * @return 对应的 HTTP 状态码
     * @note 该映射仅用于 HTTP/1.1 等非 gRPC 传输或诊断展示，gRPC over HTTP/2 应使用 HTTP 200 + grpc-status
     */
    static http_status grpc_to_http_status(grpc_status status) noexcept;

    /**
     * @brief 校验 gRPC 请求的 HTTP/2 映射要求
     * @param request 请求
     * @param require_te_trailers 是否强制要求 TE: trailers
     * @param te_warning 未携带 TE: trailers 时置为 true
     * @return 校验结果，ok 表示可继续处理
     */
    static grpc_status validate_request(const http_request& request, bool require_te_trailers, bool& te_warning);

    /**
     * @brief 校验消息压缩标志与 grpc-encoding 协商是否一致
     * @param request 请求
     * @param message 待校验消息
     * @return 校验结果
     */
    static grpc_status validate_message_encoding(const http_request& request, const grpc_message& message);

    /**
     * @brief 解析 grpc-timeout 头
     * @param value 头部值，格式为 1-8 位数字加单位（H/M/S/m/u/n）
     * @param timeout_milliseconds 输出超时毫秒数
     * @return 解析成功返回 true
     */
    static bool parse_timeout(string_view value, uint64_t& timeout_milliseconds);

    /**
     * @brief 对 grpc-message 做 percent-encoding
     * @param message 原始消息
     * @return 编码后的消息
     */
    static string encode_message(const string& message);

    /**
     * @brief 对 grpc-message 做 percent-decoding
     * @param value 编码后的消息
     * @return 原始消息，非法转义序列按字面量保留
     */
    static string decode_message(string_view value);
};

// TODO: Client streaming support — implement request-streaming handler with backpressure and flow control
// TODO: Server streaming support — implement response-streaming handler with chunked gRPC frames
// TODO: Bidirectional streaming support — full duplex bidi streaming with concurrent read/write channels
// TODO: Protobuf integration — code generation from .proto files, typed request/response wrappers (beyond raw byte_vector)
// TODO: gRPC-Web support — gRPC-Web protocol translation for browser-based gRPC clients (text and binary modes)
// TODO: gRPC interceptor chain — unary/stream interceptor stack for logging, auth, metrics, tracing

/** @} */ // gRPC

/** @} */ // HTTP2

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_GRPC_HPP__
