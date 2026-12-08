#ifndef NEFORCE_NETWORK_HTTP_CSRF_FILTER_HPP__
#define NEFORCE_NETWORK_HTTP_CSRF_FILTER_HPP__

/**
 * @file csrf_filter.hpp
 * @brief CSRF防护过滤器（Double-Submit Cookie模式）
 */

#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/network/http/filter/http_filter.hpp"
#include "NeForce/network/http/http_session.hpp"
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
 * @class csrf_filter
 * @brief CSRF防护过滤器
 *
 * 优先使用服务端 session 保存 token（synchronizer token），无 session 时退化为 Double-Submit Cookie 模式：
 * 1. 首次请求时生成随机CSRF token，存入session + Set-Cookie
 * 2. 后续状态变更请求需在 header(X-CSRF-Token)、urlencoded/multipart 表单字段(_csrf)中携带token
 * 3. 使用常数时间比较 cookie/session 中的token与请求中的token，不匹配则拒绝(403)
 *
 * 仅验证状态变更方法 POST、PUT、PATCH、DELETE。
 *
 * @warning 无 session 时的 Double-Submit Cookie 模式无法抵御子域 Cookie 注入，
 *          生产环境应启用 session 存储，或将 token 签名/绑定到服务端 session。
 */
class NEFORCE_API csrf_filter final : public http_filter {
public:
    string cookie_name{"XSRF-TOKEN"};   ///< CSRF Cookie名称
    string header_name{"X-CSRF-Token"}; ///< CSRF Header名称
    string form_field_name{"_csrf"};    ///< CSRF表单字段名
    seconds token_max_age{3600};        ///< Token有效期
    bool enabled{true};                 ///< 是否启用
    bool use_host_prefix{false};        ///< 是否使用 `__Host-` Cookie前缀
    bool enforce_same_origin{false};    ///< 是否校验 Origin/Referer 同源

    csrf_filter() = default;

    bool pre_filter(http_request& request, http_response& response) override;
    void do_filter(http_request& /*request*/, http_response& /*response*/) override {}

    /**
     * @brief 轮换会话 CSRF token
     * @param session 目标会话
     * @return 新生成的token
     */
    string rotate_token(http_session& session);

    NEFORCE_NODISCARD string name() const override { return "csrf_filter"; }

    // TODO: Synchronizer Token pattern — server-side token storage (in addition to Double-Submit Cookie) for stricter CSRF enforcement
};

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_CSRF_FILTER_HPP__
