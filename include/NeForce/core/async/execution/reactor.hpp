#ifndef NEFORCE_CORE_ASYNC_EXECUTION_REACTOR_HPP__
#define NEFORCE_CORE_ASYNC_EXECUTION_REACTOR_HPP__

/**
 * @file reactor.hpp
 * @brief 统一异步操作核心
 *
 * reactor 是 NeForce 异步架构的枢纽——合并 I/O 多路复用、定时器管理和工作投递
 * 于单一执行上下文中。所有异步 socket、定时器、文件 I/O 操作均以 reactor 为调度目标。
 *
 * 核心能力：
 *  - post() / dispatch() 任意工作投递
 *  - 定时器（min-heap，在 run() 循环中到期触发，无需独立线程）
 *  - fd 事件监控（epoll / IOCP）
 *  - 多线程 run_pool() 并发执行
 *  - executor 抽象 + work 守卫
 */

#include "NeForce/core/async/coroutine/task.hpp"
#include "NeForce/core/async/execution/heap_timer.hpp"
#include "NeForce/core/async/execution/work_guard.hpp"
#include "NeForce/core/memory/unique_ptr.hpp"
#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/container/lock_free_queue.hpp"
#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/exception/error_code.hpp"
#include "NeForce/core/functional/function.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/time/clocks.hpp"
NEFORCE_BEGIN_NAMESPACE__

class io_queue;
class registered_buffer;


/**
 * @defgroup AsyncComponents 异步组件
 * @brief 异步编程相关组件
 * @{
 */

/**
 * @defgroup IOContext IO上下文
 * @brief 统一异步操作核心
 * @{
 */

/// @brief epoll 事件标志
enum class epoll_event : uint32_t {
    none = 0,
    in = 0x001,      ///< 监控可读事件
    out = 0x004,     ///< 监控可写事件
    et = 0x80000000, ///< 边沿触发模式
};

constexpr epoll_event operator|(epoll_event a, epoll_event b) noexcept {
    return static_cast<epoll_event>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

constexpr epoll_event operator&(epoll_event a, epoll_event b) noexcept {
    return static_cast<epoll_event>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

/**
 * @enum io_event
 * @brief 协程 I/O 等待事件
 */
enum class io_event : uint32_t {
    readable = 1 << 0, ///< 可读
    writable = 1 << 2, ///< 可写
};

/**
 * @struct io_request
 * @brief 完成模型的 I/O 请求
 */
struct io_request {
    /**
     * @enum kind
     * @brief 请求类型
     */
    enum class kind {
        read,   ///< 读取
        write,  ///< 写入
        accept, ///< 接受连接
        connect ///< 发起连接
    };

    using native_handle_type =
#ifdef NEFORCE_PLATFORM_WINDOWS
            uintptr_t; ///< 平台原生句柄类型
#else
            int; ///< 平台原生句柄类型
#endif

    kind type{kind::read};                     ///< 请求类型
    native_handle_type handle{invalid_handle}; ///< 目标句柄
    void* data{nullptr};                       ///< 数据缓冲区
    size_t size{0};                            ///< 数据长度
    const void* address{nullptr};              ///< 远端地址
    int32_t address_length{0};                 ///< 地址长度
    uint32_t buffer_index{0};                  ///< 注册缓冲槽索引
    bool fixed_buffer{false};                  ///< 是否使用注册缓冲槽

    /// @brief 无效句柄常量
    static constexpr native_handle_type invalid_handle =
#ifdef NEFORCE_PLATFORM_WINDOWS
            static_cast<native_handle_type>(~0ULL);
#else
            -1;
#endif
};


/**
 * @class reactor
 * @brief 统一异步操作核心
 *
 * 合并 I/O 多路复用（epoll/IOCP）、定时器管理和工作投递。
 * 所有异步操作以此为调度目标，替代分散的 event_loop 和 thread_pool 实例。
 *
 * 使用示例：
 * @code
 * reactor ctx;
 * ctx.post([] { println("async work"); });
 * ctx.schedule_timer(1000, [] { println("1 second later"); });
 * ctx.run(); // 驱动事件循环
 * @endcode
 *
 * @note 单线程 run() 时所有 handler 串行执行，无需加锁。多线程 run_pool() 时需串行。
 */
class NEFORCE_API reactor {
public:
    /// @brief 通用 handler 类型
    using handler_type = function<void()>;
    /// @brief fd 事件回调，参数为 (fd, events, error_code)
    using fd_callback = function<void(int fd, epoll_event events, error_code ec)>;
    /// @brief 定时器到期回调
    using timer_callback = function<void()>;

    using native_handle_type =
#ifdef NEFORCE_PLATFORM_WINDOWS
            uintptr_t; ///< 平台原生句柄类型
#else
            int; ///< 平台原生句柄类型
#endif

    class executor;
    class work;

    /**
     * @enum backend
     * @brief 事件循环后端类型
     */
    enum class backend {
        readiness, ///< epoll/kqueue 就绪模型
        completion ///< io_uring/IOCP 完成模型
    };

    /**
     * @struct options
     * @brief 事件循环配置
     */
    struct options {
        backend kind = backend::readiness; ///< 后端类型
        size_t batch = 64;                 ///< 单轮最多处理的事件数
        size_t buffer_pool_size = 0;       ///< 注册缓冲槽数量
    };

    /**
     * @brief 注册缓冲槽的单块大小
     */
    static constexpr size_t buffer_block_size = static_cast<size_t>(64UL) * 1024UL;

public:
    /**
     * @brief 构造 reactor
     */
    reactor();

    /**
     * @brief 按配置构造 reactor
     * @param opts 配置
     */
    explicit reactor(const options& opts);

    /**
     * @brief 析构
     *
     * 自动 stop 并释放资源
     */
    ~reactor();

    reactor(const reactor&) = delete;
    reactor& operator=(const reactor&) = delete;

    /**
     * @brief 获取默认执行器
     */
    executor get_executor() noexcept;

    /**
     * @brief 查询后端类型
     * @return 后端类型
     */
    NEFORCE_NODISCARD backend kind() const noexcept { return kind_; }

    /**
     * @brief 单轮最多处理的事件数
     * @return 批量上限
     */
    NEFORCE_NODISCARD size_t batch() const noexcept { return batch_; }

    /**
     * @brief 注册缓冲槽数量
     * @return 缓冲槽数量
     */
    NEFORCE_NODISCARD size_t buffer_pool_size() const noexcept { return buffer_pool_size_; }

    /**
     * @brief 查询 completion 后端尚未收割的操作数
     * @return 未完成操作数，readiness 后端恒为 0
     */
    NEFORCE_NODISCARD size_t completion_pending() const noexcept;

    /**
     * @brief 检查注册缓冲是否已提交到内核
     * @return 已注册返回 true
     */
    NEFORCE_NODISCARD bool has_registered_buffers() const noexcept;

    /**
     * @brief 检查当前线程是否在该事件循环中
     * @return 是返回 true
     */
    NEFORCE_NODISCARD bool running_in_this_thread() const noexcept;

    /**
     * @brief 将 handler 投递到队列末尾
     * @param handler 要执行的回调
     */
    void post(handler_type handler);

    /**
     * @brief 若当前在 reactor 线程上则立即执行 handler，否则 post
     * @param handler 要执行的回调
     */
    void dispatch(handler_type handler);

    /**
     * @brief 登记一项未完成的异步操作
     * @note 必须与 work_finished() 严格配对，且每次配对只对应一项操作。
     */
    void work_started() noexcept;

    /**
     * @brief 标记一项异步操作已完成
     * @note 必须与 work_started() 严格配对，且每次配对只对应一项操作。
     */
    void work_finished() noexcept;

    /**
     * @brief 单线程阻塞驱动事件循环
     * @return 执行的 handler 数量
     *
     * 循环直到 stop() 被调用且无待处理工作。
     *
     * @note 若需防止提前退出，使用 reactor::work
     */
    size_t run();

    /**
     * @brief 多线程并发驱动事件循环
     * @param n 线程数
     *
     * 启动 n 个线程同时调用 run()。
     */
    void run_pool(size_t n);

    /**
     * @brief 等待并执行一个就绪的 handler
     * @param timeout_ms 最大等待时间（ms），-1 表示无限等待
     * @return 执行的 handler 数量（0 或 1）
     * @note 依赖外部事件而尚未登记工作的场景，应使用 reactor::work 守卫或先调用 work_started()
     */
    size_t run_one(int timeout_ms = -1);

    /**
     * @brief 执行所有已就绪的 handler 后立即返回
     * @return 执行的 handler 数量
     */
    size_t poll();

    /**
     * @brief 非阻塞单次轮询
     * @return 执行的 handler 数量
     */
    size_t poll_one() { return run_one(0); }

    /**
     * @brief 停止事件循环
     *
     * 设置停止标志并唤醒 run()。正在执行的 handler 会完成，不再启动新的迭代。
     */
    void stop();

    /**
     * @brief 检查是否已停止
     */
    bool stopped() const noexcept { return stopped_.load(memory_order_acquire); }

    /**
     * @brief 重置停止标志，允许再次 run()
     */
    void restart() { stopped_.store(false, memory_order_release); }

    /**
     * @brief 排空已排队的工作后停止
     * @return 执行的 handler 数量
     * @note 只处理已排队的工作，不等待 fd 事件。
     * @note 应在没有线程运行事件循环时调用。
     */
    size_t drain();

    /**
     * @brief 调度一次性定时器
     * @param delay_ms 延迟毫秒数
     * @param handler 到期时执行的回调（在 run() 线程中执行）
     * @return 定时器 ID，可用于 cancel_timer()
     * @note 回调会被拷贝、需要重新排期时应安装新闭包
     */
    size_t schedule_timer(uint64_t delay_ms, timer_callback handler);

    /**
     * @brief 取消待执行的定时器
     * @param timer_id schedule_timer() 返回的 ID
     * @return 找到并取消返回 true
     */
    bool cancel_timer(size_t timer_id);

    /**
     * @brief 注册 fd 进行事件监控
     * @param fd 要监控的文件描述符
     * @param events epoll_event 事件
     * @param cb 事件就绪时的回调
     * @param edge_triggered 是否使用边缘触发模式，默认 true
     */
    void add_fd(native_handle_type fd, epoll_event events, fd_callback cb, bool edge_triggered = true);

    /**
     * @brief 修改已注册 fd 的事件掩码
     * @param fd 已注册的文件描述符
     * @param events 新的事件掩码
     * @param edge_triggered 是否使用边缘触发模式，默认 true
     */
    void mod_fd(native_handle_type fd, epoll_event events, bool edge_triggered = true);

    /**
     * @brief 取消 fd 的事件监控
     * @param fd 已注册的文件描述符
     */
    void remove_fd(native_handle_type fd);

#ifdef NEFORCE_STANDARD_20
    /**
     * @brief 等待句柄就绪
     * @param handle 句柄
     * @param interest 关注的事件
     * @param slot 取消槽
     * @return 就绪的事件
     *
     * 完成或取消后自动注销 fd。
     */
    task<result<io_event>> async_wait(native_handle_type handle, io_event interest, cancellation_slot slot);

    /**
     * @brief 以完成语义提交一次 I/O
     * @param request 请求
     * @param slot 取消槽
     * @return 完成的字节数；accept 返回新句柄
     */
    task<result<size_t>> async_submit(io_request request, cancellation_slot slot);
#endif

private:
    // TODO: using pimpl for reactor

    friend class file_async;

#ifdef NEFORCE_PLATFORM_WINDOWS
    using file_completion_callback = function<void(error_code, size_t, void*)>;
    NEFORCE_NODISCARD void* iocp_handle() const noexcept;
    void register_file_completion(uintptr_t key, file_completion_callback callback);
    void unregister_file_completion(uintptr_t key) noexcept;
#endif
#ifdef NEFORCE_PLATFORM_LINUX
    struct completion_awaiter;
    struct completion_state;
#endif

    /**
     * @brief fd 注册信息
     */
    struct fd_info {
        native_handle_type fd;
        epoll_event events;
        fd_callback callback;
    };

    atomic<int> running_{0};             ///< 正在运行的线程数
    atomic<bool> stopped_{false};        ///< 停止标志
    backend kind_{backend::readiness};   ///< 后端类型
    size_t batch_{64};                   ///< 单轮事件上限
    size_t buffer_pool_size_{0};         ///< 注册缓冲槽数量
    atomic<size_t> outstanding_work_{0}; ///< 待处理工作数
    atomic<size_t> registered_fds_{0};   ///<  add_fd() 注册的 fd 数量

    flat_unordered_map<native_handle_type, fd_info> fd_map_;       ///< fd 到注册信息映射
    mutable mutex fd_mutex_;                                       ///< fd_map_ 锁
    heap_timer timers_;                                            ///< 定时器最小堆
    flat_unordered_map<uint64_t, timer_callback> timer_callbacks_; ///< 定时器 ID 到回调

    mutable mutex timer_mutex_;                    ///< timer_callbacks_ 锁
    lock_free_queue<handler_type> external_queue_; ///< 跨线程 post 的 handler 队列
    atomic<size_t> external_queue_count_{0};       ///< post 计数器

    struct monitor;
    unique_ptr<monitor> monitor_; ///< 事件监控

    struct buffer_pool_state;
    unique_ptr<buffer_pool_state> buffer_pool_; ///< 注册缓冲槽池

#ifdef NEFORCE_PLATFORM_LINUX
    unique_ptr<io_queue> completion_queue_; ///< completion 后端的 io_uring 队列
    bool registered_buffers_{false};        ///< 缓冲是否已注册到内核

    void start_completion_backend();
    void drain_completions();
    bool submit_completion(const io_request& request, const shared_ptr<completion_state>& state);

    friend struct completion_awaiter;
#endif
    NEFORCE_NODISCARD bool acquire_buffer(uint32_t& index, void*& data, size_t& size) noexcept;
    void release_buffer(uint32_t index);

    friend class registered_buffer;

    vector<thread> pool_threads_; ///< 工作线程列表
    mutex pool_mutex_;            ///< 保护线程管理的互斥锁

    NEFORCE_NODISCARD bool has_outstanding_work() const noexcept;
    NEFORCE_NODISCARD bool has_pending_work() const noexcept;

    uint64_t next_timer_deadline();
    bool fire_expired_timer();
    void process_timers(size_t max_count = numeric_traits<size_t>::max());

    void wake() noexcept;
    size_t drain_handlers(size_t max_count = 256);
};

/**
 * @class reactor::executor
 * @brief reactor 的执行器句柄
 *
 * 轻量级可拷贝句柄，引用关联的 reactor。
 * 满足 Executor 概念，可被 serial_executor 与 spawn 使用。
 */
class reactor::executor {
public:
    executor(const executor& other) noexcept = default;
    executor& operator=(const executor& other) noexcept = default;

    /**
     * @brief 在关联的 reactor 上投递 handler
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool execute(handler_type handler) const {
        ctx_->post(move(handler));
        return !ctx_->stopped();
    }

    /**
     * @brief 在指定时间点投递 handler
     * @param when 绝对时间点
     * @param handler 要执行的回调
     * @return 接受返回 true
     */
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool schedule_at(time_point<steady_clock> when, handler_type handler) const {
        const auto now = steady_clock::now();
        int64_t ms = 0;
        if (when > now) {
            ms = time_cast<milliseconds>(when - now).count();
        }
        ctx_->schedule_timer(static_cast<uint64_t>(ms), move(handler));
        return true;
    }

    /**
     * @brief 检查当前线程是否在该事件循环中
     * @return 是返回 true
     */
    NEFORCE_NODISCARD bool running_in_this_thread() const noexcept { return ctx_->running_in_this_thread(); }

    /**
     * @brief 获取存活计数句柄
     * @return RAII 句柄
     */
    NEFORCE_NODISCARD work_handle acquire_work() const {
        ctx_->work_started();
        return work_handle(ctx_, [](void* context) noexcept { static_cast<reactor*>(context)->work_finished(); });
    }

    /**
     * @brief 获取关联的 reactor
     */
    NEFORCE_NODISCARD reactor& context() const noexcept { return *ctx_; }

    /**
     * @brief 相等比较
     */
    bool operator==(const executor& other) const noexcept { return ctx_ == other.ctx_; }

    /**
     * @brief 不等比较
     */
    bool operator!=(const executor& other) const noexcept { return ctx_ != other.ctx_; }

private:
    friend class reactor;

    executor(reactor& ctx) noexcept :
    ctx_(&ctx) {}

    reactor* ctx_;
};

/**
 * @class reactor::work
 * @brief 阻止 reactor::run() 提前退出的守卫
 *
 * 构造时增加工作计数，析构时减少。
 * 只要有 work 对象存活或未完成的操作，run() 就不会返回。
 *
 * @note 在启动 run() 之前创建 work 对象，在想要停止时销毁 work 对象并调用 stop()。
 */
class reactor::work {
private:
    reactor* ctx_;

public:
    /**
     * @brief 增加 reactor 的工作计数
     */
    explicit work(reactor& ctx) :
    ctx_(&ctx) {
        ctx_->outstanding_work_.fetch_add(1, memory_order_relaxed);
    }

    /**
     * @brief 减少工作计数
     */
    ~work() { ctx_->outstanding_work_.fetch_sub(1, memory_order_relaxed); }

    work(const work&) = delete;
    work& operator=(const work&) = delete;
};


#ifdef NEFORCE_STANDARD_20
NEFORCE_BEGIN_INNER__

struct current_reactor {
    reactor* ctx_{nullptr};

    NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> handle) noexcept {
        const auto executor = handle.promise().get_executor();
        if (executor) {
            ctx_ = executor.context();
        }
        return false;
    }

    NEFORCE_NODISCARD reactor* await_resume() const noexcept { return ctx_; }
};

NEFORCE_END_INNER__
#endif

/** @} */ // IOContext

/** @} */ // AsyncComponents

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_ASYNC_IO_CONTEXT_HPP__
