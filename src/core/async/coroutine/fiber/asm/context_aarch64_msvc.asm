; AArch64 Windows context switch (armasm64, ARM64 ABI)
; void coro_context_jump(context_record* from, context_record* to)
;   x0 = from, x1 = to

    AREA |.text|, CODE, READONLY, ALIGN=2

    IMPORT coro_context_entry

    EXPORT coro_context_jump
    EXPORT coro_context_bootstrap

coro_context_jump PROC
    sub sp, sp, #160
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
    str x9, [x0, #8]
    mrs x9, fpsr
    str x9, [x0, #16]
    mov x9, sp
    str x9, [x0]
    ldr x9, [x1]
    mov sp, x9
    ldr x9, [x1, #8]
    msr fpcr, x9
    ldr x9, [x1, #16]
    msr fpsr, x9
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
    add sp, sp, #160
    ret
    ENDP

coro_context_bootstrap PROC
    mov x0, x19
    bl coro_context_entry
    brk #0
    ENDP

    END
