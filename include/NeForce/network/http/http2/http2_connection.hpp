#ifndef NEFORCE_NETWORK_HTTP_HTTP2_CONNECTION_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP2_CONNECTION_HPP__

/**
 * @file http2_connection.hpp
 * @brief HTTP/2 连接管理器
 *
 * 管理单个 HTTP/2 连接的生命周期，包括帧 I/O、HPACK 编解码、
 * 流状态管理、流量控制以及与 http_router 的集成。
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/memory/weak_ptr.hpp"
#include "NeForce/core/sync/condition_variable.hpp"
#include "NeForce/core/thread/thread.hpp"
#include "NeForce/network/http/http2/http2_protocol.hpp"
#include "NeForce/network/http/http_router.hpp"
#include "NeForce/network/tcp/tcp_socket.hpp"
#ifdef NO_ERROR
#    undef NO_ERROR
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

class http_server;


/**
 * @addtogroup HTTP2 HTTP/2
 * @{
 */

/**
 * @class http2_connection
 * @brief HTTP/2 连接管理器
 *
 * 管理单个 HTTP/2 连接的生命周期：
 * - Frame I/O
 * - HPACK 编码/解码
 * - Stream 状态管理
 * - Flow Control
 * - 与 http_router 集成
 */
class NEFORCE_API http2_connection : public enable_shared_from_this<http2_connection> {
    friend class http_server;

public:
    /**
     * @brief 收到完整请求时的回调类型
     * @param stream_id 流 ID
     * @param headers 头部
     * @param data 正文
     * @param data_len 正文长度
     * @param end_stream 是否流结束
     */
    using stream_handler = function<void(uint32_t stream_id, const vector<hpack_header_field>& headers,
                                         const byte_t* data, size_t data_len, bool end_stream)>;

    /**
     * @brief 收到请求 trailers 时的回调类型
     * @param stream_id 流 ID
     * @param trailers 尾部字段
     */
    using trailer_handler = function<void(uint32_t stream_id, const vector<hpack_header_field>& trailers)>;

    /**
     * @brief 收到 DATA 分块时的回调类型
     * @param stream_id 流 ID
     * @param data 分块数据，可能为空
     * @param data_len 分块长度
     * @param end_stream 该分块是否携带 END_STREAM
     * @note 本回调在每个 DATA 帧到达时立即触发，供双向流式调用增量处理
     */
    using data_handler = function<void(uint32_t stream_id, const byte_t* data, size_t data_len, bool end_stream)>;

    /**
     * @brief 连接关闭时的回调类型
     * @param error_code 错误码
     */
    using close_handler = function<void(uint32_t error_code)>;

    /**
     * @brief 输出帧接收器
     * @param data 编码后的字节
     * @param len 编码后的长度
     */
    using output_sink = function<void(const byte_t* data, size_t len)>;

private:
    struct pending_stream {
        vector<hpack_header_field> headers;
        vector<hpack_header_field> trailers;
        byte_vector header_block_fragment;
        byte_vector data;
        bool end_stream = false;
        bool waiting_continuation = false;
        bool headers_received = false;
        bool refused = false;
        bool has_content_length = false;
        uint64_t content_length = 0;
        uint64_t received_body_bytes_ = 0;
    };

    struct pending_output {
        byte_vector data;
        bool end_stream = false;
        bool end_stream_written = false;
        byte_vector trailers;
        bool has_trailers = false;
    };

    struct stream_request_meta {
        string method;
        string scheme;
        string authority;
    };

    unique_ptr<tcp_socket> socket_;
    reactor* ctx_{nullptr};

    http2_framer framer_;
    http2_settings local_settings_;
    http2_settings remote_settings_;
    hpack_encoder encoder_;
    hpack_decoder decoder_;
    http2_flow_control send_flow_control_;
    http2_flow_control receive_flow_control_;

    flat_unordered_map<uint32_t, unique_ptr<http2_stream>> streams_;
    flat_unordered_map<uint32_t, pending_stream> pending_;
    flat_unordered_map<uint32_t, pending_output> outbound_;
    uint32_t last_stream_id_ = 0;
    atomic<bool> closed_{false};
    bool preface_received_ = false;
    function<void()> client_preface_handler_;
    bool initial_settings_received_ = false;
    bool started_ = false;
    bool io_registered_ = false;
    bool awaiting_peer_settings_ = true;
    bool peer_goaway_received_ = false;
    bool peer_goaway_closes_connection_ = false;
    uint32_t peer_last_stream_id_ = 0xFFFFFFFF;
    bool draining_ = false;
    uint32_t drain_last_stream_id_ = 0;
    optional<size_t> drain_timer_;
    uint32_t continuation_stream_id_ = 0;
    uint32_t next_push_stream_id_ = 2;
    uint32_t last_promised_stream_id_ = 0;
    http2_priority_tree priority_tree_;
    byte_size max_request_body_size_{8_MB};
    byte_size max_total_buffered_body_size_{16_MB};
    byte_size max_header_block_size_{64_KB};
    byte_size max_priority_nodes_{1_KB};
    size_t buffered_body_bytes_{0};
    flat_unordered_map<uint32_t, size_t> withheld_credit_;
    uint32_t reset_stream_count_{0};
    flat_unordered_map<uint32_t, stream_request_meta> request_meta_;

    byte_vector read_buffer_;
    byte_vector write_buffer_;
    mutex write_mutex_;
    condition_variable writer_cv_;
    thread writer_thread_;
    bool writer_running_{false};
    bool writer_stop_{false};
    bool writer_busy_{false};
    mutable mutex io_mutex_;
    mutable recursive_mutex stream_mutex_;

    stream_handler stream_handler_;
    trailer_handler trailer_handler_;
    data_handler data_handler_;
    bool data_handler_buffers_{true};
    close_handler close_handler_;
    output_sink output_sink_;
    http_router* router_ = nullptr;
    http_server* application_ = nullptr;
    void dispatch_application(http_request request, function<void(http_response)> callback);
    byte_size stream_backpressure_limit_{64_KB};

    NEFORCE_NODISCARD bool priority_update_exceeds_limit(uint32_t stream_id,
                                                         const http2_priority& priority) const noexcept;
    void route_stream(uint32_t stream_id, const vector<hpack_header_field>& headers,
                      const vector<hpack_header_field>& trailers, const byte_t* data, size_t data_len, bool end_stream);
    bool write_stream_data(uint32_t stream_id, string_view chunk);

    void on_readable(native_socket_type fd, epoll_event events, error_code ec);
    void on_writable(native_socket_type fd, epoll_event events, error_code ec);

    void handle_frame(http2_frame_type type, http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_data_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_headers_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_continuation_frame(http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_priority_frame(uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_push_promise_frame(uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_settings_frame(http2_flag flags, const byte_t* payload, size_t len);
    void handle_ping_frame(http2_flag flags, const byte_t* payload, size_t len);
    void handle_goaway_frame(const byte_t* payload, size_t len);
    void handle_rst_stream_frame(uint32_t stream_id, const byte_t* payload, size_t len);
    void handle_window_update_frame(uint32_t stream_id, const byte_t* payload, size_t len);

    void finish_header_block(uint32_t stream_id, bool end_stream);
    void dispatch_request(uint32_t stream_id);
    void release_stream(uint32_t stream_id);
    void send_oversized_headers(uint32_t stream_id);
    void maybe_close_after_goaway();
    void cancel_drain_timer();
    void write_goaway(uint32_t last_stream_id, http2_error error, string_view debug_data);

    void remember_request_meta(uint32_t stream_id, const vector<hpack_header_field>& headers);
    bool has_pending_ancestor(uint32_t stream_id) const;
    vector<hpack_header_field> build_push_request_headers(uint32_t associated_stream_id, string_view path,
                                                          const vector<hpack_header_field>& extra_headers) const;

    void send_window_update(uint32_t stream_id, byte_size increment);
    void connection_error(http2_error error, string_view debug_data = {});

    void write_frame(const byte_vector& frame);
    void write_header_block(uint32_t stream_id, const byte_vector& header_block, bool end_stream);
    void write_body_frames(uint32_t stream_id, const byte_t* data, size_t len, bool end_stream);
    void flush_pending_output(uint32_t stream_id);
    void flush_pending_output();
    void finish_stream_output(uint32_t stream_id, bool via_headers);
    void flush_writes();
    void writer_loop();
    void stop_writer();
    void drain_writer(milliseconds max_wait);
    void erase_pending(uint32_t stream_id);
    void release_withheld_credit(uint32_t stream_id, bool stream_open);
    void unregister_io();
    void close_connection(http2_error error = http2_error::no_error);
    void set_client_preface_handler(function<void()> handler);

    byte_size remote_frame_size() const noexcept;

public:
    http2_connection(unique_ptr<tcp_socket> socket, reactor& ctx);
    explicit http2_connection(reactor& ctx);
    ~http2_connection();

    http2_connection(const http2_connection&) = delete;
    http2_connection& operator=(const http2_connection&) = delete;

    /**
     * @brief 启动连接处理
     */
    void start();

    /**
     * @brief 注入原始字节
     * @param data 字节数据
     * @param len 字节数
     */
    void process_input(const byte_t* data, size_t len);

    /**
     * @brief 设置输出帧接收器
     * @param sink 接收编码后帧字节的回调
     */
    void set_output_sink(output_sink sink);

    /**
     * @brief 发送 HTTP 响应
     * @param stream_id 流ID
     * @param headers 响应头部
     * @param body 响应体
     * @param end_stream 是否结束流
     */
    void send_response(uint32_t stream_id, const vector<hpack_header_field>& headers, string_view body = {},
                       bool end_stream = true);

    /**
     * @brief 发送 HTTP 响应
     * @param stream_id 流 ID
     * @param response 服务器响应对象
     * @param end_stream 是否结束流
     */
    void send_http_response(uint32_t stream_id, const http_response& response, bool end_stream = true);

    /**
     * @brief 发送响应头
     * @param stream_id 流 ID
     * @param headers 响应头部
     * @param end_stream 是否同时结束流
     */
    void send_headers(uint32_t stream_id, const vector<hpack_header_field>& headers, bool end_stream = false);

    /**
     * @brief 发送响应 DATA 帧
     * @param stream_id 流 ID
     * @param data 数据
     * @param end_stream 是否结束流
     */
    void send_data(uint32_t stream_id, string_view data, bool end_stream = false);

    /**
     * @brief 发送尾部 HEADERS 并结束流
     * @param stream_id 流 ID
     * @param trailers 尾部字段
     */
    void send_trailers(uint32_t stream_id, const vector<hpack_header_field>& trailers);

    /**
     * @brief 发送 PUSH_PROMISE
     * @param stream_id 父流ID
     * @param promised_stream_id 新承诺的流 ID
     * @param request_headers 承诺的请求头部
     * @note 本函数只发送承诺帧并创建 reserved (local) 流，不产生推送响应
     * @note 对端通过 SETTINGS_ENABLE_PUSH 禁用推送、连接已关闭或已收到 GOAWAY 时不发送
     */
    void send_push_promise(uint32_t stream_id, uint32_t promised_stream_id,
                           const vector<hpack_header_field>& request_headers);

    /**
     * @brief 发起 HTTP/2 服务端推送并自动分配偶数流 ID
     * @param stream_id 关联的客户端请求流 ID，必须为已打开的奇数流
     * @param path 推送资源路径，必须以 '/' 开头
     * @param headers 附加请求头
     * @return 已发送 PUSH_PROMISE 并进入响应生成流程返回 true
     * @note 对端禁用推送、连接已关闭、已收到 GOAWAY、父流不存在或并发流达到对端 SETTINGS_MAX_CONCURRENT_STREAMS 时返回 false
     * @warning 若客户端在响应生成前发送 RST_STREAM 或 GOAWAY，响应会被静默丢弃
     */
    bool push_resource(uint32_t stream_id, string_view path, const vector<hpack_header_field>& headers = {});

    /**
     * @brief 发起 HTTP/2 服务端推送并自动分配偶数流 ID
     * @param stream_id 关联的客户端请求流 ID
     * @param path 推送资源路径
     * @param headers 附加请求头
     * @return 已发送 PUSH_PROMISE 并进入响应生成流程返回 true
     */
    bool push_promise(uint32_t stream_id, string_view path, const vector<hpack_header_field>& headers = {});

    /**
     * @brief 发送 RST_STREAM
     * @param stream_id 流 ID
     * @param error 错误码
     */
    void send_rst_stream(uint32_t stream_id, http2_error error);

    /**
     * @brief 发送 GOAWAY 并关闭连接
     * @param error 错误码
     * @param debug_data 调试数据
     */
    void send_goaway(http2_error error = http2_error::no_error, string_view debug_data = {});

    /**
     * @brief 发送 GOAWAY，拒绝新请求并在期限内排空已接纳的流
     * @param timeout 最大排空时长，非正值表示发送通知后立即关闭
     */
    void start_graceful_shutdown(milliseconds timeout = milliseconds(5000));

    /**
     * @brief h2c 升级请求注入
     * @note 必须在 start() 之前调用
     */
    void handle_upgrade_request(uint32_t stream_id, const vector<hpack_header_field>& headers, const byte_t* data,
                                size_t data_len, bool end_stream);

    /**
     * @brief 应用 h2c 升级请求携带的 HTTP2-Settings
     * @param frame 从 `HTTP2-Settings` 头解码出的 SETTINGS 载荷
     * @note 必须在 start() 之前调用
     */
    void apply_initial_client_settings(const http2_settings_frame& frame);

    /**
     * @brief 设置流处理器
     * @param handler 流处理器回调
     */
    void set_stream_handler(stream_handler handler);

    /**
     * @brief 设置 DATA 分块处理器
     * @param handler 分块处理器回调，空回调表示关闭分块处理
     * @param buffer_body 是否仍为 stream_handler 累积完整正文
     */
    void set_data_handler(data_handler handler, bool buffer_body = true);

    /**
     * @brief 设置尾部处理器
     * @param handler 尾部处理器回调
     */
    void set_trailer_handler(trailer_handler handler);

    /**
     * @brief 设置本端允许的最大并发流数
     * @param value 并发流上限，0 表示不修改
     */
    void set_max_concurrent_streams(uint32_t value);

    void set_max_request_body_size(byte_size value) noexcept;

    /**
     * @brief 设置连接级累计缓冲请求正文上限
     * @param value 所有未完成请求正文字节之和的上限
     */
    void set_max_total_buffered_body_size(byte_size value) noexcept;

    void set_max_header_block_size(byte_size value) noexcept;

    void set_max_priority_nodes(byte_size value) noexcept;

    /**
     * @brief 设置单流流式正文的背压阈值
     * @param bytes 未获得发送窗口时允许缓冲的字节数
     * @note 0 表示恢复默认值 64 KiB，超过阈值后流式正文写入器返回 false
     */
    void set_stream_backpressure_limit(byte_size bytes);

    /**
     * @brief 设置路由器
     * @note 收到 HTTP/2 请求时将自动转换为 http_request
     */
    void set_router(http_router* router);

    /**
     * @brief 设置关闭回调
     */
    void set_close_handler(close_handler handler);

    /**
     * @brief 获取本地设置
     */
    http2_settings& local_settings() noexcept;

    /**
     * @brief 获取远程设置
     */
    const http2_settings& remote_settings() const noexcept;

    /**
     * @brief 连接是否已关闭
     */
    bool is_closed() const noexcept;

    /**
     * @brief 已处理的最高客户端流 ID
     */
    uint32_t last_stream_id() const noexcept;

    /**
     * @brief 最近一次分配的推送流 ID
     * @return 最近分配的偶数流 ID，尚未推送时返回 0
     */
    uint32_t last_promised_stream_id() const noexcept;

    /**
     * @brief 获取流优先级依赖树
     * @return 优先级树常量引用
     */
    const http2_priority_tree& priority_tree() const noexcept;

    /**
     * @brief 停止连接（不发送 GOAWAY）
     */
    void stop();
};

/** @} */ // HTTP2

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP2_CONNECTION_HPP__
