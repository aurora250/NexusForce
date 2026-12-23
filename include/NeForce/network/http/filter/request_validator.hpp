#ifndef NEFORCE_NETWORK_HTTP_FILTER_REQUEST_VALIDATOR_HPP__
#define NEFORCE_NETWORK_HTTP_FILTER_REQUEST_VALIDATOR_HPP__

/**
 * @file request_validator.hpp
 * @brief 声明式请求校验过滤器
 *
 * 通过声明式的字段 schema 校验查询参数、请求头与 JSON 请求体，
 * 校验失败时生成 RFC 9457 Problem Details 响应。
 */

#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/string/regex.hpp"
#include "NeForce/network/http/filter/http_filter.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @addtogroup HTTPFilter HTTP 过滤器
 * @{
 */

/**
 * @enum request_field_source
 * @brief 校验字段的来源位置
 */
enum class request_field_source : uint8_t {
    query,  ///< 查询字符串参数
    header, ///< 请求头字段，不区分大小写
    body    ///< JSON 请求体成员
};

/**
 * @enum request_field_type
 * @brief 校验字段的期望类型
 */
enum class request_field_type : uint8_t {
    string,  ///< 字符串
    integer, ///< 整数或值为整数的 JSON 浮点数
    number,  ///< 整数或浮点数
    boolean  ///< 布尔值，字符串形式仅接受 true/false 且不区分大小写
};

/**
 * @struct request_field_schema
 * @brief 请求字段声明式校验规则
 *
 * 按以下顺序应用：
 * 必填/默认值 → 类型转换 → 长度或数值范围 → 正则 → 枚举。
 *
 * 数值范围只对 integer/number 生效，长度与正则只对 string 生效，枚举对所有类型生效。
 */
struct NEFORCE_API request_field_schema {
    string name;                                              ///< 字段名
    request_field_source source{request_field_source::query}; ///< 字段来源
    request_field_type type{request_field_type::string};      ///< 期望类型
    bool required{false};                                     ///< 是否必填
    optional<float64_t> minimum;                              ///< 数值下界（含）
    optional<float64_t> maximum;                              ///< 数值上界（含）
    optional<size_t> min_length;                              ///< 字符串最小字节长度（含）
    optional<size_t> max_length;                              ///< 字符串最大字节长度（含）
    string pattern;                                           ///< 整值匹配的正则表达式
    vector<string> enum_values;                               ///< 允许值集合
    optional<string> default_value;                           ///< 字段缺失时写回的默认值

    /**
     * @brief 构造空规则
     */
    request_field_schema();

    /**
     * @brief 构造指定名称、来源与类型的规则
     * @param field_name 字段名
     * @param field_source 字段来源
     * @param field_type 期望类型
     */
    request_field_schema(string field_name, request_field_source field_source,
                         request_field_type field_type = request_field_type::string);
};

/**
 * @struct request_validation_error
 * @brief 单条字段校验失败信息
 */
struct NEFORCE_API request_validation_error {
    string field;  ///< 字段路径
    string code;   ///< 错误码
    string reason; ///< 失败原因
};

/**
 * @struct request_validation_result
 * @brief 请求校验结果
 */
struct NEFORCE_API request_validation_result {
    bool valid{true};                          ///< 是否通过全部校验
    vector<request_validation_error> errors;   ///< 失败明细，按 schema 声明顺序排列
    flat_unordered_map<string, string> values; ///< 通过校验字段的规范化字符串值
};


/**
 * @class request_validator
 * @brief 声明式请求校验过滤器
 *
 * 校验失败时填充 400 响应并返回 false，成功时按需把默认值写回请求。
 * 默认值写回规则：
 * - query 字段写入 `request.parameters`
 * - header 字段写入 `request.set_header`
 * - body 字段的默认值只出现在 `validate()` 的结果中
 *
 * 使用示例：
 * @code
 * request_field_schema page{"page", request_field_source::query, request_field_type::integer};
 * page.minimum = 1;
 *
 * auto validator = make_unique<request_validator>();
 * validator->add_field(move(page));
 * router.use(move(validator));
 * @endcode
 */
class NEFORCE_API request_validator final : public http_filter {
public:
    string problem_type{"about:blank"};                 ///< 400 响应的 type 成员
    string problem_title{"Bad Request"};                ///< 400 响应的 title 成员，空表示使用状态短语
    string problem_detail{"Request validation failed"}; ///< 400 响应的 detail 成员
    http_problem_extensions extensions;                 ///< 附加到 400 响应的扩展成员
    byte_size max_pattern_input{1_KB};                  ///< 正则校验的最大输入长度，超出按 max_length 失败拒绝

private:
    vector<request_field_schema> schema_; ///< 字段规则列表
    vector<optional<regex>> patterns_;    ///< 与 schema_ 对齐的预编译正则

public:
    /**
     * @brief 构造空校验器
     */
    request_validator();

    /**
     * @brief 构造带 schema 的校验器
     * @param schema 字段规则列表
     * @throws http_exception 字段名为空或正则模式非法时抛出
     */
    explicit request_validator(vector<request_field_schema> schema);

    /**
     * @brief 追加一条字段规则
     * @param field 字段规则
     * @throws http_exception 字段名为空或正则模式非法时抛出
     */
    void add_field(request_field_schema field);

    /**
     * @brief 替换全部字段规则
     * @param schema 字段规则列表
     * @throws http_exception 字段名为空或正则模式非法时抛出
     */
    void set_schema(vector<request_field_schema> schema);

    /**
     * @brief 获取当前字段规则
     * @return 字段规则列表常量引用
     */
    NEFORCE_NODISCARD const vector<request_field_schema>& schema() const noexcept;

    /**
     * @brief 按 schema 校验请求
     * @param request 待校验请求，成功时可能被写回默认值
     * @return 校验结果，包含错误明细与规范化后的字段值
     * @note 请求体的 JSON 解析结果不会被缓存在请求对象中
     */
    NEFORCE_NODISCARD request_validation_result validate(http_request& request) const;

    bool pre_filter(http_request& request, http_response& response) override;
    void do_filter(http_request& request, http_response& response) override {}
    NEFORCE_NODISCARD string name() const override { return "request_validator"; }
};

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_FILTER_REQUEST_VALIDATOR_HPP__
