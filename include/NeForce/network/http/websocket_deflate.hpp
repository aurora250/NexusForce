#ifndef NEFORCE_NETWORK_HTTP_WEBSOCKET_DEFLATE_HPP__
#define NEFORCE_NETWORK_HTTP_WEBSOCKET_DEFLATE_HPP__

/**
 * @file websocket_deflate.hpp
 * @brief WebSocket permessage-deflate 扩展
 *
 * 实现 WebSocket 消息的 per-message deflate 压缩/解压。
 * 支持窗口比特位协商和上下文接管控制。
 */

#include "NeForce/core/memory/unique_ptr.hpp"
#include "NeForce/core/string/string.hpp"
#include "NeForce/core/utility/byte_size.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

/**
 * @addtogroup WebSocket WebSocket
 * @{
 */

/**
 * @class websocket_deflate
 * @brief per-message deflate 压缩/解压器
 */
class NEFORCE_API websocket_deflate {
public:
    /**
     * @enum result
     * @brief permessage-deflate 处理结果
     */
    enum class result : uint8_t {
        ok = 0,              ///< 处理成功
        invalid_input = 1,   ///< 压缩数据非法或 zlib 流错误
        output_too_large = 2 ///< 解压输出超过调用方给定的上限
    };

    /**
     * @class config
     * @brief permessage-deflate 扩展配置
     */
    struct NEFORCE_API config {
        int client_max_window_bits = 15;         ///< 客户端到服务端压缩窗口比特位 (8-15)
        int server_max_window_bits = 15;         ///< 服务端到客户端压缩窗口比特位 (8-15)
        bool client_no_context_takeover = false; ///< 客户端是否禁用上下文接管
        bool server_no_context_takeover = false; ///< 服务端是否禁用上下文接管
        bool active = false;                     ///< 是否有有效的协商配置
        bool client_max_window_bits_set = false; ///< 客户端 offer 是否包含 client_max_window_bits
        bool server_max_window_bits_set = false; ///< 客户端 offer 是否包含 server_max_window_bits

        /**
         * @brief 从请求的 Sec-WebSocket-Extensions 头部解析并协商
         * @param request_extensions 客户端请求的扩展参数
         * @return 协商后的配置，没有任何可接受的 permessage-deflate offer 时 active 为 false
         */
        static config negotiate(string_view request_extensions);

        /**
         * @brief 生成服务端响应头部值
         * @return Sec-WebSocket-Extensions 响应值，未激活返回空
         */
        NEFORCE_NODISCARD string to_response_header() const;
    };

private:
    struct impl;
    unique_ptr<impl> impl_; ///< zlib 流实现

    bool ensure_initialized();

public:
    /**
     * @brief 构造压缩/解压器
     * @param compress 压缩/解压模式
     * @param window_bits 窗口比特位 (8-15)，越界值会被夹取到该区间
     * @param no_context_takeover 每消息结束后是否重置上下文
     */
    websocket_deflate(bool compress, int window_bits, bool no_context_takeover);

    ~websocket_deflate();

    websocket_deflate(const websocket_deflate&) = delete;
    websocket_deflate& operator=(const websocket_deflate&) = delete;
    websocket_deflate(websocket_deflate&& other) noexcept;
    websocket_deflate& operator=(websocket_deflate&& other) noexcept;

    /**
     * @brief 处理消息
     * @param data 输入数据
     * @param is_final 是否最终片段
     * @return 处理后的数据
     * @throws zlib_exception 当压缩/解压失败或输出超过上限时抛出
     */
    string process(string_view data, bool is_final);

    /**
     * @brief 带输出上限的处理入口
     * @param data 输入数据
     * @param is_final 是否最终片段
     * @param max_output_size 解压输出上限，用于防御压缩炸弹
     * @param out 处理结果
     * @return 处理结果状态
     */
    result process(string_view data, bool is_final, byte_size max_output_size, string& out);

    /**
     * @brief 重置上下文
     */
    void reset_context();

    /**
     * @brief 获取协商的窗口比特位
     * @return 窗口比特位（8-15）
     */
    NEFORCE_NODISCARD int window_bits() const noexcept;

    /**
     * @brief 是否为压缩方向
     * @return 压缩方向返回 true
     */
    NEFORCE_NODISCARD bool is_compress() const noexcept;

    /**
     * @brief 是否禁用上下文接管
     * @return 每条消息后重置上下文返回 true
     */
    NEFORCE_NODISCARD bool no_context_takeover() const noexcept;
};

/** @} */ // WebSocket

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_WEBSOCKET_DEFLATE_HPP__
