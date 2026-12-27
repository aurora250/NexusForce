#ifndef NEFORCE_NETWORK_HTTP_ASYNC_FILTER_HPP__
#define NEFORCE_NETWORK_HTTP_ASYNC_FILTER_HPP__

/**
 * @file async_filter.hpp
 * @brief 异步过滤器基类
 */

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
 * @class async_filter
 * @brief 异步过滤器基类
 *
 * 扩展 http_filter，为需要异步 I/O 的中间件提供回调式异步接口。
 */
class NEFORCE_API async_filter : public http_filter {
public:
    /**
     * @brief 异步继续回调
     * @param should_continue true=继续到下一过滤器，false=中断并返回当前响应
     */
    using next_callback = function<void(bool should_continue)>;

    /**
     * @brief 异步预过滤
     * @param request HTTP请求
     * @param response HTTP响应
     * @param ctx 请求上下文
     * @param next 完成时调用 next(true) 继续或 next(false) 中断
     */
    virtual void pre_filter_async(http_request& request, http_response& response, http_context& ctx,
                                  next_callback next) {
        if (pre_filter(request, response)) {
            next(true);
        } else {
            next(false);
        }
    }

    /**
     * @brief 异步后过滤
     * @param request HTTP请求
     * @param response HTTP响应
     * @param ctx 请求上下文
     * @param next 完成时调用
     */
    virtual void post_filter_async(http_request& request, http_response& response, http_context& ctx,
                                   next_callback next) {
        post_filter(request, response);
        next(true);
    }
};

/** @} */ // HTTPFilter

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_ASYNC_FILTER_HPP__
