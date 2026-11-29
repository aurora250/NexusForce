#ifndef NEFORCE_CORE_FILE_FILE_ASYNC_HPP__
#define NEFORCE_CORE_FILE_FILE_ASYNC_HPP__

/**
 * @file file_async.hpp
 * @brief 异步文件I/O操作类
 *
 * 提供通过 reactor 驱动的异步文件读写操作。
 */

#include "NeForce/core/async/coroutine/timer.hpp"
#include "NeForce/core/async/execution/reactor.hpp"
#include "NeForce/core/exception/error_code.hpp"
#include "NeForce/core/file/file_constants.hpp"
#include "NeForce/core/string/string.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup File 文件
 * @brief 文件操作
 * @{
 */

/**
 * @class file_async
 * @brief 文件异步I/O管理类
 *
 * 提供对文件句柄的异步读写操作，由 reactor 事件循环驱动。
 *
 * @note 不持有文件句柄所有权，句柄生命周期由调用方保证。
 * @note Windows 上只有以 file_attri::overlapped 打开的句柄才会真正异步
 */
class NEFORCE_API file_async {
public:
    using size_type = unsigned long;                        ///< 大小类型
    using difference_type = int64_t;                        ///< 偏移量类型
    using native_handle_type = _NEFORCE native_handle_type; ///< 原生文件句柄类型

private:
    struct state;

    native_handle_type handle_;
    reactor* ctx_{nullptr};
    unique_ptr<state> state_; ///< IO 异步状态

    void ensure_state(reactor& ctx);
    void release_binding() noexcept;
    bool complete_state(state& state, void* ov, error_code ec, size_type bytes);

    void do_async_read(reactor& ctx, string& buffer, size_type size, difference_type offset, cancellation_slot* slot,
                       function<void(error_code, size_type)> handler);

    void do_async_write(reactor& ctx, string data, size_type size, difference_type offset, cancellation_slot* slot,
                        function<void(error_code, size_type)> handler);

public:
    /**
     * @brief 构造函数
     * @param handle 已打开的文件句柄
     */
    explicit file_async(native_handle_type handle);

    /**
     * @brief 析构函数
     */
    ~file_async();

    file_async(const file_async&) = delete;
    file_async& operator=(const file_async&) = delete;

    /**
     * @brief 移动构造函数
     * @param other 要移动的对象
     */
    file_async(file_async&& other) noexcept;

    /**
     * @brief 移动赋值运算符
     * @param other 要移动的对象
     * @return 自身引用
     */
    file_async& operator=(file_async&& other) noexcept;

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 异步读取数据
     * @param buffer 输出缓冲区
     * @param size 要读取的字节数
     * @param offset 文件偏移量，-1 使用当前位置
     * @param slot 取消槽
     * @return 读取字节数或错误码
     */
    task<result<size_type>> async_read(string& buffer, size_type size, difference_type offset = -1,
                                       cancellation_slot slot = {});

    /**
     * @brief 异步写入数据
     * @param data 要写入的数据
     * @param size 要写入的字节数
     * @param offset 文件偏移量，-1 使用当前位置
     * @param slot 取消槽
     * @return 写入字节数或错误码
     */
    task<result<size_type>> async_write(string data, size_type size, difference_type offset = -1,
                                        cancellation_slot slot = {});
#endif

    /**
     * @brief 获取原生文件句柄
     * @return 原生文件句柄
     */
    NEFORCE_NODISCARD native_handle_type native_handle() const noexcept { return handle_; }
};

/** @} */ // File

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_FILE_FILE_ASYNC_HPP__
