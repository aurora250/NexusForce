    .text

    .p2align 4
    .globl coro_context_jump
    .type coro_context_jump, %function
coro_context_jump:
    move $t1, $a0
    addi.d $sp, $sp, -160
    st.d $ra, $sp, 0
    st.d $fp, $sp, 8
    st.d $s0, $sp, 16
    st.d $s1, $sp, 24
    st.d $s2, $sp, 32
    st.d $s3, $sp, 40
    st.d $s4, $sp, 48
    st.d $s5, $sp, 56
    st.d $s6, $sp, 64
    st.d $s7, $sp, 72
    st.d $s8, $sp, 80
    fst.d $f24, $sp, 88
    fst.d $f25, $sp, 96
    fst.d $f26, $sp, 104
    fst.d $f27, $sp, 112
    fst.d $f28, $sp, 120
    fst.d $f29, $sp, 128
    fst.d $f30, $sp, 136
    fst.d $f31, $sp, 144
    movfcsr2gr $t0, $fcsr0
    st.w $t0, $sp, 152
    move $a0, $sp
    move $sp, $t1
    ld.d $t2, $sp, 0
    movfcsr2gr $t0, $fcsr0
    ld.w $t1, $sp, 152
    srli.d $t0, $t0, 5
    srli.d $t1, $t1, 5
    beq $t0, $t1, 1f
    movgr2fcsr $fcsr0, $t1
1:
    fld.d $f24, $sp, 88
    fld.d $f25, $sp, 96
    fld.d $f26, $sp, 104
    fld.d $f27, $sp, 112
    fld.d $f28, $sp, 120
    fld.d $f29, $sp, 128
    fld.d $f30, $sp, 136
    fld.d $f31, $sp, 144
    ld.d $s0, $sp, 16
    ld.d $s1, $sp, 24
    ld.d $s2, $sp, 32
    ld.d $s3, $sp, 40
    ld.d $s4, $sp, 48
    ld.d $s5, $sp, 56
    ld.d $s6, $sp, 64
    ld.d $s7, $sp, 72
    ld.d $s8, $sp, 80
    ld.d $fp, $sp, 8
    addi.d $sp, $sp, 160
    jirl $zero, $t2, 0
    .size coro_context_jump, .-coro_context_jump

    .p2align 4
    .globl coro_context_bootstrap
    .type coro_context_bootstrap, %function
coro_context_bootstrap:
    move $a1, $a0
    move $a0, $s0
    bl coro_context_entry
    break 0
    .size coro_context_bootstrap, .-coro_context_bootstrap

    .section .note.GNU-stack, "", %progbits
