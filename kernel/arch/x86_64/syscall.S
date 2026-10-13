.section .text
.global arch_syscall_entry
.type arch_syscall_entry,@function
arch_syscall_entry:
    /* KERNEL_GS_BASE names { stack_top, saved_user_rsp }. swapgs is the
       explicit entry invariant; user GS_BASE is restored before SYSRET. */
    swapgs
    movq %rsp,%gs:8
    movq %gs:0,%rsp
    /* 152-byte saved frame plus five IRET words, all below stack_top. */
    subq $192,%rsp
    cld
    movq %r15,0(%rsp); movq %r14,8(%rsp); movq %r13,16(%rsp); movq %r12,24(%rsp)
    movq %r11,32(%rsp); movq %r10,40(%rsp); movq %r9,48(%rsp); movq %r8,56(%rsp)
    movq %rbp,64(%rsp); movq %rdi,72(%rsp); movq %rsi,80(%rsp); movq %rdx,88(%rsp)
    movq %rcx,96(%rsp); movq %rbx,104(%rsp); movq %rax,112(%rsp)
    movq %rcx,120(%rsp); movq %r11,128(%rsp); movq %gs:8,%rax; movq %rax,136(%rsp); movq $0,144(%rsp)
    movw $0x10,%ax; movw %ax,%ds; movw %ax,%es
    movq %rsp,%rbx
    movq %rbx,%rdi
    andq $-16,%rsp
    call process_syscall_enter
    movq %rbx,%rsp
    movw $0x2b,%ax
    movw %ax,%ds
    movw %ax,%es
    movq 120(%rsp),%rcx
    movq 128(%rsp),%r11
    movq 136(%rsp),%rax
    movq %rax,%gs:8
    cmpq $0,144(%rsp)
    jne 1f
    movq 0(%rsp),%r15; movq 8(%rsp),%r14; movq 16(%rsp),%r13; movq 24(%rsp),%r12
    movq 40(%rsp),%r10; movq 48(%rsp),%r9; movq 56(%rsp),%r8; movq 64(%rsp),%rbp
    movq 72(%rsp),%rdi; movq 80(%rsp),%rsi; movq 88(%rsp),%rdx; movq 104(%rsp),%rbx; movq 112(%rsp),%rax
    movq %gs:8,%rsp
    swapgs
    sysretq
1:
    /* Build IRETQ frame above the saved registers, then restore every GPR. */
    movq 120(%rsp),%rax; movq %rax,152(%rsp)
    movq $0x1b,160(%rsp); movq 128(%rsp),%rax; movq %rax,168(%rsp)
    movq 136(%rsp),%rax; movq %rax,176(%rsp); movq $0x23,184(%rsp)
    movq 0(%rsp),%r15; movq 8(%rsp),%r14; movq 16(%rsp),%r13; movq 24(%rsp),%r12
    movq 40(%rsp),%r10; movq 48(%rsp),%r9; movq 56(%rsp),%r8; movq 64(%rsp),%rbp
    movq 72(%rsp),%rdi; movq 80(%rsp),%rsi; movq 88(%rsp),%rdx; movq 112(%rsp),%rax
    leaq 152(%rsp),%rsp
    movq -48(%rsp),%rbx
    swapgs
    iretq
.size arch_syscall_entry,.-arch_syscall_entry
.section .note.GNU-stack,"",@progbits
