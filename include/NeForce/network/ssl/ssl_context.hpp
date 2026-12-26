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
    NO_SSLv2 = 0x0,                                                     ///< 禁用 SSLv2
    NO_SSLv3 = static_cast<uint64_t>(1) << static_cast<uint64_t>(25),   ///< 禁用 SSLv3
    NO_TLSv1 = static_cast<uint64_t>(1) << static_cast<uint64_t>(26),   ///< 禁用 TLSv1.0
    NO_TLSv1_1 = static_cast<uint64_t>(1) << static_cast<uint64_t>(28), ///< 禁用 TLSv1.1
    NO_TLSv1_2 = static_cast<uint64_t>(1) << static_cast<uint64_t>(27), ///< 禁用 TLSv1.2
    NO_TLSv1_3 = static_cast<uint64_t>(1) << static_cast<uint64_t>(29)  ///< 禁用 TLSv1.3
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
     * @throws value_exception 同时禁用 TLS 1.2 与 1.3 或包含未知选项位时抛出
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
     * @throws value_exception 非空响应无法通过严格解析或超出可编码长度时抛出
     * @note 仅 TLS 1.2/1.3 握手使用
     */
    void set_ocsp_stapling_responses(const vector<byte_vector>& responses);

    /**
     * @brief 设置叶子证书的 OCSP stapling 响应
     * @param der DER 编码的 OCSPResponse，为空表示清除所有 stapling 响应
     * @throws ssl_exception SSL 上下文为空时抛出
     * @throws value_exception 响应无法通过严格解析或超出可编码长度时抛出
     */
    void set_ocsp_response(const_byte_view der);

    /**
     * @brief 启用客户端请求 OCSP stapling
     * @param enable 是否启用，默认启用
     * @throws ssl_exception SSL 上下文为空时抛出
     * @note 默认关闭，开启后在 TLS 1.2/1.3 ClientHello 中携带 status_request 扩展
     */
    void enable_ocsp_stapling(bool enable = true);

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
     * @brief 启用会话缓存/票据复用
     * @param enable 是否启用
     * @throws ssl_exception SSL 上下文为空时抛出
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
