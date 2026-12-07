#include "NeForce/core/async/coroutine/fiber/frame.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__
NEFORCE_BEGIN_INNER__

namespace {
    thread_local frame* t_ready_head = nullptr;
    thread_local bool t_draining = false;
} // namespace


void enqueue_ready(frame* f) noexcept {
    if (f == nullptr) {
        return;
    }
    f->next_ready = t_ready_head;
    t_ready_head = f;
}

frame* dequeue_ready() noexcept {
    frame* f = t_ready_head;
    if (f != nullptr) {
        t_ready_head = f->next_ready;
        f->next_ready = nullptr;
    }
    return f;
}

bool is_draining() noexcept { return t_draining; }

void set_draining(const bool value) noexcept { t_draining = value; }

bool has_ready() noexcept { return t_ready_head != nullptr; }

void resume_waiter(handle parent) noexcept {
    frame* target = parent.frame_ptr();
    if (target == nullptr || target->ops == nullptr || target->ops->done(target)) {
        return;
    }
    auto expected = static_cast<uint32_t>(frame_status::suspending);
    if (target->state.status.compare_exchange_strong(expected, static_cast<uint32_t>(frame_status::ready))) {
        return;
    }
    const any_executor executor = target->state.executor;
    if (executor && !executor.running_in_this_thread()) {
        if (executor.execute([parent] { resume_chain(parent); })) {
            return;
        }
    }
    resume_chain(parent);
}

void notify_parent(frame* child) noexcept {
    if (child == nullptr) {
        return;
    }
    handle parent = child->state.continuation;
    child->state.continuation = handle{};
    {
        unique_lock<mutex> guard(child->state.m);
        if (child->state.has_waiter) {
            child->state.cv.notify_all();
        }
    }
    if (!parent) {
        if ((child->flags & frame_detached) != 0U) {
            child->ops->destroy(child);
        }
        return;
    }
    resume_waiter(parent);
}

NEFORCE_END_INNER__

void resume_ready() noexcept {
    if (inner::is_draining()) {
        return;
    }
    inner::set_draining(true);
    while (frame* f = inner::dequeue_ready()) {
        if (f->ops != nullptr && !f->ops->done(f)) {
            f->ops->resume(f);
        }
    }
    inner::set_draining(false);
}

void resume_chain(const handle root) noexcept {
    if (!root) {
        return;
    }
    inner::enqueue_ready(root.frame_ptr());
    resume_ready();
}

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
