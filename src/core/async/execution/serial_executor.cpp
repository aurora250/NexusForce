#include <NeForce/core/async/execution/serial_executor.hpp>
NEFORCE_BEGIN_NAMESPACE__

struct serial_executor::serial_state {
    any_executor base;
    mutex lock;
    atomic<bool> running{false};
    bool scheduled{false};
    deque<function<void()>> queue;

    explicit serial_state(any_executor executor) :
    base(move(executor)) {}
};

void serial_executor::serial_pump(const shared_ptr<serial_state>& state) {
    bool expected = false;
    if (!state->running.compare_exchange_strong(expected, true)) {
        return;
    }
    for (;;) {
        function<void()> handler;
        {
            unique_lock<mutex> guard(state->lock);
            if (state->queue.empty()) {
                state->scheduled = false;
                state->running.store(false, memory_order_release);
                return;
            }
            handler = move(state->queue.front());
            state->queue.pop_front();
        }
        try {
            handler();
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
        } catch (...) {
            NEFORCE_REPORT_EXCEPTION(value_exception("unknown exception in serial_executor handler"));
        }
    }
}

void serial_executor::serial_schedule(const shared_ptr<serial_state>& state) {
    if (!state->base.execute([state] { serial_pump(state); })) {
        unique_lock<mutex> guard(state->lock);
        state->scheduled = false;
    }
}

bool serial_executor::serial_enqueue(const shared_ptr<serial_state>& state, function<void()> handler) {
    bool need_pump = false;
    {
        unique_lock<mutex> guard(state->lock);
        state->queue.push_back(move(handler));
        if (!state->scheduled) {
            state->scheduled = true;
            need_pump = true;
        }
    }
    if (!need_pump) {
        return true;
    }
    serial_schedule(state);
    return true;
}

serial_executor::serial_executor(any_executor base) :
state_(make_shared<serial_state>(move(base))) {}

serial_executor::serial_executor(reactor& ctx) :
serial_executor(any_executor(ctx.get_executor())) {}

bool serial_executor::execute(function<void()> handler) const { return serial_enqueue(state_, move(handler)); }

bool serial_executor::post(function<void()> handler) const { return execute(move(handler)); }

bool serial_executor::dispatch(function<void()> handler) const {
    bool expected = false;
    if (!state_->running.compare_exchange_strong(expected, true)) {
        return execute(move(handler));
    }
    exception_ptr failure;
    try {
        handler();
    } catch (const exception&) {
        failure = current_exception();
    } catch (...) {
        failure = make_exception_ptr(value_exception("unknown exception in strand handler"));
    }
    state_->running.store(false, memory_order_release);
    if (!state_->queue.empty()) {
        serial_schedule(state_);
    }
    if (failure) {
        rethrow_exception(failure);
    }
    return true;
}

bool serial_executor::schedule_at(time_point<steady_clock> when, function<void()> handler) const {
    auto state = state_;
    return state->base.schedule_at(
            when, [state, handler = move(handler)]() mutable { serial_enqueue(state, move(handler)); });
}

bool serial_executor::running_in_this_thread() const noexcept {
    return state_ && state_->base.running_in_this_thread();
}

any_executor serial_executor::base() const noexcept { return state_ ? state_->base : any_executor{}; }

any_executor serial_executor::get_executor() const { return any_executor(*this); }

reactor& serial_executor::context() const { return *state_->base.context(); }

bool serial_executor::operator==(const serial_executor& other) const noexcept { return state_ == other.state_; }

NEFORCE_END_NAMESPACE__
