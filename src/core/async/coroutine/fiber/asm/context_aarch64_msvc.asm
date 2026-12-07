; AArch64 Windows context switch (armasm64, ARM64 ABI)
; void* coro_context_jump(void* to_sp): x0 = to_sp

    AREA |.text|, CODE, READONLY, ALIGN=2

    IMPORT coro_context_entry

    EXPORT coro_context_jump
    EXPORT coro_context_bootstrap

coro_context_jump PROC
    mov x10, x0
    sub sp, sp, #176
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp d8, d9, [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
    mrs x9, fpcr
    str x9, [sp, #160]
    mrs x9, fpsr
    str x9, [sp, #168]
    mov x0, sp
    mov sp, x10
    ldr x8, [sp, #88]
    mrs x9, fpcr
    ldr x10, [sp, #160]
    cmp x9, x10
    beq 1f
    msr fpcr, x10
1:
    mrs x9, fpsr
    and x9, x9, #0xffffffffffffff00
    ldr x10, [sp, #168]
    and x10, x10, #0xffffffffffffff00
    cmp x9, x10
    beq 2f
    msr fpsr, x10
2:
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    ldp d8, d9, [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    add sp, sp, #176
    br x8
    ENDP

coro_context_bootstrap PROC
    mov x1, x0
    mov x0, x19
    bl coro_context_entry
    brk #0
    ENDP

    END
