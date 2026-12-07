    .text

    .p2align 4
    .globl coro_context_jump
    .type coro_context_jump, @function
coro_context_jump:
    mv t1, a0
    addi sp, sp, -208
    sd ra, 0(sp)
    sd s0, 8(sp)
    sd s1, 16(sp)
    sd s2, 24(sp)
    sd s3, 32(sp)
    sd s4, 40(sp)
    sd s5, 48(sp)
    sd s6, 56(sp)
    sd s7, 64(sp)
    sd s8, 72(sp)
    sd s9, 80(sp)
    sd s10, 88(sp)
    sd s11, 96(sp)
    fsd fs0, 104(sp)
    fsd fs1, 112(sp)
    fsd fs2, 120(sp)
    fsd fs3, 128(sp)
    fsd fs4, 136(sp)
    fsd fs5, 144(sp)
    fsd fs6, 152(sp)
    fsd fs7, 160(sp)
    fsd fs8, 168(sp)
    fsd fs9, 176(sp)
    fsd fs10, 184(sp)
    fsd fs11, 192(sp)
    frcsr t0
    sd t0, 200(sp)
    mv a0, sp
    mv sp, t1
    ld t2, 0(sp)
    frcsr t0
    ld t1, 200(sp)
    andi t0, t0, -32
    andi t1, t1, -32
    beq t0, t1, 1f
    fscsr t1
1:
    fld fs0, 104(sp)
    fld fs1, 112(sp)
    fld fs2, 120(sp)
    fld fs3, 128(sp)
    fld fs4, 136(sp)
    fld fs5, 144(sp)
    fld fs6, 152(sp)
    fld fs7, 160(sp)
    fld fs8, 168(sp)
    fld fs9, 176(sp)
    fld fs10, 184(sp)
    fld fs11, 192(sp)
    ld s0, 8(sp)
    ld s1, 16(sp)
    ld s2, 24(sp)
    ld s3, 32(sp)
    ld s4, 40(sp)
    ld s5, 48(sp)
    ld s6, 56(sp)
    ld s7, 64(sp)
    ld s8, 72(sp)
    ld s9, 80(sp)
    ld s10, 88(sp)
    ld s11, 96(sp)
    addi sp, sp, 208
    jr t2
    .size coro_context_jump, .-coro_context_jump

    .p2align 4
    .globl coro_context_bootstrap
    .type coro_context_bootstrap, @function
coro_context_bootstrap:
    mv a1, a0
    mv a0, s0
    call coro_context_entry
    unimp
    .size coro_context_bootstrap, .-coro_context_bootstrap

    .section .note.GNU-stack, "", %progbits
