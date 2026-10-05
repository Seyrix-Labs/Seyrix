.section .text
.global arch_user_enter
.type arch_user_enter,@function
arch_user_enter:
    movw $0x23,%ax
    movw %ax,%ds
    movw %ax,%es
    pushq $0x23
    pushq %rsi
    pushq $0x202
    pushq $0x1b
    pushq %rdi
    xorq %rax,%rax
    xorq %rbx,%rbx
    xorq %rcx,%rcx
    xorq %rdx,%rdx
    xorq %rbp,%rbp
    xorq %r8,%r8
    xorq %r9,%r9
    xorq %r10,%r10
    xorq %r11,%r11
    xorq %r12,%r12
    xorq %r13,%r13
    xorq %r14,%r14
    xorq %r15,%r15
    xorq %rsi,%rsi
    xorq %rdi,%rdi
    iretq
.global arch_user_probe
arch_user_probe:
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp,probe_rsp(%rip)
    jmp arch_user_enter
.global arch_user_probe_finish
arch_user_probe_finish:
    movw $0x10,%ax
    movw %ax,%ds
    movw %ax,%es
    movq probe_rsp(%rip),%rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret
.section .bss
.balign 8
probe_rsp: .quad 0
.section .rodata
.global user_image_start,user_image_end
user_image_start:
    movq $0x1234,%rax
    int $128
    cmpq $0x5678,%rax
    jne 9f
    movq $1,%rax
    int $128
9:  ud2
user_image_end:
.global user_worker_start,user_worker_end
user_worker_start:
    movq $0x600000,%rdi
    movq $101,%r8
    movq $102,%r9
1:  cmpq $101,%r8
    jne 9f
    cmpq $102,%r9
    jne 9f
    incq (%rdi)
    cmpq $0,8(%rdi)
    je 1b
    movq $0x1234,%rax
    int $128
    cmpq $0x5678,%rax
    jne 9f
    movq $1,%rax
    int $128
9:  ud2
user_worker_end:
.section .note.GNU-stack,"",@progbits
