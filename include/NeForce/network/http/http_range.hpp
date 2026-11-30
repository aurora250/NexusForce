#ifndef NEFORCE_NETWORK_HTTP_HTTP_RANGE_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_RANGE_HPP__

/**
 * @file http_range.hpp
 * @brief HTTP 范围请求（Range Requests）工具函数
 */

#include "NeForce/core/functional/function.hpp"
#include "NeForce/network/http/http_server_message.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @brief 字节范围结构体
 */
struct byte_range {
    uint64_t start; ///< 起始偏移
    uint64_t end;   ///< 结束偏移（含）
};

/**
 * @enum range_parse_result
 * @brief Range 头解析结果
 *
 * RFC 9110 §14.2/§14.4 要求区分语法错误或未知单位（忽略 Range，200）与合法但不可满足（416）。
 */
enum class range_parse_result : uint8_t {
    ok,            ///< 至少有一个可满足范围
    unsatisfiable, ///< 语法合法但没有任何可满足范围
    ignore         ///< 语法错误、未知单位或范围数量超限，应忽略 Range
};

/**
 * @brief 解析 Range 头并区分可满足性
 * @param range_header Range 字段值
 * @param file_size 表示总长度
 * @param ranges 输出可满足范围
 * @param max_ranges 最大允许范围数量
 * @return 解析结果
 */
range_parse_result NEFORCE_API parse_ranges_ex(string_view range_header, uint64_t file_size, vector<byte_range>& ranges,
                                               size_t max_ranges = 100);

/**
 * @brief 构建 Content-Range 头部值
 * @param range 字节范围
 * @param total_size 总大小
 * @return Content-Range
 */
string NEFORCE_API build_content_range(const byte_range& range, uint64_t total_size);

/**
 * @brief 构建multipart/byteranges响应体
 * @param ranges 多个字节范围
 * @param content_type 文件的MIME类型
 * @param boundary MIME分隔边界字符串
 * @param get_range_body 获取指定范围内容的回调函数
 * @param total_size
 * @return multipart响应体字符串
 */
string NEFORCE_API build_multipart_ranges(const vector<byte_range>& ranges, string_view content_type,
                                          string_view boundary, function<string(const byte_range&)> get_range_body,
                                          uint64_t total_size = 0);

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_RANGE_HPP__
