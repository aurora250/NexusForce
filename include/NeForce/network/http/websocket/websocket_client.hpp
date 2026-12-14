#ifndef NEFORCE_NETWORK_HTTP_WEBSOCKET_CLIENT_HPP__
#define NEFORCE_NETWORK_HTTP_WEBSOCKET_CLIENT_HPP__

/**
 * @file websocket_client.hpp
 * @brief WebSocket 客户端
 *
 * 主要功能：
 * - ws:// 与 wss:// 连接、HTTP 升级握手
 * - Sec-WebSocket-Accept 与 101 状态校验
 * - 子协议与 permessage-deflate 协商
 * - 客户端掩码发送、服务端非掩码接收
 * - 文本/二进制消息、分片、ping/pong、关闭握手
 * - 收发超时与断开检测
 */

#include "NeForce/network/http/websocket/websocket.hpp"
#include "NeForce/network/tcp/tcp_client.hpp"
#include "NeForce/network/util/url.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup WebSocket
 * @{
 */

/**
 * @enum websocket_receive_status
 * @brief WebSocket 客户端接收结果状态
 */
enum class websocket_receive_status : uint8_t {
    message = 0,         ///< 收到完整的文本或二进制消息
    closed = 1,          ///< 收到关闭帧，或对端直接关闭了 TCP 连接
    timeout = 2,         ///< 在超时时间内没有收到完整消息，连接仍然可用
    protocol_error = 3,  ///< 协议错误，连接已被中止
    message_too_big = 4, ///< 消息超过大小上限，连接已被中止
    invalid_utf8 = 5,    ///< 文本消息不是合法 UTF-8，连接已被中止
    transport_error = 6  ///< 传输层失败，连接已被中止
};

/**
 * @struct websocket_client_message
 * @brief WebSocket 客户端接收结果
 *
 * - `status` 为 `message` 时 `opcode` 与 `data` 有效
 * - `status` 为 `closed` 时 `close_status`、`close_reason` 有效
 */
struct NEFORCE_API websocket_client_message {
    websocket_receive_status status = websocket_receive_status::message; ///< 接收结果状态
    websocket_opcode opcode = websocket_opcode::text;                    ///< 消息操作码
    string data;                                                         ///< 完整消息数据
    bool has_close_status = false;                                       ///< 关闭帧是否携带状态码
    websocket_status close_status = websocket_status::no_status_rcvd;    ///< 关闭状态码
    string close_reason;                                                 ///< 关闭原因
    string error;                                                        ///< 错误描述
};

/**
 * @brief 计算 Sec-WebSocket-Accept 值
 * @param sec_websocket_key 客户端 `Sec-WebSocket-Key` 头的值
 * @return Base64(SHA-1(key + GUID))，即服务端应当返回的 `Sec-WebSocket-Accept`
 */
NEFORCE_API string compute_websocket_accept(string_view sec_websocket_key);

/**
 * @class websocket_client
 * @brief 同步阻塞 WebSocket 客户端
 *
 * 使用示例：
 * @code
 * reactor ctx;
 * websocket_client client(ctx);
 * client.connect("wss://example.com/chat");
 *
 * client.send_text("hello");
 * auto message = client.receive(milliseconds(5000));
 * if (message.status == websocket_receive_status::message) {
 *     println(message.data);
 * }
 * client.close();
 * @endcode
 *
 * @note 非异步、非线程安全
 */
class NEFORCE_API websocket_client {
public:
    /**
     * @struct options
     * @brief WebSocket 客户端连接选项
     */
    struct options {
        milliseconds connect_timeout{5000};                   ///< 连接建立与握手超时
        milliseconds send_timeout{5000};                      ///< 单次发送超时
        milliseconds receive_timeout{5000};                   ///< 默认接收超时
        milliseconds close_timeout{2000};                     ///< 关闭握手等待超时
        byte_size max_message_size{16_MB};                    ///< 单条消息大小上限
        bool verify_ssl{true};                                ///< wss 是否校验服务端证书
        bool enable_permessage_deflate{true};                 ///< 是否协商 permessage-deflate
        string origin;                                        ///< 可选的 Origin 头
        string user_agent{"NexusForce WebSocket Client/1.0"}; ///< 可选的 User-Agent 头
        vector<string> subprotocols;                          ///< 按优先级排列的子协议列表
        flat_unordered_map<string, string> headers;           ///< 附加请求头，保留头会被忽略
    };

private:
    enum class read_result : uint8_t {
        data,
        timeout,
        closed,
        error
    };

    ssl_client client_;
    options options_;
    unique_ptr<inner::message_assembler> assembler_;
    byte_vector read_buffer_;
    websocket_deflate::config deflate_config_;
    unique_ptr<websocket_deflate> compressor_;
    unique_ptr<websocket_deflate> decompressor_;
    string sec_websocket_key_;
    string subprotocol_;
    string extensions_;
    string error_;
    bool connected_{false};
    bool closing_{false};
    bool closed_{false};
    bool outgoing_fragmented_{false};
    bool outgoing_compressed_{false};

    NEFORCE_NODISCARD bool transport_open() const noexcept;
    string build_handshake_request(const url& target, string_view key) const;
    void apply_handshake_response(string_view head, const string& expected_accept);
    void configure_tls(const url& target);
    bool write_frame(websocket_opcode opcode, string_view payload, bool fin, bool rsv1);
    read_result read_more(milliseconds timeout);
    bool process_read_buffer(websocket_client_message& message);
    void handle_close_frame(string_view payload, websocket_client_message& message);
    void protocol_failure(websocket_client_message& message, inner::ws_frame_error error);
    void shutdown_transport() noexcept;

public:
    /**
     * @brief 构造函数
     * @param ctx 异步 I/O 执行上下文
     */
    explicit websocket_client(reactor& ctx);

    ~websocket_client();

    websocket_client(const websocket_client&) = delete;
    websocket_client& operator=(const websocket_client&) = delete;
    websocket_client(websocket_client&&) noexcept = delete;
    websocket_client& operator=(websocket_client&&) noexcept = delete;

    /**
     * @brief 设置 wss 使用的 SSL 上下文
     * @param ctx SSL 上下文
     * @throws value_exception 当前已连接时抛出
     */
    void set_ssl_context(ssl_context ctx);

    /**
     * @brief 连接到 WebSocket 服务端
     * @param ws_url `ws://` 或 `wss://` URL
     * @throws network_exception URL 非法、连接失败或握手超时时抛出
     * @throws websocket_exception 握手响应校验失败时抛出
     * @throws value_exception 当前已连接或参数非法时抛出
     */
    void connect(const string& ws_url);

    /**
     * @brief 使用指定选项连接到 WebSocket 服务端
     * @param ws_url `ws://` 或 `wss://` URL
     * @param opts 连接选项
     * @throws network_exception URL 非法、连接失败或握手超时时抛出
     * @throws websocket_exception 握手响应校验失败时抛出
     * @throws value_exception 当前已连接或参数非法时抛出
     */
    void connect(const string& ws_url, const options& opts);

    /**
     * @brief 检查连接是否可以继续发送数据
     * @return 已完成握手且未进入关闭流程时返回 true
     */
    NEFORCE_NODISCARD bool is_open() const noexcept;

    /**
     * @brief 检查是否已发送关闭帧并等待对端关闭
     * @return 已进入关闭流程返回 true
     */
    NEFORCE_NODISCARD bool is_closing() const noexcept;

    /**
     * @brief 发送文本消息
     * @param text UTF-8 文本
     * @param fin 是否为消息的最后一帧，传 false 后必须用 `send_continuation` 继续
     * @return 发送成功返回 true，连接不可用或写入失败返回 false 并关闭连接
     * @throws value_exception 单帧文本不是合法 UTF-8，或分片状态非法时抛出
     */
    bool send_text(string_view text, bool fin = true);

    /**
     * @brief 发送二进制消息
     * @param data 二进制数据
     * @param fin 是否为消息的最后一帧，传 false 后必须用 `send_continuation` 继续
     * @return 发送成功返回 true，连接不可用或写入失败返回 false 并关闭连接
     * @throws value_exception 分片状态非法时抛出
     */
    bool send_binary(string_view data, bool fin = true);

    /**
     * @brief 发送分片消息的后续片段
     * @param data 片段数据
     * @param fin 是否为消息的最后一帧
     * @return 发送成功返回 true，连接不可用或写入失败返回 false 并关闭连接
     * @throws value_exception 当前没有进行中的分片消息时抛出
     */
    bool send_continuation(string_view data, bool fin = true);

    /**
     * @brief 发送 Ping 帧
     * @param payload 最多 125 字节的负载
     * @return 发送成功返回 true，连接不可用或写入失败返回 false 并关闭连接
     * @throws value_exception 负载超过 125 字节时抛出
     */
    bool ping(string_view payload = {});

    /**
     * @brief 发送 Pong 帧
     * @param payload 最多 125 字节的负载
     * @return 发送成功返回 true；连接不可用或写入失败返回 false 并关闭连接
     * @throws value_exception 负载超过 125 字节时抛出
     */
    bool send_pong(string_view payload = {});

    /**
     * @brief 执行关闭握手
     * @param status 关闭状态码，必须是可发送的标准或私有状态码
     * @param reason UTF-8 关闭原因，最多 123 字节
     * @throws value_exception 状态码不可发送、原因过长或不是合法 UTF-8 时抛出
     */
    void close(websocket_status status = websocket_status::normal_closure, string_view reason = {});

    /**
     * @brief 使用默认接收超时接收下一条完整消息
     * @return 接收结果
     * @throws value_exception 默认接收超时为零时抛出
     */
    websocket_client_message receive();

    /**
     * @brief 接收下一条完整消息
     * @param timeout 本次调用的总超时时间，必须为正数
     * @return 接收结果
     * @throws value_exception 超时为零或负数时抛出
     */
    websocket_client_message receive(milliseconds timeout);

    /**
     * @brief 获取协商后的子协议
     * @return 子协议名称，未协商返回空字符串
     */
    NEFORCE_NODISCARD const string& subprotocol() const noexcept;

    /**
     * @brief 检查是否已启用 permessage-deflate
     * @return 已协商并启用压缩返回 true
     */
    NEFORCE_NODISCARD bool deflate_active() const noexcept;

    /**
     * @brief 获取协商后的 permessage-deflate 配置
     * @return 压缩配置的常量引用
     */
    NEFORCE_NODISCARD const websocket_deflate::config& deflate_config() const noexcept;

    /**
     * @brief 获取协商后的 `Sec-WebSocket-Extensions` 响应值
     * @return 扩展响应头，未协商返回空字符串
     */
    NEFORCE_NODISCARD const string& extensions() const noexcept;
};

/** @} */ // WebSocket

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_WEBSOCKET_CLIENT_HPP__
