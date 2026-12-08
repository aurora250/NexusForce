#ifndef NEFORCE_NETWORK_HTTP_HTTP2_CLIENT_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP2_CLIENT_HPP__

/**
 * @file http2_client.hpp
 * @brief HTTP/2 客户端
 *
 * 本文件实现 HTTP/2 客户端：
 * - TLS 连接通过 ALPN 协商 "h2"
 * - 明文连接通过 HTTP/1.1 `Upgrade: h2c` + `HTTP2-Settings` 升级
 * - GET/POST 等任意方法、END_STREAM、HEADERS/DATA/CONTINUATION
 * - 响应 trailers
 * - PING 自动 ACK
 * - WINDOW_UPDATE 流控
 * - GOAWAY 与 RST_STREAM 错误上报。
 */

#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/network/http/http2/http2_protocol.hpp"
#include "NeForce/network/http/http_client_message.hpp"
#include "NeForce/network/tcp/tcp_client.hpp"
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

/**
 * @struct http2_client_response
 * @brief HTTP/2 客户端响应
 */
struct NEFORCE_API http2_client_response {
    uint16_t status = 0;                                 ///< HTTP 状态码
    string status_message;                               ///< 状态码信息
    flat_unordered_map<string, vector<string>> headers;  ///< 响应头
    string body;                                         ///< 响应正文
    flat_unordered_map<string, vector<string>> trailers; ///< 响应 trailers
    uint32_t stream_id = 0;                              ///< 流 ID

    /**
     * @brief 获取第一个响应头值
     * @param key 头名称，大小写不敏感
     * @return 头值，不存在返回空字符串
     */
    NEFORCE_NODISCARD string_view header(const string& key) const;

    /**
     * @brief 获取所有同名响应头值
     * @param key 头名称，大小写不敏感
     * @return 头值列表，不存在返回空列表
     */
    NEFORCE_NODISCARD const vector<string>& headers_all(const string& key) const;

    /**
     * @brief 检查响应头是否存在
     * @param key 头名称，大小写不敏感
     * @return 存在返回 true
     */
    NEFORCE_NODISCARD bool has_header(const string& key) const;

    /**
     * @brief 获取第一个 trailer 值
     * @param key 字段名称，大小写不敏感
     * @return 字段值，不存在返回空字符串
     */
    NEFORCE_NODISCARD string_view trailer(const string& key) const;

    /**
     * @brief 获取所有同名 trailer 值
     * @param key 字段名称，大小写不敏感
     * @return 字段值列表，不存在返回空列表
     */
    NEFORCE_NODISCARD const vector<string>& trailers_all(const string& key) const;

    /**
     * @brief 检查 trailer 是否存在
     * @param key 字段名称，大小写不敏感
     * @return 存在返回 true
     */
    NEFORCE_NODISCARD bool has_trailer(const string& key) const;

    /**
     * @brief 获取 Content-Type
     * @return Content-Type 值
     */
    NEFORCE_NODISCARD string_view content_type() const;

    /**
     * @brief 检查是否为成功响应（2xx）
     * @return 成功返回 true
     */
    NEFORCE_NODISCARD bool is_success() const noexcept { return status >= 200 && status < 300; }

    /**
     * @brief 检查是否为重定向响应（3xx）
     * @return 重定向返回 true
     */
    NEFORCE_NODISCARD bool is_redirect() const noexcept { return status >= 300 && status < 400; }

    /**
     * @brief 检查是否为客户端错误响应（4xx）
     * @return 客户端错误返回 true
     */
    NEFORCE_NODISCARD bool is_client_error() const noexcept { return status >= 400 && status < 500; }

    /**
     * @brief 检查是否为服务器错误响应（5xx）
     * @return 服务器错误返回 true
     */
    NEFORCE_NODISCARD bool is_server_error() const noexcept { return status >= 500 && status < 600; }
};


/**
 * @class http2_client
 * @brief HTTP/2 客户端
 *
 * 在单条连接上串行发起 HTTP/2 请求。
 * 明文连接使用 HTTP/1.1 Upgrade 建立 h2c，TLS 连接要求服务端通过 ALPN 选中 "h2"。
 *
 * 使用示例：
 * @code
 * reactor ioc;
 * http2_client client(ioc);
 * auto response = client.get("https://example.com/api/users");
 * if (response.is_success()) {
 *     println(response.body);
 * }
 *
 * http_client_request request;
 * request.method = http_method::POST();
 * request.scheme = "https";
 * request.host = "example.com";
 * request.port = ports::https;
 * request.path = "/api/items";
 * request.body = R"({"name":"item"})";
 * request.set_header("Content-Type", "application/json");
 * auto created = client.request(request, milliseconds(3000));
 * @endcode
 *
 * @warning 构造时提供的 ssl_context 会被设置为仅协商 ALPN "h2"，请勿复用给其他协议
 */
class NEFORCE_API http2_client {
public:
    /**
     * @struct config
     * @brief HTTP/2 客户端配置
     */
    struct config {
        milliseconds connect_timeout{5000};                               ///< 连接超时
        milliseconds send_timeout{5000};                                  ///< 发送超时
        milliseconds receive_timeout{5000};                               ///< 接收超时，同时作为单请求的默认总超时
        bool verify_ssl{true};                                            ///< 是否校验证书
        bool enable_push{false};                                          ///< 是否允许服务端推送
        bool h2c_upgrade{true};                                           ///< 明文连接是否允许 HTTP/1.1 Upgrade: h2c
        byte_size header_table_size{http2_default_header_table_size};     ///< SETTINGS_HEADER_TABLE_SIZE
        uint32_t max_concurrent_streams{100};                             ///< SETTINGS_MAX_CONCURRENT_STREAMS
        byte_size initial_window_size{http2_default_initial_window_size}; ///< SETTINGS_INITIAL_WINDOW_SIZE
        byte_size max_frame_size{http2_max_frame_size};                   ///< SETTINGS_MAX_FRAME_SIZE
        byte_size max_header_list_size{0xFFFFFFFF_B};                     ///< SETTINGS_MAX_HEADER_LIST_SIZE
        byte_size max_response_size{10_MB};                               ///< 响应正文大小上限
        string user_agent{"NexusForce HTTP/2 Client/1.0"};                ///< 默认 User-Agent
    };

private:
    struct exchange_state {
        uint32_t stream_id = 0;
        bool headers_received = false;
        bool trailers_received = false;
        bool end_stream = false;
        bool reset = false;
        http2_error reset_error = http2_error::no_error;
        byte_vector header_block;
        http2_client_response response;
    };

    ssl_client client_;
    reactor* ctx_{nullptr};
    config config_;
    optional<ssl_context> ssl_context_;

    http2_framer framer_;
    hpack_encoder encoder_{http2_default_header_table_size};
    hpack_decoder decoder_{http2_default_header_table_size};
    http2_settings local_settings_;
    http2_settings remote_settings_;
    http2_flow_control send_flow_control_{http2_default_initial_window_size};
    http2_flow_control receive_flow_control_{http2_default_initial_window_size};

    exchange_state exchange_;
    byte_vector pending_input_;
    byte_vector outbound_;
    uint32_t next_stream_id_{1};
    uint32_t last_used_stream_id_{0};
    uint32_t header_block_stream_{0};
    bool header_block_end_stream_{false};
    bool connected_{false};
    bool tls_{false};
    bool preface_sent_{false};
    bool h2c_upgrade_pending_{false};
    bool awaiting_peer_settings_{true};
    bool peer_settings_acked_{false};
    bool goaway_received_{false};
    bool connection_failed_{false};
    uint32_t goaway_last_stream_id_{0};
    http2_error goaway_error_{http2_error::no_error};
    string connected_host_;
    ports connected_port_{ports::undef};
    mutable recursive_mutex mutex_;

    void apply_config();
    void reset_session_state();
    NEFORCE_NODISCARD bool connection_matches(const string& host, ports port, bool use_tls) const noexcept;

    void open_transport(const string& host, ports port, bool use_tls);
    void open_tls(const string& host);
    void send_connection_preface();
    void send_bytes(const byte_vector& bytes);
    void write_frame(const byte_vector& frame);
    void flush_output();
    void feed(const byte_t* data, size_t len);
    bool pump_once(steady_clock::time_point deadline);
    bool wait_readable_once(int timeout_ms) const;
    string receive_http1_head(steady_clock::time_point deadline);

    void handle_frame(http2_frame_type type, http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_data_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload, byte_size len);
    void handle_headers_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_continuation_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_settings_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_ping_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_goaway_frame(uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_rst_stream_frame(uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_window_update_frame(uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_push_promise_frame(uint32_t stream_id, const byte_t* payload, size_t len);

    void finish_header_block(uint32_t stream_id, bool end_stream);
    void apply_response_headers(const vector<hpack_header_field>& fields);
    void apply_response_trailers(const vector<hpack_header_field>& fields);

    void send_headers_block(uint32_t stream_id, const byte_vector& header_block, bool end_stream);
    void send_request(const http_client_request& req, const string& scheme, uint32_t stream_id);
    void send_request_body(uint32_t stream_id, const string& body, steady_clock::time_point deadline);
    void send_h2c_upgrade_request(const http_client_request& req, const string& scheme,
                                  steady_clock::time_point deadline);

    NEFORCE_NODISCARD vector<http2_settings_entry> local_settings_entries() const;
    NEFORCE_NODISCARD byte_size remote_frame_size() const noexcept;
    void collect_regular_headers(const http_client_request& req, vector<hpack_header_field>& out) const;
    NEFORCE_NODISCARD string build_authority(const http_client_request& req, const string& scheme) const;
    NEFORCE_NODISCARD string request_target(const http_client_request& req) const;

    void wait_for_peer_settings(steady_clock::time_point deadline);
    void wait_for_exchange(uint32_t stream_id, steady_clock::time_point deadline);
    NEFORCE_NODISCARD http2_client_response framed_exchange(const http_client_request& req, const string& scheme,
                                                            steady_clock::time_point deadline);
    NEFORCE_NODISCARD http2_client_response upgraded_exchange(const http_client_request& req, const string& scheme,
                                                              steady_clock::time_point deadline);

    NEFORCE_NORETURN void connection_error(http2_error code, string_view debug_data);
    NEFORCE_NORETURN void throw_goaway() const;
    NEFORCE_NORETURN void throw_timeout() const;
    NEFORCE_NORETURN void throw_stream_reset() const;

public:
    /**
     * @brief 构造 HTTP/2 客户端
     * @param ioc 异步 I/O 执行上下文
     */
    explicit http2_client(reactor& ioc);

    /**
     * @brief 构造 HTTP/2 客户端
     * @param ioc 异步 I/O 执行上下文
     * @param cfg 客户端配置
     */
    http2_client(reactor& ioc, config cfg);

    /**
     * @brief 构造 HTTP/2 客户端
     * @param ioc 异步 I/O 执行上下文
     * @param ctx TLS 上下文
     */
    http2_client(reactor& ioc, ssl_context ctx);

    /**
     * @brief 构造 HTTP/2 客户端
     * @param ioc 异步 I/O 执行上下文
     * @param ctx TLS 上下文
     * @param cfg 客户端配置
     */
    http2_client(reactor& ioc, ssl_context ctx, config cfg);

    ~http2_client();

    http2_client(const http2_client&) = delete;
    http2_client& operator=(const http2_client&) = delete;
    http2_client(http2_client&&) noexcept = delete;
    http2_client& operator=(http2_client&&) noexcept = delete;

    /**
     * @brief 设置客户端配置
     * @param cfg 新配置
     */
    void set_config(config cfg);

    /**
     * @brief 获取客户端配置
     * @return 配置常量引用
     */
    NEFORCE_NODISCARD const config& get_config() const noexcept;

    /**
     * @brief 设置 TLS 上下文
     * @param ctx TLS 上下文
     * @note 上下文会被设置为仅协商 ALPN "h2"
     */
    void set_ssl_context(ssl_context ctx);

    /**
     * @brief 建立/复用到目标端的传输连接
     * @param host 主机名或 IP 地址
     * @param port 端口
     * @param use_tls 是否使用 TLS
     * @return 连接就绪返回 true
     * @throws http_exception TLS 未协商出 "h2" 时抛出
     * @throws exception 传输层失败时抛出
     */
    bool connect(const string& host, ports port, bool use_tls = false);

    /**
     * @brief 关闭连接
     */
    void close();

    /**
     * @brief 检查连接是否就绪
     * @return 连接可用返回 true
     */
    NEFORCE_NODISCARD bool is_connected() const noexcept;

    /**
     * @brief 获取当前连接协商出的 ALPN 协议
     * @return 协议名，明文连接或失败返回空
     */
    NEFORCE_NODISCARD string negotiated_alpn() const;

    /**
     * @brief 获取对端 SETTINGS
     * @return 对端 SETTINGS 常量引用
     */
    NEFORCE_NODISCARD const http2_settings& remote_settings() const noexcept;

    /**
     * @brief 获取最近一次请求使用的流 ID
     * @return 流 ID，尚未发送请求返回 0
     */
    NEFORCE_NODISCARD uint32_t last_stream_id() const noexcept;

    /**
     * @brief 发送 HTTP/2 请求
     * @param req 请求对象
     * @param timeout 请求总超时，0 表示使用配置的接收超时
     * @return 响应对象
     * @throws http_exception 协议错误、GOAWAY、RST_STREAM、超时或响应超限时抛出
     * @throws exception 传输层失败时抛出
     */
    NEFORCE_NODISCARD http2_client_response request(const http_client_request& req,
                                                    milliseconds timeout = milliseconds(0));

    /**
     * @brief 发送 GET 请求
     * @param url 请求 URL
     * @param headers 自定义请求头
     * @return 响应对象
     * @throws http_exception 协议错误或超时时抛出
     */
    NEFORCE_NODISCARD http2_client_response get(const string& url,
                                                const flat_unordered_map<string, string>& headers = {});

    /**
     * @brief 发送 POST 请求
     * @param url 请求 URL
     * @param body 请求正文
     * @param content_type Content-Type 头值
     * @param headers 自定义请求头
     * @return 响应对象
     * @throws http_exception 协议错误或超时时抛出
     */
    NEFORCE_NODISCARD http2_client_response post(const string& url, const string& body = "",
                                                 const string& content_type = "application/x-www-form-urlencoded",
                                                 const flat_unordered_map<string, string>& headers = {});
};

/** @} */ // HTTP2

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP2_CLIENT_HPP__
