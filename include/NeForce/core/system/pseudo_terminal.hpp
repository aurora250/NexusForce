#ifndef NEFORCE_CORE_SYSTEM_PSEUDO_TERMINAL_HPP__
#define NEFORCE_CORE_SYSTEM_PSEUDO_TERMINAL_HPP__

/**
 * @file pseudo_terminal.hpp
 * @brief 伪终端
 *
 * 创建伪终端并在其上启动子进程，使子进程获得真正的终端语义。
 */

#include "NeForce/core/file/path.hpp"
#include "NeForce/core/io/byte_stream.hpp"
#include "NeForce/core/system/console.hpp"
#include "NeForce/core/system/signal.hpp"
#include "NeForce/core/exception/system_exception.hpp"
#include "NeForce/core/memory/unique_ptr.hpp"
#include "NeForce/core/time/duration.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup Exceptions 异常类集
 * @brief 异常类集
 * @{
 */

/**
 * @struct pseudo_terminal_exception
 * @brief 伪终端操作失败
 */
NEFORCE_ERROR_BUILD_SYSTEM_CLASS(pseudo_terminal_exception, "Pseudo Terminal Operation Failed.")

/** @} */ // Exceptions

/**
 * @defgroup Pty 伪终端会话
 * @brief 伪终端会话管理工具
 * @{
 */

/**
 * @class pseudo_terminal
 * @brief 伪终端会话
 *
 * @code
 * pseudo_terminal session;
 * session.open(pty::console_size{120, 40});  // 终端尺寸
 * session.start("/bin/bash", {"-lc", "ls --color=auto"});
 * const string output = session.read_available();  // 或接入 reactor
 * const int code = session.wait(5000);
 * @endcode
 */
class NEFORCE_API pseudo_terminal {
public:
    using console_size = sys_console::console_size;

    /**
     * @brief 创建未初始化的伪终端
     */
    pseudo_terminal();

    /**
     * @brief 析构
     *
     * 关闭主端并回收子进程。
     */
    ~pseudo_terminal();

    pseudo_terminal(const pseudo_terminal&) = delete;
    pseudo_terminal& operator=(const pseudo_terminal&) = delete;
    pseudo_terminal(pseudo_terminal&& other) noexcept;
    pseudo_terminal& operator=(pseudo_terminal&& other) noexcept;

    /**
     * @brief 当前平台是否支持伪终端
     * @return 是否支持
     */
    NEFORCE_NODISCARD static bool is_supported() noexcept;

    /**
     * @brief 当前环境是否真的能打开伪终端并启动子进程
     * @return 是否可用
     */
    NEFORCE_NODISCARD static bool is_available() noexcept;

    /**
     * @brief 打开伪终端
     * @param size 终端大小
     * @throws pseudo_terminal_exception 平台不支持或打开失败
     */
    void open(console_size size = console_size{80, 24});

    /**
     * @brief 在伪终端上启动子进程
     * @param executable 可执行文件路径
     * @param args 参数列表，`argv[0]` 应为可执行文件名
     * @param work_dir 工作目录，空表示继承
     * @param env `键=值` 形式的环境变量
     * @param merged_stderr 保留参数以与管道模式对齐
     * @throws pseudo_terminal_exception 操作失败时抛出
     */
    void start(const string& executable, const vector<string>& args = {}, const path& work_dir = path{},
               const vector<string>& env = {}, bool merged_stderr = true);

    /**
     * @brief 是否已启动
     * @return 是否已启动
     */
    NEFORCE_NODISCARD bool is_running() const noexcept;

    /**
     * @brief 主端文件描述符
     * @return 可读写的描述符，未打开时为 -1
     */
    NEFORCE_NODISCARD native_handle_type master_handle() const noexcept;

    /**
     * @brief 主句柄是否有效
     */
    NEFORCE_NODISCARD bool is_master_handle_valid() const noexcept;

    /**
     * @brief 子进程 id
     * @return 进程 id，未启动时为 0
     */
    NEFORCE_NODISCARD native_id_type process_id() const noexcept;

    /**
     * @brief 读取全部可用输出
     * @return 数据，无数据时为空串
     */
    NEFORCE_NODISCARD string read_available();

    /**
     * @brief 读取至多指定字节的输出
     * @param buffer 缓冲区
     * @param size 缓冲区大小
     * @return 实际读取的字节数，-1 表示错误、已关闭或当前没有可读数据
     */
    int read(void* buffer, size_t size) noexcept;

    /**
     * @brief 读取一次
     * @param buffer 接收缓冲区
     * @param deadline 截止时间
     * @return 读取字节数
     */
    io_result<size_t> read_some(byte_view buffer, io_deadline deadline = {});

    /**
     * @brief 写入数据
     * @param data 数据
     * @return 实际写入字节数，-1 表示失败
     */
    int write(string_view data) noexcept;

    /**
     * @brief 写入一次
     * @param buffer 发送缓冲区
     * @param deadline 截止时间
     * @return 写入字节数
     */
    io_result<size_t> write_some(const_byte_view buffer, io_deadline deadline = {});

    /**
     * @brief 调整窗口尺寸
     * @param columns 列数
     * @param rows 行数
     */
    void resize(int columns, int rows);

    /**
     * @brief 向子进程终端发送控制字符
     * @param byte 控制字节
     */
    void send_control(char byte);

    /**
     * @brief 终止子进程
     * @param signal 发送的信号
     *
     * 信号发送给以子进程为组长的整个进程组，避免后代进程逃逸。
     */
    void terminate(system_signal::signal signal = system_signal::signal::terminate);

    /**
     * @brief 强制终止子进程
     */
    void kill();

    /**
     * @brief 等待子进程退出
     * @param timeout 超时毫秒，负数表示一直等待
     * @return 退出码，超时返回 -1
     */
    int wait(milliseconds timeout = milliseconds{-1});

    /**
     * @brief 退出码
     * @return 退出码，尚未退出时为 -1
     */
    NEFORCE_NODISCARD int exit_code() const noexcept;

    /**
     * @brief 非阻塞检查子进程是否已退出
     * @return 是否已退出
     */
    NEFORCE_NODISCARD bool poll_exit() noexcept;

    /**
     * @brief 关闭主端并回收子进程
     */
    void close() noexcept;

private:
    struct impl;
    unique_ptr<impl> impl_;

    void reap(bool blocking, milliseconds timeout);
};

/** @} */ // Pty

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_SYSTEM_PSEUDO_TERMINAL_HPP__
