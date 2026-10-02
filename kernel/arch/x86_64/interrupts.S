.section .text
.altmacro
.macro ISR number
.type exception_stub_\number, @function
exception_stub_\number:
    /* #DF, #TS, #NP, #SS, #GP, #PF, #AC, #CP, #VC and #SX push errors. */
    .if (\number != 8) && (\number != 10) && (\number != 11) && (\number != 12) && (\number != 13) && (\number != 14) && (\number != 17) && (\number != 21) && (\number != 29) && (\number != 30)
        pushq $0
    .endif
    pushq $\number
    jmp exception_common
.size exception_stub_\number, .-exception_stub_\number
.endm
.set vector, 0
.rept 256
    ISR %vector
    .set vector, vector + 1
.endr

exception_common:
    cld
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    /* Long mode always saves SS:RSP, including same-CPL interrupts.
     * Keep the original frame address before aligning the SysV call stack. */
    movq %rsp, %rdi
    andq $-16, %rsp
    call exception_dispatch
    ud2

.section .rodata
.balign 8
.global arch_exception_stubs
arch_exception_stubs:
.macro ISR_POINTER number
    .quad exception_stub_\number
.endm
.set vector, 0
.rept 256
    ISR_POINTER %vector
    .set vector, vector + 1
.endr
.section .note.GNU-stack,"",@progbits
