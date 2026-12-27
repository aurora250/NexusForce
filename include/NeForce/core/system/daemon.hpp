#ifndef NEFORCE_CORE_SYSTEM_DAEMON_HPP__
#define NEFORCE_CORE_SYSTEM_DAEMON_HPP__

/**
 * @file daemon.hpp
 * @brief 守护进程框架
 */

#include "NeForce/core/atomic/atomic.hpp"
#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/unique_ptr.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/sync/waitable_event.hpp"
#include "NeForce/core/system/process.hpp"
#include "NeForce/core/system/signal.hpp"
#include "NeForce/core/thread/thread.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @addtogroup Exceptions 异常类集
 * @{
 */

/**
 * @struct daemon_exception
 * @brief 守护进程操作异常
 */
NEFORCE_ERROR_BUILD_SYSTEM_CLASS(daemon_exception, "Daemon Operation Failed.")

/** @} */ // Exceptions

/**
 * @defgroup Daemon 守护进程
 * @brief 守护进程框架
 * @{
 */

/**
 * @class daemon
 * @brief 守护进程
 *
 * 封装了守护进程的完整生命周期：后台化 → PID 文件锁 → 子进程管理 → 信号驱动主循环 → 优雅关闭。
 *
 * @code
 * daemon d;
 * d.on_start([] { logger::info("starting"); });
 * d.on_stop([] { logger::info("stopping"); });
 * d.daemonize("/");
 * d.write_pid_file("/var/run/myapp.pid");
 *
 * daemon::child_config cfg;
 * cfg.name = "worker";
 * cfg.executable = "/usr/bin/myworker";
 * cfg.auto_restart = true;
 * d.add_child(cfg);
 * return d.run();
 * @endcode
 */
class NEFORCE_API daemon {
public:
    /**
     * @brief 守护进程运行状态
     */
    enum class state {
        stopped,   ///< 未启动
        starting,  ///< 正在启动
        running,   ///< 正常运行
        reloading, ///< 正在重载配置
        stopping   ///< 正在停止
    };

    /**
     * @brief 子进程配置
     */
    struct child_config {
        string name;                           ///< 唯一名称
        path executable;                       ///< 可执行文件路径
        vector<string> args;                   ///< 命令行参数
        path work_dir;                         ///< 工作目录，空即继承父工作目录
        int max_restarts{5};                   ///< 最大自动重启次数
        milliseconds restart_delay{1000};      ///< 重启前等待时间
        milliseconds health_check_interval{0}; ///< 健康检查间隔
        milliseconds graceful_timeout{5000};   ///< 停止时的优雅超时
        bool capture_output{false};            ///< 是否捕获子进程输出
        vector<pair<string, string>> envs;     ///< 额外环境变量
    };

    /**
     * @brief 子进程运行时状态
     */
    struct child_status {
        string name;                    ///< 名称
        process::native_id_type pid{0}; ///< 进程 ID
        int32_t exit_code{0};           ///< 最后退出码
        int restart_count{0};           ///< 已重启次数
        bool running{false};            ///< 是否正在运行
    };

    using start_callback = function<void()>;                                       ///< 启动回调
    using stop_callback = function<void()>;                                        ///< 停止回调，收到终止信号后调用
    using reload_callback = function<bool()>;                                      ///< 重载回调，收到 SIGHUP 后调用
    using child_exit_callback = function<void(const string& name, int exit_code)>; ///< 子进程退出回调

private:
    struct child_entry {
        child_config config;
        unique_ptr<process> proc;
        int restart_count{0};
        int exit_code{0};
        milliseconds last_health_check{0};
        bool running{false};
    };

    atomic<state> state_{state::stopped};
    native_handle_type pid_handle_;
    path pid_path_;
    path work_dir_{"/"};

    unique_ptr<signal_guard> signal_guard_;

    waitable_event shutdown_event_{false, waitable_event::type::manual_reset};
    waitable_event reload_event_{false, waitable_event::type::auto_reset};

    mutable mutex children_mutex_;
    flat_unordered_map<string, child_entry> children_;

    start_callback on_start_;
    stop_callback on_stop_;
    reload_callback on_reload_;
    child_exit_callback on_child_exit_;

    atomic<bool> watchdog_enabled_{false};
    atomic<milliseconds> watchdog_timeout_{0};
    atomic<milliseconds> last_ping_{0};
    thread watchdog_thread_;

    void setup_signal_handlers();
    void start_all_children();
    void stop_all_children();
    void check_and_restart_children();
    static void start_child(child_entry& entry);
    void watchdog_loop();

public:
    daemon();
    ~daemon();

    daemon(const daemon&) = delete;
    daemon& operator=(const daemon&) = delete;
    daemon(daemon&&) = delete;
    daemon& operator=(daemon&&) = delete;

    /**
     * @brief 注册启动回调
     */
    void on_start(start_callback cb) { on_start_ = move(cb); }

    /**
     * @brief 注册停止回调
     */
    void on_stop(stop_callback cb) { on_stop_ = move(cb); }

    /**
     * @brief 注册重载回调
     */
    void on_reload(reload_callback cb) { on_reload_ = move(cb); }

    /**
     * @brief 注册子进程退出回调
     */
    void on_child_exit(child_exit_callback cb) { on_child_exit_ = move(cb); }

    /**
     * @brief 将当前进程转为守护进程
     * @param work_dir 守护进程工作目录
     * @return 父进程返回 false，子进程返回 true
     * @note Windows 上始终返回 true
     */
    bool daemonize(const path& work_dir = path{"/"});

    /**
     * @brief 创建并锁定 PID 文件
     * @param path PID 文件路径
     * @return true 创建成功，false 已被其他实例锁定
     * @throws daemon_exception 创建失败时抛出
     */
    bool write_pid_file(const path& path);

    /**
     * @brief 删除 PID 文件并释放锁
     */
    void remove_pid_file();

    /**
     * @brief 检查 PID 文件是否被锁定
     */
    NEFORCE_NODISCARD static bool is_pid_file_locked(const path& pth);

    /**
     * @brief 添加受管理的子进程
     * @param cfg 子进程配置
     * @return true 添加成功，false 同名已存在
     */
    bool add_child(const child_config& cfg);

    /**
     * @brief 移除子进程
     * @param name 子进程名称
     */
    void remove_child(const string& name);

    /**
     * @brief 获取子进程运行状态
     */
    NEFORCE_NODISCARD child_status get_child_status(const string& name) const;

    /**
     * @brief 获取所有子进程状态
     */
    NEFORCE_NODISCARD vector<child_status> all_child_statuses() const;

    /**
     * @brief 进入信号驱动主循环
     * @return 退出码
     */
    int run();

    /**
     * @brief 请求优雅关闭
     */
    void request_shutdown();

    /**
     * @brief 请求重载配置
     */
    void request_reload();

    /**
     * @brief 获取当前状态
     */
    NEFORCE_NODISCARD state state() const noexcept { return state_.load(); }

    /**
     * @brief 看门狗喂狗
     */
    void watchdog_ping();

    /**
     * @brief 设置看门狗超时
     * @param timeout 超时时间，0 表示禁用
     */
    void set_watchdog_timeout(milliseconds timeout);

    /**
     * @brief 通知 systemd 服务已就绪
     */
    static void notify_ready();

    /**
     * @brief 通知 systemd 服务状态
     * @param status 状态描述字符串
     */
    static void notify_status(const string& status);

    /**
     * @brief 通知 systemd 看门狗喂狗
     */
    static void notify_watchdog();
};

/** @} */ // Daemon

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_SYSTEM_DAEMON_HPP__
