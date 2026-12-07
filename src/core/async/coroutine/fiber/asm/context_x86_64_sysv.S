#if defined(__APPLE__)
#    define CORO_SYM(name) _##name
#else
#    define CORO_SYM(name) name
#endif

    .text

    .p2align 4
    .globl CORO_SYM(coro_context_jump)
#if !defined(__APPLE__)
    .type CORO_SYM(coro_context_jump), @function
#endif
CORO_SYM(coro_context_jump):
    leaq -0x40(%rsp), %rsp
    stmxcsr 0x0(%rsp)
    fnstcw 0x4(%rsp)
    movl 0x0(%rsp), %r9d
    movl 0x0(%rdi), %r10d
    movzwl 0x4(%rsp), %r11d
    movzwl 0x4(%rdi), %edx
    andl $0xFFFFFFC0, %r9d
    andl $0xFFFFFFC0, %r10d
    movq %r12, 0x10(%rsp)
    movq %r13, 0x18(%rsp)
    movq %r14, 0x20(%rsp)
    movq %r15, 0x28(%rsp)
    movq %rbx, 0x30(%rsp)
    movq %rbp, 0x38(%rsp)
    movq %rsp, %rax
    movq %rdi, %rsp
    movq 0x40(%rsp), %r8
    cmpl %r9d, %r10d
    je 1f
    ldmxcsr 0x0(%rsp)
1:
    cmpw %r11w, %dx
    je 2f
    fldcw 0x4(%rsp)
2:
    movq 0x10(%rsp), %r12
    movq 0x18(%rsp), %r13
    movq 0x20(%rsp), %r14
    movq 0x28(%rsp), %r15
    movq 0x30(%rsp), %rbx
    movq 0x38(%rsp), %rbp
    leaq 0x48(%rsp), %rsp
    jmpq *%r8
#if !defined(__APPLE__)
    .size CORO_SYM(coro_context_jump), .-CORO_SYM(coro_context_jump)
#endif

    .globl CORO_SYM(coro_context_bootstrap)
#if !defined(__APPLE__)
    .type CORO_SYM(coro_context_bootstrap), @function
#endif
CORO_SYM(coro_context_bootstrap):
    movq %rbx, %rdi
    movq %rax, %rsi
    andq $-16, %rsp
    call CORO_SYM(coro_context_entry)
    ud2
#if !defined(__APPLE__)
    .size CORO_SYM(coro_context_bootstrap), .-CORO_SYM(coro_context_bootstrap)

    .section .note.GNU-stack, "", @progbits
#endif
