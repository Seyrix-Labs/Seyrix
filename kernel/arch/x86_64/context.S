.section .text
.global arch_context_switch
.type arch_context_switch,@function
arch_context_switch:
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp,(%rdi)
    movq (%rsi),%rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret
.size arch_context_switch,.-arch_context_switch
.section .note.GNU-stack,"",@progbits
/* Deliberate live GPR sentinels across asynchronous IRQ preemption. */
.section .text
.global arch_register_probe
.type arch_register_probe,@function
arch_register_probe:
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    pushq %rsi
    movq $101,%rax
    movq $102,%rbx
    movq $103,%rcx
    movq $104,%rdx
    movq $105,%rsi
    movq $106,%rbp
    movq $108,%r8
    movq $109,%r9
    movq $110,%r10
    movq $111,%r11
    movq $112,%r12
    movq $113,%r13
    movq $114,%r14
    movq $115,%r15
2:
    cmpq $101,%rax
    jne 3f
    cmpq $102,%rbx
    jne 3f
    cmpq $103,%rcx
    jne 3f
    cmpq $104,%rdx
    jne 3f
    cmpq $105,%rsi
    jne 3f
    cmpq $106,%rbp
    jne 3f
    cmpq $108,%r8
    jne 3f
    cmpq $109,%r9
    jne 3f
    cmpq $110,%r10
    jne 3f
    cmpq $111,%r11
    jne 3f
    cmpq $112,%r12
    jne 3f
    cmpq $113,%r13
    jne 3f
    cmpq $114,%r14
    jne 3f
    cmpq $115,%r15
    jne 3f
    cmpb $0,(%rdi)
    jne 4f
    pushq %rax
    movq 8(%rsp),%rax
    incq (%rax)
    popq %rax
    jmp 2b
3:
    xorq %rax,%rax
    jmp 5f
4:
    movq $1,%rax
5:
    addq $8,%rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret
.size arch_register_probe,.-arch_register_probe
