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
.section .note.GNU-stack,"",@progbits
