#ifndef NEXUSLIFT_CONTRACT_HPP__
#define NEXUSLIFT_CONTRACT_HPP__

/**
 * @file NexusLiftContract.hpp
 * @brief NexusLift P1 contract sidecar 加载与语义校验接口。
 */

#include "NexusLiftFrontend.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

/**
 * @enum nl_contract_measure_kind
 * @brief contract 循环 measure 节点种类。
 */
enum class nl_contract_measure_kind : uint8_t {
    literal,   ///< 非负整数字面量
    parameter, ///< 函数参数
    local,     ///< 循环处可见局部变量
    add,       ///< 加法
    sub        ///< 减法
};

/**
 * @struct nl_contract_measure
 * @brief contract 循环 measure 表达式。
 */
struct nl_contract_measure {
    nl_contract_measure_kind kind_ = nl_contract_measure_kind::literal; ///< 节点种类
    uint64_t value_ = 0;                                                ///< 字面量值
    string name_;                                                       ///< 参数/局部名
    unique_ptr<nl_contract_measure> left_;                              ///< 加法/减法左操作数
    unique_ptr<nl_contract_measure> right_;                             ///< 加法/减法右操作数
};

/**
 * @struct nl_contract_region
 * @brief 指针参数的 region 事实。
 */
struct nl_contract_region {
    string pointer_parameter_;           ///< 指针参数名
    string element_type_;                ///< 元素 canonical 类型
    string access_;                      ///< read/write/read_write
    bool length_is_parameter_ = false;   ///< 长度是否引用参数
    string length_parameter_;            ///< 长度参数名
    uint64_t length_constant_ = 0;       ///< 长度常量
    bool null_when_length_zero_ = false; ///< length==0 时是否允许 null
    string alignment_;                   ///< 对齐要求（仅 natural）
};

/**
 * @struct nl_contract_alias
 * @brief 两个指针参数之间的别名关系。
 */
struct nl_contract_alias {
    string left_;     ///< 左指针参数
    string right_;    ///< 右指针参数
    string relation_; ///< disjoint/may_alias
};

/**
 * @struct nl_contract_loop
 * @brief 循环契约事实。
 */
struct nl_contract_loop {
    string loop_id_;              ///< 循环标识
    nl_source_span span_;         ///< 循环源码位置
    nl_contract_measure measure_; ///< measure
};

/**
 * @struct nl_contract_info
 * @brief 已解析的 contract sidecar。
 */
struct nl_contract_info {
    bool loaded_ = false;                ///< 是否加载成功
    string schema_version_;              ///< contract schema 版本
    string sha256_;                      ///< contract 文件 SHA-256
    string path_;                        ///< 契约文件路径
    string profile_id_;                  ///< 绑定的 profile id
    string profile_version_;             ///< 绑定的 profile 版本
    string profile_sha256_;              ///< 绑定的 profile 摘要
    string function_qualified_name_;     ///< 绑定的函数限定名
    string source_file_;                 ///< 绑定的源文件
    string source_sha256_;               ///< 绑定的源文件摘要
    vector<nl_contract_region> regions_; ///< region 列表
    vector<nl_contract_alias> aliasing_; ///< 别名对列表
    vector<nl_contract_loop> loops_;     ///< 循环列表
    string notes_;                       ///< 可选备注
};

/**
 * @brief 读取并做结构校验地加载 contract sidecar。
 * @param file 契约文件路径
 * @param info 输出契约信息
 * @param error 结构/IO 错误消息（不含绝对路径）
 * @return 成功返回 true
 */
NEFORCE_NODISCARD bool nl_load_contract_file(const path& file, nl_contract_info& info, string& error);

/**
 * @brief 对 contract 做 profile、源码、region、别名与循环语义校验并追加诊断。
 */
void nl_validate_contract(const nl_contract_info& contract, const nl_profile_info& profile,
                          const nl_frontend_output& frontend, vector<nl_diagnostic>& diagnostics);

/**
 * @brief 在没有 contract 时报告入口函数需要的 region/alias/loop 事实。
 */
void nl_report_contract_facts(const nl_frontend_output& frontend, vector<nl_diagnostic>& diagnostics);

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEXUSLIFT_CONTRACT_HPP__
