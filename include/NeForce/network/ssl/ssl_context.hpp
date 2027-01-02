#ifndef NEFORCE_NETWORK_SSL_SSL_CONTEXT_HPP__
#define NEFORCE_NETWORK_SSL_SSL_CONTEXT_HPP__

/**
 * @file ssl_context.hpp
 * @brief SSL/TLS 上下文管理
 *
 * 此文件提供了 SSL/TLS 上下文的封装类，用于管理 SSL 连接的配置和状态。
 */

#include "NeForce/core/file/path.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/time/duration.hpp"
#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/core/utility/none.hpp"
#include "NeForce/network/ssl/ssl_exception.hpp"
#include "NeForce/network/ssl/tls/tls_types.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup SSL SSL/TLS
 * @brief SSL/TLS 相关组件
 * @{
 */

/**
 * @brief SSL/TLS 对等方证书验证标志
 * @note post_handshake 未实现
 */
enum class ssl_verify : byte_t {
    none = 0x00,                 ///< 不验证对等方证书
    peer = 0x01,                 ///< 验证对等方证书
    fail_if_no_peer_cert = 0x02, ///< 对等方无证书时失败
    client_once = 0x04,          ///< 客户端证书仅请求一次
    post_handshake = 0x08,       ///< 握手后验证
};

constexpr ssl_verify operator|(ssl_verify lhs, ssl_verify rhs) noexcept {
    return static_cast<ssl_verify>(static_cast<byte_t>(lhs) | static_cast<byte_t>(rhs));
}
constexpr ssl_verify operator&(ssl_verify lhs, ssl_verify rhs) noexcept {
    return static_cast<ssl_verify>(static_cast<byte_t>(lhs) & static_cast<byte_t>(rhs));
}

constexpr ssl_verify operator~(ssl_verify value) noexcept {
    return static_cast<ssl_verify>(~static_cast<uint64_t>(value));
}


/**
 * @brief SSL/TLS 选项
 */
enum class ssl_option : uint64_t {
    none = 0,
    no_ssl_2 = 0x01ULL,   ///< 从当前版本范围中禁用 SSL 2，已被生产弃用
    no_ssl_3 = 0x02ULL,   ///< 从当前版本范围中禁用 SSL 3，已被生产弃用
    no_tls_1 = 0x04ULL,   ///< 从当前版本范围中禁用 TLS 1.0，已被生产弃用
    no_tls_1_1 = 0x08ULL, ///< 从当前版本范围中禁用 TLS 1.2，已被生产弃用
    no_tls_1_2 = 0x10ULL, ///< 从当前版本范围中禁用 TLS 1.2
    no_tls_1_3 = 0x20ULL  ///< 从当前版本范围中禁用 TLS 1.3
};

constexpr ssl_option operator|(ssl_option lhs, ssl_option rhs) noexcept {
    return static_cast<ssl_option>(static_cast<uint64_t>(lhs) | static_cast<uint64_t>(rhs));
}
constexpr ssl_option operator&(ssl_option lhs, ssl_option rhs) noexcept {
    return static_cast<ssl_option>(static_cast<uint64_t>(lhs) & static_cast<uint64_t>(rhs));
}

constexpr ssl_option operator~(ssl_option value) noexcept {
    return static_cast<ssl_option>(~static_cast<uint64_t>(value));
}


/**
 * @enum ssl_method
 * @brief SSL/TLS 方法类型
 */
enum class ssl_method {
    tls_server,  ///< TLS 服务器端
    tls_client,  ///< TLS 客户端端
    dtls_server, ///< DTLS 服务器端
    dtls_client  ///< DTLS 客户端端
};

/**
 * @brief TLS 1.2 短连接加速的会话寿命上限
 */
NEFORCE_INLINE17 constexpr seconds tls12_short_connection_session_lifetime_cap{300};


/**
 * @class ssl_context
 * @brief SSL/TLS 上下文管理类
 *
 * 主要功能：
 * - 证书和私钥加载
 * - CA证书验证配置
 * - 密码套件和协议版本设置
 * - ALPN 支持
 * - 会话缓存和超时配置
 *
 * TLS 1.3 PSK 恢复不会重新发送或重新验证轮换后的服务器证书。
 *
 * 在同一 ssl_context 上重新加载服务端证书不会使已签发的会话票据失效，
 * 需要换证后强制完整握手时必须重建 ssl_context 生成新的票据密钥。
 *
 * 本版本不提供在线轮换 ticket key 或清空旧票据的公开 API。
 */
class NEFORCE_API ssl_context {
private:
    struct tls_context_config;
    class tls_connection;
    class dtls_connection;
    class dtls_interface;
    class dtls13_connection;

    shared_ptr<tls_context_config> config_; ///< TLS 上下文
    ssl_method method_;                     ///< 记录创建时使用的方法
    bool cert_loaded_{false};               ///< 证书是否已加载

    friend class ssl_stream;

    ssl_context(ssl_method method, none_t /*none*/);

public:
    /**
     * @brief 构造函数
     * @param method SSL/TLS 方法类型
     * @throws ssl_exception SSL 上下文创建失败时抛出
     *
     * 创建 SSL 上下文并设置：
     * - 禁用 SSLv2/SSLv3
     * - 设置默认密码套件
     * - 客户端方法加载系统默认 CA 验证路径
     *
     * @note 客户端上下文默认信任系统根证书，服务端上下文不会自动信任系统根
     */
    explicit ssl_context(ssl_method method = ssl_method::tls_server);

    ~ssl_context();

    ssl_context(const ssl_context&) = delete;
    ssl_context& operator=(const ssl_context&) = delete;
    ssl_context(ssl_context&& other) noexcept;
    ssl_context& operator=(ssl_context&& other) noexcept;

    /**
     * @brief 共享底层 TLS 配置的副本
     * @return 共享同一配置的上下文
     */
    NEFORCE_NODISCARD ssl_context share() const;

    /**
     * @brief 克隆当前 SSL 上下文
     * @return 新的 ssl_context 实例
     * @throws ssl_exception 克隆失败时抛出
     * @note 克隆的上下文与原上下文共享同一底层 TLS 配置
     */
    NEFORCE_NODISCARD ssl_context clone() const;

    /**
     * @brief 克隆为共享指针
     * @return 克隆的上下文共享指针
     * @throws ssl_exception 克隆失败时抛出
     */
    NEFORCE_NODISCARD shared_ptr<ssl_context> clone_shared() const;

    /**
     * @brief 加载 PEM 证书和私钥
     * @param cert_file PEM 证书文件路径
     * @param key_file PEM 私钥文件路径
     * @return 加载成功返回 true
     */
    bool load_certificate(const path& cert_file, const path& key_file);

    /**
     * @brief 加载 PEM 证书和私钥
     * @param cert_file 证书文件路径
     * @param key_file 私钥文件路径
     * @return 加载成功返回 true
     */
    bool load_certificate(const string& cert_file, const string& key_file);

    /**
     * @brief 加载 PEM 证书和私钥
     * @param cert_pem PEM 证书数据
     * @param key_pem PEM 私钥数据
     * @throws ssl_exception SSL上下文为空或解析、设置失败时抛出
     * @throws value_exception 证书或密钥数据为空时抛出
     */
    void load_certificate_memory(const string& cert_pem, const string& key_pem);

    /**
     * @brief 加载主服务端证书或追加备用服务端证书
     * @param cert_file PEM 证书链文件路径
     * @param key_file PEM 私钥文件路径
     * @return 文件打开成功返回 true，任一文件打开失败返回 false
     * @throws value_exception 证书或密钥数据为空时抛出
     * @throws ssl_exception 上下文无效或 PEM 解析失败时抛出
     * @note 已加载主证书时作为备用凭据追加
     */
    bool add_certificate(const path& cert_file, const path& key_file);

    /**
     * @brief 加载主服务端证书或追加备用服务端证书
     * @param cert_file 证书链文件路径
     * @param key_file 私钥文件路径
     * @return 文件打开成功返回 true，任一文件打开失败返回 false
     * @throws value_exception 证书或密钥数据为空时抛出
     * @throws ssl_exception 上下文无效或 PEM 解析失败时抛出
     * @note 已加载主证书时作为备用凭据追加
     */
    bool add_certificate(const string& cert_file, const string& key_file);

    /**
     * @brief 从 PEM 内存加载主服务端证书或追加备用服务端证书
     * @param cert_pem PEM 证书链数据
     * @param key_pem PEM 私钥数据
     * @throws value_exception 证书或密钥数据为空时抛出
     * @throws ssl_exception 上下文无效或 PEM 解析失败时抛出
     * @note 已加载主证书时作为备用凭据追加
     */
    void add_certificate_memory(const string& cert_pem, const string& key_pem);

    /**
     * @brief 加载 CA 证书用于验证
     * @param ca_file CA 证书文件路径
     * @param ca_path CA 证书目录路径
     * @return 加载成功返回 true
     */
    bool load_verify_locations(const path& ca_file, const path& ca_path = path());

    /**
     * @brief 设置 SSL 选项
     * @param options SSL 标志位组合
     * @throws ssl_exception SSL 上下文为空时抛出
     * @throws value_exception 包含未知选项位或选项会禁用当前版本范围中的全部协议时抛出
     */
    void set_options(ssl_option options);

    /**
     * @brief 设置验证模式
     * @param mode SSL 模式
     * @throws ssl_exception SSL 上下文为空时抛出
     * @throws value_exception 指定 post_handshake 或包含未知标志位时抛出
     */
    void set_verify_mode(ssl_verify mode);

    /**
     * @brief 要求客户端提供证书
     * @throws ssl_exception SSL 上下文为空时抛出
     */
    void require_client_certificate();

    /**
     * @brief 设置密码套件列表
     * @param ciphers SSL 密码套件字符串
     * @throws ssl_exception SSL上下文为空或设置失败时抛出
     *
     * 格式如 "ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-AES256-GCM-SHA384"
     */
    void set_cipher_list(const string& ciphers);

    /**
     * @brief 设置密钥交换组列表
     * @param groups 组名称列表，按优先级排列
     * @throws ssl_exception 上下文为空或设置失败时抛出
     * @throws value_exception 组列表为空时抛出
     * @note 默认只启用 X25519
     */
    void set_groups(const vector<string>& groups);

    /**
     * @brief 设置密码套件列表
     * @param ciphersuites TLS 1.3 密码套件字符串
     * @throws ssl_exception SSL 上下文为空或设置失败时抛出
     *
     * 格式如 "TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256"
     */
    void set_ciphersuites(const string& ciphersuites);

    /**
     * @brief 设置服务端 OCSP stapling 响应列表
     * @param responses 按证书链索引排列的 DER 编码 OCSPResponse，索引 0 为叶子证书，空的 byte_vector 表示该索引不发送 stapling
     * @throws ssl_exception SSL 上下文为空时抛出
     * @throws value_exception 非空响应无法通过严格解析、超出可编码长度、与已加载证书不匹配或当前无效时抛出
     * @note 仅 TLS 1.2/1.3 握手使用
     *
     * 加载证书后设置响应会校验其匹配证书链索引与有效期，握手时还会再次校验。
     * 证书带 must-staple 时必须提供叶子有效响应。
     */
    void set_ocsp_stapling_responses(const vector<byte_vector>& responses);

    /**
     * @brief 设置叶子证书的 OCSP stapling 响应
     * @param der DER 编码的 OCSPResponse，为空表示清除所有 stapling 响应
     * @throws ssl_exception SSL 上下文为空时抛出
     * @throws value_exception 响应无法通过严格解析、超出可编码长度、与已加载证书不匹配或当前无效时抛出
     */
    void set_ocsp_response(const_byte_view der);

    /**
     * @brief 启用客户端请求 OCSP stapling
     * @param enable 是否启用，默认启用
     * @throws ssl_exception SSL 上下文为空时抛出
     * @note 默认关闭，开启后在 TLS 1.2/1.3 ClientHello 中携带 status_request 扩展
     * @warning 服务端证书带 must-staple 时客户端必须启用 OCSP stapling 请求并收到有效响应，否则握手失败
     */
    void enable_ocsp_stapling(bool enable = true);

    /**
     * @brief 要求客户端必须收到有效的 OCSP stapling 响应
     * @param require 是否强制要求，默认启用
     * @throws ssl_exception SSL 上下文为空时抛出
     * @throws value_exception DTLS 上下文不支持 OCSP stapling 时抛出
     * @note 启用时会同时开启 OCSP stapling 请求，恢复会话无法提供新的 stapled 响应时回退完整握手
     */
    void require_ocsp_stapling(bool require = true);

    /**
     * @brief 设置证书吊销校验策略
     * @param policy 吊销校验策略
     * @throws ssl_exception SSL 上下文为空时抛出
     *
     * 非信任锚叶子证书必须具备有效的吊销信息，显式加入验证信任库的自签名信任锚按标准信任锚语义豁免叶子吊销证明要求。可显式降级。
     */
    void set_revocation_policy(ssl_revocation_policy policy);

    /**
     * @brief 获取当前证书吊销校验策略
     */
    NEFORCE_NODISCARD ssl_revocation_policy revocation_policy() const noexcept;

    /**
     * @brief 加载 CRL 文件到验证信任库
     * @param crl_file CRL 文件路径，支持 PEM 与 DER
     * @return 至少加载一个 CRL 时返回 true
     */
    bool load_crl_file(const path& crl_file);

    /**
     * @brief 加载 OCSP 响应文件到验证信任库
     * @param response_file OCSP 响应文件路径，支持 PEM 与 DER
     * @return 成功解析至少一个响应时返回 true
     */
    bool load_ocsp_response_file(const path& response_file);

    /**
     * @brief 加载 DER 编码的 CRL 到验证信任库
     * @param der CRL DER 字节
     * @return 成功解析并加载时返回 true
     */
    bool load_crl_data(const_byte_view der);

    /**
     * @brief 加载 DER 编码的 OCSP 响应到验证信任库
     * @param der OCSP 响应 DER 字节
     * @return 成功解析并加载时返回 true
     */
    bool load_ocsp_response_data(const_byte_view der);

    /**
     * @brief 获取已加载的 CRL 数量
     */
    NEFORCE_NODISCARD size_t crl_count() const noexcept;

    /**
     * @brief 获取已加载到验证信任库的 OCSP 响应数量
     */
    NEFORCE_NODISCARD size_t ocsp_response_count() const noexcept;

    /**
     * @brief 设置安全的默认选项
     * @throws ssl_exception SSL上下文为空时抛出
     *
     * 配置推荐的现代安全选项：
     * - 禁用 SSLv2/SSLv3/TLSv1/TLSv1.1
     * - 优先使用服务器密码套件
     * - 禁用压缩
     * - 设置最小 TLS 版本为 1.2
     * - 设置安全的密码套件列表
     */
    void set_default_options();

    /**
     * @brief 设置会话缓存大小
     * @param size 缓存大小
     * @throws ssl_exception SSL 上下文为空时抛出
     */
    void set_session_cache_size(byte_size size);

    /**
     * @brief 设置 0-RTT 重放保护的容量
     * @param capacity 可同时跟踪的 0-RTT 票据数量，0 表示拒绝新的 0-RTT
     * @throws ssl_exception SSL 上下文为空时抛出
     *
     * 容量满时拒绝新的 0-RTT 并回退到 1-RTT，不会淘汰仍然有效的重放记录。
     *
     * 重放表与票据密钥属于底层共享配置，clone()/share() 之间共享，不同上下文、重启后的进程及其他节点之间不共享。
     * 票据密钥默认随机生成，因此进程重启后旧票据不能恢复。
     * 多节点部署只能由接受该票据的节点处理 0-RTT，否则客户端回退到 1-RTT。
     * 重放记录按票据有效期清理，不会因会话缓存淘汰而提前删除。
     */
    void set_early_data_replay_capacity(size_t capacity);

    /**
     * @brief 获取 0-RTT 重放保护容量
     */
    NEFORCE_NODISCARD size_t early_data_replay_capacity() const noexcept;

    /**
     * @brief 启用 DTLS 1.3 0-RTT early data
     * @param enable 是否启用，默认禁用
     * @throws ssl_exception SSL 上下文为空时抛出
     * @note 0-RTT 只能用于应用层已明确授权且可安全重放的幂等协议 profile，服务端未启用时拒绝 0-RTT 并回退到 1-RTT 握手
     */
    void enable_early_data(bool enable = true);

    /**
     * @brief 查询是否启用 DTLS 1.3 0-RTT early data
     */
    NEFORCE_NODISCARD bool early_data_enabled() const noexcept;

    /**
     * @brief 启用会话缓存/票据复用
     * @param enable 是否启用
     * @throws ssl_exception SSL 上下文为空时抛出
     * @note 关闭后不再接受或签发可复用票据，也不会提供 PSK/0-RTT，已建立的连接不受影响
     */
    void enable_session_reuse(bool enable);

    /**
     * @brief 启用/关闭 TLS 1.2 复用短连接加速
     * @param enable 是否启用，默认启用
     * @throws ssl_exception SSL 上下文为空时抛出
     * @throws value_exception 启用时用于 DTLS 上下文、当前版本范围不包含 TLS 1.2 或未开启会话复用时抛出
     * @warning 恢复连接不具备每连接前向安全，仅允许白名单/内部服务或已完成安全评审并接受安全降级的业务显式启用
     */
    void enable_tls12_short_connection_acceleration(bool enable = true);

    /**
     * @brief 设置会话超时时间
     * @param timeout 超时时间
     * @throws ssl_exception SSL 上下文为空时抛出
     */
    void set_timeout(seconds timeout);

    /**
     * @brief 设置 ALPN 协议列表
     * @param protocols 协议名称列表
     * @throws ssl_exception SSL上下文为空或设置失败时抛出
     * @throws value_exception 协议名称长度无效时抛出
     */
    void set_alpn_protos(const vector<string>& protocols);

    /**
     * @brief 设置最小 TLS 版本
     * @param version 最小版本，仅支持 TLS 1.2/1.3
     * @throws value_exception 版本非法或与最大版本冲突时抛出
     * @throws ssl_exception 上下文无效时抛出
     */
    void set_min_version(tls_version version);

    /**
     * @brief 设置最大 TLS 版本
     * @param version 最大版本，仅支持 TLS 1.2/1.3
     * @throws value_exception 版本非法或与最小版本冲突时抛出
     * @throws ssl_exception 上下文无效时抛出
     */
    void set_max_version(tls_version version);

    /**
     * @brief 设置证书链深度上限
     * @param depth 最大中间证书数量，0 表示只接受信任锚直接签发的叶证书
     * @throws ssl_exception 上下文无效时抛出
     */
    void set_verify_depth(size_t depth);

    /**
     * @brief 获取最小 TLS 版本
     */
    NEFORCE_NODISCARD tls_version min_version() const noexcept;

    /**
     * @brief 获取最大 TLS 版本
     */
    NEFORCE_NODISCARD tls_version max_version() const noexcept;

    /**
     * @brief 获取内部 TLS 配置句柄
     * @return 内部配置指针
     */
    NEFORCE_NODISCARD void* native_handle() const noexcept;

    /**
     * @brief 布尔转换运算符
     * @return 上下文有效返回 true
     */
    explicit operator bool() const noexcept;

    /**
     * @brief 检查上下文是否有效
     * @return 有效返回 true
     */
    NEFORCE_NODISCARD bool is_valid() const noexcept;

    /**
     * @brief 检查是否已加载证书
     * @return 已加载证书返回 true
     */
    NEFORCE_NODISCARD bool has_certificate() const noexcept;

    /**
     * @brief 获取信任库中受信任 CA 证书数量
     * @return 受信任 CA 证书数量，上下文无效时返回 0
     * @note 客户端上下文构造时默认加载系统信任库；服务端上下文默认不加载系统根
     */
    NEFORCE_NODISCARD size_t trust_store_size() const noexcept;

    /**
     * @brief 重置上下文
     * @param ctx 被本上下文接管的内部配置句柄
     */
    void reset(void* ctx = nullptr) noexcept;
};

/** @} */ // SSL/TLS

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SSL_SSL_CONTEXT_HPP__
