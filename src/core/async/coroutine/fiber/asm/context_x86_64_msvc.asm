; x86_64 Windows context switch (MASM, Win64 ABI)
; void coro_context_jump(context_record* from, context_record* to)
;   rcx = from, rdx = to

EXTERN coro_context_entry:PROC

.CODE

PUBLIC coro_context_jump
coro_context_jump PROC
    push rbp
    push rbx
    push rdi
    push rsi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 0F8h

    movaps xmmword ptr [rsp + 000h], xmm6
    movaps xmmword ptr [rsp + 010h], xmm7
    movaps xmmword ptr [rsp + 020h], xmm8
    movaps xmmword ptr [rsp + 030h], xmm9
    movaps xmmword ptr [rsp + 040h], xmm10
    movaps xmmword ptr [rsp + 050h], xmm11
    movaps xmmword ptr [rsp + 060h], xmm12
    movaps xmmword ptr [rsp + 070h], xmm13
    movaps xmmword ptr [rsp + 080h], xmm14
    movaps xmmword ptr [rsp + 090h], xmm15
    stmxcsr dword ptr [rsp + 0E0h]
    fnstcw word ptr [rsp + 0E4h]

    mov qword ptr [rcx], rsp
    mov rsp, qword ptr [rdx]

    ldmxcsr dword ptr [rsp + 0E0h]
    fldcw word ptr [rsp + 0E4h]
    movaps xmm6, xmmword ptr [rsp + 000h]
    movaps xmm7, xmmword ptr [rsp + 010h]
    movaps xmm8, xmmword ptr [rsp + 020h]
    movaps xmm9, xmmword ptr [rsp + 030h]
    movaps xmm10, xmmword ptr [rsp + 040h]
    movaps xmm11, xmmword ptr [rsp + 050h]
    movaps xmm12, xmmword ptr [rsp + 060h]
    movaps xmm13, xmmword ptr [rsp + 070h]
    movaps xmm14, xmmword ptr [rsp + 080h]
    movaps xmm15, xmmword ptr [rsp + 090h]

    add rsp, 0F8h
    pop r15
    pop r14
    pop r13
    pop r12
    pop rsi
    pop rdi
    pop rbx
    pop rbp
    ret
coro_context_jump ENDP

PUBLIC coro_context_bootstrap
coro_context_bootstrap PROC
    mov rcx, rbx
    sub rsp, 20h
    call coro_context_entry
    int 3
coro_context_bootstrap ENDP

END
