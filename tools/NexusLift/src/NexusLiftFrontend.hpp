#ifndef NEXUSLIFT_FRONTEND_HPP__
#define NEXUSLIFT_FRONTEND_HPP__

/**
 * @file NexusLiftFrontend.hpp
 * @brief NexusLift Clang 前端与 P1 规范化接口。
 */

#include "NexusLiftModel.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

/**
 * @struct nl_frontend_output
 * @brief 一次 Clang/P1 前端运行的结果。
 */
struct nl_frontend_output {
    int fatal_exit_ = 0;                        ///< 非领域失败的退出码；0 表示可继续领域检查
    bool p1_accepted_ = false;                  ///< P1 资格（不含契约）
    bool has_source_ = false;                   ///< 是否已成功绑定源信息
    string entry_function_;                     ///< 入口函数限定名
    string entry_source_file_;                  ///< 入口函数定义文件
    string entry_source_sha256_;                ///< 入口函数定义文件 SHA-256
    string translation_unit_;                   ///< 翻译单元仓库相对路径
    nl_source_file translation_unit_file_;      ///< 翻译单元绑定
    vector<nl_source_file> source_files_;       ///< 参与编译的仓库内源文件
    nl_compile_recipe compile_;                 ///< 规范化编译配方
    vector<nl_diagnostic> diagnostics_;         ///< 诊断
    vector<unique_ptr<nl_function>> functions_; ///< 闭包函数模型
    vector<nl_struct_def> structs_;             ///< 使用的简单 struct（按限定名排序）
    vector<nl_constant> constants_;             ///< 使用的 constexpr 常量（按限定名排序）
};

/**
 * @brief 执行 Clang 调用、AST 解析与 P1 资格分析。
 * @param root 仓库根
 * @param profile 已校验 profile
 * @param tu_path 翻译单元参数（解析前为 CLI 原值）
 * @param function 入口函数限定名
 * @param compile_args_path 可选 --compile-args 文件
 * @param clang_path 可选 Clang 路径
 * @param output 输出
 */
void nl_run_frontend(const path& root, const nl_profile_info& profile, const string& tu_path, const string& function,
                     const string& compile_args_path, const string& clang_path, nl_frontend_output& output);

/**
 * @brief 取得入口函数模型。
 */
NEFORCE_NODISCARD const nl_function* nl_frontend_entry(const nl_frontend_output& output);

/**
 * @brief 生成 canonical AST JSON 文档（含 integrity）。
 * @param frontend 前端结果
 * @param profile profile
 * @param contract_schema_version 契约 schema 版本
 * @param contract_sha256 契约文件 SHA-256
 * @param diagnostics 全部诊断（已排序）
 * @param accepted 是否 accepted
 * @param tool_name 工具名
 * @param tool_version 工具版本
 * @param source_commit 构建时源码提交
 * @param document 输出文档（JCS 语义）
 * @param integrity_sha256 输出 integrity 摘要
 */
NEFORCE_NODISCARD bool nl_build_canonical_ast_document(
        const nl_frontend_output& frontend, const nl_profile_info& profile, const string& contract_schema_version,
        const string& contract_sha256, const vector<nl_diagnostic>& diagnostics, bool accepted, const string& tool_name,
        const string& tool_version, const string& source_commit, json_document& document, string& integrity_sha256);

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEXUSLIFT_FRONTEND_HPP__
