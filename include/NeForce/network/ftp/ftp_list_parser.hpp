#ifndef NEFORCE_NETWORK_FTP_FTP_LIST_PARSER_HPP__
#define NEFORCE_NETWORK_FTP_FTP_LIST_PARSER_HPP__

/**
 * @file ftp_list_parser.hpp
 * @brief FTP 目录列表解析
 *
 * 支持 Unix 与 DOS 风格的 LIST、NLST 纯名称列表以及 RFC 3659 MLSD/MLST 的 fact 列表。
 * 目录列表格式本身不是 RFC 959 规定的标准格式，而 MLSD 是 RFC 3659 定义的机器可解析格式。
 */

#include "NeForce/network/ftp/ftp_protocol.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

/**
 * @addtogroup FTP FTP
 * @{
 */

/**
 * @struct ftp_list_entry
 * @brief 目录项
 */
struct NEFORCE_API ftp_list_entry {
    string name;              ///< 名称
    string raw;               ///< 原始行
    string permissions;       ///< Unix 权限串或 MLSx perm fact
    string owner;             ///< Unix 所有者
    string group;             ///< Unix 所属组
    string modified;          ///< 修改时间原始文本或 MLSx modify fact
    string type;              ///< MLSx type fact
    byte_size size;           ///< 文件大小
    bool is_directory{false}; ///< 是否为目录
    bool is_symlink{false};   ///< 是否为符号链接
};


/**
 * @brief 解析一行 LIST 输出
 * @param line 不含 CRLF 的一行
 * @return 目录项；空行或无法识别时 name 为空
 */
NEFORCE_NODISCARD NEFORCE_API ftp_list_entry parse_list_line(string_view line);

/**
 * @brief 解析完整 LIST 数据
 * @param data 数据连接内容
 * @return 目录项列表
 */
NEFORCE_NODISCARD NEFORCE_API vector<ftp_list_entry> parse_list(string_view data);

/**
 * @brief 解析完整 NLST 数据
 * @param data 数据连接内容
 * @return 名称列表
 */
NEFORCE_NODISCARD NEFORCE_API vector<string> parse_nlst(string_view data);

/**
 * @brief 解析一行 MLSx 数据
 * @param line 形如 `type=file;size=123; name`
 * @return 目录项，格式非法时 name 为空
 */
NEFORCE_NODISCARD NEFORCE_API ftp_list_entry parse_mlsx_line(string_view line);

/**
 * @brief 从 MLST 回复中解析目录项
 * @param response 250 回复
 * @return 目录项，回复中没有 fact 行时 name 为空
 */
NEFORCE_NODISCARD NEFORCE_API ftp_list_entry parse_mlst_response(const ftp_response& response);

/** @} */ // FTP

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_FTP_FTP_LIST_PARSER_HPP__
