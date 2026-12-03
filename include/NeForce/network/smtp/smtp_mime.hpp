#ifndef NEFORCE_NETWORK_SMTP_SMTP_MIME_HPP__
#define NEFORCE_NETWORK_SMTP_SMTP_MIME_HPP__

/**
 * @file smtp_mime.hpp
 * @brief SMTP/MIME 消息构造与解析
 *
 * 在 RFC 5322 Internet 消息格式之上实现 MIME 实体的构造与递归解析，
 * 覆盖 RFC 2045/2046/2047/2049/2231 的常用子集。
 */

#include "NeForce/core/container/map.hpp"
#include "NeForce/network/util/network_exception.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct smtp_mime_exception
 * @brief SMTP MIME 消息构造或解析异常
 */
NEFORCE_ERROR_BUILD_NETWORK_CLASS(smtp_mime_exception, "SMTP MIME Operation Failed.")

/** @} */ // Exceptions

NEFORCE_BEGIN_SMTP__

/**
 * @addtogroup SMTP SMTP
 * @{
 */

struct smtp_message;


/**
 * @struct smtp_mailbox
 * @brief 邮件地址与可选显示名
 */
struct NEFORCE_API smtp_mailbox {
    string name;    ///< 显示名
    string address; ///< 邮箱地址
};

/**
 * @struct smtp_attachment
 * @brief MIME 附件或内嵌资源
 */
struct NEFORCE_API smtp_attachment {
    string filename;            ///< 文件名
    string content_type;        ///< MIME 类型，为空时按 application/octet-stream 处理
    byte_vector data;           ///< 原始内容字节
    string content_id;          ///< Content-ID
    bool inline_content{false}; ///< 是否作为内嵌资源处理

    /**
     * @brief 从本地文件读取附件
     * @param file_path 本地文件路径
     * @param content_type MIME 类型；为空时按扩展名推断，无法推断时使用 application/octet-stream
     * @return 已填充文件名、类型与内容的附件
     * @throws smtp_mime_exception 路径为空、文件不存在、无读取权限或读取失败时抛出
     */
    NEFORCE_NODISCARD static smtp_attachment from_file(const string& file_path, string_view content_type = "");
};


/**
 * @class smtp_mime_message
 * @brief RFC 5322/MIME 邮件消息
 *
 * 支持纯文本正文、HTML 正文、普通附件与内嵌资源：
 * - 无附件且同时存在 text/html 正文时生成 multipart/alternative
 * - 存在普通附件时生成 multipart/mixed
 * - 存在内嵌资源时生成 multipart/related，普通附件与内嵌资源同时存在时外层使用 multipart/mixed
 * - 正文按需选择 7bit 或 quoted-printable，附件使用 base64
 */
class NEFORCE_API smtp_mime_message {
public:
    smtp_mailbox from;                   ///< 发件人
    vector<smtp_mailbox> to;             ///< 主收件人列表
    vector<smtp_mailbox> cc;             ///< 抄送列表
    vector<smtp_mailbox> bcc;            ///< 密送列表
    string subject;                      ///< 邮件主题
    string text_body;                    ///< 纯文本正文
    string html_body;                    ///< HTML 正文
    vector<smtp_attachment> attachments; ///< 附件与内嵌资源
    map<string, string> headers;         ///< 额外头部

    /**
     * @brief 生成 RFC 5322/MIME 消息
     * @return 以 CRLF 作为换行的完整消息文本
     * @throws smtp_mime_exception 地址、主题、文件名、Content-ID 或额外头部包含 CR/LF、
     *                             控制字符或非法 MIME 类型时抛出
     * @note 额外头部中与结构化字段同名的条目会被忽略，避免与消息对象中的字段冲突，Date 与 Message-ID 除外
     */
    NEFORCE_NODISCARD string format() const;

    /**
     * @brief 解析 RFC 5322/MIME 消息
     * @param raw 原始消息文本
     * @return 解析出的消息对象
     * @throws smtp_mime_exception 头部缺少冒号、multipart 缺少 boundary、缺少终止 boundary、
     *                             传输编码无法识别、base64/quoted-printable 内容损坏或嵌套层级/部件数量超限时抛出
     * @note 头部折行会先按 RFC 5322 展开，Subject 与显示名会解码 RFC 2047 encoded-word
     */
    NEFORCE_NODISCARD static smtp_mime_message parse(string_view raw);

    /**
     * @brief 由 SMTP 客户端消息构造 MIME 消息
     * @param msg SMTP 客户端邮件消息
     * @return 转换后的 MIME 消息
     * @throws smtp_mime_exception 地址或头部包含非法字符时抛出
     */
    NEFORCE_NODISCARD static smtp_mime_message from_smtp_message(const smtp_message& msg);

    /**
     * @brief 转换为 SMTP 客户端消息
     * @return 仅包含裸地址、主题、正文与额外头部的 smtp_message
     * @note Bcc 地址会保留在返回对象中，由调用方决定是否加入 SMTP 信封
     */
    NEFORCE_NODISCARD smtp_message to_smtp_message() const;
};


/**
 * @brief 将文本编码为 RFC 2047 encoded-word
 * @param text 待编码文本；纯可打印 ASCII 原样返回
 * @param charset 字符集名称，默认 UTF-8；编码结果使用 base64 的 B 编码
 * @return 一个或多个以空格分隔的 encoded-word
 * @throws smtp_mime_exception 文本或字符集名称包含 CR/LF/控制字符，或字符集名称不是合法 MIME token 时抛出
 */
NEFORCE_NODISCARD NEFORCE_API string encode_rfc2047(string_view text, string_view charset = "UTF-8");

/**
 * @brief 解码 RFC 2047 encoded-word
 * @param text 可能包含 encoded-word 的头部文本
 * @return 解码后的 UTF-8 文本
 * @throws smtp_mime_exception 遇到非法 base64 或非法 Q 编码转义时抛出
 */
NEFORCE_NODISCARD NEFORCE_API string decode_rfc2047(string_view text);

/**
 * @brief 将文本编码为 RFC 2231 扩展参数值
 * @param text 待编码文本
 * @return 形如 UTF-8''%E4%B8%AD 的扩展参数值
 * @note 仅保留 RFC 5987 attr-char，其余字节编码为一个大写十六进制百分号序列
 */
NEFORCE_NODISCARD NEFORCE_API string encode_rfc2231(string_view text);

/**
 * @brief 使用 quoted-printable 编码正文
 * @param text 待编码文本
 * @return quoted-printable 文本，行尾为 CRLF，每行不超过 76 个字符
 */
NEFORCE_NODISCARD NEFORCE_API string quote_printable_encode(string_view text);

/**
 * @brief 解码 quoted-printable 文本
 * @param text 待解码文本
 * @return 解码后的文本；硬换行统一为 CRLF，软换行被移除
 * @throws smtp_mime_exception 遇到非法 `=` 转义时抛出
 */
NEFORCE_NODISCARD NEFORCE_API string quote_printable_decode(string_view text);

/**
 * @brief 按 RFC 5322 折行一个头部字段
 * @param name 头部字段名
 * @param value 头部字段值
 * @param limit 单行最大长度，默认 78
 * @return 折行后的字段文本，行间使用 CRLF + 空格，末尾不带 CRLF
 * @throws smtp_mime_exception 字段名不是合法 token，或字段值包含 CR/LF/控制字符时抛出
 */
NEFORCE_NODISCARD NEFORCE_API string fold_header(string_view name, string_view value, size_t limit = 78);

/** @} */ // SMTP

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_SMTP_SMTP_MIME_HPP__
