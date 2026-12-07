#if defined(__APPLE__)
#    define CORO_SYM(name) _##name
#else
#    define CORO_SYM(name) name
#endif

    .text

    .globl CORO_SYM(coro_context_jump)
#if !defined(__APPLE__)
    .type CORO_SYM(coro_context_jump), @function
#endif
CORO_SYM(coro_context_jump):
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $16, %rsp
    stmxcsr (%rsp)
    fnstcw 8(%rsp)
    movq %rsp, (%rdi)
    movq (%rsi), %rsp
    ldmxcsr (%rsp)
    fldcw 8(%rsp)
    addq $16, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
#if !defined(__APPLE__)
    .size CORO_SYM(coro_context_jump), .-CORO_SYM(coro_context_jump)
#endif

    .globl CORO_SYM(coro_context_bootstrap)
#if !defined(__APPLE__)
    .type CORO_SYM(coro_context_bootstrap), @function
#endif
CORO_SYM(coro_context_bootstrap):
    movq %rbx, %rdi
    andq $-16, %rsp
    call CORO_SYM(coro_context_entry)
    ud2
#if !defined(__APPLE__)
    .size CORO_SYM(coro_context_bootstrap), .-CORO_SYM(coro_context_bootstrap)

    .section .note.GNU-stack, "", @progbits
#endif
