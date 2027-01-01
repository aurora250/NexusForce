#ifndef NEXUSLIFT_FRONTEND_INTERNAL_HPP__
#define NEXUSLIFT_FRONTEND_INTERNAL_HPP__

/**
 * @file NexusLiftFrontendInternal.hpp
 * @brief NexusLift 前端内部索引、文件缓存与类型解析声明。
 */

#include "NexusLiftFrontend.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

/**
 * @struct nl_file_entry
 * @brief 仓库内源文件内容与行起点缓存。
 */
struct nl_file_entry {
    string path_;          ///< 仓库相对路径
    string content_;       ///< 文件内容
    string sha256_;        ///< SHA-256
    vector<size_t> lines_; ///< 各行起始偏移
};

/**
 * @struct nl_function_index_entry
 * @brief 全 AST 中的函数索引项。
 */
struct nl_function_index_entry {
    string id_;                        ///< Clang 节点 ID
    string name_;                      ///< 名称
    string qualified_name_;            ///< 限定名
    string mangled_name_;              ///< 修饰名
    string type_text_;                 ///< 函数类型文本
    string file_;                      ///< 仓库相对文件
    vector<string> namespace_;         ///< 命名空间
    const json_value* node_ = nullptr; ///< Clang 节点
    bool has_body_ = false;            ///< 是否有函数体
    bool is_implicit_ = false;         ///< 是否隐式
    bool is_template_ = false;         ///< 是否模板实例
    bool is_extern_c_ = false;         ///< 是否 extern "C"
};

/**
 * @struct nl_struct_index_entry
 * @brief 全 AST 中的记录类型索引项。
 */
struct nl_struct_index_entry {
    string id_;                        ///< Clang 节点 ID
    string name_;                      ///< 名称
    string qualified_name_;            ///< 限定名
    string file_;                      ///< 仓库相对文件
    vector<string> namespace_;         ///< 命名空间
    const json_value* node_ = nullptr; ///< Clang 节点
    bool is_struct_ = false;           ///< 是否 struct
    bool is_complete_ = false;         ///< 是否完整定义
    bool is_nested_ = false;           ///< 是否嵌套定义
    bool is_template_ = false;         ///< 是否模板
    bool is_implicit_ = false;         ///< 是否隐式
};

/**
 * @struct nl_var_index_entry
 * @brief 命名空间作用域变量索引项。
 */
struct nl_var_index_entry {
    string id_;                        ///< Clang 节点 ID
    string name_;                      ///< 名称
    string qualified_name_;            ///< 限定名
    string file_;                      ///< 仓库相对文件
    vector<string> namespace_;         ///< 命名空间
    const json_value* node_ = nullptr; ///< Clang 节点
    bool is_constexpr_ = false;        ///< 是否 constexpr
    bool is_implicit_ = false;         ///< 是否隐式
};

/**
 * @struct nl_alias_index_entry
 * @brief 命名空间作用域类型别名索引项。
 */
struct nl_alias_index_entry {
    string name_;              ///< 别名
    string qualified_name_;    ///< 限定名
    string target_type_;       ///< 目标类型文本
    vector<string> namespace_; ///< 别名所在命名空间
};

/**
 * @enum nl_type_context
 * @brief 类型解析上下文。
 */
enum class nl_type_context : uint8_t {
    declaration, ///< 函数/变量/字段声明
    expression,  ///< 表达式类型
    cast_target  ///< 显式转换目标
};

/**
 * @struct nl_frontend_work
 * @brief 前端一次运行的工作区。
 */
struct nl_frontend_work {
    path root_;                                 ///< 仓库根
    const nl_profile_info* profile_ = nullptr;  ///< profile
    nl_frontend_output* output_ = nullptr;      ///< 输出
    vector<nl_file_entry> files_;               ///< 文件缓存
    vector<nl_function_index_entry> functions_; ///< 函数索引
    vector<nl_struct_index_entry> structs_;     ///< 记录类型索引
    vector<nl_var_index_entry> vars_;           ///< 变量索引
    vector<nl_alias_index_entry> aliases_;      ///< 类型别名索引
    vector<nl_struct_def> used_structs_;        ///< 已使用 struct
    vector<nl_constant> used_constants_;        ///< 已使用常量

    /**
     * @brief 查找文件缓存。
     */
    NEFORCE_NODISCARD const nl_file_entry* find_file(const string& path) const;

    /**
     * @brief 确保仓库内文件进入缓存。
     */
    NEFORCE_NODISCARD nl_file_entry* ensure_file(const string& path);

    /**
     * @brief 从 Clang range 计算源码 span。
     */
    NEFORCE_NODISCARD bool span_from_node(const json_value& node, const string& file, nl_source_span& out);

    /**
     * @brief 解析 Clang 类型对象。
     */
    NEFORCE_NODISCARD bool parse_type_object(const json_value* type_object, const vector<string>& context_namespace,
                                             nl_type_context context, nl_type& out, string& code, string& message);

    /**
     * @brief 解析类型文本。
     */
    NEFORCE_NODISCARD bool parse_type_text(const string& text, const vector<string>& context_namespace,
                                           nl_type_context context, nl_type& out, string& code, string& message);

    /**
     * @brief 校验并记录被使用的简单 struct。
     */
    NEFORCE_NODISCARD bool ensure_struct(const string& qualified_name, string& code, string& message);

    /**
     * @brief 查找已使用的 struct 模型。
     */
    NEFORCE_NODISCARD const nl_struct_def* find_used_struct(const string& qualified_name) const;

    /**
     * @brief 校验并记录被使用的 constexpr 常量。
     */
    NEFORCE_NODISCARD bool ensure_constant(const nl_var_index_entry& entry, string& code, string& message);
};

/**
 * @brief 分析入口函数和 P1 调用闭包。
 */
NEFORCE_NODISCARD bool nl_analyze_program(nl_frontend_work& work, const nl_function_index_entry& entry,
                                          const string& entry_qualified_name);

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEXUSLIFT_FRONTEND_INTERNAL_HPP__
