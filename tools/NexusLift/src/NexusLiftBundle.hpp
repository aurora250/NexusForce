#ifndef NEXUSLIFT_BUNDLE_HPP__
#define NEXUSLIFT_BUNDLE_HPP__

/**
 * @file NexusLiftBundle.hpp
 * @brief NexusLift 候选 bundle 静态校验与候选 manifest 生成接口。
 */

#include "NexusLiftCommon.hpp"
#include "NexusLiftContract.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

/**
 * @struct nl_bundle_validation
 * @brief 静态校验读取到的 bundle 关键信息。
 */
struct nl_bundle_validation {
    bool accepted_ = false;              ///< canonical AST 是否为 accepted
    bool has_manifest_ = false;          ///< bundle 中是否存在 manifest.json
    bool has_lift_model_ = false;        ///< bundle 中是否存在 lift.model.lean
    bool has_lift_obligations_ = false;  ///< 是否存在 lift.obligations.lean
    bool has_validation_report_ = false; ///< 是否存在 validation_report.json
    bool has_check_report_ = false;      ///< 是否存在 check_report.json
    bool has_diagnostics_ = false;       ///< 是否存在 diagnostics.json
    string bundle_relative_;             ///< bundle 仓库相对路径
    string canonical_json_relative_;     ///< canonical.ast.json 仓库相对路径
    string canonical_lean_relative_;     ///< canonical.ast.lean 仓库相对路径
    string manifest_relative_;           ///< manifest.json 仓库相对路径
    string contract_relative_;           ///< 传入 contract 的仓库相对路径
    string entry_function_;              ///< 入口函数限定名
    string entry_source_file_;           ///< 入口函数定义文件
    string entry_source_sha256_;         ///< 入口函数定义文件 SHA-256
    vector<string> function_names_;      ///< canonical AST 闭包函数限定名（原顺序）
    json_document canonical_document_;   ///< 已解析的 canonical AST 文档
    json_document manifest_document_;    ///< 已解析的 manifest 文档（存在时）
};

/**
 * @brief 静态校验候选 bundle。
 * @param root 仓库根
 * @param bundle bundle 绝对路径（仓库内）
 * @param profile 已加载且通过绑定的 profile
 * @param contract 已加载 contract
 * @param contract_relative contract 的仓库相对路径
 * @param require_accepted 是否要求 canonical AST 必须 accepted
 * @param check_manifest 是否校验已存在的 manifest.json
 * @param result 输出 bundle 关键信息
 * @param diagnostics 输出诊断
 * @param fatal_exit 非领域失败退出码（4 为内部/IO），领域失败为 0
 * @return 静态检查是否通过
 */
NEFORCE_NODISCARD bool nl_validate_bundle(const path& root, const path& bundle, const nl_profile_info& profile,
                                          const nl_contract_info& contract, const string& contract_relative,
                                          bool require_accepted, bool check_manifest, nl_bundle_validation& result,
                                          vector<nl_diagnostic>& diagnostics, int& fatal_exit);

/**
 * @brief 生成候选 manifest 文本（不写文件）。
 * @param root 仓库根
 * @param bundle bundle 绝对路径（仓库内）
 * @param profile 已加载且通过绑定的 profile
 * @param contract 已加载 contract
 * @param contract_relative contract 的仓库相对路径
 * @param result 输出 bundle 关键信息；需已通过 accepted 校验
 * @param manifest_text 输出 JCS manifest 文本（尚未追加换行）
 * @param manifest_relative 输出 manifest.json 仓库相对路径
 * @param diagnostics 输出诊断
 * @param fatal_exit 非领域失败退出码（4 为内部/IO），领域失败为 0
 * @return 是否生成成功
 */
NEFORCE_NODISCARD bool nl_generate_candidate_manifest(const path& root, const path& bundle,
                                                      const nl_profile_info& profile, const nl_contract_info& contract,
                                                      const string& contract_relative, nl_bundle_validation& result,
                                                      string& manifest_text, string& manifest_relative,
                                                      vector<nl_diagnostic>& diagnostics, int& fatal_exit);

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEXUSLIFT_BUNDLE_HPP__
