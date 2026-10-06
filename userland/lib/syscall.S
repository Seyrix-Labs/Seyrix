.section .text
.global seyrix_syscall0
.type seyrix_syscall0,@function
seyrix_syscall0:
    movq %rdi,%rax
    syscall
    ret
.size seyrix_syscall0,.-seyrix_syscall0
.global seyrix_syscall2
.type seyrix_syscall2,@function
seyrix_syscall2:
    movq %rdi,%rax
    movq %rsi,%rdi
    movq %rdx,%rsi
    syscall
    ret
.size seyrix_syscall2,.-seyrix_syscall2
.global seyrix_syscall6
.type seyrix_syscall6,@function
seyrix_syscall6:
    movq %rdi,%rax
    movq %rsi,%rdi
    movq %rdx,%rsi
    movq %rcx,%rdx
    movq %r8,%r10
    movq %r9,%r8
    movq 8(%rsp),%r9
    syscall
    ret
.size seyrix_syscall6,.-seyrix_syscall6
.section .note.GNU-stack,"",@progbits
