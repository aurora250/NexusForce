#ifndef NEFORCE_NETWORK_HTTP_HTTP_SERVER_MESSAGE_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_SERVER_MESSAGE_HPP__

/**
 * @file http_server_message.hpp
 * @brief HTTP服务器消息结构
 *
 * 此文件提供了HTTP服务器端请求和响应的数据结构定义。
 * 支持请求解析、参数提取、Cookie管理、会话关联等功能，
 * 以及响应构建、重定向、Cookie设置等功能。
 *
 * 主要功能：
 * - HTTP请求解析（方法、路径、头部、正文）
 * - 请求参数提取（查询参数、表单数据、Cookie）
 * - 会话关联
 * - HTTP响应构建
 * - 重定向支持
 * - Cookie管理
 * - 内容类型设置
 */

#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/utility/any.hpp"
#include "NeForce/core/utility/optional.hpp"
#include "NeForce/network/http/http_session.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @typedef http_context
 * @brief 请求上下文，跨过滤器/中间件传递任意数据
 */
using http_context = flat_unordered_map<string, any>;

/**
 * @brief HTTP/2 服务端推送处理器
 * @param path 推送资源路径，必须以 '/' 开头
 * @param headers 附加请求头
 * @return 已发起推送返回 true
 * @note 仅 HTTP/2 连接会注入该回调
 */
using http_push_handler = function<bool(string_view path, const flat_unordered_map<string, string>& headers)>;

/**
 * @typedef http_problem_extensions
 * @brief RFC 9457 Problem Details 扩展成员集合
 *
 * 键为扩展成员名，值为字符串形式的内容。
 */
using http_problem_extensions = flat_unordered_map<string, string>;


/**
 * @struct http_problem_field_error
 * @brief Problem Details `errors` 扩展中的单条字段错误
 */
struct NEFORCE_API http_problem_field_error {
    string field;  ///< 出错字段路径
    string reason; ///< 失败原因
    string code;   ///< 错误码，空字符串表示不输出该成员
};


/**
 * @struct sse_event_fields
 * @brief Server-Sent Events 事件字段
 */
struct NEFORCE_API sse_event_fields {
    string event;                 ///< 事件类型
    string id;                    ///< 事件 ID
    vector<string> data;          ///< 数据行，按顺序输出为多条 data 字段
    optional<milliseconds> retry; ///< 客户端重连间隔，无值时不输出
};

/**
 * @brief 编码一个 Server-Sent Events 事件帧
 * @param fields 事件字段
 * @return 以空行结尾的 SSE 帧文本
 * @throws http_exception event 或 id 含有 CR/LF 时抛出
 * @note 输出使用 LF 作为行分隔符
 */
NEFORCE_API string sse_event(const sse_event_fields& fields);

/**
 * @brief 编码一个只包含 data 字段的 SSE 事件帧
 * @param data 事件数据，每一行都会编码为独立的 data 字段
 * @return 以空行结尾的 SSE 帧文本
 */
NEFORCE_API string sse_event(string_view data);

/**
 * @brief 编码一个 SSE 注释帧
 * @param comment 注释文本，通常用于心跳
 * @return 以空行结尾的注释帧文本
 * @throws http_exception comment 含有 CR/LF 时抛出
 */
NEFORCE_API string sse_comment(string_view comment);


/**
 * @class http_session_handle
 * @brief 惰性会话句柄
 */
class NEFORCE_API http_session_handle {
public:
    using resolver_t = function<http_session*()>;
    using shared_resolver_t = function<shared_ptr<http_session>()>;

    http_session_handle() = default;

    explicit http_session_handle(http_session* session) noexcept;
    explicit http_session_handle(shared_ptr<http_session> session) noexcept;

    http_session_handle& operator=(http_session* session) noexcept;
    http_session_handle& operator=(shared_ptr<http_session> session) noexcept;
    http_session_handle& operator=(nullptr_t) noexcept;

    /**
     * @brief 获取会话，必要时按需创建
     * @return 会话指针
     */
    NEFORCE_NODISCARD http_session* get();

    /**
     * @brief 获取已创建的会话，不触发按需创建
     * @return 已创建的会话指针，未创建返回nullptr
     */
    NEFORCE_NODISCARD http_session* materialized() const noexcept;

    /**
     * @brief 检查会话是否由本请求按需创建
     * @return 本请求创建了会话返回true
     */
    NEFORCE_NODISCARD bool created() const noexcept;

    /**
     * @brief 标记会话由本请求创建
     */
    void mark_created() noexcept;

    /**
     * @brief 设置按需创建解析器
     * @param resolver 会话解析器
     */
    void set_resolver(resolver_t resolver);

    /**
     * @brief 设置共享所有权解析器
     * @param resolver 返回 shared_ptr 的解析器
     */
    void set_shared_resolver(shared_resolver_t resolver);

    /**
     * @brief 直接绑定已取得的会话，并持有其所有权
     * @param session 会话共享指针
     */
    void set_session(shared_ptr<http_session> session) noexcept;

    /**
     * @brief 清空句柄与解析器
     */
    void reset() noexcept;

    NEFORCE_NODISCARD operator http_session*();
    NEFORCE_NODISCARD operator const http_session*() const noexcept;
    NEFORCE_NODISCARD http_session* operator->();
    NEFORCE_NODISCARD const http_session* operator->() const noexcept;
    NEFORCE_NODISCARD http_session& operator*();
    NEFORCE_NODISCARD const http_session& operator*() const noexcept;

    NEFORCE_NODISCARD bool operator==(nullptr_t) const noexcept;
    NEFORCE_NODISCARD bool operator!=(nullptr_t) const noexcept;
    NEFORCE_NODISCARD explicit operator bool() const noexcept;

private:
    shared_ptr<http_session> owner_;    ///< 会话所有权
    http_session* session_{nullptr};    ///< 已创建的会话
    bool created_{false};               ///< 会话是否由本请求创建
    resolver_t resolver_;               ///< 按需创建解析器
    shared_resolver_t shared_resolver_; ///< 按需创建解析器
};

/**
 * @struct http_server_request
 * @brief HTTP服务器请求结构
 *
 * 使用示例：
 * @code
 * // 解析请求
 * auto request = http_server_request::parse(
 *     "GET /api/users?id=123 HTTP/1.1\r\n"
 *     "Host: example.com\r\n"
 *     "Cookie: session=abc123\r\n"
 *     "\r\n"
 * );
 *
 * // 获取请求信息
 * if (request.method == http_method::GET()) {
 *     string id = request.parameter("id");
 * }
 *
 * // 获取Cookie
 * string session_id = request.cookie("session");
 *
 * // 获取客户端IP（支持代理）
 * string client_ip = request.client_ip();
 *
 * // 检查是否为AJAX请求
 * if (request.is_ajax()) {
 *     // 返回JSON响应
 * }
 *
 * // 获取会话
 * if (request.has_session()) {
 *     http_session* session = request.session;
 *     session->touch();
 * }
 * @endcode
 */
struct NEFORCE_API http_server_request : iobject<http_server_request> {
    http_method method{http_method::GET()}; ///< HTTP方法
    string path{"/"};                       ///< 请求路径
    string version{"HTTP/1.1"};             ///< HTTP版本
    string query;                           ///< 查询字符串
    string body;                            ///< 请求正文
    string remote_address;                  ///< 对端 IP 地址
    bool secure_transport{false};           ///< 是否经 TLS 传输
    bool trust_forwarded_headers{false};    ///< 是否信任 X-Forwarded-For / X-Real-IP

    flat_unordered_map<string, string> headers;    ///< 请求头
    flat_unordered_map<string, string> cookies;    ///< Cookie
    flat_unordered_map<string, string> parameters; ///< 请求参数
    flat_unordered_map<string, string> form_data;  ///< 表单数据
    flat_unordered_map<string, string> trailers;   ///< Trailer头部

    http_session_handle session;     ///< 会话句柄
    http_context context;            ///< 请求上下文
    http_push_handler push_callback; ///< 服务端推送回调，由 HTTP/2 连接注入

    /**
     * @brief 发起 HTTP/2 服务端推送
     * @param path 推送资源路径，必须以 '/' 开头
     * @param headers 附加请求头
     * @return 已发起推送返回 true
     */
    bool push(string_view path, const flat_unordered_map<string, string>& headers = {});

    /**
     * @brief 获取参数值
     * @param name 参数名
     * @return 参数值，不存在返回空字符串
     */
    NEFORCE_NODISCARD string_view parameter(const string& name) const;

    /**
     * @brief 设置参数
     * @param name 参数名
     * @param value 参数值
     */
    void set_parameter(const string& name, string value);

    /**
     * @brief 检查参数是否存在
     * @param name 参数名
     * @return 存在返回true
     */
    NEFORCE_NODISCARD bool has_parameter(const string& name) const;

    /**
     * @brief 获取Cookie值
     * @param name Cookie名
     * @return Cookie值，不存在返回空字符串
     */
    NEFORCE_NODISCARD string_view cookie(const string& name) const;

    /**
     * @brief 设置Cookie值
     * @param name Cookie名
     * @param value Cookie值
     */
    void set_cookie(const string& name, string value);

    /**
     * @brief 检查Cookie是否存在
     * @param name Cookie名
     * @return 存在返回true
     */
    NEFORCE_NODISCARD bool has_cookie(const string& name) const;

    /**
     * @brief 获取请求头值
     * @param name 头名称
     * @return 头值，不存在返回空字符串
     */
    NEFORCE_NODISCARD string_view header(const string& name) const;

    /**
     * @brief 按名称获取请求头，名称不区分大小写
     * @param name 头名称
     * @return 头值视图，不存在返回空视图
     */
    NEFORCE_NODISCARD string_view header_ci(string_view name) const;

    /**
     * @brief 设置请求头
     * @param name 头名称
     * @param value 头值
     */
    void set_header(const string& name, string value);

    /**
     * @brief 检查请求头是否存在
     * @param name 头名称
     * @return 存在返回true
     */
    NEFORCE_NODISCARD bool has_header(const string& name) const;

    /**
     * @brief 检查是否有关联的有效会话
     * @return 存在有效会话返回true
     */
    NEFORCE_NODISCARD bool has_session() const noexcept;

    /**
     * @brief 设置按需会话创建解析器
     * @param resolver 会话解析器
     */
    void set_session_resolver(http_session_handle::resolver_t resolver);

    /**
     * @brief 设置共享所有权会话解析器（推荐）
     * @param resolver 返回 shared_ptr 的解析器
     */
    void set_shared_session_resolver(http_session_handle::shared_resolver_t resolver);

    /**
     * @brief 获取Content-Type
     * @return Content-Type值
     */
    NEFORCE_NODISCARD string_view content_type() const;

    /**
     * @brief 检查是否为Keep-Alive连接
     * @return 是Keep-Alive返回true
     */
    NEFORCE_NODISCARD bool is_keep_alive() const;

    /**
     * @brief 获取客户端真实IP
     * @return IP地址
     *
     * 优先从X-Forwarded-For头获取，其次从X-Real-IP头获取。
     * 适用于经过代理的请求。
     */
    NEFORCE_NODISCARD string_view client_ip() const;

    /**
     * @brief 获取User-Agent
     * @return User-Agent值
     */
    NEFORCE_NODISCARD string_view user_agent() const;

    /**
     * @brief 获取Referer
     * @return Referer值
     */
    NEFORCE_NODISCARD string_view referer() const;

    /**
     * @brief 检查是否为AJAX请求
     * @return 是AJAX请求返回true
     */
    NEFORCE_NODISCARD bool is_ajax() const;

    /**
     * @brief 清空请求所有数据
     */
    void clear();

    /**
     * @brief 从字符串解析HTTP请求
     * @param str HTTP请求字符串
     * @return 解析后的请求对象
     * @throws http_exception 请求格式无效时抛出
     */
    NEFORCE_NODISCARD static http_server_request parse(string_view str);

    /**
     * @brief 序列化为HTTP请求字符串
     * @return HTTP请求字符串
     */
    NEFORCE_NODISCARD string to_string() const;
};


/**
 * @struct http_server_response
 * @brief HTTP服务器响应结构
 *
 * 使用示例：
 * @code
 * http_server_response response;
 *
 * // 设置状态
 * response.status = http_status::ok;
 * response.status_message = "OK";
 *
 * // 设置内容
 * response.body = "<html><body>Hello World</body></html>";
 * response.set_content_type(http_content::HTML_TEXT());
 *
 * // 设置Cookie
 * http_cookie cookie;
 * cookie.name = "session";
 * cookie.value = "abc123";
 * cookie.path = "/";
 * cookie.http_only = true;
 * response.cookies.push_back(cookie);
 *
 * // 重定向
 * // response.redirect_url = "https://example.com/new-page";
 *
 * // 序列化响应
 * string response_str = response.to_string();
 * @endcode
 */
struct NEFORCE_API http_server_response : istringify<http_server_response> {
    using body_writer = function<bool(string_view)>;   ///< 流式正文写入器，返回 false 表示停止生成
    using body_producer = function<void(body_writer)>; ///< 流式正文生成器

    string version{"HTTP/1.1"};                  ///< HTTP版本
    http_status status{http_status::not_found};  ///< HTTP状态码
    string status_message;                       ///< 状态消息
    flat_unordered_map<string, string> headers;  ///< 响应头
    vector<http_cookie> cookies;                 ///< 设置的Cookie
    string body;                                 ///< 响应正文
    memory_view<const char> body_ref;            ///< 外部正文视图
    string redirect_url;                         ///< 重定向URL
    string forward_path;                         ///< 转发路径
    flat_unordered_map<string, string> trailers; ///< Trailer头部
    bool chunked_encoding{false};                ///< 是否使用chunked传输编码
    bool suppress_content_length{false};         ///< 是否禁止输出Content-Length
    string raw_response;                         ///< 原始 HTTP 响应
    bool close_after_send{false};                ///< 发送后是否关闭前端连接
    http_push_handler push_callback;             ///< 服务端推送回调，由 HTTP/2 连接注入
    body_producer stream_body;                   ///< 流式正文回调，忽略响应正文数据

    /**
     * @brief 默认构造函数
     *
     * 设置默认 Content-Type 为 text/plain，Connection 为 close。
     */
    http_server_response();

    /**
     * @brief 获取响应头值
     * @param name 头名称
     * @return 头值，不存在返回空字符串
     */
    NEFORCE_NODISCARD string_view header(const string& name) const;

    /**
     * @brief 设置响应头
     * @param name 头名称
     * @param value 头值
     */
    void set_header(const string& name, string value);

    /**
     * @brief 检查响应头是否存在
     * @param name 头名称
     * @return 存在返回 true
     */
    NEFORCE_NODISCARD bool has_header(const string& name) const;

    /**
     * @brief 检查当前状态码是否允许携带响应正文
     * @return 允许携带正文返回 true
     */
    NEFORCE_NODISCARD bool allows_body() const noexcept;

    /**
     * @brief 设置 Content-Type
     * @param value HTTP 内容类型对象
     */
    void set_content_type(http_content value);

    /**
     * @brief 设置 Content-Type
     * @param value 内容类型字符串
     */
    void set_content_type(string value);

    /**
     * @brief 将响应设置为 RFC 9457 Problem Details
     * @param type 问题类型 URI，空字符串按 "about:blank" 输出
     * @param title 简短标题，空字符串按状态码原因短语输出
     * @param detail 详细说明，空字符串时不输出 detail 成员
     * @param instance 问题实例 URI，通常传入请求路径，空字符串时不输出
     * @param status HTTP 状态码，同时写入响应的状态行
     * @param extensions 扩展成员集合，与标准成员同名的键会被忽略
     * @note 设置 Content-Type 为 application/problem+json，并清空已有正文与流式配置
     */
    void set_problem_detail(const string& type, const string& title, const string& detail = {},
                            const string& instance = {}, http_status status = http_status::bad_request,
                            const http_problem_extensions& extensions = {});

    /**
     * @brief 将响应设置为带字段错误数组的 RFC 9457 Problem Details
     * @param type 问题类型 URI，空字符串按 "about:blank" 输出
     * @param title 简短标题，空字符串按状态码原因短语输出
     * @param detail 详细说明，空字符串时不输出 detail 成员
     * @param instance 问题实例 URI，通常传入请求路径
     * @param status HTTP 状态码，同时写入响应的状态行
     * @param errors 字段错误列表，序列化为 errors 扩展数组
     * @param extensions 其他扩展成员集合
     * @note 每个错误对象输出 field 与 reason 成员，code 非空时追加 code 成员
     */
    void set_problem_detail(const string& type, const string& title, const string& detail, const string& instance,
                            http_status status, const vector<http_problem_field_error>& errors,
                            const http_problem_extensions& extensions = {});

    /**
     * @brief 序列化为 HTTP 响应字符串
     * @return HTTP 响应字符串
     * @note 流式正文不会在此处执行，只输出响应头与 chunked 结束块
     */
    NEFORCE_NODISCARD string to_string() const;

    /**
     * @brief 获取实际响应正文视图
     */
    NEFORCE_NODISCARD string_view body_view() const;

    /**
     * @brief 直接引用外部正文，避免拷贝
     * @param view 正文视图，生命周期必须覆盖响应发送
     */
    void set_body_view(string_view view);

    /**
     * @brief 检查是否设置了流式正文回调
     * @return 设置了流式正文回调返回 true
     */
    NEFORCE_NODISCARD bool is_streaming() const noexcept { return static_cast<bool>(stream_body); }

    /**
     * @brief 将响应配置为 Server-Sent Events 流
     * @note 需设置 `stream_body` 才会真正产生流式正文
     */
    void set_sse();

    /**
     * @brief 配置 SSE 流并设置正文生成器
     * @param producer 流式正文生成器，可为空以仅配置响应头
     */
    void set_sse_stream(body_producer producer);

    /**
     * @brief 构建响应头字符串
     */
    NEFORCE_NODISCARD string build_header_string() const;

    /**
     * @brief 发起 HTTP/2 服务端推送
     * @param path 推送资源路径，必须以 '/' 开头
     * @param headers 附加请求头
     * @return 已发起推送返回 true
     */
    bool push(string_view path, const flat_unordered_map<string, string>& headers = {});
};


/**
 * @typedef http_request
 * @brief HTTP请求类型别名
 */
using http_request = http_server_request;

/**
 * @typedef http_response
 * @brief HTTP响应类型别名
 */
using http_response = http_server_response;

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_SERVER_MESSAGE_HPP__
