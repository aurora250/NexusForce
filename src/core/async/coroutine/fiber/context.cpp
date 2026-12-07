#include <NeForce/core/async/coroutine/fiber/context.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/exception/terminate.hpp>
#include <NeForce/core/memory/memory.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__

struct context_record {
    void* sp{nullptr};
};

namespace {
    NEFORCE_C_API void* coro_context_jump(void* to_sp) noexcept;
    NEFORCE_C_API void coro_context_bootstrap();

    NEFORCE_NORETURN void throw_context_error(const errc code) {
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(code)));
    }

    size_t align_down(const size_t value, const size_t alignment) noexcept { return value & ~(alignment - 1); }

    void* build_initial_frame(context* self, const stack_block& block) noexcept {
        const uintptr_t top = align_down(reinterpret_cast<uintptr_t>(block.base) + block.size, 16);
#if defined(NEFORCE_ARCH_X86_64)
#    ifdef NEFORCE_PLATFORM_WINDOWS
        const uintptr_t sp = top - 0x138;
        memory_zero(reinterpret_cast<void*>(sp), 0x138);
        *reinterpret_cast<uint32_t*>(sp + 0xE0) = 0x1F80;
        *reinterpret_cast<uint16_t*>(sp + 0xE4) = 0x037F;
        *reinterpret_cast<uintptr_t*>(sp + 0x128) = reinterpret_cast<uintptr_t>(self); // rbx
        *reinterpret_cast<uintptr_t*>(sp + 0x138) = reinterpret_cast<uintptr_t>(&coro_context_bootstrap);
#    else
        const uintptr_t sp = top - 0x48;
        memory_zero(reinterpret_cast<void*>(sp), 0x48);
        *reinterpret_cast<uint32_t*>(sp + 0x00) = 0x1F80;
        *reinterpret_cast<uint16_t*>(sp + 0x04) = 0x037F;
        *reinterpret_cast<uintptr_t*>(sp + 0x30) = reinterpret_cast<uintptr_t>(self); // rbx
        *reinterpret_cast<uintptr_t*>(sp + 0x40) = reinterpret_cast<uintptr_t>(&coro_context_bootstrap);
#    endif
#elif defined(NEFORCE_ARCH_AARCH64)
        const uintptr_t sp = top - 176;
        memory_zero(reinterpret_cast<void*>(sp), 176);
        *reinterpret_cast<uintptr_t*>(sp + 0) = reinterpret_cast<uintptr_t>(self);                     // x19
        *reinterpret_cast<uintptr_t*>(sp + 88) = reinterpret_cast<uintptr_t>(&coro_context_bootstrap); // x30
#elif defined(NEFORCE_ARCH_RISCV64)
        const uintptr_t sp = top - 208;
        memory_zero(reinterpret_cast<void*>(sp), 208);
        *reinterpret_cast<uintptr_t*>(sp + 0) = reinterpret_cast<uintptr_t>(&coro_context_bootstrap);
        *reinterpret_cast<uintptr_t*>(sp + 8) = reinterpret_cast<uintptr_t>(self); // s0
#else
        const uintptr_t sp = top - 160;
        memory_zero(reinterpret_cast<void*>(sp), 160);
        *reinterpret_cast<uintptr_t*>(sp + 0) = reinterpret_cast<uintptr_t>(&coro_context_bootstrap);
        *reinterpret_cast<uintptr_t*>(sp + 16) = reinterpret_cast<uintptr_t>(self); // s0
#endif
        return reinterpret_cast<void*>(sp);
    }
} // namespace


context*& context::local_context() noexcept {
#ifdef NEFORCE_COMPILER_GNUC
    thread_local context* current __attribute__((tls_model("initial-exec"))) = nullptr;
#else
    thread_local context* current = nullptr;
#endif
    return current;
}

context::context(context&& other) noexcept :
record_(other.record_),
caller_sp_(other.caller_sp_),
initial_sp_(other.initial_sp_),
stack_(other.stack_),
entry_(move(other.entry_)),
started_(other.started_),
finished_(other.finished_),
unwind_(other.unwind_),
running_(other.running_.load()),
exception_(move(other.exception_)) {
    other.record_ = nullptr;
    other.caller_sp_ = nullptr;
    other.initial_sp_ = nullptr;
    other.stack_ = stack_block{};
    other.started_ = false;
    other.finished_ = false;
    other.running_.store(false);
    if (!started_) {
        patch_initial_self();
    }
}

context& context::operator=(context&& other) noexcept {
    if (this != &other) {
        release();
        record_ = other.record_;
        caller_sp_ = other.caller_sp_;
        initial_sp_ = other.initial_sp_;
        stack_ = other.stack_;
        entry_ = move(other.entry_);
        started_ = other.started_;
        finished_ = other.finished_;
        unwind_ = other.unwind_;
        running_.store(other.running_.load());
        exception_ = move(other.exception_);
        other.record_ = nullptr;
        other.caller_sp_ = nullptr;
        other.initial_sp_ = nullptr;
        other.stack_ = stack_block{};
        other.started_ = false;
        other.finished_ = false;
        other.running_.store(false);
        if (!started_) {
            patch_initial_self();
        }
    }
    return *this;
}

context context::make(entry_type entry, size_t stack_size) {
    stack_size = max(stack_size, minimum_stack_size);
    context ctx;
    virtual_stack_allocator allocator;
    ctx.stack_ = allocator.allocate(stack_size);
    ctx.record_ = new context_record{};
    ctx.entry_ = move(entry);
    ctx.initial_sp_ = build_initial_frame(&ctx, ctx.stack_);
    return ctx;
}

void context::release() noexcept {
    if (record_ == nullptr) {
        return;
    }
    if (started_ && !finished_) {
        unwind_ = true;
        for (int attempt = 0; attempt < 8 && !finished_; ++attempt) {
            try {
                resume();
            } catch (...) {
                break;
            }
        }
    }
    virtual_stack_allocator allocator;
    allocator.release(stack_);
    delete record_;
    record_ = nullptr;
    caller_sp_ = nullptr;
    initial_sp_ = nullptr;
    stack_ = stack_block{};
    entry_ = entry_type{};
    started_ = false;
    finished_ = false;
}

context::~context() { release(); }

void context::resume() {
    if (record_ == nullptr || finished_) {
        return;
    }
#ifdef NEFORCE_STATE_DEBUG
    if (running_.exchange(true)) {
        throw_context_error(errc::invalid_argument);
    }
#endif
    context* const previous = local_context();
    local_context() = this;
    if (!started_) {
        started_ = true;
        record_->sp = initial_sp_;
    }
    record_->sp = coro_context_jump(record_->sp);
    local_context() = previous;
#ifdef NEFORCE_STATE_DEBUG
    running_.store(false);
#endif
}

void context::suspend() {
    context* self = local_context();
    if (self == nullptr) {
        throw_context_error(errc::invalid_argument);
    }
    self->caller_sp_ = coro_context_jump(self->caller_sp_);
    if (self->unwind_) {
        self->unwind_ = false;
        NEFORCE_THROW_EXCEPTION(forced_unwind{});
    }
}

context* context::current() noexcept { return local_context(); }

void context::patch_initial_self() noexcept {
    if (initial_sp_ == nullptr) {
        return;
    }
#if defined(NEFORCE_ARCH_X86_64)
#    ifdef NEFORCE_PLATFORM_WINDOWS
    constexpr size_t self_slot = 0x128;
#    else
    constexpr size_t self_slot = 0x30;
#    endif
#elif defined(NEFORCE_ARCH_AARCH64)
    constexpr size_t self_slot = 0;
#elif defined(NEFORCE_ARCH_RISCV64)
    constexpr size_t self_slot = 8;
#else
    constexpr size_t self_slot = 16;
#endif
    *reinterpret_cast<uintptr_t*>(static_cast<char*>(initial_sp_) + self_slot) = reinterpret_cast<uintptr_t>(this);
}

NEFORCE_C_API void coro_context_entry(void* p, void* caller_sp) {
    auto* self = static_cast<context*>(p);
    self->caller_sp_ = caller_sp;
    try {
        self->entry_();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const forced_unwind&) {
        // destroy path
    } catch (...) {
        self->exception_ = current_exception();
    }
    self->finished_ = true;
    context::local_context() = nullptr;
    coro_context_jump(self->caller_sp_);
    terminate();
}

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
