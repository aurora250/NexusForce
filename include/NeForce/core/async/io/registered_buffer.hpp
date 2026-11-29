#ifndef NEFORCE_CORE_ASYNC_IO_REGISTERED_BUFFER_HPP__
#define NEFORCE_CORE_ASYNC_IO_REGISTERED_BUFFER_HPP__

/**
 * @file registered_buffer.hpp
 * @brief 注册缓冲槽
 *
 * 由 reactor 提供的固定缓冲槽；completion 后端用其索引提交 READ_FIXED /
 * WRITE_FIXED，readiness 后端退化为普通缓冲区。
 */

#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/memory/memory_view.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/utility/expected.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup AsyncIO 异步I/O
 * @brief 异步 I/O 组件
 * @{
 */

/**
 * @class registered_buffer
 * @brief 由 reactor 拥有的固定缓冲槽
 * @note 缓冲区不得长于 reactor
 */
class NEFORCE_API registered_buffer {
public:
    static constexpr size_t block_size = reactor::buffer_block_size;

private:
    reactor* owner_{nullptr}; ///< 所属 reactor
    uint32_t index_{0};       ///< 槽索引
    memory_view<char> view_;  ///< 缓冲视图

    void release() noexcept;

public:
    registered_buffer() = default;

    registered_buffer(const registered_buffer&) = delete;
    registered_buffer& operator=(const registered_buffer&) = delete;

    /**
     * @brief 移动构造
     * @param other 源缓冲
     */
    registered_buffer(registered_buffer&& other) noexcept;

    /**
     * @brief 移动赋值
     * @param other 源缓冲
     * @return 自身引用
     */
    registered_buffer& operator=(registered_buffer&& other) noexcept;

    /**
     * @brief 析构并归还槽位
     */
    ~registered_buffer();

    /**
     * @brief 从 reactor 获取一个缓冲槽
     * @param ctx 所属 reactor
     * @return 缓冲槽，池未启用或耗尽时返回错误
     */
    static expected<registered_buffer, error_code> acquire(reactor& ctx);

    /**
     * @brief 获取缓冲视图
     * @return 可写缓冲视图
     */
    NEFORCE_NODISCARD memory_view<char> bytes() noexcept { return view_; }

    /**
     * @brief 获取缓冲视图
     * @return 只读缓冲视图
     */
    NEFORCE_NODISCARD memory_view<const char> bytes() const noexcept {
        return memory_view<const char>(view_.data(), view_.size());
    }

    /**
     * @brief 获取所属 reactor
     * @return reactor 指针
     */
    NEFORCE_NODISCARD reactor* owner() const noexcept { return owner_; }

    /**
     * @brief 获取槽索引
     * @return 注册缓冲槽索引
     */
    NEFORCE_NODISCARD uint32_t index() const noexcept { return index_; }
};

/** @} */ // AsyncIO

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_IO_REGISTERED_BUFFER_HPP__
