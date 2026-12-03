#ifndef NEFORCE_NETWORK_HTTP_WEBSOCKET_HPP__
#define NEFORCE_NETWORK_HTTP_WEBSOCKET_HPP__

/**
 * @file websocket.hpp
 * @brief WebSocket协议实现
 *
 * 此文件提供了WebSocket协议的完整实现。
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/container/queue.hpp"
#include "NeForce/core/container/unordered_map.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/weak_ptr.hpp"
#include "NeForce/core/sync/condition_variable.hpp"
#include "NeForce/core/thread/thread.hpp"
#include "NeForce/network/http/http_server_message.hpp"
#include "NeForce/network/http/websocket_deflate.hpp"
#include "NeForce/network/ssl/ssl_socket.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct websocket_exception
 * @extends network_exception
 * @brief WebSocket 操作异常
 */
NEFORCE_ERROR_BUILD_NETWORK_CLASS(websocket_exception, "WebSocket Operation Failed.")

/** @} */ // Exceptions

NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @defgroup WebSocket WebSocket
 * @brief WebSocket升级协议实现
 *
 * 支持RFC 6455标准。包括WebSocket服务器、会话管理、帧解析、心跳检测等功能。
 *
 * 主要功能：
 * - WebSocket协议握手和升级
 * - 文本/二进制消息收发
 * - 分片消息处理
 * - 心跳检测
 * - 关闭握手
 * - 多路由支持
 * - 广播消息
 * - 线程安全的队列管理
 * @{
 */

/**
 * @enum websocket_status
 * @brief WebSocket关闭状态码
 *
 * 定义WebSocket协议标准关闭码。
 */
enum class websocket_status : uint16_t {
    normal_closure = 1000,             ///< 正常关闭
    going_away = 1001,                 ///< 端点离开
    protocol_error = 1002,             ///< 协议错误
    unsupported_data = 1003,           ///< 不支持的数据类型
    reserved = 1004,                   ///< 保留
    no_status_rcvd = 1005,             ///< 未收到状态码
    abnormal_closure = 1006,           ///< 异常关闭
    invalid_frame_payload_data = 1007, ///< 无效帧负载
    policy_violation = 1008,           ///< 策略违规
    message_too_big = 1009,            ///< 消息过大
    mandatory_ext = 1010,              ///< 缺少必要扩展
    internal_error = 1011,             ///< 内部错误
    service_restart = 1012,            ///< 服务重启
    try_again_later = 1013,            ///< 稍后重试
    bad_gateway = 1014,                ///< 错误的网关
    tls_handshake = 1015               ///< TLS握手失败
};

/**
 * @enum websocket_opcode
 * @brief WebSocket帧操作码
 *
 * 定义WebSocket帧的类型。
 */
enum class websocket_opcode : uint8_t {
    continuation = 0x0, ///< 延续帧
    text = 0x1,         ///< 文本帧
    binary = 0x2,       ///< 二进制帧
    close = 0x8,        ///< 关闭帧
    ping = 0x9,         ///< Ping帧
    pong = 0xA          ///< Pong帧
};

#pragma pack(push, 1)
/**
 * @struct websocket_frame_header
 * @brief WebSocket帧头部结构
 *
 * 定义WebSocket帧头部的位域布局。
 *
 * @note 基于 LSB→MSB 分配策略。
 */
struct websocket_frame_header {
    byte_t opcode : 4;      ///< 操作码 (bits 0-3)
    byte_t rsv3 : 1;        ///< 保留位3 (bit 4)
    byte_t rsv2 : 1;        ///< 保留位2 (bit 5)
    byte_t rsv1 : 1;        ///< 保留位1 (bit 6)
    byte_t fin : 1;         ///< 是否最后一帧 (bit 7)
    byte_t payload_len : 7; ///< 负载长度 (bits 0-6)
    byte_t masked : 1;      ///< 是否掩码 (bit 7)
};
#pragma pack(pop)


NEFORCE_BEGIN_INNER__

enum class ws_frame_error : uint8_t {
    none = 0,
    need_more_data = 1,
    protocol_error = 2,
    invalid_utf8 = 3,
    message_too_big = 4,
    invalid_payload = 5
};

struct NEFORCE_API ws_frame_header_info {
    bool fin = true;
    bool rsv1 = false;
    bool masked = false;
    websocket_opcode opcode = websocket_opcode::text;
    uint64_t payload_length = 0;
    size_t header_length = 0;
};

struct NEFORCE_API ws_close_info {
    ws_frame_error error = ws_frame_error::none;
    bool has_status = false;
    websocket_status status = websocket_status::no_status_rcvd;
    string reason;
};

NEFORCE_API bool is_valid_utf8(string_view data) noexcept;
NEFORCE_API bool is_valid_close_status(uint16_t code) noexcept;
NEFORCE_API bool is_sendable_close_status(uint16_t code) noexcept;

NEFORCE_API ws_frame_error parse_frame_header(const byte_t* data, size_t size, bool expect_masked,
                                              bool permessage_deflate, size_t max_message_size,
                                              ws_frame_header_info& header) noexcept;
NEFORCE_API ws_close_info parse_close_payload(string_view payload);
NEFORCE_API string encode_close_payload(websocket_status status, string_view reason);
NEFORCE_API void apply_mask(byte_t* data, size_t size, const byte_t key[4]) noexcept;
NEFORCE_API byte_vector encode_frame(websocket_opcode opcode, string_view payload, bool fin = true, bool rsv1 = false);

class NEFORCE_API message_assembler {
public:
    struct result {
        ws_frame_error error = ws_frame_error::none;
        bool complete = false;
        string data;
        websocket_opcode opcode = websocket_opcode::text;
    };

    explicit message_assembler(size_t max_message_size = 16u * 1024u * 1024u);

    void set_max_message_size(size_t max_message_size) noexcept;
    void set_decompressor(websocket_deflate* decompressor) noexcept;

    result push(const ws_frame_header_info& header, string payload);
    void reset() noexcept;

    NEFORCE_NODISCARD bool in_progress() const noexcept { return in_fragment_; }
    NEFORCE_NODISCARD size_t buffered_size() const noexcept { return fragment_buffer_.size(); }

private:
    size_t max_message_size_;
    websocket_deflate* decompressor_{nullptr};
    string fragment_buffer_;
    websocket_opcode fragment_opcode_{websocket_opcode::text};
    bool in_fragment_{false};
    bool compressed_{false};

    size_t accumulation_limit() const noexcept;
    result finalize(websocket_opcode opcode, bool compressed, string data);
};

NEFORCE_END_INNER__


class websocket_session;


/**
 * @class websocket_server
 * @brief WebSocket服务器类
 *
 * 管理WebSocket路由和会话，处理协议升级请求。
 *
 * 使用示例：
 * @code
 * websocket_server ws_server;
 * ws_server.route("/chat", [](websocket_server::session_ptr session) {
 *     session->set_message_handler([](const string& msg, websocket_opcode opcode) {
 *         println("Received: ", msg);
 *         session->send("Echo: " + msg);
 *     });
 * });
 *
 * // 在HTTP服务器中处理升级请求
 * if (request.method == http_method::GET() && request.header("Upgrade") == "websocket") {
 *     if (ws_server.can_upgrade(request.path) && ws_server.handle_upgrade(request, move(socket))) {
 *         return; // 连接已升级为WebSocket
 *     }
 * }
 * @endcode
 */
class NEFORCE_API websocket_server {
public:
    using session_ptr = shared_ptr<websocket_session>;                    ///< 会话智能指针类型
    using session_handler = function<void(session_ptr)>;                  ///< 会话处理器类型
    using subprotocol_selector = function<string(const vector<string>&)>; ///< 子协议选择回调

private:
    unordered_map<string, session_handler> route_handlers_; ///< 路由处理器映射
    vector<session_ptr> sessions_;                          ///< 所有活动会话
    mutable mutex sessions_mutex_;                          ///< 会话列表互斥锁
    vector<weak_ptr<websocket_session>> retired_;           ///< 待延迟移除的已停止会话
    reactor* ctx_{nullptr};                                 ///< 异步 I/O 执行上下文
    subprotocol_selector subprotocol_selector_;             ///< 子协议选择回调

    void retire_session(const session_ptr& session);

    friend class websocket_session;

public:
    websocket_server();
    ~websocket_server();

    websocket_server(const websocket_server&) = delete;
    websocket_server& operator=(const websocket_server&) = delete;

    websocket_server(websocket_server&&) noexcept = delete;
    websocket_server& operator=(websocket_server&&) noexcept = delete;

    /**
     * @brief 设置异步 I/O 执行上下文
     * @param ctx reactor 引用
     */
    void set_reactor(reactor& ctx) noexcept;

    /**
     * @brief 注册WebSocket路由
     * @param path 路由路径
     * @param handler 会话处理器
     */
    void route(const string& path, session_handler handler);

    /**
     * @brief 查询给定路径是否存在 WebSocket 路由
     * @param path 请求路径
     * @return 存在路由返回 true
     */
    NEFORCE_NODISCARD bool can_upgrade(const string& path) const;

    /**
     * @brief 设置子协议选择回调
     * @param selector 回调；入参为客户端 Sec-WebSocket-Protocol 列表，返回选中子协议
     */
    void set_subprotocol_selector(subprotocol_selector selector);

    /**
     * @brief 协商子协议
     * @param request HTTP 升级请求
     * @return 选中的子协议；未配置回调或未选中时返回空字符串
     */
    NEFORCE_NODISCARD string select_subprotocol(const http_request& request);

    /**
     * @brief 处理WebSocket升级请求
     * @param request HTTP升级请求
     * @param sock 已建立的TCP/SSL socket
     * @return 成功创建会话返回true，未找到对应路由返回false
     */
    bool handle_upgrade(const http_request& request, unique_ptr<tcp_socket> sock);

    /**
     * @brief 移除会话
     * @param session 要移除的会话
     */
    void remove_session(const session_ptr& session);

    /**
     * @brief 清理已停止的会话
     * @warning 不要在某个会话自己的 I/O 回调中调用
     */
    void sweep_sessions();

    void stop();

    /**
     * @brief 向所有会话广播消息
     * @param data 消息数据
     * @param opcode 操作码
     */
    void broadcast(const string& data, websocket_opcode opcode = websocket_opcode::text);

    /**
     * @brief 获取活动会话数量
     * @return 会话数量
     */
    size_t session_count() const noexcept;

    // TODO: STOMP sub-protocol support — STOMP 1.2 over WebSocket with destination-based routing, subscription management, ACK modes
    // TODO: SockJS fallback — HTTP long-polling / XHR streaming fallback for browsers without WebSocket support
};

/**
 * @class websocket_session
 * @brief WebSocket会话类
 *
 * 表示单个WebSocket连接，负责帧的解析、发送、心跳和生命周期管理。
 *
 * 使用示例：
 * @code
 * auto session = make_shared<websocket_session>(move(sock));
 * session->set_message_handler([](const string& msg, websocket_opcode opcode) {
 *     if (opcode == websocket_opcode::text) {
 *         println("Text: ", msg);
 *     } else {
 *         // 处理二进制消息
 *     }
 * });
 * session->set_close_handler([](websocket_status status, const string& reason) {
 *     println("Closed: ", static_cast<int>(status), " - ", reason);
 * });
 * session->start();
 * @endcode
 */
class NEFORCE_API websocket_session : public enable_shared_from_this<websocket_session> {
public:
    using message_handler = function<void(const string&, websocket_opcode)>; ///< 消息处理器类型
    using close_handler = function<void(websocket_status, const string&)>;   ///< 关闭处理器类型
    using error_handler = function<void(const exception&)>;                  ///< 错误处理器类型

private:
    unique_ptr<tcp_socket> socket_; ///< 底层socket
    websocket_server* server_;      ///< 所属服务器

    atomic<bool> running_{false};             ///< 运行标志
    atomic_flag closed_once_;                 ///< 防止重复关闭
    atomic<bool> closing_{false};             ///< 已发送 Close，等待对端 Close
    atomic<bool> peer_close_received_{false}; ///< 已收到对端 Close
    atomic<bool> aborting_{false};            ///< 协议失败，忽略后续入站数据
    atomic<bool> close_when_drained_{false};  ///< 发送队列排空后立即关闭
    atomic<int64_t> close_deadline_ms_{0};    ///< 关闭握手超时时间

    thread read_thread_;      ///< 读线程
    thread write_thread_;     ///< 写线程
    thread heartbeat_thread_; ///< 心跳线程

    reactor* ctx_{nullptr};            ///< 异步 I/O 执行上下文
    bool event_driven_ = false;        ///< 是否使用 reactor 事件驱动模式
    size_t heartbeat_timer_id_ = 0;    ///< 心跳定时器ID
    byte_vector read_buffer_;          ///< 非阻塞读取缓冲区
    bool write_interest_ = false;      ///< 是否已注册 EPOLLOUT
    atomic<bool> flush_posted_{false}; ///< 是否已投递 flush 任务

    mutex write_mutex_;                                                ///< 写队列互斥锁
    mutex event_mutex_;                                                ///< 事件驱动回调串行化锁
    mutex send_mutex_;                                                 ///< 非阻塞发送串行化锁
    mutex close_mutex_;                                                ///< 关闭码/原因互斥锁
    websocket_status close_status_ = websocket_status::normal_closure; ///< 关闭状态码
    string close_reason_;                                              ///< 关闭原因
    condition_variable write_cv_;                                      ///< 写条件变量
    queue<byte_vector> write_queue_;                                   ///< 普通消息队列
    queue<byte_vector> ctrl_queue_;                                    ///< 控制帧队列
    byte_vector pending_close_frame_;                                  ///< 待发送的 Close 帧
    size_t pending_bytes_ = 0;                                         ///< 数据队列待发送字节数
    size_t max_pending_bytes_ = 8u * 1024u * 1024u;                    ///< 数据队列字节上限
    size_t max_message_size_ = 16u * 1024u * 1024u;                    ///< 单条消息大小上限

    byte_vector current_frame_;    ///< 事件模式下正在发送的帧
    size_t current_offset_ = 0;    ///< 当前帧已发送偏移
    bool current_is_ctrl_ = false; ///< 当前帧是否为控制帧

    inner::message_assembler assembler_; ///< 分片消息重组器

    atomic<bool> ping_pending_{false}; ///< 是否有待响应的Ping
    atomic<int64_t> last_pong_ms_{0};  ///< 最后收到Pong的时间
    atomic<int64_t> ping_sent_ms_{0};  ///< 最近一次 Ping 发送时间

    websocket_deflate::config deflate_config_;           ///< 协商后的deflate配置
    unique_ptr<websocket_deflate> deflate_compressor_;   ///< 发送方向压缩器
    unique_ptr<websocket_deflate> deflate_decompressor_; ///< 接收方向解压器

    message_handler on_message_; ///< 消息回调
    close_handler on_close_;     ///< 关闭回调
    error_handler on_error_;     ///< 错误回调
    string subprotocol_;         ///< 协商后的子协议

    bool queue_frame(byte_vector frame, bool is_control = false);
    void queue_close_frame(byte_vector frame);
    void write_loop();

    void read_loop();
    bool process_read_buffer();

    bool dispatch(const inner::ws_frame_header_info& header, string payload);
    void deliver_message(const string& data, websocket_opcode opcode);

    bool begin_close(websocket_status status, const string& reason);
    void send_raw_close(string payload);
    void handle_close_frame(string payload);
    void fail_connection(websocket_status status, const string& reason);

    void heartbeat_loop();
    void on_tick();
    void do_stop(websocket_status status, const string& reason, bool notify_server = true);

    void start_event_driven();

    void on_readable(native_socket_type fd, epoll_event events, error_code ec);
    void on_writable(native_socket_type fd, epoll_event events, error_code ec);
    void on_heartbeat_timer();

    void schedule_flush();
    void flush_event_writes();
    bool acquire_next_frame();
    void finish_current_frame();
    void update_write_interest(bool want_write);
    bool writes_drained();
    bool is_io_thread() const;

    friend class websocket_server;

public:
    /**
     * @brief 构造函数
     * @param sock TCP/SSL socket
     * @param server 所属服务器
     */
    explicit websocket_session(unique_ptr<tcp_socket> sock, websocket_server* server = nullptr);

    ~websocket_session();

    websocket_session(const websocket_session&) = delete;
    websocket_session& operator=(const websocket_session&) = delete;

    /**
     * @brief 启动会话
     */
    void start();

    /**
     * @brief 关闭连接
     * @param status 关闭状态码
     * @param reason 关闭原因
     */
    void close(websocket_status status = websocket_status::normal_closure, const string& reason = "");

    /**
     * @brief 停止会话
     */
    void stop();

    /**
     * @brief 发送文本/二进制消息
     * @param data 消息数据
     * @param opcode 操作码
     * @return 发送成功返回true
     */
    bool send(const string& data, websocket_opcode opcode = websocket_opcode::text);

    /**
     * @brief 发送二进制消息
     * @param data 消息数据
     * @return 发送成功返回true
     */
    bool send_binary(const string& data);

    /**
     * @brief 检查连接是否开启
     * @return 开启返回true
     */
    bool is_open() const noexcept;

    /**
     * @brief 是否正在执行关闭握手
     * @return 已发送 Close 返回 true
     */
    NEFORCE_NODISCARD bool is_closing() const noexcept;

    /**
     * @brief 设置消息处理器
     * @param handler 处理函数
     */
    void set_message_handler(message_handler handler);

    /**
     * @brief 设置关闭处理器
     * @param handler 处理函数
     */
    void set_close_handler(close_handler handler);

    /**
     * @brief 设置错误处理器
     * @param handler 处理函数
     */
    void set_error_handler(error_handler handler);

    /**
     * @brief 设置单条消息大小上限
     * @param bytes 上限字节数，默认 16MB
     * @note 必须在 `start()` 之前调用
     */
    void set_max_message_size(size_t bytes);

    /**
     * @brief 获取单条消息大小上限
     * @return 上限字节数
     */
    NEFORCE_NODISCARD size_t max_message_size() const noexcept;

    /**
     * @brief 设置发送队列字节上限
     * @param bytes 上限字节数，默认 8MB
     * @note 必须在 `start()` 之前调用
     */
    void set_max_pending_bytes(size_t bytes) noexcept;

    /**
     * @brief 获取发送队列字节上限
     * @return 上限字节数
     */
    NEFORCE_NODISCARD size_t max_pending_bytes() const noexcept;

    /**
     * @brief 设置permessage-deflate配置
     * @param cfg 协商后的压缩配置
     *
     * 必须在 start() 之前调用。若 cfg.active 为 true，
     * 则创建压缩/解压器用于消息的permessage-deflate处理。
     */
    void set_deflate_config(const websocket_deflate::config& cfg);

    /**
     * @brief 获取permessage-deflate协商配置
     * @return 配置的常量引用
     */
    const websocket_deflate::config& deflate_config() const noexcept;

    /**
     * @brief 检查是否已启用deflate压缩
     * @return 启用返回true
     */
    bool has_deflate_config() const noexcept;

    /**
     * @brief 设置协商后的子协议
     * @param protocol 子协议名称
     */
    void set_subprotocol(string protocol);

    /**
     * @brief 获取协商后的子协议
     * @return 子协议名称，未协商返回空字符串
     */
    NEFORCE_NODISCARD const string& subprotocol() const noexcept;

    /**
     * @brief 设置 reactor
     * @param ctx reactor 引用
     * @note 必须在 start() 之前调用
     */
    void set_reactor(reactor& ctx) noexcept;

    /**
     * @brief 获取底层socket引用
     * @return socket引用
     */
    tcp_socket& socket() noexcept;

    /**
     * @brief 获取底层socket常量引用
     * @return socket常量引用
     */
    const tcp_socket& socket() const noexcept;

    /**
     * @brief 获取SSL socket指针
     * @return SSL socket指针，若非SSL连接返回nullptr
     */
    ssl_socket* ssl_socket_ptr() noexcept;

    /**
     * @brief 获取SSL socket常量指针
     * @return SSL socket常量指针，若非SSL连接返回nullptr
     */
    const ssl_socket* ssl_socket_ptr() const noexcept;
};

/** @} */ // WebSocket

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_WEBSOCKET_HPP__
