#include <NeForce/core/async/coroutine/async_scope.hpp>
#ifdef NEFORCE_STANDARD_20
NEFORCE_BEGIN_NAMESPACE__

struct async_scope::scope_state {
    mutex m_;
    condition_variable cv_;
    size_t active_{0};
    bool has_error_{false};
    error_code error_;
    exception_ptr exception_;
    coroutine_handle<> waiter_;

    void start_one() {
        unique_lock<mutex> guard(m_);
        ++active_;
    }

    void record_error(const error_code ec) {
        unique_lock<mutex> guard(m_);
        if (!has_error_) {
            has_error_ = true;
            error_ = ec;
        }
    }

    void record_exception(const exception_ptr& e) {
        unique_lock<mutex> guard(m_);
        if (!exception_) {
            exception_ = e;
        }
    }

    void complete() {
        coroutine_handle<> waiter{};
        {
            unique_lock<mutex> guard(m_);
            if (active_ > 0) {
                --active_;
            }
            if (active_ == 0) {
                waiter = waiter_;
                waiter_ = nullptr;
            }
        }
        cv_.notify_all();
        if (waiter) {
            waiter.resume();
        }
    }

    void wait_blocking() {
        unique_lock<mutex> guard(m_);
        cv_.wait(guard, [this] { return active_ == 0; });
    }
};

struct async_scope::scope_join_awaiter {
    shared_ptr<async_scope::scope_state> state_;
    cancellation_source source_;

    NEFORCE_NODISCARD bool await_ready() {
        unique_lock<mutex> guard(state_->m_);
        return state_->active_ == 0;
    }

    template <typename Promise>
    bool await_suspend(coroutine_handle<Promise> handle) {
        {
            unique_lock<mutex> guard(state_->m_);
            if (state_->active_ == 0) {
                return false;
            }
            state_->waiter_ = handle;
        }
        auto slot = handle.promise().make_cancellation_slot();
        if (slot.has_slot() && !slot.is_cancelled()) {
            cancellation_source source = source_;
            slot.assign([source]() mutable { source.cancel(); });
        }
        return true;
    }

    void await_resume() const noexcept {}
};

void async_scope::start_one(const shared_ptr<scope_state>& state) { state->start_one(); }

void async_scope::complete(const shared_ptr<scope_state>& state) { state->complete(); }

void async_scope::record_current(const shared_ptr<scope_state>& state) { state->record_exception(current_exception()); }

void async_scope::record_error(const shared_ptr<scope_state>& state, error_code ec) { state->record_error(ec); }

async_scope::async_scope(any_executor executor) :
executor_(executor ? executor : any_executor(make_inline_executor())),
state_(make_shared<scope_state>()) {}

task<result<void>> async_scope::join() {
    co_await scope_join_awaiter{state_, source_};
    if (state_->exception_) {
        rethrow_exception(state_->exception_);
    }
    if (state_->has_error_) {
        co_return unexpected(state_->error_);
    }
    co_return result<void>{};
}

void async_scope::cancel(error_code reason) {
    state_->record_error(reason);
    source_.cancel(reason);
}

async_scope::~async_scope() {
    const auto inline_executor = any_executor(make_inline_executor());
    NEFORCE_DEBUG_VERIFY(executor_ == inline_executor || !executor_.running_in_this_thread(),
                         "async_scope must not be destroyed on its executor thread");
    source_.cancel();
    state_->wait_blocking();
}

NEFORCE_END_NAMESPACE__
#endif
