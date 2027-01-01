#ifndef NEXUSLIFT_LIFT_HPP__
#define NEXUSLIFT_LIFT_HPP__

/**
 * @file NexusLiftLift.hpp
 * @brief NexusLift 候选 shallow 模型与证明义务生成接口。
 */

#include "NexusLiftBundle.hpp"

NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

/**
 * @brief 从已 accepted 的 bundle 生成候选 shallow 模型和证明义务文本。
 *
 * 本函数只生成候选文本，不运行 Lean、不证明、不写入文件。调用者负责把结果
 * 写入 bundle 并保证候选语义不被误当作证明。当前支持的是无循环、无调用、
 * 单入口、标量/void 入口且局部声明均为表达式初始化的子集；其余构造以
 * `NL-P1-UNSUPPORTED` 失败关闭。
 *
 * @param root 仓库根
 * @param bundle bundle 绝对路径（仓库内）
 * @param profile 已加载且通过绑定的 profile
 * @param contract 已加载 contract
 * @param contract_relative contract 的仓库相对路径
 * @param result 输出校验信息；需已通过 accepted 校验
 * @param model_text 输出 lift.model.lean 文本（含末尾换行）
 * @param obligations_text 输出 lift.obligations.lean 文本（含末尾换行）
 * @param diagnostics 输出诊断
 * @param fatal_exit 非领域失败退出码（4 为内部/IO），领域失败为 0
 * @return 是否生成成功
 */
NEFORCE_NODISCARD bool nl_generate_candidate_lift(const path& root, const path& bundle, const nl_profile_info& profile,
                                                  const nl_contract_info& contract, const string& contract_relative,
                                                  nl_bundle_validation& result, string& model_text,
                                                  string& obligations_text, vector<nl_diagnostic>& diagnostics,
                                                  int& fatal_exit);

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEXUSLIFT_LIFT_HPP__
