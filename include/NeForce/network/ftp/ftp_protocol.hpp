#ifndef NEFORCE_NETWORK_FTP_FTP_PROTOCOL_HPP__
#define NEFORCE_NETWORK_FTP_FTP_PROTOCOL_HPP__

/**
 * @file ftp_protocol.hpp
 * @brief FTP 协议公共类型、回复码与命令解析
 *
 * 提供 RFC 959 控制连接所需的回复码分类、回复行解析、命令解析、路径引用处理与 NETASCII 行尾转换。
 */

#include "NeForce/network/ftp/ftp_constants.hpp"
#include "NeForce/network/util/network_exception.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct ftp_exception
 * @brief FTP 操作异常类
 */
NEFORCE_ERROR_BUILD_NETWORK_CLASS(ftp_exception, "FTP Operation Failed.")

/** @} */ // Exceptions

NEFORCE_BEGIN_FTP__

/**
 * @addtogroup FTP FTP
 * @{
 */

/**
 * @brief 回复码是否在 RFC 959 定义的范围
 * @param code 三位回复码
 * @return 合法返回 true
 */
NEFORCE_NODISCARD NEFORCE_API bool is_valid_reply_code(int code) noexcept;

/**
 * @brief 是否为肯定预备回复（1xx）
 * @param code 回复码
 * @return 1xx 返回 true
 */
NEFORCE_NODISCARD NEFORCE_API bool is_positive_preliminary(int code) noexcept;

/**
 * @brief 是否为肯定完成回复（2xx）
 * @param code 回复码
 * @return 2xx 返回 true
 */
NEFORCE_NODISCARD NEFORCE_API bool is_positive_completion(int code) noexcept;

/**
 * @brief 是否为中间回复（3xx）
 * @param code 回复码
 * @return 3xx 返回 true
 */
NEFORCE_NODISCARD NEFORCE_API bool is_intermediate(int code) noexcept;

/**
 * @brief 是否为暂时否定回复（4xx）
 * @param code 回复码
 * @return 4xx 返回 true
 */
NEFORCE_NODISCARD NEFORCE_API bool is_transient_negative(int code) noexcept;

/**
 * @brief 是否为永久否定回复（5xx）
 * @param code 回复码
 * @return 5xx 返回 true
 */
NEFORCE_NODISCARD NEFORCE_API bool is_permanent_negative(int code) noexcept;


/**
 * @struct ftp_response
 * @brief FTP 控制连接回复
 */
struct NEFORCE_API ftp_response {
    int code{0};    ///< 三位回复码
    string message; ///< 回复文本，多行回复以 LF 连接

    /**
     * @brief 是否为成功回复（2xx/3xx）
     * @return 2xx/3xx 返回 true
     */
    NEFORCE_NODISCARD bool is_success() const noexcept { return code >= 200 && code < 400; }

    /**
     * @brief 是否为肯定预备回复（1xx）
     * @return 1xx 返回 true
     */
    NEFORCE_NODISCARD bool is_positive_preliminary() const noexcept { return code >= 100 && code < 200; }

    /**
     * @brief 是否为肯定完成回复（2xx）
     * @return 2xx 返回 true
     */
    NEFORCE_NODISCARD bool is_positive_completion() const noexcept { return code >= 200 && code < 300; }

    /**
     * @brief 是否为中间回复（3xx）
     * @return 3xx 返回 true
     */
    NEFORCE_NODISCARD bool is_intermediate() const noexcept { return code >= 300 && code < 400; }

    /**
     * @brief 是否为暂时否定回复（4xx）
     * @return 4xx 返回 true
     */
    NEFORCE_NODISCARD bool is_transient_negative() const noexcept { return code >= 400 && code < 500; }

    /**
     * @brief 是否为永久否定回复（5xx）
     * @return 5xx 返回 true
     */
    NEFORCE_NODISCARD bool is_permanent_negative() const noexcept { return code >= 500 && code < 600; }
};

/**
 * @class ftp_response_parser
 * @brief 解析 FTP 回复行
 */
class NEFORCE_API ftp_response_parser {
public:
    /**
     * @brief 构造解析器
     * @param max_lines 单条回复允许的最大行数
     */
    explicit ftp_response_parser(size_t max_lines = 128) noexcept;

    /**
     * @brief 喂入一行回复文本
     * @param line 不含 CRLF 的一行
     * @return 回复完整时返回 true
     * @throws ftp_exception 回复格式非法或超过行数上限时抛出
     */
    bool feed_line(string_view line);

    /**
     * @brief 当前解析结果
     * @return 回复对象，未完成时 message 为已累积内容
     */
    NEFORCE_NODISCARD const ftp_response& response() const noexcept;

    /**
     * @brief 回复是否已完整
     * @return 完整返回 true
     */
    NEFORCE_NODISCARD bool complete() const noexcept;

private:
    ftp_response response_;
    int expected_code_{0};
    bool in_multiline_{false};
    bool complete_{false};
    size_t lines_{0};
    size_t max_lines_{128};
};

/**
 * @struct ftp_tls_info
 * @brief 控制连接与数据连接 TLS 状态快照
 */
struct NEFORCE_API ftp_tls_info {
    bool active{false};              ///< 控制连接是否已启用 TLS
    string cipher_name;              ///< 控制连接密码套件
    string tls_version;              ///< 控制连接 TLS 版本
    bool peer_verified{false};       ///< 控制连接对等方证书是否验证通过
    bool data_channel{false};        ///< 数据连接是否启用 TLS
    bool data_session_reused{false}; ///< 最近一次数据连接是否复用控制连接会话
};

/**
 * @struct ftp_command
 * @brief FTP 控制命令
 */
struct NEFORCE_API ftp_command {
    string name;     ///< 命令动词
    string argument; ///< 空格后的参数

    /**
     * @brief 解析一行命令
     * @param line 不含 CRLF 的一行
     * @return 解析后的命令
     * @throws ftp_exception 命令为空、动词过长或包含非法字符时抛出
     */
    NEFORCE_NODISCARD static ftp_command parse(string_view line);

    /**
     * @brief 序列化为命令行
     * @return 含 CRLF 的命令行
     */
    NEFORCE_NODISCARD string to_string() const;

    /**
     * @brief 大小写无关地比较命令动词
     * @param command 待比较的动词
     * @return 相同返回 true
     */
    NEFORCE_NODISCARD bool is(string_view command) const noexcept;
};


/**
 * @brief 校验 UTF-8 字节序列
 * @param text 待校验文本
 * @return 合法返回 true
 */
NEFORCE_NODISCARD NEFORCE_API bool is_valid_utf8(string_view text) noexcept;

/**
 * @brief 解析 PWD/257 回复中的带引号路径
 * @param message 回复文本
 * @return 已处理双写引号的路径，无引号时返回原文本
 */
NEFORCE_NODISCARD NEFORCE_API string parse_pwd_path(string_view message);

/**
 * @brief 将 NVT-ASCII 数据转换为本地文本
 * @param data 网络字节
 * @param windows_newline 是否输出 CRLF 行尾
 * @return 本地文本
 */
NEFORCE_NODISCARD NEFORCE_API string netascii_to_local(string_view data, bool windows_newline);

/**
 * @brief 将本地文本转换为 NVT-ASCII 数据
 * @param data 本地文本
 * @param windows_newline 输入是否使用 CRLF 行尾
 * @return 网络字节
 */
NEFORCE_NODISCARD NEFORCE_API string local_to_netascii(string_view data, bool windows_newline);

/** @} */ // FTP

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_FTP_FTP_PROTOCOL_HPP__
