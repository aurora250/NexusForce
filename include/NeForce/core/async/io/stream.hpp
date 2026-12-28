#ifndef NEFORCE_CORE_ASYNC_IO_STREAM_HPP__
#define NEFORCE_CORE_ASYNC_IO_STREAM_HPP__

/**
 * @file stream.hpp
 * @brief 异步流完成契约
 *
 * 定义按完成语义工作的流接口，每次异步读写产生一次完成。
 */

#include "NeForce/core/async/io/registered_buffer.hpp"
#include "NeForce/core/memory/buffer.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup AsyncStream 异步流
 * @brief 异步 I/O 流抽象
 * @{
 */

/**
 * @enum io_model
 * @brief I/O 完成模型
 */
enum class io_model {
    readiness, ///< 就绪模型
    completion ///< 完成模型
};

/**
 * @class stream
 * @brief 异步流完成契约
 * @note 未显式传入取消槽时使用等待方协程自己的取消槽
 */
class NEFORCE_API stream {
public:
    virtual ~stream() = default;

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 获取完成模型
     * @return 完成模型
     */
    NEFORCE_NODISCARD virtual io_model model() const noexcept { return io_model::readiness; }

    /**
     * @brief 异步读取一次
     * @param buffer 接收缓冲区
     * @param slot 取消槽
     * @return 读取字节数或错误；返回 0 表示对端已关闭
     */
    virtual task<result<size_t>> async_read_some(memory_view<char> buffer, cancellation_slot slot) = 0;

    /**
     * @brief 异步写入一次
     * @param buffer 发送缓冲区
     * @param slot 取消槽
     * @return 写入字节数或错误
     */
    virtual task<result<size_t>> async_write_some(memory_view<const char> buffer, cancellation_slot slot) = 0;

    /**
     * @brief 尝试非阻塞读取一次
     * @param buffer 接收缓冲区
     * @return 读取字节数或错误码
     */
    virtual result<size_t> try_read_some(memory_view<char> buffer) {
        static_cast<void>(buffer);
        return unexpected(make_error_code(errc::operation_not_supported));
    }

    /**
     * @brief 尝试非阻塞写入一次
     * @param buffer 发送缓冲区
     * @return 写入字节数或错误码
     */
    virtual result<size_t> try_write_some(memory_view<const char> buffer) {
        static_cast<void>(buffer);
        return unexpected(make_error_code(errc::operation_not_supported));
    }

    /**
     * @brief 零拷贝读入注册缓冲
     * @param buffer 注册缓冲区
     * @param slot 取消槽
     * @return 读取字节数或错误
     */
    virtual task<result<size_t>> read_into(registered_buffer& buffer, cancellation_slot slot) {
        co_return co_await async_read_some(buffer.bytes(), move(slot));
    }
#endif

    /**
     * @brief 绑定所属 reactor
     * @param ctx 事件循环
     */
    void bind_reactor(reactor& ctx) noexcept { reactor_ = &ctx; }

    /**
     * @brief 获取所属 reactor
     * @return 事件循环指针
     */
    NEFORCE_NODISCARD reactor* get_reactor() const noexcept { return reactor_; }

protected:
    reactor* reactor_{nullptr}; ///< 所属事件循环
};


#ifdef NEFORCE_STANDARD_20

/**
 * @brief 读取直到填满缓冲区
 * @param s 异步流
 * @param buffer 接收缓冲区
 * @param slot 取消槽
 * @return 总读取字节数或错误；对端提前关闭时返回短读
 */
NEFORCE_API task<result<size_t>> async_read(stream& s, memory_view<char> buffer, cancellation_slot slot);

/**
 * @brief 读取直到填满缓冲区
 * @param s 异步流
 * @param buffer 接收缓冲区
 * @return 总读取字节数或错误
 */
NEFORCE_API task<result<size_t>> async_read(stream& s, memory_view<char> buffer);

/**
 * @brief 依次读取直到填满全部缓冲区
 * @param s 异步流
 * @param bufs 多个接收缓冲区
 * @param slot 取消槽
 * @return 总读取字节数或错误；对端提前关闭时返回短读
 */
NEFORCE_API task<result<size_t>> async_read(stream& s, mutable_buffers& bufs, cancellation_slot slot);

/**
 * @brief 依次读取直到填满全部缓冲区
 * @param s 异步流
 * @param bufs 多个接收缓冲区
 * @return 总读取字节数或错误
 */
NEFORCE_API task<result<size_t>> async_read(stream& s, mutable_buffers& bufs);

/**
 * @brief 读取到动态缓冲区
 * @param s 异步流
 * @param buf 动态缓冲区
 * @param n 最少读取字节数
 * @param slot 取消槽
 * @return 读取字节数或错误
 */
NEFORCE_API task<result<size_t>> async_read(stream& s, dynamic_buffer& buf, size_t n, cancellation_slot slot);

/**
 * @brief 读取到动态缓冲区
 * @param s 异步流
 * @param buf 动态缓冲区
 * @param n 最少读取字节数
 * @return 读取字节数或错误
 */
NEFORCE_API task<result<size_t>> async_read(stream& s, dynamic_buffer& buf, size_t n);

/**
 * @brief 写入直到全部发送
 * @param s 异步流
 * @param buffer 发送缓冲区
 * @param slot 取消槽
 * @return 总写入字节数或错误
 */
NEFORCE_API task<result<size_t>> async_write(stream& s, memory_view<const char> buffer, cancellation_slot slot);

/**
 * @brief 写入直到全部发送
 * @param s 异步流
 * @param buffer 发送缓冲区
 * @return 总写入字节数或错误
 */
NEFORCE_API task<result<size_t>> async_write(stream& s, memory_view<const char> buffer);

/**
 * @brief 依次写入全部缓冲区
 * @param s 异步流
 * @param bufs 多个发送缓冲区
 * @param slot 取消槽
 * @return 总写入字节数或错误
 */
NEFORCE_API task<result<size_t>> async_write(stream& s, const_buffers& bufs, cancellation_slot slot);

/**
 * @brief 依次写入全部缓冲区
 * @param s 异步流
 * @param bufs 多个发送缓冲区
 * @return 总写入字节数或错误
 */
NEFORCE_API task<result<size_t>> async_write(stream& s, const_buffers& bufs);

#endif

/** @} */ // AsyncStream

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_IO_STREAM_HPP__
