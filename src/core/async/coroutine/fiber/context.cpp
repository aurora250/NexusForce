#include <NeForce/core/async/coroutine/fiber/context.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/exception/terminate.hpp>
#include <NeForce/core/memory/memory.hpp>
#if defined(NEFORCE_CORO_FORCE_UCONTEXT)
#    include <ucontext.h>
#    define NEFORCE_CORO_UCONTEXT 1
#elif defined(NEFORCE_ARCH_X86_64)
#    define NEFORCE_CORO_NATIVE 1
#    define NEFORCE_CORO_NATIVE_X86_64 1
#elif defined(NEFORCE_ARCH_AARCH64)
#    define NEFORCE_CORO_NATIVE 1
#    define NEFORCE_CORO_NATIVE_AARCH64 1
#elif defined(NEFORCE_ARCH_RISCV64)
#    define NEFORCE_CORO_NATIVE 1
#    define NEFORCE_CORO_NATIVE_RISCV64 1
#elif defined(NEFORCE_ARCH_LOONGARCH64)
#    define NEFORCE_CORO_NATIVE 1
#    define NEFORCE_CORO_NATIVE_LOONGARCH64 1
#else
#    include <ucontext.h>
#    define NEFORCE_CORO_UCONTEXT 1
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__

#if defined(NEFORCE_CORO_NATIVE)
struct context_record {
    void* sp{nullptr};
    uint64_t fpcr{0};
    uint64_t fpsr{0};
};
#elif defined(NEFORCE_CORO_UCONTEXT)
struct context_record {
    ucontext_t uc{};
};
#else
struct context_record {
    void* unused{nullptr};
};
#endif

namespace {
#if defined(NEFORCE_CORO_NATIVE)
    NEFORCE_C_API void coro_context_jump(context_record* from, context_record* to) noexcept;
    NEFORCE_C_API void coro_context_bootstrap();
#endif

#if defined(NEFORCE_CORO_UCONTEXT)
    thread_local context* t_starting = nullptr;

    NEFORCE_C_API void coro_context_trampoline() {
        context* self = t_starting;
        t_starting = nullptr;
        coro_context_entry(self);
    }
#endif

    NEFORCE_NORETURN void throw_context_error(const errc code) {
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(code)));
    }

#if defined(NEFORCE_CORO_NATIVE)
    size_t align_down(const size_t value, const size_t alignment) noexcept { return value & ~(alignment - 1); }

    void* build_initial_frame(context* self, const stack_block& block) noexcept {
        const uintptr_t top = align_down(reinterpret_cast<uintptr_t>(block.base) + block.size, 16);
#    if defined(NEFORCE_CORO_NATIVE_X86_64)
        uintptr_t sp = top - 8;
        *reinterpret_cast<uintptr_t*>(sp) = reinterpret_cast<uintptr_t>(&coro_context_bootstrap);
#        if defined(NEFORCE_PLATFORM_WINDOWS)
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // rbp
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = reinterpret_cast<uintptr_t>(self); // rbx
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // rdi
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // rsi
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // r12
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // r13
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // r14
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // r15
        sp -= 0xF8;                            // xmm6-xmm15、mxcsr、x87 control word
        memory_zero(reinterpret_cast<void*>(sp), 0xF8);
        *reinterpret_cast<uint32_t*>(sp + 0xE0) = 0x1F80;
        *reinterpret_cast<uint16_t*>(sp + 0xE4) = 0x037F;
#        else
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // rbp
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = reinterpret_cast<uintptr_t>(self); // rbx
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // r12
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // r13
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // r14
        sp -= 8;
        *reinterpret_cast<uintptr_t*>(sp) = 0; // r15
        sp -= 16;
        *reinterpret_cast<uint32_t*>(sp) = 0x1F80;
        *reinterpret_cast<uint16_t*>(sp + 8) = 0x037F;
#        endif
        return reinterpret_cast<void*>(sp);
#    elif defined(NEFORCE_CORO_NATIVE_AARCH64)
        const uintptr_t sp = top - 160;
        memory_zero(reinterpret_cast<void*>(sp), 160);
        *reinterpret_cast<uintptr_t*>(sp + 0) = reinterpret_cast<uintptr_t>(self);
        *reinterpret_cast<uintptr_t*>(sp + 88) = reinterpret_cast<uintptr_t>(&coro_context_bootstrap);
        return reinterpret_cast<void*>(sp);
#    elif defined(NEFORCE_CORO_NATIVE_RISCV64)
        uintptr_t sp = top - 208;
        memory_zero(reinterpret_cast<void*>(sp), 208);
        *reinterpret_cast<uintptr_t*>(sp + 0) = reinterpret_cast<uintptr_t>(&coro_context_bootstrap);
        *reinterpret_cast<uintptr_t*>(sp + 8) = reinterpret_cast<uintptr_t>(self); // s0
        return reinterpret_cast<void*>(sp);
#    elif defined(NEFORCE_CORO_NATIVE_LOONGARCH64)
        uintptr_t sp = top - 160;
        memory_zero(reinterpret_cast<void*>(sp), 160);
        *reinterpret_cast<uintptr_t*>(sp + 0) = reinterpret_cast<uintptr_t>(&coro_context_bootstrap);
        *reinterpret_cast<uintptr_t*>(sp + 16) = reinterpret_cast<uintptr_t>(self); // s0
        return reinterpret_cast<void*>(sp);
#    endif
    }
#endif
} // namespace


context*& context::local_context() noexcept {
    thread_local context* current = nullptr;
    return current;
}

context::context(context&& other) noexcept :
record_(other.record_),
caller_(other.caller_),
initial_sp_(other.initial_sp_),
stack_(other.stack_),
entry_(move(other.entry_)),
started_(other.started_),
finished_(other.finished_),
unwind_(other.unwind_),
running_(other.running_.load()),
exception_(move(other.exception_)) {
    other.record_ = nullptr;
    other.caller_ = nullptr;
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
        caller_ = other.caller_;
        initial_sp_ = other.initial_sp_;
        stack_ = other.stack_;
        entry_ = move(other.entry_);
        started_ = other.started_;
        finished_ = other.finished_;
        unwind_ = other.unwind_;
        running_.store(other.running_.load());
        exception_ = move(other.exception_);
        other.record_ = nullptr;
        other.caller_ = nullptr;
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
#if defined(NEFORCE_CORO_NATIVE)
    ctx.initial_sp_ = build_initial_frame(&ctx, ctx.stack_);
#elif defined(NEFORCE_CORO_UCONTEXT)
    if (::getcontext(&ctx.record_->uc) != 0) {
        allocator.release(ctx.stack_);
        ctx.stack_ = stack_block{};
        delete ctx.record_;
        ctx.record_ = nullptr;
        throw_context_error(errc::invalid_argument);
    }
    ctx.record_->uc.uc_stack.ss_sp = ctx.stack_.base;
    ctx.record_->uc.uc_stack.ss_size = ctx.stack_.size;
    ctx.record_->uc.uc_stack.ss_flags = 0;
    ctx.record_->uc.uc_link = nullptr;
    ::makecontext(&ctx.record_->uc, reinterpret_cast<void (*)()>(&coro_context_trampoline), 0);
#else
    allocator.release(ctx.stack_);
    ctx.stack_ = stack_block{};
    delete ctx.record_;
    ctx.record_ = nullptr;
    throw_context_error(errc::function_not_supported);
#endif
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
    caller_ = nullptr;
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
    if (running_.exchange(true)) {
        throw_context_error(errc::invalid_argument);
    }
    context* const previous = local_context();
    context_record here{};
    caller_ = &here;
    local_context() = this;
    if (!started_) {
        started_ = true;
#if defined(NEFORCE_CORO_NATIVE)
        record_->sp = initial_sp_;
#elif defined(NEFORCE_CORO_UCONTEXT)
        t_starting = this;
#endif
    }
#if defined(NEFORCE_CORO_NATIVE)
    coro_context_jump(&here, record_);
#elif defined(NEFORCE_CORO_UCONTEXT)
    if (::swapcontext(&here.uc, &record_->uc) != 0) {
        local_context() = previous;
        running_.store(false);
        throw_context_error(errc::invalid_argument);
    }
#else
    local_context() = previous;
    running_.store(false);
    throw_context_error(errc::function_not_supported);
#endif
    local_context() = previous;
    running_.store(false);
}

void context::suspend() {
    context* self = local_context();
    if (self == nullptr) {
        throw_context_error(errc::invalid_argument);
    }
#if defined(NEFORCE_CORO_NATIVE)
    coro_context_jump(self->record_, self->caller_);
#elif defined(NEFORCE_CORO_UCONTEXT)
    if (::swapcontext(&self->record_->uc, &self->caller_->uc) != 0) {
        throw_context_error(errc::invalid_argument);
    }
#else
    throw_context_error(errc::function_not_supported);
#endif
    if (self->unwind_) {
        self->unwind_ = false;
        NEFORCE_THROW_EXCEPTION(forced_unwind{});
    }
}

context* context::current() noexcept { return local_context(); }

void context::patch_initial_self() noexcept {
#if defined(NEFORCE_CORO_NATIVE_X86_64)
#    if defined(NEFORCE_PLATFORM_WINDOWS)
    constexpr size_t self_slot = 0x128;
#    else
    constexpr size_t self_slot = 48;
#    endif
    if (initial_sp_ != nullptr) {
        *reinterpret_cast<uintptr_t*>(static_cast<char*>(initial_sp_) + self_slot) = reinterpret_cast<uintptr_t>(this);
    }
#elif defined(NEFORCE_CORO_NATIVE_AARCH64)
    if (initial_sp_ != nullptr) {
        *reinterpret_cast<uintptr_t*>(initial_sp_) = reinterpret_cast<uintptr_t>(this);
    }
#elif defined(NEFORCE_CORO_NATIVE_RISCV64)
    if (initial_sp_ != nullptr) {
        *reinterpret_cast<uintptr_t*>(static_cast<char*>(initial_sp_) + 8) = reinterpret_cast<uintptr_t>(this);
    }
#elif defined(NEFORCE_CORO_NATIVE_LOONGARCH64)
    if (initial_sp_ != nullptr) {
        *reinterpret_cast<uintptr_t*>(static_cast<char*>(initial_sp_) + 16) = reinterpret_cast<uintptr_t>(this);
    }
#else
    static_cast<void>(initial_sp_);
#endif
}

NEFORCE_C_API void coro_context_entry(void* p) {
    auto* self = static_cast<context*>(p);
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
#if defined(NEFORCE_CORO_NATIVE)
    coro_context_jump(self->record_, self->caller_);
#elif defined(NEFORCE_CORO_UCONTEXT)
    if (::swapcontext(&self->record_->uc, &self->caller_->uc) != 0) {
        abort();
    }
#endif
    terminate();
}

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
