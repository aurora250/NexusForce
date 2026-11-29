#include <NeForce/core/async/execution/reactor.hpp>
#ifdef NEFORCE_PLATFORM_LINUX
#    include <NeForce/core/system/io_queue.hpp>
#endif
#include <NeForce/core/exception/terminate.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <cerrno>
#    include <sys/socket.h>
#    include <unistd.h>
#endif
#ifdef NEFORCE_PLATFORM_LINUX
#    include <sys/epoll.h>
#    include <sys/eventfd.h>
#endif
#ifdef NEFORCE_PLATFORM_BSD_LIKE
#    include <NeForce/core/system/pipe.hpp>
#    include <fcntl.h>
#    include <poll.h>
#endif
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <WinSock2.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    thread_local reactor* current_reactor = nullptr;

    struct reactor_scope {
        reactor* previous;

        explicit reactor_scope(reactor* ctx) noexcept :
        previous(current_reactor) {
            current_reactor = ctx;
        }

        ~reactor_scope() { current_reactor = previous; }

        reactor_scope(const reactor_scope&) = delete;
        reactor_scope& operator=(const reactor_scope&) = delete;
    };

    uint64_t now_ms() {
        return static_cast<uint64_t>(time_cast<milliseconds>(steady_clock::now().since_epoch()).count());
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    long to_wsa_events(const epoll_event e) {
        long wsa = FD_CLOSE;
        if ((e & epoll_event::in) != epoll_event::none) {
            wsa |= FD_READ | FD_ACCEPT;
        }
        if ((e & epoll_event::out) != epoll_event::none) {
            wsa |= FD_WRITE | FD_CONNECT;
        }
        return wsa;
    }

    epoll_event from_wsa_events(const long network_events) {
        auto out = epoll_event::none;
        if ((network_events & (FD_READ | FD_ACCEPT)) != 0) {
            out = out | epoll_event::in;
        }
        if ((network_events & (FD_WRITE | FD_CONNECT | FD_CLOSE)) != 0) {
            out = out | epoll_event::out;
        }
        return out;
    }
#endif
} // namespace


struct reactor::monitor {
#ifdef NEFORCE_PLATFORM_WINDOWS
    reactor* owner_ = nullptr;
    void* iocp_handle_ = nullptr;
    void* wake_event_ = nullptr;
    thread monitor_thread_;
    atomic<bool> monitor_running_{false};

    flat_unordered_map<native_handle_type, void*> fd_events_;
    vector<void*> pending_close_;

    flat_unordered_map<uintptr_t, file_completion_callback> file_completions_;

    monitor() {
        iocp_handle_ = ::CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 0);
        wake_event_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }

    ~monitor() {
        bool expected = true;
        if (monitor_running_.compare_exchange_strong(expected, false, memory_order_acq_rel)) {
            ::SetEvent(wake_event_);
            if (monitor_thread_.joinable()) {
                try {
                    monitor_thread_.join();
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception& e) {
                    NEFORCE_REPORT_EXCEPTION(e);
                }
            }
        }

        if (iocp_handle_ != nullptr) {
            ::CloseHandle(iocp_handle_);
        }
        if (wake_event_ != nullptr) {
            ::CloseHandle(wake_event_);
        }
        for (const auto& pair: fd_events_) {
            if (pair.second != nullptr) {
                ::CloseHandle(pair.second);
            }
        }
        for (void* handle: pending_close_) {
            ::CloseHandle(handle);
        }
        pending_close_.clear();
    }

    void monitor_loop();

    void register_file_completion(uintptr_t key, file_completion_callback cb) { file_completions_[key] = move(cb); }

    void unregister_file_completion(uintptr_t key) { file_completions_.erase(key); }
#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
    pipe wake_pipe_;

    monitor() { wake_pipe_ = pipe(false, true); }
#else
    int epoll_fd_ = -1;
    int wake_fd_ = -1;

    monitor() {
        epoll_fd_ = ::epoll_create1(EPOLL_CLOEXEC);
        wake_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC | EFD_SEMAPHORE);
    }

    ~monitor() {
        if (epoll_fd_ >= 0) {
            ::close(epoll_fd_);
        }
        if (wake_fd_ >= 0) {
            ::close(wake_fd_);
        }
    }
#endif
};

#ifdef NEFORCE_PLATFORM_WINDOWS
void reactor::monitor::monitor_loop() {
    while (monitor_running_) {
        unique_lock<mutex> lk(owner_->fd_mutex_);

        // Close handles retired by remove_fd(). They are swapped out under the lock and
        // closed only after the wait set below has been rebuilt, so a handle is never
        // closed while WSAWaitForMultipleEvents may still be waiting on it.
        vector<void*> to_close;
        to_close.swap(pending_close_);

        vector<::HANDLE> handles;
        vector<native_handle_type> fds;
        handles.push_back(wake_event_);
        fds.push_back(-1);

        for (const auto& pair: fd_events_) {
            handles.push_back(pair.second);
            fds.push_back(pair.first);
        }
        lk.unlock_quiet();

        for (void* h: to_close) {
            ::CloseHandle(h);
        }

        const ::DWORD count = (handles.size() > WSA_MAXIMUM_WAIT_EVENTS) ? WSA_MAXIMUM_WAIT_EVENTS
                                                                         : static_cast<::DWORD>(handles.size());

        const ::DWORD result = ::WSAWaitForMultipleEvents(count, handles.data(), FALSE, 50, FALSE);

        if (result >= WSA_WAIT_EVENT_0 && result < WSA_WAIT_EVENT_0 + count) {
            const size_t idx = result - WSA_WAIT_EVENT_0;
            if (idx == 0) {
                ::ResetEvent(wake_event_);
            } else if (idx < fds.size()) {
                const native_handle_type fd = fds[idx];
                ::WSANETWORKEVENTS net_ev{};
                if (::WSAEnumNetworkEvents(fd, handles[idx], &net_ev) == 0) {
                    const epoll_event events = from_wsa_events(net_ev.lNetworkEvents);
                    if (events != epoll_event::none) {
                        ::PostQueuedCompletionStatus(iocp_handle_, static_cast<uint32_t>(events), fd, nullptr);
                    }
                }
            }
        }
    }
}
#endif

uint64_t reactor::next_timer_deadline() {
    steady_clock::time_point deadline;
    if (!timers_.next_deadline(deadline)) {
        return numeric_traits<uint64_t>::max();
    }
    return static_cast<uint64_t>(time_cast<milliseconds>(deadline.since_epoch()).count());
}

bool reactor::fire_expired_timer() {
    // The lock-free hint keeps the common "no timer due" case out of the heap lock.
    const int64_t hint = timers_.next_deadline_ns();
    if (hint == 0 || hint > steady_clock::now().since_epoch().count()) {
        return false;
    }

    heap_timer::expired_entry expired[1];
    if (timers_.drain_expired(steady_clock::now(), expired, 1) == 0) {
        return false;
    }

    timer_callback callback;
    {
        lock<mutex> lk(timer_mutex_);
        const auto it = timer_callbacks_.find(expired[0].id);
        if (it != timer_callbacks_.end()) {
            callback = move(it->second);
            timer_callbacks_.erase(it);
        }
    }
    if (callback) {
        callback();
    }
    return true;
}

void reactor::process_timers(const size_t max_count) {
    size_t count = 0;
    while (count < max_count && fire_expired_timer()) {
        ++count;
    }
}

size_t reactor::schedule_timer(const uint64_t delay_ms, timer_callback handler) {
    const auto deadline = steady_clock::now() + milliseconds(delay_ms);
    size_t id = 0;
    {
        lock<mutex> lk(timer_mutex_);
        const auto token = timers_.insert(deadline);
        timer_callbacks_.emplace(token, move(handler));
        id = static_cast<size_t>(token);
    }
    wake();
    return id;
}

bool reactor::cancel_timer(const size_t timer_id) {
    const auto token = static_cast<heap_timer::token>(timer_id);
    const bool cancelled = timers_.cancel(token);
    if (cancelled) {
        lock<mutex> lk(timer_mutex_);
        timer_callbacks_.erase(token);
    }
    return cancelled;
}

size_t reactor::drain_handlers(const size_t max_count) {
    size_t count = 0;
    for (size_t i = 0; i < max_count; ++i) {
        auto handler = external_queue_.try_pop();
        if (!handler) {
            break;
        }
        external_queue_count_.fetch_sub(1, memory_order_relaxed);
        (*handler)();
        outstanding_work_.fetch_sub(1, memory_order_relaxed);
        ++count;
    }
    return count;
}

bool reactor::running_in_this_thread() const noexcept { return current_reactor == this; }

void reactor::post(handler_type handler) {
    outstanding_work_.fetch_add(1, memory_order_relaxed);
    external_queue_.push(move(handler));
    external_queue_count_.fetch_add(1, memory_order_relaxed);
    wake();
}

void reactor::dispatch(handler_type handler) {
    if (running_.load(memory_order_acquire) != 0) {
        post(move(handler));
    } else {
        handler();
    }
}

void reactor::work_started() noexcept { outstanding_work_.fetch_add(1, memory_order_relaxed); }

void reactor::work_finished() noexcept { outstanding_work_.fetch_sub(1, memory_order_relaxed); }

bool reactor::has_outstanding_work() const noexcept {
    if (outstanding_work_.load(memory_order_acquire) != 0) {
        return true;
    }
    if (external_queue_count_.load(memory_order_acquire) != 0) {
        return true;
    }
    return !timers_.empty();
}

bool reactor::has_pending_work() const noexcept {
    if (has_outstanding_work()) {
        return true;
    }
    return registered_fds_.load(memory_order_acquire) != 0;
}

#ifdef NEFORCE_PLATFORM_WINDOWS
void* reactor::iocp_handle() const noexcept { return monitor_ ? monitor_->iocp_handle_ : nullptr; }

void reactor::register_file_completion(uintptr_t key, file_completion_callback callback) {
    monitor_->register_file_completion(key, move(callback));
}

void reactor::unregister_file_completion(uintptr_t key) noexcept {
    if (monitor_) {
        monitor_->unregister_file_completion(key);
    }
}
#endif

#ifdef NEFORCE_PLATFORM_LINUX
struct reactor::completion_state {
    coroutine_handle<> continuation;
    atomic<int> phase{0}; ///< 0 等待，1 已挂起，2 已完成，3 已放弃
    error_code error{};
    size_t value{0};
    io_queue* queue{nullptr};
    io_queue::token token{0};

    void complete(const error_code ec, const size_t result) noexcept {
        int expected = 0;
        if (phase.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
            error = ec;
            value = result;
            return;
        }
        expected = 1;
        if (phase.compare_exchange_strong(expected, 2, memory_order_acq_rel)) {
            error = ec;
            value = result;
            if (continuation) {
                continuation.resume();
            }
        }
    }

    void cancel() noexcept {
        if (queue != nullptr && token != 0) {
            static_cast<void>(queue->cancel(token));
        }
    }

    void abandon() noexcept {
        int expected = 1;
        phase.compare_exchange_strong(expected, 3);
    }
};

struct reactor::completion_awaiter {
    reactor* ctx{nullptr};
    io_request request{};
    cancellation_slot slot{};
    shared_ptr<completion_state> state;

    NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

    ~completion_awaiter() {
        if (state) {
            state->abandon();
        }
    }

    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> continuation) {
        state = make_shared<completion_state>();
        if (slot.has_slot() && slot.is_cancelled()) {
            state->phase.store(2, memory_order_release);
            state->error = make_operation_aborted();
            return false;
        }
        state->continuation = continuation;
        if (!ctx->submit_completion(request, state)) {
            state->phase.store(2, memory_order_release);
            state->error = make_error_code(errc::io_error);
            return false;
        }

        if (!slot.has_slot()) {
            slot = continuation.promise().make_cancellation_slot();
        }
        if (slot.has_slot()) {
            if (slot.is_cancelled()) {
                state->cancel();
            } else {
                slot.assign([state = state] { state->cancel(); });
            }
        }

        int expected = 0;
        return state->phase.compare_exchange_strong(expected, 1, memory_order_acq_rel);
    }

    result<size_t> await_resume() {
        static_cast<void>(state->phase.load(memory_order_acquire));
        if (state->error) {
            return unexpected(state->error);
        }
        return state->value;
    }
};
#endif

struct reactor::buffer_pool_state {
    struct slot {
        vector<char> storage;
    };

    mutex lock;
    vector<slot> slots;
    vector<uint32_t> free_indices;

    explicit buffer_pool_state(const size_t count) {
        slots.resize(count);
        for (size_t i = 0; i < count; ++i) {
            slots[i].storage.resize(reactor::buffer_block_size);
        }
        free_indices.reserve(count);
        for (size_t i = count; i > 0; --i) {
            free_indices.push_back(static_cast<uint32_t>(i - 1));
        }
    }
};

reactor::reactor() :
reactor(options{}) {}

reactor::reactor(const options& opts) :
monitor_(make_unique<monitor>()),
batch_(opts.batch),
buffer_pool_size_(opts.buffer_pool_size) {
    kind_ = opts.kind;
#ifdef NEFORCE_PLATFORM_WINDOWS
    monitor_->owner_ = this;
#elif defined(NEFORCE_PLATFORM_LINUX)
    ::epoll_event ev{};
    ev.events = static_cast<uint32_t>(epoll_event::in);
    ev.data.fd = monitor_->wake_fd_;
    ::epoll_ctl(monitor_->epoll_fd_, EPOLL_CTL_ADD, monitor_->wake_fd_, &ev);

    fd_info wake_info{};
    wake_info.fd = monitor_->wake_fd_;
    wake_info.events = epoll_event::in;
    fd_map_[monitor_->wake_fd_] = move(wake_info);
#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
    fd_info wake_info{};
    wake_info.fd = monitor_->wake_pipe_.native_read_handle();
    wake_info.events = epoll_event::in;
    fd_map_[wake_info.fd] = move(wake_info);
#endif
#ifdef NEFORCE_PLATFORM_LINUX
    if (kind_ == backend::completion) {
        start_completion_backend();
    }
#else
    if (kind_ == backend::completion) {
        kind_ = backend::readiness;
    }
#endif
    if (buffer_pool_size_ > 0) {
        buffer_pool_ = make_unique<buffer_pool_state>(buffer_pool_size_);
#ifdef NEFORCE_PLATFORM_LINUX
        if (completion_queue_ != nullptr && completion_queue_->is_open()) {
            vector<const void*> bases;
            vector<size_t> sizes;
            bases.reserve(buffer_pool_size_);
            sizes.reserve(buffer_pool_size_);
            for (const auto& slot: buffer_pool_->slots) {
                bases.push_back(slot.storage.data());
                sizes.push_back(slot.storage.size());
            }
            registered_buffers_ = completion_queue_->register_buffers(bases.data(), sizes.data(), bases.size());
        }
#endif
    }
}

reactor::~reactor() {
#ifdef NEFORCE_PLATFORM_LINUX
    if (completion_queue_ != nullptr) {
        try {
            remove_fd(completion_queue_->native_handle());
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
        }
        completion_queue_.reset();
    }
#endif
    try {
        stop();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
    // monitor_ stops the Windows monitor thread and closes the platform handles.
}

#ifdef NEFORCE_PLATFORM_LINUX
void reactor::start_completion_backend() {
    if (!io_queue::available()) {
        kind_ = backend::readiness;
        return;
    }
    const size_t entries = batch_ > 0 ? batch_ * 4 : 256;
    try {
        completion_queue_ = make_unique<io_queue>(entries);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception&) {
        completion_queue_.reset();
        kind_ = backend::readiness;
        return;
    }
    if (completion_queue_ == nullptr || !completion_queue_->is_open()) {
        completion_queue_.reset();
        kind_ = backend::readiness;
        return;
    }
    try {
        add_fd(
                completion_queue_->native_handle(), epoll_event::in,
                [this](int /*fd*/, epoll_event /*events*/, error_code /*ec*/) { drain_completions(); }, false);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception&) {
        completion_queue_.reset();
        kind_ = backend::readiness;
    }
}

void reactor::drain_completions() {
    if (completion_queue_ == nullptr) {
        return;
    }
    const size_t processed = completion_queue_->drain(batch_);
    if (processed >= batch_ && completion_queue_->ready() > 0) {
        post([this] { drain_completions(); });
    }
}

bool reactor::submit_completion(const io_request& request, const shared_ptr<completion_state>& state) {
    if (completion_queue_ == nullptr || !completion_queue_->is_open()) {
        return false;
    }
    const auto handler = [state](const error_code ec, const size_t value) { state->complete(ec, value); };
    io_queue::token token = 0;
    switch (request.type) {
        case io_request::kind::read:
            token = request.fixed_buffer
                            ? completion_queue_->submit_read_fixed(request.handle, request.data, request.size, 0,
                                                                   static_cast<uint16_t>(request.buffer_index), handler)
                            : completion_queue_->submit_read(request.handle, request.data, request.size, 0, handler);
            break;
        case io_request::kind::write:
            token = request.fixed_buffer
                            ? completion_queue_->submit_write_fixed(request.handle, request.data, request.size, 0,
                                                                    static_cast<uint16_t>(request.buffer_index),
                                                                    handler)
                            : completion_queue_->submit_write(request.handle, request.data, request.size, 0, handler);
            break;
        case io_request::kind::accept:
            token = completion_queue_->submit_accept(request.handle, handler);
            break;
        case io_request::kind::connect:
            token = completion_queue_->submit_connect(request.handle, request.address,
                                                      static_cast<size_t>(request.address_length), handler);
            break;
    }
    if (token == 0) {
        return false;
    }
    state->queue = completion_queue_.get();
    state->token = token;
    return true;
}
#endif

size_t reactor::completion_pending() const noexcept {
#ifdef NEFORCE_PLATFORM_LINUX
    return completion_queue_ != nullptr ? completion_queue_->pending() : 0;
#else
    return 0;
#endif
}

bool reactor::has_registered_buffers() const noexcept {
#ifdef NEFORCE_PLATFORM_LINUX
    return registered_buffers_;
#else
    return false;
#endif
}

bool reactor::acquire_buffer(uint32_t& index, void*& data, size_t& size) noexcept {
    if (buffer_pool_ == nullptr) {
        return false;
    }
    lock<mutex> guard{buffer_pool_->lock};
    if (buffer_pool_->free_indices.empty()) {
        return false;
    }
    index = buffer_pool_->free_indices.back();
    buffer_pool_->free_indices.pop_back();
    auto& storage = buffer_pool_->slots[index].storage;
    data = storage.data();
    size = storage.size();
    return true;
}

void reactor::release_buffer(const uint32_t index) {
    if (buffer_pool_ == nullptr || index >= buffer_pool_->slots.size()) {
        return;
    }
    lock<mutex> guard{buffer_pool_->lock};
    buffer_pool_->free_indices.push_back(index);
}

void reactor::add_fd(native_handle_type fd, epoll_event events, fd_callback cb, bool edge_triggered) {
#ifdef NEFORCE_PLATFORM_LINUX
    ::epoll_event ev{};
    ev.events = static_cast<uint32_t>(events | (edge_triggered ? epoll_event::et : epoll_event::none));
    ev.data.fd = fd;

    lock<mutex> lk(fd_mutex_);

    // Re-registering a fd must MOD its existing epoll entry. EPOLL_CTL_ADD fails with
    // EEXIST once the fd is registered, and ignoring that leaves the kernel watching the
    // *old* event mask while fd_map_ already holds the new callback, so the new callback
    // never receives anything. Components register the same fd once per direction
    // (connect: epoll_event::out, then read: epoll_event::in), so this is a routine transition, not an
    // error case.
    const int ctl_op = (fd_map_.contains(fd)) ? EPOLL_CTL_MOD : EPOLL_CTL_ADD;
    if (::epoll_ctl(monitor_->epoll_fd_, ctl_op, fd, &ev) != 0) {
        // Silently dropping the registration would make the callback unreachable, which
        // shows up much later as an operation that never completes.
        terminate();
    }

    fd_info info{};
    info.fd = fd;
    info.events = events;
    info.callback = move(cb);
    if (!fd_map_.contains(fd)) {
        registered_fds_.fetch_add(1, memory_order_relaxed);
    }
    fd_map_[fd] = move(info);
#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
    lock<mutex> lk(fd_mutex_);
    fd_info info{};
    info.fd = fd;
    info.events = events;
    info.callback = move(cb);
    if (!fd_map_.contains(fd)) {
        registered_fds_.fetch_add(1, memory_order_relaxed);
    }
    fd_map_[fd] = move(info);
    wake();
#else
    ::CreateIoCompletionPort(reinterpret_cast<::HANDLE>(fd), monitor_->iocp_handle_, fd, 0);

    const ::WSAEVENT wevent = ::WSACreateEvent();
    ::WSAEventSelect(fd, wevent, to_wsa_events(events));

    {
        lock<mutex> lk(fd_mutex_);
        // Re-registering the same fd replaces the association;
        // retire the previous event handle so the monitor thread closes it after rebuilding its wait set
        // (it may still be waiting on the old handle right now).
        const auto prev = monitor_->fd_events_.find(fd);
        if (prev != monitor_->fd_events_.end()) {
            if (prev->second != nullptr && prev->second != wevent) {
                monitor_->pending_close_.push_back(prev->second);
            }
            prev->second = wevent;
        } else {
            monitor_->fd_events_[fd] = wevent;
        }

        fd_info info{};
        info.fd = fd;
        info.events = events;
        info.callback = move(cb);
        if (!fd_map_.contains(fd)) {
            registered_fds_.fetch_add(1, memory_order_relaxed);
        }
        fd_map_[fd] = move(info);
    }

    ::SetEvent(monitor_->wake_event_);
#endif
}

void reactor::mod_fd(native_handle_type fd, epoll_event events, bool edge_triggered) {
    lock<mutex> lk(fd_mutex_);

    const auto it = fd_map_.find(fd);
    if (it == fd_map_.end()) {
        return;
    }
    it->second.events = events;

#ifdef NEFORCE_PLATFORM_LINUX
    ::epoll_event ev{};
    ev.events = static_cast<uint32_t>(events | (edge_triggered ? epoll_event::et : epoll_event::none));
    ev.data.fd = fd;
    ::epoll_ctl(monitor_->epoll_fd_, EPOLL_CTL_MOD, fd, &ev);
#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
    wake();
#else
    const auto eit = monitor_->fd_events_.find(fd);
    if (eit != monitor_->fd_events_.end() && eit->second != nullptr) {
        ::WSAEventSelect(fd, eit->second, to_wsa_events(events));
    }
#endif
}

void reactor::remove_fd(native_handle_type fd) {
#ifdef NEFORCE_PLATFORM_LINUX
    lock<mutex> lk(fd_mutex_);
    if (fd_map_.contains(fd)) {
        fd_map_.erase(fd);
        // The internal wake fd lives in fd_map_ but was never counted.
        if (fd != monitor_->wake_fd_) {
            registered_fds_.fetch_sub(1, memory_order_relaxed);
        }
    }
    ::epoll_ctl(monitor_->epoll_fd_, EPOLL_CTL_DEL, fd, nullptr);
#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
    lock<mutex> lk(fd_mutex_);
    if (fd_map_.contains(fd)) {
        fd_map_.erase(fd);
        if (fd != monitor_->wake_pipe_.native_read_handle()) {
            registered_fds_.fetch_sub(1, memory_order_relaxed);
        }
    }
    wake();
#else
    lock<mutex> lk(fd_mutex_);
    if (fd_map_.contains(fd)) {
        fd_map_.erase(fd);
        registered_fds_.fetch_sub(1, memory_order_relaxed);
    }

    const auto eit = monitor_->fd_events_.find(fd);
    if (eit != monitor_->fd_events_.end()) {
        ::WSAEventSelect(fd, nullptr, 0);
        if (eit->second != nullptr) {
            // Do not CloseHandle here, the monitor thread may be waiting on this event.
            // Hand it over; the monitor closes it after rebuilding its wait set.
            monitor_->pending_close_.push_back(eit->second);
        }
        monitor_->fd_events_.erase(eit);
    }
    ::SetEvent(monitor_->wake_event_);
#endif
}

void reactor::wake() noexcept {
#ifdef NEFORCE_PLATFORM_LINUX
    constexpr uint64_t val = 1;
    ::write(monitor_->wake_fd_, &val, sizeof(val));
#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
    constexpr uint8_t val = 1;
    monitor_->wake_pipe_.write(&val, sizeof(val));
#else
    ::PostQueuedCompletionStatus(monitor_->iocp_handle_, 0, 0, nullptr);
#endif
}

size_t reactor::run() {
    reactor_scope scope{this};
    running_.fetch_add(1, memory_order_relaxed);
    size_t total = 0;

#if defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_BSD_LIKE)
    while (!stopped_.load(memory_order_acquire)) {
        const uint64_t deadline = next_timer_deadline();

        constexpr int max_poll_ms = 200;
        int timeout = max_poll_ms;
        if (deadline != numeric_traits<uint64_t>::max()) {
            const uint64_t n_ms = now_ms();
            if (deadline > n_ms) {
                const auto t = static_cast<int>(deadline - n_ms);
                timeout = t < max_poll_ms ? t : max_poll_ms;
            } else {
                timeout = 0;
            }
        }

        if (!has_pending_work()) {
            break;
        }

        total += run_one(timeout);
    }

#else
    bool expected_monitor = false;
    if (monitor_->monitor_running_.compare_exchange_strong(expected_monitor, true, memory_order_acq_rel)) {
        try {
            monitor_->monitor_thread_.start(&monitor::monitor_loop, monitor_.get());
        } catch (...) {
            monitor_->monitor_running_.store(false, memory_order_release);
        }
    }

    while (!stopped_.load(memory_order_acquire)) {
        const uint64_t deadline = next_timer_deadline();
        constexpr ::DWORD max_poll_ms = 200;
        ::DWORD timeout = max_poll_ms;
        if (deadline != numeric_traits<uint64_t>::max()) {
            const uint64_t n_ms = now_ms();
            if (deadline > n_ms) {
                const auto t = static_cast<::DWORD>(deadline - n_ms);
                timeout = t < max_poll_ms ? t : max_poll_ms;
            } else {
                timeout = 0;
            }
        }

        if (!has_pending_work()) {
            break;
        }

        total += run_one(static_cast<int>(timeout));
    }

    expected_monitor = true;
    if (monitor_->monitor_running_.compare_exchange_strong(expected_monitor, false, memory_order_acq_rel)) {
        ::SetEvent(monitor_->wake_event_);
        try {
            if (monitor_->monitor_thread_.joinable()) {
                monitor_->monitor_thread_.join();
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
        }
    }
#endif

    running_.fetch_sub(1, memory_order_relaxed);
    return total;
}

size_t reactor::run_one(int timeout_ms) {
    reactor_scope scope{this};
    // wait up to timeout_ms for ONE ready handler.
#ifdef NEFORCE_PLATFORM_WINDOWS
    // Ensure monitor thread is running to translate WSA events -> IOCP completions.
    // run() starts the monitor internally, but direct run_one() callers (e.g. dns_client)
    // also need it — start it lazily on first use.
    bool expected_monitor = false;
    if (monitor_->monitor_running_.compare_exchange_strong(expected_monitor, true, memory_order_acq_rel)) {
        try {
            monitor_->monitor_thread_.start(&monitor::monitor_loop, monitor_.get());
        } catch (...) {
            monitor_->monitor_running_.store(false, memory_order_release);
        }
    }
#endif

    const uint64_t begin_ms = now_ms();

#ifdef NEFORCE_PLATFORM_LINUX
    if (kind_ == backend::completion && completion_queue_ != nullptr) {
        drain_completions();
    }
#endif

    for (;;) {
        {
            auto handler = external_queue_.try_pop();
            if (handler) {
                external_queue_count_.fetch_sub(1, memory_order_relaxed);
                (*handler)();
                outstanding_work_.fetch_sub(1, memory_order_relaxed);
                return 1;
            }
        }

        if (fire_expired_timer()) {
            return 1;
        }

        // return immediately instead of sleeping the timeout.
        if (!has_pending_work()) {
            return 0;
        }

        // Remaining budget of this call (negative = wait forever).
        int wait_ms = timeout_ms;
        if (timeout_ms >= 0) {
            const uint64_t elapsed_ms = now_ms() - begin_ms;
            if (compare_greater_equal(elapsed_ms, timeout_ms)) {
                return 0;
            }
            wait_ms = static_cast<int>(static_cast<uint64_t>(timeout_ms) - elapsed_ms);
        }

        size_t count = 0;

#ifdef NEFORCE_PLATFORM_LINUX
        constexpr int max_events = 128;
        ::epoll_event events[max_events];

        const int n = ::epoll_wait(monitor_->epoll_fd_, events, max_events, wait_ms);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 0;
        }

        for (int i = 0; i < n; ++i) {
            const int fd = events[i].data.fd;
            if (fd == monitor_->wake_fd_) {
                uint64_t dummy = 0;
                ::read(monitor_->wake_fd_, &dummy, sizeof(dummy));
                continue;
            }
            // Dispatch on a copy: the callback may call remove_fd() or re-register the same fd from inside the callback,
            // which erases/replaces the stored callback and would otherwise destroy the object currently executing.
            fd_callback cb;
            {
                lock<mutex> lk(fd_mutex_);
                const auto it = fd_map_.find(fd);
                if (it != fd_map_.end()) {
                    cb = it->second.callback;
                }
            }
            if (cb) {
                cb(fd, static_cast<epoll_event>(events[i].events), error_code{});
                ++count;
            }
        }

#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
        vector<::pollfd> pfds;
        vector<native_handle_type> fds;
        {
            lock<mutex> lk(fd_mutex_);
            pfds.reserve(fd_map_.size());
            fds.reserve(fd_map_.size());
            for (const auto& pair: fd_map_) {
                ::pollfd pfd{};
                pfd.fd = pair.first;
                if ((pair.second.events & epoll_event::in) != epoll_event::none) {
                    pfd.events |= POLLIN;
                }
                if ((pair.second.events & epoll_event::out) != epoll_event::none) {
                    pfd.events |= POLLOUT;
                }
                pfds.push_back(pfd);
                fds.push_back(pair.first);
            }
        }

        const int n = ::poll(pfds.data(), static_cast<::nfds_t>(pfds.size()), wait_ms);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 0;
        }

        for (size_t i = 0; i < pfds.size(); ++i) {
            if (pfds[i].revents == 0) {
                continue;
            }
            const int fd = fds[i];
            if (fd == monitor_->wake_pipe_.native_read_handle()) {
                char buf[64];
                while (monitor_->wake_pipe_.read(buf, sizeof(buf)) > 0) {
                }
                continue;
            }

            epoll_event events = epoll_event::none;
            if ((pfds[i].revents & POLLIN) != 0) {
                events = events | epoll_event::in;
            }
            if ((pfds[i].revents & POLLOUT) != 0) {
                events = events | epoll_event::out;
            }
            if ((pfds[i].revents & (POLLERR | POLLHUP)) != 0) {
                events = events | epoll_event::in | epoll_event::out;
            }

            fd_callback cb;
            {
                lock<mutex> lk(fd_mutex_);
                const auto it = fd_map_.find(fd);
                if (it != fd_map_.end()) {
                    cb = it->second.callback;
                }
            }
            if (cb) {
                cb(fd, events, error_code{});
                ++count;
            }
        }

#else
        ::DWORD bytes = 0;
        ::ULONG_PTR key = 0;
        ::LPOVERLAPPED overlapped = nullptr;
        const ::DWORD t = (wait_ms < 0) ? numeric_traits<::DWORD>::max() : static_cast<::DWORD>(wait_ms);
        const ::BOOL ok = ::GetQueuedCompletionStatus(monitor_->iocp_handle_, &bytes, &key, &overlapped, t);

        if (overlapped != nullptr) {
            const auto fit = monitor_->file_completions_.find(key);
            if (fit != monitor_->file_completions_.end()) {
                error_code ec;
                if (ok == FALSE && ::GetLastError() != ERROR_OPERATION_ABORTED) {
                    ec = error_code(static_cast<int>(::GetLastError()), error_category::system());
                }
                // Dispatch on a copy: the completion may unregister itself from inside.
                const auto cb = fit->second;
                cb(ec, bytes, overlapped);
                ++count;
            }
        } else if (key != 0 && ok == TRUE) {
            const int fd = static_cast<int>(key);
            const auto events = static_cast<epoll_event>(bytes);

            // Dispatch on a copy, taken under fd_mutex_ so a concurrent add_fd()/remove_fd()
            // cannot free the entry while it is being copied; see the Linux branch above.
            fd_callback cb;
            {
                lock<mutex> lk(fd_mutex_);
                const auto it = fd_map_.find(fd);
                if (it != fd_map_.end()) {
                    cb = it->second.callback;
                }
            }
            if (cb) {
                cb(fd, events, error_code{});
                ++count;
            }
        }
#endif

        if (count > 0) {
            return count;
        }
        // Spurious wakeup (e.g. the wake fd signalled by post() before the handler became visible):
        // retry until work is dispatched or the deadline expires.
    }
}

size_t reactor::poll() {
    size_t total = 0;
    size_t n = 0;
    do {
        n = run_one(0);
        total += n;
    } while (n > 0);
    return total;
}

size_t reactor::drain() {
    // Enter the stopped state first:
    // no iteration of run() may start a new fd wait while the queues below are being emptied.
    stopped_.store(true, memory_order_release);

    size_t total = 0;
    for (;;) {
        const size_t handlers = drain_handlers(numeric_traits<size_t>::max());
        size_t timers = 0;
        while (fire_expired_timer()) {
            ++timers;
        }
        total += handlers + timers;
        if (handlers == 0 && timers == 0) {
            return total;
        }
    }
}

void reactor::run_pool(const size_t n) {
    {
        lock<mutex> lk(pool_mutex_);
        for (size_t i = 0; i < n; ++i) {
            pool_threads_.emplace_back([this] {
                try {
                    run();
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception& e) {
                    NEFORCE_REPORT_EXCEPTION(e);
                }
            });
        }
    }
}

void reactor::stop() {
    if (stopped_.load(memory_order_acquire)) {
        return;
    }

    stopped_.store(true, memory_order_release);

    for (int i = 0; i < 256; ++i) {
        wake();
    }

    vector<thread> to_join;
    {
        lock<mutex> lk(pool_mutex_);
        to_join.swap(pool_threads_);
    }

    for (auto& t: to_join) {
        if (t.joinable()) {
            t.join();
        }
    }
}

reactor::executor reactor::get_executor() noexcept { return executor(*this); }


#ifdef NEFORCE_STANDARD_20
namespace {
    // TODO: using socket_base instead.

    error_code socket_error() noexcept {
#    ifdef NEFORCE_PLATFORM_WINDOWS
        return error_code(::WSAGetLastError(), system_category());
#    else
        return error_code(errno, system_category());
#    endif
    }

    long socket_recv(const reactor::native_handle_type handle, void* const data, const size_t size) noexcept {
#    ifdef NEFORCE_PLATFORM_WINDOWS
        return ::recv(static_cast<SOCKET>(handle), static_cast<char*>(data), static_cast<int>(size), 0);
#    else
        return ::recv(handle, data, size, 0);
#    endif
    }

    long socket_send(const reactor::native_handle_type handle, const void* const data, const size_t size) noexcept {
#    ifdef NEFORCE_PLATFORM_WINDOWS
        return ::send(static_cast<SOCKET>(handle), static_cast<const char*>(data), static_cast<int>(size), 0);
#    elif defined(NEFORCE_PLATFORM_LINUX)
        return ::send(handle, data, size, MSG_NOSIGNAL);
#    else
        return ::send(handle, data, size, 0);
#    endif
    }

    reactor::native_handle_type socket_accept(const reactor::native_handle_type handle) noexcept {
#    ifdef NEFORCE_PLATFORM_WINDOWS
        return static_cast<reactor::native_handle_type>(::accept(static_cast<SOCKET>(handle), nullptr, nullptr));
#    else
        return ::accept(handle, nullptr, nullptr);
#    endif
    }

    int socket_connect(const reactor::native_handle_type handle, const void* const address,
                       const int32_t length) noexcept {
#    ifdef NEFORCE_PLATFORM_WINDOWS
        return ::connect(static_cast<SOCKET>(handle), static_cast<const sockaddr*>(address), length);
#    else
        return ::connect(handle, static_cast<const sockaddr*>(address), static_cast<socklen_t>(length));
#    endif
    }

    bool connect_in_progress() noexcept {
#    ifdef NEFORCE_PLATFORM_WINDOWS
        return ::WSAGetLastError() == WSAEWOULDBLOCK;
#    else
        return errno == EINPROGRESS;
#    endif
    }

    int socket_pending_error(const reactor::native_handle_type handle) noexcept {
        int error = 0;
#    ifdef NEFORCE_PLATFORM_WINDOWS
        int length = sizeof(error);
        ::getsockopt(static_cast<SOCKET>(handle), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length);
#    else
        socklen_t length = sizeof(error);
        ::getsockopt(handle, SOL_SOCKET, SO_ERROR, &error, &length);
#    endif
        return error;
    }

    struct reactor_wait_state {
        enum : int {
            phase_pending = 0,
            phase_suspended = 1,
            phase_completed = 2,
            phase_abandoned = 3
        };

        reactor* ctx{nullptr};
        reactor::native_handle_type handle{0};
        coroutine_handle<> continuation{};
        atomic<int> phase{phase_pending};
        error_code error{};
        uint32_t events{0};

        void complete(const error_code ec, const uint32_t ev) noexcept {
            int expected = phase_pending;
            if (phase.compare_exchange_strong(expected, phase_completed, memory_order_acq_rel)) {
                error = ec;
                events = ev;
                return;
            }
            expected = phase_suspended;
            if (phase.compare_exchange_strong(expected, phase_completed, memory_order_acq_rel)) {
                error = ec;
                events = ev;
                if (continuation) {
                    continuation.resume();
                }
            }
        }

        void abandon() noexcept {
            int expected = phase_pending;
            if (phase.compare_exchange_strong(expected, phase_abandoned, memory_order_acq_rel)) {
                return;
            }
            expected = phase_suspended;
            phase.compare_exchange_strong(expected, phase_abandoned, memory_order_acq_rel);
        }

        NEFORCE_NODISCARD bool completed() const noexcept {
            return phase.load(memory_order_acquire) == phase_completed;
        }
    };

    struct reactor_wait_awaiter {
        reactor* ctx{nullptr};
        reactor::native_handle_type handle{0};
        io_event interest{io_event::readable};
        cancellation_slot slot{};
        shared_ptr<reactor_wait_state> state{};

        NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

        ~reactor_wait_awaiter() {
            if (state) {
                state->abandon();
            }
        }

        template <typename Promise>
        bool await_suspend(coroutine_handle<Promise> continuation) {
            state = make_shared<reactor_wait_state>();
            state->ctx = ctx;
            state->handle = handle;
            state->continuation = continuation;

            const auto events = interest == io_event::readable ? epoll_event::in : epoll_event::out;
            try {
                ctx->add_fd(handle, events, [state = state](int, epoll_event ready, error_code ec) {
                    state->complete(ec, static_cast<uint32_t>(ready));
                });
            } catch (const system_exception& e) {
                state->phase.store(reactor_wait_state::phase_completed, memory_order_release);
                state->error = e.code();
                return false;
            }

            if (!slot.has_slot()) {
                slot = continuation.promise().make_cancellation_slot();
            }
            if (slot.has_slot()) {
                if (slot.is_cancelled()) {
                    ctx->remove_fd(handle);
                    state->phase.store(reactor_wait_state::phase_completed, memory_order_release);
                    state->error = make_operation_aborted();
                    return false;
                }
                slot.assign([state = state] {
                    state->ctx->remove_fd(state->handle);
                    state->complete(make_operation_aborted(), 0);
                });
            }

            int expected = reactor_wait_state::phase_pending;
            if (!state->phase.compare_exchange_strong(expected, reactor_wait_state::phase_suspended,
                                                      memory_order_acq_rel)) {
                return false;
            }
            return true;
        }

        result<io_event> await_resume() {
            try {
                ctx->remove_fd(handle);
            } catch (const exception&) {
            }
            static_cast<void>(state->phase.load(memory_order_acquire));
            if (state->error) {
                return unexpected(state->error);
            }
            return (state->events & static_cast<uint32_t>(epoll_event::in)) != 0 ? io_event::readable
                                                                                 : io_event::writable;
        }
    };
} // namespace


task<result<io_event>> reactor::async_wait(const native_handle_type handle, const io_event interest,
                                           cancellation_slot slot) {
    co_return co_await reactor_wait_awaiter{this, handle, interest, _NEFORCE move(slot)};
}

task<result<size_t>> reactor::async_submit(io_request request, cancellation_slot slot) {
#    ifdef NEFORCE_PLATFORM_LINUX
    if (kind_ == backend::completion && completion_queue_ != nullptr) {
        if ((request.type == io_request::kind::read || request.type == io_request::kind::write) && request.size == 0) {
            co_return 0;
        }
        co_return co_await completion_awaiter{this, request, _NEFORCE move(slot)};
    }
#    endif
    switch (request.type) {
        case io_request::kind::read: {
            NEFORCE_CO_TRYV(co_await async_wait(request.handle, io_event::readable, slot));
            const long read = socket_recv(request.handle, request.data, request.size);
            if (read < 0) {
                co_return unexpected(socket_error());
            }
            co_return static_cast<size_t>(read);
        }
        case io_request::kind::write: {
            NEFORCE_CO_TRYV(co_await async_wait(request.handle, io_event::writable, slot));
            const long written = socket_send(request.handle, request.data, request.size);
            if (written < 0) {
                co_return unexpected(socket_error());
            }
            co_return static_cast<size_t>(written);
        }
        case io_request::kind::accept: {
            NEFORCE_CO_TRYV(co_await async_wait(request.handle, io_event::readable, slot));
            const auto accepted = socket_accept(request.handle);
            if (accepted == static_cast<native_handle_type>(-1)) {
                co_return unexpected(socket_error());
            }
            co_return static_cast<size_t>(accepted);
        }
        case io_request::kind::connect: {
            if (request.address != nullptr &&
                socket_connect(request.handle, request.address, request.address_length) == 0) {
                co_return 0;
            }
            if (!connect_in_progress()) {
                co_return unexpected(socket_error());
            }
            NEFORCE_CO_TRYV(co_await async_wait(request.handle, io_event::writable, slot));
            const int pending = socket_pending_error(request.handle);
            if (pending != 0) {
                co_return unexpected(error_code(pending, system_category()));
            }
            co_return 0;
        }
    }
    co_return unexpected(make_error_code(errc::invalid_argument));
}
#endif

NEFORCE_END_NAMESPACE__
