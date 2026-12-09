#ifndef NEFORCE_CORE_IO_BYTE_STREAM_HPP__
#define NEFORCE_CORE_IO_BYTE_STREAM_HPP__

/**
 * @file byte_stream.hpp
 * @brief 同步/异步字节流契约
 */

#include "NeForce/core/io/io_error.hpp"
#ifdef NEFORCE_STANDARD_20
#    include "NeForce/core/async/coroutine/task.hpp"
#endif
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup IOByteStream 字节流
 * @brief 无边界字节读写契约
 * @{
 */

/**
 * @class byte_source
 * @brief 同步字节读取源
 */
class byte_source {
public:
    virtual ~byte_source() = default;

    /**
     * @brief 读取一次
     * @param buffer 接收缓冲区
     * @param deadline 截止时间
     * @return 读取字节数，0 表示 EOF
     */
    virtual io_result<size_t> read_some(byte_view buffer, io_deadline deadline = {}) = 0;
};

/**
 * @class byte_sink
 * @brief 同步字节写入目标
 */
class byte_sink {
public:
    virtual ~byte_sink() = default;

    /**
     * @brief 写入一次
     * @param buffer 发送缓冲区
     * @param deadline 截止时间
     * @return 写入字节数
     */
    virtual io_result<size_t> write_some(const_byte_view buffer, io_deadline deadline = {}) = 0;

    /**
     * @brief 刷新待写缓冲
     * @return 成功或错误
     */
    virtual io_result<void> flush_pending() { return io_result<void>{}; }
};

/**
 * @class seekable
 * @brief 可定位字节流
 */
class seekable {
public:
    virtual ~seekable() = default;

    /// @brief 定位起点
    enum class origin : int8_t {
        begin,   ///< 从文件头
        current, ///< 从当前位置
        end      ///< 从文件尾
    };

    /**
     * @brief 定位
     * @param offset 相对偏移
     * @param from 起点
     * @return 新位置或错误
     */
    virtual io_result<uint64_t> seek(int64_t offset, origin from) = 0;

    /**
     * @brief 当前逻辑位置
     * @return 位置或错误
     */
    NEFORCE_NODISCARD virtual io_result<uint64_t> tell() const = 0;

    /**
     * @brief 总大小
     * @return 大小或错误
     */
    NEFORCE_NODISCARD virtual io_result<uint64_t> size() const = 0;
};

/**
 * @brief 读取直到填满缓冲区
 * @param source 字节源
 * @param buffer 接收缓冲区
 * @param deadline 截止时间
 * @return 总读取字节数；对端提前关闭返回 unexpected_eof
 */
template <typename Source>
io_result<size_t> read_exact(Source& source, const byte_view buffer, const io_deadline deadline = {}) {
    size_t total = 0;
    while (total < buffer.size()) {
        if (deadline_expired(deadline)) {
            return unexpected<error_code>(make_error_code(io_errc::timed_out));
        }
        auto result = source.read_some(byte_view(buffer.data() + total, buffer.size() - total), deadline);
        if (!result) {
            return unexpected<error_code>(result.error());
        }
        if (*result == 0) {
            return unexpected<error_code>(make_error_code(io_errc::unexpected_eof));
        }
        total += *result;
    }
    return total;
}

/**
 * @brief 写入直到全部完成
 * @param sink 字节目标
 * @param buffer 发送缓冲区
 * @param deadline 截止时间
 * @return 总写入字节数或错误
 */
template <typename Sink>
io_result<size_t> write_all(Sink& sink, const const_byte_view buffer, const io_deadline deadline = {}) {
    size_t total = 0;
    while (total < buffer.size()) {
        if (deadline_expired(deadline)) {
            return unexpected<error_code>(make_error_code(io_errc::timed_out));
        }
        auto result = sink.write_some(const_byte_view(buffer.data() + total, buffer.size() - total), deadline);
        if (!result) {
            return unexpected<error_code>(result.error());
        }
        if (*result == 0) {
            return unexpected<error_code>(make_error_code(io_errc::no_progress));
        }
        total += *result;
    }
    return total;
}

#ifdef NEFORCE_STANDARD_20

/**
 * @class async_byte_source
 * @brief 异步字节读取源
 */
class async_byte_source {
public:
    virtual ~async_byte_source() = default;

    /**
     * @brief 异步读取一次
     * @param buffer 接收缓冲区
     * @param slot 取消槽
     * @return 读取字节数；0 表示 EOF
     */
    virtual task<io_result<size_t>> async_read_some(byte_view buffer, cancellation_slot slot = {}) = 0;
};

/**
 * @class async_byte_sink
 * @brief 异步字节写入目标
 */
class async_byte_sink {
public:
    virtual ~async_byte_sink() = default;

    /**
     * @brief 异步写入一次
     * @param buffer 发送缓冲区
     * @param slot 取消槽
     * @return 写入字节数
     */
    virtual task<io_result<size_t>> async_write_some(const_byte_view buffer, cancellation_slot slot = {}) = 0;
};

/**
 * @brief 异步读取直到填满
 * @param source 异步源
 * @param buffer 接收缓冲区
 * @param slot 取消槽
 * @return 总读取字节数或错误
 */
template <typename Source>
task<io_result<size_t>> async_read_exact(Source& source, const byte_view buffer, cancellation_slot slot = {}) {
    size_t total = 0;
    while (total < buffer.size()) {
        auto result = co_await source.async_read_some(byte_view(buffer.data() + total, buffer.size() - total), slot);
        if (!result) {
            co_return unexpected<error_code>(result.error());
        }
        if (*result == 0) {
            co_return unexpected<error_code>(make_error_code(io_errc::unexpected_eof));
        }
        total += *result;
    }
    co_return total;
}

/**
 * @brief 异步写入直到全部完成
 * @param sink 异步目标
 * @param buffer 发送缓冲区
 * @param slot 取消槽
 * @return 总写入字节数或错误
 */
template <typename Sink>
task<io_result<size_t>> async_write_all(Sink& sink, const const_byte_view buffer, cancellation_slot slot = {}) {
    size_t total = 0;
    while (total < buffer.size()) {
        auto result =
                co_await sink.async_write_some(const_byte_view(buffer.data() + total, buffer.size() - total), slot);
        if (!result) {
            co_return unexpected<error_code>(result.error());
        }
        if (*result == 0) {
            co_return unexpected<error_code>(make_error_code(io_errc::no_progress));
        }
        total += *result;
    }
    co_return total;
}

#endif

/** @} */ // IOByteStream

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_IO_BYTE_STREAM_HPP__
