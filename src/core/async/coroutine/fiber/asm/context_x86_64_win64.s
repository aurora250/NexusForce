# x86_64 Windows context switch (GNU syntax, Win64 ABI) for the clang-cl toolchain.
# void* coro_context_jump(void* to_sp): rcx = to_sp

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
    movl 0x0E0(%rsp), %r9d
    movzwl 0x0E4(%rsp), %r11d
    movl 0x0E0(%rcx), %r10d
    movzwl 0x0E4(%rcx), %edx
    andl $0xFFFFFFC0, %r9d
    andl $0xFFFFFFC0, %r10d
    movq %rsp, %rax
    movq %rcx, %rsp
    movq 0x138(%rsp), %r8
    cmpl %r9d, %r10d
    je 1f
    ldmxcsr 0x0E0(%rsp)
1:
    cmpw %r11w, %dx
    je 2f
    fldcw 0x0E4(%rsp)
2:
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
    addq $8, %rsp
    jmpq *%r8

    .globl coro_context_bootstrap
coro_context_bootstrap:
    movq %rbx, %rcx
    movq %rax, %rdx
    subq $0x20, %rsp
    callq coro_context_entry
    ud2
