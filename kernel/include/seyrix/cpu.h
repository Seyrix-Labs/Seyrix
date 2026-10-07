#ifndef SEYRIX_CPU_H
#define SEYRIX_CPU_H
#include <stdint.h>
void arch_gdt_init(void);
void arch_tss_init(void);
void arch_idt_init(void);
void arch_diagnostic_idt_init(void);
void arch_set_exception_stacks(uint64_t df, uint64_t nmi, uint64_t mc, uint64_t rsp0);
_Noreturn void arch_enter_stack(uint64_t top, void (*continuation)(void));
struct exception_frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector, error, rip, cs, rflags, rsp, ss;
};
_Noreturn void exception_dispatch(const struct exception_frame *frame);
#endif
