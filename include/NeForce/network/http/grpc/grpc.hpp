#ifndef NEFORCE_NETWORK_HTTP_GRPC_HPP__
#define NEFORCE_NETWORK_HTTP_GRPC_HPP__

/**
 * @file grpc.hpp
 * @brief 基于 HTTP/2 的 gRPC 协议支持
 */

#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/network/http/http2/http2_client.hpp"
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
 * 支持范围：
 * - unary 调用
 * - 服务端流式调用
 * - 双向流会话
 * - 消息前缀编解码
 * - identity/gzip 消息压缩与 grpc-encoding / grpc-accept-encoding 协商
 * - 压缩标志校验
 * - content-type / TE 校验
 * - grpc-timeout 解析
 * - grpc-message percent-encoding
 * - 响应 trailers
 * - unary 与 server-stream 可插拔拦截器链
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

/**
 * @enum grpc_compression
 * @brief gRPC 消息压缩算法
 */
enum class grpc_compression : uint8_t {
    identity = 0, ///< 不压缩
    gzip = 1      ///< gzip
};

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

/** @} */ // gRPC

/** @} */ // HTTP2

/** @} */ // HTTP

NEFORCE_END_HTTP__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct grpc_exception
 * @brief 携带 gRPC 状态码的异常
 */
struct NEFORCE_API grpc_exception final : exception {
    http::grpc_status status{http::grpc_status::unknown};

    /**
     * @brief 构造函数
     * @param code gRPC 状态码
     * @param info 错误说明
     */
    explicit grpc_exception(http::grpc_status code, const char* info = "gRPC call failed.") noexcept :
    exception(info),
    status(code) {}

    NEFORCE_NODISCARD const char* type() const noexcept override { return "grpc_exception"; }
    NEFORCE_NODISCARD exception* clone() const override { return new grpc_exception(*this); }
    NEFORCE_NORETURN void rethrow() const override { throw *this; }
};

/** @} */ // Exceptions

NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @addtogroup HTTP2 HTTP/2
 * @{
 */

/**
 * @addtogroup gRPC gRPC
 * @{
 */

/**
 * @struct grpc_message
 * @brief gRPC 消息帧
 *
 * gRPC消息格式：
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
 * @class grpc_interceptor_chain
 * @brief gRPC 拦截器链
 *
 * 支持一元调用与服务端流式调用两条独立链路。
 *
 * @note 拦截器实例会被复制进链中，应可拷贝且线程安全
 */
class NEFORCE_API grpc_interceptor_chain {
public:
    using next = function<grpc_status(const grpc_message&, grpc_message&)>;
    using interceptor = function<grpc_status(const grpc_message&, grpc_message&, const next&)>;
    using stream_next = function<grpc_status(const grpc_message&)>;
    using stream_interceptor = function<grpc_status(const grpc_message&, const stream_next&)>;

private:
    vector<interceptor> interceptors_;
    vector<stream_interceptor> stream_interceptors_;

public:
    /**
     * @brief 添加一元调用拦截器
     * @param value 拦截器
     */
    void add(interceptor value);

    /**
     * @brief 添加服务端流式调用拦截器
     * @param value 拦截器，接收首条请求消息并返回最终状态
     */
    void add_stream(stream_interceptor value);

    /**
     * @brief 执行一元拦截器链并调用最终 handler
     * @param request 明文请求消息
     * @param response 响应消息
     * @param terminal 业务 handler
     * @param error_message 可选错误说明输出
     * @return gRPC 状态
     */
    NEFORCE_NODISCARD grpc_status run(const grpc_message& request, grpc_message& response,
                                      function<grpc_status(const grpc_message&, grpc_message&)> terminal,
                                      string* error_message = nullptr) const;

    /**
     * @brief 执行服务端流式拦截器链并调用最终流处理
     * @param request 首条明文请求消息
     * @param terminal 流处理，负责启动业务处理器
     * @param error_message 可选错误说明输出
     * @return gRPC 状态
     */
    NEFORCE_NODISCARD grpc_status run_stream(const grpc_message& request,
                                             function<grpc_status(const grpc_message&)> terminal,
                                             string* error_message = nullptr) const;

    /**
     * @brief 是否拥有拦截器
     * @return 无拦截器则返回 true
     */
    NEFORCE_NODISCARD bool empty() const noexcept;

    /**
     * @brief 获取一元拦截器数量
     * @return 拦截器数量
     */
    NEFORCE_NODISCARD size_t size() const noexcept;

    /**
     * @brief 获取流式拦截器数量
     * @return 拦截器数量
     */
    NEFORCE_NODISCARD size_t stream_size() const noexcept;
};

/**
 * @class grpc_logging_interceptor
 * @brief 日志拦截器示例
 */
class NEFORCE_API grpc_logging_interceptor {
public:
    /// 日志输出回调
    using log_sink = function<void(string_view level, string_view message)>;

    /**
     * @brief 构造函数
     * @param sink 日志输出回调
     * @param prefix 日志前缀
     */
    explicit grpc_logging_interceptor(log_sink sink, string prefix = "grpc");

    /**
     * @brief 一元调用拦截
     * @param request 请求消息
     * @param response 响应消息
     * @param continuation 后继调用
     * @return gRPC 状态
     */
    grpc_status operator()(const grpc_message& request, grpc_message& response,
                           const grpc_interceptor_chain::next& continuation) const;

    /**
     * @brief 服务端流式调用拦截
     * @param request 首条请求消息
     * @param continuation 后继调用
     * @return gRPC 状态
     */
    grpc_status operator()(const grpc_message& request, const grpc_interceptor_chain::stream_next& continuation) const;

private:
    log_sink sink_; ///< 日志输出回调
    string prefix_; ///< 日志前缀
};

/**
 * @class grpc_auth_interceptor
 * @brief 认证拦截器示例
 *
 * 从关联请求的 authorization 头提取 Bearer token，并通过校验回调决定是否放行。
 */
class NEFORCE_API grpc_auth_interceptor {
public:
    /// token 校验回调
    using token_validator = function<bool(string_view token)>;

    /**
     * @brief 构造函数
     * @param request 关联的 HTTP 请求
     * @param validator token 校验回调
     * @param scheme 认证方案名称
     */
    explicit grpc_auth_interceptor(const http_request& request, token_validator validator, string scheme = "Bearer");

    /**
     * @brief 一元调用拦截
     * @param request 请求消息
     * @param response 响应消息
     * @param continuation 后继调用
     * @return 认证通过返回后继状态，否则返回 unauthenticated
     */
    grpc_status operator()(const grpc_message& request, grpc_message& response,
                           const grpc_interceptor_chain::next& continuation) const;

    /**
     * @brief 服务端流式调用拦截
     * @param request 首条请求消息
     * @param continuation 后继调用
     * @return 认证通过返回后继状态，否则返回 unauthenticated
     */
    grpc_status operator()(const grpc_message& request, const grpc_interceptor_chain::stream_next& continuation) const;

private:
    NEFORCE_NODISCARD grpc_status authorize() const;

    const http_request* request_; ///< 关联请求
    token_validator validator_;   ///< token 校验回调
    string scheme_;               ///< 认证方案名称
};

/**
 * @class grpc_metrics_interceptor
 * @brief 指标拦截器示例
 */
class NEFORCE_API grpc_metrics_interceptor {
public:
    /**
     * @struct metrics_snapshot
     * @brief 指标快照
     */
    struct metrics_snapshot {
        uint64_t calls{0};                  ///< 调用总数
        uint64_t failures{0};               ///< 失败调用数
        microseconds total_microseconds{0}; ///< 累计耗时
    };

    grpc_metrics_interceptor();

    /**
     * @brief 一元调用拦截
     * @param request 请求消息
     * @param response 响应消息
     * @param continuation 后继调用
     * @return 后继状态
     */
    grpc_status operator()(const grpc_message& request, grpc_message& response,
                           const grpc_interceptor_chain::next& continuation) const;

    /**
     * @brief 服务端流式调用拦截
     * @param request 首条请求消息
     * @param continuation 后继调用
     * @return 后继状态
     */
    grpc_status operator()(const grpc_message& request, const grpc_interceptor_chain::stream_next& continuation) const;

    /**
     * @brief 获取指标快照
     * @return 线程安全的指标快照
     */
    NEFORCE_NODISCARD metrics_snapshot snapshot() const noexcept;

private:
    struct metrics_state {
        mutable mutex mutex_;               ///< 保护以下计数器
        uint64_t calls{0};                  ///< 调用总数
        uint64_t failures{0};               ///< 失败调用数
        microseconds total_microseconds{0}; ///< 累计耗时
    };

    void record(bool failed, microseconds ms) const noexcept;

    shared_ptr<metrics_state> state_; ///< 共享计数状态
};

/**
 * @class grpc_framer
 * @brief gRPC消息帧编解码器
 *
 * 线程安全的消息帧编码/解码。
 */
class NEFORCE_API grpc_framer {
public:
    byte_size max_receive_size{4_MB}; ///< 最大接收消息大小

public:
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
    http2_connection& connection_;                             ///< 所属 HTTP/2 连接
    uint32_t stream_id_;                                       ///< 目标流
    grpc_compression compression_{grpc_compression::identity}; ///< 响应压缩算法
    bool started_{false};                                      ///< 是否已发送响应头
    bool finished_{false};                                     ///< 是否已发送尾部
    byte_vector pending_;                                      ///< 待发送的连续 gRPC 帧

public:
    /**
     * @brief 构造写入器
     * @param connection HTTP/2 连接
     * @param stream_id 目标流 ID
     * @param compression 响应压缩算法，默认 identity
     */
    grpc_stream_writer(http2_connection& connection, uint32_t stream_id,
                       grpc_compression compression = grpc_compression::identity);

    /**
     * @brief 设置响应压缩算法
     * @param compression 压缩算法
     * @note 必须在发送响应头之前调用；发送响应头之后调用不会生效
     */
    void set_compression(grpc_compression compression) noexcept;

    /**
     * @brief 获取响应压缩算法
     * @return 当前压缩算法
     */
    NEFORCE_NODISCARD grpc_compression compression() const noexcept;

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

    NEFORCE_NODISCARD bool started() const noexcept;

    NEFORCE_NODISCARD bool finished() const noexcept;
};


/**
 * @class grpc_bidi_session
 * @brief gRPC 双向流会话
 *
 * 组合 grpc_stream_writer 与增量帧解码器：调用方把 http2_connection 的 DATA 分块
 * 交给 process()，每解出一条消息便回调业务处理器；业务可通过 send()/finish()
 * 立即回写响应消息或结束流。请求与响应分别按 grpc-encoding 解压/压缩，支持 identity/gzip。
 *
 * 使用示例：
 * @code
 * grpc_bidi_session session(connection, stream_id, "gzip", grpc_compression::gzip);
 * session.set_handler([](grpc_bidi_session& s, const grpc_message& request, bool end_stream) {
 *     grpc_message reply;
 *     reply.payload = request.payload;
 *     s.send(reply);
 *     if (end_stream) {
 *         s.finish(grpc_status::ok);
 *     }
 * });
 * grpc_bidi_session::attach(connection, session);
 * @endcode
 */
class NEFORCE_API grpc_bidi_session {
public:
    /**
     * @brief gRPC 双向流消息回调
     * @param session 当前双向流会话
     * @param message 已解码的请求消息
     * @param end_stream 该消息之后客户端是否已结束发送
     */
    using message_handler = function<void(grpc_bidi_session& session, const grpc_message& message, bool end_stream)>;

public:
    /**
     * @brief 构造双向流会话
     * @param connection HTTP/2 连接
     * @param stream_id 目标流 ID
     * @param request_encoding 请求压缩算法名称
     * @param response_encoding 响应压缩算法
     */
    grpc_bidi_session(http2_connection& connection, uint32_t stream_id, string request_encoding = {},
                      grpc_compression response_encoding = grpc_compression::identity);

    ~grpc_bidi_session() = default;
    grpc_bidi_session(const grpc_bidi_session&) = delete;
    grpc_bidi_session& operator=(const grpc_bidi_session&) = delete;

    /**
     * @brief 发送响应头
     */
    void start();

    /**
     * @brief 发送一条明文响应消息
     * @param message 消息
     */
    bool send(const grpc_message& message);

    /**
     * @brief 发送 trailers 并结束流
     * @param status 状态
     * @param message 消息
     */
    void finish(grpc_status status = grpc_status::ok, const string& message = {});

    /**
     * @brief 设置完整消息回调
     * @param handler 消息回调
     */
    void set_message_handler(message_handler handler);

    /**
     * @brief 处理一个请求 DATA 分块
     * @param data 数据指针，可为空
     * @param len 数据长度
     * @param end_stream 是否为流的最后一个 DATA 分块
     * @return 成功返回 true，帧格式错误、编码错误或存在残留半包返回 false
     */
    bool process(const byte_t* data, size_t len, bool end_stream);

    /**
     * @brief 处理一个请求 DATA 分块（显式指定回调）
     * @param data 数据指针，可为空
     * @param len 数据长度
     * @param end_stream 是否为流的最后一个 DATA 分块
     * @param handler 消息回调
     * @return 成功返回 true，帧格式错误、编码错误或存在残留半包返回 false
     */
    bool process(const byte_t* data, size_t len, bool end_stream, const message_handler& handler);

    /**
     * @brief 将双向会话接入 HTTP/2 连接的 DATA 分块回调
     * @param connection HTTP/2 连接
     * @param session 会话实例
     */
    static void attach(http2_connection& connection, grpc_bidi_session& session);

    NEFORCE_NODISCARD bool started() const noexcept;

    NEFORCE_NODISCARD bool finished() const noexcept;

    NEFORCE_NODISCARD uint32_t stream_id() const noexcept;

private:
    http2_connection& connection_;
    uint32_t stream_id_;
    string encoding_;
    grpc_stream_writer writer_;
    grpc_framer framer_;
    byte_vector pending_;
    message_handler handler_;
};


/**
 * @class grpc_client_stream_session
 * @brief gRPC 客户端流式服务端会话
 *
 * 增量解码客户端发送的 N 条请求消息，每解出一条就回调业务处理器。
 *
 * 使用示例：
 * @code
 * grpc_client_stream_session session(connection, stream_id, "gzip", grpc_compression::gzip);
 * uint32_t count = 0;
 * session.set_message_handler([&count](const grpc_message&, bool) { ++count; });
 * session.set_response_provider([&count] { return grpc_message(...); });
 * grpc_client_stream_session::attach(connection, session);
 * @endcode
 */
class NEFORCE_API grpc_client_stream_session {
public:
    /**
     * @brief 请求消息回调
     * @param message 已解压的请求消息
     * @param end_stream 该消息之后客户端是否已结束发送
     */
    using message_handler = function<void(const grpc_message& message, bool end_stream)>;

    /**
     * @brief 响应消息生成器，在客户端 END_STREAM 时调用一次
     * @return 唯一一条响应消息
     */
    using response_provider = function<grpc_message()>;

public:
    /**
     * @brief 构造客户端流式服务端会话
     * @param connection HTTP/2 连接
     * @param stream_id 目标流 ID
     * @param request_encoding 请求压缩算法名称
     * @param response_encoding 响应压缩算法
     */
    grpc_client_stream_session(http2_connection& connection, uint32_t stream_id, string request_encoding = {},
                               grpc_compression response_encoding = grpc_compression::identity);

    ~grpc_client_stream_session() = default;

    grpc_client_stream_session(const grpc_client_stream_session&) = delete;
    grpc_client_stream_session& operator=(const grpc_client_stream_session&) = delete;

    /**
     * @brief 设置逐条请求消息回调
     * @param handler 消息回调
     */
    void set_message_handler(message_handler handler);

    /**
     * @brief 设置客户端结束时要发送的唯一响应消息
     * @param response 响应消息
     */
    void set_response(grpc_message response);

    /**
     * @brief 设置客户端结束时的响应生成器
     * @param provider 响应生成器
     */
    void set_response_provider(response_provider provider);

    /**
     * @brief 设置结束时写入 trailers 的状态
     * @param status gRPC 状态
     * @param message 状态说明
     */
    void set_finish_status(grpc_status status, string message = {});

    /**
     * @brief 处理一个请求 DATA 分块
     * @param data 数据指针，可为空
     * @param len 数据长度
     * @param end_stream 是否为请求流的最后一个 DATA 分块
     * @return 帧格式与压缩解码成功返回 true
     */
    bool process(const byte_t* data, size_t len, bool end_stream);

    /**
     * @brief 发送 trailers 并结束流
     * @param status gRPC 状态
     * @param message 状态说明
     */
    void finish(grpc_status status = grpc_status::ok, const string& message = {});

    /**
     * @brief 将会话接入 HTTP/2 连接的分块数据回调
     * @param connection HTTP/2 连接
     * @param session 会话实例
     */
    static void attach(http2_connection& connection, grpc_client_stream_session& session);

    NEFORCE_NODISCARD bool started() const noexcept;

    NEFORCE_NODISCARD bool finished() const noexcept;

    NEFORCE_NODISCARD uint32_t stream_id() const noexcept;

private:
    void serve_response();

    grpc_bidi_session session_;
    message_handler handler_;
    response_provider provider_;
    grpc_message response_;
    bool has_response_{false};
    grpc_status finish_status_{grpc_status::ok};
    string finish_message_;
};

/**
 * @struct grpc_stream_settings
 * @brief 服务端流式调用的压缩协商与拦截器配置
 */
struct NEFORCE_API grpc_stream_settings {
    string_view grpc_encoding;                                      ///< 请求压缩算法
    string_view grpc_accept_encoding;                               ///< 可接受的响应压缩算法
    grpc_compression response_encoding{grpc_compression::identity}; ///< 期望的响应压缩算法
    const grpc_interceptor_chain* interceptors{nullptr};            ///< 流式拦截器链
};


/**
 * @class grpc_handler
 * @brief gRPC 服务处理器基类
 *
 * 基于 HTTP 请求/响应模型实现 gRPC unary 调用。
 * 将 gRPC 帧解码为请求消息，执行处理逻辑，编码响应消息。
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
 * // 在 HTTP 路由中使用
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

public:
    bool require_te_trailers{false};                                   ///< 是否强制要求 TE: trailers
    grpc_compression response_compression{grpc_compression::identity}; ///< 一元调用的响应压缩算法

private:
    grpc_framer framer_;
    grpc_interceptor_chain interceptors_;

public:
    grpc_handler();
    virtual ~grpc_handler();

    NEFORCE_NODISCARD grpc_interceptor_chain& interceptors() noexcept;

    NEFORCE_NODISCARD const grpc_interceptor_chain& interceptors() const noexcept;

    /**
     * @brief 处理一元 (unary) gRPC 调用
     * @param request 请求
     * @param response 响应
     * @param handler 业务处理函数
     * @note 请求必须恰好包含一条消息且 content-type 以 application/grpc 开始
     */
    void process_unary(http_request& request, http_response& response, unary_handler handler);

    /**
     * @brief 处理 HTTP/2 服务端流式调用
     * @param connection HTTP/2 连接
     * @param stream_id 流 ID
     * @param data 请求 DATA
     * @param len 请求长度
     * @param handler 流处理器，通过 sink 逐条发送响应消息
     */
    static void process_server_stream(http2_connection& connection, uint32_t stream_id, const byte_t* data, size_t len,
                                      const stream_handler& handler);

    /**
     * @brief 处理 HTTP/2 服务端流式调用
     * @param connection HTTP/2 连接
     * @param stream_id 流 ID
     * @param data 请求 DATA
     * @param len 请求长度
     * @param handler 流处理器
     * @param settings 压缩协商与拦截器配置
     */
    static void process_server_stream(http2_connection& connection, uint32_t stream_id, const byte_t* data, size_t len,
                                      const stream_handler& handler, const grpc_stream_settings& settings);

    /**
     * @brief 处理 gRPC 客户端流式调用
     * @param connection HTTP/2 连接
     * @param stream_id 流 ID
     * @param data 请求 DATA，可包含多条 gRPC 消息
     * @param len 请求长度
     * @param handler 逐条请求消息回调
     * @param response 客户端结束后发送的唯一响应消息
     * @param settings 压缩协商配置
     */
    static void process_client_stream(http2_connection& connection, uint32_t stream_id, const byte_t* data, size_t len,
                                      const function<void(const grpc_message&)>& handler, const grpc_message& response,
                                      const grpc_stream_settings& settings);

    /**
     * @brief 处理 gRPC 客户端流式调用
     * @param connection HTTP/2 连接
     * @param stream_id 流 ID
     * @param data 请求 DATA，可包含多条 gRPC 消息
     * @param len 请求长度
     * @param handler 逐条请求消息回调
     * @param responder 客户端结束时的响应生成器
     * @param settings 压缩协商配置
     */
    static void process_client_stream(http2_connection& connection, uint32_t stream_id, const byte_t* data, size_t len,
                                      const function<void(const grpc_message&)>& handler,
                                      const function<grpc_message()>& responder, const grpc_stream_settings& settings);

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

    /**
     * @brief 检查 gRPC 压缩算法名称是否受支持
     * @param encoding grpc-encoding 值
     * @return 支持返回 true
     */
    NEFORCE_NODISCARD static bool compression_supported(string_view encoding) noexcept;

    /**
     * @brief 获取压缩算法的规范名称
     * @param compression 压缩算法
     * @return "identity" 或 "gzip"
     */
    NEFORCE_NODISCARD static string_view compression_name(grpc_compression compression) noexcept;

    /**
     * @brief 判断 grpc-accept-encoding 是否接受指定压缩算法
     * @param accept_encoding grpc-accept-encoding 头值，逗号分隔
     * @param compression 待协商的响应压缩算法
     * @return 接受返回 true
     */
    NEFORCE_NODISCARD static bool accepts_encoding(string_view accept_encoding, grpc_compression compression);

    /**
     * @brief 按 gRPC 压缩算法压缩消息负载
     * @param message 明文输入消息
     * @param compression 算法
     * @return 压缩后的消息，compressed 标志已设置
     * @throws http_exception 算法不受支持、zlib 未编译或输入已带压缩标志
     */
    NEFORCE_NODISCARD static grpc_message compress_message(const grpc_message& message, grpc_compression compression);

    /**
     * @brief 按 gRPC 压缩算法解压消息负载
     * @param message 输入消息
     * @param encoding grpc-encoding 值
     * @return 解压后的消息，compressed 为 false
     * @throws http_exception 算法不受支持、zlib 未编译、数据损坏或压缩标志与编码矛盾
     */
    NEFORCE_NODISCARD static grpc_message decompress_message(const grpc_message& message, string_view encoding);
};


/**
 * @class grpc_client_stream
 * @brief gRPC 客户端流式调用
 *
 * 使用示例：
 * @code
 * grpc_client_stream call(client, "/test.Service/Collect");
 * call.start("127.0.0.1", ports(8443), "https", milliseconds(5000));
 * call.send(message1);
 * call.send(message2);
 * const grpc_message response = call.finish_and_receive();
 * @endcode
 */
class NEFORCE_API grpc_client_stream {
public:
    /**
     * @brief 构造客户端流式调用
     * @param client 所属 HTTP/2 客户端
     * @param method gRPC 方法路径，如 "/pkg.Service/Method"
     */
    grpc_client_stream(http2_client& client, string method);

    /**
     * @brief 析构函数
     *
     * 未完成的调用会取消底层流。
     */
    ~grpc_client_stream();

    grpc_client_stream(const grpc_client_stream&) = delete;
    grpc_client_stream& operator=(const grpc_client_stream&) = delete;
    grpc_client_stream(grpc_client_stream&&) noexcept = delete;
    grpc_client_stream& operator=(grpc_client_stream&&) noexcept = delete;

    /**
     * @brief 添加自定义请求头
     * @param name 头名称
     * @param value 头值
     */
    void set_header(const string& name, string value);

    /**
     * @brief 设置请求消息压缩算法
     * @param compression 压缩算法，默认 identity
     */
    void set_request_compression(grpc_compression compression);

    /**
     * @brief 获取请求消息压缩算法
     * @return 压缩算法
     */
    NEFORCE_NODISCARD grpc_compression request_compression() const noexcept;

    /**
     * @brief 启动调用并发送 gRPC 请求头
     * @param host 服务端主机
     * @param port 服务端端口
     * @param scheme 传输协议
     * @param timeout 单次操作超时，0 表示使用客户端默认接收超时
     * @throws grpc_exception 客户端忙、连接或 HTTP/2 协议错误时抛出
     * @note 明文连接必须是已升级的 h2c 连接，否则底层会拒绝流式请求
     */
    void start(const string& host, ports port, const string& scheme = "http", milliseconds timeout = milliseconds(0));

    /**
     * @brief 发送一条请求消息
     * @param message 消息，未压缩时按 request_compression 自动压缩
     * @throws grpc_exception 协议错误、流重置、GOAWAY 或超时时抛出
     */
    void send(const grpc_message& message);

    /**
     * @brief 结束请求发送
     * @throws grpc_exception 协议错误、流重置、GOAWAY 或超时时抛出
     */
    void finish();

    /**
     * @brief 等待并解析唯一一条响应消息
     * @param timeout 响应超时，0 表示使用 start() 指定的超时
     * @return 已解压的响应消息
     * @throws grpc_exception 非 OK grpc-status、缺少响应、协议错误或超时时抛出
     */
    NEFORCE_NODISCARD grpc_message receive(milliseconds timeout = milliseconds(0));

    /**
     * @brief 结束发送并等待响应
     * @param timeout 响应超时，0 表示使用 start() 指定的超时
     * @return 已解压的响应消息
     */
    NEFORCE_NODISCARD grpc_message finish_and_receive(milliseconds timeout = milliseconds(0));

    /**
     * @brief 获取 gRPC 状态
     * @return 最近一次响应的 grpc-status
     */
    NEFORCE_NODISCARD grpc_status status() const noexcept;

    /**
     * @brief 获取 gRPC 状态说明
     * @return grpc-message 解码后的文本
     */
    NEFORCE_NODISCARD const string& status_message() const noexcept;

    /**
     * @brief 获取解压后的响应消息
     * @return 响应消息
     */
    NEFORCE_NODISCARD const grpc_message& response_message() const noexcept;

    /**
     * @brief 获取原始 HTTP/2 响应
     * @return 响应对象
     */
    NEFORCE_NODISCARD const http2_client_response& response() const noexcept;

    /**
     * @brief 获取底层流 ID
     * @return 流 ID
     */
    NEFORCE_NODISCARD uint32_t stream_id() const noexcept;

private:
    void receive_impl(milliseconds timeout);

    http2_client* client_{nullptr};
    string method_;
    string host_;
    string scheme_;
    ports port_{ports::undef};
    milliseconds timeout_{0};
    grpc_compression request_compression_{grpc_compression::identity};
    flat_unordered_map<string, string> headers_;
    unique_ptr<http2_client_stream> stream_;
    http2_client_response response_;
    grpc_message response_message_;
    grpc_status status_{grpc_status::unknown};
    string status_message_;
    bool started_{false};
    bool received_{false};
};


/** @} */ // gRPC

/** @} */ // HTTP2

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_GRPC_HPP__
