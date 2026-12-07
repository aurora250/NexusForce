// x86_64 Windows context switch (GNU syntax, Win64 ABI) for the clang-cl toolchain.
// void coro_context_jump(context_record* from, context_record* to)
//   rcx = from, rdx = to

    .text

    .globl coro_context_jump
coro_context_jump:
    pushq %rbp
    pushq %rbx
    pushq %rdi
    pushq %rsi
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $0xF8, %rsp
    movaps %xmm6, 0x000(%rsp)
    movaps %xmm7, 0x010(%rsp)
    movaps %xmm8, 0x020(%rsp)
    movaps %xmm9, 0x030(%rsp)
    movaps %xmm10, 0x040(%rsp)
    movaps %xmm11, 0x050(%rsp)
    movaps %xmm12, 0x060(%rsp)
    movaps %xmm13, 0x070(%rsp)
    movaps %xmm14, 0x080(%rsp)
    movaps %xmm15, 0x090(%rsp)
    stmxcsr 0x0E0(%rsp)
    fnstcw 0x0E4(%rsp)
    movq %rsp, (%rcx)
    movq (%rdx), %rsp
    ldmxcsr 0x0E0(%rsp)
    fldcw 0x0E4(%rsp)
    movaps 0x000(%rsp), %xmm6
    movaps 0x010(%rsp), %xmm7
    movaps 0x020(%rsp), %xmm8
    movaps 0x030(%rsp), %xmm9
    movaps 0x040(%rsp), %xmm10
    movaps 0x050(%rsp), %xmm11
    movaps 0x060(%rsp), %xmm12
    movaps 0x070(%rsp), %xmm13
    movaps 0x080(%rsp), %xmm14
    movaps 0x090(%rsp), %xmm15
    addq $0xF8, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rsi
    popq %rdi
    popq %rbx
    popq %rbp
    retq

    .globl coro_context_bootstrap
coro_context_bootstrap:
    movq %rbx, %rcx
    subq $0x20, %rsp
    callq coro_context_entry
    ud2
