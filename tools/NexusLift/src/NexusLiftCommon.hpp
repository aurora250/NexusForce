#ifndef NEXUSLIFT_COMMON_HPP__
#define NEXUSLIFT_COMMON_HPP__

/**
 * @file NexusLiftCommon.hpp
 * @brief NexusLift 内部公共类型、诊断、profile 与 JSON 工具声明。
 */

#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/json/json_builder.hpp>
#include <NeForce/core/file/json/json_parser.hpp>
#include <NeForce/core/file/json/json_value.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/string/string_builder.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/system/process.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

/**
 * @struct nl_source_span
 * @brief 源码位置（1-based 行列）。
 */
struct nl_source_span {
    string file_;               ///< 仓库相对 POSIX 路径
    uint64_t begin_line_ = 0;   ///< 起始行
    uint64_t begin_column_ = 0; ///< 起始列
    uint64_t end_line_ = 0;     ///< 结束行
    uint64_t end_column_ = 0;   ///< 结束列
    bool valid_ = false;        ///< 是否有效
};

/**
 * @struct nl_diagnostic
 * @brief 结构化诊断。
 */
struct nl_diagnostic {
    string code_;           ///< 稳定诊断码
    string severity_;       ///< error/warning/note
    string message_;        ///< 诊断消息
    nl_source_span span_;   ///< 可选源码位置
    bool has_span_ = false; ///< 是否带源码位置
    string function_;       ///< 可选函数限定名
    string rule_;           ///< 可选规则路径
    string loop_id_;        ///< 可选循环标识
};

/**
 * @struct nl_source_file
 * @brief 参与编译的仓库内源文件及 SHA-256。
 */
struct nl_source_file {
    string path_;   ///< 仓库相对 POSIX 路径
    string sha256_; ///< 文件 SHA-256
};

/**
 * @struct nl_compile_recipe
 * @brief 规范化编译配方。
 */
struct nl_compile_recipe {
    string clang_version_;   ///< Clang 精确版本
    string target_triple_;   ///< 目标三元组
    string cxx_standard_;    ///< C++ 标准
    vector<string> flags_;   ///< 有效 Clang 参数
    vector<string> defines_; ///< 排序后的宏定义
};

/**
 * @struct nl_profile_info
 * @brief 已加载并通过绑定的 P1 profile。
 */
struct nl_profile_info {
    bool loaded_ = false;               ///< 是否加载成功
    string id_;                         ///< profile_id
    string version_;                    ///< profile_version
    string schema_version_;             ///< profile_schema_version
    string sha256_;                     ///< profile integrity.sha256
    string path_;                       ///< profile 仓库相对路径
    json_document document_;            ///< profile DOM
    string clang_version_;              ///< 期望 Clang 版本
    string target_triple_;              ///< 期望目标三元组
    string cxx_standard_;               ///< 期望 C++ 标准
    vector<string> required_args_;      ///< profile 必需参数
    vector<string> forbidden_args_;     ///< profile 禁止参数
    vector<string> forbidden_prefixes_; ///< profile 禁止参数前缀
};

/**
 * @brief 获取工具版本信息。
 * @return 工具名、版本与构建时源码提交
 */
NEFORCE_NODISCARD string_view nl_tool_name() noexcept;
NEFORCE_NODISCARD string_view nl_tool_version() noexcept;
NEFORCE_NODISCARD string_view nl_source_commit() noexcept;

/**
 * @brief 判断字符串是否以指定前缀开头。
 */
NEFORCE_NODISCARD bool nl_starts_with(const string& text, string_view prefix);
NEFORCE_NODISCARD bool nl_ends_with(const string& text, string_view suffix);

/**
 * @brief 去除字符串首尾 ASCII 空白。
 */
NEFORCE_NODISCARD string nl_trim(const string& text);

/**
 * @brief 读取整个文件。
 */
NEFORCE_NODISCARD bool nl_read_file(const path& p, string& out);

/**
 * @brief 计算字符串 SHA-256 十六进制摘要。
 */
NEFORCE_NODISCARD string nl_sha256_hex(const string& text);

/**
 * @brief 按 RFC 8785 JCS 序列化 JSON 值。
 * @param value JSON 值
 * @param skip_top_integrity 顶层对象是否跳过 integrity 成员
 * @param out 输出文本
 * @return 是否成功（不支持的数值类型返回 false）
 */
NEFORCE_NODISCARD bool nl_jcs_serialize(const json_value& value, bool skip_top_integrity, string& out);

/**
 * @brief 计算去除顶层 integrity 后的 JCS SHA-256。
 */
NEFORCE_NODISCARD string nl_jcs_sha256_without_integrity(const json_value& root);

/**
 * @brief 添加诊断。
 */
void nl_add_diagnostic(vector<nl_diagnostic>& diagnostics, const char* code, const char* severity,
                       const string& message, const string& function = string(), const string& rule = string(),
                       const nl_source_span* span = nullptr, const string& loop_id = string());

/**
 * @brief 对诊断进行稳定排序。
 */
void nl_sort_diagnostics(vector<nl_diagnostic>& diagnostics);

/**
 * @brief 生成 diagnostics 文档。
 * @param tool_name 工具名
 * @param tool_version 工具版本
 * @param source_commit 构建时源码提交
 * @param profile 可选 profile 绑定
 * @param has_profile 是否带 profile
 * @param function 可选函数
 * @param source_file 可选源文件
 * @param source_sha256 可选源文件 hash
 * @param stage 可选阶段
 * @param diagnostics 诊断列表
 * @param document 输出文档
 */
void nl_build_diagnostics_document(const string& tool_name, const string& tool_version, const string& source_commit,
                                   const nl_profile_info* profile, bool has_profile, const string& function,
                                   const string& source_file, const string& source_sha256, const string& stage,
                                   const vector<nl_diagnostic>& diagnostics, json_document& document);

/**
 * @brief 将 JSON 文档序列化为紧凑 JCS 文本。
 */
NEFORCE_NODISCARD bool nl_document_to_jcs(const json_document& document, string& out);

/**
 * @brief 获取对象成员（缺失返回 nullptr）。
 */
NEFORCE_NODISCARD const json_value* nl_member(const json_value& object, const char* key);
NEFORCE_NODISCARD const json_value* nl_member(const json_value& object, const string& key);

/**
 * @brief 读取 JSON 字符串成员。
 */
NEFORCE_NODISCARD bool nl_read_string(const json_value* value, string& out);
NEFORCE_NODISCARD bool nl_read_bool(const json_value* value, bool& out);
NEFORCE_NODISCARD bool nl_read_u64(const json_value* value, uint64_t& out);
NEFORCE_NODISCARD bool nl_read_i64(const json_value* value, int64_t& out);

/**
 * @brief 将仓库外/内路径规范化为仓库相对 POSIX 路径。
 */
NEFORCE_NODISCARD bool nl_to_repo_relative(const path& root, const path& absolute, string& relative_out);

/**
 * @brief 解析路径为绝对路径（相对路径按 root 解析）。
 */
NEFORCE_NODISCARD bool nl_resolve_root_path(const path& root, const string& input, path& absolute_out);

/**
 * @brief 加载并校验 P1 profile。
 * @param root 仓库根
 * @param profile_path 待加载 profile 路径
 * @param profile 输出 profile
 * @param diagnostics 输出诊断
 * @param fatal_exit 非领域失败退出码（2/3/4），成功或领域失败为 0
 * @return 是否加载成功
 */
NEFORCE_NODISCARD bool nl_load_profile(const path& root, const string& profile_path, nl_profile_info& profile,
                                       vector<nl_diagnostic>& diagnostics, int& fatal_exit);

/**
 * @brief 加载编译参数数组 JSON。
 */
NEFORCE_NODISCARD bool nl_load_compile_args(const path& root, const string& args_path, vector<string>& args,
                                            vector<nl_diagnostic>& diagnostics, int& fatal_exit);

/**
 * @brief 构造 profile_ref JSON。
 */
void nl_write_profile_ref(json_builder& builder, const nl_profile_info& profile);

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEXUSLIFT_COMMON_HPP__
