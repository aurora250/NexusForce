#ifndef NEFORCE_NETWORK_HTTP_MULTIPART_PARSER_HPP__
#define NEFORCE_NETWORK_HTTP_MULTIPART_PARSER_HPP__

/**
 * @file multipart_parser.hpp
 * @brief multipart/form-data 请求体解析器
 */

#include "NeForce/core/container/unordered_map.hpp"
#include "NeForce/core/string/string.hpp"
#include "NeForce/core/utility/byte_size.hpp"
#include "NeForce/core/utility/optional.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @enum multipart_error
 * @brief multipart/form-data 解析错误类别
 */
enum class multipart_error {
    none,                 ///< 无错误
    missing_content_type, ///< Content-Type 不是 multipart/form-data 或缺少该头
    missing_boundary,     ///< Content-Type 缺少 boundary 参数
    invalid_boundary,     ///< boundary 长度不在 1-70 字节或含非法字符
    malformed_body,       ///< 报文结构非法
    missing_disposition,  ///< part 缺少 Content-Disposition 头
    missing_name,         ///< Content-Disposition 缺少 name 参数
    too_many_parts,       ///< part 数量超过 max_fields
    part_too_large,       ///< 单个 part 正文超过 max_field_size
    total_too_large,      ///< 累计正文超过 max_total_size
    headers_too_large,    ///< part 头部超过 max_header_size
};

NEFORCE_NODISCARD NEFORCE_API string multipart_error_message(multipart_error error);


/**
 * @class multipart_parser
 * @brief multipart/form-data 解析器
 *
 * 使用示例：
 * @code
 * multipart_parser parser;
 * vector<multipart_field> fields;
 * multipart_error error = multipart_error::none;
 * if (!parser.parse(request.content_type(), request.body, fields, error)) {
 *     respond_400(multipart_error_message(error));
 * }
 * @endcode
 */
class NEFORCE_API multipart_parser {
public:
    /**
     * @struct field
     * @brief multipart/form-data 字段
     */
    struct field {
        string name;                           ///< 表单字段名
        string filename;                       ///< 上传文件名
        string content_type;                   ///< 字段的 Content-Type
        byte_vector data;                      ///< 字段数据
        unordered_map<string, string> headers; ///< 字段头部

        NEFORCE_NODISCARD bool is_file() const noexcept { return !filename.empty(); }
    };

public:
    byte_size max_field_size{10_MB};  ///< 最大单字段大小
    size_t max_fields{256};           ///< 最大字段数
    byte_size max_total_size{100_MB}; ///< 最大总请求体大小
    byte_size max_header_size{16_KB}; ///< 最大单 part 头部大小

public:
    multipart_parser() = default;

    /**
     * @brief 严格解析 multipart 请求
     * @param content_type 完整的 Content-Type 头值
     * @param body 原始请求体
     * @param fields 输出字段列表
     * @param error 输出错误类别
     * @return 完全解析成功返回 true
     */
    NEFORCE_NODISCARD bool parse(string_view content_type, string_view body, vector<field>& fields,
                                 multipart_error& error) const;

    /**
     * @brief 严格解析 multipart 请求
     * @param body 原始请求体
     * @param boundary Content-Type 中的 boundary 值
     * @param error 输出错误类别
     * @return 解析出的字段列表
     */
    NEFORCE_NODISCARD vector<field> parse(string_view body, string_view boundary, multipart_error& error) const;

    /**
     * @brief 从 Content-Type 头严格提取并校验 boundary
     * @param content_type Content-Type 头值
     * @param boundary 输出 boundary 值
     * @param error 输出错误类别
     * @return 成功返回 true
     */
    NEFORCE_NODISCARD static bool extract_boundary(string_view content_type, string& boundary, multipart_error& error);

    /**
     * @brief 校验 boundary 是否符合 RFC 2046
     * @param boundary boundary 值
     * @return 合法返回 true
     */
    NEFORCE_NODISCARD static bool is_valid_boundary(string_view boundary) noexcept;

    /**
     * @brief 把客户端提供的文件名归一化为安全的 basename
     * @param filename 原始文件名
     * @return 仅含 basename 的文件名，危险内容被剔除
     */
    NEFORCE_NODISCARD static string normalize_filename(string_view filename);
};

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_MULTIPART_PARSER_HPP__
