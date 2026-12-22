#include <NeForce/logging/logger.hpp>
#include "logging_gate.hpp"
#include <ctime>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <pthread.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
#ifdef NEFORCE_PLATFORM_POSIX
    struct reader_slot {
        alignas(64) atomic<bool> active{false};
    };

    struct fork_gate_state {
        mutex mutex_;
        condition_variable cv_;
        atomic<int> state{0};
        vector<reader_slot*> slots;
        vector<reader_slot*> free_slots;
    };

    fork_gate_state& fork_gate() noexcept {
        // NOLINTNEXTLINE(bugprone-unhandled-exception-at-new)
        static auto* gate = new fork_gate_state();
        return *gate;
    }

    reader_slot* register_reader_slot(fork_gate_state& gate) {
        lock<mutex> lock(gate.mutex_);
        if (!gate.free_slots.empty()) {
            auto* slot = gate.free_slots.back();
            gate.free_slots.pop_back();
            return slot;
        }
        // NOLINTNEXTLINE(bugprone-unhandled-exception-at-new)
        auto* slot = new reader_slot();
        gate.slots.push_back(slot);
        return slot;
    }

    struct reader_slot_holder {
        reader_slot* slot{nullptr};

        ~reader_slot_holder() {
            if (slot == nullptr) {
                return;
            }
            slot->active.store(false);
            try {
                auto& gate = fork_gate();
                lock<mutex> lock(gate.mutex_);
                gate.free_slots.push_back(slot);
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // Thread teardown must not terminate the process on a gate bookkeeping failure.
            }
        }
    };

    reader_slot* current_reader_slot(fork_gate_state& gate) {
        thread_local reader_slot_holder holder;
        if (holder.slot == nullptr) {
            holder.slot = register_reader_slot(gate);
        }
        return holder.slot;
    }

    bool writer_ready(fork_gate_state& gate) {
        for (const auto* slot: gate.slots) {
            if (slot->active.load()) {
                return false;
            }
        }
        return true;
    }

    void notify_gate_waiters(fork_gate_state& gate) noexcept {
        try {
            lock<mutex> lock(gate.mutex_);
            gate.cv_.notify_all();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Notification failure is non-fatal for the gate protocol.
        }
    }

    void fork_gate_read_lock() noexcept {
        try {
            auto& gate = fork_gate();
            auto* const slot = current_reader_slot(gate);
            for (;;) {
                while (gate.state.load() != 0) {
                    unique_lock<mutex> lock(gate.mutex_);
                    gate.cv_.wait(lock, [&gate] { return gate.state.load() == 0; });
                }
                slot->active.store(true);
                if (gate.state.load() == 0) {
                    return;
                }
                slot->active.store(false);
                notify_gate_waiters(gate);
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // The logging gate must not throw through logging or fork callbacks.
        }
    }

    void fork_gate_read_unlock() noexcept {
        try {
            auto& gate = fork_gate();
            auto* const slot = current_reader_slot(gate);
            slot->active.store(false);
            if (gate.state.load() != 0) {
                notify_gate_waiters(gate);
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // The logging gate must not throw through logging or fork callbacks.
        }
    }

    void fork_gate_write_lock() noexcept {
        try {
            auto& gate = fork_gate();
            unique_lock<mutex> lock(gate.mutex_);
            gate.state.store(1);
            gate.cv_.wait(lock, [&gate] { return writer_ready(gate); });
            gate.state.store(2);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Fork callbacks must not propagate gate locking failures.
        }
    }

    void fork_gate_write_unlock() noexcept {
        try {
            auto& gate = fork_gate();
            lock<mutex> lock(gate.mutex_);
            gate.state.store(0);
            gate.cv_.notify_all();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Fork callbacks must not propagate gate unlocking failures.
        }
    }

    thread_local int logging_gate_depth = 0;
    thread_local bool logging_gate_write_held = false;
    thread_local bool logging_gate_suspended = false;
#endif

    shared_ptr<source_location_storage> make_location_storage(const source_location& loc) {
        const string_view file(loc.file_name());
        const string_view func(loc.func_name());
        thread_local string last_file;
        thread_local string last_func;
        thread_local uint32_t last_line = 0;
        thread_local uint32_t last_column = 0;
        thread_local shared_ptr<source_location_storage> last_storage;
        if (last_storage && last_line == loc.line() && last_column == loc.column() && last_file.view() == file &&
            last_func.view() == func) {
            return last_storage;
        }
        auto storage = make_shared<source_location_storage>();
        storage->file = file;
        storage->func = func;
        last_file = file;
        last_func = func;
        last_line = loc.line();
        last_column = loc.column();
        last_storage = storage;
        return storage;
    }

    constexpr unsigned accepted_shard_count = 16;

    struct accepted_shard_pool {
        mutex mutex_;
        bool used[accepted_shard_count]{};
    };

    accepted_shard_pool& shard_pool() noexcept {
        // NOLINTNEXTLINE(bugprone-unhandled-exception-at-new)
        static auto* pool = new accepted_shard_pool();
        return *pool;
    }

    struct accepted_shard_holder {
        unsigned index{accepted_shard_count};

        ~accepted_shard_holder() {
            if (index >= accepted_shard_count) {
                return;
            }
            try {
                auto& pool = shard_pool();
                lock<mutex> lock(pool.mutex_);
                pool.used[index] = false;
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // Thread teardown must not terminate the process on a pool bookkeeping failure.
            }
        }
    };

    vector<logger*>& live_loggers() {
        static auto* loggers = new vector<logger*>();
        return *loggers;
    }

    vector<shared_ptr<thread_pool>>* orphaned_thread_pools() {
        static auto* pools = new vector<shared_ptr<thread_pool>>();
        return pools;
    }

    // How long flush() waits for the background drain task to hand the queued events to the sinks.
    // The wait is a safety net only: a healthy pool answers in microseconds.
    constexpr int64_t flush_wait_seconds = 5;
    // Re-poke interval while flush() waits for the drain task to acknowledge.
    constexpr int64_t flush_repoke_ms = 20;

    // Avoid touching mdc's thread_local map on the hot path until MDC is actually used.
    atomic<bool> mdc_ever_used{false};

    struct emit_frame {
        const logger* owner;
        const emit_frame* previous;
    };

    struct thread_logging_state {
        const emit_frame* active_frames{nullptr};
        accepted_shard_holder shard_holder;
        thread::id tid;
        int64_t cached_second{-1};
        datetime cached_datetime;

        thread_logging_state() noexcept :
        tid(this_thread::id()) {}
    };

    thread_logging_state& thread_logging() noexcept {
        thread_local thread_logging_state state;
        return state;
    }

    const datetime& current_datetime(thread_logging_state& state) noexcept {
        const auto now_second = static_cast<int64_t>(::time(nullptr));
        if (now_second != state.cached_second) {
            state.cached_second = now_second;
            state.cached_datetime = datetime::now();
        }
        return state.cached_datetime;
    }

    unsigned current_accepted_shard(thread_logging_state& state) noexcept {
        auto& holder = state.shard_holder;
        if (holder.index < accepted_shard_count) {
            return holder.index;
        }
        try {
            auto& pool = shard_pool();
            lock<mutex> lock(pool.mutex_);
            for (unsigned i = 0; i < accepted_shard_count; ++i) {
                if (!pool.used[i]) {
                    pool.used[i] = true;
                    holder.index = i;
                    return i;
                }
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Fall back to the shared atomic counter if shard bookkeeping is unavailable.
        }
        return accepted_shard_count;
    }

    bool is_emitting_on_this_thread(const logger* owner, const emit_frame* frames) {
        for (const auto* frame = frames; frame != nullptr; frame = frame->previous) {
            if (frame->owner == owner) {
                return true;
            }
        }
        return false;
    }

    bool is_emitting_on_this_thread(const logger* owner) {
        return is_emitting_on_this_thread(owner, thread_logging().active_frames);
    }

    class emit_guard {
    public:
        explicit emit_guard(const logger* owner) :
        emit_guard(owner, &thread_logging().active_frames) {}

        emit_guard(const logger* owner, const emit_frame** slot) :
        slot_(slot),
        frame_{owner, *slot} {
            *slot_ = &frame_;
        }

        ~emit_guard() { *slot_ = frame_.previous; }

        emit_guard(const emit_guard&) = delete;
        emit_guard& operator=(const emit_guard&) = delete;

    private:
        const emit_frame** slot_;
        emit_frame frame_;
    };
} // namespace


NEFORCE_BEGIN_INNER__

void logging_gate_enter() noexcept {
#ifdef NEFORCE_PLATFORM_POSIX
    if (logging_gate_depth++ == 0 && !logging_gate_write_held) {
        fork_gate_read_lock();
    }
#endif
}

void logging_gate_leave() noexcept {
#ifdef NEFORCE_PLATFORM_POSIX
    if (logging_gate_depth > 0 && --logging_gate_depth == 0 && !logging_gate_write_held) {
        fork_gate_read_unlock();
    }
#endif
}

NEFORCE_END_INNER__


flat_unordered_map<string, string>& mdc::storage() {
    thread_local flat_unordered_map<string, string> m;
    return m;
}

void mdc::put(const string& key, string value) {
    mdc_ever_used.store(true, memory_order_release);
    storage()[key] = move(value);
}

string mdc::get(const string& key) {
    auto& m = storage();
    const auto it = m.find(key);
    return it != m.end() ? it->second : "";
}

void mdc::remove(const string& key) { storage().erase(key); }

void mdc::clear() { storage().clear(); }

bool mdc::empty() { return storage().empty(); }

flat_unordered_map<string, string> mdc::snapshot() { return storage(); }

logger::logger(string name) :
name_(move(name)) {
    inner::logging_gate_guard gate;
    ensure_atfork_registered();
    live_loggers().push_back(this);
}

logger::~logger() {
    inner::logging_gate_guard gate;
    try {
        disable_async();
        clear_sinks();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // A logger destructor must never let an unknown sink exception escape.
    }

    auto& loggers = live_loggers();
    for (size_t i = 0; i < loggers.size(); ++i) {
        if (loggers[i] == this) {
            loggers.erase(loggers.begin() + static_cast<ptrdiff_t>(i));
            break;
        }
    }
}

void logger::update_effective_level() {
    const log_level explicit_level = explicit_level_.load(memory_order_acquire);
    if (explicit_level == INHERIT) {
        const logger* const parent = parent_.load(memory_order_acquire);
        effective_level_.store(parent != nullptr ? parent->effective_level() : log_level::INFO, memory_order_release);
    } else {
        effective_level_.store(explicit_level, memory_order_release);
    }

    vector<shared_ptr<logger>> snapshot;
    {
        lock<mutex> children_lock(children_mutex_);
        snapshot = children_;
    }

    const log_level effective = effective_level_.load(memory_order_acquire);
    for (const auto& child: snapshot) {
        if (child->level() == INHERIT) {
            child->propagate_effective_level(effective);
        }
    }
}

void logger::propagate_effective_level(const log_level new_effective) {
    effective_level_.store(new_effective, memory_order_release);

    vector<shared_ptr<logger>> snapshot;
    {
        lock<mutex> children_lock(children_mutex_);
        snapshot = children_;
    }

    for (const auto& child: snapshot) {
        if (child->level() == INHERIT) {
            child->propagate_effective_level(new_effective);
        }
    }
}

void logger::register_child(shared_ptr<logger> child) {
    child->parent_.store(this, memory_order_release);
    child->update_effective_level();
    lock<mutex> children_lock(children_mutex_);
    children_.push_back(move(child));
}

void logger::set_level(const log_level level) {
    inner::logging_gate_guard gate;
    explicit_level_.store(level, memory_order_release);
    update_effective_level();
}

void logger::add_sink(shared_ptr<log_sink> sink) {
    inner::logging_gate_guard gate;
    lock<mutex> sinks_lock(sinks_mutex_);
    if (current_sinks_) {
        retired_sinks_.push_back(current_sinks_);
    }
    auto next = make_shared<sink_snapshot>();
    if (current_sinks_) {
        next->sinks = current_sinks_->sinks;
        next->all_thread_safe = current_sinks_->all_thread_safe;
        next->all_fork_safe = current_sinks_->all_fork_safe;
    }
    next->all_thread_safe = next->all_thread_safe && sink->is_thread_safe();
    next->all_fork_safe = next->all_fork_safe && sink->is_fork_safe();
    next->sinks.push_back(move(sink));
    current_sinks_ = next;
    sinks_.store(next.get(), memory_order_release);
}

void logger::clear_sinks() {
    inner::logging_gate_guard gate;
    lock<mutex> sinks_lock(sinks_mutex_);
    if (current_sinks_) {
        retired_sinks_.push_back(current_sinks_);
    }
    current_sinks_ = make_shared<sink_snapshot>();
    sinks_.store(current_sinks_.get(), memory_order_release);
}

void logger::set_filter(function<bool(const log_event&)> filter) {
    inner::logging_gate_guard gate;
    lock<mutex> filter_lock(filter_mutex_);
    const bool active = static_cast<bool>(filter);
    filter_ = move(filter);
    if (active) {
        hot_flags_.fetch_or(hot_filter, memory_order_acq_rel);
    } else {
        hot_flags_.fetch_and(~hot_filter, memory_order_acq_rel);
    }
}

void logger::add_context(const string& key, string value) {
    inner::logging_gate_guard gate;
    hot_flags_.fetch_or(hot_context_used, memory_order_acq_rel);
    lock<mutex> context_lock(context_mutex_);
    auto new_data = make_shared<flat_unordered_map<string, string>>(*context_data_);
    (*new_data)[key] = move(value);
    const bool active = !new_data->empty();
    context_data_ = move(new_data);
    if (active) {
        hot_flags_.fetch_or(hot_context, memory_order_acq_rel);
    } else {
        hot_flags_.fetch_and(~hot_context, memory_order_acq_rel);
    }
}

void logger::remove_context(const string& key) {
    inner::logging_gate_guard gate;
    lock<mutex> context_lock(context_mutex_);
    if (context_data_->find(key) == context_data_->end()) {
        return;
    }
    auto new_data = make_shared<flat_unordered_map<string, string>>(*context_data_);
    new_data->erase(key);
    const bool active = !new_data->empty();
    context_data_ = move(new_data);
    if (active) {
        hot_flags_.fetch_or(hot_context, memory_order_acq_rel);
    } else {
        hot_flags_.fetch_and(~hot_context, memory_order_acq_rel);
    }
}

void logger::clear_context() {
    inner::logging_gate_guard gate;
    lock<mutex> context_lock(context_mutex_);
    context_data_ = make_shared<flat_unordered_map<string, string>>();
    hot_flags_.fetch_and(~hot_context, memory_order_acq_rel);
}

void logger::enable_async(shared_ptr<thread_pool> pool, const size_t queue_size, const overflow_policy policy) {
    inner::logging_gate_guard gate;
    lock<mutex> pool_lock(pool_mutex_);
    if (async_.load(memory_order_acquire)) {
        disable_async_impl();
    }

    {
        lock<mutex> queue_lock(queue_mutex_);
        async_queue_ = bounded_queue<log_event>(queue_size == 0 ? 1 : queue_size);
        drain_scheduled_.store(false, memory_order_release);
        flush_requested_.store(false, memory_order_release);
    }
    overflow_.store(policy, memory_order_release);

    const bool own_pool = pool == nullptr;
    auto new_pool = own_pool ? make_shared<thread_pool>() : move(pool);
    if (!new_pool->running()) {
        new_pool->start(2);
    }

    thread_pool_ = move(new_pool);
    owns_pool_ = own_pool;
    running_.store(true, memory_order_release);
    async_.store(true, memory_order_release);
    hot_flags_.fetch_or(hot_async, memory_order_acq_rel);
}

void logger::disable_async() {
    inner::logging_gate_guard gate;
    lock<mutex> pool_lock(pool_mutex_);
    disable_async_impl();
}

void logger::disable_async_impl() {
    if (!async_.load(memory_order_acquire)) {
        return;
    }

    running_.store(false, memory_order_release);
    async_.store(false, memory_order_release);
    hot_flags_.fetch_and(~hot_async, memory_order_acq_rel);
    queue_cv_.notify_all();

    // Join the drain task before touching the queue or the sinks:
    // a running drain still needs queue_mutex_ and sinks_mutex_,
    // and the pool can only stop once that task has returned.
    const auto pool = thread_pool_;
    if (pool && pool->running()) {
        if (owns_pool_) {
            pool->stop();
        } else {
            unique_lock<mutex> queue_lock(queue_mutex_);
            while (drain_scheduled_.load(memory_order_acquire) && pool->running()) {
                queue_cv_.wait_for(queue_lock, milliseconds(50));
            }
        }
    }

    vector<log_event> remaining;
    {
        lock<mutex> queue_lock(queue_mutex_);
        while (!async_queue_.empty()) {
            remaining.push_back(async_queue_.pop());
        }
        drain_scheduled_.store(false, memory_order_release);
        queue_cv_.notify_all();
    }

    write_events(remaining);

    if (flush_requested_.exchange(false, memory_order_acq_rel)) {
        lock<mutex> flush_lock(flush_mutex_);
        flush_cv_.notify_all();
    }
}

void logger::enqueue_async(log_event&& event) {
    inner::logging_gate_guard gate;
    unique_lock<mutex> queue_lock(queue_mutex_);

    if (!async_.load(memory_order_acquire)) {
        queue_lock.unlock_quiet();
        process_event_direct(event);
        return;
    }

    if (async_queue_.full()) {
        switch (overflow_.load(memory_order_acquire)) {
            case overflow_policy::block: {
                queue_cv_.wait(queue_lock,
                               [this] { return !async_queue_.full() || !running_.load(memory_order_acquire); });
                if (!running_.load(memory_order_acquire) || !async_.load(memory_order_acquire)) {
                    // Asynchronous delivery is shutting down:
                    // write the event now instead of dropping it while its producer is parked on a full queue.
                    queue_lock.unlock_quiet();
                    process_event_direct(event);
                    return;
                }
                break;
            }
            case overflow_policy::discard: {
                dropped_events_.fetch_add(1, memory_order_relaxed);
                return;
            }
            case overflow_policy::overrun_oldest: {
                ignore = async_queue_.pop();
                dropped_events_.fetch_add(1, memory_order_relaxed);
                break;
            }
        }
    }

    async_queue_.push(move(event));
    if (drain_waiting_.load(memory_order_acquire)) {
        queue_cv_.notify_all();
    }
    queue_lock.unlock_quiet();

    if (!submit_drain()) {
        drain_events();
    }
}

bool logger::submit_drain() {
    inner::logging_gate_guard gate;
    bool expected = false;
    if (!drain_scheduled_.compare_exchange_strong(expected, true, memory_order_acq_rel)) {
        return true;
    }

    shared_ptr<thread_pool> pool;
    {
        lock<mutex> pool_lock(pool_mutex_);
        pool = thread_pool_;
    }

    if (pool && async_.load(memory_order_acquire) && pool->running()) {
        try {
            const auto submitted = pool->submit_task([this] { drain_events(); });
            const bool dropped = submitted.task_info &&
                                 submitted.task_info->status.load(memory_order_relaxed) == task_info::status::failed;
            if (!dropped) {
                return true;
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Fall through to the synchronous drain below when submitting fails.
        }
    }

    drain_scheduled_.store(false, memory_order_release);
    return false;
}

void logger::drain_events() {
    try {
        vector<log_event> events;
        for (;;) {
            events.clear();
            bool should_flush = false;
            {
                inner::logging_gate_guard gate;
                {
                    lock<mutex> queue_lock(queue_mutex_);
                    while (!async_queue_.empty()) {
                        events.push_back(async_queue_.pop());
                    }
                    queue_cv_.notify_all();
                    should_flush = flush_requested_.load(memory_order_acquire);
                }

                if (!events.empty() || should_flush) {
                    write_events(events);
                }
                if (should_flush) {
                    flush_sinks();
                }

                if (flush_requested_.exchange(false, memory_order_acq_rel)) {
                    lock<mutex> flush_lock(flush_mutex_);
                    flush_cv_.notify_all();
                }
            }

            unique_lock<mutex> queue_lock(queue_mutex_);
            if (!async_queue_.empty() || flush_requested_.load(memory_order_acquire)) {
                continue;
            }
            if (!running_.load(memory_order_acquire) || !async_.load(memory_order_acquire)) {
                drain_scheduled_.store(false, memory_order_release);
                queue_cv_.notify_all();
                return;
            }

            drain_waiting_.store(true, memory_order_release);
            queue_cv_.wait_for(queue_lock, milliseconds(1), [this] {
                return !async_queue_.empty() || flush_requested_.load(memory_order_acquire) ||
                       !running_.load(memory_order_acquire);
            });
            drain_waiting_.store(false, memory_order_release);
            if (!async_queue_.empty() || flush_requested_.load(memory_order_acquire)) {
                continue;
            }

            // Stay the only drain task while more events are pending:
            // releasing the flag here would let a second drain task write the newer batch ahead of this one.
            drain_scheduled_.store(false, memory_order_release);
            queue_cv_.notify_all();
            return;
        }
    } catch (const exception& e) {
        clear_drain_state();
        NEFORCE_REPORT_EXCEPTION(e);
    } catch (...) {
        clear_drain_state();
        NEFORCE_REPORT_EXCEPTION(exception("Async log drain failed"));
    }
}

void logger::clear_drain_state() {
    inner::logging_gate_guard gate;
    lock<mutex> queue_lock(queue_mutex_);
    drain_scheduled_.store(false, memory_order_release);
    queue_cv_.notify_all();
}

void logger::write_events(const vector<log_event>& events) {
    inner::logging_gate_guard gate;
    if (events.empty()) {
        return;
    }

    const auto* const sinks = sinks_.load(memory_order_acquire);
    if (sinks == nullptr || sinks->sinks.empty() || is_emitting_on_this_thread(this)) {
        return;
    }

    emit_guard guard(this);
    const auto emit_all = [&] {
        for (const auto& event: events) {
            for (const auto& sink: sinks->sinks) {
                try {
                    sink->log(event);
                } catch (const exception& e) {
                    sink_errors_.fetch_add(1, memory_order_relaxed);
                    NEFORCE_REPORT_EXCEPTION(e);
                } catch (...) {
                    sink_errors_.fetch_add(1, memory_order_relaxed);
                    NEFORCE_REPORT_EXCEPTION(exception("Log sink failed"));
                }
            }
        }
    };
    if (sinks->all_thread_safe) {
        emit_all();
    } else {
        lock<mutex> emit_lock(emit_mutex_);
        emit_all();
    }
}

void logger::flush_sinks() {
    inner::logging_gate_guard gate;
    const auto* const sinks = sinks_.load(memory_order_acquire);
    if (sinks == nullptr || sinks->sinks.empty() || is_emitting_on_this_thread(this)) {
        return;
    }

    emit_guard guard(this);
    const auto flush_all = [&] {
        for (const auto& sink: sinks->sinks) {
            try {
                sink->flush();
            } catch (const exception& e) {
                sink_errors_.fetch_add(1, memory_order_relaxed);
                NEFORCE_REPORT_EXCEPTION(e);
            } catch (...) {
                sink_errors_.fetch_add(1, memory_order_relaxed);
                NEFORCE_REPORT_EXCEPTION(exception("Log sink flush failed"));
            }
        }
    };
    if (sinks->all_thread_safe) {
        flush_all();
    } else {
        lock<mutex> emit_lock(emit_mutex_);
        flush_all();
    }
}

void logger::process_event_direct(const log_event& event, const sink_snapshot* sinks, void* frames_slot) {
    if (sinks == nullptr) {
        sinks = sinks_.load(memory_order_acquire);
    }
    if (sinks == nullptr) {
        return;
    }

    emit_guard guard(this, frames_slot != nullptr ? static_cast<const emit_frame**>(frames_slot)
                                                  : &thread_logging().active_frames);
    const auto emit = [&] {
        for (const auto& sink: sinks->sinks) {
            try {
                sink->log(event);
            } catch (const exception& e) {
                sink_errors_.fetch_add(1, memory_order_relaxed);
                NEFORCE_REPORT_EXCEPTION(e);
            } catch (...) {
                sink_errors_.fetch_add(1, memory_order_relaxed);
                NEFORCE_REPORT_EXCEPTION(exception("Log sink failed"));
            }
        }
    };
    if (sinks->all_thread_safe) {
        emit();
    } else {
        lock<mutex> emit_lock(emit_mutex_);
        emit();
    }
}

void logger::check_auto_flush() {
    inner::logging_gate_guard gate;
    const int64_t interval = auto_flush_ms_.load(memory_order_acquire);
    if (interval <= 0) {
        return;
    }

    const int64_t now = steady_clock::now().since_epoch().count();
    int64_t last = last_auto_flush_.load(memory_order_acquire);
    if (now - last < interval * 1000000) {
        return;
    }

    if (last_auto_flush_.compare_exchange_strong(last, now, memory_order_acq_rel)) {
        flush();
    }
}

void logger::reset_after_fork() {
    running_.store(false, memory_order_release);
    async_.store(false, memory_order_release);
    hot_flags_.fetch_and(~hot_async, memory_order_acq_rel);
    queue_cv_.notify_all();

    {
        lock<mutex> pool_lock(pool_mutex_);
        if (thread_pool_) {
            orphaned_thread_pools()->push_back(move(thread_pool_));
        }
        owns_pool_ = false;
    }

    {
        lock<mutex> queue_lock(queue_mutex_);
        while (!async_queue_.empty()) {
            ignore = async_queue_.pop();
        }
        drain_scheduled_.store(false, memory_order_release);
        flush_requested_.store(false, memory_order_release);
        queue_cv_.notify_all();
    }

    {
        lock<mutex> flush_lock(flush_mutex_);
        flush_cv_.notify_all();
    }
}

void logger::log(const log_level level, string msg, const source_location loc) {
    log_impl(level, move(msg), loc, nullptr);
}

void logger::log(const log_level level, const char* msg, const source_location loc) {
    log_impl(level, string(), loc, nullptr, msg == nullptr ? "" : msg);
}

void logger::log_impl(const log_level level, string msg, const source_location loc, string* recycle, const char* cstr,
                      const bool level_checked) {
    auto& tls = thread_logging();
    if ((!level_checked && !should_log(level)) || is_emitting_on_this_thread(this, tls.active_frames)) {
        return;
    }

    const auto* const current_sinks = sinks_.load(memory_order_acquire);
    const uint32_t hot = hot_flags_.load(memory_order_acquire);
    const bool fast_path = hot == 0 && !mdc_ever_used.load(memory_order_acquire) && current_sinks != nullptr &&
                           !current_sinks->sinks.empty() && current_sinks->all_thread_safe &&
                           current_sinks->all_fork_safe;

    log_event ev;
    ev.level = level;
    if (cstr != nullptr) {
        ev.message.append(cstr);
    } else {
        ev.message = move(msg);
    }
    ev.loc = loc;
    ev.dt = current_datetime(tls);
    ev.thread_id = tls.tid;
    ev.logger_name.append(name_.data(), name_.size());

    if (fast_path) {
        const unsigned shard = current_accepted_shard(tls);
        if (shard < accepted_shard_count) {
            auto& counter = accepted_shards_[shard].accepted;
            counter.store(counter.load(memory_order_relaxed) + 1, memory_order_relaxed);
        } else {
            accepted_events_.fetch_add(1, memory_order_relaxed);
        }
        process_event_direct(ev, current_sinks, static_cast<void*>(&tls.active_frames));
        if (recycle != nullptr) {
            *recycle = move(ev.message);
        }
        return;
    }

    inner::logging_gate_guard gate;

    shared_ptr<flat_unordered_map<string, string>> logger_ctx;
    if ((hot & hot_context) != 0) {
        lock<mutex> context_lock(context_mutex_);
        logger_ctx = context_data_;
    } else if ((hot & hot_context_used) != 0) {
        logger_ctx = empty_context_;
    }

    if (mdc_ever_used.load(memory_order_acquire) && !mdc::empty()) {
        auto merged = make_shared<flat_unordered_map<string, string>>(
                logger_ctx ? *logger_ctx : flat_unordered_map<string, string>());
        auto mdc_snap = mdc::snapshot();
        for (auto& entry: mdc_snap) {
            (*merged)[entry.first] = move(entry.second);
        }
        ev.context = move(merged);
    } else {
        ev.context = move(logger_ctx);
    }

    if ((hot & hot_filter) != 0) {
        lock<mutex> filter_lock(filter_mutex_);
        if (filter_) {
            bool accepted = false;
            try {
                accepted = filter_(ev);
            } catch (const exception& e) {
                filter_errors_.fetch_add(1, memory_order_relaxed);
                NEFORCE_REPORT_EXCEPTION(e);
            } catch (...) {
                filter_errors_.fetch_add(1, memory_order_relaxed);
                NEFORCE_REPORT_EXCEPTION(exception("Log filter failed"));
            }
            if (!accepted) {
                if (recycle != nullptr) {
                    *recycle = move(ev.message);
                }
                return;
            }
        }
    }

    const unsigned accepted_shard = current_accepted_shard(tls);
    if (accepted_shard < accepted_shard_count) {
        auto& counter = accepted_shards_[accepted_shard].accepted;
        counter.store(counter.load(memory_order_relaxed) + 1, memory_order_relaxed);
    } else {
        accepted_events_.fetch_add(1, memory_order_relaxed);
    }
    if (async_.load(memory_order_acquire)) {
        auto storage = make_location_storage(loc);
        ev.loc = source_location{storage->file.data(), storage->func.data(), loc.line(), loc.column()};
        ev.location_storage = move(storage);
        enqueue_async(move(ev));
    } else {
        process_event_direct(ev, nullptr, static_cast<void*>(&tls.active_frames));
        if (recycle != nullptr) {
            *recycle = move(ev.message);
        }
    }

    check_auto_flush();
}

void logger::flush() {
    inner::logging_gate_guard gate;
    if (is_emitting_on_this_thread(this)) {
        return;
    }

    shared_ptr<thread_pool> pool;
    {
        lock<mutex> pool_lock(pool_mutex_);
        pool = thread_pool_;
    }

    if (async_.load(memory_order_acquire) && pool && pool->running()) {
        unique_lock<mutex> flush_lock(flush_mutex_);
        {
            lock<mutex> queue_lock(queue_mutex_);
            flush_requested_.store(true, memory_order_release);
            queue_cv_.notify_all();
        }

        const auto deadline = steady_clock::now() + seconds(flush_wait_seconds);
        while (flush_requested_.load(memory_order_acquire) && running_.load(memory_order_acquire) &&
               steady_clock::now() < deadline) {
            submit_drain();
            flush_cv_.wait_for(flush_lock, milliseconds(flush_repoke_ms), [this] {
                return !flush_requested_.load(memory_order_acquire) || !running_.load(memory_order_acquire);
            });
        }
        flush_requested_.store(false, memory_order_release);
        flush_lock.unlock_quiet();
    }

    vector<log_event> remaining;
    {
        lock<mutex> queue_lock(queue_mutex_);
        while (!async_queue_.empty()) {
            remaining.push_back(async_queue_.pop());
        }
        queue_cv_.notify_all();
    }
    write_events(remaining);
    flush_sinks();
}

logger_statistics logger::statistics() const noexcept {
    uint64_t accepted = accepted_events_.load(memory_order_relaxed);
    for (const auto& shard: accepted_shards_) {
        accepted += shard.accepted.load(memory_order_relaxed);
    }
    return logger_statistics{accepted, dropped_events_.load(memory_order_relaxed),
                             sink_errors_.load(memory_order_relaxed), filter_errors_.load(memory_order_relaxed)};
}

logger_registry::logger_registry() {
    root_ = make_shared<logger>("root");
    loggers_["root"] = root_;
}

void logger::ensure_atfork_registered() {
#ifdef NEFORCE_PLATFORM_POSIX
    static mutex register_mutex;
    static bool registered = false;
    lock<mutex> lock(register_mutex);
    if (!registered) {
        ::pthread_atfork(&logger::atfork_prepare, &logger::atfork_parent, &logger::atfork_child);
        registered = true;
    }
#endif
}

void logger::atfork_prepare() {
#ifdef NEFORCE_PLATFORM_POSIX
    if (logging_gate_depth > 0) {
        fork_gate_read_unlock();
        logging_gate_suspended = true;
    }
    fork_gate_write_lock();
    logging_gate_write_held = true;
    try {
        inner::flush_file_sinks_for_fork();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // Fork preparation must never throw through pthread_atfork.
    }
#endif
}

void logger::atfork_parent() {
#ifdef NEFORCE_PLATFORM_POSIX
    logging_gate_write_held = false;
    fork_gate_write_unlock();
    if (logging_gate_suspended) {
        fork_gate_read_lock();
        logging_gate_suspended = false;
    }
#endif
}

void logger::atfork_child() {
#ifdef NEFORCE_PLATFORM_POSIX
    for (auto* log: live_loggers()) {
        log->reset_after_fork();
    }
    logging_gate_write_held = false;
    fork_gate_write_unlock();
    if (logging_gate_suspended) {
        fork_gate_read_lock();
        logging_gate_suspended = false;
    }
#endif
}

logger_registry& logger_registry::instance() {
    // Keep the registry alive for the whole process lifetime:
    // logging from other static objects' destructors must not touch a destroyed registry.
    static auto* const registry = new logger_registry();
    return *registry;
}

shared_ptr<logger> logger_registry::root_logger() {
    inner::logging_gate_guard gate;
    return root_;
}

shared_ptr<logger> logger_registry::get_logger(const string& name) {
    inner::logging_gate_guard gate;
    if (name.empty() || name == "root") {
        return root_;
    }

    lock<mutex> registry_lock(mutex_);
    return create_logger_locked(name);
}

shared_ptr<logger> logger_registry::create_logger_locked(const string& name) {
    const auto existing = loggers_.find(name);
    if (existing != loggers_.end()) {
        return existing->second;
    }

    auto new_logger = make_shared<logger>(name);

    shared_ptr<logger> parent_logger = root_;
    const auto dot_pos = name.rfind('.');
    if (dot_pos != string::npos && dot_pos > 0) {
        parent_logger = create_logger_locked(name.substr(0, dot_pos));
    }
    parent_logger->register_child(new_logger);

    loggers_[name] = new_logger;
    return new_logger;
}

void logger_registry::flush_all() {
    inner::logging_gate_guard gate;
    vector<shared_ptr<logger>> snapshot;
    {
        lock<mutex> registry_lock(mutex_);
        for (const auto& entry: loggers_) {
            snapshot.push_back(entry.second);
        }
    }

    for (const auto& registered: snapshot) {
        registered->flush();
    }
}

void logger_registry::shutdown() {
    inner::logging_gate_guard gate;
    vector<shared_ptr<logger>> snapshot;
    {
        lock<mutex> registry_lock(mutex_);
        snapshot.push_back(root_);
        for (const auto& entry: loggers_) {
            if (entry.second != root_) {
                snapshot.push_back(entry.second);
            }
        }
    }
    for (const auto& registered: snapshot) {
        registered->disable_async();
    }
    for (const auto& registered: snapshot) {
        registered->flush();
    }
}

NEFORCE_END_NAMESPACE__
