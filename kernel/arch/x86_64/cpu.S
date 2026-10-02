.section .text
.global arch_disable_interrupts
.type arch_disable_interrupts, @function
arch_disable_interrupts:
    cli
    ret
.size arch_disable_interrupts, .-arch_disable_interrupts

.global arch_halt
.type arch_halt, @function
arch_halt:
    cli
1:
    hlt
    jmp 1b
.size arch_halt, .-arch_halt
.global arch_load_gdt
.type arch_load_gdt, @function
arch_load_gdt:
    lgdt (%rdi)
    pushq $8
    leaq 2f(%rip), %rax
    pushq %rax
    lretq
2:
    movw $16, %ax
    movw %ax, %ss
    movw %ax, %ds
    movw %ax, %es
    xor %eax, %eax
    movw %ax, %fs
    movw %ax, %gs
    ret
.size arch_load_gdt, .-arch_load_gdt

.global arch_enter_stack
.type arch_enter_stack, @function
arch_enter_stack:
    movq %rdi, %rsp
    andq $-16, %rsp
    xorq %rbp, %rbp
    call *%rsi
    ud2
.size arch_enter_stack, .-arch_enter_stack
.section .note.GNU-stack,"",@progbits
