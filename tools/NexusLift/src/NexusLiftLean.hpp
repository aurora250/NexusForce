#ifndef NEXUSLIFT_LEAN_HPP__
#define NEXUSLIFT_LEAN_HPP__

/**
 * @file NexusLiftLean.hpp
 * @brief NexusLift canonical AST 的受信 Lean 编码与 Lean 类型检查接口。
 */

#include "NexusLiftContract.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

/**
 * @brief 从已接受的 canonical AST 与 entry contract 生成确定性 Lean 源文件。
 * @param frontend 已通过 P1 与 contract 校验的前端输出
 * @param contract 已加载并通过语义校验的 entry contract
 * @param profile 当前 profile
 * @param canonical_ast_json_sha256 即将写出的 canonical.ast.json integrity 摘要
 * @param out 生成的 Lean 文本
 * @param error 编码失败原因
 * @return 成功返回 true
 */
NEFORCE_NODISCARD bool nl_encode_canonical_ast_lean(const nl_frontend_output& frontend,
                                                    const nl_contract_info& contract, const nl_profile_info& profile,
                                                    const string& canonical_ast_json_sha256, string& out,
                                                    string& error);

/**
 * @brief 用固定 Lean 4.37.1 与现有 proof 库检查生成的 Lean 文件。
 * @param root 仓库根
 * @param lean_file 待检查的 Lean 文件绝对路径
 * @param diagnostics 追加诊断
 * @param fatal_exit 失败退出码（3 工具链，4 内部/类型检查失败；成功为 0）
 * @return 类型检查通过返回 true
 */
NEFORCE_NODISCARD bool nl_check_canonical_ast_lean(const path& root, const path& lean_file,
                                                   vector<nl_diagnostic>& diagnostics, int& fatal_exit);

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEXUSLIFT_LEAN_HPP__
