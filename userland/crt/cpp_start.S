.section .text
.global _start
.type _start,@function
_start:
    xorq %rbp,%rbp
    cld
    movq (%rsp),%r12
    leaq 8(%rsp),%r13
    andq $-16,%rsp
    call __seyrix_cpp_start
    movq %r12,%rdi
    movq %r13,%rsi
    call main
    movl %eax,%r12d
    call __seyrix_cpp_finish
    movl %r12d,%edi
    call exit
    ud2
.size _start,.-_start
.section .note.GNU-stack,"",@progbits
