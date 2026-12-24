#ifndef NEFORCE_NETWORK_HTTP_HTTP2_CLIENT_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP2_CLIENT_HPP__

/**
 * @file http2_client.hpp
 * @brief HTTP/2 客户端
 *
 * 本文件实现 HTTP/2 客户端：
 * - TLS 连接通过 ALPN 协商 "h2"
 * - 明文连接通过 HTTP/1.1 `Upgrade: h2c` + `HTTP2-Settings` 升级
 * - 单连接多路复用，按 SETTINGS_MAX_CONCURRENT_STREAMS 并发多条流，响应允许乱序完成
 * - 连接级与流级流量控制、PING 自动 ACK、trailers、GOAWAY 与 RST_STREAM 处理
 */

#include "NeForce/core/memory/unique_ptr.hpp"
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
 * @enum http2_failure_kind
 * @brief HTTP/2 请求或连接失败分类
 */
enum class http2_failure_kind : uint8_t {
    none = 0,             ///< 未失败
    stream_reset = 1,     ///< 流被 RST_STREAM 或流级错误终止，同连接其他流不受影响
    goaway_retryable = 2, ///< 收到可重试的 GOAWAY
    goaway_fatal = 3,     ///< 收到不可重试错误码的 GOAWAY
    protocol_error = 4,   ///< 致命协议错误，连接已不可用
    timeout = 5,          ///< 请求超时
    transport = 6         ///< 传输层失败
};


/**
 * @struct http2_client_response
 * @brief HTTP/2 客户端响应
 */
struct NEFORCE_API http2_client_response {
    uint16_t status = 0;                                                              ///< HTTP 状态码
    string status_message;                                                            ///< 状态码信息
    flat_unordered_map<string, vector<string>> headers;                               ///< 响应头
    string body;                                                                      ///< 响应正文
    flat_unordered_map<string, vector<string>> trailers;                              ///< 响应 trailers
    uint32_t stream_id = 0;                                                           ///< 流 ID
    bool ok = true;                                                                   ///< 是否成功得到完整响应
    http2_failure_kind failure = http2_failure_kind::none;                            ///< 失败分类
    http2_error stream_error = http2_error::no_error;                                 ///< 流级错误码
    string error_message;                                                             ///< 失败说明
    bool retryable = false;                                                           ///< 失败是否可重试
    http_stream_completion stream_completion = http_stream_completion::not_streaming; ///< 流式响应的结束状态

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
    NEFORCE_NODISCARD bool is_success() const noexcept { return ok && status >= 200 && status < 300; }

    /**
     * @brief 检查是否为重定向响应（3xx）
     * @return 重定向返回 true
     */
    NEFORCE_NODISCARD bool is_redirect() const noexcept { return ok && status >= 300 && status < 400; }

    /**
     * @brief 检查是否为客户端错误响应（4xx）
     * @return 客户端错误返回 true
     */
    NEFORCE_NODISCARD bool is_client_error() const noexcept { return ok && status >= 400 && status < 500; }

    /**
     * @brief 检查是否为服务器错误响应（5xx）
     * @return 服务器错误返回 true
     */
    NEFORCE_NODISCARD bool is_server_error() const noexcept { return ok && status >= 500 && status < 600; }
};


class http2_client_stream;


/**
 * @class http2_client
 * @brief HTTP/2 客户端
 *
 * 在单条连接上多路复用发起 HTTP/2 请求。
 *
 * 使用示例：
 * @code
 * reactor ioc;
 * http2_client client(ioc);
 * vector<http_client_request> requests = {req1, req2, req3};
 * const auto responses = client.request_many(requests, milliseconds(5000));
 * for (const auto& response: responses) {
 *     if (response.ok) {
 *         println(response.status, response.body);
 *     }
 * }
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
        byte_size max_response_size{10_MB};                               ///< 单条响应正文大小上限
        byte_size max_batch_response_bytes{64_MB};         ///< 单批请求累计缓存的响应正文上限（流式回调不计入）
        string user_agent{"NexusForce HTTP/2 Client/1.0"}; ///< 默认 User-Agent
    };

private:
    struct pending_request {
        http_client_request request;
        string scheme;
        size_t result_index{0};
    };

    struct response_sink {
        function<bool(const http2_client_response&)> on_headers_;
        function<bool(string_view)> on_data_;
        function<bool()> cancelled_;
        steady_clock::time_point progress_;
    };

    struct stream_state {
        uint32_t stream_id{0};
        size_t result_index{0};
        http_client_request request;
        string scheme;
        size_t send_offset{0};
        bool headers_sent{false};
        bool local_end_stream{false};
        bool end_stream_requested{false};
        bool response_headers_received{false};
        bool inactive{false};
        byte_size received_body_size_;
        response_sink* sink_{nullptr};
        byte_size receive_window;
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

    flat_unordered_map<uint32_t, unique_ptr<stream_state>> streams_;
    vector<uint32_t> stream_order_;
    vector<pending_request> pending_;
    size_t pending_head_{0};
    vector<http2_client_response> batch_results_;
    size_t finalized_{0};
    byte_size batch_body_bytes_;
    byte_size receive_connection_window_;
    byte_vector orphan_header_block_;
    byte_vector pending_input_;
    byte_vector outbound_;
    uint32_t header_block_stream_{0};
    bool header_block_end_stream_{false};
    uint32_t streaming_stream_id_{0};
    uint32_t next_stream_id_{1};
    uint32_t last_used_stream_id_{0};
    bool connected_{false};
    bool tls_{false};
    bool preface_sent_{false};
    bool h2c_upgrade_pending_{false};
    bool awaiting_peer_settings_{true};
    bool peer_settings_acked_{false};
    bool goaway_received_{false};
    bool batch_active_{false};
    bool callback_window_{false};
    bool connection_failed_{false};
    bool fatal_error_{false};
    uint32_t goaway_last_stream_id_{0};
    http2_error goaway_error_{http2_error::no_error};
    http2_failure_kind last_failure_kind_{http2_failure_kind::none};
    http2_error last_failure_error_{http2_error::no_error};
    uint32_t last_failure_stream_id_{0};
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
    bool wait_readable_once(milliseconds timeout) const;
    string receive_http1_head(steady_clock::time_point deadline, response_sink* sink);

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
    void apply_response_headers(stream_state& state, const vector<hpack_header_field>& fields);
    void apply_response_trailers(stream_state& state, const vector<hpack_header_field>& fields);
    void complete_stream(uint32_t stream_id);
    void fail_stream(uint32_t stream_id, http2_failure_kind kind, http2_error code, bool retryable,
                     string_view message);
    void fail_pending_requests(http2_failure_kind kind, http2_error code, bool retryable, string_view message);
    void fail_all_remaining(http2_failure_kind kind, http2_error code, bool retryable, string_view message);
    void mark_timeout_failures();
    void erase_stream(uint32_t stream_id);
    NEFORCE_NODISCARD stream_state* find_stream(uint32_t stream_id) noexcept;

    void send_headers_block(uint32_t stream_id, const byte_vector& header_block, bool end_stream);
    void send_request_headers(stream_state& state, bool end_stream);
    void send_pending_bodies();
    NEFORCE_NODISCARD bool send_stream_data(stream_state& state);
    void open_pending_streams(response_sink* sink);
    void send_window_update(uint32_t stream_id, byte_size increment);
    void send_rst_stream(uint32_t stream_id, http2_error code);
    void send_h2c_upgrade_head(const http_client_request& req, const string& scheme);
    void begin_h2c_upgrade(const http_client_request& req, const string& scheme, steady_clock::time_point deadline,
                           response_sink* sink);
    void run_batch(steady_clock::time_point deadline, milliseconds idle_timeout, response_sink* sink);
    vector<http2_client_response> request_batch(const vector<http_client_request>& requests, milliseconds timeout,
                                                response_sink* sink);
    void cancel_observed_stream(uint32_t stream_id);

    void stream_begin(http2_client_stream& stream, steady_clock::time_point deadline);
    void stream_write(http2_client_stream& stream, string_view data, steady_clock::time_point deadline);
    void stream_end(http2_client_stream& stream, steady_clock::time_point deadline);
    NEFORCE_NODISCARD http2_client_response stream_read(http2_client_stream& stream, steady_clock::time_point deadline);
    void stream_reset(http2_client_stream& stream, http2_error code);
    void abort_streaming(uint32_t stream_id) noexcept;
    void flush_stream_body(uint32_t stream_id, steady_clock::time_point deadline, bool wait_for_end);
    NEFORCE_NODISCARD steady_clock::time_point stream_deadline(milliseconds timeout) const noexcept;
    NEFORCE_NODISCARD stream_state* require_stream(uint32_t stream_id);

    NEFORCE_NODISCARD vector<http2_settings_entry> local_settings_entries() const;
    NEFORCE_NODISCARD byte_size remote_frame_size() const noexcept;
    void collect_regular_headers(const http_client_request& req, vector<hpack_header_field>& out) const;
    NEFORCE_NODISCARD string build_authority(const http_client_request& req, const string& scheme) const;
    NEFORCE_NODISCARD string request_target(const http_client_request& req) const;

    NEFORCE_NORETURN void connection_error(http2_error code, string_view debug_data);
    NEFORCE_NORETURN void throw_timeout() const;
    NEFORCE_NORETURN void raise_failure(const http2_client_response& response, http2_error goaway_code);

    friend class http2_client_stream;
    friend class http_client;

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
     * @note 已建立的连接会被关闭，新配置在下次连接时生效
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
     * @brief 获取最近分配的流 ID
     * @return 流 ID，尚未发送请求返回 0
     */
    NEFORCE_NODISCARD uint32_t last_stream_id() const noexcept;

    /**
     * @brief 获取当前尚未完成的流数量
     * @return 活动流数量
     */
    NEFORCE_NODISCARD uint32_t active_stream_count() const noexcept;

    /**
     * @brief 检查是否收到对端 GOAWAY
     * @return 收到返回 true
     */
    NEFORCE_NODISCARD bool goaway_received() const noexcept;

    /**
     * @brief 获取对端 GOAWAY 中的 last_stream_id
     * @return 对端最后处理的流 ID，未收到 GOAWAY 返回 0
     */
    NEFORCE_NODISCARD uint32_t goaway_last_stream_id() const noexcept;

    /**
     * @brief 获取最近一次失败的分类
     * @return 失败分类
     */
    NEFORCE_NODISCARD http2_failure_kind last_failure_kind() const noexcept;

    /**
     * @brief 获取最近一次失败的错误码
     * @return HTTP/2 错误码
     */
    NEFORCE_NODISCARD http2_error last_failure_error() const noexcept;

    /**
     * @brief 获取最近一次失败对应的流 ID
     * @return 流 ID，连接级失败返回 0
     */
    NEFORCE_NODISCARD uint32_t last_failure_stream_id() const noexcept;

    /**
     * @brief 发送单个 HTTP/2 请求
     * @param req 请求对象
     * @param timeout 请求总超时，0 表示使用配置的接收超时
     * @return 响应对象
     * @throws http_exception 协议错误、GOAWAY、RST_STREAM、超时或响应超限时抛出
     * @throws exception 传输层失败时抛出
     *
     * 失败时会关闭底层连接，可通过 `last_failure_kind()` 区分可重试的 GOAWAY 与致命错误。
     */
    NEFORCE_NODISCARD http2_client_response request(const http_client_request& req,
                                                    milliseconds timeout = milliseconds(0));

    /**
     * @brief 在单连接上多路复用发送一批请求
     * @param requests 请求列表，必须属于同一 origin
     * @param timeout 整批请求的总超时，0 表示使用配置的接收超时
     * @return 与请求顺序一一对应的响应
     * @throws http_exception origin 不一致、致命协议错误、传输失败或明文 prior knowledge 被禁用时抛出
     * @throws exception 传输层失败时抛出
     */
    NEFORCE_NODISCARD vector<http2_client_response> request_many(const vector<http_client_request>& requests,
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


/**
 * @class http2_client_stream
 * @brief 单流请求的流式发送器
 *
 * 在已建立的 HTTP/2 连接上打开一条流，允许调用方分多次追加请求体。
 *
 * 使用示例：
 * @code
 * http2_client client(ioc);
 * static_cast<void>(client.request(warmup)); // 明文连接需先完成 h2c 升级
 * http2_client_stream stream(client, request);
 * stream.start();
 * stream.send_data("part-1");
 * stream.send_data("part-2");
 * stream.end_stream();
 * const auto response = stream.read_response(milliseconds(5000));
 * @endcode
 *
 * @note 明文 h2c 连接必须先通过普通请求完成 HTTP/1.1 Upgrade，才能发起流式请求
 */
class NEFORCE_API http2_client_stream {
public:
    /**
     * @brief 构造流式请求
     * @param client 所属 HTTP/2 客户端
     * @param request 请求模板，正文必须为空
     * @throws value_exception 请求正文非空时抛出
     */
    http2_client_stream(http2_client& client, http_client_request request);

    /**
     * @brief 析构函数
     *
     * 未完成的流会尽力发送 RST_STREAM 取消。
     */
    ~http2_client_stream();

    http2_client_stream(const http2_client_stream&) = delete;
    http2_client_stream& operator=(const http2_client_stream&) = delete;
    http2_client_stream(http2_client_stream&&) noexcept = delete;
    http2_client_stream& operator=(http2_client_stream&&) noexcept = delete;

    /**
     * @brief 打开流并发送请求头
     * @param timeout 本次操作超时，0 表示使用客户端的接收超时
     * @throws http_exception 客户端已被占用、明文连接尚未升级、连接或协议错误时抛出
     */
    void start(milliseconds timeout = milliseconds(0));

    /**
     * @brief 增量发送一段请求体
     * @param data 待发送字节
     * @param timeout 本次操作超时，0 表示使用客户端的接收超时
     * @throws http_exception 流被重置、收到 GOAWAY、超时或请求已结束时抛出
     * @note 会在发送窗口不足时阻塞，直到收到 WINDOW_UPDATE 或超时
     */
    void send_data(string_view data, milliseconds timeout = milliseconds(0));

    /**
     * @brief 结束请求体
     * @param timeout 本次操作超时，0 表示使用客户端的接收超时
     * @throws http_exception 流被重置、收到 GOAWAY 或超时时抛出
     */
    void end_stream(milliseconds timeout = milliseconds(0));

    /**
     * @brief 读取完整响应
     * @param timeout 读取超时，0 表示使用客户端的接收超时
     * @return 响应对象
     * @throws http_exception 流被重置、收到 GOAWAY、协议错误或超时时抛出
     *
     * 应在 end_stream() 之后调用；返回后 response_finished() 为 true。
     */
    NEFORCE_NODISCARD http2_client_response read_response(milliseconds timeout = milliseconds(0));

    /**
     * @brief 取消流
     * @param code RST_STREAM 错误码
     */
    void reset(http2_error code = http2_error::cancel);

    /**
     * @brief 获取流 ID
     * @return 流 ID，未 start 时为 0
     */
    NEFORCE_NODISCARD uint32_t stream_id() const noexcept;

    /**
     * @brief 检查是否已调用 start()
     * @return 已开始返回 true
     */
    NEFORCE_NODISCARD bool started() const noexcept;

    /**
     * @brief 检查请求体是否已结束
     * @return 已发送 END_STREAM 返回 true
     */
    NEFORCE_NODISCARD bool request_finished() const noexcept;

    /**
     * @brief 检查响应是否已完成
     * @return read_response() 成功返回 true
     */
    NEFORCE_NODISCARD bool response_finished() const noexcept;

    /**
     * @brief 获取已读取的响应
     * @return 响应对象，未完成时为空响应
     */
    NEFORCE_NODISCARD const http2_client_response& response() const noexcept;

private:
    friend class http2_client;

    http2_client* client_{nullptr};
    http_client_request request_;
    uint32_t stream_id_{0};
    bool started_{false};
    bool ended_{false};
    bool finished_{false};
    http2_client_response response_;
};

/** @} */ // HTTP2

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP2_CLIENT_HPP__
