#ifndef NEFORCE_NETWORK_FTP_FTP_CONSTANTS_HPP__
#define NEFORCE_NETWORK_FTP_FTP_CONSTANTS_HPP__

/**
 * @file ftp_constants.hpp
 * @brief FTP 协议常量、回复码与国际标准合规说明
 *
 * RFC 条款、回复码分类、命令覆盖、扩展能力。
 */

#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/network/util/ports.hpp"
NEFORCE_BEGIN_NAMESPACE__

NEFORCE_BEGIN_FTP__

/**
 * @defgroup FTP FTP
 * @brief 文件传输协议
 *
 * 本模块提供 FTP/FTPS 客户端、服务端会话、控制连接解析、主动/被动数据
 * 连接、目录列表解析与 TLS 数据通道复用。
 *
 * @section ftp_standards 遵循的国际标准
 *
 * **核心协议：**
 * - **IETF RFC 959 / STD 9**：File Transfer Protocol
 *   https://www.rfc-editor.org/rfc/rfc959.html
 * - **IETF RFC 1123 §4.1.2**：FTP 主机要求与实现澄清
 *   https://www.rfc-editor.org/rfc/rfc1123.html
 *
 * **安全扩展：**
 * - **IETF RFC 2228**：FTP Security Extensions（AUTH/ADAT/PBSZ/PROT/CCC/MIC/CONF/ENC）
 *   https://www.rfc-editor.org/rfc/rfc2228.html
 * - **IETF RFC 4217**：Securing FTP with TLS（AUTH TLS/PBSZ/PROT/CCC）
 *   https://www.rfc-editor.org/rfc/rfc4217.html
 * - **IETF RFC 2577**：FTP Security Considerations（PASV/PORT 反弹防护）
 *   https://www.rfc-editor.org/rfc/rfc2577.html
 *
 * **扩展命令：**
 * - **IETF RFC 2389**：Feature negotiation mechanism（FEAT）
 *   https://www.rfc-editor.org/rfc/rfc2389.html
 * - **IETF RFC 2428**：FTP Extensions for IPv6 and NATs（EPRT/EPSV）
 *   https://www.rfc-editor.org/rfc/rfc2428.html
 * - **IETF RFC 2640**：Internationalization of the File Transfer Protocol（UTF-8）
 *   https://www.rfc-editor.org/rfc/rfc2640.html
 * - **IETF RFC 3659**：Extensions to FTP（SIZE/MDTM/MLST/MLSD/REST STREAM/TVFS）
 *   https://www.rfc-editor.org/rfc/rfc3659.html
 * - **IETF RFC 7151**：File Transfer Protocol HOST Command（HOST/CLNT）
 *   https://www.rfc-editor.org/rfc/rfc7151.html
 *
 * **注册表与信息性文档：**
 * - **IETF RFC 5797**：FTP Command and Extension Registry
 *   https://www.rfc-editor.org/rfc/rfc5797.html
 * - **IANA FTP Command Registry**
 *   https://www.iana.org/assignments/ftp-commands/ftp-commands.xhtml
 * - **IANA FTP Reply Codes**
 *   https://www.iana.org/assignments/ftp-replies/ftp-replies.xhtml
 * - **IETF RFC 1635**：How to Use Anonymous FTP（匿名登录约定）
 *   https://www.rfc-editor.org/rfc/rfc1635.html
 * - **IETF RFC 1738 §3.2**：FTP URL 语法
 *   https://www.rfc-editor.org/rfc/rfc1738.html
 *
 * @section ftp_reply_categories 回复码分类
 * 根据 RFC 959 §4.2，三位回复码的第一位表示类别：
 *
 * | 类别 | 范围    | 含义             | 典型回复码 |
 * |------|---------|------------------|------------|
 * | 1xx  | 100–199 | 肯定预备回复     | 125、150   |
 * | 2xx  | 200–299 | 肯定完成回复     | 200、220、226、230、257 |
 * | 3xx  | 300–399 | 中间回复         | 331、332、350 |
 * | 4xx  | 400–499 | 暂时否定回复     | 421、425、426、450、451、452 |
 * | 5xx  | 500–599 | 永久否定回复     | 500、501、502、503、530、550、552、553、554 |
 *
 * 多行回复使用 `code-` 起始、`code ` 结束；本库解析器同时拒绝 100 以下、
 * 600 以上、非数字回复码与超长/超行数回复。
 *
 * @section ftp_commands 命令覆盖
 * 依据 RFC 959 §4.1.1、RFC 2228、RFC 2389、RFC 2428、RFC 3659 与 RFC 4217：
 *
 * | 命令 | 标准引用 | 客户端 | 服务端 | 说明 |
 * |------|----------|--------|--------|------|
 * | USER/PASS/ACCT | RFC 959 §4.1.1 | 有 | 有 | 登录与账户 |
 * | CWD/CDUP/PWD/MKD/RMD | RFC 959 §4.1.1 | 有 | 有 | 目录操作 |
 * | DELE/RNFR/RNTO | RFC 959 §4.1.1 | 有 | 有 | 文件删除与重命名 |
 * | TYPE | RFC 959 §4.1.1/§3.1.1 | A/I | A/I | E/L 返回 504 |
 * | MODE/STRU | RFC 959 §4.1.1 | 无 | S/F | 其他值返回 504 |
 * | PORT/EPRT | RFC 959 §4.1.1、RFC 2428 | 有 | 有 | 主动模式，服务端防反弹 |
 * | PASV/EPSV | RFC 959 §4.1.1、RFC 2428 | 有 | 有 | 被动模式，客户端仅取端口 |
 * | RETR/STOR/APPE | RFC 959 §4.1.1 | 有 | 有 | 文件传输；STOU 未实现 |
 * | REST | RFC 959 §4.1.1、RFC 3659 | 有 | 有 | 仅二进制模式 |
 * | LIST/NLST | RFC 959 §4.1.1 | 有 | 有 | 非标准格式，优先 MLSD |
 * | SIZE/MDTM | RFC 3659 §4/§3 | 有 | 有 | SIZE 仅二进制模式 |
 * | MLST/MLSD | RFC 3659 §7/§8 | 有 | 有 | 机器可解析列表 |
 * | FEAT | RFC 2389 | 有 | 有 | 特性协商 |
 * | SYST/NOOP | RFC 959 §4.1.1 | 有 | 有 | 状态与空操作 |
 * | STAT/HELP | RFC 959 §4.1.1 | 无 | 有 | 状态与帮助 |
 * | ABOR/ALLO/REIN/SMNT/SITE | RFC 959 §4.1.1 | 无 | ABOR/ALLO/REIN；SITE/SMNT 502 | 传输中中止未实现 |
 * | AUTH/PBSZ/PROT/CCC | RFC 2228、RFC 4217 | 有 | 有 | CCC 已实现；ADAT/MIC/CONF/ENC 未实现 |
 * | OPTS UTF8 | RFC 2640 | 有 | 有 | 显式激活/关闭 UTF-8 路径 |
 * | HOST/CLNT | RFC 7151 | 无 | CLNT 200；HOST 504 | 虚拟主机未实现 |
 *
 * @section ftp_data_connections 数据连接
 * - **主动模式**：RFC 959 PORT（IPv4）与 RFC 2428 EPRT（IPv4/IPv6）。
 * - **被动模式**：RFC 959 PASV（IPv4）与 RFC 2428 EPSV（IPv4/IPv6）。
 * - **反弹防护**：RFC 2577——客户端 PASV 仅使用服务器返回的端口，数据地址由
 *   控制连接对端重建；服务端 PORT/EPRT 要求目标 IP 等于控制连接对端 IP。
 * - **TLS 数据通道**：RFC 4217 §3.3——数据连接复用控制连接 TLS 会话。
 *
 * @section ftp_transfer_representation 传输表示
 * - **TYPE I**：8 位二进制，字节原样传输。
 * - **TYPE A**：NVT-ASCII，按 RFC 959 §3.1.1 使用 CRLF 表示换行、CR NUL
 *   表示字面回车；本库在客户端与服务端双向转换。
 * - **MODE S**：流模式；**STRU F**：文件结构。MODE B/C、STRU R/P、TYPE E/L
 *   未实现并返回 504。
 *
 * @section ftp_security_extensions 安全扩展
 * - **AUTH TLS**：显式 FTPS 控制连接升级；**隐式 TLS** 通常使用 990 端口。
 * - **PBSZ 0 / PROT C/P**：数据连接保护级别协商。
 * - **CCC**：清除控制连接 TLS 并切回明文，同时保留已协商的 PROT P 数据保护。
 * - **客户端证书**：服务端可通过 `require_client_certificate` 强制验证。
 * - **TLS 会话复用**：数据通道导入控制连接会话，满足常见 FTPS 服务端要求。
 * - **未实现**：RFC 2228 的 ADAT、MIC、CONF、ENC。
 *
 * @see https://www.rfc-editor.org/rfc/rfc959.html
 * @see https://www.rfc-editor.org/rfc/rfc1123.html
 * @see https://www.rfc-editor.org/rfc/rfc2228.html
 * @see https://www.rfc-editor.org/rfc/rfc2389.html
 * @see https://www.rfc-editor.org/rfc/rfc2428.html
 * @see https://www.rfc-editor.org/rfc/rfc2577.html
 * @see https://www.rfc-editor.org/rfc/rfc2640.html
 * @see https://www.rfc-editor.org/rfc/rfc3659.html
 * @see https://www.rfc-editor.org/rfc/rfc4217.html
 * @see https://www.rfc-editor.org/rfc/rfc5797.html
 * @see https://www.rfc-editor.org/rfc/rfc7151.html
 */


/**
 * @enum ftp_reply_code
 * @brief FTP 回复码
 */
enum class ftp_reply_code : int {
    restart_marker = 110,                     ///< 在标记后重新开始
    service_ready_in = 120,                   ///< 服务在 n 分钟后就绪
    data_connection_open = 125,               ///< 数据连接已打开，传输开始
    file_status_ok = 150,                     ///< 文件状态正常，即将打开数据连接
    command_ok = 200,                         ///< 命令成功
    command_not_implemented = 202,            ///< 命令未实现，此站点多余
    system_status = 211,                      ///< 系统状态或帮助回复
    directory_status = 212,                   ///< 目录状态
    file_status = 213,                        ///< 文件状态（SIZE/MDTM）
    help_message = 214,                       ///< 帮助消息
    system_type = 215,                        ///< 系统类型（SYST）
    service_ready = 220,                      ///< 服务就绪，等待新用户
    service_closing = 221,                    ///< 服务关闭控制连接
    data_connection_open_no_transfer = 225,   ///< 数据连接已打开，无传输进行
    closing_data_connection = 226,            ///< 关闭数据连接，请求成功
    entering_passive_mode = 227,              ///< 进入被动模式（PASV）
    entering_extended_passive_mode = 229,     ///< 进入扩展被动模式（EPSV）
    user_logged_in = 230,                     ///< 用户已登录
    security_mechanism_accepted = 234,        ///< 安全机制已接受
    file_action_ok = 250,                     ///< 请求的文件操作完成
    pathname_created = 257,                   ///< 已创建路径名
    need_password = 331,                      ///< 用户名正确，需要口令
    need_account = 332,                       ///< 需要账户信息
    need_file_action_info = 350,              ///< 请求的文件操作需要进一步信息
    service_not_available = 421,              ///< 服务不可用，关闭控制连接
    cannot_open_data_connection = 425,        ///< 无法打开数据连接
    connection_closed_transfer_aborted = 426, ///< 连接关闭，传输中止
    file_action_not_taken = 450,              ///< 请求的文件操作未执行
    local_error = 451,                        ///< 处理中出现本地错误
    insufficient_storage = 452,               ///< 存储空间不足
    syntax_error = 500,                       ///< 语法错误，命令无法识别
    syntax_error_parameters = 501,            ///< 参数语法错误
    command_not_implemented_site = 502,       ///< 命令未实现
    bad_command_sequence = 503,               ///< 命令顺序错误
    command_not_implemented_parameter = 504,  ///< 命令参数未实现
    not_logged_in = 530,                      ///< 未登录
    need_account_for_storing = 532,           ///< 存储文件需要账户
    file_unavailable = 550,                   ///< 请求的操作未执行
    page_type_unknown = 551,                  ///< 页类型未知
    exceeded_storage_allocation = 552,        ///< 超出存储分配
    file_name_not_allowed = 553,              ///< 文件名不允许
    request_denied = 554                      ///< 请求被拒绝
};

/**
 * @enum transfer_mode
 * @brief FTP 数据传输类型
 */
enum class transfer_mode {
    ascii,  ///< TYPE A：NVT-ASCII，CRLF 换行、CR NUL 字面回车
    binary, ///< TYPE I：8 位二进制
    ebcdic  ///< TYPE E：EBCDIC
};

/**
 * @enum data_connection_mode
 * @brief 数据连接建立方向
 */
enum class data_connection_mode {
    active, ///< 主动模式
    passive ///< 被动模式
};

/**
 * @enum tls_mode
 * @brief FTPS 控制连接 TLS 模式
 */
enum class tls_mode {
    none,     ///< 明文
    implicit, ///< 隐式 TLS
    explicit_ ///< 显式 TLS
};

/**
 * @enum data_protection
 * @brief 数据连接保护级别
 */
enum class data_protection {
    clear,   ///< PROT C 明文
    private_ ///< PROT P TLS 保护
};

/**
 * @brief FTP 实现使用的协议上限
 */
namespace ftp_limits {
    NEFORCE_INLINE17 constexpr auto max_command_line = 8_KB;              ///< 单条控制命令最大字节数
    NEFORCE_INLINE17 constexpr auto max_reply_line = 8_KB;                ///< 单行回复最大字节数
    NEFORCE_INLINE17 constexpr size_t max_reply_lines = 128;              ///< 单条多行回复最大行数
    NEFORCE_INLINE17 constexpr ports default_control_port = ports::ftp;   ///< RFC 959 默认控制端口
    NEFORCE_INLINE17 constexpr ports default_data_port = ports::ftp_data; ///< RFC 959 默认主动数据端口
    NEFORCE_INLINE17 constexpr ports default_implicit_tls_port{990};      ///< 常见隐式 FTPS 端口
} // namespace ftp_limits

/** @} */ // FTP

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_FTP_FTP_CONSTANTS_HPP__
