#ifndef NEFORCE_NETWORK_HTTP_HTTP_CONSTANTS_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_CONSTANTS_HPP__

/**
 * @file http_constants.hpp
 * @brief HTTP协议常量定义
 *
 * 此文件提供了HTTP协议相关的常量定义，包括：
 * - HTTP状态码枚举
 * - HTTP方法定义
 * - 内容类型定义
 * - Cookie名称常量
 * - 协议分隔符
 */

#include "NeForce/core/interface/istringify.hpp"
#include "NeForce/core/time/datetime.hpp"
#include "NeForce/network/util/network_exception.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @defgroup HTTP HTTP
 * @brief HTTP协议及操作
 *
 * 本模块提供 HTTP/1.1 客户端与服务端、HTTP/2 客户端与服务端、
 * WebSocket 客户端与服务端、gRPC、SSE 与流式背压、
 * Cookie/会话、路由、中间件过滤器链、反向代理与 CONNECT 隧道。
 *
 * @section standards 遵循的国际标准
 *
 * **HTTP/1.1 核心协议：**
 * - **IETF RFC 9110**：HTTP Semantics（HTTP 语义）
 *   https://www.rfc-editor.org/rfc/rfc9110.html
 * - **IETF RFC 9112**：HTTP/1.1（消息语法与路由）
 *   https://www.rfc-editor.org/rfc/rfc9112.html
 *
 * **HTTP/2 核心协议：**
 * - **IETF RFC 9113**：HTTP/2（帧层、流、连接管理，替代 RFC 7540）
 *   https://www.rfc-editor.org/rfc/rfc9113.html
 * - **IETF RFC 9114**：HTTP/3
 *   https://www.rfc-editor.org/rfc/rfc9114.html
 * - **IETF RFC 9000**：QUIC v1 传输协议
 *   https://www.rfc-editor.org/rfc/rfc9000.html
 * - **IETF RFC 9204**：QPACK
 *   https://www.rfc-editor.org/rfc/rfc9204.html
 * - **IETF RFC 7541**：HPACK（HTTP/2 头部压缩算法）
 *   https://www.rfc-editor.org/rfc/rfc7541.html
 *
 * **gRPC 与流式：**
 * - **gRPC over HTTP/2**：https://github.com/grpc/grpc/blob/master/doc/PROTOCOL-HTTP2.md
 * - **WHATWG HTML Server-Sent Events**：https://html.spec.whatwg.org/multipage/server-sent-events.html
 *
 * **HTTP 扩展能力：**
 * - **IETF RFC 9110 §8**：内容编码协商（Accept-Encoding / Content-Encoding）
 * - **IETF RFC 9110 §14**：字节范围请求（Range / Content-Range / 206 Partial Content）
 * - **IETF RFC 9110 §9.3.6**：CONNECT 方法（TCP 隧道代理）
 * - **IETF RFC 9111**：HTTP 缓存（Cache-Control / Vary / Age / 条件请求）
 *   https://www.rfc-editor.org/rfc/rfc9111.html
 *
 * **表单与多部分：**
 * - **IETF RFC 7578**：multipart/form-data
 *   https://www.rfc-editor.org/rfc/rfc7578.html
 * - **IETF RFC 2046 §5.1**：multipart 媒体类型与 boundary 语法
 *   https://www.rfc-editor.org/rfc/rfc2046.html
 *
 * **HTTP 状态码与头字段注册：**
 * - **IANA HTTP Status Code Registry**：HTTP 状态码注册表
 *   https://www.iana.org/assignments/http-status-codes/http-status-codes.xhtml
 * - **IANA Message Headers Registry**：HTTP 头字段注册表
 *   https://www.iana.org/assignments/message-headers/message-headers.xhtml
 *
 * **HTTP 认证与安全：**
 * - **IETF RFC 9110 §11**：HTTP 认证框架
 * - **IETF RFC 6797**：HTTP Strict Transport Security (HSTS)
 *   https://www.rfc-editor.org/rfc/rfc6797.html
 * - **CSRF 防护**：Double-Submit Cookie 模式（防御跨站请求伪造攻击）
 * - **Session Fixation 防护**：会话标识符再生（regenerate_id）
 *
 * **TLS / SNI 安全传输：**
 * - **IETF RFC 6066 §3**：Server Name Indication（TLS 扩展）
 *   https://www.rfc-editor.org/rfc/rfc6066.html
 * - **IETF RFC 8446 §4.4.2**：TLS 1.3 中的 SNI 支持
 *   https://www.rfc-editor.org/rfc/rfc8446.html
 *
 * **Cookie 与会话管理：**
 * - **IETF RFC 6265**：HTTP State Management Mechanism（Cookie 规范）
 *   https://www.rfc-editor.org/rfc/rfc6265.html
 * - **IETF RFC 6265 §5.3**：SameSite Cookies（更新于 RFC 6265bis）
 *
 * **CORS 跨域资源共享：**
 * - **W3C Fetch Living Standard**：CORS 协议定义
 *   https://fetch.spec.whatwg.org/#http-cors-protocol
 *
 * **WebSocket 协议：**
 * - **IETF RFC 6455**：The WebSocket Protocol
 *   https://www.rfc-editor.org/rfc/rfc6455.html
 * - **IETF RFC 7692**：WebSocket Per-Message Deflate 扩展（permessage-deflate）
 *   https://www.rfc-editor.org/rfc/rfc7692.html
 *
 * **MIME 类型规范：**
 * - **IANA Media Types Registry**：MIME 类型注册表
 *   https://www.iana.org/assignments/media-types/media-types.xhtml
 * - **IETF RFC 6838**：Media Type Specifications and Registration Procedures
 *   https://www.rfc-editor.org/rfc/rfc6838.html
 *
 * @section http_status_categories HTTP 状态码分类
 * 根据 RFC 9110 §15，HTTP 状态码按百位数字分类：
 *
 * | 类别   | 状态码范围 | 含义           | 典型状态码                           |
 * |--------|------------|----------------|--------------------------------------|
 * | 1xx    | 100 – 199  | 信息响应       | 100 Continue, 101 Switching Protocols|
 * | 2xx    | 200 – 299  | 成功           | 200 OK, 201 Created, 204 No Content  |
 * | 3xx    | 300 – 399  | 重定向         | 301 Moved Permanently, 302 Found, 304 Not Modified |
 * | 4xx    | 400 – 499  | 客户端错误     | 400 Bad Request, 403 Forbidden, 404 Not Found |
 * | 5xx    | 500 – 599  | 服务器错误     | 500 Internal Server Error, 502 Bad Gateway, 503 Service Unavailable |
 *
 * @section http_methods HTTP 请求方法
 * 根据 RFC 9110 §9，本模块支持以下标准 HTTP 方法：
 *
 * | 方法      | RFC 引用  | 语义                   | 幂等性 | 安全性 |
 * |-----------|-----------|------------------------|--------|--------|
 * | GET       | §9.3.1    | 检索资源表示           | 是     | 是     |
 * | POST      | §9.3.3    | 提交数据进行处理       | 否     | 否     |
 * | PUT       | §9.3.4    | 替换或创建资源         | 是     | 否     |
 * | DELETE    | §9.3.5    | 删除资源               | 是     | 否     |
 * | HEAD      | §9.3.2    | 获取 GET 响应的头部    | 是     | 是     |
 * | OPTIONS   | §9.3.7    | 获取服务器支持的方法   | 是     | 是     |
 * | TRACE     | §9.3.8    | 回显请求（调试用）     | 是     | 是     |
 * | CONNECT   | §9.3.6    | 建立隧道（用于代理）   | 否     | 否     |
 * | PATCH     | RFC 5789  | 部分更新资源           | 否     | 否     |
 *
 * @section cookie_attributes Cookie 属性说明
 * 根据 RFC 6265 §4.1，Cookie 支持以下属性：
 *
 * | 属性      | 说明                                                         |
 * |-----------|--------------------------------------------------------------|
 * | Domain    | 指定 Cookie 可用的域名                                       |
 * | Path      | 指定 Cookie 可用的路径前缀                                   |
 * | Expires   | 指定过期时间（绝对时间）                                     |
 * | Max-Age   | 指定有效期（相对秒数），优先级高于 Expires                   |
 * | Secure    | 仅通过 HTTPS 传输                                            |
 * | HttpOnly  | 禁止 JavaScript 访问，缓解 XSS 攻击                          |
 * | SameSite  | 跨站请求策略：Strict（禁止跨站）、Lax（允许顶级导航）、None  |
 *
 * @section cors_headers CORS 响应头
 * 根据 Fetch 标准，CORS 使用以下响应头：
 *
 * | 响应头                                | 说明                         |
 * |---------------------------------------|------------------------------|
 * | Access-Control-Allow-Origin           | 允许访问的源                 |
 * | Access-Control-Allow-Methods          | 允许的 HTTP 方法             |
 * | Access-Control-Allow-Headers          | 允许的请求头                 |
 * | Access-Control-Allow-Credentials      | 是否允许携带凭证（Cookie）   |
 * | Access-Control-Max-Age                | 预检请求结果缓存时间         |
 *
 * @section websocket_protocol WebSocket 协议细节
 * 根据 RFC 6455，WebSocket 协议规范：
 *
 * **握手升级**：
 * - 客户端发送 `Upgrade: websocket` 和 `Connection: Upgrade`
 * - 服务器返回 `101 Switching Protocols`
 * - 使用 `Sec-WebSocket-Key` 和 `Sec-WebSocket-Accept` 验证握手
 *
 * **帧结构**（RFC 6455 §5.2）：
 * | 字段         | 位数 | 说明                                           |
 * |--------------|------|------------------------------------------------|
 * | FIN          | 1    | 是否为消息的最后一帧                           |
 * | RSV1-3       | 3    | 保留位，用于扩展                               |
 * | Opcode       | 4    | Continuation(0)、Text(1)、Binary(2)、Close(8)、Ping(9)、Pong(10) |
 * | MASK         | 1    | 客户端到服务器的帧必须设置掩码                 |
 * | Payload len  | 7/7+16/7+64 | 负载长度                                   |
 * | Masking key  | 0/32 | 掩码密钥（仅客户端帧）                         |
 *
 * **关闭状态码**（RFC 6455 §7.4）：
 * | 状态码 | 名称                      | 说明                           |
 * |--------|---------------------------|--------------------------------|
 * | 1000   | Normal Closure            | 正常关闭                       |
 * | 1001   | Going Away                | 端点离开                      |
 * | 1002   | Protocol Error            | 协议错误                       |
 * | 1003   | Unsupported Data          | 接收到不支持的数据类型         |
 * | 1008   | Policy Violation          | 违反策略                       |
 * | 1009   | Message Too Big           | 消息过大                       |
 * | 1011   | Internal Error            | 服务器内部错误                 |
 *
 * @section http_conformance 当前一致性状态
 *
 * - **h2spec 2.6.0**：TLS ALPN HTTP/2 服务端 146/146 通过。
 * - **nghttp2 客户端**：TLS ALPN、:status、DATA、GOAWAY 互操作通过。
 * - **Autobahn|Testsuite**：1.1.1、2.1 用例通过。
 * - **进程互操作**：curl、Python h2/grpc/websockets 共 13 项通过。
 * - **HTTP/2 防护**：请求体 16 MiB、头块 1 MiB、优先级节点 1024、单连接 RST 1000 次上限。
 * - **HTTP/3/QUIC/QPACK**：QUIC UDP/TLS 1.3/包保护/丢包恢复/迁移、HTTP/3 帧/控制流/请求流、QPACK 静态/动态表与 Huffman。
 *
 * @section implementation_details 实现细节
 * | 特性              | 规范参数                                  |
 * |-------------------|-------------------------------------------|
 * | HTTP 版本         | HTTP/1.1 客户端/服务端；HTTP/2 客户端/服务端（ALPN/h2c；客户端单连接顺序复用） |
 * | HTTP/2 帧层       | DATA / HEADERS / CONTINUATION / SETTINGS / PING / GOAWAY / RST_STREAM / WINDOW_UPDATE / PRIORITY / PUSH_PROMISE |
 * | HTTP/2 客户端     | h2c Upgrade、TLS ALPN、HPACK、流控、trailers、PING/GOAWAY/RST、连接复用 |
 * | HTTP/2 Push/优先级 | 优先级树（依赖/权重/独占/环）、加权公平调度、PUSH_PROMISE、SETTINGS_ENABLE_PUSH |
 * | HPACK 头部压缩    | 静态表 61 项 + 动态表 + Huffman 编码（RFC 7541） |
 * | 头部字段大小写    | 名称大小写不敏感，存储为原始大小写        |
 * | 分块传输编码      | 严格 chunked 状态机，请求侧支持 Trailer   |
 * | 内容协商          | Accept-Encoding q 值排序，gzip/zlib-deflate 响应压缩 |
 * | 字节范围请求      | 单范围 206 与多范围 multipart/byteranges 206，区分非法/不可满足 |
 * | CONNECT 隧道      | 双工 TCP 隧道 + half-close；目标白名单强制；客户端 HTTPS 代理 CONNECT + TLS-in-TLS |
 * | 路由匹配          | 静态路径、路径参数（:id）、通配符（*）优先；显式正则回退 |
 * | 中间件执行顺序    | 预过滤 → 核心过滤 → 路由处理 → 后过滤     |
 * | 会话存储          | 内置内存表（shared_ptr 生命周期）或可插拔 store（内存/Redis） |
 * | Cookie 解析       | 支持 Set-Cookie 和 Cookie 头；Max-Age 优先于 Expires |
 * | 会话标识符        | 默认 JSESSIONID，可配置为 SESSIONID/PHPSESSID 等 |
 * | CSRF 防护         | Double-Submit Cookie 模式，仅验证状态变更方法 |
 * | SNI 多证书        | 基于 TLS SNI 扩展的 hostname → SSL_CTX 映射，支持通配符 |
 * | IO Context        | Linux epoll 边缘触发，min-heap 定时器，单线程异步 I/O |
 * | WebSocket 运行模式 | 默认线程模式（3 线程/会话）；事件驱动模式需显式注入 reactor |
 * | WebSocket 心跳    | 周期性发送 Ping 帧，等待 Pong 响应        |
 * | WebSocket 客户端  | ws/wss、握手接受校验、子协议、MASK、分片、UTF-8、关闭码、ping/pong、deflate |
 * | WebSocket 压缩    | permessage-deflate（RFC 7692），窗口位协商与上下文接管 |
 * | WebSocket 升级    | 通用 Upgrade 分发器，支持自定义协议处理器 |
 * | gRPC              | unary、server-stream、bidi、gzip、grpc-accept-encoding、拦截器、trailers |
 * | SSE/流式          | stream_body/set_sse/sse_event；HTTP/1.1 chunked 与 HTTP/2 DATA、窗口背压 |
 * | HTTP/3 协议       | QUIC UDP/TLS 1.3/包保护/丢包恢复/迁移、QUIC 连接流状态、HTTP/3 帧/控制流/请求流、QPACK 静态/动态表与 Huffman |
 * | HTTP/3 边界       | UDP/丢包恢复/拥塞控制与 QUIC TLS 1.3 |
 * | 外部一致性        | h2spec、nghttp2、Autobahn、curl、Python h2/grpc/websockets |
 *
 * @warning 生产环境中应始终通过 HTTPS 使用 Secure 属性的 Cookie，
 *          并在敏感路由上启用 CSRF 防护。WebSocket 连接应考虑使用 WSS（WebSocket Secure）。
 *
 * @see https://www.rfc-editor.org/rfc/rfc9110.html
 * @see https://www.rfc-editor.org/rfc/rfc9112.html
 * @see https://www.rfc-editor.org/rfc/rfc9113.html
 * @see https://www.rfc-editor.org/rfc/rfc7541.html
 * @see https://github.com/grpc/grpc/blob/master/doc/PROTOCOL-HTTP2.md
 * @see https://html.spec.whatwg.org/multipage/server-sent-events.html
 * @see https://www.rfc-editor.org/rfc/rfc6265.html
 * @see https://www.rfc-editor.org/rfc/rfc6455.html
 * @see https://www.rfc-editor.org/rfc/rfc7692.html
 * @see https://www.rfc-editor.org/rfc/rfc6066.html
 * @see https://fetch.spec.whatwg.org/
 */

/**
 * @enum http_status
 * @brief HTTP状态码枚举
 *
 * 定义了标准的HTTP状态码，按响应类别分组：
 * - 1xx：信息性状态码
 * - 2xx：成功状态码
 * - 3xx：重定向状态码
 * - 4xx：客户端错误状态码
 * - 5xx：服务器错误状态码
 */
enum class http_status : uint16_t {
    /**
     * @brief 0 None
     * 无状态
     */
    none = 0,

    /**
     * @brief 100 Continue
     * 服务器收到请求头，客户端可以继续发送请求体
     */
    continue_ = 100,

    /**
     * @brief 101 Switching Protocols
     * 同意切换协议
     */
    switching_protocols = 101,

    /**
     * @brief 102 Processing
     * WebDAV 请求已收到，正在处理（RFC 2518 §10.1）
     */
    processing = 102,

    /**
     * @brief 103 Early Hints
     * 在最终响应前提供提示头（RFC 8297 §2）
     */
    early_hints = 103,

    /**
     * @brief 200 OK
     * 请求成功
     */
    ok = 200,

    /**
     * @brief 201 Created
     * 请求成功并创建了新资源
     */
    created = 201,

    /**
     * @brief 202 Accepted
     * 请求已接受但尚未处理
     */
    accepted = 202,

    /**
     * @brief 203 Non-Authoritative Information
     * 响应头来自第三方副本，而非源服务器
     *
     * RFC 9110 §15.3.4。
     */
    non_authoritative_information = 203,

    /**
     * @brief 204 No Content
     * 请求成功但无内容返回
     */
    no_content = 204,

    /**
     * @brief 205 Reset Content
     * 请求成功，客户端应重置文档视图
     *
     * RFC 9110 §15.3.6：不得携带响应正文。
     */
    reset_content = 205,

    /**
     * @brief 206 Partial Content
     * 部分请求成功（范围请求）
     */
    partial_content = 206,

    /**
     * @brief 207 Multi-Status
     * WebDAV 多状态响应（RFC 4918 §11.1）
     */
    multi_status = 207,

    /**
     * @brief 208 Already Reported
     * WebDAV 绑定成员已在前序响应中报告（RFC 5842 §7.1）
     */
    already_reported = 208,

    /**
     * @brief 300 Multiple Choices
     * 资源有多个可选择表示
     */
    multiple_choices = 300,

    /**
     * @brief 301 Moved Permanently
     * 资源已永久迁移到新URL
     */
    moved_permanent = 301,

    /**
     * @brief 302 Found
     * 资源临时迁移到新URL
     */
    found = 302,

    /**
     * @brief 303 See Other
     * 重定向到另一个URI获取响应
     */
    see_other = 303,

    /**
     * @brief 304 Not Modified
     * 资源未修改，可使用本地缓存
     */
    not_modified = 304,

    /**
     * @brief 307 Temporary Redirect
     * 临时重定向
     */
    temporary_redirect = 307,

    /**
     * @brief 308 Permanent Redirect
     * 永久重定向
     */
    permanent_redirect = 308,

    /**
     * @brief 400 Bad Request
     * 请求格式错误
     */
    bad_request = 400,

    /**
     * @brief 401 Unauthorized
     * 需要身份验证
     */
    unauthorized = 401,

    /**
     * @brief 402 Payment Required
     * 保留状态码，供支付/配额场景使用（RFC 9110 §15.5.3）
     */
    payment_required = 402,

    /**
     * @brief 403 Forbidden
     * 服务器拒绝请求
     */
    forbidden = 403,

    /**
     * @brief 404 Not Found
     * 请求的资源不存在
     */
    not_found = 404,

    /**
     * @brief 405 Method Not Allowed
     * 请求方法不允许
     */
    method_not_allowed = 405,

    /**
     * @brief 406 Not Acceptable
     * 无法生成匹配Accept头的内容
     */
    not_acceptable = 406,

    /**
     * @brief 407 Proxy Authentication Required
     * 需要通过代理认证
     */
    proxy_auth_required = 407,

    /**
     * @brief 408 Request Timeout
     * 客户端请求超时
     */
    request_timeout = 408,

    /**
     * @brief 409 Conflict
     * 请求与资源当前状态冲突
     */
    conflict = 409,

    /**
     * @brief 410 Gone
     * 资源已永久删除
     */
    gone = 410,

    /**
     * @brief 411 Length Required
     * 请求未指定Content-Length
     */
    length_required = 411,

    /**
     * @brief 412 Precondition Failed
     * 请求先决条件未满足
     */
    precondition_failed = 412,

    /**
     * @brief 415 Unsupported Media Type
     * 不支持的媒体格式
     */
    unsupported_media_type = 415,

    /**
     * @brief 416 Range Not Satisfiable
     * 无法满足Range请求
     */
    range_not_satisfiable = 416,

    /**
     * @brief 417 Expectation Failed
     * 无法满足Expect请求头
     */
    expectation_failed = 417,

    /**
     * @brief 418 I'm a teapot
     * 愚人节 RFC 2324 状态码；IANA 注册表保留
     */
    im_a_teapot = 418,

    /**
     * @brief 421 Misdirected Request
     * 请求被发送到无法处理该请求的服务器（RFC 9110 §15.5.20）
     */
    misdirected_request = 421,

    /**
     * @brief 422 Unprocessable Content
     * 请求格式正确但语义有误
     */
    unprocessable_content = 422,

    /**
     * @brief 424 Failed Dependency
     * 因前序请求失败而无法处理（RFC 4918 §11.4）
     */
    failed_dependency = 424,

    /**
     * @brief 425 Too Early
     * 服务器不愿处理可能被重放的过早请求（RFC 8470 §5.2）
     */
    too_early = 425,

    /**
     * @brief 426 Upgrade Required
     * 需要升级协议
     */
    upgrade_required = 426,

    /**
     * @brief 428 Precondition Required
     * 要求请求携带条件头（RFC 6585 §3）
     */
    precondition_required = 428,

    /**
     * @brief 413 Payload Too Large
     * 请求体过大
     */
    payload_too_large = 413,

    /**
     * @brief 414 URI Too Long
     * 请求URI过长
     */
    uri_too_long = 414,

    /**
     * @brief 429 Too Many Requests
     * 请求次数过多
     */
    too_many_requests = 429,

    /**
     * @brief 431 Request Header Fields Too Large
     * 请求头字段过大
     */
    header_fields_too_large = 431,

    /**
     * @brief 451 Unavailable For Legal Reasons
     * 因法律原因不可用
     */
    unavailable_for_legal_reasons = 451,

    /**
     * @brief 500 Internal Server Error
     * 服务器内部错误
     */
    internal_server_error = 500,

    /**
     * @brief 502 Bad Gateway
     * 上游服务器响应无效
     */
    bad_gateway = 502,

    /**
     * @brief 503 Service Unavailable
     * 服务暂时不可用
     */
    service_unavailable = 503,

    /**
     * @brief 504 Gateway Timeout
     * 上游服务器响应超时
     */
    gateway_timeout = 504,

    /**
     * @brief 501 Not Implemented
     * 服务器不支持该请求功能
     */
    not_implemented = 501,

    /**
     * @brief 505 HTTP Version Not Supported
     * 不支持的HTTP版本
     */
    http_version_not_supported = 505,

    /**
     * @brief 506 Variant Also Negotiates
     * 内容协商配置错误（RFC 2295 §8.1）
     */
    variant_also_negotiates = 506,

    /**
     * @brief 507 Insufficient Storage
     * WebDAV 服务器存储不足（RFC 4918 §11.5）
     */
    insufficient_storage = 507,

    /**
     * @brief 508 Loop Detected
     * WebDAV 处理请求时检测到循环（RFC 5842 §7.2）
     */
    loop_detected = 508,

    /**
     * @brief 510 Not Extended
     * 需要扩展才能满足请求（RFC 2774 §7）
     */
    not_extended = 510,

    /**
     * @brief 511 Network Authentication Required
     * 网络接入认证要求（RFC 6585 §6）
     */
    network_authentication_required = 511
};


NEFORCE_API string http_status_message(http_status status);
NEFORCE_API http_status http_status_from_code(uint16_t code) noexcept;
NEFORCE_NODISCARD NEFORCE_API bool http_iequals(string_view lhs, string_view rhs) noexcept;
NEFORCE_NODISCARD NEFORCE_API bool http_is_token(string_view value) noexcept;
NEFORCE_NODISCARD NEFORCE_API bool http_is_valid_field_value(string_view value) noexcept;
NEFORCE_NODISCARD NEFORCE_API bool http_header_list_contains(string_view list, string_view token) noexcept;
NEFORCE_NODISCARD NEFORCE_API string_view http_trim_ows(string_view value) noexcept;
NEFORCE_NODISCARD NEFORCE_API string_view http_media_type(string_view content_type) noexcept;
NEFORCE_NODISCARD NEFORCE_API bool http_content_type_is(string_view content_type, string_view media_type) noexcept;
NEFORCE_NODISCARD NEFORCE_API string http_format_date(const datetime& value);
NEFORCE_NODISCARD NEFORCE_API bool http_parse_cookie_date(string_view value, datetime& out) noexcept;


/**
 * @struct http_content
 * @brief HTTP内容类型定义
 *
 * 定义了标准的HTTP Content-Type值，并提供类型判断方法。
 */
struct NEFORCE_API http_content : istringify<http_content> {
private:
    string content_{"UNKNOWN"}; ///< 内容类型字符串

public:
    http_content() = default;

    http_content(const http_content&) = default;
    http_content& operator=(const http_content&) = default;
    http_content(http_content&& other) noexcept;
    http_content& operator=(http_content&& other) noexcept;

    explicit http_content(string content);
    http_content& operator=(const string& content);

    ~http_content() = default;

    static const http_content& HTML_TEXT();           ///< text/html
    static const http_content& XML_TEXT();            ///< text/xml
    static const http_content& CSS_TEXT();            ///< text/css
    static const http_content& PLAIN_TEXT();          ///< text/plain
    static const http_content& JSON_APP();            ///< application/json
    static const http_content& FORM_APP();            ///< application/x-www-form-urlencoded
    static const http_content& JPEG_IMG();            ///< image/jpeg
    static const http_content& PNG_IMG();             ///< image/png
    static const http_content& BMP_IMG();             ///< image/bmp
    static const http_content& WEBP_IMG();            ///< image/webp
    static const http_content& HTML_MSG();            ///< message/html
    static const http_content& PROBLEM_JSON();        // application/problem+json
    static const http_content& OCTET_STREAM();        // application/octet-stream
    static const http_content& MULTIPART_FORM_DATA(); // multipart/form-data

    NEFORCE_NODISCARD bool is_html_text() const;
    NEFORCE_NODISCARD bool is_xml_text() const;
    NEFORCE_NODISCARD bool is_css_text() const;
    NEFORCE_NODISCARD bool is_plain_text() const;
    NEFORCE_NODISCARD bool is_json_app() const;
    NEFORCE_NODISCARD bool is_form_app() const;
    NEFORCE_NODISCARD bool is_jpeg_img() const;
    NEFORCE_NODISCARD bool is_png_img() const;
    NEFORCE_NODISCARD bool is_bmp_img() const;
    NEFORCE_NODISCARD bool is_webp_img() const;
    NEFORCE_NODISCARD bool is_html_msg() const;

    NEFORCE_NODISCARD static bool is_html_text(string_view view);
    NEFORCE_NODISCARD static bool is_xml_text(string_view view);
    NEFORCE_NODISCARD static bool is_css_text(string_view view);
    NEFORCE_NODISCARD static bool is_plain_text(string_view view);
    NEFORCE_NODISCARD static bool is_json_app(string_view view);
    NEFORCE_NODISCARD static bool is_form_app(string_view view);
    NEFORCE_NODISCARD static bool is_jpeg_img(string_view view);
    NEFORCE_NODISCARD static bool is_png_img(string_view view);
    NEFORCE_NODISCARD static bool is_bmp_img(string_view view);
    NEFORCE_NODISCARD static bool is_webp_img(string_view view);
    NEFORCE_NODISCARD static bool is_html_msg(string_view view);

    NEFORCE_NODISCARD const string& content() const& noexcept;
    NEFORCE_NODISCARD string content() && noexcept;

    NEFORCE_NODISCARD string to_string() const;
    NEFORCE_NODISCARD http_content with_charset(string charset) const;
};


#ifdef DELETE
#    undef DELETE
#endif

/**
 * @struct http_method
 * @brief HTTP方法定义
 *
 * 定义了标准的HTTP请求方法，支持方法组合操作。
 */
struct NEFORCE_API http_method : istringify<http_method> {
private:
    string method_{"UNKNOWN"}; ///< HTTP方法字符串

public:
    http_method() = default;

    http_method(const http_method&) = default;
    http_method& operator=(const http_method&) = default;
    http_method(http_method&& other) noexcept;
    http_method& operator=(http_method&& other) noexcept;

    explicit http_method(const string& method);
    http_method& operator=(const string& method);
    explicit http_method(string&& method);
    http_method& operator=(string&& method);

    ~http_method() = default;

    static const http_method& GET();     ///< GET方法
    static const http_method& POST();    ///< POST方法
    static const http_method& HEAD();    ///< HEAD方法
    static const http_method& PUT();     ///< PUT方法
    static const http_method& DELETE();  ///< DELETE方法
    static const http_method& OPTIONS(); ///< OPTIONS方法
    static const http_method& TRACE();   ///< TRACE方法
    static const http_method& CONNECT(); ///< CONNECT方法
    static const http_method& PATCH();   ///< PATCH方法
    static const http_method& DEFAULT(); ///< 默认方法

    NEFORCE_NODISCARD const string& method() const& noexcept;
    NEFORCE_NODISCARD string method() && noexcept;

    NEFORCE_NODISCARD http_method operator&(const http_method& rhs) const&;
    NEFORCE_NODISCARD http_method operator&(http_method&& rhs) const&;
    NEFORCE_NODISCARD http_method operator&(const http_method& rhs) &&;
    NEFORCE_NODISCARD http_method operator&(http_method&& rhs) &&;

    NEFORCE_NODISCARD bool is_get() const noexcept;
    NEFORCE_NODISCARD bool is_post() const noexcept;
    NEFORCE_NODISCARD bool is_head() const noexcept;
    NEFORCE_NODISCARD bool is_put() const noexcept;
    NEFORCE_NODISCARD bool is_delete() const noexcept;
    NEFORCE_NODISCARD bool is_options() const noexcept;
    NEFORCE_NODISCARD bool is_trace() const noexcept;
    NEFORCE_NODISCARD bool is_connect() const noexcept;
    NEFORCE_NODISCARD bool is_patch() const noexcept;

    NEFORCE_NODISCARD string to_string() const;
};


/**
 * @struct http_cookie_name
 * @brief HTTP Cookie名称定义
 *
 * 定义了常见的Cookie名称常量，用于会话管理。
 */
struct NEFORCE_API http_cookie_name : istringify<http_cookie_name> {
private:
    string cookie_{"UNKNOWN"}; ///< Cookie名称字符串

public:
    http_cookie_name() = default;

    http_cookie_name(const http_cookie_name&) = default;
    http_cookie_name& operator=(const http_cookie_name&) = default;
    http_cookie_name(http_cookie_name&& other) noexcept;
    http_cookie_name& operator=(http_cookie_name&& other) noexcept;

    explicit http_cookie_name(string cookie);
    http_cookie_name& operator=(const string& cookie);

    ~http_cookie_name() = default;

    static const http_cookie_name& JSESSIONID();   ///< Java/JSP会话ID
    static const http_cookie_name& SESSIONID();    ///< 通用会话ID
    static const http_cookie_name& PHPSESSID();    ///< PHP会话ID
    static const http_cookie_name& ASPSESSIONID(); ///< ASP会话ID

    NEFORCE_NODISCARD string_view cookie_name() const& noexcept;
    NEFORCE_NODISCARD string cookie_name() && noexcept;

    NEFORCE_NODISCARD string to_string() const;
};


struct http_key {
    static constexpr string_view Access_Control_Allow_Credentials() noexcept {
        return "Access-Control-Allow-Credentials";
    }
    static constexpr string_view Access_Control_Allow_Headers() noexcept { return "Access-Control-Allow-Headers"; }
    static constexpr string_view Access_Control_Allow_Methods() noexcept { return "Access-Control-Allow-Methods"; }
    static constexpr string_view Access_Control_Allow_Origin() noexcept { return "Access-Control-Allow-Origin"; }
    static constexpr string_view Access_Control_Expose_Headers() noexcept { return "Access-Control-Expose-Headers"; }
    static constexpr string_view Access_Control_Max_Age() noexcept { return "Access-Control-Max-Age"; }
    static constexpr string_view Access_Control_Request_Headers() noexcept { return "Access-Control-Request-Headers"; }
    static constexpr string_view Access_Control_Request_Method() noexcept { return "Access-Control-Request-Method"; }
    static constexpr string_view Age() noexcept { return "Age"; }
    static constexpr string_view Allow() noexcept { return "Allow"; }
    static constexpr string_view Authorization() noexcept { return "Authorization"; }
    static constexpr string_view Cache_Control() noexcept { return "Cache-Control"; }
    static constexpr string_view Connection() noexcept { return "Connection"; }
    static constexpr string_view Content_Encoding() noexcept { return "Content-Encoding"; }
    static constexpr string_view Content_Length() noexcept { return "Content-Length"; }
    static constexpr string_view Content_Range() noexcept { return "Content-Range"; }
    static constexpr string_view Content_Type() noexcept { return "Content-Type"; }
    static constexpr string_view Cookie() noexcept { return "Cookie"; }
    static constexpr string_view Date() noexcept { return "Date"; }
    static constexpr string_view ETag() noexcept { return "ETag"; }
    static constexpr string_view Expect() noexcept { return "Expect"; }
    static constexpr string_view Expires() noexcept { return "Expires"; }
    static constexpr string_view Forwarded() noexcept { return "Forwarded"; }
    static constexpr string_view Host() noexcept { return "Host"; }
    static constexpr string_view If_Modified_Since() noexcept { return "If-Modified-Since"; }
    static constexpr string_view If_None_Match() noexcept { return "If-None-Match"; }
    static constexpr string_view If_Range() noexcept { return "If-Range"; }
    static constexpr string_view Last_Modified() noexcept { return "Last-Modified"; }
    static constexpr string_view Lax() noexcept { return "Lax"; }
    static constexpr string_view Location() noexcept { return "Location"; }
    static constexpr string_view Origin() noexcept { return "Origin"; }
    static constexpr string_view Proxy_Authenticate() noexcept { return "Proxy-Authenticate"; }
    static constexpr string_view Proxy_Authorization() noexcept { return "Proxy-Authorization"; }
    static constexpr string_view Range() noexcept { return "Range"; }
    static constexpr string_view Retry_After() noexcept { return "Retry-After"; }
    static constexpr string_view Sec_WebSocket_Accept() noexcept { return "Sec-WebSocket-Accept"; }
    static constexpr string_view Sec_WebSocket_Extensions() noexcept { return "Sec-WebSocket-Extensions"; }
    static constexpr string_view Sec_WebSocket_Key() noexcept { return "Sec-WebSocket-Key"; }
    static constexpr string_view Sec_WebSocket_Protocol() noexcept { return "Sec-WebSocket-Protocol"; }
    static constexpr string_view Sec_WebSocket_Version() noexcept { return "Sec-WebSocket-Version"; }
    static constexpr string_view Server() noexcept { return "Server"; }
    static constexpr string_view Set_Cookie() noexcept { return "Set-Cookie"; }
    static constexpr string_view Strict() noexcept { return "Strict"; }
    static constexpr string_view TE() noexcept { return "TE"; }
    static constexpr string_view Trailer() noexcept { return "Trailer"; }
    static constexpr string_view Transfer_Encoding() noexcept { return "Transfer-Encoding"; }
    static constexpr string_view Upgrade() noexcept { return "Upgrade"; }
    static constexpr string_view User_Agent() noexcept { return "User-Agent"; }
    static constexpr string_view Vary() noexcept { return "Vary"; }
    static constexpr string_view Via() noexcept { return "Via"; }
    static constexpr string_view WWW_Authenticate() noexcept { return "WWW-Authenticate"; }
    static constexpr string_view X_Forwarded_For() noexcept { return "X-Forwarded-For"; }
    static constexpr string_view X_Forwarded_Host() noexcept { return "X-Forwarded-Host"; }
    static constexpr string_view X_Forwarded_Proto() noexcept { return "X-Forwarded-Proto"; }
    static constexpr string_view X_Real_IP() noexcept { return "X-Real-IP"; }

    static constexpr string_view Strict_Transport_Security() noexcept { return "Strict-Transport-Security"; }
    static constexpr string_view X_Frame_Options() noexcept { return "X-Frame-Options"; }
    static constexpr string_view X_Content_Type_Options() noexcept { return "X-Content-Type-Options"; }
    static constexpr string_view Content_Security_Policy() noexcept { return "Content-Security-Policy"; }
    static constexpr string_view X_XSS_Protection() noexcept { return "X-XSS-Protection"; }
    static constexpr string_view Referrer_Policy() noexcept { return "Referrer-Policy"; }
    static constexpr string_view Permissions_Policy() noexcept { return "Permissions-Policy"; }
};

/** @} */ // Http

NEFORCE_END_HTTP__


/**
 * @addtogroup ErrorCode 错误码
 * @{
 */

/**
 * @class http_error_category
 * @brief HTTP错误类别
 *
 * 将HTTP错误码映射为可读的错误描述信息。
 */
class NEFORCE_API http_error_category final : public error_category {
public:
    /**
     * @brief 获取错误类别名称
     */
    NEFORCE_NODISCARD const char* name() const noexcept override { return "http"; }

    /**
     * @brief 获取错误码对应的描述信息
     * @param ev HTTP错误码
     * @return 错误描述字符串
     */
    NEFORCE_NODISCARD string message(int32_t ev) const override;
};

/**
 * @brief 获取HTTP错误类别单例
 * @return HTTP错误类别引用
 */
NEFORCE_API const error_category& http_category() noexcept;

/** @} */ // ErrorCode

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct http_exception
 * @extends network_exception
 * @brief HTTP操作异常
 */
struct NEFORCE_API http_exception final : network_exception {
    explicit http_exception(const char* info = "HTTP Operation Failed.") noexcept :
    network_exception(info, error_code(static_cast<int>(http::http_status::none), http_category())) {}

    explicit http_exception(const string& info) noexcept :
    network_exception(info, error_code(static_cast<int>(http::http_status::none), http_category())) {}

    explicit http_exception(const char* info, const http::http_status code) noexcept :
    network_exception(info, error_code(static_cast<int>(code), http_category())) {}

    explicit http_exception(const error_code err) :
    network_exception(err) {}
    explicit http_exception(const exception& e) :
    network_exception(e) {}

    ~http_exception() override = default;

    NEFORCE_NODISCARD const char* type() const noexcept override { return "http_exception"; }
    NEFORCE_NODISCARD exception* clone() const override { return new http_exception(*this); }
    NEFORCE_NORETURN void rethrow() const override { throw *this; }
};

/** @} */ // Exceptions

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_CONSTANTS_HPP__
