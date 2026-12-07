#if defined(__APPLE__)
#    define CORO_SYM(name) _##name
#else
#    define CORO_SYM(name) name
#endif

    .text

    .globl CORO_SYM(coro_context_jump)
    .type CORO_SYM(coro_context_jump), %function
CORO_SYM(coro_context_jump):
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
    st.d $sp, $a0, 0
    ld.d $sp, $a1, 0
    ld.w $t0, $sp, 152
    movgr2fcsr $fcsr0, $t0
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
    ld.d $ra, $sp, 0
    addi.d $sp, $sp, 160
    jirl $zero, $ra, 0
    .size CORO_SYM(coro_context_jump), .-CORO_SYM(coro_context_jump)

    .globl CORO_SYM(coro_context_bootstrap)
    .type CORO_SYM(coro_context_bootstrap), %function
CORO_SYM(coro_context_bootstrap):
    or $a0, $s0, $zero
    bl CORO_SYM(coro_context_entry)
    break 0
    .size CORO_SYM(coro_context_bootstrap), .-CORO_SYM(coro_context_bootstrap)

    .section .note.GNU-stack, "", %progbits
