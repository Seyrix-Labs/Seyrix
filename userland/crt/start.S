.section .text
.global _start
.type _start,@function
_start:
    xorq %rbp,%rbp
    cld
    movq (%rsp),%rdi
    leaq 8(%rsp),%rsi
    andq $-16,%rsp
    call main
    movl %eax,%edi
    call exit
    ud2
.size _start,.-_start
.section .note.GNU-stack,"",@progbits
